/*
 * Copyright (c) 2026-present, the Dot developers.
 */
use super::*;

struct Fixture {
    store: Store,
    looks: Looks,
    rev: Value,
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(self.store.root());
    }
}

impl Fixture {
    fn new() -> Self {
        let mut f = Self {
            store: Store::new(std::env::temp_dir().join(format!("dot-looks-{}", id()))),
            looks: Looks::default(),
            rev: Value::Null,
        };
        f.call("get", json!({})).unwrap();
        f
    }
    fn call(&mut self, method: &str, mut p: Value) -> io::Result<Value> {
        if p.get("revision").is_none() {
            p["revision"] = self.rev.clone();
        }
        let response = self.looks.handle(&self.store, method, &p.to_string())?;
        if let Some(revision) = response.get("revision") {
            self.rev = revision.clone();
        }
        Ok(response)
    }
}

#[test]
fn starter_text_and_controls_are_legible_after_extreme_tints() {
    assert_eq!(STARTERS.len(), 5);
    for (_, look) in STARTERS.iter() {
        for value in ["#ffffff", "#000000", "#8231ff", "#faff02", "#ff6a2b", "#00ffa8"] {
            let accent = Color::parse(value).unwrap();
            let rendered = look.palette.render(&Adjust {
                accent: Some(accent),
                tint: Some(accent),
                strength: 20,
            });
            for scheme in ["dark", "light"] {
                let mode = &rendered[scheme];
                let color = |key: &str| Color::parse(mode[key].as_str().unwrap()).unwrap();
                for ink in ["fg", "muted", "soft", "link", "warn", "jade", "iris", "sea"] {
                    for surface in ["bg", "field", "hover", "active", "panel", "mark"] {
                        assert!(
                            color(ink).contrast(color(surface)) >= 4.5,
                            "{} {scheme} {ink} on {surface}",
                            look.name
                        );
                    }
                }
                assert!(color("fill").contrast(Color::WHITE) >= 4.5);
            }
        }
    }
}

#[test]
fn preview_never_changes_chrome_or_disk_and_undo_survives_failed_apply() {
    let mut f = Fixture::new();
    let initial = f.call("frame", json!({})).unwrap();
    assert_eq!(initial["active"], false);
    let mut ink = json!({"id":"ink","mode":"dark","adjust":{"strength":5,"tint":"#ff0022","accent":"#ff9988"}});
    let preview = f.call("preview", ink.clone()).unwrap();
    assert_eq!(f.call("frame", json!({})).unwrap(), initial);
    assert!(!f.store.root().join(PATH).exists());
    let first = f.rev.clone();
    let applied = f.call("apply", ink.clone()).unwrap();
    assert_eq!(applied["undo"], true);
    let frame = f.call("frame", json!({})).unwrap();
    assert_eq!(frame["colors"], preview["colors"]);
    assert_eq!(frame["mode"], "dark");
    assert_eq!(frame["material"], "ink");
    assert!(f.call("reset", json!({"revision":first})).is_err());
    let from_disk = Looks::default().answer(&f.store, "frame", "{}");
    assert_eq!(from_disk, frame);
    ink["adjust"]["strength"] = json!(255);
    assert!(f.call("apply", ink).is_err());
    let other = Store::new(f.store.root().join(PATH));
    assert!(
        f.looks
            .handle(&other, "reset", &json!({"revision":f.rev}).to_string())
            .is_err()
    );
    assert_eq!(f.call("frame", json!({})).unwrap(), frame);
    let undo = f.call("undo", json!({})).unwrap();
    assert_eq!(undo["undo"], false);
    assert_eq!(f.call("frame", json!({})).unwrap(), initial);
    assert!(f.call("undo", json!({})).is_err());
}

#[test]
fn local_colors_only_are_saved_and_removing_an_active_theme_restores_the_browser() {
    let mut f = Fixture::new();
    let mut tokens: Value = serde_json::from_str(include_str!("light.json")).unwrap();
    tokens["assets"] = json!(["file:///should-not-be-saved"]);
    tokens["style"] = json!("url(https://should-not-load.test)");
    tokens["plugin"] = json!({"script":"do-something"});
    tokens["accent"] = json!("url(https://outside.test)");
    let install = |v: &Value| json!({"name":"A coastal day","tokens":v.to_string()});
    assert!(f.call("install", install(&tokens)).is_err());
    tokens["accent"] = json!("#4c5ea1");
    let book = f.call("install", install(&tokens)).unwrap();
    let last = book["looks"].as_array().unwrap().last().unwrap();
    assert_eq!(last["colors"]["light"]["accent"], "#4c5ea1");
    assert_eq!(last["colors"]["dark"]["bg"], "#09090a");
    assert!(f.call("install", install(&tokens)).is_err());
    assert!(f.call("remove", json!({"id":"classic"})).is_err());
    assert!(
        f.call("install", json!({"name":"Test","tokens":"x".repeat(MAX_IMPORT+1)}))
            .is_err()
    );
    let raw = std::fs::read_to_string(f.store.root().join(PATH)).unwrap();
    for token in [
        "http",
        "file:",
        "plugin",
        "should-not",
        "do-something",
        "style",
        "assets",
    ] {
        assert!(!raw.contains(token));
    }
    let id = last["id"].clone();
    let applied = f
        .call("apply", json!({"id":id,"mode":"auto","adjust":{"strength":0}}))
        .unwrap();
    assert_eq!(applied["selected"], id);
    assert_eq!(f.call("frame", json!({})).unwrap()["active"], true);
    f.call("remove", json!({"id":id})).unwrap();
    assert_eq!(f.call("frame", json!({})).unwrap()["active"], false);
    assert!(
        !std::fs::read_to_string(f.store.root().join(PATH))
            .unwrap()
            .contains("A coastal day")
    );
    assert!(!f.store.root().join("looks.json.bak.1").exists());
    let undo = f.call("undo", json!({})).unwrap();
    assert_eq!(undo["selected"], id);
}
