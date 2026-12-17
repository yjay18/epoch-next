/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! One speech owner per profile. No persistent queue or autoplay URL. The speech driver
//! gets a single short utterance at a time and must return its unique completion ID.

use std::ops::Range;
use std::time::{Duration, Instant};

use super::*;

struct Ticket {
    token: String,
    issued: Instant,
    id: Option<String>,
}

#[derive(Default)]
pub(super) struct Player {
    tickets: VecDeque<Ticket>,
    session: Option<Session>,
}

struct Session {
    owner: u64,
    queue: bool,
    remaining: VecDeque<String>,
    track: Track,
    paused: bool,
    rate: u64,
    token: String,
}

struct Track {
    id: String,
    at: u64,
    parts: Vec<Part>,
    index: usize,
    covered: usize,
}

// Byte offsets for speech. UTF-16 offsets for the reader, without DOM text round trips.
struct Part {
    block: Option<usize>,
    bytes: Range<usize>,
    start: usize,
    length: usize,
}

impl Track {
    fn new(item: &Article) -> Self {
        let mut parts = vec![];
        split(None, &item.title, &mut parts);
        for (index, block) in item.blocks.iter().enumerate() {
            split(Some(index), &block.text, &mut parts);
        }
        Self {
            id: item.id.clone(),
            at: item.at,
            parts,
            index: 0,
            covered: 0,
        }
    }
}

fn split(block: Option<usize>, text: &str, parts: &mut Vec<Part>) {
    let (mut begin, mut offset, mut length) = (0, 0, 0);
    let mut chars = text.char_indices().peekable();
    while let Some((at, c)) = chars.next() {
        let end = at + c.len_utf8();
        let boundary = match c {
            '。' | '！' | '？' | '\n' => true,
            '.' | '!' | '?' => chars.peek().is_none_or(|(_, next)| next.is_whitespace()),
            _ => false,
        };
        length += c.len_utf16();
        if end == text.len() || (length >= 24 && boundary) || (length >= 150 && c.is_whitespace()) || length >= 280 {
            if !text[begin..end].trim().is_empty() {
                parts.push(Part {
                    block,
                    bytes: begin..end,
                    start: offset,
                    length,
                });
            }
            begin = end;
            offset += length;
            length = 0;
        }
    }
}

pub(crate) fn split_text(text: &str) -> Vec<String> {
    let mut parts = vec![];
    split(None, text, &mut parts);
    parts
        .into_iter()
        .filter_map(|part| {
            text.get(part.bytes)
                .map(str::trim)
                .filter(|s| !s.is_empty())
                .map(str::to_owned)
        })
        .collect()
}

fn stopped(done: bool) -> Value {
    json!({"ok":true, "playing":false, "done":done})
}

impl Library {
    fn unread(&self) -> VecDeque<String> {
        let mut articles: Vec<_> = self
            .items
            .values()
            .filter(|(item, _)| !item.read)
            .map(|(item, _)| item)
            .collect();
        articles.sort_unstable_by_key(|item| (item.at, &item.id));
        articles.into_iter().map(|item| item.id.clone()).collect()
    }

    fn ticket(&mut self, p: &Value) -> io::Result<Value> {
        let id = p["id"].as_str().map(str::to_owned);
        if let Some(id) = &id {
            self.article(id)?;
        } else if self.unread().is_empty() {
            return Err(invalid("No unread articles"));
        }
        let token = new_id();
        self.player.tickets.push_front(Ticket {
            token: token.clone(),
            issued: Instant::now(),
            id,
        });
        self.player.tickets.truncate(4);
        Ok(json!({"ok":true,"ticket":token}))
    }

    fn start(&mut self, owner: u64, id: Option<&str>) -> io::Result<Session> {
        if self.player.session.as_ref().is_some_and(|s| s.owner != owner) {
            return Err(invalid("Stop playback in the other reader first"));
        }
        let mut remaining = VecDeque::new();
        let item = if let Some(id) = id {
            self.article(id)?
        } else {
            remaining = self.unread();
            let first = remaining.pop_front().ok_or_else(|| invalid("No unread articles"))?;
            self.article(&first)?
        };
        Ok(Session {
            owner,
            queue: id.is_none(),
            remaining,
            track: Track::new(item),
            paused: false,
            rate: self.player.session.as_ref().map_or(100, |s| s.rate),
            token: String::new(),
        })
    }

    fn voice(&mut self, mut session: Session) -> io::Result<Value> {
        let track = &session.track;
        let item = self.article(&track.id)?;
        let changed = || invalid("Article changed. Start playback again.");
        let part = track.parts.get(track.index).ok_or_else(changed)?;
        if item.at != track.at {
            return Err(changed());
        }
        let text = match part.block {
            Some(block) => &item.blocks.get(block).ok_or_else(changed)?.text,
            None => &item.title,
        };
        let text = text.get(part.bytes.clone()).ok_or_else(changed)?.trim();
        session.token = new_id();
        let result = json!({"ok":true, "id":track.id, "playing":true, "paused":session.paused,
            "rate":session.rate, "block":part.block,"start":part.start,"length":part.length,
            "part":track.index + 1, "parts":track.parts.len(), "queue":session.queue,
            "remaining":session.remaining.len(),"text":text,"token":session.token});
        self.player.session = Some(session);
        Ok(result)
    }

    fn next_track(&mut self, mut session: Session) -> io::Result<Value> {
        while let Some(id) = session.remaining.pop_front() {
            if let Some((item, _)) = self.items.get(&id)
                && !item.read
            {
                session.track = Track::new(item);
                return self.voice(session);
            }
        }
        Ok(stopped(true))
    }

    fn finished(&mut self, store: &Store, mut session: Session) -> io::Result<Value> {
        let track = &mut session.track;
        if track.covered == track.index {
            track.covered += 1;
        }
        track.index += 1;
        if track.index < track.parts.len() {
            return self.voice(session);
        }
        // Only a contiguous listen through the entire queued item may mark it read.
        // Never write on skip, seek past unseen parts, failure, cancellation or page loss.
        let mut marked = None;
        if session.queue
            && track.covered == track.parts.len()
            && let Some((item, _)) = self.items.get(&track.id)
            && item.at == track.at
            && !item.read
        {
            let mut item = item.clone();
            item.read = true;
            marked = Some(self.save(store, item)?);
        }
        let mut reply = self.next_track(session)?;
        reply["marked"] = json!(marked);
        Ok(reply)
    }

    pub(super) fn audio(&mut self, store: &Store, p: &Value) -> io::Result<Value> {
        let bad = || invalid("Invalid playback request");
        let action = p["action"].as_str().ok_or_else(bad)?;
        if action == "issue" {
            return self.ticket(p);
        }
        let owner = p["owner"].as_u64().ok_or_else(bad)?;
        if matches!(action, "play" | "queue" | "redeem") {
            let session = match action {
                "redeem" => {
                    let tickets = &mut self.player.tickets;
                    let expired = || invalid("Playback request expired. Use the play button.");
                    let slot = tickets
                        .iter()
                        .position(|t| p["ticket"] == t.token)
                        .ok_or_else(expired)?;
                    let ticket = tickets.remove(slot).ok_or_else(expired)?;
                    if ticket.issued.elapsed() > Duration::from_secs(20) {
                        return Err(expired());
                    }
                    self.start(owner, ticket.id.as_deref())?
                }
                "play" => self.start(owner, Some(p["id"].as_str().ok_or_else(bad)?))?,
                _ => self.start(owner, None)?,
            };
            return self.voice(session);
        }
        let session = self
            .player
            .session
            .as_ref()
            .filter(|s| s.owner == owner)
            .ok_or_else(|| invalid("Playback is no longer active"))?;
        if action == "finish" && (session.paused || p["token"] != session.token) {
            return Err(invalid("Stale speech callback"));
        }
        let rate = p["rate"].as_u64().unwrap_or_default();
        if action == "rate" && !matches!(rate, 75 | 100 | 125 | 150 | 175 | 200) {
            return Err(bad());
        }
        if !matches!(
            action,
            "stop" | "finish" | "skip" | "pause" | "resume" | "rate" | "previous" | "next"
        ) {
            return Err(bad());
        }
        let mut session = self.player.session.take().ok_or_else(bad)?;
        match action {
            "stop" => return Ok(stopped(false)),
            "finish" => return self.finished(store, session),
            "skip" => return self.next_track(session),
            "pause" => session.paused = true,
            "resume" => session.paused = false,
            "rate" => session.rate = rate,
            "previous" => session.track.index = session.track.index.saturating_sub(1),
            "next" => session.track.index = (session.track.index + 1).min(session.track.parts.len().saturating_sub(1)),
            _ => unreachable!(),
        }
        self.voice(session)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    struct Shelf(Store, Library);
    impl Drop for Shelf {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(self.0.root());
        }
    }

    impl Shelf {
        fn new() -> Self {
            let store = Store::new(std::env::temp_dir().join(format!("epoch-listen-{}", new_id())));
            Self(store, Library::default())
        }
        fn add(&mut self, n: u64) -> String {
            self.1.load(&self.0).unwrap();
            let url = Url::parse(&format!("https://example.test/{n}")).unwrap();
            let mut item = Article::new(url, &format!("Title {n}"));
            item.at = n;
            item.blocks = vec![Block {
                kind: Kind::Text,
                text: "One paragraph.".into(),
            }];
            self.1.save(&self.0, item).unwrap()
        }
        fn cmd(&mut self, mut p: Value) -> io::Result<Value> {
            if p["owner"].is_null() {
                p["owner"] = json!(42);
            }
            self.1.call(&self.0, "audio", &p)
        }
        fn finish(&mut self, state: &Value) -> Value {
            self.cmd(json!({"action":"finish","token":state["token"]})).unwrap()
        }
    }

    #[test]
    fn splits_punctuation_and_long_unicode_segments_with_exact_dom_offsets() {
        let text = format!(
            "🗺️ Turning a corner in the bay. A new beginning! {} {}",
            "🌊".repeat(900),
            "森".repeat(999)
        );
        let mut parts = vec![];
        split(Some(3), &text, &mut parts);
        let mut reassembled = String::new();
        for part in &parts {
            assert_eq!(part.start, reassembled.encode_utf16().count());
            assert!(part.length <= 281);
            let section = &text[part.bytes.clone()];
            assert_eq!(part.length, section.encode_utf16().count());
            reassembled.push_str(section);
        }
        assert!(parts.len() > 10);
        assert!(text[parts[0].bytes.clone()].ends_with('.'));
        assert_eq!(reassembled, text);
    }

    #[test]
    fn queue_finishes_oldest_first_skips_deleted_and_read_and_never_plays_new_items() {
        let mut s = Shelf::new();
        let fourth = s.add(4);
        let second = s.add(2);
        let third = s.add(3);
        let first = s.add(1);
        let a = s.cmd(json!({"action":"queue"})).unwrap();
        assert_eq!(a["id"], first);
        s.1.call(&s.0, "remove", &json!({"id":second})).unwrap();
        s.1.call(&s.0, "read", &json!({"id":third,"read":true})).unwrap();
        let added = s.add(5);
        let b = s.finish(&a);
        assert!(!s.1.article(&first).unwrap().read);
        let c = s.finish(&b);
        assert_eq!(c["marked"], first);
        assert_eq!(c["id"], fourth);
        let d = s.finish(&c);
        let end = s.finish(&d);
        assert_eq!(end["done"], true);
        assert!(s.1.article(&first).unwrap().read);
        assert!(s.1.article(&fourth).unwrap().read);
        assert!(!s.1.article(&added).unwrap().read);
        let mut disk = Library::default();
        disk.load(&s.0).unwrap();
        assert_eq!(disk.unread(), [added]);
    }

    #[test]
    fn pause_owns_one_utterance_and_stale_callbacks_cannot_advance_or_mark_skipped_items() {
        let mut s = Shelf::new();
        let first = s.add(1);
        s.add(2);
        s.add(3);
        let a = s.cmd(json!({"action":"queue"})).unwrap();
        assert!(s.cmd(json!({"owner":1,"action":"play","id":first})).is_err());
        assert!(s.cmd(json!({"owner":1,"action":"stop"})).is_err());
        s.cmd(json!({"action":"pause"})).unwrap();
        assert!(s.cmd(json!({"action":"finish","token":a["token"]})).is_err());
        assert!(s.cmd(json!({"action":"rate","rate":101})).is_err());
        let b = s.cmd(json!({"action":"rate","rate":125})).unwrap();
        assert_eq!(b["paused"], true);
        let c = s.cmd(json!({"action":"resume"})).unwrap();
        assert_eq!(c["text"], a["text"]);
        assert_eq!(c["rate"], 125);
        assert_ne!(a["token"], c["token"]);
        assert!(s.cmd(json!({"action":"finish","token":a["token"]})).is_err());
        let d = s.cmd(json!({"action":"next"})).unwrap();
        let e = s.finish(&d);
        assert_ne!(e["id"], first);
        s.cmd(json!({"action":"skip"})).unwrap();
        s.cmd(json!({"action":"stop"})).unwrap();
        assert_eq!(s.1.unread().len(), 3);
    }

    #[test]
    fn omnibox_tickets_expire_and_cannot_be_replayed_or_retargeted() {
        let mut s = Shelf::new();
        let first = s.add(1);
        let second = s.add(2);
        let ticket = s.cmd(json!({"action":"issue","id":second})).unwrap();
        let p = json!({"action":"redeem","ticket":ticket["ticket"],"id":first});
        let a = s.cmd(p.clone()).unwrap();
        assert_eq!(a["id"], second);
        assert!(s.cmd(p).is_err());
        let b = s.finish(&a);
        assert_eq!(s.finish(&b)["playing"], false);
        assert_eq!(s.1.unread().len(), 2);
        let expired = s.cmd(json!({"action":"issue"})).unwrap();
        s.1.player.tickets[0].issued -= Duration::from_secs(21);
        assert!(s.cmd(json!({"action":"redeem","ticket":expired["ticket"]})).is_err());
        assert!(s.1.player.session.is_none());
    }

    #[test]
    fn failed_write_leaves_the_queue_item_unread_and_releases_the_speech_owner() {
        let mut s = Shelf::new();
        let id = s.add(1);
        let a = s.cmd(json!({"action":"queue"})).unwrap();
        let b = s.finish(&a);
        let file = s.0.root().join(format!("reading/{id}.json"));
        std::fs::remove_file(&file).unwrap();
        std::fs::create_dir(file).unwrap();
        assert!(s.cmd(json!({"action":"finish","token":b["token"]})).is_err());
        assert!(s.1.player.session.is_none());
        assert_eq!(s.1.unread(), [id]);
    }
}
