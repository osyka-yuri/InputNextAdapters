//! Product package creation and static archive verification.

mod archive;
mod builder;
mod consumers;
mod dependencies;
mod inspect;
pub(crate) mod pe;
mod symbols;
mod types;

pub use builder::{PackageArgs, build_package};
pub use inspect::inspect_package_archive;
pub use types::{
    ConsumerEvidence, PackageExpectation, PackageKind, PackageMode, PackageReport,
    PackageReportEntry, PluginProbeEvidence, VerifiedPackage,
};

use dependencies::copy_file_exact;
#[cfg(test)]
use dependencies::{RestorePermissions, create_directory_link};
pub(crate) use dependencies::{
    canonicalize_directory_nofollow, open_cursor_nofollow, open_directory_nofollow,
    open_regular_file_nofollow, open_relative_regular_file_nofollow_at,
};
#[cfg(test)]
pub(crate) use symbols::CodeViewIdentity;
pub(crate) use symbols::{has_paired_symbols, verify_match};
