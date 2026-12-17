/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::{Value, bad, io, json};
use serde::Deserialize;

const MAX_PAGES: usize = 200;

#[derive(Clone, Copy, Deserialize, Eq, PartialEq)]
#[serde(rename_all = "lowercase")]
enum Kind {
    Title,
    Heading,
    List,
    Code,
    Quote,
    Text,
    Image,
}

#[derive(Deserialize)]
struct Block {
    kind: Kind,
    heights: Vec<u32>,
}

fn gap(kind: Kind, previous: Option<Kind>) -> u32 {
    match (kind, previous) {
        (Kind::Heading, _) => 34,
        (Kind::Code, Some(Kind::Code)) => 1,
        (Kind::List, Some(Kind::List)) => 8,
        (Kind::Quote, _) => 24,
        (_, Some(Kind::Title)) => 26,
        _ => 18,
    }
}

// Qt shapes each run with the chosen system fonts. The resulting integer
// heights are enough to paginate without sending any text back into Rust.
pub(super) fn plan(p: &Value) -> io::Result<Value> {
    let height = p["height"]
        .as_u64()
        .filter(|n| (400..=2400).contains(n))
        .ok_or_else(bad)? as u32;
    let blocks: Vec<Block> = serde_json::from_value(p["blocks"].clone()).map_err(|_| bad())?;
    if blocks.is_empty()
        || blocks.len() > 8193
        || blocks.iter().map(|b| b.heights.len()).sum::<usize>() > 30000
        || blocks
            .iter()
            .any(|b| b.heights.is_empty() || b.heights.iter().any(|&h| h == 0 || h > height))
    {
        return Err(bad());
    }
    let mut pages = Vec::new();
    let mut page = Vec::new();
    let mut y = 0;
    for (index, block) in blocks.iter().enumerate() {
        let mut line = 0;
        let lengths = &block.heights;
        let before = gap(block.kind, index.checked_sub(1).map(|i| blocks[i].kind));
        let next = if matches!(block.kind, Kind::Heading | Kind::Title) {
            blocks.get(index + 1).map_or(0, |after| {
                gap(after.kind, Some(block.kind)) + after.heights.iter().take(2).sum::<u32>()
            })
        } else {
            0
        };
        let full = lengths.iter().sum::<u32>();
        while line < lengths.len() {
            if pages.len() >= MAX_PAGES {
                return Err(io::Error::other("Choose a shorter document to print"));
            }
            let top = if y > 0 { y + before } else { 0 };
            // Keep headings with the next two lines when they can fit together.
            let keep = next > 0 && line == 0 && full + next <= height && top + full + next > height;
            let mut end = line;
            let mut bottom = top;
            if !keep {
                while end < lengths.len() && bottom + lengths[end] <= height {
                    bottom += lengths[end];
                    end += 1;
                }
            }
            if end < lengths.len() {
                if end - line == 1 && y > 0 && lengths[line] + lengths[end] <= height {
                    end = line;
                } else if end - line >= 3 && lengths.len() - end == 1 && lengths[end - 1] + lengths[end] <= height {
                    end -= 1;
                }
            }
            if end > line {
                page.push([index, line, end, top as usize]);
                line = end;
                y = bottom;
            }
            if line < lengths.len() {
                if page.is_empty() {
                    return Err(bad());
                }
                pages.push(std::mem::take(&mut page));
                y = 0;
            }
        }
    }
    if !page.is_empty() {
        pages.push(page);
    }
    Ok(json!({"ok":true,"pages":pages}))
}

// Find a quiet horizontal run near a page boundary. Only read the last
// fraction of each sheet. Do not lose or duplicate rows at the cut.
fn break_before(pixels: &[u8], width: usize, stride: usize, top: usize, end: usize) -> usize {
    let search = ((end - top) / 10).min(192);
    if search < 4 {
        return end;
    }
    let mut consecutive = 0;
    for y in (end - search..end).rev() {
        let row = &pixels[y * stride..y * stride + width * 4];
        let first = &row[..3];
        let stride_pixels = (width / 640).max(1);
        let blank = row
            .as_chunks::<4>()
            .0
            .iter()
            .step_by(stride_pixels)
            .all(|p| p[0].abs_diff(first[0]) <= 5 && p[1].abs_diff(first[1]) <= 5 && p[2].abs_diff(first[2]) <= 5);
        if blank {
            consecutive += 1;
            if consecutive == 4 {
                return if y + 4 == end { end } else { y + 2 };
            }
        } else {
            consecutive = 0;
        }
    }
    end
}

pub(crate) fn cuts(
    pixels: &[u8],
    width: usize,
    height: usize,
    stride: usize,
    rows: usize,
    output: &mut [u32],
) -> usize {
    if width == 0
        || width > 16384
        || height == 0
        || height > 65536
        || width * height > 24 * 1024 * 1024
        || stride < width * 4
        || stride.checked_mul(height) != Some(pixels.len())
        || rows == 0
        || rows > 1_000_000
    {
        return 0;
    }
    let mut top = 0;
    for (i, cut) in output.iter_mut().take(MAX_PAGES).enumerate() {
        let end = if top + rows >= height {
            height
        } else {
            break_before(pixels, width, stride, top, top + rows)
        };
        *cut = end as u32;
        if end == height {
            return i + 1;
        }
        top = end;
    }
    0
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn headings_and_widows_move_and_every_line_is_printed_once() {
        let p = json!({"height":400,"blocks":[
            {"kind":"title","heights":[120,120]},
            {"kind":"heading","heights":[50]},
            {"kind":"text","heights":[50,50,50,50,50,50,50]},
            {"kind":"quote","heights":[50,50,50,50,50,50]}
        ]});
        let pages = plan(&p).unwrap()["pages"].clone();
        assert_eq!(pages[0], json!([[0, 0, 2, 0]]));
        assert_eq!(pages[1], json!([[1, 0, 1, 0], [2, 0, 5, 68]]));
        let mut lines = Vec::new();
        for page in pages.as_array().unwrap() {
            let mut end = 0;
            for span in page.as_array().unwrap() {
                let b = span[0].as_u64().unwrap() as usize;
                let top = span[3].as_u64().unwrap();
                assert!(top >= end);
                end = top;
                for line in span[1].as_u64().unwrap()..span[2].as_u64().unwrap() {
                    lines.push((b, line));
                    end += p["blocks"][b]["heights"][line as usize].as_u64().unwrap();
                }
            }
            assert!(end <= 400);
        }
        let expected = [2, 1, 7, 6]
            .into_iter()
            .enumerate()
            .flat_map(|(i, len)| (0..len).map(move |line| (i, line)))
            .collect::<Vec<_>>();
        assert_eq!(lines, expected);
        assert!(plan(&json!({"height":400,"blocks":[{"kind":"text","heights":[401]}]})).is_err());
    }

    #[test]
    fn cuts_prefer_blank_rows_and_validate_whole_buffer() {
        let mut image = vec![255u8; 32 * 270];
        for row in 94..108 {
            image[row * 32 + 4] = 0;
        }
        let mut edges = [0u32; 3];
        assert_eq!(cuts(&image, 8, 270, 32, 100, &mut edges), 3);
        assert_eq!(edges, [92, 192, 270]);
        assert_eq!(cuts(&image, 8, 270, 31, 100, &mut edges), 0);
        assert_eq!(cuts(&image, 8, 270, 32, 100, &mut edges[..2]), 0);
        assert_eq!(cuts(&image, usize::MAX, 270, 32, 1, &mut edges), 0);
        assert_eq!(cuts(&image, 8, 270, usize::MAX, 100, &mut edges), 0);
        assert_eq!(cuts(&image, 8, 270, 32, 0, &mut edges), 0);
    }
}
