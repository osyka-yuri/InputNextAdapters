use std::collections::BTreeMap;
use std::env;
use std::fmt;
use std::fs::{self, File};
use std::io::{self, Read, Write};
use std::path::{Path, PathBuf};
use std::time::Duration;

use anyhow::{Context, Result, bail, ensure};
use sha2::{Digest, Sha256};
use tempfile::NamedTempFile;

use crate::curl;
use crate::process::{CommandSpec, Runner, run_checked};

use super::archive::MAX_ARCHIVE_BYTES;

const DOWNLOAD_TIMEOUT: Duration = Duration::from_mins(30);
const DOWNLOAD_OUTPUT_LIMIT: usize = 1024 * 1024;

pub(crate) fn verified_archive(
    runner: &mut dyn Runner,
    cache_root: &Path,
    url: &str,
    expected_sha256: &str,
    format: &str,
) -> Result<PathBuf> {
    validate_https_url(url)?;
    validate_sha256(expected_sha256)?;
    if format != "file" {
        super::archive::ArchiveFormat::parse(format)?;
    }

    let cache_root = prepare_directory(cache_root)?;
    let cached = cache_root.join(format!("{expected_sha256}.archive"));
    if let Some(path) = valid_cached_file(&cached, expected_sha256)? {
        return Ok(path);
    }

    let temporary = NamedTempFile::new_in(&cache_root)
        .context("could not create private archive download file")?;
    let temporary_path = temporary.into_temp_path();

    let curl = curl::executable()?;
    let current = env::current_dir().context("could not read current working directory")?;
    let cwd =
        dunce::canonicalize(&current).context("could not resolve current working directory")?;
    let spec = CommandSpec {
        program: curl,
        args: vec![
            "--fail".into(),
            "--location".into(),
            "--silent".into(),
            "--show-error".into(),
            "--retry".into(),
            "5".into(),
            "--retry-connrefused".into(),
            "--retry-max-time".into(),
            "120".into(),
            "--max-redirs".into(),
            "5".into(),
            "--proto".into(),
            "=https".into(),
            "--proto-redir".into(),
            "=https".into(),
            "--max-filesize".into(),
            MAX_ARCHIVE_BYTES.to_string().into(),
            "--output".into(),
            temporary_path.as_os_str().to_owned(),
            url.into(),
        ],
        cwd,
        env: BTreeMap::new(),
        timeout: DOWNLOAD_TIMEOUT,
        output_limit: DOWNLOAD_OUTPUT_LIMIT,
    };

    if let Err(error) = run_checked(runner, &spec) {
        let _ = fs::remove_file(&temporary_path);
        return Err(error).context("locked tool download failed");
    }

    let metadata = fs::symlink_metadata(&temporary_path)
        .context("download did not produce a regular archive file")?;
    ensure!(
        metadata.is_file(),
        "download did not produce a regular archive file"
    );
    ensure!(
        metadata.len() <= MAX_ARCHIVE_BYTES,
        "downloaded archive exceeds the compressed size limit"
    );
    let actual_sha256 = hash_file(&temporary_path)?;
    ensure!(
        actual_sha256 == expected_sha256,
        "downloaded archive SHA-256 did not match the reviewed lock"
    );

    match temporary_path.persist_noclobber(&cached) {
        Ok(()) => {}
        Err(error) => {
            if let Some(path) = valid_cached_file(&cached, expected_sha256)? {
                drop(error);
                return Ok(path);
            }
            return Err(error.error).context("could not store verified archive in the cache");
        }
    }
    dunce::canonicalize(&cached).context("could not resolve cached archive path")
}

pub(crate) fn hash_file(path: &Path) -> Result<String> {
    let file = File::open(path).with_context(|| format!("could not open {}", path.display()))?;
    hash_reader(file)
}

pub(crate) fn hash_reader(reader: impl Read) -> Result<String> {
    let mut buffer = vec![0_u8; 64 * 1024];
    Ok(hash_reader_counted(reader, &mut buffer, None)?.1)
}

#[derive(Debug)]
struct SizeLimitExceeded;

impl fmt::Display for SizeLimitExceeded {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str("file exceeds its size limit while reading")
    }
}

impl std::error::Error for SizeLimitExceeded {}

pub(crate) fn hash_reader_exact(
    reader: impl Read,
    buffer: &mut [u8],
    expected_size: u64,
    subject: &str,
) -> Result<String> {
    copy_reader_exact_hashed(
        reader,
        &mut io::sink(),
        buffer,
        expected_size,
        subject,
        "reading",
    )
}

pub(crate) fn copy_reader_exact(
    reader: impl Read,
    writer: impl Write,
    buffer: &mut [u8],
    expected_size: u64,
    subject: &str,
    verb: &str,
) -> Result<()> {
    let result = copy_stream(reader, writer, buffer, Some(expected_size), None);
    let _ = verify_exact_size(result, expected_size, subject, verb)?;
    Ok(())
}

pub(crate) fn copy_reader_exact_hashed(
    reader: impl Read,
    writer: impl Write,
    buffer: &mut [u8],
    expected_size: u64,
    subject: &str,
    verb: &str,
) -> Result<String> {
    let mut hasher = Sha256::new();
    let result = copy_stream(
        reader,
        writer,
        buffer,
        Some(expected_size),
        Some(&mut hasher),
    );
    let _ = verify_exact_size(result, expected_size, subject, verb)?;
    Ok(encode_sha256(hasher.finalize().as_ref()))
}

fn verify_exact_size(
    result: Result<u64>,
    expected_size: u64,
    subject: &str,
    verb: &str,
) -> Result<u64> {
    match result {
        Ok(actual_size) => {
            ensure!(
                actual_size == expected_size,
                "{subject} changed while {verb}"
            );
            Ok(actual_size)
        }
        Err(error) if error.is::<SizeLimitExceeded>() => {
            bail!("{subject} changed while {verb}");
        }
        Err(error) => Err(error).with_context(|| format!("could not finish {verb} {subject}")),
    }
}

fn hash_reader_counted(
    reader: impl Read,
    buffer: &mut [u8],
    max_bytes: Option<u64>,
) -> Result<(u64, String)> {
    copy_reader_hashed(reader, &mut io::sink(), buffer, max_bytes)
}

fn copy_reader_hashed(
    reader: impl Read,
    writer: impl Write,
    buffer: &mut [u8],
    max_bytes: Option<u64>,
) -> Result<(u64, String)> {
    let mut hasher = Sha256::new();
    let total = copy_stream(reader, writer, buffer, max_bytes, Some(&mut hasher))?;
    Ok((total, encode_sha256(hasher.finalize().as_ref())))
}

fn copy_stream(
    mut reader: impl Read,
    mut writer: impl Write,
    buffer: &mut [u8],
    max_bytes: Option<u64>,
    mut hasher: Option<&mut Sha256>,
) -> Result<u64> {
    ensure!(!buffer.is_empty(), "stream buffer must not be empty");
    let mut total = 0_u64;
    loop {
        let count = match reader.read(buffer) {
            Ok(0) => break,
            Ok(count) => count,
            Err(error) if error.kind() == io::ErrorKind::Interrupted => continue,
            Err(error) => return Err(error).context("could not read input stream"),
        };
        total = total
            .checked_add(count as u64)
            .context("stream size overflow")?;
        if let Some(limit) = max_bytes
            && total > limit
        {
            return Err(SizeLimitExceeded.into());
        }
        writer
            .write_all(&buffer[..count])
            .context("could not write destination stream")?;
        if let Some(hasher) = hasher.as_deref_mut() {
            hasher.update(&buffer[..count]);
        }
    }
    Ok(total)
}

fn encode_sha256(bytes: &[u8]) -> String {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    let mut encoded = String::with_capacity(bytes.len() * 2);
    for byte in bytes {
        encoded.push(char::from(HEX[usize::from(byte >> 4)]));
        encoded.push(char::from(HEX[usize::from(byte & 0x0f)]));
    }
    encoded
}

pub(crate) fn validate_sha256(value: &str) -> Result<()> {
    ensure!(
        value.len() == 64,
        "locked SHA-256 must contain 64 hexadecimal characters"
    );
    ensure!(
        value.bytes().all(|byte| byte.is_ascii_hexdigit()),
        "locked SHA-256 contains a non-hexadecimal character"
    );
    Ok(())
}

fn valid_cached_file(path: &Path, expected_sha256: &str) -> Result<Option<PathBuf>> {
    let metadata = match fs::symlink_metadata(path) {
        Ok(metadata) => metadata,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(error) => return Err(error).context("could not inspect cached archive"),
    };
    ensure!(
        !metadata.file_type().is_symlink(),
        "cached archive must not be a symbolic link"
    );
    ensure!(
        metadata.is_file(),
        "cached archive path is not a regular file"
    );
    if hash_file(path)? == expected_sha256 {
        return Ok(Some(
            dunce::canonicalize(path).context("could not resolve cached archive path")?,
        ));
    }
    fs::remove_file(path).context("could not remove corrupted cached archive")?;
    Ok(None)
}

fn prepare_directory(path: &Path) -> Result<PathBuf> {
    fs::create_dir_all(path).with_context(|| format!("could not create {}", path.display()))?;
    let resolved = dunce::canonicalize(path)
        .with_context(|| format!("could not resolve {}", path.display()))?;
    let metadata = fs::symlink_metadata(&resolved).context("could not inspect directory")?;
    ensure!(metadata.is_dir(), "cache path is not a directory");
    Ok(resolved)
}

fn validate_https_url(url: &str) -> Result<()> {
    let Some(authority) = url.strip_prefix("https://") else {
        bail!("locked tool URL must use HTTPS");
    };
    let host = authority.split(['/', '?', '#']).next().unwrap_or_default();
    ensure!(!host.is_empty(), "locked HTTPS URL has no host");
    ensure!(
        !host.contains('@'),
        "locked HTTPS URL must not contain user information"
    );
    ensure!(
        !url.chars().any(char::is_whitespace),
        "locked HTTPS URL contains whitespace"
    );
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::{
        copy_reader_exact, copy_reader_exact_hashed, copy_reader_hashed, hash_file,
        hash_reader_counted, hash_reader_exact, verified_archive,
    };
    use crate::process::{CommandOutput, CommandSpec, Runner};
    use anyhow::{Context, Result};
    use std::fs;
    use std::path::Path;

    const ARCHIVE: &[u8] = b"reviewed archive fixture";

    struct Download {
        bytes: &'static [u8],
        calls: usize,
    }

    impl Runner for Download {
        fn run(&mut self, spec: &CommandSpec) -> Result<CommandOutput> {
            let output = spec
                .args
                .windows(2)
                .find(|pair| pair[0] == "--output")
                .context("download command must select its output file")?;
            fs::write(Path::new(&output[1]), self.bytes)?;
            self.calls += 1;
            Ok(CommandOutput {
                code: Some(0),
                stdout: Vec::new(),
                stderr: Vec::new(),
            })
        }
    }

    #[test]
    fn cached_bytes_are_rehashed_and_corruption_is_replaced() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source = temporary.path().join("source");
        fs::write(&source, ARCHIVE)?;
        let digest = hash_file(&source)?;
        let cache = temporary.path().join("cache");
        fs::create_dir(&cache)?;
        let cached = cache.join(format!("{digest}.archive"));
        fs::copy(&source, &cached)?;
        let mut runner = Download {
            bytes: ARCHIVE,
            calls: 0,
        };
        let admitted = verified_archive(
            &mut runner,
            &cache,
            "https://example.invalid/tool",
            &digest,
            "file",
        )?;
        assert_eq!(hash_file(&admitted)?, digest);
        assert_eq!(runner.calls, 0);

        fs::write(&cached, b"changed after cache admission")?;
        let repaired = verified_archive(
            &mut runner,
            &cache,
            "https://example.invalid/tool",
            &digest,
            "file",
        )?;
        assert_eq!(hash_file(&repaired)?, digest);
        assert_eq!(runner.calls, 1);
        Ok(())
    }

    #[test]
    fn downloaded_bytes_with_wrong_hash_are_never_cached() -> Result<()> {
        let temporary = tempfile::tempdir()?;
        let source = temporary.path().join("source");
        fs::write(&source, ARCHIVE)?;
        let digest = hash_file(&source)?;
        let cache = temporary.path().join("cache");
        let mut runner = Download {
            bytes: b"unreviewed bytes",
            calls: 0,
        };
        assert!(
            verified_archive(
                &mut runner,
                &cache,
                "https://example.invalid/tool",
                &digest,
                "file"
            )
            .is_err()
        );
        assert_eq!(runner.calls, 1);
        assert!(!cache.join(format!("{digest}.archive")).exists());
        Ok(())
    }

    #[test]
    fn hash_reader_counted_tracks_bytes_and_enforces_limit() -> Result<()> {
        let mut buffer = [0_u8; 4];
        let (size, digest) = hash_reader_counted(&b"hello world"[..], &mut buffer, Some(11))?;
        assert_eq!(size, 11);
        assert_eq!(digest.len(), 64);
        assert!(hash_reader_counted(&b"hello world"[..], &mut buffer, Some(10)).is_err());
        let mut empty = [];
        assert!(hash_reader_counted(&b"hello world"[..], &mut empty, None).is_err());
        Ok(())
    }

    #[test]
    fn exact_hashing_reports_growth_and_truncation_as_changed() -> Result<()> {
        let mut buffer = [0_u8; 4];
        let expected = hash_reader_exact(&b"hello world"[..], &mut buffer, 11, "sample 'a.txt'")?;
        let mut copied = Vec::new();
        assert_eq!(
            copy_reader_exact_hashed(
                &b"hello world"[..],
                &mut copied,
                &mut buffer,
                11,
                "sample 'a.txt'",
                "archiving",
            )?,
            expected
        );
        assert_eq!(copied, b"hello world");

        let mut grown_out = Vec::new();
        let grown_err = copy_reader_exact_hashed(
            &b"hello world"[..],
            &mut grown_out,
            &mut buffer,
            10,
            "sample 'a.txt'",
            "archiving",
        )
        .err()
        .context("expected growth error")?;
        assert_eq!(
            grown_err.to_string(),
            "sample 'a.txt' changed while archiving"
        );
        assert_eq!(grown_out, b"hello wo");

        let shrunk_err = hash_reader_exact(&b"hello"[..], &mut buffer, 10, "sample 'a.txt'")
            .err()
            .context("expected truncation error")?;
        assert_eq!(
            shrunk_err.to_string(),
            "sample 'a.txt' changed while reading"
        );

        let mut plain_copied = Vec::new();
        copy_reader_exact(
            &b"hello world"[..],
            &mut plain_copied,
            &mut buffer,
            11,
            "sample 'a.txt'",
            "copying",
        )?;
        assert_eq!(plain_copied, b"hello world");
        let plain_err = copy_reader_exact(
            &b"hello"[..],
            &mut Vec::new(),
            &mut buffer,
            10,
            "sample 'a.txt'",
            "copying",
        )
        .err()
        .context("expected plain truncation error")?;
        assert_eq!(
            plain_err.to_string(),
            "sample 'a.txt' changed while copying"
        );
        Ok(())
    }

    #[test]
    fn copy_reader_hashed_retries_interrupted_and_stops_at_limit() -> Result<()> {
        struct InterruptedReader<'a> {
            data: &'a [u8],
            position: usize,
            interrupted: bool,
        }

        impl std::io::Read for InterruptedReader<'_> {
            fn read(&mut self, buf: &mut [u8]) -> std::io::Result<usize> {
                if !self.interrupted {
                    self.interrupted = true;
                    return Err(std::io::ErrorKind::Interrupted.into());
                }
                let remaining = &self.data[self.position..];
                let count = remaining.len().min(buf.len());
                buf[..count].copy_from_slice(&remaining[..count]);
                self.position += count;
                Ok(count)
            }
        }

        let mut buffer = [0_u8; 4];
        let mut copied = Vec::new();
        let reader = InterruptedReader {
            data: b"hello world",
            position: 0,
            interrupted: false,
        };
        let (size, digest) = copy_reader_hashed(reader, &mut copied, &mut buffer, Some(11))?;
        assert_eq!(copied, b"hello world");
        assert_eq!(size, 11);
        assert_eq!(
            digest,
            hash_reader_counted(&b"hello world"[..], &mut buffer, None)?.1
        );

        let mut partial = Vec::new();
        let err = copy_reader_hashed(&b"hello world"[..], &mut partial, &mut buffer, Some(10));
        assert!(err.is_err());
        assert_eq!(partial, b"hello wo");
        Ok(())
    }
}
