/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Per-document comparison workspaces. Only the native adapter can identify
//! a browser view or advance a capture. No provider, background load or disk
//! write is involved in choosing, reading or comparing tabs.

pub(crate) mod passages;

use crate::{chat::Chat, notes, page_context, reading::Article, storage::Store};
use passages::Passage;
use serde_json::{Value, json};
use std::collections::{HashSet, VecDeque};
use std::io;
use std::time::{Duration, Instant};
use uuid::Uuid;

const TTL: Duration = Duration::from_secs(10 * 60);
const MAX_DESKS: usize = 4;
const MAX_TABS: usize = 256;
const MAX_BODY: usize = 128 * 1024;
pub(crate) const MAX_SOURCES: usize = 4;

fn id() -> String {
    Uuid::new_v4().simple().to_string()
}
fn invalid(message: &str) -> io::Error {
    io::Error::other(message)
}
fn stale() -> io::Error {
    invalid("This comparison expired. Choose the tabs again.")
}
fn unavailable() -> io::Error {
    invalid("That tab changed. Choose the tabs again.")
}

fn topic(p: &Value) -> io::Result<String> {
    let q = p["topic"].as_str().unwrap_or("").trim();
    if q.chars().count() > 160 || q.chars().any(char::is_control) || (!q.is_empty() && passages::terms(q).is_empty()) {
        return Err(invalid("Enter words or numbers to look for, up to 160 characters"));
    }
    Ok(q.to_owned())
}

fn selected(p: &Value, min: usize, max: usize) -> io::Result<Vec<&str>> {
    let bad = || invalid("Choose a valid selection");
    let items = p["keep"].as_array().ok_or_else(bad)?;
    if !(min..=max).contains(&items.len()) {
        return Err(bad());
    }
    let ids = items
        .iter()
        .map(|i| i.as_str().ok_or_else(bad))
        .collect::<io::Result<Vec<_>>>()?;
    let unique = ids.iter().collect::<HashSet<_>>();
    if unique.len() != ids.len() {
        return Err(bad());
    }
    Ok(ids)
}

#[derive(Clone)]
pub(crate) struct Candidate {
    pub(crate) id: String,
    pub(crate) view: u64,
    pub(crate) url: String,
    pub(crate) title: String,
    pub(crate) host: String,
    pub(crate) account: bool,
}

impl Candidate {
    pub(crate) fn new(row: &Value) -> Option<Self> {
        Self::build(row, false)
    }

    pub(crate) fn new_for_chat(row: &Value) -> Option<Self> {
        Self::build(row, true)
    }

    fn build(row: &Value, allow_account: bool) -> Option<Self> {
        let address = row["url"].as_str()?;
        let title = row["title"].as_str()?;
        if title.len() > 2400 || title.contains('\0') {
            return None;
        }
        let account = if allow_account {
            page_context::chat_share(address, title).ok()?
        } else {
            page_context::may_share(address, title).ok()?;
            false
        };
        let host = page_context::restorable(address)?.host_str()?.to_owned();
        Some(Self {
            id: id(),
            view: row["view"].as_u64()?,
            url: address.into(),
            title: title.into(),
            host,
            account,
        })
    }
    pub(crate) fn label(&self) -> &str {
        if self.title.trim().is_empty() {
            &self.host
        } else {
            &self.title
        }
    }
    fn read(self, p: &Value) -> io::Result<Source> {
        if p["view"] != self.view || p["url"] != self.url || p["title"] != self.title {
            return Err(unavailable());
        }
        let article = Article::from_capture(p)?;
        if article.sensitive {
            return Err(invalid(
                "A selected tab contains private fields or could not be fully checked. Deselect it to continue.",
            ));
        }
        let (_, mut body, partial) = article.context();
        if body.trim().is_empty() {
            return Err(invalid("No readable text in this tab"));
        }
        let partial = partial || body.len() > MAX_BODY;
        body.truncate(body.floor_char_boundary(MAX_BODY));
        Ok(Source {
            tab: self,
            body,
            partial,
            snippets: vec![],
        })
    }
}

struct Source {
    tab: Candidate,
    body: String,
    partial: bool,
    snippets: Vec<Passage>,
}

struct Job {
    step: String,
    queue: VecDeque<Candidate>,
    sources: Vec<Source>,
    topic: String,
}

impl Job {
    // The following structure is consumed by native code only. The WebUI sees
    // progress counts, never a view ID, a step token or an unselected address.
    fn request(&self) -> Value {
        let next = &self.queue[0];
        json!({"ok":true,"next":{"view":next.view,"step":self.step,"url":next.url,"title":next.title},
            "done":self.sources.len(),"total":self.sources.len()+self.queue.len()})
    }
}

struct Report {
    revision: String,
    topic: String,
    sources: Vec<Source>,
}

pub(crate) fn quote(s: &str) -> String {
    let mut out = String::new();
    for ch in s.chars() {
        if "\\[]_*\x60<>~|#".contains(ch) {
            out.push('\\');
        }
        if ch == '\n' {
            out.push_str("\n> ");
        } else if !ch.is_control() {
            out.push(ch);
        }
    }
    out
}

impl Report {
    fn view(&mut self, topic: String, enabled: bool) -> Value {
        self.revision = id();
        self.topic = topic;
        let terms = passages::terms(&self.topic);
        let mut sources = Vec::new();
        for src in &mut self.sources {
            src.snippets = passages::extract(&src.tab.url, &src.body, &terms);
            sources.push(json!({"title":src.tab.label(),"host":src.tab.host,"url":src.tab.url,
                "partial":src.partial,"snippets":src.snippets}));
        }
        json!({"ok":true,"sources":sources,"revision":self.revision,"topic":self.topic,"enabled":enabled})
    }

    fn keep(&self, p: &Value) -> io::Result<Vec<(&Candidate, Vec<&Passage>)>> {
        let ids = selected(p, 1, MAX_SOURCES * 4)?;
        let mut result = Vec::new();
        let mut count = 0;
        for src in &self.sources {
            let quotes = src
                .snippets
                .iter()
                .filter(|snippet| ids.contains(&snippet.id.as_str()))
                .collect::<Vec<_>>();
            if !quotes.is_empty() {
                count += quotes.len();
                result.push((&src.tab, quotes));
            }
        }
        if count != ids.len() {
            return Err(stale());
        }
        Ok(result)
    }

    fn note(&self, store: &Store, p: &Value) -> io::Result<Value> {
        let mut markdown = String::new();
        let chosen = self.keep(p)?;
        let title = if self.topic.is_empty() {
            format!("Comparison — {} tabs", chosen.len())
        } else {
            format!(
                "Comparison — {}",
                self.topic
                    .replace(['/', '\\'], " ")
                    .chars()
                    .take(80)
                    .collect::<String>()
            )
        };
        for (index, (tab, snippets)) in chosen.into_iter().enumerate() {
            markdown.push_str(&format!("## {}. {}\n\n", index + 1, quote(tab.label())));
            for snippet in snippets {
                let link = snippet.link.replace('(', "%28").replace(')', "%29");
                markdown.push_str(&format!(
                    "> {}\n\n[{}]({link})\n\n",
                    quote(&snippet.text),
                    quote(&tab.host)
                ));
            }
        }
        let reply = notes::call(store, "create", &json!({"title":title,"markdown":markdown}))?;
        Ok(json!({"ok":true,"id":reply["doc"]["id"]}))
    }

    fn handoff(&self, store: &Store, chat: &mut Chat, p: &Value) -> io::Result<Value> {
        let sources = self.keep(p)?;
        if sources.len() < 2 {
            return Err(invalid("Choose passages from at least two tabs"));
        }
        let count = sources.len();
        let mut text = String::new();
        for (i, (tab, snippets)) in sources.into_iter().enumerate() {
            text.push_str(&format!("[{}] {}\n", i + 1, tab.host));
            for snippet in snippets {
                text.push_str(&snippet.text);
                text.push_str("\n\n");
            }
        }
        let mut question = "Compare these pages in one table. Use one column per source, cite the source numbers and mark any missing facts. Finish with the main differences.".to_string();
        if !self.topic.is_empty() {
            question.push_str(&format!("\nFocus on {}", self.topic));
        }
        chat.comparison(store, count, text, question)
    }
}

struct Desk {
    owner: u64,
    updated: Instant,
    options: Vec<Candidate>,
    pick: String,
    job: Option<Job>,
    report: Option<Report>,
}

impl Desk {
    fn list(&mut self, p: &Value) -> io::Result<Value> {
        let tabs = p["tabs"].as_array().ok_or_else(unavailable)?;
        let mut ids = HashSet::new();
        self.options = tabs
            .iter()
            .take(MAX_TABS)
            .filter_map(Candidate::new)
            .filter(|tab| ids.insert(tab.view))
            .collect();
        self.pick = id();
        let picked = p["preselected"] == true;
        if picked && (!(2..=MAX_SOURCES).contains(&tabs.len()) || tabs.len() != self.options.len()) {
            self.pick.clear();
            self.options.clear();
            return Err(invalid(
                "Some selected tabs changed or are unavailable. Choose the pages to compare.",
            ));
        }
        let entries = self
            .options
            .iter()
            .map(|tab| json!({"id":tab.id,"title":tab.label(),"host":tab.host,"checked":picked}))
            .collect::<Vec<_>>();
        Ok(
            json!({"ok":true,"pick":self.pick,"entries":entries,"limit":MAX_SOURCES,"omitted":p["omitted"].as_u64().unwrap_or(0) + (tabs.len()-self.options.len()) as u64}),
        )
    }

    fn begin(&mut self, p: &Value) -> io::Result<Value> {
        if self.pick.is_empty() || p["pick"] != self.pick {
            return Err(stale());
        }
        let topic = topic(p)?;
        let mut queue = VecDeque::new();
        for key in selected(p, 2, MAX_SOURCES)? {
            let item = self.options.iter().find(|row| row.id == key).ok_or_else(stale)?;
            queue.push_back(item.clone());
        }
        let job = Job {
            step: id(),
            queue,
            sources: Vec::new(),
            topic,
        };
        let response = job.request();
        self.job = Some(job);
        Ok(response)
    }

    fn advance(&mut self, p: &Value, enabled: bool) -> io::Result<Value> {
        if self.job.as_ref().is_none_or(|job| p["step"] != job.step) {
            return Err(stale());
        }
        let mut job = self.job.take().ok_or_else(stale)?;
        let next = job.queue.pop_front().ok_or_else(stale)?;
        let host = next.host.clone();
        let source = next.read(p).map_err(|error| invalid(&format!("{host} · {error}")))?;
        job.sources.push(source);
        if !job.queue.is_empty() {
            job.step = id();
            let response = job.request();
            self.job = Some(job);
            return Ok(response);
        }
        let report = self.report.insert(Report {
            revision: String::new(),
            topic: String::new(),
            sources: job.sources,
        });
        Ok(report.view(job.topic, enabled))
    }
}

#[derive(Default)]
pub(crate) struct Sessions(VecDeque<Desk>);

impl Sessions {
    pub(crate) fn call(&mut self, store: &Store, chat: &mut Chat, method: &str, p: &Value) -> io::Result<Value> {
        let owner = p["owner"].as_u64().ok_or_else(stale)?;
        self.0
            .retain(|d| d.updated.elapsed() < TTL && !(method == "close" && owner == d.owner));
        if method == "close" {
            return Ok(json!({"ok":true}));
        }
        let existing = self.0.iter().position(|desk| desk.owner == owner);
        let mut desk = match existing {
            Some(idx) => self.0.remove(idx).unwrap(),
            None if method == "list" => Desk {
                owner,
                updated: Instant::now(),
                options: vec![],
                pick: String::new(),
                job: None,
                report: None,
            },
            _ => return Err(stale()),
        };
        desk.updated = Instant::now();
        self.0.push_front(desk);
        self.0.truncate(MAX_DESKS);
        let desk = &mut self.0[0];
        match method {
            "cancel" => {
                desk.job = None;
                Ok(json!({"ok":true}))
            }
            "step" => desk.advance(p, chat.enabled(store)),
            _ if desk.job.is_some() => Err(invalid("Stop the current comparison first")),
            "list" => desk.list(p),
            "begin" => desk.begin(p),
            _ => {
                let report = desk
                    .report
                    .as_mut()
                    .filter(|r| r.revision == p["revision"])
                    .ok_or_else(stale)?;
                match method {
                    "find" => Ok(report.view(topic(p)?, chat.enabled(store))),
                    "note" => report.note(store, p),
                    "chat" => report.handoff(store, chat, p),
                    _ => Err(stale()),
                }
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn tab_strip_offer_is_all_or_nothing_and_does_not_read_text() -> io::Result<()> {
        let mut f = Fixture::new();
        let mut request = json!({"preselected":true,"tabs":[
            {"view":101,"title":"Island","url":"https://west.test/route"},
            {"view":102,"title":"Ferry","url":"https://east.test/ferry"}
        ]});
        let offer = f.call("list", request.clone())?;
        assert!(
            offer["entries"]
                .as_array()
                .unwrap()
                .iter()
                .all(|row| row["checked"] == true)
        );
        assert!(f.sessions.0[0].job.is_none());
        assert!(!offer.to_string().contains("/route"));
        request["tabs"][1]["url"] = json!("https://east.test/signin");
        assert!(f.call("list", request).is_err());
        assert!(f.sessions.0[0].pick.is_empty());
        Ok(())
    }

    struct Fixture {
        sessions: Sessions,
        store: Store,
        chat: Chat,
    }
    impl Drop for Fixture {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(self.store.root());
        }
    }
    impl Fixture {
        fn new() -> Self {
            Self {
                sessions: Sessions::default(),
                store: Store::new(std::env::temp_dir().join(format!("epoch-compare-{}", id()))),
                chat: Chat::default(),
            }
        }
        fn call(&mut self, method: &str, mut p: Value) -> io::Result<Value> {
            if p["owner"].is_null() {
                p["owner"] = json!(7);
            }
            self.sessions.call(&self.store, &mut self.chat, method, &p)
        }
        fn pick(&mut self) -> Value {
            let list = self
                .call(
                    "list",
                    json!({"tabs":[
                        {"view":20,"title":"A","url":"https://west.test/route?internal=omitted"},
                        {"view":21,"title":"B","url":"https://east.test/ferry"},
                        {"view":20,"title":"C","url":"https://duplicate.test/"},
                        {"view":22,"title":"Private","url":"https://example.test/signin"},
                        {"view":23,"title":"Hidden","url":"https://example.test/?access_token=secret"}
                    ]}),
                )
                .unwrap();
            assert_eq!(list["omitted"], 3);
            assert!(
                !list.to_string().contains("secret")
                    && !list.to_string().contains("route?")
                    && !list.to_string().contains("view")
            );
            json!({"pick":list["pick"],"topic":"Ferry", "keep":[list["entries"][1]["id"],list["entries"][0]["id"]]})
        }
        fn step(reply: &Value) -> Value {
            let mut input = reply["next"].clone();
            input["capture"]=json!(json!({"url":input["url"],"blocks":[[2,"text","Ferry fare €20 **[bad](test)**"],[2,"text","Canal only - omitted-body"],[2,"text","Ferry times extra-body"]]}).to_string());
            input
        }
        fn start(&mut self) -> Value {
            let picked = self.pick();
            let reply = self.call("begin", picked).unwrap();
            assert_eq!(reply["next"]["view"], 21);
            Self::step(&reply)
        }
        fn run(&mut self) -> Value {
            let first = self.start();
            let next = self.call("step", first).unwrap();
            self.call("step", Self::step(&next)).unwrap()
        }
        fn items(report: &Value) -> Value {
            json!({"revision":report["revision"],"keep": [report["sources"][0]["snippets"][0]["id"], report["sources"][1]["snippets"][0]["id"]]})
        }
    }

    #[test]
    fn in_memory_results_survive_a_cancelled_replacement_but_never_a_closed_document() {
        let mut f = Fixture::new();
        let data = f.run();
        assert_eq!(data["sources"][0]["snippets"].as_array().unwrap().len(), 2);
        assert!(data["next"].is_null());
        assert_eq!(data["enabled"], false);
        assert!(!data.to_string().contains("omitted-body"));
        let step = f.start();
        f.call("cancel", json!({})).unwrap();
        assert!(f.call("step", step).is_err());
        let search = json!({"revision":data["revision"],"topic":"Canal"});
        let found = f.call("find", search.clone()).unwrap();
        assert!(found.to_string().contains("omitted-body"));
        assert!(!found.to_string().contains("extra-body"));
        assert!(f.call("find", search).is_err());
        assert!(f.call("note", Fixture::items(&data)).is_err());
        f.call("close", json!({})).unwrap();
        assert!(f.call("note", Fixture::items(&found)).is_err());
        assert!(!f.store.root().exists());
    }
    #[test]
    fn tab_identity_traversal_and_picks_are_bound_to_the_owner_and_one_step() {
        let mut f = Fixture::new();
        let mut pick = f.pick();
        pick["owner"] = json!(8);
        assert!(f.call("begin", pick.clone()).is_err());
        pick["owner"] = json!(7);
        pick["keep"][1] = pick["keep"][0].clone();
        assert!(f.call("begin", pick).is_err());
        let mut step = f.start();
        step["view"] = json!(25);
        assert!(f.call("step", step).is_err());
        let mut step = f.start();
        step["capture"] = json!(json!({"url":"https://east.test/new","blocks":[[2,"text","tab changed"]]}).to_string());
        assert!(f.call("step", step).is_err());
        let mut step = f.start();
        step["capture"] =
            json!(json!({"url":step["url"],"sensitive":true,"blocks":[[2,"text","private"]]}).to_string());
        assert!(f.call("step", step).is_err());
        let step = f.start();
        let next = f.call("step", step.clone()).unwrap();
        assert!(f.call("step", step).is_err());
        assert!(f.call("step", Fixture::step(&next)).is_ok());
        let step = f.start();
        f.sessions.0[0].updated -= TTL;
        assert!(f.call("step", step).is_err());
    }
    #[test]
    fn notes_include_selected_quotes_only_and_escape_markdown() {
        let mut f = Fixture::new();
        let data = f.run();
        let mut forged = Fixture::items(&data);
        forged["keep"][0] = json!("invented");
        assert!(f.call("note", forged).is_err());
        let note = f.call("note", Fixture::items(&data)).unwrap();
        let file = f
            .store
            .read_json(&format!("docs/{}.json", note["id"].as_str().unwrap()))
            .unwrap()
            .unwrap();
        let text = file["markdown"].as_str().unwrap();
        assert!(text.contains("https://east.test/ferry#:~:text="));
        assert!(text.contains("Ferry fare €20") && text.contains("\\[bad\\]"));
        assert!(!text.contains("omitted-body") && !text.contains("extra-body"));
    }
    #[test]
    fn comparison_never_sends_or_privately_carries_a_url_to_chat() {
        let mut f = Fixture::new();
        let data = f.run();
        let picked = Fixture::items(&data);
        assert!(f.call("chat", picked.clone()).is_err());
        let mut send = json!({"question":"Compare fares","provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30});
        f.chat.call(&f.store, "enable", &json!({"enabled":true})).unwrap();
        f.chat.call(&f.store, "configure", &send).unwrap();
        let ticket = f.call("chat", picked).unwrap();
        let result = f.chat.call(&f.store, "inspect", &ticket).unwrap();
        assert_eq!(result["context"]["kind"], "comparison");
        assert!(result["context"]["draft"].as_str().unwrap().contains("Focus on Ferry"));
        assert!(!result.to_string().contains("omitted") && !result.to_string().contains("extra-body"));
        send["context"] = ticket["id"].clone();
        assert!(f.chat.call(&f.store, "begin", &send).is_err());
        f.chat
            .call(
                &f.store,
                "approve",
                &json!({"id":ticket["id"],"provider":"ollama","model":"small:latest"}),
            )
            .unwrap();
        let request = f.chat.call(&f.store, "begin", &send).unwrap();
        let body = request["body"].as_str().unwrap();
        assert!(body.contains("[1] east.test") && body.contains("[2] west.test") && body.contains("Ferry fare"));
        assert!(!body.contains("omitted") && !body.contains("extra-body"));
        assert!(f.chat.call(&f.store, "inspect", &ticket).is_err());
    }
}
