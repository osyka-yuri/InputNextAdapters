//! Shared filesystem, source inventory, and Git revision checks.

use std::collections::{BTreeMap, BTreeSet};
use std::env;
use std::ffi::{OsStr, OsString};
use std::fs;
use std::path::{Component, Path, PathBuf};
use std::time::Duration;

use crate::process::{CommandOutput, CommandSpec, Runner};
use crate::tooling::{copy_reader_exact, copy_reader_exact_hashed, hash_reader_exact};
use walkdir::cursor::{Cursor, Dir};

use super::types::SourceFile;
use anyhow::{Context, Result, ensure};

const MAX_GIT_OUTPUT_BYTES: usize = 64 * 1024 * 1024;
const GIT_TIMEOUT: Duration = Duration::from_secs(30);
const OPENVR_MACOS_FRAMEWORK: &str = "extern/openvr/bin/osx64/OpenVR.framework";
#[cfg(windows)]
// FILE_FLAG_OPEN_REPARSE_POINT prevents following symlinks or junctions at open time.
const FILE_FLAG_OPEN_REPARSE_POINT: u32 = 0x0020_0000;

fn nofollow_open_options() -> walkdir::OpenOptions {
    let mut options = walkdir::OpenOptions::new();
    options.read(true);
    #[cfg(unix)]
    {
        use walkdir::os::unix::OpenOptionsExt as _;
        // O_NONBLOCK prevents blocking indefinitely if an entry is swapped for a FIFO.
        options.custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
    }
    #[cfg(windows)]
    {
        use walkdir::os::windows::OpenOptionsExt as _;
        options.custom_flags(FILE_FLAG_OPEN_REPARSE_POINT);
    }
    options
}

pub(crate) fn open_regular_file_nofollow(
    parent: &Dir,
    file_name: &OsStr,
) -> Result<(fs::File, fs::Metadata)> {
    let options = nofollow_open_options();
    let file = parent
        .open_file_with(file_name, &options)
        .with_context(|| format!("could not open '{}'", Path::new(file_name).display()))?;
    let metadata = file.metadata()?;
    ensure!(
        !metadata.file_type().is_symlink(),
        "entry '{}' is a link",
        Path::new(file_name).display()
    );
    ensure!(
        metadata.is_file(),
        "entry '{}' is not a regular file",
        Path::new(file_name).display()
    );
    Ok((file, metadata))
}

#[cfg(unix)]
fn nofollow_root_path(path: &Path) -> &Path {
    use std::os::unix::ffi::OsStrExt as _;
    let bytes = path.as_os_str().as_bytes();
    let mut end = bytes.len();
    loop {
        if end > 1 && bytes[end - 1] == b'/' {
            end -= 1;
        } else if end > 2 && &bytes[end - 2..end] == b"/." {
            end -= 2;
        } else if end == 2 && &bytes[..2] == b"/." {
            end = 1;
        } else {
            break;
        }
    }
    Path::new(OsStr::from_bytes(&bytes[..end]))
}

#[cfg(not(unix))]
fn nofollow_root_path(path: &Path) -> &Path {
    path
}

pub(crate) fn canonicalize_directory_nofollow(root: &Path, label: &str) -> Result<PathBuf> {
    let root = nofollow_root_path(root);
    let metadata = fs::symlink_metadata(root)
        .with_context(|| format!("could not inspect {label} {}", root.display()))?;
    ensure!(
        !metadata.file_type().is_symlink(),
        "{label} '{}' is a link",
        root.display()
    );
    ensure!(
        metadata.is_dir(),
        "{label} '{}' is not a regular directory",
        root.display()
    );
    dunce::canonicalize(root)
        .with_context(|| format!("could not resolve {label} {}", root.display()))
}

pub(crate) fn open_directory_nofollow(root: &Path) -> Result<Dir> {
    let root = nofollow_root_path(root);
    let options = nofollow_open_options();
    let dir = Dir::open_with(root, &options)
        .with_context(|| format!("could not open directory {}", root.display()))?;
    let metadata = dir.self_metadata()?;
    ensure!(
        !metadata.is_symlink() && metadata.is_dir(),
        "directory root '{}' is not a regular directory",
        root.display()
    );
    Ok(dir)
}

pub(crate) fn open_relative_regular_file_nofollow_at(
    root: &Dir,
    relative: &str,
) -> Result<fs::File> {
    ensure!(
        !relative.is_empty()
            && !relative.starts_with('/')
            && !relative.ends_with('/')
            && !relative.contains(['\\', ':', '\0']),
        "relative path '{relative}' is not normalized"
    );
    let (directories, file_name) = match relative.rsplit_once('/') {
        Some((directories, file_name)) => (Some(directories), file_name),
        None => (None, relative),
    };
    let options = nofollow_open_options();
    let mut current: Option<Dir> = None;
    for name in directories.into_iter().flat_map(|dirs| dirs.split('/')) {
        ensure!(
            !name.is_empty() && name != "." && name != "..",
            "relative path '{relative}' is not normalized"
        );
        let parent = current.as_ref().unwrap_or(root);
        let next = parent
            .open_dir_with(name, &options)
            .with_context(|| format!("could not open directory component '{name}'"))?;
        let metadata = next.self_metadata()?;
        ensure!(
            !metadata.is_symlink() && metadata.is_dir(),
            "directory component '{name}' is not a regular directory"
        );
        current = Some(next);
    }
    ensure!(
        !file_name.is_empty() && file_name != "." && file_name != "..",
        "relative path '{relative}' is not normalized"
    );
    let parent = current.as_ref().unwrap_or(root);
    let metadata = parent
        .symlink_metadata(file_name)
        .with_context(|| format!("could not inspect '{file_name}'"))?;
    ensure!(!metadata.is_symlink(), "entry '{file_name}' is a link");
    ensure!(
        metadata.is_file(),
        "entry '{file_name}' is not a regular file"
    );
    open_regular_file_nofollow(parent, OsStr::new(file_name)).map(|(file, _)| file)
}

pub(crate) fn open_cursor_nofollow(root: &Path, label: &str) -> Result<Cursor> {
    let root = nofollow_root_path(root);
    let mut cursor = Cursor::builder()
        .follow_links(false)
        .follow_root_links(false)
        .min_depth(0)
        .build(root);
    let root_entry = cursor
        .next()
        .with_context(|| format!("could not inspect {label} {}", root.display()))?
        .with_context(|| format!("could not inspect {label} {}", root.display()))?;
    let file_type = root_entry.dir_entry().file_type();
    ensure!(
        !file_type.is_symlink(),
        "{label} '{}' is a link",
        root.display()
    );
    ensure!(
        file_type.is_dir(),
        "{label} '{}' is not a regular directory",
        root.display()
    );
    Ok(cursor)
}

pub(in crate::package) fn copy_file_exact(
    source: fs::File,
    permissions: fs::Permissions,
    expected_size: u64,
    target: &Path,
    subject: &str,
    buffer: &mut [u8],
) -> Result<()> {
    write_file_checked(target, permissions, |destination| {
        copy_reader_exact(
            source,
            destination,
            buffer,
            expected_size,
            subject,
            "copying",
        )
    })
}

fn copy_and_hash(
    source: fs::File,
    permissions: fs::Permissions,
    expected_size: u64,
    target: &Path,
    subject: &str,
    buffer: &mut [u8],
) -> Result<String> {
    write_file_checked(target, permissions, |destination| {
        copy_reader_exact_hashed(
            source,
            destination,
            buffer,
            expected_size,
            subject,
            "copying",
        )
    })
}

fn write_file_checked<T>(
    target: &Path,
    permissions: fs::Permissions,
    write: impl FnOnce(&mut fs::File) -> Result<T>,
) -> Result<T> {
    let mut options = fs::OpenOptions::new();
    options.write(true).create(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt as _;
        // O_NONBLOCK prevents hanging if target was swapped for a FIFO.
        options.custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
    }
    #[cfg(windows)]
    {
        use std::os::windows::fs::OpenOptionsExt as _;
        options.custom_flags(FILE_FLAG_OPEN_REPARSE_POINT);
    }
    let mut destination = options
        .open(target)
        .with_context(|| format!("could not create {}", target.display()))?;
    let metadata = destination.metadata()?;
    ensure!(
        !metadata.file_type().is_symlink() && metadata.is_file(),
        "destination '{}' is not a regular file",
        target.display()
    );
    let result = (|| -> Result<T> {
        destination
            .set_len(0)
            .with_context(|| format!("could not truncate {}", target.display()))?;
        let value = write(&mut destination)?;
        destination
            .set_permissions(permissions)
            .with_context(|| format!("could not preserve permissions on {}", target.display()))?;
        Ok(value)
    })();
    drop(destination);
    if result.is_err() {
        let _ = fs::remove_file(target);
    }
    result
}

#[cfg(test)]
pub(in crate::package) fn create_directory_link(target: &Path, link: &Path) -> Result<()> {
    #[cfg(unix)]
    {
        std::os::unix::fs::symlink(target, link)?;
    }
    #[cfg(windows)]
    {
        let status = std::process::Command::new("cmd")
            .args(["/C", "mklink", "/J"])
            .arg(link)
            .arg(target)
            .stdout(std::process::Stdio::null())
            .status()?;
        ensure!(status.success(), "mklink /J failed: {status}");
    }
    Ok(())
}

#[cfg(test)]
#[derive(Default)]
pub(in crate::package) struct RestorePermissions(Vec<(PathBuf, fs::Permissions)>);

#[cfg(test)]
impl RestorePermissions {
    pub(in crate::package) fn track(&mut self, path: PathBuf, permissions: fs::Permissions) {
        self.0.push((path, permissions));
    }
}

#[cfg(test)]
impl Drop for RestorePermissions {
    fn drop(&mut self) {
        for (path, permissions) in self.0.drain(..) {
            let _ = fs::set_permissions(path, permissions);
        }
    }
}

pub(super) fn copy_dependency_tree(
    dependency: &str,
    source: &Path,
    destination: &Path,
) -> Result<Vec<SourceFile>> {
    let source = canonicalize_directory_nofollow(source, "dependency source root")?;
    fs::create_dir_all(destination)
        .context("could not create source package dependency directory")?;
    // CommonLibSSE uses OpenVR's Windows headers and library directly.
    let unused_framework = source.join(OPENVR_MACOS_FRAMEWORK);
    let mut files = Vec::new();
    let mut folded_paths = BTreeSet::new();
    let mut buffer = vec![0_u8; 64 * 1024];
    let mut cursor = open_cursor_nofollow(&source, "dependency source root")?;
    while let Some(item) = cursor.next() {
        let item = item.context("could not enumerate dependency source tree")?;
        let entry = item.dir_entry();
        if dependency == "commonlibsse"
            && entry.path() == unused_framework
            && entry.file_type().is_dir()
        {
            cursor.skip_current_dir();
            continue;
        }
        let relative = entry.relative_path();
        if excluded_dependency_path(relative) {
            if entry.file_type().is_dir() {
                cursor.skip_current_dir();
            }
            continue;
        }
        let parent = item
            .parent()
            .context("dependency source entry has no parent directory")?;
        let metadata = parent.symlink_metadata(entry.file_name())?;
        if assistant_metadata(relative, entry.path(), metadata.is_symlink())? {
            if entry.file_type().is_dir() {
                cursor.skip_current_dir();
            }
            continue;
        }
        ensure!(
            !metadata.is_symlink(),
            "dependency source tree contains a link: {}",
            entry.path().display()
        );
        if metadata.is_dir() {
            continue;
        }
        ensure!(
            metadata.is_file(),
            "dependency source tree contains a non-file entry"
        );
        let relative_text = normalized_relative(relative)?;
        ensure!(
            folded_paths.insert(relative_text.to_ascii_lowercase()),
            "dependency source contains case-colliding paths"
        );
        let target = destination.join(relative);
        if let Some(parent_dir) = target.parent() {
            fs::create_dir_all(parent_dir)?;
        }
        let (source_file, source_metadata) = open_regular_file_nofollow(parent, entry.file_name())
            .with_context(|| format!("could not open dependency source file {relative_text}"))?;
        let size = source_metadata.len();
        let sha256 = copy_and_hash(
            source_file,
            source_metadata.permissions(),
            size,
            &target,
            &format!("dependency source file '{relative_text}'"),
            &mut buffer,
        )
        .with_context(|| format!("could not copy dependency source file {relative_text}"))?;
        files.push(SourceFile {
            path: relative_text,
            size,
            sha256,
        });
    }
    files.sort_by(|left, right| left.path.cmp(&right.path));
    ensure!(
        !files.is_empty(),
        "dependency source tree contains no files"
    );
    Ok(files)
}

pub(super) fn inventory_dependency_files(root: &Path) -> Result<Vec<SourceFile>> {
    let root = canonicalize_directory_nofollow(root, "dependency tree")?;
    let mut files = Vec::new();
    let mut folded = BTreeSet::new();
    let mut buffer = vec![0_u8; 64 * 1024];
    let mut cursor = open_cursor_nofollow(&root, "dependency tree")?;
    while let Some(item) = cursor.next() {
        let item = item.context("could not enumerate dependency source inventory")?;
        let entry = item.dir_entry();
        let relative = entry.relative_path();
        if excluded_dependency_path(relative) {
            if entry.file_type().is_dir() {
                cursor.skip_current_dir();
            }
            continue;
        }
        let parent = item
            .parent()
            .context("dependency source entry has no parent directory")?;
        let metadata = parent.symlink_metadata(entry.file_name())?;
        ensure!(
            !metadata.is_symlink(),
            "dependency source tree contains a link"
        );
        if metadata.is_dir() {
            continue;
        }
        ensure!(
            metadata.is_file(),
            "dependency source tree contains a non-file entry"
        );
        let path = normalized_relative(relative)?;
        ensure!(
            folded.insert(path.to_ascii_lowercase()),
            "dependency source has case-colliding paths"
        );
        let (file, file_metadata) = open_regular_file_nofollow(parent, entry.file_name())?;
        let size = file_metadata.len();
        let sha256 = hash_reader_exact(
            file,
            &mut buffer,
            size,
            &format!("dependency source file '{path}'"),
        )?;
        files.push(SourceFile { path, size, sha256 });
    }
    files.sort_by(|left, right| left.path.cmp(&right.path));
    Ok(files)
}

pub(super) fn inventory_dependency_paths(root: &Path) -> Result<Vec<String>> {
    let mut paths = Vec::new();
    let mut cursor = open_cursor_nofollow(root, "packaged dependencies")?;
    while let Some(item) = cursor.next() {
        let item = item.context("could not enumerate packaged dependency files")?;
        let entry = item.dir_entry();
        let relative = entry.relative_path();
        if excluded_dependency_path(relative) {
            if entry.file_type().is_dir() {
                cursor.skip_current_dir();
            }
            continue;
        }
        let parent = item
            .parent()
            .context("packaged dependency entry has no parent directory")?;
        let metadata = parent.symlink_metadata(entry.file_name())?;
        ensure!(
            !metadata.is_symlink(),
            "packaged dependencies contain a link"
        );
        if metadata.is_dir() {
            continue;
        }
        ensure!(
            metadata.is_file(),
            "packaged dependency entry is not a regular file"
        );
        paths.push(normalized_relative(relative)?);
    }
    paths.sort();
    Ok(paths)
}

pub(super) fn safe_bundle_path(root: &Path, relative: &str) -> Result<PathBuf> {
    let path = Path::new(relative);
    ensure!(
        path.components()
            .all(|part| matches!(part, Component::Normal(_)))
            && !relative.contains(['\\', ':', '\0']),
        "source dependency path is not canonical"
    );
    let root = dunce::canonicalize(root).context("could not resolve source dependency root")?;
    let candidate = root.join(path);
    let canonical = dunce::canonicalize(&candidate)
        .with_context(|| format!("source dependency path is missing: {relative}"))?;
    ensure!(
        canonical.starts_with(root),
        "source dependency path escaped its package root"
    );
    let metadata = fs::symlink_metadata(&candidate)?;
    ensure!(
        !metadata.file_type().is_symlink(),
        "source dependency path is a link"
    );
    Ok(canonical)
}

fn excluded_dependency_path(path: &Path) -> bool {
    path.components().any(|component| {
        let Component::Normal(value) = component else {
            return false;
        };
        let value = value.to_string_lossy().to_ascii_lowercase();
        value == ".git"
            || value == "cmakefiles"
            || value == "_deps"
            || value.starts_with("cmake-build-")
    }) || matches!(
        path.file_name().and_then(OsStr::to_str),
        Some("CMakeCache.txt" | "cmake_install.cmake" | "build.ninja" | "compile_commands.json")
    )
}

fn assistant_metadata(relative: &Path, source: &Path, is_symlink: bool) -> Result<bool> {
    let relative = normalized_relative(relative)?;
    if is_symlink {
        // Only omit the exact aliases present in the pinned CommonLibSSE source.
        let expected_target = match relative.as_str() {
            ".cody.md" | ".cursorrules" | "COPILOT.md" => ".claude/CLAUDE.md",
            ".factory/AGENTS.md" => "../.claude/CLAUDE.md",
            _ => return Ok(false),
        };
        return Ok(fs::read_link(source)? == Path::new(expected_target));
    }
    // Omit upstream assistant metadata while copying. Inventory validation must
    // still see every entry if metadata is later injected into a packaged tree.
    Ok(matches!(
        relative.as_str(),
        ".cody.md"
            | ".cursorrules"
            | "AGENTS.md"
            | "CLAUDE.md"
            | "COPILOT.md"
            | ".claude"
            | ".factory"
    ) || relative.starts_with(".claude/")
        || relative.starts_with(".factory/"))
}

pub(super) fn list_authored_paths(
    runner: &mut dyn Runner,
    git: &Path,
    root: &Path,
) -> Result<Vec<String>> {
    let tracked = git_output(runner, git, root, ["ls-files", "--cached", "-z"])?;
    let untracked = git_output(
        runner,
        git,
        root,
        ["ls-files", "--others", "--exclude-standard", "-z"],
    )?;
    let mut paths = BTreeSet::new();
    for bytes in [&tracked.stdout, &untracked.stdout] {
        for raw in bytes
            .split(|byte| *byte == 0)
            .filter(|path| !path.is_empty())
        {
            let text = std::str::from_utf8(raw).context("authored source path is not UTF-8")?;
            let normalized = normalized_relative(Path::new(text))?;
            ensure!(
                !normalized
                    .split('/')
                    .any(|part| part.eq_ignore_ascii_case(".git")),
                "source checkout file list includes Git metadata"
            );
            paths.insert(normalized);
        }
    }
    ensure!(!paths.is_empty(), "source package has no authored files");
    Ok(paths.into_iter().collect())
}

pub(super) fn normalized_relative(path: &Path) -> Result<String> {
    ensure!(
        path.components()
            .all(|component| matches!(component, Component::Normal(_))),
        "source path is not normalized"
    );
    let mut parts = Vec::new();
    for component in path.components() {
        let Component::Normal(part) = component else {
            anyhow::bail!("source path is not normalized")
        };
        let part = part.to_str().context("source path is not valid Unicode")?;
        ensure!(
            !part.is_empty()
                && !part.contains(['/', '\\', ':', '\0'])
                && part != "."
                && part != "..",
            "source path has an unsafe component"
        );
        parts.push(part);
    }
    ensure!(!parts.is_empty(), "source path is empty");
    Ok(parts.join("/"))
}

pub(super) fn git_revision_matches(
    runner: &mut dyn Runner,
    git: &Path,
    root: &Path,
    expected: &str,
) -> Result<bool> {
    let output = git_output(runner, git, root, ["rev-parse", "HEAD"])?;
    let actual = std::str::from_utf8(&output.stdout)
        .context("Git returned non-UTF-8 submodule revision")?
        .trim();
    Ok(output.code == Some(0) && actual == expected)
}

pub(super) fn find_git() -> Result<PathBuf> {
    let path = env::var_os("PATH").context("PATH is unavailable for source packaging")?;
    for directory in env::split_paths(&path) {
        for name in ["git.exe", "git"] {
            let candidate = directory.join(name);
            if fs::symlink_metadata(&candidate).is_ok_and(|metadata| metadata.is_file()) {
                return dunce::canonicalize(&candidate).with_context(|| {
                    format!("could not resolve Git executable {}", candidate.display())
                });
            }
        }
    }
    anyhow::bail!("Git executable was not found on PATH")
}

fn git_output<const N: usize>(
    runner: &mut dyn Runner,
    git: &Path,
    cwd: &Path,
    args: [&str; N],
) -> Result<CommandOutput> {
    let output = runner.run(&CommandSpec {
        program: git.to_path_buf(),
        args: args.into_iter().map(OsString::from).collect(),
        cwd: cwd.to_path_buf(),
        env: BTreeMap::default(),
        timeout: GIT_TIMEOUT,
        output_limit: MAX_GIT_OUTPUT_BYTES,
    })?;
    ensure!(
        output.code == Some(0),
        "Git command failed while preparing a source package\n{}",
        output.diagnostics()
    );
    Ok(output)
}

#[cfg(test)]
mod tests {
    use super::{
        OPENVR_MACOS_FRAMEWORK, RestorePermissions, copy_dependency_tree, copy_file_exact,
        create_directory_link, inventory_dependency_files, inventory_dependency_paths,
        open_cursor_nofollow, open_directory_nofollow, open_relative_regular_file_nofollow_at,
    };
    use anyhow::Result;
    use std::fs;
    use std::io::Read;
    use std::path::Path;

    #[test]
    fn copies_authored_vendor_build_files_and_excludes_generated_metadata() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source = temporary.path().join("vendor");
        let destination = temporary.path().join("packaged");
        fs::create_dir_all(source.join("build/CMakeFiles"))?;
        fs::create_dir_all(source.join("_deps/fmt"))?;
        fs::create_dir_all(source.join(".git"))?;
        let authored = [
            ("build/CompilerAndLinker.cmake", "set(COMPILER_FLAGS /W4)\n"),
            ("build/DirectXTK-config.cmake.in", "@PACKAGE_INIT@\n"),
            ("build/DirectXTK.pc.in", "prefix=@prefix@\n"),
        ];
        for (relative, contents) in authored {
            let path = source.join(relative);
            fs::write(path, contents)?;
        }
        for (relative, contents) in [
            ("CMakeCache.txt", "generated cache"),
            ("cmake_install.cmake", "generated install script"),
            ("build.ninja", "generated build file"),
            ("compile_commands.json", "[]"),
            ("build/CMakeCache.txt", "generated nested cache"),
            ("build/CMakeFiles/generated.cmake", "generated target"),
            ("_deps/fmt/generated.h", "generated dependency"),
            (".git/config", "repository metadata"),
            (".cody.md", ".claude/CLAUDE.md"),
            (".cursorrules", ".claude/CLAUDE.md"),
            ("AGENTS.md", "assistant metadata"),
            ("COPILOT.md", ".claude/CLAUDE.md"),
        ] {
            fs::write(source.join(relative), contents)?;
        }

        let copied = copy_dependency_tree("directxtk", &source, &destination)?;
        let inventory = inventory_dependency_files(&destination)?;
        assert_eq!(copied, inventory);
        assert_eq!(copied.len(), authored.len());
        for (relative, contents) in authored {
            assert_eq!(fs::read_to_string(destination.join(relative))?, contents);
        }
        Ok(())
    }

    #[test]
    fn metadata_copy_exclusions_do_not_hide_packaged_inventory_entries() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source = temporary.path().join("vendor");
        let destination = temporary.path().join("packaged");
        fs::create_dir_all(source.join("src"))?;
        fs::write(source.join("AGENTS.md"), "assistant metadata")?;
        fs::write(source.join("src/AGENTS.md"), "authored nested file")?;
        let copied = copy_dependency_tree("commonlibsse", &source, &destination)?;
        assert_eq!(copied.len(), 1);
        assert_eq!(copied[0].path, "src/AGENTS.md");
        fs::write(destination.join("AGENTS.md"), "injected metadata")?;
        assert_ne!(copied, inventory_dependency_files(&destination)?);
        Ok(())
    }

    #[test]
    fn omits_only_the_unused_openvr_framework_from_commonlibsse() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source = temporary.path().join("vendor");
        let framework = source.join(OPENVR_MACOS_FRAMEWORK);
        fs::create_dir_all(framework.join("Versions/A"))?;
        fs::write(framework.join("Versions/A/OpenVR"), "macOS binary")?;
        #[cfg(unix)]
        std::os::unix::fs::symlink("Versions/A/OpenVR", framework.join("OpenVR"))?;
        let windows_files = [
            "extern/openvr/headers/openvr.h",
            "extern/openvr/lib/win64/openvr_api.lib",
        ];
        fs::create_dir_all(source.join("extern/openvr/headers"))?;
        fs::create_dir_all(source.join("extern/openvr/lib/win64"))?;
        for relative in windows_files {
            fs::write(source.join(relative), relative)?;
        }
        let destination = temporary.path().join("packaged");
        let copied = copy_dependency_tree("commonlibsse", &source, &destination)?;
        assert_eq!(copied, inventory_dependency_files(&destination)?);
        assert_eq!(
            copied
                .iter()
                .map(|file| file.path.as_str())
                .collect::<Vec<_>>(),
            windows_files
        );

        let injected = destination.join(OPENVR_MACOS_FRAMEWORK);
        fs::create_dir_all(&injected)?;
        fs::write(injected.join("OpenVR"), "unexpected package entry")?;
        assert_ne!(copied, inventory_dependency_files(&destination)?);

        let other = temporary.path().join("other");
        #[cfg(unix)]
        assert!(copy_dependency_tree("other", &source, &other).is_err());
        #[cfg(not(unix))]
        assert_eq!(copy_dependency_tree("other", &source, &other)?.len(), 3);
        Ok(())
    }

    #[test]
    fn non_directory_openvr_framework_does_not_skip_siblings() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source = temporary.path().join("vendor");
        let osx64 = source.join("extern/openvr/bin/osx64");
        fs::create_dir_all(&osx64)?;
        // File names sort so OpenVR.framework is visited before sibling.txt.
        fs::write(osx64.join("OpenVR.framework"), "not a directory")?;
        fs::write(osx64.join("sibling.txt"), "keep sibling")?;
        let destination = temporary.path().join("packaged");
        let copied = copy_dependency_tree("commonlibsse", &source, &destination)?;
        let paths = copied
            .iter()
            .map(|file| file.path.as_str())
            .collect::<Vec<_>>();
        assert!(paths.contains(&"extern/openvr/bin/osx64/OpenVR.framework"));
        assert!(paths.contains(&"extern/openvr/bin/osx64/sibling.txt"));
        Ok(())
    }

    #[test]
    fn open_relative_regular_file_nofollow_validates_components() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let root = dunce::canonicalize(temporary.path())?;
        fs::create_dir_all(root.join("nested"))?;
        fs::write(root.join("nested/file.txt"), b"ok")?;
        let root_dir = open_directory_nofollow(&root)?;

        let mut content = Vec::new();
        open_relative_regular_file_nofollow_at(&root_dir, "nested/file.txt")?
            .read_to_end(&mut content)?;
        assert_eq!(content, b"ok");
        for invalid in [
            "",
            "/nested/file.txt",
            "../escape.txt",
            "nested",
            "nested/file.txt/",
            "nested//file.txt",
            "nested/./file.txt",
            "nested\\file.txt",
            "nested/file.txt:stream",
        ] {
            assert!(
                open_relative_regular_file_nofollow_at(&root_dir, invalid).is_err(),
                "expected '{invalid}' to be rejected"
            );
        }
        #[cfg(unix)]
        {
            std::os::unix::fs::symlink(root.join("nested/file.txt"), root.join("nested/link.txt"))?;
            assert!(open_relative_regular_file_nofollow_at(&root_dir, "nested/link.txt").is_err());
            let link_dir = root.join("link_dir");
            create_directory_link(&root.join("nested"), &link_dir)?;
            assert!(
                open_relative_regular_file_nofollow_at(&root_dir, "link_dir/file.txt").is_err()
            );
        }
        #[cfg(windows)]
        {
            let junction = root.join("junction_dir");
            create_directory_link(&root.join("nested"), &junction)?;
            assert!(open_directory_nofollow(&junction).is_err());
            assert!(
                open_relative_regular_file_nofollow_at(&root_dir, "junction_dir/file.txt").is_err()
            );
        }
        Ok(())
    }

    #[test]
    fn copy_dependency_tree_preserves_readonly_permission() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source = temporary.path().join("vendor");
        let destination = temporary.path().join("packaged");
        fs::create_dir_all(&source)?;
        let source_file = source.join("readonly.txt");
        fs::write(&source_file, b"immutable")?;
        let original_permissions = fs::metadata(&source_file)?.permissions();
        let mut restore = RestorePermissions::default();
        restore.track(source_file.clone(), original_permissions.clone());
        let mut readonly_permissions = original_permissions.clone();
        readonly_permissions.set_readonly(true);
        fs::set_permissions(&source_file, readonly_permissions)?;

        let copied = copy_dependency_tree("fmt", &source, &destination)?;
        let target_file = destination.join("readonly.txt");
        restore.track(target_file.clone(), original_permissions);
        assert_eq!(copied.len(), 1);
        assert!(fs::metadata(&target_file)?.permissions().readonly());
        Ok(())
    }

    #[test]
    fn copy_file_exact_removes_partial_target_on_size_change() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source_path = temporary.path().join("source.bin");
        fs::write(&source_path, b"hello")?;
        let permissions = fs::metadata(&source_path)?.permissions();
        let target_path = temporary.path().join("target.bin");
        let mut buffer = [0_u8; 4];

        for expected_size in [4_u64, 6_u64] {
            let source = fs::File::open(&source_path)?;
            assert!(
                copy_file_exact(
                    source,
                    permissions.clone(),
                    expected_size,
                    &target_path,
                    "sample 'source.bin'",
                    &mut buffer,
                )
                .is_err()
            );
            assert!(!target_path.exists());
        }
        Ok(())
    }

    #[test]
    fn open_cursor_nofollow_and_inventory_reject_invalid_roots() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let root = dunce::canonicalize(temporary.path())?;
        let empty = root.join("empty");
        fs::create_dir(&empty)?;
        assert!(open_cursor_nofollow(&empty, "empty")?.next().is_none());
        assert_eq!(inventory_dependency_paths(&empty)?, Vec::<String>::new());

        let populated = root.join("populated");
        fs::create_dir_all(populated.join("sub"))?;
        fs::write(populated.join("sub/file.txt"), b"ok")?;
        assert_eq!(
            inventory_dependency_paths(&populated)?,
            vec!["sub/file.txt"]
        );

        let regular = root.join("file.txt");
        fs::write(&regular, b"not a dir")?;
        assert!(open_cursor_nofollow(&regular, "regular").is_err());
        assert!(inventory_dependency_paths(&regular).is_err());
        assert!(open_cursor_nofollow(&root.join("missing"), "missing").is_err());

        let link = root.join("link_dir");
        create_directory_link(&populated, &link)?;
        assert!(open_cursor_nofollow(&link, "link").is_err());
        assert!(inventory_dependency_paths(&link).is_err());
        let mut trailing_link = link.as_os_str().to_owned();
        trailing_link.push(std::path::MAIN_SEPARATOR_STR);
        assert!(open_cursor_nofollow(Path::new(&trailing_link), "link").is_err());
        assert!(open_directory_nofollow(Path::new(&trailing_link)).is_err());
        assert!(super::canonicalize_directory_nofollow(&link, "link").is_err());
        assert!(super::canonicalize_directory_nofollow(Path::new(&trailing_link), "link").is_err());
        assert!(inventory_dependency_files(&link).is_err());
        assert!(copy_dependency_tree("fmt", &link, &root.join("rejected_copy")).is_err());
        assert!(!root.join("rejected_copy").exists());

        let existing_dir = root.join("existing_target_dir");
        fs::create_dir(&existing_dir)?;
        let source_file = root.join("source_for_dir.bin");
        fs::write(&source_file, b"data")?;
        let permissions = fs::metadata(&source_file)?.permissions();
        let mut buffer = [0_u8; 4];
        assert!(
            copy_file_exact(
                fs::File::open(&source_file)?,
                permissions,
                4,
                &existing_dir,
                "sample 'source_for_dir.bin'",
                &mut buffer,
            )
            .is_err()
        );
        assert!(existing_dir.is_dir());
        #[cfg(unix)]
        {
            use super::nofollow_root_path;
            for (input, expected) in [
                ("/tmp/link/", "/tmp/link"),
                ("/tmp/link///", "/tmp/link"),
                ("/tmp/link/.", "/tmp/link"),
                ("/tmp/link/./", "/tmp/link"),
                ("/.", "/"),
                ("/", "/"),
                ("///", "/"),
                (".", "."),
                ("./", "."),
            ] {
                assert_eq!(nofollow_root_path(Path::new(input)), Path::new(expected));
            }
        }
        Ok(())
    }

    #[cfg(unix)]
    #[test]
    fn skips_assistant_metadata_links_but_rejects_source_links() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source = temporary.path().join("vendor");
        let destination = temporary.path().join("packaged");
        fs::create_dir_all(source.join(".claude"))?;
        fs::create_dir_all(source.join(".factory"))?;
        fs::write(source.join("header.h"), "authored header")?;
        let authored = inventory_dependency_files(&source)?;
        assert_eq!(authored.len(), 1);
        assert_eq!(authored[0].path, "header.h");

        fs::write(source.join(".claude/CLAUDE.md"), "assistant metadata")?;
        for path in [".cody.md", ".cursorrules", "COPILOT.md"] {
            std::os::unix::fs::symlink(".claude/CLAUDE.md", source.join(path))?;
        }
        std::os::unix::fs::symlink("../.claude/CLAUDE.md", source.join(".factory/AGENTS.md"))?;
        let copied = copy_dependency_tree("commonlibsse", &source, &destination)?;
        assert_eq!(copied, authored);
        assert_eq!(copied, inventory_dependency_files(&destination)?);
        let Err(error) = inventory_dependency_files(&source) else {
            anyhow::bail!("inventory accepted the unbundled links");
        };
        assert_eq!(error.to_string(), "dependency source tree contains a link");

        std::os::unix::fs::symlink("header.h", source.join("linked_header.h"))?;
        assert!(
            copy_dependency_tree("commonlibsse", &source, &temporary.path().join("rejected"))
                .is_err()
        );
        fs::remove_file(source.join("linked_header.h"))?;
        fs::remove_file(source.join(".cody.md"))?;
        std::os::unix::fs::symlink("header.h", source.join(".cody.md"))?;
        assert!(
            copy_dependency_tree(
                "commonlibsse",
                &source,
                &temporary.path().join("wrong-alias")
            )
            .is_err()
        );
        fs::remove_file(source.join(".cody.md"))?;
        std::os::unix::fs::symlink(".claude/CLAUDE.md", source.join("AGENTS.md"))?;
        assert!(
            copy_dependency_tree(
                "commonlibsse",
                &source,
                &temporary.path().join("unlisted-alias")
            )
            .is_err()
        );
        Ok(())
    }
}
