/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Reader, offline articles and passages. Only the native menu / omnibox can introduce web text.
//! The reader receives inert text and opaque IDs, never source HTML or a live view handle.

use std::collections::{BTreeMap, HashMap, VecDeque};
use std::io;
use std::time::{SystemTime, UNIX_EPOCH};

use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use url::Url;
use uuid::Uuid;

use crate::{notes, storage::Store};

pub(crate) mod listen;

const MAX_ITEMS: usize = 200;
const MAX_ITEM: usize = 256 * 1024;
const MAX_TOTAL: usize = 10 * 1024 * 1024;
const MAX_MARKS: usize = 100;
const POSITIONS: &str = "reading/positions.json";

fn invalid(message: &str) -> io::Error {
    io::Error::other(message)
}

fn now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}

fn new_id() -> String {
    Uuid::new_v4().simple().to_string()
}

fn clean(s: &str) -> String {
    s.split_whitespace().collect::<Vec<_>>().join(" ").replace('\0', "")
}

pub(crate) fn web_url(input: &str) -> io::Result<Url> {
    let bad = || invalid("Choose a web page");
    if input.len() > 4096 || input.contains('\\') || input.chars().any(char::is_control) {
        return Err(bad());
    }
    let mut url = Url::parse(input).map_err(|_| bad())?;
    if !matches!(url.scheme(), "https" | "http")
        || url.host().is_none()
        || !url.username().is_empty()
        || url.password().is_some()
        || url.as_str().len() > 4096
    {
        return Err(bad());
    }
    url.set_fragment(None);
    Ok(url)
}

#[derive(Clone, Debug, Default, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
enum Kind {
    Title,
    Heading,
    List,
    Code,
    Quote,
    #[default]
    Text,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
struct Block {
    kind: Kind,
    text: String,
}

#[derive(Clone, Debug, Serialize, Deserialize)]
struct Mark {
    id: String,
    quote: String,
    block: Option<usize>,
    start: usize, // Offset in DOM UTF-16 code units.
}

#[derive(Clone, Debug, Serialize, Deserialize)]
pub(crate) struct Article {
    id: String,
    url: String,
    title: String,
    host: String,
    at: u64,
    partial: bool,
    #[serde(skip)]
    pub(crate) sensitive: bool,
    blocks: Vec<Block>,
    marks: Vec<Mark>,
    read: bool,
}

#[derive(Deserialize)]
struct Capture {
    url: String,
    blocks: Vec<(usize, Kind, String)>,
    #[serde(default)]
    partial: bool,
    #[serde(default)]
    sensitive: bool,
}

impl Article {
    fn new(url: Url, title: &str) -> Self {
        let host = url.host_str().unwrap_or_default().trim_start_matches("www.").to_owned();
        let mut title: String = clean(title).chars().take(500).collect();
        if title.is_empty() {
            title = host.clone();
        }
        Self {
            id: new_id(),
            url: url.into(),
            title,
            host,
            at: now(),
            partial: false,
            sensitive: false,
            blocks: vec![],
            marks: vec![],
            read: false,
        }
    }

    pub(crate) fn from_capture(data: &Value) -> io::Result<Self> {
        let source = data["url"].as_str().ok_or_else(|| invalid("Choose a web page"))?;
        let url = web_url(source)?;
        let capture: Capture = serde_json::from_str(data["capture"].as_str().unwrap_or_default())
            .map_err(|_| invalid("No article found"))?;
        Self::from_parts(source, url, data["title"].as_str().unwrap_or_default(), capture)
    }

    // Research has already decoded the renderer envelope to separate outbound
    // links. Move its text blocks directly into the reader without re-encoding.
    pub(crate) fn from_extracted(source: &str, title: &str, data: Value) -> io::Result<Self> {
        let capture = serde_json::from_value(data).map_err(|_| invalid("No article found"))?;
        Self::from_parts(source, web_url(source)?, title, capture)
    }

    fn from_parts(source: &str, url: Url, title: &str, capture: Capture) -> io::Result<Self> {
        let mut article = Self::new(url, title);
        if capture.url != source || capture.blocks.len() > 4200 {
            return Err(invalid("The page changed. Try again."));
        }
        // Prefer a substantial <article> over header / recommendations. For a page of short
        // article cards keep the whole main region rather than picking a random card.
        let mut lengths = BTreeMap::<usize, usize>::new();
        for (region, _, text) in &capture.blocks {
            *lengths.entry(*region).or_default() += text.trim().len();
        }
        let best = lengths.iter().filter(|(r, _)| **r > 1).max_by_key(|(_, len)| **len);
        let region = match best {
            Some((&id, &len)) if len >= 260 || (len >= 50 && lengths.len() == 1) => Some(id),
            _ if lengths.get(&1).copied().unwrap_or(0) >= 180 => Some(1),
            _ => None,
        };
        article.partial = capture.partial;
        article.sensitive = capture.sensitive;
        let mut found_title = false;
        for (r, kind, value) in capture.blocks {
            if region.is_some_and(|id| id != r) {
                continue;
            }
            let text = if kind == Kind::Code {
                value.trim().replace('\0', "")
            } else {
                clean(&value)
            };
            if text.is_empty() {
                continue;
            }
            if kind == Kind::Title && !found_title && text.chars().count() <= 500 {
                article.title = text;
                found_title = true;
            } else {
                article.blocks.push(Block { kind, text });
            }
        }
        if article.blocks.is_empty() {
            return Err(invalid("No article found"));
        }
        article.fit()?;
        Ok(article)
    }

    fn fit(&mut self) -> io::Result<()> {
        // Count encoded bytes, including escaped quotes and newlines, without repeatedly
        // serializing an entire growing article. Leave room for metadata and highlights.
        let mut remaining = MAX_ITEM - 16384;
        let mut count = 0;
        for block in &mut self.blocks {
            let bytes = serde_json::to_vec(block)?.len() + 1;
            if bytes > remaining {
                self.partial = true;
                if remaining > 256 {
                    let mut lo = 0;
                    let mut hi = block.text.len();
                    while lo < hi {
                        let mid = (lo + hi).div_ceil(2);
                        let text = &block.text[..block.text.floor_char_boundary(mid)];
                        if serde_json::to_vec(text)?.len() + 64 <= remaining {
                            lo = mid;
                        } else {
                            hi = mid - 1;
                        }
                    }
                    block.text.truncate(block.text.floor_char_boundary(lo));
                    count += usize::from(!block.text.is_empty());
                }
                break;
            }
            remaining -= bytes;
            count += 1;
        }
        self.blocks.truncate(count);
        Ok(())
    }

    fn anchor(&self, quote: &str) -> Option<(usize, usize)> {
        let mut hit = None;
        for (index, block) in self.blocks.iter().enumerate() {
            for (at, _) in block.text.match_indices(quote) {
                if hit.is_some() {
                    return None; // Never guess which of two identical passages was selected.
                }
                hit = Some((index, block.text[..at].encode_utf16().count()));
            }
        }
        hit
    }

    pub(crate) fn highlight(&mut self, quote: &str, position: Option<(usize, usize)>) -> io::Result<()> {
        let quote = quote.trim();
        if quote.is_empty() || quote.contains('\0') || quote.chars().count() > 1000 {
            return Err(invalid("Select up to 1,000 characters"));
        }
        let anchor = match position {
            Some((index, start)) => {
                let Some(block) = self.blocks.get(index) else {
                    return Err(invalid("Select a passage again"));
                };
                if !block
                    .text
                    .encode_utf16()
                    .skip(start)
                    .take(quote.encode_utf16().count())
                    .eq(quote.encode_utf16())
                {
                    return Err(invalid("The passage changed. Select it again."));
                }
                position
            }
            None => self.anchor(quote),
        };
        let block = anchor.map(|p| p.0);
        let start = anchor.map_or(0, |p| p.1);
        if self
            .marks
            .iter()
            .any(|m| m.quote == quote && m.block == block && m.start == start)
        {
            return Ok(());
        }
        if self.marks.len() >= MAX_MARKS {
            return Err(invalid("This article has 100 highlights"));
        }
        self.marks.push(Mark {
            id: new_id(),
            quote: quote.into(),
            block,
            start,
        });
        Ok(())
    }

    // The browser previews this exact text before sharing. Omit the full address, title,
    // navigation metadata and any passages the reader saved on an earlier visit.
    pub(crate) fn context(&self) -> (&str, String, bool) {
        let text = self
            .blocks
            .iter()
            .map(|b| b.text.as_str())
            .collect::<Vec<_>>()
            .join("\n\n");
        (&self.host, text, self.partial)
    }

    fn as_note(&self, highlights: bool) -> io::Result<Value> {
        let mut title = self
            .title
            .replace(['/', '\\'], " ")
            .chars()
            .filter(|c| !c.is_control())
            .take(100)
            .collect::<String>();
        if matches!(title.trim(), "" | "." | "..") {
            title = "Reading notes".into();
        }
        // Escape page content so it cannot supply Markdown links, wiki links, or assets.
        let escape = |s: &str| {
            let mut out = String::new();
            for c in s.chars() {
                if "\\[]_*\x60<>~|#".contains(c) {
                    out.push('\\');
                }
                out.push(c);
            }
            out.replace('\n', "\n> ")
        };
        let url = self.url.replace('(', "%28").replace(')', "%29");
        let mut md = format!("[Source]({url})\n\n");
        if highlights {
            if self.marks.is_empty() {
                return Err(invalid("No highlights yet"));
            }
            for mark in &self.marks {
                md.push_str(&format!("> {}\n\n", escape(&mark.quote)));
            }
        } else {
            for block in &self.blocks {
                md.push_str(&format!("> {}\n\n", escape(&block.text)));
            }
        }
        Ok(json!({"title":title,"markdown":md}))
    }
}

#[derive(Default)]
pub(crate) struct Library {
    // Lazy. No indexing, file reads or JS at browser startup. Layout updates never rewrite article text.
    loaded: bool,
    items: HashMap<String, (Article, usize)>,
    positions: HashMap<String, u32>,
    previews: VecDeque<Article>,
    player: listen::Player,
}

fn valid_id(id: &str) -> bool {
    id.len() == 32 && id.bytes().all(|c| c.is_ascii_hexdigit())
}

impl Library {
    fn load(&mut self, store: &Store) -> io::Result<()> {
        if self.loaded {
            return Ok(());
        }
        let dir = store.resolve("reading")?;
        let mut items = HashMap::new();
        let mut total = 0;
        if dir.try_exists()? {
            for entry in std::fs::read_dir(dir)? {
                let file = entry?.file_name();
                let Some(id) = file
                    .to_str()
                    .and_then(|n| n.strip_suffix(".json"))
                    .filter(|n| valid_id(n))
                else {
                    continue;
                };
                let path = store.resolve(&format!("reading/{id}.json"))?;
                let meta = path.metadata()?;
                let size = meta.len() as usize;
                if !meta.is_file() || size > MAX_ITEM || items.len() >= MAX_ITEMS || total + size > MAX_TOTAL {
                    return Err(invalid("Reading list is over its storage limit"));
                }
                let item: Article = serde_json::from_slice(&std::fs::read(path)?)?;
                if item.id != id
                    || web_url(&item.url)?.as_str() != item.url
                    || item.marks.len() > MAX_MARKS
                    || item
                        .marks
                        .iter()
                        .any(|m| !valid_id(&m.id) || m.quote.is_empty() || m.quote.chars().count() > 1000)
                {
                    return Err(invalid("Could not read a saved article"));
                }
                total += size;
                items.insert(id.to_owned(), (item, size));
            }
        }
        self.positions = store
            .read_json(POSITIONS)?
            .and_then(|v| serde_json::from_value(v).ok())
            .unwrap_or_default();
        self.positions.retain(|id, _| items.contains_key(id));
        self.items = items;
        self.loaded = true;
        Ok(())
    }

    fn save(&mut self, store: &Store, mut item: Article) -> io::Result<String> {
        let previous = self.items.values().find(|(old, _)| old.url == item.url);
        if let Some((old, _)) = previous
            && old.id != item.id
        {
            item.id.clone_from(&old.id);
            item.read = old.read;
            for mark in &old.marks {
                let position = item.anchor(&mark.quote);
                item.marks.push(Mark {
                    id: mark.id.clone(),
                    quote: mark.quote.clone(),
                    block: position.map(|p| p.0),
                    start: position.map_or(0, |p| p.1),
                });
            }
        }
        let total: usize = self
            .items
            .values()
            .filter(|(a, _)| a.id != item.id)
            .map(|(_, n)| n)
            .sum();
        let bytes = serde_json::to_vec(&item)?;
        if bytes.len() > MAX_ITEM || item.marks.len() > MAX_MARKS {
            return Err(invalid("This article is too large"));
        }
        if total + bytes.len() > MAX_TOTAL || (previous.is_none() && self.items.len() >= MAX_ITEMS) {
            return Err(invalid("Reading list is full"));
        }
        let id = item.id.clone();
        store.write_bytes_no_backup(&format!("reading/{id}.json"), &bytes)?;
        self.items.insert(id.clone(), (item, bytes.len()));
        Ok(id)
    }

    fn article(&self, id: &str) -> io::Result<&Article> {
        self.items
            .get(id)
            .map(|v| &v.0)
            .or_else(|| self.previews.iter().find(|a| a.id == id))
            .ok_or_else(|| invalid("Article no longer available"))
    }

    pub(crate) fn recent(&mut self, store: &Store) -> io::Result<Value> {
        self.load(store)?;
        let mut rows: Vec<_> = self.items.values().map(|(item, _)| item).filter(|a| !a.read).collect();
        rows.sort_unstable_by_key(|a| std::cmp::Reverse(a.at));
        let items = rows.iter().take(4).map(|item| json!({"id":item.id, "title":item.title, "host":item.host})).collect::<Vec<_>>();
        Ok(json!({"ok":true,"total":rows.len(),"items":items}))
    }

    fn list(&self, query: &str, filter: &str) -> Value {
        let query = query.trim().chars().take(128).collect::<String>().to_lowercase();
        let mut items = self.items.values().map(|(item, _)| item).collect::<Vec<_>>();
        items.sort_unstable_by_key(|a| std::cmp::Reverse(a.at));
        let unread = items.iter().filter(|a| !a.read).count();
        let highlights = items.iter().map(|a| a.marks.len()).sum::<usize>();
        let rows = items
            .iter()
            .filter_map(|a| {
                if (filter == "unread" && a.read) || (filter == "highlights" && a.marks.is_empty()) {
                    return None;
                }
                let excerpt = if filter == "highlights" {
                    a.marks.first().map(|m| &m.quote)
                } else {
                    a.blocks.first().map(|b| &b.text)
                };
                let mut excerpt = excerpt.map_or("", String::as_str);
                if !query.is_empty()
                    && !a.title.to_lowercase().contains(&query)
                    && !a.host.to_lowercase().contains(&query)
                {
                    excerpt = a
                        .marks
                        .iter()
                        .map(|m| m.quote.as_str())
                        .chain(a.blocks.iter().map(|b| b.text.as_str()))
                        .find(|t| t.to_lowercase().contains(&query))?;
                }
                Some(json!({"id":a.id,"title":a.title,"host":a.host,"read":a.read,"at":a.at,
                "highlights":a.marks.len(),"excerpt":excerpt.chars().take(140).collect::<String>()}))
            })
            .collect::<Vec<_>>();
        json!({"ok":true,"items":rows,"unread":unread,"total":items.len(),"highlights":highlights})
    }

    fn position(&mut self, store: &Store, id: &str, scroll: u32) -> io::Result<()> {
        if scroll > 10_000_000 || !self.items.contains_key(id) {
            return Err(invalid("Invalid reading position"));
        }
        if self.positions.get(id).copied().unwrap_or_default() != scroll {
            let mut next = self.positions.clone();
            next.insert(id.to_string(), scroll);
            store.write_bytes_no_backup(POSITIONS, &serde_json::to_vec(&next)?)?;
            self.positions = next;
        }
        Ok(())
    }

    pub(crate) fn import(&mut self, store: &Store, item: &Article, position: u32) -> io::Result<bool> {
        self.load(store)?;
        if self.items.values().any(|(old, _)| old.url == item.url) {
            return Ok(false);
        }
        let id = self.save(store, item.clone())?;
        self.position(store, &id, position)?;
        Ok(true)
    }

    pub(crate) fn call(&mut self, store: &Store, method: &str, p: &Value) -> io::Result<Value> {
        let id = p["id"].as_str().unwrap_or_default();
        let bad = || invalid("Invalid reading request");
        if method == "preview" {
            let item = Article::from_capture(p)?;
            let id = item.id.clone();
            self.previews.push_front(item);
            self.previews.truncate(12);
            return Ok(json!({"ok":true,"id":id}));
        }
        self.load(store)?;
        match method {
            "audio" => self.audio(store, p),
            "preferences" => {
                let path = "reading/preferences.json";
                let prefs = if p.is_null() {
                    store
                        .read_json(path)?
                        .unwrap_or_else(|| json!({"size":20,"font":"serif","tone":"auto"}))
                } else {
                    if !p["size"].as_u64().is_some_and(|n| (15..=30).contains(&n))
                        || !matches!(p["font"].as_str(), Some("serif" | "sans"))
                        || !matches!(p["tone"].as_str(), Some("paper" | "auto" | "dark"))
                    {
                        return Err(bad());
                    }
                    let prefs = json!({"size":p["size"], "font":p["font"], "tone":p["tone"]});
                    store.write_bytes_no_backup(path, &serde_json::to_vec(&prefs)?)?;
                    prefs
                };
                Ok(json!({"ok":true,"prefs":prefs}))
            }
            "capture" | "clip" => {
                let mut item = Article::from_capture(p)?;
                if method == "clip" {
                    // A passage from a later visit must not discard the earlier offline copy.
                    if let Some((old, _)) = self.items.values().find(|(a, _)| a.url == item.url) {
                        item = old.clone();
                    }
                    item.highlight(&clean(p["quote"].as_str().ok_or_else(bad)?), None)?;
                }
                Ok(json!({"ok":true,"id":self.save(store,item)?}))
            }
            "list" => Ok(self.list(p["query"].as_str().unwrap_or(""), p["filter"].as_str().unwrap_or(""))),
            "get" => {
                let item = self.article(id)?;
                let words = item
                    .blocks
                    .iter()
                    .map(|b| b.text.split_whitespace().count())
                    .sum::<usize>();
                Ok(json!({"ok":true,"item":item,"saved":self.items.contains_key(id),
                    "scroll":self.positions.get(id).copied().unwrap_or_default(),"minutes":words.div_ceil(220).max(1)}))
            }
            "note" => {
                let fields = self.article(id)?.as_note(p["highlights"] == true)?;
                let created = notes::call(store, "create", &fields)?;
                Ok(json!({"ok":true,"id":created["doc"]["id"]}))
            }
            "position" => {
                self.position(
                    store,
                    id,
                    u32::try_from(p["scroll"].as_u64().ok_or_else(bad)?).map_err(|_| bad())?,
                )?;
                Ok(json!({"ok":true}))
            }
            "remove" if self.items.contains_key(id) => {
                store.remove(&format!("reading/{id}.json"))?;
                self.items.remove(id);
                self.positions.remove(id);
                Ok(json!({"ok":true, "removed":id}))
            }
            "save" | "read" | "mark" | "unmark" => {
                let mut item = self.article(id)?.clone();
                match method {
                    "save" => (),
                    "read" if self.items.contains_key(id) => item.read = p["read"].as_bool().ok_or_else(bad)?,
                    "mark" => {
                        let block = p["block"].as_u64().ok_or_else(bad)?;
                        let start = p["start"].as_u64().ok_or_else(bad)?;
                        item.highlight(
                            p["quote"].as_str().ok_or_else(bad)?,
                            Some((block as usize, start as usize)),
                        )?;
                    }
                    "unmark" => {
                        let mark_id = p["mark"].as_str().ok_or_else(bad)?;
                        item.marks.retain(|m| m.id != mark_id);
                    }
                    _ => return Err(bad()),
                }
                let saved = self.save(store, item)?;
                self.previews.retain(|a| a.id != id);
                Ok(json!({"ok":true,"id":saved}))
            }
            _ => Err(bad()),
        }
    }
}

pub(crate) fn electron(row: &Value) -> io::Result<(Article, u32)> {
    let bad = || invalid("Invalid reading list entry");
    let url = web_url(row["url"].as_str().ok_or_else(bad)?)?;
    let mut item = Article::new(url, row["title"].as_str().ok_or_else(bad)?);
    let text = row["text"]
        .as_str()
        .filter(|t| t.len() <= MAX_ITEM && !t.trim().is_empty())
        .ok_or_else(bad)?;
    item.blocks = text
        .lines()
        .map(clean)
        .filter(|s| !s.is_empty())
        .map(|text| Block { kind: Kind::Text, text })
        .take(4096)
        .collect();
    if item.blocks.is_empty() {
        return Err(bad());
    }
    item.partial = item.blocks.len() == 4096;
    item.fit()?;
    item.at = row["at"].as_u64().unwrap_or_default();
    item.read = row["read"] == true;
    let scroll = row["scroll"]
        .as_f64()
        .filter(|n| (0.0..=10_000_000.0).contains(n))
        .unwrap_or_default() as u32;
    Ok((item, scroll))
}

#[cfg(test)]
mod tests {
    use super::*;
    struct Scratch(Store);
    impl Scratch {
        fn new() -> Self {
            Self(Store::new(
                std::env::temp_dir().join(format!("epoch-reading-{}", new_id())),
            ))
        }
    }
    impl Drop for Scratch {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(self.0.root());
        }
    }

    fn article(text: &str) -> Value {
        let url = "https://news.test/doc#one";
        json!({"url":url,"title":"Source","capture":json!({"url":url,"blocks":[
            [0,"text","navigation should not appear"],
            [2,"title","Water / 岩"],[2,"text",text],[2,"text","Paragraph ".repeat(30)],
            [3,"text","next story"]
        ]}).to_string()})
    }

    #[test]
    fn previews_are_ephemeral_and_capture_requires_a_matching_web_document() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut library = Library::default();
        for url in [
            "file:///tmp/x",
            "javascript:alert(1)",
            "https://name:secret@test.com/",
            "about:notes",
            "data:text/plain,x",
            "https://news.test/elsewhere",
        ] {
            let mut input = article("Hello");
            input["url"] = json!(url);
            assert!(library.call(store, "capture", &input).is_err());
        }
        let preview = library.call(store, "preview", &article("Hello")).unwrap();
        let view = library.call(store, "get", &preview).unwrap();
        assert_eq!(view["saved"], false);
        assert_eq!(view["item"]["title"], "Water / 岩");
        assert!(!view.to_string().contains("next story"));
        assert!(!view.to_string().contains("navigation should not appear"));
        assert!(!store.root().exists());
        assert!(Library::default().call(store, "get", &preview).is_err());
        let reply = library.call(store, "save", &preview).unwrap();
        assert_eq!(reply["id"], preview["id"]);
        assert!(Library::default().call(store, "get", &preview).is_ok());
    }

    #[test]
    fn articles_resume_highlight_search_and_transfer_to_notes() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut library = Library::default();
        let saved = library.call(store, "capture", &article("🌅 tide tide")).unwrap();
        let id = &saved["id"];
        library.call(store, "read", &json!({"id":id,"read":true})).unwrap();
        let mark = json!({"id":id,"quote":"tide","block":0,"start":8});
        library.call(store, "mark", &mark).unwrap();
        library.call(store, "mark", &mark).unwrap();
        assert!(
            library
                .call(store, "mark", &json!({"id":id,"quote":"other","block":0,"start":0}))
                .is_err()
        );
        assert_eq!(library.list("TIDE", "highlights")["items"].as_array().unwrap().len(), 1);
        assert_eq!(library.list("", "unread")["items"], json!([]));
        assert!(library.call(store, "position", &json!({"id":id,"scroll":-1})).is_err());
        let article_path = store
            .resolve(&format!("reading/{}.json", id.as_str().unwrap()))
            .unwrap();
        let before = article_path.metadata().unwrap().modified().unwrap();
        library.call(store, "position", &json!({"id":id,"scroll":582})).unwrap();
        assert_eq!(before, article_path.metadata().unwrap().modified().unwrap());
        let mut reopened = Library::default();
        let result = reopened.call(store, "get", &saved).unwrap();
        assert_eq!(result["scroll"], 582);
        assert_eq!(result["item"]["marks"].as_array().unwrap().len(), 1);
        assert_eq!(result["item"]["marks"][0]["start"], 8);
        let note = reopened
            .call(store, "note", &json!({"id":id,"highlights":true}))
            .unwrap();
        let doc = notes::call(store, "get", &note).unwrap();
        assert_eq!(doc["doc"]["markdown"], "[Source](https://news.test/doc)\n\n> tide\n\n");
        let refreshed = reopened
            .call(store, "capture", &article("🌅 a different tide"))
            .unwrap();
        assert_eq!(&refreshed["id"], id);
        let item = &reopened.call(store, "get", &refreshed).unwrap()["item"];
        assert_eq!(item["read"], true);
        assert_eq!(item["marks"][0]["quote"], "tide");
        assert_eq!(item["marks"][0]["start"], 15);
        reopened
            .call(store, "unmark", &json!({"id":id,"mark":item["marks"][0]["id"]}))
            .unwrap();
        assert_eq!(reopened.list("", "all")["highlights"], 0);
        reopened.call(store, "remove", &saved).unwrap();
        assert!(!article_path.exists());
        assert!(Library::default().call(store, "get", &saved).is_err());
    }

    #[test]
    fn truncation_is_unicode_safe_and_write_failure_does_not_change_live_state() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut library = Library::default();
        let input = article(&"🌅 \"岩\" ".repeat(50000));
        let saved = library.call(store, "capture", &input).unwrap();
        let item = &library.call(store, "get", &saved).unwrap()["item"];
        assert_eq!(item["partial"], true);
        assert!(item.to_string().len() <= MAX_ITEM);
        let path = store.resolve("reading").unwrap();
        let retained = store.root().join("retained");
        std::fs::rename(&path, &retained).unwrap();
        std::fs::write(&path, b"blocked").unwrap();
        assert!(
            library
                .call(store, "read", &json!({"id":saved["id"],"read":true}))
                .is_err()
        );
        assert_eq!(library.call(store, "get", &saved).unwrap()["item"]["read"], false);
        std::fs::remove_file(&path).unwrap();
        std::fs::rename(retained, path).unwrap();
        assert_eq!(
            Library::default().call(store, "get", &saved).unwrap()["item"]["read"],
            false
        );
    }

    #[test]
    fn reader_preferences_and_positions_reject_invalid_updates() {
        let scratch = Scratch::new();
        let mut library = Library::default();
        let prefs = json!({"size":22,"font":"sans","tone":"paper"});
        library.call(&scratch.0, "preferences", &prefs).unwrap();
        assert!(library.call(&scratch.0, "preferences", &json!({"size":1000})).is_err());
        assert_eq!(
            Library::default()
                .call(&scratch.0, "preferences", &Value::Null)
                .unwrap()["prefs"],
            prefs
        );
        assert!(
            library
                .call(&scratch.0, "remove", &json!({"id":"../../../doc"}))
                .is_err()
        );
    }
}
