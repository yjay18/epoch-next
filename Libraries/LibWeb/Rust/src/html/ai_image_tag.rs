/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Deterministic metadata inspection for AI-generated image tags in the first 512 KiB
//! of an already-fetched raster image buffer.

use libcompress_rust::{Decompressor, Format};
use serde_json::Value;

pub const MAX_IMAGE_BYTES: usize = 512 * 1024;
const MAX_INFLATE: usize = 1024 * 1024;
const PNG_MAGIC: &[u8; 8] = b"\x89PNG\r\n\x1a\n";

fn contains_bytes(haystack: &[u8], needle: &[u8]) -> bool {
    if needle.is_empty() {
        return true;
    }
    haystack.windows(needle.len()).any(|w| w == needle)
}

fn latin1_to_string(bytes: &[u8]) -> String {
    bytes.iter().map(|&b| char::from(b)).collect()
}

fn is_image_magic(buf: &[u8]) -> bool {
    if buf.len() < 8 {
        return false;
    }
    if &buf[..8] == PNG_MAGIC {
        return true;
    }
    if buf[0] == 0xff && buf[1] == 0xd8 && buf[2] == 0xff {
        return true;
    }
    if buf.len() >= 12 && &buf[..4] == b"RIFF" && &buf[8..12] == b"WEBP" {
        return true;
    }
    let sig4 = &buf[..4];
    if sig4 == b"GIF8" || sig4 == b"II*\0" || sig4 == b"MM\0*" {
        return true;
    }
    if buf.len() >= 12 && &buf[4..8] == b"ftyp" {
        return true;
    }
    if (buf[0] == 0xff && buf[1] == 0x0a)
        || (buf.len() >= 12
            && buf[..12] == [0, 0, 0, 0x0c, 0x4a, 0x58, 0x4c, 0x20, 0x0d, 0x0a, 0x87, 0x0a])
    {
        return true;
    }
    false
}

fn inflate_chunk(data: &[u8]) -> Option<Vec<u8>> {
    let mut decompressor = Decompressor::new(Format::Zlib);
    let mut out = vec![0u8; 16 * 1024];
    let mut written = 0usize;
    let mut remaining = data;

    loop {
        if written == out.len() {
            if out.len() >= MAX_INFLATE {
                let mut probe = [0u8; 1];
                let step = decompressor.decompress_into(remaining, &mut probe).ok()?;
                if step.output_length > 0 || !decompressor.has_reached_end() {
                    return None;
                }
                break;
            }
            let next_len = (out.len() * 2).min(MAX_INFLATE);
            out.resize(next_len, 0);
        }

        let step = decompressor
            .decompress_into(remaining, &mut out[written..])
            .ok()?;
        written += step.output_length;
        remaining = &remaining[step.consumed_input..];

        if decompressor.has_reached_end() {
            out.truncate(written);
            return Some(out);
        }
        if step.consumed_input == 0 && step.output_length == 0 {
            return None;
        }
    }

    out.truncate(written);
    Some(out)
}

fn parse_png_text_chunks(buf: &[u8]) -> Vec<(String, String)> {
    let mut out = Vec::new();
    if buf.len() < 8 || &buf[..8] != PNG_MAGIC {
        return out;
    }
    let mut pos = 8usize;
    while pos + 8 <= buf.len() {
        let len = u32::from_be_bytes([buf[pos], buf[pos + 1], buf[pos + 2], buf[pos + 3]]) as usize;
        let kind = &buf[pos + 4..pos + 8];
        let data_start = pos + 8;
        let avail_end = buf.len().min(data_start.saturating_add(len));
        let payload = &buf[data_start..avail_end];
        let is_complete = avail_end == data_start.saturating_add(len);

        if kind == b"tEXt" {
            if let Some(nul) = payload.iter().position(|&b| b == 0)
                && nul > 0
            {
                out.push((
                    latin1_to_string(&payload[..nul]),
                    latin1_to_string(&payload[nul + 1..]),
                ));
            }
        } else if kind == b"zTXt" && is_complete {
            if let Some(nul) = payload.iter().position(|&b| b == 0)
                && nul > 0
                && nul + 2 <= payload.len()
                && payload[nul + 1] == 0
                && let Some(raw) = inflate_chunk(&payload[nul + 2..])
            {
                out.push((latin1_to_string(&payload[..nul]), latin1_to_string(&raw)));
            }
        } else if kind == b"iTXt" {
            if let Some(nul) = payload.iter().position(|&b| b == 0)
                && nul > 0
                && nul + 3 <= payload.len()
            {
                let key = latin1_to_string(&payload[..nul]);
                let comp_flag = payload[nul + 1];
                let comp_method = payload[nul + 2];
                if let Some(lang_rel) = payload[nul + 3..].iter().position(|&b| b == 0) {
                    let lang_end = nul + 3 + lang_rel;
                    if let Some(trans_rel) = payload[lang_end + 1..].iter().position(|&b| b == 0) {
                        let rest = &payload[lang_end + 1 + trans_rel + 1..];
                        if comp_flag == 1 {
                            if comp_method == 0
                                && is_complete
                                && let Some(raw) = inflate_chunk(rest)
                            {
                                out.push((key, String::from_utf8_lossy(&raw).into_owned()));
                            }
                        } else {
                            out.push((key, String::from_utf8_lossy(rest).into_owned()));
                        }
                    }
                }
            }
        } else if kind == b"IEND" {
            break;
        }

        let Some(next) = data_start
            .checked_add(len)
            .and_then(|v| v.checked_add(4))
        else {
            break;
        };
        if next > buf.len() {
            break;
        }
        pos = next;
    }
    out
}

fn read_exif_software(tiff: &[u8]) -> String {
    if tiff.len() < 8 {
        return String::new();
    }
    let le = match &tiff[..2] {
        b"II" => true,
        b"MM" => false,
        _ => return String::new(),
    };
    let u16_at = |off: usize| -> Option<u16> {
        let end = off.checked_add(2)?;
        let bytes = tiff.get(off..end)?;
        Some(if le {
            u16::from_le_bytes([bytes[0], bytes[1]])
        } else {
            u16::from_be_bytes([bytes[0], bytes[1]])
        })
    };
    let u32_at = |off: usize| -> Option<u32> {
        let end = off.checked_add(4)?;
        let bytes = tiff.get(off..end)?;
        Some(if le {
            u32::from_le_bytes([bytes[0], bytes[1], bytes[2], bytes[3]])
        } else {
            u32::from_be_bytes([bytes[0], bytes[1], bytes[2], bytes[3]])
        })
    };

    if u16_at(2) != Some(42) {
        return String::new();
    }
    let Some(ifd) = u32_at(4).map(|v| v as usize) else {
        return String::new();
    };
    if ifd < 8 || ifd.saturating_add(2) > tiff.len() {
        return String::new();
    }
    let count = usize::from(u16_at(ifd).unwrap_or(0).min(256));
    for i in 0..count {
        let Some(e) = ifd.checked_add(2).and_then(|base| base.checked_add(i * 12)) else {
            break;
        };
        if e.saturating_add(12) > tiff.len() {
            break;
        }
        if u16_at(e) != Some(0x0131) || u16_at(e + 2) != Some(2) {
            continue;
        }
        let len = u32_at(e + 4).unwrap_or(0) as usize;
        if len == 0 || len > 1024 {
            continue;
        }
        let slice = if len <= 4 {
            let end = tiff.len().min(e + 8 + len);
            tiff.get(e + 8..end).unwrap_or(&[])
        } else {
            let off = u32_at(e + 8).unwrap_or(0) as usize;
            if off < tiff.len() {
                let end = tiff.len().min(off.saturating_add(len));
                &tiff[off..end]
            } else {
                &[]
            }
        };
        let raw = String::from_utf8_lossy(slice);
        let up_to_nul = raw.split('\0').next().unwrap_or("");
        return up_to_nul.trim().to_owned();
    }
    String::new()
}

struct MetadataInfo {
    texts: Vec<String>,
    exif_software: Vec<String>,
}

fn extract_metadata_info(buf: &[u8]) -> MetadataInfo {
    let mut texts = Vec::new();
    let mut exif_software = Vec::new();

    if buf.len() >= 3 && buf[0] == 0xff && buf[1] == 0xd8 && buf[2] == 0xff {
        let mut pos = 2usize;
        while pos + 4 <= buf.len() && buf[pos] == 0xff {
            let marker = buf[pos + 1];
            if marker == 0xda || marker == 0xd9 {
                break;
            }
            if marker == 0x00 || (0xd0..=0xd7).contains(&marker) {
                pos += 2;
                continue;
            }
            let seg_len = u16::from_be_bytes([buf[pos + 2], buf[pos + 3]]) as usize;
            if seg_len < 2 {
                break;
            }
            let body_end = buf.len().min(pos + 2 + seg_len);
            let body = &buf[pos + 4..body_end];
            if marker == 0xe1 {
                if let Some(tiff) = body.strip_prefix(b"Exif\0\0") {
                    let sw = read_exif_software(tiff);
                    if !sw.is_empty() {
                        exif_software.push(sw);
                    }
                } else {
                    texts.push(String::from_utf8_lossy(body).into_owned());
                }
            } else if matches!(marker, 0xeb | 0xed | 0xfe) {
                texts.push(String::from_utf8_lossy(body).into_owned());
            }
            if pos + 2 + seg_len > buf.len() {
                break;
            }
            pos += 2 + seg_len;
        }
    } else if buf.len() >= 12 && &buf[..4] == b"RIFF" && &buf[8..12] == b"WEBP" {
        let mut pos = 12usize;
        while pos + 8 <= buf.len() {
            let fourcc = &buf[pos..pos + 4];
            let len =
                u32::from_le_bytes([buf[pos + 4], buf[pos + 5], buf[pos + 6], buf[pos + 7]])
                    as usize;
            let body_end = buf.len().min(pos.saturating_add(8).saturating_add(len));
            let body = &buf[pos + 8..body_end];
            if fourcc == b"EXIF" {
                let tiff = body.strip_prefix(b"Exif\0\0").unwrap_or(body);
                let sw = read_exif_software(tiff);
                if !sw.is_empty() {
                    exif_software.push(sw);
                }
            } else if fourcc == b"XMP " {
                texts.push(String::from_utf8_lossy(body).into_owned());
            }
            let padded = len.saturating_add(len & 1);
            let Some(next) = pos.checked_add(8).and_then(|v| v.checked_add(padded)) else {
                break;
            };
            if next > buf.len() {
                break;
            }
            pos = next;
        }
    }

    MetadataInfo {
        texts,
        exif_software,
    }
}

fn has_comfy_class_type(text: &str) -> bool {
    if !text.contains("\"class_type\"") {
        return false;
    }
    if let Ok(root) = serde_json::from_str::<Value>(text) {
        let mut stack = vec![&root];
        let mut seen = 0usize;
        while let Some(cur) = stack.pop() {
            if seen >= 5000 {
                break;
            }
            seen += 1;
            match cur {
                Value::Array(arr) => {
                    for v in arr {
                        if v.is_object() || v.is_array() {
                            stack.push(v);
                        }
                    }
                }
                Value::Object(map) => {
                    if map.contains_key("class_type") {
                        return true;
                    }
                    for v in map.values() {
                        if v.is_object() || v.is_array() {
                            stack.push(v);
                        }
                    }
                }
                _ => {}
            }
        }
        return false;
    }
    if !text.trim_start().starts_with('{') {
        return false;
    }
    let mut rest = text;
    while let Some(idx) = rest.find("\"class_type\"") {
        let after = rest[idx + "\"class_type\"".len()..].trim_start();
        if let Some(after_colon) = after.strip_prefix(':') {
            if after_colon.trim_start().starts_with('"') {
                return true;
            }
        }
        rest = &rest[idx + "\"class_type\"".len()..];
    }
    false
}

fn has_software_novelai(meta: &MetadataInfo) -> bool {
    if meta.exif_software.iter().any(|s| s == "NovelAI") {
        return true;
    }
    meta.texts.iter().any(|t| {
        t.contains("<tiff:Software>NovelAI</tiff:Software>")
            || t.contains("<xmp:CreatorTool>NovelAI</xmp:CreatorTool>")
            || t.contains("tiff:Software=\"NovelAI\"")
            || t.contains("tiff:Software='NovelAI'")
            || t.contains("xmp:CreatorTool=\"NovelAI\"")
            || t.contains("xmp:CreatorTool='NovelAI'")
    })
}

/// Deterministic AI-tag check on the first 512 KiB of an image byte buffer.
pub fn has_ai_image_tag(input: &[u8]) -> bool {
    let buf = &input[..input.len().min(MAX_IMAGE_BYTES)];
    if !is_image_magic(buf) {
        return false;
    }
    let png = parse_png_text_chunks(buf);
    let meta = if !png.is_empty() {
        MetadataInfo {
            texts: Vec::new(),
            exif_software: Vec::new(),
        }
    } else {
        extract_metadata_info(buf)
    };

    if contains_bytes(buf, b"rainedAlgorithmicMedia") {
        return true;
    }
    if png
        .iter()
        .any(|(k, t)| k == "parameters" && t.contains("Steps:") && t.contains("Sampler:"))
    {
        return true;
    }
    if png
        .iter()
        .any(|(k, t)| (k == "prompt" || k == "workflow") && has_comfy_class_type(t))
    {
        return true;
    }
    if png
        .iter()
        .any(|(k, t)| k == "Software" && t.trim() == "NovelAI")
        || has_software_novelai(&meta)
    {
        return true;
    }
    png.iter().any(|(k, _)| k == "invokeai_metadata")
        || contains_bytes(buf, b"invokeai_metadata")
}

#[cfg(test)]
mod tests {
    use super::*;
    use libcompress_rust::Compressor;

    fn crc32(data: &[u8]) -> u32 {
        let mut c = 0xffff_ffffu32;
        for &b in data {
            c ^= u32::from(b);
            for _ in 0..8 {
                c = if c & 1 != 0 {
                    0xedb8_8320 ^ (c >> 1)
                } else {
                    c >> 1
                };
            }
        }
        c ^ 0xffff_ffff
    }

    fn zlib_compress(input: &[u8]) -> Vec<u8> {
        let mut compressor = Compressor::new(Format::Zlib);
        let mut out = compressor.compress(input).unwrap();
        out.extend(compressor.finish().unwrap());
        out
    }

    fn png_chunk(kind: &[u8; 4], data: &[u8]) -> Vec<u8> {
        let mut out = Vec::with_capacity(12 + data.len());
        out.extend_from_slice(&(data.len() as u32).to_be_bytes());
        out.extend_from_slice(kind);
        out.extend_from_slice(data);
        out.extend_from_slice(&crc32(&out[4..]).to_be_bytes());
        out
    }

    fn make_png(chunks: &[Vec<u8>]) -> Vec<u8> {
        let ihdr = png_chunk(
            b"IHDR",
            &[0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0],
        );
        let idat = png_chunk(b"IDAT", &[0x78, 0x9c, 0x63, 0x00, 0x01, 0x00, 0x00, 0x05, 0x00, 0x01]);
        let iend = png_chunk(b"IEND", &[]);
        let mut out = PNG_MAGIC.to_vec();
        out.extend_from_slice(&ihdr);
        for c in chunks {
            out.extend_from_slice(c);
        }
        out.extend_from_slice(&idat);
        out.extend_from_slice(&iend);
        out
    }

    fn text_chunk(key: &str, val: &str) -> Vec<u8> {
        let mut data = key.as_bytes().to_vec();
        data.push(0);
        data.extend_from_slice(val.as_bytes());
        png_chunk(b"tEXt", &data)
    }

    fn ztxt_chunk(key: &str, val: &str) -> Vec<u8> {
        let mut data = key.as_bytes().to_vec();
        data.push(0);
        data.push(0);
        data.extend_from_slice(&zlib_compress(val.as_bytes()));
        png_chunk(b"zTXt", &data)
    }

    fn itxt_chunk(key: &str, val: &str, compressed: bool) -> Vec<u8> {
        let mut data = key.as_bytes().to_vec();
        data.push(0);
        data.push(if compressed { 1 } else { 0 });
        data.push(0);
        data.push(0);
        data.push(0);
        if compressed {
            data.extend_from_slice(&zlib_compress(val.as_bytes()));
        } else {
            data.extend_from_slice(val.as_bytes());
        }
        png_chunk(b"iTXt", &data)
    }

    fn make_jpeg_exif_software(sw: &str, big_endian: bool) -> Vec<u8> {
        let mut str_bytes = sw.as_bytes().to_vec();
        str_bytes.push(0);
        let mut tiff = Vec::new();
        if big_endian {
            tiff.extend_from_slice(b"MM\0*");
            tiff.extend_from_slice(&8u32.to_be_bytes());
            tiff.extend_from_slice(&1u16.to_be_bytes());
            tiff.extend_from_slice(&0x0131u16.to_be_bytes());
            tiff.extend_from_slice(&2u16.to_be_bytes());
            tiff.extend_from_slice(&(str_bytes.len() as u32).to_be_bytes());
            tiff.extend_from_slice(&26u32.to_be_bytes());
            tiff.extend_from_slice(&0u32.to_be_bytes());
        } else {
            tiff.extend_from_slice(b"II*\0");
            tiff.extend_from_slice(&8u32.to_le_bytes());
            tiff.extend_from_slice(&1u16.to_le_bytes());
            tiff.extend_from_slice(&0x0131u16.to_le_bytes());
            tiff.extend_from_slice(&2u16.to_le_bytes());
            tiff.extend_from_slice(&(str_bytes.len() as u32).to_le_bytes());
            tiff.extend_from_slice(&26u32.to_le_bytes());
            tiff.extend_from_slice(&0u32.to_le_bytes());
        }
        tiff.extend_from_slice(&str_bytes);
        let mut payload = b"Exif\0\0".to_vec();
        payload.extend_from_slice(&tiff);
        let mut jpeg = vec![0xff, 0xd8, 0xff, 0xe1];
        jpeg.extend_from_slice(&((payload.len() + 2) as u16).to_be_bytes());
        jpeg.extend_from_slice(&payload);
        jpeg.extend_from_slice(&[0xff, 0xd9]);
        jpeg
    }

    fn make_webp_chunk(fourcc: &[u8; 4], payload: &[u8]) -> Vec<u8> {
        let mut inner = Vec::new();
        inner.extend_from_slice(fourcc);
        inner.extend_from_slice(&(payload.len() as u32).to_le_bytes());
        inner.extend_from_slice(payload);
        if payload.len() % 2 == 1 {
            inner.push(0);
        }
        let mut out = b"RIFF".to_vec();
        out.extend_from_slice(&((4 + inner.len()) as u32).to_le_bytes());
        out.extend_from_slice(b"WEBP");
        out.extend_from_slice(&inner);
        out
    }

    #[test]
    fn detects_all_ai_markers_and_rejects_clean_and_non_image_inputs() {
        assert!(!has_ai_image_tag(&make_png(&[])));
        assert!(has_ai_image_tag(&make_png(&[text_chunk(
            "XML:com.adobe.xmp",
            "<xmp>trainedAlgorithmicMedia</xmp>"
        )])));
        assert!(has_ai_image_tag(&make_png(&[text_chunk(
            "XML:com.adobe.xmp",
            "<xmp>compositeWithTrainedAlgorithmicMedia</xmp>"
        )])));
        assert!(has_ai_image_tag(&make_png(&[text_chunk(
            "parameters",
            "cat\nSteps: 20, Sampler: Euler a, CFG scale: 7"
        )])));
        assert!(has_ai_image_tag(&make_png(&[ztxt_chunk(
            "parameters",
            "cat\nSteps: 20, Sampler: DPM++ 2M"
        )])));
        assert!(!has_ai_image_tag(&make_png(&[text_chunk(
            "parameters",
            "Steps: 20, CFG scale: 7"
        )])));
        assert!(has_ai_image_tag(&make_png(&[text_chunk(
            "prompt",
            r#"{"3":{"class_type":"KSampler"}}"#
        )])));
        assert!(has_ai_image_tag(&make_png(&[ztxt_chunk(
            "workflow",
            r#"{"nodes":[{"class_type":"CLIPTextEncode"}]}"#
        )])));
        assert!(!has_ai_image_tag(&make_png(&[text_chunk(
            "prompt",
            r#"{"3":{"node":"KSampler"}}"#
        )])));
        assert!(has_ai_image_tag(&make_png(&[itxt_chunk(
            "Software", "NovelAI", false
        )])));
        assert!(has_ai_image_tag(&make_png(&[itxt_chunk(
            "Software", "NovelAI", true
        )])));
        assert!(!has_ai_image_tag(&make_png(&[text_chunk(
            "Software",
            "Adobe Photoshop"
        )])));
        assert!(has_ai_image_tag(&make_png(&[text_chunk(
            "invokeai_metadata",
            r#"{"model":"sdxl"}"#
        )])));
        assert!(!has_ai_image_tag(b"<html>rainedAlgorithmicMedia</html>"));

        // JPEG EXIF (little-endian and big-endian) + WebP XMP
        assert!(has_ai_image_tag(&make_jpeg_exif_software("NovelAI", false)));
        assert!(has_ai_image_tag(&make_jpeg_exif_software("NovelAI", true)));
        assert!(!has_ai_image_tag(&make_jpeg_exif_software("Canon EOS", false)));
        assert!(has_ai_image_tag(&make_webp_chunk(
            b"XMP ",
            b"<x:xmpmeta><tiff:Software>NovelAI</tiff:Software></x:xmpmeta>"
        )));
        assert!(!has_ai_image_tag(&make_webp_chunk(
            b"XMP ",
            b"<x:xmpmeta><tiff:Software>GIMP</tiff:Software></x:xmpmeta>"
        )));
    }

    #[test]
    fn enforces_512_kb_cap_and_handles_truncated_comfyui_json() {
        let mut truncated = make_png(&[text_chunk(
            "prompt",
            r#"{"1":{"class_type":"KSampler","inputs":{}}"#,
        )]);
        truncated.resize(600 * 1024, 0x41);
        assert!(has_ai_image_tag(&truncated[..MAX_IMAGE_BYTES]));

        let mut tail_marked = make_png(&[]);
        tail_marked.truncate(tail_marked.len() - 12);
        tail_marked.resize(600 * 1024, 0x41);
        tail_marked.extend_from_slice(b"rainedAlgorithmicMedia");
        assert!(!has_ai_image_tag(&tail_marked));
    }

    #[test]
    fn rejects_oversized_zlib_payload_cleanly() {
        let huge = vec![b'A'; MAX_INFLATE + 1024];
        let png = make_png(&[ztxt_chunk("parameters", std::str::from_utf8(&huge).unwrap())]);
        assert!(!has_ai_image_tag(&png));
    }
}
