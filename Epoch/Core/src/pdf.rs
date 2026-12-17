/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Bounded text extraction from local PDF files (used on Linux and shared across
//! non-macOS targets). Mirrors the macOS `ChatPdf.mm` limits: 25 MiB file size,
//! 500 pages, regular non-symlink files only, encrypted files refused, and
//! UTF-8 boundary truncation at `max_bytes`.

use std::collections::BTreeMap;
use std::io::Read;

use lopdf::content::Content;
use lopdf::{Document, Encoding, Object, ObjectId};
use serde_json::json;

const MAX_PDF_FILE_BYTES: u64 = 25 * 1024 * 1024;
const MAX_PDF_PAGES: usize = 500;

fn push_separator(out: &mut String, ch: char) {
    if !out.is_empty() && !out.ends_with(|c: char| c.is_whitespace()) {
        out.push(ch);
    }
}

fn decode_bytes(encoding: Option<&Encoding<'_>>, bytes: &[u8]) -> String {
    if let Some(enc) = encoding
        && let Ok(decoded) = Document::decode_text(enc, bytes)
    {
        return decoded;
    }
    if bytes.starts_with(&[0xFE, 0xFF]) && bytes.len() >= 4 {
        let units: Vec<u16> = bytes[2..]
            .chunks_exact(2)
            .map(|c| u16::from_be_bytes([c[0], c[1]]))
            .collect();
        return String::from_utf16_lossy(&units);
    }
    bytes
        .iter()
        .filter_map(|&b| match b {
            b'\t' | b'\n' | b'\r' | 0x20..=0x7E | 0xA0..=0xFF => Some(b as char),
            _ => None,
        })
        .collect()
}

fn collect_text(out: &mut String, encoding: Option<&Encoding<'_>>, operands: &[Object]) {
    for operand in operands {
        match operand {
            Object::String(bytes, _) => out.push_str(&decode_bytes(encoding, bytes)),
            Object::Array(items) => collect_text(out, encoding, items),
            Object::Integer(kern) if *kern < -120 => push_separator(out, ' '),
            Object::Real(kern) if *kern < -120.0 => push_separator(out, ' '),
            _ => {}
        }
    }
}

fn extract_page_text(doc: &Document, page_id: ObjectId) -> String {
    let fonts = doc.get_page_fonts(page_id).unwrap_or_default();
    let encodings: BTreeMap<Vec<u8>, Encoding<'_>> = fonts
        .into_iter()
        .filter_map(|(name, font)| font.get_font_encoding(doc).ok().map(|enc| (name, enc)))
        .collect();
    let Ok(content_data) = doc.get_page_content(page_id) else {
        return String::new();
    };
    let Ok(content) = Content::decode(&content_data) else {
        return String::new();
    };

    let mut text = String::new();
    let mut current_encoding: Option<&Encoding<'_>> = None;
    for op in &content.operations {
        match op.operator.as_ref() {
            "Tf" => {
                if let Some(Ok(name)) = op.operands.first().map(Object::as_name) {
                    current_encoding = encodings.get(name);
                }
            }
            "Tj" | "TJ" => collect_text(&mut text, current_encoding, &op.operands),
            "'" => {
                push_separator(&mut text, '\n');
                collect_text(&mut text, current_encoding, &op.operands);
            }
            "\"" => {
                push_separator(&mut text, '\n');
                if op.operands.len() > 2 {
                    collect_text(&mut text, current_encoding, &op.operands[2..]);
                }
            }
            "Td" | "TD" | "T*" => push_separator(&mut text, '\n'),
            "Tm" => push_separator(&mut text, ' '),
            "ET" => push_separator(&mut text, '\n'),
            _ => {}
        }
    }
    text
}

fn read_pdf_file(path: &str) -> Option<Vec<u8>> {
    if !path.starts_with('/') || path.as_bytes().contains(&0) {
        return None;
    }

    let mut opts = std::fs::OpenOptions::new();
    opts.read(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        opts.custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
    }
    let file = opts.open(path).ok()?;
    let meta = file.metadata().ok()?;
    if !meta.is_file() || meta.len() == 0 || meta.len() > MAX_PDF_FILE_BYTES {
        return None;
    }

    let capacity = usize::try_from(meta.len()).ok()?.min(MAX_PDF_FILE_BYTES as usize);
    let mut bytes = Vec::with_capacity(capacity);
    if file.take(MAX_PDF_FILE_BYTES + 1).read_to_end(&mut bytes).is_err() {
        return None;
    }
    if bytes.is_empty() || bytes.len() as u64 > MAX_PDF_FILE_BYTES {
        return None;
    }
    Some(bytes)
}

fn extract_from_bytes(bytes: &[u8], max_bytes: usize, max_pages: usize) -> Option<String> {
    let doc = Document::load_mem(bytes).ok()?;
    if doc.is_encrypted() || doc.trailer.has(b"Encrypt") {
        return None;
    }

    let pages = doc.get_pages();
    let total = pages.len();
    if total == 0 {
        return None;
    }

    let mut out = String::new();
    let mut shown_pages: u32 = 0;
    let mut truncated = total > max_pages;

    for (idx, (_, &page_id)) in pages.iter().take(max_pages).enumerate() {
        let raw = extract_page_text(&doc, page_id);
        let trimmed = raw.trim();
        if trimmed.is_empty() {
            shown_pages = (idx + 1) as u32;
            continue;
        }
        let separator = if out.is_empty() { 0 } else { 2 };
        if out.len().saturating_add(separator).saturating_add(trimmed.len()) > max_bytes {
            if out.is_empty() {
                let mut cut = trimmed.len().min(max_bytes);
                while cut > 0 && !trimmed.is_char_boundary(cut) {
                    cut -= 1;
                }
                out.push_str(&trimmed[..cut]);
                shown_pages = (idx + 1) as u32;
            }
            truncated = true;
            break;
        }
        if !out.is_empty() {
            out.push_str("\n\n");
        }
        out.push_str(trimmed);
        shown_pages = (idx + 1) as u32;
    }

    if out.is_empty() {
        return None;
    }

    Some(
        json!({
            "text": out,
            "shownPages": shown_pages,
            "totalPages": u32::try_from(total).unwrap_or(u32::MAX),
            "truncated": truncated,
        })
        .to_string(),
    )
}

/// Release builds abort on panic and lopdf inflates streams without a limit, so the browser
/// calls this only inside a short-lived child process (`--epoch-pdf-text`, see ChatPdf.cpp).
pub(crate) fn extract_pdf_text(path: &str, max_bytes: usize) -> Option<String> {
    let bytes = read_pdf_file(path)?;
    extract_from_bytes(&bytes, max_bytes, MAX_PDF_PAGES)
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::Value;
    use std::fmt::Write;
    use uuid::Uuid;

    struct TempFile {
        dir: std::path::PathBuf,
        path: std::path::PathBuf,
    }

    impl TempFile {
        fn write(name: &str, contents: &[u8]) -> Self {
            let dir = std::env::temp_dir().join(format!("epoch-pdf-{}", Uuid::new_v4()));
            std::fs::create_dir_all(&dir).unwrap();
            let path = dir.join(name);
            std::fs::write(&path, contents).unwrap();
            Self { dir, path }
        }

        fn path_str(&self) -> &str {
            self.path.to_str().unwrap()
        }
    }

    impl Drop for TempFile {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(&self.dir);
        }
    }

    fn pdf_escape(text: &str) -> Vec<u8> {
        let mut out = Vec::new();
        for ch in text.chars() {
            let code = ch as u32;
            if code <= 0xFF {
                let byte = code as u8;
                if matches!(byte, b'(' | b')' | b'\\') {
                    out.push(b'\\');
                }
                out.push(byte);
            }
        }
        out
    }

    fn zlib_stored(data: &[u8]) -> Vec<u8> {
        assert!(data.len() <= u16::MAX as usize);
        let len = data.len() as u16;
        let nlen = !len;
        let mut out = vec![0x78, 0x01, 0x01];
        out.extend_from_slice(&len.to_le_bytes());
        out.extend_from_slice(&nlen.to_le_bytes());
        out.extend_from_slice(data);

        let mut s1: u32 = 1;
        let mut s2: u32 = 0;
        for &b in data {
            s1 = (s1 + b as u32) % 65521;
            s2 = (s2 + s1) % 65521;
        }
        let adler = (s2 << 16) | s1;
        out.extend_from_slice(&adler.to_be_bytes());
        out
    }

    fn build_pdf(pages: &[&[&str]], compressed: bool, encrypt: bool) -> Vec<u8> {
        let mut pdf = b"%PDF-1.4\n".to_vec();
        let mut offsets: Vec<usize> = Vec::new();
        let mut push_obj = |body: &[u8]| {
            offsets.push(pdf.len());
            let id = offsets.len();
            pdf.extend_from_slice(format!("{id} 0 obj\n").as_bytes());
            pdf.extend_from_slice(body);
            pdf.extend_from_slice(b"\nendobj\n");
        };

        push_obj(b"<< /Type /Catalog /Pages 2 0 R >>");
        let mut kids = String::new();
        for i in 0..pages.len() {
            if i > 0 {
                kids.push(' ');
            }
            let _ = write!(&mut kids, "{} 0 R", 4 + i * 2);
        }
        push_obj(format!("<< /Type /Pages /Kids [{kids}] /Count {} >>", pages.len()).as_bytes());
        push_obj(b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");

        for (i, lines) in pages.iter().enumerate() {
            let content_id = 5 + i * 2;
            push_obj(
                format!(
                    "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> /Contents {content_id} 0 R >>"
                )
                .as_bytes(),
            );
            let mut stream = b"BT /F1 12 Tf 72 740 Td ".to_vec();
            for (line_idx, line) in lines.iter().enumerate() {
                if line_idx > 0 {
                    stream.extend_from_slice(b"0 -16 Td ");
                }
                stream.push(b'(');
                stream.extend_from_slice(&pdf_escape(line));
                stream.extend_from_slice(b") Tj ");
            }
            stream.extend_from_slice(b"ET");
            if compressed {
                let z = zlib_stored(&stream);
                let mut obj = format!("<< /Filter /FlateDecode /Length {} >>\nstream\n", z.len()).into_bytes();
                obj.extend_from_slice(&z);
                obj.extend_from_slice(b"\nendstream");
                push_obj(&obj);
            } else {
                let mut obj = format!("<< /Length {} >>\nstream\n", stream.len()).into_bytes();
                obj.extend_from_slice(&stream);
                obj.extend_from_slice(b"\nendstream");
                push_obj(&obj);
            }
        }

        let encrypt_ref = if encrypt {
            push_obj(b"<< /Filter /Standard /V 1 /R 2 /P -4 >>");
            format!(" /Encrypt {} 0 R", offsets.len())
        } else {
            String::new()
        };

        let xref_offset = pdf.len();
        pdf.extend_from_slice(format!("xref\n0 {}\n0000000000 65535 f \n", offsets.len() + 1).as_bytes());
        for off in &offsets {
            pdf.extend_from_slice(format!("{off:010} 00000 n \n").as_bytes());
        }
        pdf.extend_from_slice(
            format!(
                "trailer\n<< /Size {} /Root 1 0 R{encrypt_ref} >>\nstartxref\n{xref_offset}\n%%EOF\n",
                offsets.len() + 1
            )
            .as_bytes(),
        );
        pdf
    }

    #[test]
    fn extracts_multipage_and_compressed_pdf_text() {
        let bytes = build_pdf(&[&["First shore line", "Second line"], &["Page two note"]], true, false);
        let file = TempFile::write("sample.pdf", &bytes);
        let raw = extract_pdf_text(file.path_str(), 24 * 1024).unwrap();
        let parsed: Value = serde_json::from_str(&raw).unwrap();
        assert_eq!(parsed["shownPages"], 2);
        assert_eq!(parsed["totalPages"], 2);
        assert_eq!(parsed["truncated"], false);
        let text = parsed["text"].as_str().unwrap();
        assert!(text.contains("First shore line") && text.contains("Second line"));
        assert!(text.contains("\n\nPage two note"));
    }

    #[test]
    fn truncates_at_max_bytes_and_utf8_boundaries() {
        let utf8_pdf = build_pdf(&[&["Café"], &["More"]], false, false);
        let file = TempFile::write("utf8.pdf", &utf8_pdf);
        // "Café" is 5 UTF-8 bytes; max_bytes = 4 cuts cleanly before 'é' (2 bytes).
        let cut: Value = serde_json::from_str(&extract_pdf_text(file.path_str(), 4).unwrap()).unwrap();
        assert_eq!(cut["text"], "Caf");
        assert_eq!(cut["shownPages"], 1);
        assert_eq!(cut["totalPages"], 2);
        assert_eq!(cut["truncated"], true);

        let two_pages = build_pdf(&[&["Alpha"], &["Beta very long page"]], false, false);
        let file2 = TempFile::write("two.pdf", &two_pages);
        let page_cap: Value = serde_json::from_str(&extract_pdf_text(file2.path_str(), 10).unwrap()).unwrap();
        assert_eq!(page_cap["text"], "Alpha");
        assert_eq!(page_cap["shownPages"], 1);
        assert_eq!(page_cap["totalPages"], 2);
        assert_eq!(page_cap["truncated"], true);
    }

    #[test]
    fn caps_extraction_at_500_pages() {
        let pages: Vec<&[&str]> = (0..505).map(|_| &["Tide entry"][..]).collect();
        let bytes = build_pdf(&pages, false, false);
        let file = TempFile::write("many.pdf", &bytes);
        let parsed: Value = serde_json::from_str(&extract_pdf_text(file.path_str(), 24 * 1024).unwrap()).unwrap();
        assert_eq!(parsed["totalPages"], 505);
        assert_eq!(parsed["shownPages"], 500);
        assert_eq!(parsed["truncated"], true);
    }

    #[test]
    fn rejects_encrypted_empty_relative_symlink_oversized_and_corrupt_files() {
        let encrypted = build_pdf(&[&["Secret"]], false, true);
        let enc_file = TempFile::write("enc.pdf", &encrypted);
        assert!(extract_pdf_text(enc_file.path_str(), 24 * 1024).is_none());

        let blank = build_pdf(&[&[]], false, false);
        let blank_file = TempFile::write("blank.pdf", &blank);
        assert!(extract_pdf_text(blank_file.path_str(), 24 * 1024).is_none());

        let corrupt = TempFile::write("corrupt.pdf", b"not a pdf");
        assert!(extract_pdf_text(corrupt.path_str(), 24 * 1024).is_none());

        assert!(extract_pdf_text("relative.pdf", 24 * 1024).is_none());
        assert!(extract_pdf_text("/tmp/has\0nul.pdf", 24 * 1024).is_none());

        let valid = TempFile::write("real.pdf", &build_pdf(&[&["OK"]], false, false));
        let link = valid.dir.join("link.pdf");
        #[cfg(unix)]
        {
            std::os::unix::fs::symlink(&valid.path, &link).unwrap();
            assert!(extract_pdf_text(link.to_str().unwrap(), 24 * 1024).is_none());
        }

        let big_file = TempFile::write("big.pdf", b"%PDF-1.4\n");
        std::fs::OpenOptions::new()
            .write(true)
            .open(&big_file.path)
            .unwrap()
            .set_len(MAX_PDF_FILE_BYTES + 1)
            .unwrap();
        assert!(extract_pdf_text(big_file.path_str(), 24 * 1024).is_none());
    }
}
