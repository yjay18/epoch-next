/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Each space is a named set of regular web tabs in the current profile. A save is
//! explicit. The browser never has to serialize page state or close a live tab.
use crate::{groups, notes, page_context, split::Pair, storage::Store};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet, VecDeque};
use std::io;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};
use uuid::Uuid;

mod switcher;

const FILE: &str = "spaces.json";
const MAX_FILE: usize = 2 * 1024 * 1024;
const MAX_TABS: usize = 128;
const MAX_SPACES: usize = 32;
const COLORS: &[&str] = &["coral", "amber", "moss", "blue", "violet", "rose"];

fn error(text: &str) -> io::Error {
    io::Error::other(text)
}

fn invalid() -> io::Error {
    error("Invalid space")
}

fn uid() -> String {
    Uuid::new_v4().simple().to_string()
}

fn label(raw: &str) -> io::Result<String> {
    let name = raw.trim();
    if name.is_empty()
        || name
            .chars()
            .any(|c| c.is_control() || matches!(c, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'))
        || name.encode_utf16().count() > 24
    {
        return Err(error("Use a name of 1 to 24 characters"));
    }
    Ok(name.into())
}

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
struct Tab {
    url: String,
    title: String,
    pinned: bool,
}

impl Tab {
    fn new(raw: &str, title: &str, pinned: bool) -> Option<Self> {
        let url = page_context::restorable(raw)?;
        let safe = title.split_whitespace().collect::<Vec<_>>().join(" ");
        let cleaned: String = safe
            .chars()
            .filter(|c| !c.is_control() && !matches!(c, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'))
            .take(200)
            .collect();
        let mut title = cleaned.split_whitespace().collect::<Vec<_>>().join(" ");
        if title.is_empty() {
            title = url.host_str()?.chars().take(200).collect();
        }
        Some(Self {
            url: url.into(),
            title,
            pinned,
        })
    }

    fn note_link(&self) -> String {
        let mut text = String::new();
        for c in self.title.chars() {
            if "\\[]_*()#>\x60<>!~|".contains(c) {
                text.push('\\');
            }
            text.push(c);
        }
        let url = self.url.replace('(', "%28").replace(')', "%29").replace(' ', "%20");
        format!("- [{text}]({url})")
    }
}

#[derive(Clone, Debug, Default, Serialize, Deserialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
struct Tabs {
    tabs: Vec<Tab>,
    focus: usize,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    splits: Vec<Pair>,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    groups: Vec<groups::Group>,
}

impl Tabs {
    fn from_window(p: &Value) -> io::Result<Self> {
        let raw = p["tabs"].as_array().ok_or_else(invalid)?;
        if raw.len() > 512 {
            return Err(error("Choose a window with fewer tabs"));
        }
        let mut indices = HashMap::<String, usize>::new();
        let mut tabs = Vec::<Tab>::new();
        let mut slots = HashMap::new();
        let splits = p
            .get("splits")
            .map(|v| serde_json::from_value::<Vec<Pair>>(v.clone()))
            .transpose()?
            .unwrap_or_default();
        let groups = p
            .get("groups")
            .map(|v| serde_json::from_value::<Vec<groups::Group>>(v.clone()))
            .transpose()?
            .unwrap_or_default();
        let mut active = None;
        for row in raw {
            let Some(tab) = Tab::new(
                row["url"].as_str().unwrap_or_default(),
                row["title"].as_str().unwrap_or_default(),
                row["pinned"] == true,
            ) else {
                continue;
            };
            let index = if let Some(&same) = indices.get(&tab.url) {
                tabs[same].pinned |= tab.pinned;
                same
            } else {
                let index = tabs.len();
                indices.insert(tab.url.clone(), index);
                tabs.push(tab);
                index
            };
            if let Some(slot) = row["slot"].as_u64()
                && (!splits.is_empty() || !groups.is_empty())
            {
                slots.insert(slot, tabs[index].url.clone());
            }
            if row["active"] == true {
                active = Some(index);
            }
        }
        if tabs.is_empty() {
            return Err(error("Open a regular web page in this window first"));
        }
        let active = active.map(|i| tabs[i].url.clone());
        // Stable sort preserves strip order within each section, even after deduplication.
        tabs.sort_by_key(|t| !t.pinned);
        let focus = tabs
            .iter()
            .position(|t| Some(&t.url) == active.as_ref())
            .unwrap_or_default();
        let index: HashMap<_, _> = tabs.iter().enumerate().map(|(i, t)| (&t.url, i as u64)).collect();
        let slots = slots.into_iter().map(|(id, url)| (id, index[&url])).collect();
        Ok(Self::mapped(tabs, focus, &splits, &groups, &slots))
    }

    fn selection(&self, p: &Value) -> io::Result<Self> {
        let keep = p["keep"].as_array().ok_or_else(invalid)?;
        // A blank Space starts on the built-in Home page. An empty selection
        // in a populated Space must never clear its saved tabs by accident.
        if self.tabs.is_empty() && keep.is_empty() && p["focus"] == 0 {
            return Ok(Self::default());
        }
        if keep.is_empty() || keep.len() > MAX_TABS {
            return Err(error("Choose 1 to 128 tabs"));
        }
        let chosen = keep
            .iter()
            .map(|n| n.as_u64().filter(|i| *i < self.tabs.len() as u64).ok_or_else(invalid))
            .collect::<Result<HashSet<_>, _>>()?;
        if keep.len() != chosen.len() {
            return Err(invalid());
        }
        let selected = p["focus"]
            .as_u64()
            .filter(|f| chosen.contains(f))
            .ok_or_else(|| error("Choose a starting tab"))?;
        let mut focus = 0;
        let mut tabs = vec![];
        let mut slots = HashMap::new();
        for (i, tab) in self.tabs.iter().enumerate() {
            if !chosen.contains(&(i as u64)) {
                continue;
            }
            if selected == i as u64 {
                focus = tabs.len();
            }
            slots.insert(i as u64, tabs.len() as u64);
            tabs.push(tab.clone());
        }
        Ok(Self::mapped(tabs, focus, &self.splits, &self.groups, &slots))
    }

    fn mapped(
        tabs: Vec<Tab>,
        focus: usize,
        splits: &[Pair],
        groups: &[groups::Group],
        slots: &HashMap<u64, u64>,
    ) -> Self {
        let splits = crate::split::remap(splits, slots);
        let pins = tabs.iter().map(|t| t.pinned).collect::<Vec<_>>();
        let groups = groups::remap(groups, slots, &pins, &splits);
        Self {
            tabs,
            focus,
            splits,
            groups,
        }
    }

    fn note(&self, store: &Store, name: &str) -> io::Result<Value> {
        if self.tabs.is_empty() {
            return Err(error("Add a page before saving links to Notes"));
        }
        if self.tabs.len() > MAX_TABS {
            return Err(error("Collect up to 128 pages at a time"));
        }
        let title = format!("Tabs · {}", name.replace(['/', '\\'], " "));
        let markdown = self.tabs.iter().map(Tab::note_link).collect::<Vec<_>>().join("\n");
        let reply = notes::call(store, "create", &json!({"title":title,"markdown":markdown}))?;
        let id = reply["doc"]["id"]
            .as_str()
            .ok_or_else(|| error("Could not save this note"))?;
        Ok(json!({"ok":true,"id":id,"count":self.tabs.len()}))
    }

    fn valid(&self) -> bool {
        if self.tabs.is_empty() {
            return self == &Self::default();
        }
        if self.tabs.len() > MAX_TABS || self.focus >= self.tabs.len() {
            return false;
        }
        let mut paired = HashSet::new();
        if !self.splits.iter().all(|pair| {
            pair.valid()
                && pair.left < self.tabs.len() as u64
                && pair.right < self.tabs.len() as u64
                && paired.insert(pair.left)
                && paired.insert(pair.right)
        }) {
            return false;
        }
        if !self.groups.is_empty()
            && !groups::valid(
                &self.groups,
                &self.tabs.iter().map(|t| t.pinned).collect::<Vec<_>>(),
                &self.splits,
            )
        {
            return false;
        }
        let mut seen = HashSet::new();
        let mut unpinned = false;
        self.tabs.iter().all(|tab| {
            unpinned |= !tab.pinned;
            !(tab.pinned && unpinned)
                && seen.insert(&tab.url)
                && Tab::new(&tab.url, &tab.title, tab.pinned).is_some_and(|t| t.url == tab.url && t.title == tab.title)
        })
    }
}

#[derive(Clone, Debug, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Space {
    id: String,
    revision: String,
    name: String,
    color: String,
    at: u64,
    pages: Tabs,
}

impl Space {
    fn matches(&self, query: &str) -> bool {
        query.is_empty()
            || self.name.to_lowercase().contains(query)
            || self
                .pages
                .tabs
                .iter()
                .any(|t| t.title.to_lowercase().contains(query) || t.url.to_lowercase().contains(query))
    }

    fn summary(&self) -> Value {
        json!({"id":self.id,"revision":self.revision,"name":self.name,"color":self.color,
               "at":self.at,"count":self.pages.tabs.len()})
    }
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Catalog {
    version: u8,
    spaces: Vec<Space>,
}

impl Catalog {
    fn read(store: &Store) -> io::Result<Self> {
        let path = store.resolve(FILE)?;
        if !path.try_exists()? {
            return Ok(Self {
                version: 1,
                spaces: vec![],
            });
        }
        let info = path.metadata()?;
        if !info.is_file() || info.len() > MAX_FILE as u64 {
            return Err(invalid());
        }
        let data: Self =
            serde_json::from_slice(&std::fs::read(path)?).map_err(|_| error("Could not read the saved spaces"))?;
        let mut ids = HashSet::new();
        let mut names = HashSet::new();
        let mut revisions = HashSet::new();
        let is_id = |s: &str| s.len() == 32 && s.bytes().all(|b| b.is_ascii_hexdigit());
        if data.version != 1
            || data.spaces.len() > MAX_SPACES
            || data.spaces.iter().any(|s| {
                !is_id(&s.id)
                    || !is_id(&s.revision)
                    || !ids.insert(&s.id)
                    || !revisions.insert(&s.revision)
                    || !names.insert(s.name.to_lowercase())
                    || label(&s.name).as_ref().ok() != Some(&s.name)
                    || !COLORS.contains(&s.color.as_str())
                    || !s.pages.valid()
            })
        {
            return Err(error("The saved spaces need repair"));
        }
        Ok(data)
    }

    fn get(&self, p: &Value) -> io::Result<&Space> {
        let space = self
            .spaces
            .iter()
            .find(|s| p["id"] == s.id)
            .ok_or_else(|| error("This space no longer exists"))?;
        if p["revision"] != space.revision {
            return Err(error("This space changed. Reopen it and try again."));
        }
        Ok(space)
    }

    fn write(&self, store: &Store) -> io::Result<()> {
        let bytes = serde_json::to_vec(self)?;
        if bytes.len() > MAX_FILE {
            return Err(error("Saved spaces are full"));
        }
        store.write_bytes_no_backup(FILE, &bytes)
    }
}

struct Draft {
    id: String,
    created: Instant,
    pages: Tabs,
}

struct Editor {
    ticket: String,
    created: Instant,
    name: String,
    revision: Option<String>,
}

#[derive(Default)]
pub(crate) struct Spaces {
    catalog: Option<Catalog>,
    drafts: VecDeque<Draft>,
    editors: VecDeque<Editor>,
}

impl Spaces {
    fn commit(&mut self, store: &Store, catalog: Catalog) -> io::Result<()> {
        catalog.write(store)?;
        self.catalog = Some(catalog);
        Ok(())
    }

    fn preview(&mut self, pages: Tabs) -> Value {
        let id = uid();
        let result = json!({"ok":true,"draft":id,"pages":pages});
        self.drafts.push_front(Draft {
            id,
            created: Instant::now(),
            pages,
        });
        self.drafts.truncate(4);
        result
    }

    pub(crate) fn call(&mut self, store: &Store, method: &str, p: &Value) -> io::Result<Value> {
        self.drafts.retain(|d| d.created.elapsed() < Duration::from_secs(600));
        self.editors.retain(|e| e.created.elapsed() < Duration::from_secs(60));
        match method {
            "landing" => return switcher::landing(p).ok_or_else(invalid),
            "collect" => {
                let tabs = Tabs::from_window(p)?;
                let name = p["date"]
                    .as_str()
                    .and_then(|s| label(s).ok())
                    .unwrap_or_else(|| "Window".into());
                return tabs.note(store, &name);
            }
            "preview" => return Ok(self.preview(Tabs::from_window(p)?)),
            "blank" => return Ok(self.preview(Tabs::default())),
            "discard" => {
                self.drafts.retain(|d| p["draft"] != d.id);
                return Ok(json!({"ok":true}));
            }
            _ => {}
        }
        if self.catalog.is_none() {
            self.catalog = Some(Catalog::read(store)?);
        }
        let catalog = self.catalog.as_ref().unwrap();
        match method {
            "switcher" => switcher::menu(catalog, p),
            "prepareEditor" => {
                let revision = match p["edit"].as_str() {
                    Some("new") => None,
                    Some("rename") => {
                        let identity = catalog
                            .spaces
                            .iter()
                            .find(|s| p["revision"] == s.revision)
                            .ok_or_else(|| error("Open a saved Space first, then rename it in its window."))?;
                        Some(identity.revision.clone())
                    }
                    _ => return Err(invalid()),
                };
                let input = p["query"].as_str().ok_or_else(invalid)?.trim();
                let name = if input.is_empty() { String::new() } else { label(input)? };
                let ticket = uid();
                let result = json!({"ok":true,"ticket":ticket});
                self.editors.push_front(Editor {
                    ticket,
                    created: Instant::now(),
                    name,
                    revision,
                });
                self.editors.truncate(4);
                Ok(result)
            }
            "takeEditor" => {
                let editor = self
                    .editors
                    .iter()
                    .position(|e| p["ticket"] == e.ticket)
                    .and_then(|i| self.editors.remove(i))
                    .ok_or_else(|| error("This command expired. Enter it again to edit your Space."))?;
                let mut result = if let Some(revision) = editor.revision {
                    let space = catalog
                        .spaces
                        .iter()
                        .find(|s| s.revision == revision)
                        .ok_or_else(|| error("This Space changed. Open it again to rename it."))?;
                    json!({"ok":true,"space":space})
                } else {
                    self.preview(Tabs::default())
                };
                if !editor.name.is_empty() {
                    result["name"] = json!(editor.name);
                }
                Ok(result)
            }
            "list" => {
                let q = p["query"]
                    .as_str()
                    .unwrap_or_default()
                    .trim()
                    .chars()
                    .take(128)
                    .collect::<String>()
                    .to_lowercase();
                let rows = catalog
                    .spaces
                    .iter()
                    .filter(|s| s.matches(&q))
                    .map(Space::summary)
                    .collect::<Vec<_>>();
                Ok(json!({"ok":true,"items":rows,"total":catalog.spaces.len(),"colors":COLORS}))
            }
            "identity" => {
                let space = catalog
                    .spaces
                    .iter()
                    .find(|s| p["revision"] == s.revision)
                    .ok_or_else(invalid)?;
                Ok(json!({"ok":true,"space":space.summary()}))
            }
            "get" | "open" => Ok(json!({"ok":true,"space":catalog.get(p)?})),
            "note" => {
                let space = catalog.get(p)?;
                space.pages.note(store, &space.name)
            }
            "remove" => {
                let old = catalog.get(p)?;
                let mut next = catalog.clone();
                next.spaces.retain(|s| s.id != old.id);
                let result = json!({"ok":true,"retired":old.revision});
                self.commit(store, next)?;
                Ok(result)
            }
            "save" => {
                let name = label(p["name"].as_str().ok_or_else(invalid)?)?;
                let color = p["color"].as_str().filter(|s| COLORS.contains(s)).ok_or_else(invalid)?;
                let existing = if p["id"].is_null() { None } else { Some(catalog.get(p)?) };
                if existing.is_none() && catalog.spaces.len() >= MAX_SPACES {
                    return Err(error("You can keep up to 32 spaces"));
                }
                let id = existing.map(|s| s.id.clone()).unwrap_or_else(uid);
                if catalog
                    .spaces
                    .iter()
                    .any(|s| s.id != id && s.name.to_lowercase() == name.to_lowercase())
                {
                    return Err(error("A space already uses that name"));
                }
                let pages = if let Some(draft) = p["draft"].as_str() {
                    let staged = self
                        .drafts
                        .iter()
                        .find(|d| d.id == draft)
                        .ok_or_else(|| error("This preview expired. Preview the window again."))?;
                    staged.pages.selection(p)?
                } else {
                    existing.ok_or_else(invalid)?.pages.selection(p)?
                };
                let space = Space {
                    id: id.clone(),
                    revision: uid(),
                    name,
                    color: color.into(),
                    at: SystemTime::now()
                        .duration_since(UNIX_EPOCH)
                        .unwrap_or_default()
                        .as_millis() as u64,
                    pages,
                };
                let mut reply = json!({"ok":true,"space":space});
                if let Some(previous) = existing {
                    if previous.pages == space.pages {
                        reply["sameLayoutAs"] = json!(previous.revision);
                    } else {
                        reply["retired"] = json!(previous.revision);
                    }
                }
                let mut next = catalog.clone();
                next.spaces.retain(|s| s.id != id);
                next.spaces.insert(0, space);
                self.commit(store, next)?;
                self.drafts.retain(|d| p["draft"] != d.id);
                Ok(reply)
            }
            _ => Err(invalid()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    struct Scratch(Store);

    impl Scratch {
        fn new() -> Self {
            Self(Store::new(std::env::temp_dir().join(format!("dot-spaces-{}", uid()))))
        }
    }
    impl Drop for Scratch {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(self.0.root());
        }
    }

    fn window() -> Value {
        json!({"tabs":[
            {"url":"about:settings"},
            {"url":"https://shore.test/birds?a=(b)#gulls","title":"A [link](invalid) \n *birds*"},
            {"url":"https://shore.test/birds?a=(b)#gulls","active":true},
            {"url":"https://example.test/","title":"Field guide","pinned":true},
            {"url":"https://example.test/?access_token=secret"},
            {"url":"file:///tmp/test"},
            {"url":"https://x:p@local.test"},
            {"url":"javascript:alert()"},
        ]})
    }
    fn preview(s: &mut Spaces, store: &Store) -> Value {
        let reply = s.call(store, "preview", &window()).unwrap();
        assert_eq!(reply["pages"]["tabs"].as_array().unwrap().len(), 2);
        assert!(reply["pages"]["tabs"][0]["pinned"] == true);
        assert_eq!(reply["pages"]["focus"], 1);
        assert!(!reply.to_string().contains("secret"));
        json!({"draft":reply["draft"],"name":"Coast","color":"moss","keep":[0,1],"focus":1})
    }

    #[test]
    fn a_blank_space_has_no_page_destination_and_only_the_chosen_layout_can_be_renamed() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut s = Spaces::default();
        let command = json!({"edit":"new","query":"Field notes","tabs":[{"url":"https://ignored.test/"}]});
        let ticket = s.call(store, "prepareEditor", &command).unwrap();
        assert_eq!(s.call(store, "list", &json!({})).unwrap()["total"], 0);
        assert!(!ticket.to_string().contains("Field notes"));
        let draft = s.call(store, "takeEditor", &ticket).unwrap();
        assert!(s.call(store, "takeEditor", &ticket).is_err());
        assert_eq!(draft["name"], "Field notes");
        assert_eq!(draft["pages"], json!({"tabs":[],"focus":0}));
        let save = json!({"draft":draft["draft"],"name":draft["name"],"keep":[],"focus":0,"color":"blue"});
        let old = s.call(store, "save", &save).unwrap()["space"].clone();
        assert!(s.call(store, "note", &old).is_err());
        let rename = json!({"edit":"rename","query":"Fieldwork","revision":old["revision"]});
        let stale = s.call(store, "prepareEditor", &rename).unwrap();
        let ticket = s.call(store, "prepareEditor", &rename).unwrap();
        let next = s.call(store, "takeEditor", &ticket).unwrap();
        assert_eq!(next["space"], old);
        let update =
            json!({"id":old["id"],"revision":old["revision"],"name":next["name"],"keep":[],"focus":0,"color":"rose"});
        let reply = s.call(store, "save", &update).unwrap();
        assert_eq!(reply["sameLayoutAs"], old["revision"]);
        assert!(s.call(store, "identity", &old).is_err());
        let identity = s.call(store, "identity", &reply["space"]).unwrap();
        assert_eq!(identity["space"]["name"], "Fieldwork");
        assert!(identity["space"]["pages"].is_null());
        assert!(s.call(store, "takeEditor", &stale).is_err());
        assert!(s.call(store, "prepareEditor", &rename).is_err());
        let mut fresh = Spaces::default();
        let page = fresh.call(store, "open", &reply["space"]).unwrap();
        assert_eq!(page["space"]["name"], "Fieldwork");
        assert_eq!(page["space"]["pages"], draft["pages"]);
        let mut replace = preview(&mut fresh, store);
        replace["id"] = page["space"]["id"].clone();
        replace["revision"] = page["space"]["revision"].clone();
        let result = fresh.call(store, "save", &replace).unwrap();
        assert!(result["sameLayoutAs"].is_null());
        assert_eq!(result["retired"], page["space"]["revision"]);
        assert_eq!(result["space"]["pages"]["tabs"].as_array().unwrap().len(), 2);
    }

    #[test]
    fn editing_commands_are_ephemeral_and_require_a_valid_name_and_window() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut s = Spaces::default();
        for invalid in [
            json!({"edit":"rename","query":"Trip"}),
            json!({"edit":"new","query":"\u{202e}"}),
            json!({"edit":"new","query":"a".repeat(25)}),
        ] {
            assert!(s.call(store, "prepareEditor", &invalid).is_err());
        }
        let ticket = s
            .call(store, "prepareEditor", &json!({"edit":"new","query":""}))
            .unwrap();
        s.editors[0].created -= Duration::from_secs(61);
        assert!(s.call(store, "takeEditor", &ticket).is_err());
        let blank = s.call(store, "blank", &window()).unwrap();
        assert!(
            s.call(
                store,
                "save",
                &json!({"draft":blank["draft"],"name":"X","color":"rose","keep":[0],"focus":0})
            )
            .is_err()
        );
        assert!(
            !Tabs {
                focus: 1,
                ..Default::default()
            }
            .valid()
        );
    }

    #[test]
    fn groups_follow_the_kept_tabs_and_never_own_a_pin_or_half_a_split() {
        let p = json!({"tabs":[
            {"slot":10,"url":"https://news.test"},
            {"slot":11,"url":"https://middle.test"},
            {"slot":12,"url":"https://notes.test","pinned":true},
            {"slot":13,"url":"https://middle.test"},
            {"slot":14,"url":"https://mail.test/?access_token=secret"},
            {"slot":15,"url":"https://sound.test"}
        ],"splits":[{"left":10,"right":11,"ratio":480}],
          "groups":[{"name":"From work","color":2,"folded":true,"slots":[10,12,14]},
                    {"name":"Evening","color":3,"slots":[13,15]}]});
        let mut pages = Tabs::from_window(&p).unwrap();
        assert!(pages.valid());
        assert_eq!(pages.groups.len(), 2);
        assert_eq!(pages.groups[0].slots, [1, 2]);
        assert_eq!(pages.groups[1].slots, [3]);
        let kept = pages.selection(&json!({"focus":1,"keep":[1,3]})).unwrap();
        assert_eq!(kept.groups[0].slots, [0]);
        assert!(kept.groups[0].folded);
        assert_eq!(kept.groups[1].slots, [1]);
        assert!(kept.valid());
        pages.groups[1].slots.push(2);
        assert!(!pages.valid());
        pages.groups[1].slots = vec![0];
        assert!(!pages.valid());
        pages.groups[1].slots = vec![3];
        pages.groups[0].slots.pop();
        assert!(!pages.valid());
        pages.groups.clear();
        let legacy = serde_json::to_value(&pages).unwrap();
        assert!(legacy.get("groups").is_none());
        assert!(serde_json::from_value::<Tabs>(legacy).unwrap().valid());
    }

    #[test]
    fn split_indices_survive_pinning_and_drop_missing_or_duplicate_sides() {
        let data = json!({"tabs":[
            {"slot":10,"url":"https://news.test"},
            {"slot":11,"url":"https://middle.test"},
            {"slot":12,"url":"https://notes.test","pinned":true},
            {"slot":13,"url":"https://middle.test"},
            {"slot":14,"url":"https://mail.test/?access_token=secret"}
        ], "splits":[
            {"left":13,"right":11,"ratio":460},
            {"left":10,"right":12,"ratio":690},
            {"left":11,"right":14,"ratio":500}
        ]});
        let mut pages = Tabs::from_window(&data).unwrap();
        assert!(pages.valid());
        assert_eq!(
            pages.splits,
            [Pair {
                left: 1,
                right: 0,
                ratio: 690
            }]
        );
        let kept = pages.selection(&json!({"focus":0,"keep":[0,1]})).unwrap();
        assert_eq!(kept.splits, pages.splits);
        assert!(
            pages
                .selection(&json!({"focus":1,"keep":[1,2]}))
                .unwrap()
                .splits
                .is_empty()
        );
        pages.splits.push(Pair {
            left: 2,
            right: 1,
            ratio: 400,
        });
        assert!(!pages.valid());
    }

    #[test]
    fn previews_filter_deduplicate_and_restore_the_chosen_starting_page() {
        let tmp = Scratch::new();
        let store = &tmp.0;
        let mut s = Spaces::default();
        let request = preview(&mut s, store);
        assert!(!store.root().exists());
        let reply = s.call(store, "save", &request).unwrap();
        let space = &reply["space"];
        let mut restart = Spaces::default();
        let results = restart.call(store, "list", &json!({"query":"gULLs"})).unwrap();
        assert_eq!(results["items"][0]["count"], 2);
        assert_eq!(restart.call(store, "open", space).unwrap()["space"], *space);
        let note = restart.call(store, "note", space).unwrap();
        let saved = notes::call(store, "get", &note).unwrap();
        let text = saved["doc"]["markdown"].as_str().unwrap();
        assert!(text.contains("A \\[link\\]\\(invalid\\) \\*birds\\*"));
        assert!(text.contains("https://shore.test/birds?a=%28b%29#gulls"));
        assert_eq!(text.lines().count(), 2);
        assert!(!text.contains("secret"));
        restart.call(store, "remove", space).unwrap();
        assert!(Spaces::default().call(store, "get", space).is_err());
        assert!(!store.root().join("spaces.json.bak.1").exists());
    }
    #[test]
    fn stale_updates_foreign_urls_and_duplicates_cannot_replace_saved_tabs() {
        let tmp = Scratch::new();
        let store = &tmp.0;
        let mut s = Spaces::default();
        let mut request = preview(&mut s, store);
        let original = s.call(store, "save", &request).unwrap()["space"].clone();
        request["name"] = json!("Another");
        assert!(s.call(store, "save", &request).is_err());
        let mut other = preview(&mut s, store);
        other["name"] = json!(" cOAST ");
        assert!(s.call(store, "save", &other).is_err());
        let mut edit = json!({"id":original["id"],"revision":original["revision"],"color":"blue","name":"Travel",
            "keep":[1],"focus":1,"tabs":[{"url":"https://injected.test"}]});
        let next = s.call(store, "save", &edit).unwrap()["space"].clone();
        assert_eq!(next["pages"]["focus"], 0);
        assert!(!next.to_string().contains("injected"));
        assert!(s.call(store, "remove", &original).is_err());
        assert!(s.call(store, "save", &edit).is_err());
        edit["revision"] = next["revision"].clone();
        edit["keep"] = json!([0, 0]);
        assert!(s.call(store, "save", &edit).is_err());
        assert_eq!(Spaces::default().call(store, "get", &next).unwrap()["space"], next);
        assert!(s.call(store, "collect", &window()).unwrap()["id"].is_string());
    }
    #[test]
    fn failed_writes_keep_the_old_state_and_malformed_files_never_trigger_navigation() {
        let tmp = Scratch::new();
        let store = &tmp.0;
        let mut s = Spaces::default();
        let request = preview(&mut s, store);
        assert_eq!(s.call(store, "list", &Value::Null).unwrap()["total"], 0);
        fs::create_dir_all(store.root().join(FILE)).unwrap();
        assert!(s.call(store, "save", &request).is_err());
        assert_eq!(s.call(store, "list", &Value::Null).unwrap()["total"], 0);
        fs::remove_dir(store.root().join(FILE)).unwrap();
        let space = s.call(store, "save", &request).unwrap()["space"].clone();
        let mut data = store.read_json(FILE).unwrap().unwrap();
        data["spaces"][0]["pages"]["tabs"][0]["url"] = json!("file:///tmp/private");
        store.write_json(FILE, &data).unwrap();
        let mut restart = Spaces::default();
        assert!(restart.call(store, "open", &space).is_err());
        assert!(restart.call(store, "remove", &space).is_err());
        assert_eq!(store.read_json(FILE).unwrap().unwrap(), data);
    }
    #[test]
    fn a_preview_cannot_inject_or_open_unsaved_pages() {
        let tmp = Scratch::new();
        let store = &tmp.0;
        let mut s = Spaces::default();
        let mut p = preview(&mut s, store);
        s.drafts[0].created -= Duration::from_secs(601);
        assert!(s.call(store, "save", &p).is_err());
        p["draft"] = Value::Null;
        p["pages"] = window();
        assert!(s.call(store, "save", &p).is_err());
        assert!(s.call(store, "open", &p).is_err());
        assert!(!store.root().exists());
    }
}
