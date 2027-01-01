//! Trusted native dependency metadata, source assembly, and bundle validation.

mod assembly;
mod catalog;
mod filesystem;
mod types;
mod validation;

pub(super) const MAX_RECEIPT_BYTES: u64 = 4 * 1024 * 1024;

pub(super) use assembly::{authored_source_paths, copy_source_bundle};
pub(super) use filesystem::copy_file_exact;
#[cfg(test)]
pub(in crate::package) use filesystem::{RestorePermissions, create_directory_link};
pub(crate) use filesystem::{
    canonicalize_directory_nofollow, open_cursor_nofollow, open_directory_nofollow,
    open_regular_file_nofollow, open_relative_regular_file_nofollow_at,
};
pub(super) use validation::validate_source_bundle_manifest;
