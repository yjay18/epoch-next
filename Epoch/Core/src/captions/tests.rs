/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::fs;

struct Scratch(Store);
impl Scratch {
    fn new() -> Self {
        Self(Store::new(std::env::temp_dir().join(format!("caption-test-{}", id()))))
    }
}
impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(self.0.root());
    }
}

fn page() -> Value {
    json!({"view":100,"url":"https://radio.example/sounds?collection=quiet","title":"Coastal walks","private":false,"capture":false})
}
fn track() -> Value {
    json!({"index":2,"label":"English","language":"en","captions":true,"showing":true})
}
fn menu() -> Value {
    json!({"source":page(),"report":{"namespace":1001,"doc":81,"media":[
        {"node":656,"asset":101,"playing":false,"video":true,"tracks":[track()]},
        {"node":658,"asset":505,"playing":true,"video":false,"tracks":[
            {"index":0,"label":"Irish","language":"ga","captions":false,"showing":false},track()]}
    ]}})
}
fn packet(state: &Value, at: i64, text: &str) -> Value {
    json!({"owner":state["owner"],"revision":state["revision"],"source":page(),"report":{
        "namespace":1001,"doc":81,"source":{"node":658,"asset":505,"playing":true,"video":false,
        "track":track(),"position":at,"rate":2.,"next":at+500,"lines":[
            {"start":at,"end":at+500,"text":text}
        ]}
    }})
}

#[test]
fn no_captures_or_private_sources_and_no_data_in_the_command() {
    for (field, val) in [
        ("private", json!(true)),
        ("capture", json!(true)),
        ("private", Value::Null),
        ("url", json!("https://user:pw@example.org/movie")),
        ("url", json!("https://a.test/session?token=redacted")),
    ] {
        let mut p = menu();
        p["source"][field] = val;
        assert!(Session::new(&p).is_err());
    }
    let mut p = menu();
    p["report"]["media"] = json!([]);
    assert!(Session::new(&p).is_err());
    let session = Session::new(&menu()).unwrap();
    let state = session.state();
    assert_eq!(state["choices"][0]["title"], "Audio 2 · English · en");
    assert!(!state.to_string().contains("collection"));
    assert!(state["request"].as_str().unwrap().contains("\"node\":658"));
    assert_eq!(crate::bar::suggestions("/captions", true, true, 10).unwrap(), json!([]));
    assert_eq!(
        crate::bar::resolve("/subtitles", &[], false).unwrap().url,
        "about:epoch?action=captions"
    );
}

#[test]
fn every_update_is_bound_to_the_same_media_and_document() {
    let store = Scratch::new();
    let mut all = Captions::default();
    let state = all.call(&store.0, "open", &menu()).unwrap();
    let p = packet(&state, 3000, "<v Host>Turn <b>left</b> on &lt;Pier&gt; &amp; look up.");
    for path in [
        "/owner",
        "/revision",
        "/source/view",
        "/source/url",
        "/source/title",
        "/report/doc",
        "/report/namespace",
        "/report/source/node",
        "/report/source/asset",
        "/report/source/track/index",
        "/report/source/track/label",
        "/report/source/track/language",
        "/report/source/track/captions",
    ] {
        let mut q = p.clone();
        *q.pointer_mut(path).unwrap() = Value::Null;
        assert!(all.call(&store.0, "tick", &q).is_err(), "{path}");
    }
    let frame = all.call(&store.0, "tick", &p).unwrap();
    assert_eq!(frame["line"], "Turn left on <Pier> & look up.");
    assert_eq!(frame["delay"], 250);
    assert_eq!(frame["position"], "0:03");
    let active = all.0.as_ref().unwrap();
    assert!(active.seek(&json!({"at":3001})).is_err());
    assert!(
        active.seek(&json!({"at":3000})).unwrap()["request"]
            .as_str()
            .unwrap()
            .contains("\"seek\":3000")
    );
    assert_eq!(all.call(&store.0, "tick", &p).unwrap()["seen"], 1);
    let mut hold = p.clone();
    hold["report"]["source"]["playing"] = json!(false);
    assert_eq!(all.call(&store.0, "tick", &hold).unwrap()["delay"], 700);
    let mut adjust = p.clone();
    adjust["step"] = json!(-250);
    let revised = all.call(&store.0, "adjust", &adjust).unwrap();
    assert_eq!(revised["offset"], "-0.25 s");
    let jump = all.0.as_ref().unwrap().seek(&json!({"at":3000})).unwrap();
    assert!(jump["request"].as_str().unwrap().contains("\"seek\":2750"));
    assert!(all.call(&store.0, "tick", &p).is_err());
    let mut select = packet(&revised, 0, "unused");
    select["key"] = revised["choices"][1]["key"].clone();
    let next = all.call(&store.0, "select", &select).unwrap();
    assert!(all.0.as_ref().unwrap().seek(&json!({"at":3000})).is_err());
    assert_eq!(next["offset"], "In sync");
    assert_eq!(
        all.call(&store.0, "history", &packet(&next, 9, "")).unwrap()["rows"],
        json!([])
    );
    assert!(!store.0.root().exists());
}

#[test]
fn only_recent_displayed_lines_are_saved_and_only_on_request() {
    let store = Scratch::new();
    let mut all = Captions::default();
    let state = all.call(&store.0, "open", &menu()).unwrap();
    for i in 1..=140 {
        let p = packet(&state, i * 1000, &format!("Line {i}"));
        all.call(&store.0, "tick", &p).unwrap();
    }
    let mut p = packet(&state, 140000, "A [coast](https://link.test) and ![alt](url)");
    let a = all.call(&store.0, "tick", &p).unwrap();
    assert_eq!(a["seen"], HISTORY);
    assert!(!store.0.root().exists());
    p["query"] = json!("COAST");
    let history = all.call(&store.0, "history", &p).unwrap();
    assert_eq!(history["rows"].as_array().unwrap().len(), 1);
    assert_eq!(history["rows"][0]["time"], "2:20");
    p["changed"] = json!(0);
    assert!(all.call(&store.0, "note", &p).is_err());
    p["changed"] = a["changed"].clone();
    let note = all.call(&store.0, "note", &p).unwrap();
    let result = notes::call(&store.0, "get", &json!({"id":note["id"]})).unwrap();
    let md = result["doc"]["markdown"].as_str().unwrap();
    assert!(
        md.contains("Line 21") && md.contains("\\[coast\\]") && !md.contains("Line 20") && !md.contains("?collection")
    );
    let later = all.call(&store.0, "open", &menu()).unwrap();
    assert!(all.call(&store.0, "close", &p).is_err());
    all.call(&store.0, "close", &later).unwrap();
    assert!(all.0.is_none());
}

#[test]
fn local_vtt_and_srt_are_timed_plain_text_including_gaps_and_overlap() {
    let text = "\u{feff}WEBVTT\n\nNOTE fixture\nThis never shows\n\nwin\n00:01.100 --> 00:03.250 align:center\n<v Guide>Quiet\n\n00:02.500 --> 00:04.100\nQuiet water &amp; sand\n\n00:02.900 --> 00:03.250\nAt the pier";
    let f = File::parse(text, true).unwrap();
    assert_eq!(lines(&f.at(1000).0), "");
    assert_eq!(f.at(1000).1, Some(1100));
    assert_eq!(lines(&f.at(1100).0), "Quiet");
    assert_eq!(lines(&f.at(3000).0), "Quiet water & sand\nAt the pier");
    assert_eq!(f.at(3000).1, Some(3250));
    assert_eq!(lines(&f.at(3250).0), "Quiet water & sand");
    assert!(f.at(4100).0.is_empty());
    let srt = "1\r\n00:01:06,135 --> 00:01:07,300\r\n<i>May</i> rain\r\nand \u{202e}mist\r\n";
    assert_eq!(
        lines(&File::parse(srt, false).unwrap().at(66135).0),
        "May rain and mist"
    );
    assert_eq!(clock(3780000), "1:03:00");
    assert_eq!(plain("2 < 7 and 9 > 1, &lt;b&gt;"), "2 < 7 and 9 > 1, <b>");
    for text in [
        "WEBVTT\n\n00:02 --> 3\nx",
        "WEBVTT\n\nNOTE only",
        "WEBVTT\n\n00:61.000 --> 01:04.000\nx",
        "WEBVTT\n\n00:05.000 --> 00:01.000\nx",
        "1\n00:00:00,000 --> 00:00:01,000\nHello",
    ] {
        assert!(File::parse(text, true).is_err());
    }
}

#[test]
fn local_file_is_not_exposed_and_failed_replacement_preserves_the_active_timeline() {
    let store = Scratch::new();
    let dir = store.0.root();
    fs::create_dir(dir).unwrap();
    let subtitle = dir.join("Private travel plans.srt");
    fs::write(&subtitle, "1\n00:00:02,100 --> 00:00:03,700\nA heron.").unwrap();
    let mut session = Session::new(&menu()).unwrap();
    let initial = session.state();
    let key = initial["choices"][2]["key"].clone();
    let p = json!({"key":key,"path":subtitle});
    let next = session.select(&p).unwrap();
    assert!(!next.to_string().contains("travel"));
    assert!(next["file"] == true && next["request"].as_str().unwrap().contains("\"index\":12"));
    let mut packet = packet(&next, 2200, "Site text is ignored");
    assert_eq!(session.tick(&packet).unwrap()["line"], "A heron.");
    for step in [12, 500, -501] {
        assert!(session.adjust(&json!({"step":step})).is_err());
    }
    session.adjust(&json!({"step":250})).unwrap();
    let before = session.tick(&packet).unwrap();
    assert_eq!(before["line"], "");
    assert_eq!(before["delay"], 75);
    packet["report"]["source"]["position"] = json!(2350);
    assert_eq!(session.tick(&packet).unwrap()["line"], "A heron.");
    fs::write(&subtitle, b"\xff").unwrap();
    assert!(session.select(&p).is_err());
    assert_eq!(session.tick(&packet).unwrap()["line"], "A heron.");
    #[cfg(unix)]
    {
        let link = dir.join("other.srt");
        std::os::unix::fs::symlink(&subtitle, &link).unwrap();
        assert!(session.select(&json!({"key":key,"path":link})).is_err());
    }
}
