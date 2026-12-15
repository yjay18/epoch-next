/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use std::io;

pub const MAX_BYTES: usize = 10 * 1024 * 1024;

fn invalid() -> io::Error {
    io::Error::new(io::ErrorKind::InvalidInput, "Invalid image")
}

fn dimensions(width: u32, height: u32) -> io::Result<()> {
    if width == 0 || height == 0 || u64::from(width) * u64::from(height) > 40_000_000 {
        return Err(invalid());
    }
    Ok(())
}

pub fn strip(bytes: &[u8]) -> io::Result<(&'static str, Vec<u8>)> {
    strip_with_limit(bytes, MAX_BYTES)
}

pub fn strip_with_limit(bytes: &[u8], limit: usize) -> io::Result<(&'static str, Vec<u8>)> {
    if bytes.len() > limit {
        return Err(invalid());
    }
    if bytes.starts_with(b"\x89PNG\r\n\x1a\n") {
        return Ok(("png", png(bytes)?));
    }
    if bytes.starts_with(b"\xff\xd8") {
        return Ok(("jpg", jpeg(bytes)?));
    }
    if bytes.starts_with(b"RIFF") && bytes.get(8..12) == Some(b"WEBP") {
        return Ok(("webp", webp(bytes)?));
    }
    if bytes.starts_with(b"GIF87a") || bytes.starts_with(b"GIF89a") {
        return Ok(("gif", gif(bytes)?));
    }
    Err(invalid())
}

fn png(bytes: &[u8]) -> io::Result<Vec<u8>> {
    let mut out = bytes[..8].to_vec();
    let mut rest = &bytes[8..];
    if rest.get(..8) != Some(b"\0\0\0\rIHDR") {
        return Err(invalid());
    }
    let size = rest.get(8..16).ok_or_else(invalid)?;
    dimensions(
        u32::from_be_bytes(size[..4].try_into().unwrap()),
        u32::from_be_bytes(size[4..].try_into().unwrap()),
    )?;
    let mut image_data = false;
    while let Some(header) = rest.get(..8) {
        let length = u32::from_be_bytes(header[..4].try_into().unwrap()) as usize;
        let part = rest
            .get(..length.checked_add(12).ok_or_else(invalid)?)
            .ok_or_else(invalid)?;
        let kind = &header[4..];
        if matches!(
            kind,
            b"IHDR"
                | b"PLTE"
                | b"IDAT"
                | b"IEND"
                | b"tRNS"
                | b"gAMA"
                | b"cHRM"
                | b"sRGB"
                | b"iCCP"
                | b"acTL"
                | b"fcTL"
                | b"fdAT"
        ) {
            out.extend_from_slice(part);
        }
        image_data |= kind == b"IDAT";
        rest = &rest[part.len()..];
        if image_data && kind == b"IEND" && length == 0 {
            return Ok(out);
        }
    }
    Err(invalid())
}

fn orientation(segment: &[u8]) -> Option<u8> {
    let tiff = segment.strip_prefix(b"Exif\0\0")?;
    let little = match tiff.get(..4)? {
        b"II\x2a\0" => true,
        b"MM\0\x2a" => false,
        _ => return None,
    };
    let short = |b: &[u8]| {
        let v = [b[0], b[1]];
        if little {
            u16::from_le_bytes(v)
        } else {
            u16::from_be_bytes(v)
        }
    };
    let word = |b: &[u8]| {
        let v = [b[0], b[1], b[2], b[3]];
        if little {
            u32::from_le_bytes(v)
        } else {
            u32::from_be_bytes(v)
        }
    };
    let directory = tiff.get(word(tiff.get(4..8)?) as usize..)?;
    let count = short(directory.get(..2)?) as usize;
    for entry in directory.get(2..2 + 12 * count)?.as_chunks::<12>().0 {
        if short(entry) == 0x112 && short(&entry[2..]) == 3 && word(&entry[4..]) == 1 {
            let value = short(&entry[8..]);
            return (1..=8).contains(&value).then_some(value as u8);
        }
    }
    None
}

fn jpeg(bytes: &[u8]) -> io::Result<Vec<u8>> {
    let mut out = bytes[..2].to_vec();
    let mut pos = 2;
    let mut has_size = false;
    let mut scan = false;
    let mut has_scan = false;
    while pos < bytes.len() {
        let start = pos;
        if bytes[pos] != 0xff {
            if !scan {
                return Err(invalid());
            }
            pos += 1;
            while pos < bytes.len() && bytes[pos] != 0xff {
                pos += 1;
            }
            out.extend_from_slice(&bytes[start..pos]);
            continue;
        }
        while bytes.get(pos) == Some(&0xff) {
            pos += 1;
        }
        let marker = *bytes.get(pos).ok_or_else(invalid)?;
        pos += 1;
        if scan && matches!(marker, 0x00 | 0xd0..=0xd7) {
            out.extend_from_slice(&bytes[start..pos]);
            continue;
        }
        if marker == 0xd9 && has_size && has_scan {
            out.extend_from_slice(&[0xff, 0xd9]);
            return Ok(out);
        }
        let length = u16::from_be_bytes(bytes.get(pos..pos + 2).ok_or_else(invalid)?.try_into().unwrap()) as usize;
        if length < 2 {
            return Err(invalid());
        }
        let segment = bytes.get(pos + 2..pos + length).ok_or_else(invalid)?;
        if matches!(marker, 0xc0..=0xc3 | 0xc5..=0xc7 | 0xc9..=0xcb | 0xcd..=0xcf) {
            let size = segment.get(1..5).ok_or_else(invalid)?;
            dimensions(
                u16::from_be_bytes(size[2..].try_into().unwrap()).into(),
                u16::from_be_bytes(size[..2].try_into().unwrap()).into(),
            )?;
            has_size = true;
        }
        pos += length;
        scan = marker == 0xda;
        has_scan |= scan;
        let keep_app = matches!(marker, 0xe0) && segment.starts_with(b"JFIF\0")
            || marker == 0xe2 && segment.starts_with(b"ICC_PROFILE\0")
            || marker == 0xee && segment.starts_with(b"Adobe");
        if marker == 0xe1
            && let Some(value) = orientation(segment) {
                // Emit a fresh, single-entry TIFF directory with no linked IFDs.
                out.extend_from_slice(b"\xff\xe1\0\x22Exif\0\0MM\0\x2a\0\0\0\x08\0\x01\x01\x12\0\x03\0\0\0\x01\0");
                out.extend_from_slice(&[value, 0, 0, 0, 0, 0, 0]);
            }
        if keep_app || !matches!(marker, 0xe0..=0xef | 0xfe) {
            out.extend_from_slice(&bytes[start..pos]);
        }
    }
    Err(invalid())
}

fn webp(bytes: &[u8]) -> io::Result<Vec<u8>> {
    let mut out = bytes[..12].to_vec();
    let mut rest = &bytes[12..];
    let mut has_image = false;
    while let Some(header) = rest.get(..8) {
        let size = u32::from_le_bytes(header[4..].try_into().unwrap()) as usize;
        let part = rest.get(..8 + size + size % 2).ok_or_else(invalid)?;
        let data = &part[8..8 + size];
        let number = |bytes: &[u8]| u32::from_le_bytes([bytes[0], bytes[1], bytes[2], 0]);
        match &header[..4] {
            b"VP8X" if size == 10 => {
                dimensions(1 + number(&data[4..7]), 1 + number(&data[7..10]))?;
                let offset = out.len();
                out.extend_from_slice(part);
                out[offset + 8] &= !0x0c;
            }
            b"VP8L" if size >= 5 && data[0] == 0x2f => {
                let size = u32::from_le_bytes(data[1..5].try_into().unwrap());
                dimensions(1 + (size & 0x3fff), 1 + ((size >> 14) & 0x3fff))?;
                out.extend_from_slice(part);
                has_image = true;
            }
            b"VP8 " if size >= 10 && data[3..6] == [0x9d, 1, 0x2a] => {
                let side = |i| u32::from(u16::from_le_bytes([data[i], data[i + 1]]) & 0x3fff);
                dimensions(side(6), side(8))?;
                out.extend_from_slice(part);
                has_image = true;
            }
            b"ANMF" if size >= 16 => {
                dimensions(1 + number(&data[6..9]), 1 + number(&data[9..12]))?;
                // Frame payloads also contain chunks. Accept only picture data and alpha.
                let mut frame = &data[16..];
                while let Some(header) = frame.get(..8) {
                    if !matches!(&header[..4], b"ALPH" | b"VP8 " | b"VP8L") {
                        return Err(invalid());
                    }
                    let n = u32::from_le_bytes(header[4..].try_into().unwrap()) as usize;
                    frame = frame.get(8 + n + n % 2..).ok_or_else(invalid)?;
                }
                if !frame.is_empty() {
                    return Err(invalid());
                }
                out.extend_from_slice(part);
                has_image = true;
            }
            b"ALPH" | b"ANIM" | b"ICCP" => out.extend_from_slice(part),
            _ => {}
        }
        rest = &rest[part.len()..];
    }
    if !has_image || !rest.is_empty() {
        return Err(invalid());
    }
    let size = (out.len() - 8) as u32;
    out[4..8].copy_from_slice(&size.to_le_bytes());
    Ok(out)
}

fn gif(bytes: &[u8]) -> io::Result<Vec<u8>> {
    let header = bytes.get(..13).ok_or_else(invalid)?;
    let side = |i| u32::from(u16::from_le_bytes([header[i], header[i + 1]]));
    dimensions(side(6), side(8))?;
    let table_size = |flags: u8| if flags & 0x80 == 0 { 0 } else { 3 * (2 << (flags & 7)) };
    let mut pos = 13 + table_size(header[10]);
    let mut out = bytes.get(..pos).ok_or_else(invalid)?.to_vec();
    let mut has_image = false;
    while let Some(&label) = bytes.get(pos) {
        let start = pos;
        let keep = match label {
            0x3b if has_image => {
                out.push(label);
                return Ok(out);
            }
            0x2c => {
                let descriptor = bytes.get(pos..pos + 10).ok_or_else(invalid)?;
                let side = |i| u32::from(u16::from_le_bytes([descriptor[i], descriptor[i + 1]]));
                dimensions(side(5), side(7))?;
                pos += 11 + table_size(descriptor[9]);
                has_image = true;
                true
            }
            0x21 => {
                let extension = *bytes.get(pos + 1).ok_or_else(invalid)?;
                pos += 2;
                extension == 0xf9 || extension == 0xff && bytes.get(pos..pos + 12) == Some(b"\x0bNETSCAPE2.0")
            }
            _ => return Err(invalid()),
        };
        loop {
            let size = *bytes.get(pos).ok_or_else(invalid)? as usize;
            pos += size + 1;
            if size == 0 {
                break;
            }
        }
        if keep {
            out.extend_from_slice(&bytes[start..pos]);
        }
    }
    Err(invalid())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn chunk(png: &mut Vec<u8>, kind: &[u8; 4], bytes: &[u8]) {
        png.extend_from_slice(&(bytes.len() as u32).to_be_bytes());
        png.extend_from_slice(kind);
        png.extend_from_slice(bytes);
        let mut crc = !0u32;
        for byte in kind.iter().chain(bytes) {
            crc ^= u32::from(*byte);
            for _ in 0..8 {
                crc = (crc >> 1) ^ (0xedb88320 & 0u32.wrapping_sub(crc & 1));
            }
        }
        png.extend_from_slice(&(!crc).to_be_bytes());
    }

    #[test]
    fn removes_png_text_and_checks_limits() {
        let mut png = b"\x89PNG\r\n\x1a\n".to_vec();
        chunk(&mut png, b"IHDR", &[0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0]);
        let header = png.clone();
        chunk(&mut png, b"tEXt", b"Comment\0private");
        let mut image = Vec::new();
        chunk(&mut image, b"IDAT", &[]);
        chunk(&mut image, b"IEND", &[]);
        png.extend_from_slice(&image);
        assert_eq!(
            strip(&png).unwrap(),
            ("png", [header.as_slice(), image.as_slice()].concat())
        );
        let mut oversized = png[..33].to_vec();
        chunk(&mut oversized, b"tEXt", &vec![b'x'; MAX_BYTES]);
        oversized.extend_from_slice(&image);
        assert!(strip(&oversized).is_err());
        assert!(strip_with_limit(&oversized, crate::drawings::EXPORT_PNG_BYTES).is_ok());
        png[16..20].copy_from_slice(&40_000_001u32.to_be_bytes());
        assert!(strip(&png).is_err());
    }

    #[test]
    fn keeps_only_orientation_from_photo_exif() {
        let photo = include_bytes!("../tests/fixtures/orientation-gps.jpg");
        let (_, clean) = strip(photo).unwrap();
        let start = clean.windows(6).position(|w| w == b"Exif\0\0").unwrap();
        assert_eq!(&clean[start - 4..start], &[0xff, 0xe1, 0, 34]);
        assert_eq!(orientation(&clean[start..start + 32]), Some(6));
        assert_eq!(&clean[start + 14..start + 16], &[0, 1]);
        assert_eq!(&clean[start + 28..start + 32], &[0; 4]);
        assert_eq!(strip(&clean).unwrap().1, clean);
    }

    #[test]
    fn removes_jpeg_exif_gps_segment() {
        let mut jpeg = vec![0xff, 0xd8, 0xff, 0xe1];
        // Little-endian TIFF IFD0 with tag 0x8825 pointing at a GPS IFD.
        let exif = b"Exif\0\0II\x2a\0\x08\0\0\0\x01\0\x25\x88\x04\0\x01\0\0\0\x1a\0\0\0\0\0\0\0\0\0\0\0\0\0";
        jpeg.extend_from_slice(&((exif.len() + 2) as u16).to_be_bytes());
        jpeg.extend_from_slice(exif);
        let image = b"\xff\xc0\0\x0b\x08\0\x01\0\x01\x01\x01\x11\0\xff\xda\0\x08\x01\x01\0\0\x3f\0\x01\xff\xd9";
        jpeg.extend_from_slice(image);
        assert_eq!(strip(&jpeg).unwrap(), ("jpg", [b"\xff\xd8".as_slice(), image].concat()));
    }
}
