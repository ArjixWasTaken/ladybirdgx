/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The CRX3 format of a packed Chromium extension, which is a header and then a ZIP archive whose offsets count from
//! where the archive starts, not from where the file does. Opera GX mods come in it.
//!
//! https://source.chromium.org/chromium/chromium/src/+/main:components/crx_file/crx3.proto

use super::zip_archive::ArchiveError;

/// What a CRX file starts with.
const MAGIC: &[u8; 4] = b"Cr24";
/// The length of the magic, the version and the length of the header that follows them.
const PREFIX_LENGTH: usize = 12;
/// The longest header that the browser skips. Chromium's are a few kilobytes, of keys and signatures.
const MAX_HEADER_LENGTH: usize = 1024 * 1024;

/// Whether the bytes are those of a CRX file, of whatever version.
pub fn is_crx(bytes: &[u8]) -> bool {
    bytes.starts_with(MAGIC)
}

/// Gives the ZIP archive of a packed extension: the bytes as they are if they are not a CRX file, or the archive that
/// follows the header of a CRX3 file.
// FIXME: Check the signatures of the header against its public keys and its CRX ID, once the browser knows whose
//        signatures it trusts. Until then, a CRX file is trusted as a ZIP archive is.
pub fn zip_bytes_of_package(mut bytes: Vec<u8>) -> Result<Vec<u8>, ArchiveError> {
    if !is_crx(&bytes) {
        return Ok(bytes);
    }
    let u32_at = |offset: usize| -> Option<u32> {
        let field = bytes.get(offset..offset + 4)?;
        Some(u32::from_le_bytes(field.try_into().ok()?))
    };
    let version = u32_at(4).ok_or(ArchiveError::Invalid("the CRX header is truncated"))?;
    match version {
        3 => {}
        2 => return Err(ArchiveError::Unsupported("the CRX2 format")),
        _ => return Err(ArchiveError::Unsupported("a CRX version other than 3")),
    }
    let header_length = u32_at(8).ok_or(ArchiveError::Invalid("the CRX header is truncated"))? as usize;
    if header_length > MAX_HEADER_LENGTH {
        return Err(ArchiveError::TooLarge(
            "the CRX header is longer than the browser reads",
        ));
    }
    let archive_start = PREFIX_LENGTH
        .checked_add(header_length)
        .filter(|&start| start <= bytes.len())
        .ok_or(ArchiveError::Invalid("the CRX header is longer than the file"))?;
    bytes.drain(..archive_start);
    Ok(bytes)
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;
    use crate::web_extensions::zip_archive::ZipArchive;
    use crate::web_extensions::zip_archive::tests::{TestEntry, archive_of};

    /// Wraps the archive in a CRX3 file whose header is the given bytes.
    pub(crate) fn crx3_of(header: &[u8], archive: &[u8]) -> Vec<u8> {
        let mut bytes = MAGIC.to_vec();
        bytes.extend(3u32.to_le_bytes());
        bytes.extend((header.len() as u32).to_le_bytes());
        bytes.extend(header);
        bytes.extend(archive);
        bytes
    }

    fn crx_with(version: u32, header_length: u32, rest: &[u8]) -> Vec<u8> {
        let mut bytes = MAGIC.to_vec();
        bytes.extend(version.to_le_bytes());
        bytes.extend(header_length.to_le_bytes());
        bytes.extend(rest);
        bytes
    }

    #[test]
    fn the_archive_of_a_crx3_file_is_what_follows_its_header() {
        let archive = archive_of(&[TestEntry::new("manifest.json", b"{}", true)]);
        let bytes = zip_bytes_of_package(crx3_of(&[0x12; 2164], &archive)).unwrap();
        assert_eq!(bytes, archive);
        let archive = ZipArchive::new(bytes).unwrap();
        assert_eq!(archive.read("manifest.json").unwrap().unwrap(), b"{}");
    }

    #[test]
    fn bytes_that_are_not_a_crx_file_are_left_as_they_are() {
        let archive = archive_of(&[TestEntry::new("manifest.json", b"{}", false)]);
        assert_eq!(zip_bytes_of_package(archive.clone()).unwrap(), archive);
        assert_eq!(zip_bytes_of_package(Vec::new()).unwrap(), Vec::<u8>::new());
    }

    #[test]
    fn other_crx_versions_are_refused() {
        assert!(matches!(
            zip_bytes_of_package(crx_with(2, 0, b"")),
            Err(ArchiveError::Unsupported(_))
        ));
        assert!(matches!(
            zip_bytes_of_package(crx_with(4, 0, b"")),
            Err(ArchiveError::Unsupported(_))
        ));
    }

    #[test]
    fn a_header_that_does_not_fit_is_refused() {
        assert!(matches!(
            zip_bytes_of_package(b"Cr24\x03\x00".to_vec()),
            Err(ArchiveError::Invalid(_))
        ));
        assert!(matches!(
            zip_bytes_of_package(crx_with(3, 9, b"12345678")),
            Err(ArchiveError::Invalid(_))
        ));
        assert!(matches!(
            zip_bytes_of_package(crx_with(3, u32::MAX, b"")),
            Err(ArchiveError::TooLarge(_))
        ));
        assert_eq!(
            zip_bytes_of_package(crx_with(3, 8, b"12345678")).unwrap(),
            Vec::<u8>::new()
        );
    }
}
