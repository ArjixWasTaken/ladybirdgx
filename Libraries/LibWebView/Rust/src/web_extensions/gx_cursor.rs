/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The cursor files of GX mods: Windows cursors (.cur), an icon directory whose entries hold their hotspots, and
//! animated cursors (.ani), a RIFF file of such cursors with the time that each step of the animation shows. The bytes
//! come from mods, so every size and offset is checked, and each file may hold only so much.

/// The cursor types of GX mods, as Chromium names them, that a cursor of a mod may be for.
pub const GX_CURSOR_KINDS: &[&str] = &[
    "POINTER",
    "HAND",
    "I_BEAM",
    "VERTICAL_TEXT",
    "CELL",
    "CROSS",
    "CONTEXT_MENU",
    "HELP",
    "WAIT",
    "PROGRESS",
    "ALIAS",
    "COPY",
    "MOVE",
    "NO_DROP",
    "NOT_ALLOWED",
    "GRAB",
    "GRABBING",
    "ZOOM_IN",
    "ZOOM_OUT",
    "COLUMN_RESIZE",
    "ROW_RESIZE",
    "NORTH_RESIZE",
    "EAST_RESIZE",
    "SOUTH_RESIZE",
    "WEST_RESIZE",
    "NORTH_EAST_RESIZE",
    "NORTH_WEST_RESIZE",
    "SOUTH_EAST_RESIZE",
    "SOUTH_WEST_RESIZE",
    "NORTH_SOUTH_RESIZE",
    "EAST_WEST_RESIZE",
    "NORTH_EAST_SOUTH_WEST_RESIZE",
    "NORTH_WEST_SOUTH_EAST_RESIZE",
    "NORTH_SOUTH_NO_RESIZE",
    "EAST_WEST_NO_RESIZE",
    "NORTH_EAST_SOUTH_WEST_NO_RESIZE",
    "NORTH_WEST_SOUTH_EAST_NO_RESIZE",
    "MIDDLE_PANNING",
    "MIDDLE_PANNING_HORIZONTAL",
    "MIDDLE_PANNING_VERTICAL",
    "NORTH_PANNING",
    "EAST_PANNING",
    "SOUTH_PANNING",
    "WEST_PANNING",
    "NORTH_EAST_PANNING",
    "NORTH_WEST_PANNING",
    "SOUTH_EAST_PANNING",
    "SOUTH_WEST_PANNING",
];

/// The longest cursor file that the browser reads.
pub const MAX_CURSOR_FILE_LENGTH: usize = 1024 * 1024;
/// The most steps of an animated cursor, of which those after are left out.
const MAX_STEPS: usize = 64;
/// The most frames of an animated cursor.
const MAX_FRAMES: usize = 64;
/// The most images of a frame, one for each size, of which the largest are kept.
const MAX_IMAGES_PER_FRAME: usize = 8;

const ICON_TYPE_ICO: u16 = 1;
const ICON_TYPE_CUR: u16 = 2;
const ICONDIR_SIZE: usize = 6;
const ICONDIRENTRY_SIZE: usize = 16;
// The steps of an animated cursor are timed in jiffies, sixtieths of a second.
const JIFFIES_PER_SECOND: u32 = 60;

/// An image of a frame of a cursor, at one size, as an icon file of that image alone, which an ICO decoder reads.
#[derive(Clone, Debug, PartialEq)]
pub struct CursorImage {
    pub width: u32,
    pub height: u32,
    pub hotspot_x: u16,
    pub hotspot_y: u16,
    pub ico: Vec<u8>,
}

/// A step of the animation of a cursor: the frame that it shows, and for how long.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct CursorStep {
    pub frame: usize,
    pub duration_ms: u32,
}

/// A cursor: its frames, each of images of the sizes that it comes in, and the steps of its animation, of which a still
/// cursor has one.
#[derive(Clone, Debug, PartialEq)]
pub struct ParsedCursor {
    pub frames: Vec<Vec<CursorImage>>,
    pub steps: Vec<CursorStep>,
}

fn read_u16(data: &[u8], offset: usize) -> Option<u16> {
    Some(u16::from_le_bytes(*data.get(offset..)?.first_chunk()?))
}

fn read_u32(data: &[u8], offset: usize) -> Option<u32> {
    Some(u32::from_le_bytes(*data.get(offset..)?.first_chunk()?))
}

/// The cursor in the bytes of a .cur or .ani file, or why it is not one.
pub fn parse_cursor(data: &[u8]) -> Result<ParsedCursor, &'static str> {
    if data.len() > MAX_CURSOR_FILE_LENGTH {
        return Err("The cursor file is longer than 1 MiB");
    }
    if data.starts_with(b"RIFF") {
        return parse_animated_cursor(data);
    }
    Ok(ParsedCursor {
        frames: vec![parse_icon_directory(data)?],
        steps: vec![CursorStep {
            frame: 0,
            duration_ms: 0,
        }],
    })
}

// The images of a cursor (or an icon, whose hotspot is its top left corner), each rewrapped as an icon file of its own.
fn parse_icon_directory(data: &[u8]) -> Result<Vec<CursorImage>, &'static str> {
    const NOT_A_CURSOR: &str = "The file is not a cursor";
    if read_u16(data, 0).ok_or(NOT_A_CURSOR)? != 0 {
        return Err(NOT_A_CURSOR);
    }
    let kind = read_u16(data, 2).ok_or(NOT_A_CURSOR)?;
    if kind != ICON_TYPE_CUR && kind != ICON_TYPE_ICO {
        return Err(NOT_A_CURSOR);
    }
    let count = usize::from(read_u16(data, 4).ok_or(NOT_A_CURSOR)?);
    if count == 0 {
        return Err("The cursor has no image");
    }

    let mut images = Vec::new();
    for index in 0..count {
        let entry_offset = ICONDIR_SIZE + index * ICONDIRENTRY_SIZE;
        let entry = data
            .get(entry_offset..entry_offset + ICONDIRENTRY_SIZE)
            .ok_or("The cursor's directory is cut short")?;
        // A width or height of 0 means 256.
        let width = if entry[0] == 0 { 256 } else { u32::from(entry[0]) };
        let height = if entry[1] == 0 { 256 } else { u32::from(entry[1]) };
        let (hotspot_x, hotspot_y) = if kind == ICON_TYPE_CUR {
            (read_u16(entry, 4).unwrap_or(0), read_u16(entry, 6).unwrap_or(0))
        } else {
            (0, 0)
        };
        let size = read_u32(entry, 8).ok_or(NOT_A_CURSOR)? as usize;
        let offset = read_u32(entry, 12).ok_or(NOT_A_CURSOR)? as usize;
        let image = offset
            .checked_add(size)
            .and_then(|end| data.get(offset..end))
            .ok_or("An image of the cursor lies outside the file")?;
        if image.is_empty() {
            return Err("An image of the cursor is empty");
        }

        // The image as an icon file of it alone: the directory, its entry pointing just past it, and the image.
        let mut ico = Vec::with_capacity(ICONDIR_SIZE + ICONDIRENTRY_SIZE + image.len());
        ico.extend_from_slice(&0u16.to_le_bytes());
        ico.extend_from_slice(&ICON_TYPE_ICO.to_le_bytes());
        ico.extend_from_slice(&1u16.to_le_bytes());
        ico.extend_from_slice(&entry[..4]);
        ico.extend_from_slice(&1u16.to_le_bytes());
        ico.extend_from_slice(&32u16.to_le_bytes());
        ico.extend_from_slice(&(image.len() as u32).to_le_bytes());
        ico.extend_from_slice(&((ICONDIR_SIZE + ICONDIRENTRY_SIZE) as u32).to_le_bytes());
        ico.extend_from_slice(image);

        images.push(CursorImage {
            width,
            height,
            hotspot_x: hotspot_x.min(width.saturating_sub(1) as u16),
            hotspot_y: hotspot_y.min(height.saturating_sub(1) as u16),
            ico,
        });
    }

    // NB: The client picks among the sizes, of which the largest serve screens of every density.
    images.sort_by_key(|image| std::cmp::Reverse(image.width * image.height));
    images.truncate(MAX_IMAGES_PER_FRAME);
    Ok(images)
}

// A chunk of a RIFF file: its four-character ID and its data.
type RiffChunk<'a> = ([u8; 4], &'a [u8]);

// The chunks of a RIFF list.
fn riff_chunks(mut data: &[u8]) -> Result<Vec<RiffChunk<'_>>, &'static str> {
    let mut chunks = Vec::new();
    while data.len() >= 8 {
        let id: [u8; 4] = data[..4].try_into().expect("four bytes");
        let size = read_u32(data, 4).ok_or("A chunk of the animated cursor is cut short")? as usize;
        let body = data
            .get(
                8..8usize
                    .checked_add(size)
                    .ok_or("A chunk of the animated cursor is too long")?,
            )
            .ok_or("A chunk of the animated cursor lies outside the file")?;
        chunks.push((id, body));
        // Chunks start at even offsets.
        let next = 8 + size + (size & 1);
        data = data.get(next..).unwrap_or(&[]);
    }
    Ok(chunks)
}

fn parse_animated_cursor(data: &[u8]) -> Result<ParsedCursor, &'static str> {
    if data.get(8..12) != Some(b"ACON") {
        return Err("The file is not an animated cursor");
    }
    let declared = read_u32(data, 4).ok_or("The animated cursor is cut short")? as usize;
    let body = data
        .get(12..8usize.saturating_add(declared).min(data.len()))
        .ok_or("The animated cursor is cut short")?;

    let mut header = None;
    let mut rates = None;
    let mut sequence = None;
    let mut frames = Vec::new();
    for (id, chunk) in riff_chunks(body)? {
        match &id {
            b"anih" => header = Some(chunk),
            b"rate" => rates = Some(chunk),
            b"seq " => sequence = Some(chunk),
            b"LIST" if chunk.starts_with(b"fram") => {
                for (frame_id, frame) in riff_chunks(&chunk[4..])? {
                    if &frame_id != b"icon" {
                        continue;
                    }
                    if frames.len() == MAX_FRAMES {
                        return Err("The animated cursor has more than 64 frames");
                    }
                    frames.push(parse_icon_directory(frame)?);
                }
            }
            _ => {}
        }
    }

    let header = header.ok_or("The animated cursor has no header")?;
    let frame_count = read_u32(header, 4).ok_or("The animated cursor's header is cut short")? as usize;
    let step_count = read_u32(header, 8).ok_or("The animated cursor's header is cut short")? as usize;
    let default_rate = read_u32(header, 28).ok_or("The animated cursor's header is cut short")?;
    let attributes = read_u32(header, 32).ok_or("The animated cursor's header is cut short")?;
    // NB: Without this flag, the frames are raw bitmaps rather than cursors, which no mod is seen to use.
    if attributes & 1 == 0 {
        return Err("The frames of the animated cursor are not cursors");
    }
    if frames.is_empty() || frame_count != frames.len() {
        return Err("The animated cursor does not have the frames that its header gives");
    }

    let word = |chunk: Option<&[u8]>, index: usize| chunk.and_then(|chunk| read_u32(chunk, index * 4));
    let step_count = if sequence.is_some() || rates.is_some() {
        step_count
    } else {
        frame_count
    };
    let mut steps = Vec::new();
    for index in 0..step_count.min(MAX_STEPS) {
        let frame = match sequence {
            Some(_) => word(sequence, index).ok_or("The sequence of the animated cursor is cut short")? as usize,
            None => index,
        };
        if frame >= frames.len() {
            return Err("A step of the animated cursor shows a frame it does not have");
        }
        let jiffies = word(rates, index).unwrap_or(default_rate).max(1);
        steps.push(CursorStep {
            frame,
            duration_ms: jiffies.saturating_mul(1000) / JIFFIES_PER_SECOND,
        });
    }
    if steps.is_empty() {
        return Err("The animated cursor has no steps");
    }
    Ok(ParsedCursor { frames, steps })
}

#[cfg(test)]
mod tests {
    use super::*;

    const PNG_SIGNATURE: &[u8] = b"\x89PNG\r\n\x1a\nimage";

    // A cursor file with images of the sizes, each with the hotspot, of the bytes given.
    fn cursor(images: &[(u8, u16, u16, &[u8])]) -> Vec<u8> {
        let mut data = Vec::new();
        data.extend_from_slice(&0u16.to_le_bytes());
        data.extend_from_slice(&ICON_TYPE_CUR.to_le_bytes());
        data.extend_from_slice(&(images.len() as u16).to_le_bytes());
        let mut offset = ICONDIR_SIZE + images.len() * ICONDIRENTRY_SIZE;
        for (size, x, y, bytes) in images {
            data.extend_from_slice(&[*size, *size, 0, 0]);
            data.extend_from_slice(&x.to_le_bytes());
            data.extend_from_slice(&y.to_le_bytes());
            data.extend_from_slice(&(bytes.len() as u32).to_le_bytes());
            data.extend_from_slice(&(offset as u32).to_le_bytes());
            offset += bytes.len();
        }
        for (_, _, _, bytes) in images {
            data.extend_from_slice(bytes);
        }
        data
    }

    fn chunk(id: &[u8; 4], body: &[u8]) -> Vec<u8> {
        let mut data = id.to_vec();
        data.extend_from_slice(&(body.len() as u32).to_le_bytes());
        data.extend_from_slice(body);
        if body.len() % 2 == 1 {
            data.push(0);
        }
        data
    }

    fn words(values: &[u32]) -> Vec<u8> {
        values.iter().flat_map(|value| value.to_le_bytes()).collect()
    }

    fn animated(frames: &[Vec<u8>], steps: u32, rate: u32, rates: Option<&[u32]>, sequence: Option<&[u32]>) -> Vec<u8> {
        let attributes = 1 | if sequence.is_some() { 2 } else { 0 };
        let mut body = b"ACON".to_vec();
        body.extend(chunk(
            b"anih",
            &words(&[36, frames.len() as u32, steps, 0, 0, 0, 0, rate, attributes]),
        ));
        if let Some(rates) = rates {
            body.extend(chunk(b"rate", &words(rates)));
        }
        if let Some(sequence) = sequence {
            body.extend(chunk(b"seq ", &words(sequence)));
        }
        let mut list = b"fram".to_vec();
        for frame in frames {
            list.extend(chunk(b"icon", frame));
        }
        body.extend(chunk(b"LIST", &list));
        let mut data = b"RIFF".to_vec();
        data.extend_from_slice(&(body.len() as u32).to_le_bytes());
        data.extend(body);
        data
    }

    #[test]
    fn a_cursor_has_its_images_largest_first_with_their_hotspots() {
        let data = cursor(&[(32, 3, 4, PNG_SIGNATURE), (0, 30, 40, b"dib")]);
        let parsed = parse_cursor(&data).unwrap();
        assert_eq!(
            parsed.steps,
            vec![CursorStep {
                frame: 0,
                duration_ms: 0
            }]
        );
        let images = &parsed.frames[0];
        assert_eq!(
            (images[0].width, images[0].hotspot_x, images[0].hotspot_y),
            (256, 30, 40)
        );
        assert_eq!((images[1].width, images[1].hotspot_x, images[1].hotspot_y), (32, 3, 4));

        // Each image is an icon file of its own, of which the decoder reads the one entry.
        let ico = &images[1].ico;
        assert_eq!(read_u16(ico, 2), Some(ICON_TYPE_ICO));
        assert_eq!(read_u16(ico, 4), Some(1));
        assert_eq!(read_u32(ico, 14), Some(PNG_SIGNATURE.len() as u32));
        assert_eq!(&ico[read_u32(ico, 18).unwrap() as usize..], PNG_SIGNATURE);
    }

    #[test]
    fn a_hotspot_outside_its_image_is_kept_inside() {
        let parsed = parse_cursor(&cursor(&[(32, 500, 32, b"dib")])).unwrap();
        assert_eq!((parsed.frames[0][0].hotspot_x, parsed.frames[0][0].hotspot_y), (31, 31));
    }

    #[test]
    fn an_animated_cursor_steps_through_its_sequence_at_its_rates() {
        let first = cursor(&[(32, 1, 1, b"one")]);
        let second = cursor(&[(32, 2, 2, b"two")]);
        let data = animated(
            &[first.clone(), second.clone()],
            3,
            6,
            Some(&[6, 12, 3]),
            Some(&[1, 0, 1]),
        );
        let parsed = parse_cursor(&data).unwrap();
        assert_eq!(parsed.frames.len(), 2);
        assert_eq!(parsed.frames[1][0].hotspot_x, 2);
        assert_eq!(
            parsed.steps,
            vec![
                CursorStep {
                    frame: 1,
                    duration_ms: 100
                },
                CursorStep {
                    frame: 0,
                    duration_ms: 200
                },
                CursorStep {
                    frame: 1,
                    duration_ms: 50
                },
            ]
        );

        // Without a sequence or rates, each frame shows in turn at the header's rate.
        let parsed = parse_cursor(&animated(&[first, second], 2, 30, None, None)).unwrap();
        assert_eq!(
            parsed.steps,
            vec![
                CursorStep {
                    frame: 0,
                    duration_ms: 500
                },
                CursorStep {
                    frame: 1,
                    duration_ms: 500
                },
            ]
        );
    }

    #[test]
    fn broken_cursors_are_refused() {
        // Not a cursor at all, or no image.
        assert!(parse_cursor(b"GIF89a").is_err());
        assert!(parse_cursor(&cursor(&[])).is_err());
        // An image that lies past the end of the file.
        let mut data = cursor(&[(32, 0, 0, b"dib")]);
        data.truncate(data.len() - 1);
        assert!(parse_cursor(&data).is_err());
        // A directory that claims more entries than it has.
        let mut data = cursor(&[(32, 0, 0, b"dib")]);
        data[4] = 9;
        assert!(parse_cursor(&data).is_err());
        // An animated cursor whose sequence shows a frame that it does not have, or whose header lies about its frames.
        let frame = cursor(&[(32, 0, 0, b"dib")]);
        assert!(parse_cursor(&animated(std::slice::from_ref(&frame), 1, 6, None, Some(&[3]))).is_err());
        let mut data = animated(std::slice::from_ref(&frame), 1, 6, None, None);
        let frames_offset = 12 + 8 + 4;
        data[frames_offset] = 2;
        assert!(parse_cursor(&data).is_err());
        // A chunk longer than the file.
        let mut data = animated(&[frame], 1, 6, None, None);
        let anih_size_offset = 12 + 4;
        data[anih_size_offset + 3] = 0x7f;
        assert!(parse_cursor(&data).is_err());
        // A file longer than the browser reads.
        assert!(parse_cursor(&vec![0; MAX_CURSOR_FILE_LENGTH + 1]).is_err());
    }
}
