/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The picker reads saved documents only on the short-lived catalog worker.
//! The catalog retains names and checksums, never markdown or article bodies.
use super::{Catalog, Entry, Item, Part, changed};
use crate::page_context::{display_text, may_share, restorable};
use crate::storage::{Store, read_bytes};
use crate::{notes, reading};
use serde::Deserialize;
use sha2::{Digest, Sha256};
use std::io;
use std::sync::atomic::{AtomicBool, Ordering};
use zeroize::Zeroizing;

const NOTE_MAX: usize = 2 * 1024 * 1024;
const READER_MAX: usize = 256 * 1024;

#[derive(Clone, Copy)]
pub(super) enum Kind {
    Note,
    Reading,
}

impl Kind {
    fn folder(self) -> &'static str {
        match self {
            Self::Note => "docs",
            Self::Reading => "reading",
        }
    }

    fn max(self) -> usize {
        match self {
            Self::Note => NOTE_MAX,
            Self::Reading => READER_MAX,
        }
    }

    fn valid(self, id: &str) -> bool {
        match self {
            Self::Note => notes::valid_id(id),
            Self::Reading => super::super::valid_id(id),
        }
    }

    fn relative(self, id: &str) -> String {
        format!("{}/{id}.json", self.folder())
    }

    fn read(self, store: &Store, id: &str) -> io::Result<Zeroizing<Vec<u8>>> {
        let bytes = read_bytes(store, &self.relative(id), self.max())
            .ok()
            .flatten()
            .ok_or_else(changed)?;
        Ok(Zeroizing::new(bytes))
    }
}

#[derive(Clone)]
pub(super) struct Saved {
    kind: Kind,
    id: String,
    digest: [u8; 32],
}

// Ignore undo history, links, highlights, drawings and images. A text selection
// grants no right to follow a link, load an image or read a related note.
#[derive(Deserialize)]
struct Header {
    id: String,
    #[serde(default)]
    title: String,
    #[serde(default)]
    kind: String,
    #[serde(default)]
    url: String,
    #[serde(rename = "deletedAt")]
    deleted_at: Option<serde_json::Value>,
}

#[derive(Deserialize)]
struct Body {
    markdown: String,
}

fn entry(kind: Kind, id: &str, data: &[u8]) -> Option<Entry> {
    let header: Header = serde_json::from_slice(data).ok()?;
    if header.id != id
        || header.deleted_at.is_some()
        || (matches!(kind, Kind::Note) && header.kind == "drawing")
    {
        return None;
    }
    let title = display_text(&header.title, 136);
    let (label, detail) = match kind {
        Kind::Note => ("note", "Note".into()),
        Kind::Reading => {
            may_share(&header.url, &header.title).ok()?;
            let url = restorable(&header.url)?;
            ("reading", format!("Saved article · {}", url.host_str()?))
        }
    };
    let source = Saved {
        kind,
        id: id.into(),
        digest: Sha256::digest(data).into(),
    };
    Some(Entry::new(label, title, detail, Item::Saved(source)))
}

pub(super) fn collect(catalog: &mut Catalog, store: &Store, stop: &AtomicBool) -> io::Result<()> {
    for kind in [Kind::Note, Kind::Reading] {
        let dir = match std::fs::read_dir(store.resolve(kind.folder())?) {
            Err(e) if e.kind() == io::ErrorKind::NotFound => continue,
            other => other?,
        };
        let mut files = vec![];
        for (i, item) in dir.enumerate() {
            if stop.load(Ordering::Relaxed) {
                return Err(changed());
            }
            if i >= 4096 {
                catalog.partial = true;
                break;
            }
            let Ok(item) = item else { continue };
            let name = item.file_name();
            let Some(id) = name
                .to_str()
                .and_then(|n| n.strip_suffix(".json"))
                .filter(|id| kind.valid(id))
            else {
                continue;
            };
            if item.file_type().is_ok_and(|t| t.is_file())
                && let Ok(meta) = item.metadata()
            {
                files.push((meta.modified().ok(), id.to_owned()));
            }
        }
        files.sort_unstable_by(|a, b| b.cmp(a));
        let (limit, mut budget) = match kind {
            Kind::Note => (512, 32 * 1024 * 1024),
            Kind::Reading => (200, 10 * 1024 * 1024),
        };
        for (i, (_, id)) in files.into_iter().enumerate() {
            if stop.load(Ordering::Relaxed) {
                return Err(changed());
            }
            if i >= limit || budget == 0 {
                catalog.partial = true;
                break;
            }
            let Ok(data) = kind.read(store, &id) else {
                catalog.partial = true;
                continue;
            };
            if data.len() > budget {
                catalog.partial = true;
                break;
            }
            budget -= data.len();
            if let Some(item) = entry(kind, &id, &data) {
                catalog.rows.push(item);
            }
        }
    }
    Ok(())
}

impl Saved {
    pub(super) fn load(self, store: &Store) -> io::Result<Part> {
        let bytes = self.kind.read(store, &self.id)?;
        if <[u8; 32]>::from(Sha256::digest(&*bytes)) != self.digest {
            return Err(changed());
        }
        match self.kind {
            Kind::Note => {
                let body: Body = serde_json::from_slice(&bytes).map_err(|_| changed())?;
                // Omit inline media and local drawing or asset identifiers.
                // The exact resulting text is always reviewed before sending.
                let mut omitted = false;
                let text = body
                    .markdown
                    .lines()
                    .map(|line| {
                        if line.contains("epoch-asset:")
                            || line.contains("dot-asset:")
                            || line.contains("epoch-draw:")
                            || line.contains("dot-draw:")
                            || line.contains("data:image/")
                        {
                            omitted = true;
                            "[Media omitted]"
                        } else {
                            line
                        }
                    })
                    .collect::<Vec<_>>()
                    .join("\n");
                Part::new("Note".into(), text, omitted)
            }
            Kind::Reading => {
                let doc: reading::Article = serde_json::from_slice(&bytes).map_err(|_| changed())?;
                let (_, text, partial) = doc.context();
                let header: Header = serde_json::from_slice(&bytes).map_err(|_| changed())?;
                let url = restorable(&header.url).ok_or_else(changed)?;
                Part::new(
                    format!("Saved article · {}", url.host_str().ok_or_else(changed)?),
                    text,
                    partial,
                )
            }
        }
    }
}
