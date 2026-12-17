/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The guide has no profile, view handle, key store or network client. Its
//! sample commands, documents and queries exercise the production algorithms
//! without being able to dispatch an action or save an example to a library.

use crate::{bar, compare::passages, reading::Article};
use serde::Deserialize;
use serde_json::{Value, json};
use std::io;

const GARDEN: &str = "https://garden.example/window";
const SECOND: &str = "https://journal.example/mint";
const TITLE: &str = "A small window garden";
const SUN: &str = "Watch where sunlight lands before choosing a plant. A bright sill can change through the day. Morning light is gentle. Afternoon light asks a little more of the leaves.";
const POTS: &str = "Start with one pot you can lift easily and a dish underneath it. Turn it a little each week. New leaves will show you which direction they prefer.";
const ROOM: &str = "Leave a space between the pots so every leaf has its own patch of sky. A mint cutting in a glass can be enough to begin.";
const WATER: &str = "Water when the soil needs it. The garden will settle into the rhythm of the room.";
const MINT: &str = "I set two mint cuttings in water on the east sill. Both grew roots in the second week.\n\nThe taller cutting got the morning light. Each afternoon the shade of the curtain fell across its leaves.\n\nBy Friday I had moved the mint to a wide pot, with a little space around each stem. I still turn the pot every Sunday.";

#[derive(Deserialize)]
struct Request {
    #[serde(default)]
    step: u8,
    #[serde(default)]
    query: Option<String>,
    #[serde(default)]
    quote: Option<String>,
    #[serde(default)]
    block: Option<usize>,
    #[serde(default)]
    start: Option<usize>,
    #[serde(default)]
    private: bool,
}

fn sample() -> io::Result<Article> {
    // Adapted from Epoch Next's bundled tour-example/article.html. A separate
    // short card models a neighbouring story outside the main article.
    Article::from_extracted(
        GARDEN,
        TITLE,
        json!({"url":GARDEN, "blocks":[
            [3,"text","Subscribe to the newsletter"],
            [2,"title",TITLE],[2,"heading","Begin with the light"],[2,"text",SUN],[2,"text",POTS],
            [2,"heading","Leave room to grow"],[2,"text",ROOM],
            [2,"quote","Make something small that you will notice every day."],[2,"text",WATER],
            [3,"text","More from the garden"]
        ]}),
    )
}

fn examples(query: &str) -> Value {
    // Keep the command and label only. A practice search cannot launch a
    // command, retain a draft or inherit this profile's favorite tools.
    let input = query.trim().trim_start_matches('/');
    let rows = bar::suggestions(&format!("/{input}"), false, false, 4).unwrap_or_default();
    let choices = rows
        .as_array()
        .into_iter()
        .flatten()
        .map(|row| json!({"command":row["command"], "title":row["title"], "exact":row["exact"]}))
        .collect::<Vec<_>>();
    json!({"query":query,"rows":choices})
}

fn reading(request: &Request) -> io::Result<Value> {
    let mut article = sample()?;
    if let Some(quote) = request.quote.as_deref() {
        article.highlight(quote, request.block.zip(request.start))?;
    }
    let data = serde_json::to_value(article)?;
    let mark = data["marks"].get(0);
    if mark.is_some_and(|m| !m["block"].is_u64()) {
        return Err(io::Error::other("Choose one passage in the example."));
    }
    Ok(json!({"title":data["title"],"blocks":data["blocks"],"mark":mark.map(|m|
        json!({"block":m["block"],"start":m["start"],"quote":m["quote"]}))}))
}

fn compare(query: &str) -> io::Result<Value> {
    let terms = passages::terms(query);
    let excerpt = |url, title, body| {
        let matches = passages::extract(url, body, &terms);
        let first = matches.first();
        json!({"title":title,"text":first.map(|p|&p.text),"ranges":first.map(|p|&p.ranges)})
    };
    let body = sample()?.context().1;
    Ok(json!({"query":query, "sources":[excerpt(GARDEN,TITLE,&body),excerpt(SECOND,"A week with mint",MINT)]}))
}

fn practice(q: Request) -> io::Result<Value> {
    let query = q.query.as_deref();
    if query.is_some_and(|text| text.len() > 320 || text.chars().any(char::is_control)) {
        return Err(io::Error::other("Try a shorter phrase."));
    }
    let (title, intro, content) = match q.step {
        0 => (
            "A little room to think.",
            "Try three Epoch Next tools on a pair of garden notes. Everything in this tour stays here.",
            Value::Null,
        ),
        1 => (
            "Start with a slash.",
            "Type a few letters to find a tool. Try /read, /split or /volume. The practice bar only shows matches.",
            examples(query.unwrap_or("/read")),
        ),
        2 => (
            "Keep the good lines.",
            "Reader keeps the article and leaves the clutter behind. Select a line here and highlight it, or try the suggested passage.",
            reading(&q)?,
        ),
        3 => (
            "Read across tabs.",
            "Look for a detail in two field notes. Compare finds the original words and shows them side by side.",
            compare(query.unwrap_or("morning light"))?,
        ),
        4 => (
            "Make Epoch Next yours.",
            if q.private {
                "This tour leaves no progress or highlights behind. Use a regular window to customize Epoch Next."
            } else {
                "Start with local tools, bring over your Epoch Browser library or set up a chat provider. You can revisit this guide with /tour."
            },
            Value::Null,
        ),
        _ => return Err(io::Error::other("Choose a chapter in the guide.")),
    };
    Ok(json!({"ok":true,"step":q.step,"title":title,"intro":intro,"content":content,"private":q.private}))
}

pub(crate) fn answer(data: &str) -> Value {
    if data.len() > 8192 {
        return json!({"ok":false,"message":"Choose a shorter example."});
    }
    serde_json::from_str::<Request>(data)
        .map_err(|_| io::Error::other("Choose a chapter in the guide."))
        .and_then(practice)
        .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()}))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tour_borrows_local_algorithms_and_has_no_routable_commands_or_raw_sources() {
        let tools = answer(r#"{"step":1,"query":"/reader"}"#);
        assert_eq!(tools["content"]["rows"][0]["command"], "/reader");
        assert!(tools["content"]["rows"][0]["exact"] == true);
        assert!(!tools.to_string().contains("about:"));
        let reader = answer(r#"{"step":2,"quote":"Morning light"}"#);
        let data = &reader["content"];
        assert!(!reader.to_string().contains("newsletter"));
        assert!(!reader.to_string().contains(GARDEN));
        assert_eq!(data["mark"]["block"], 1);
        let start = data["mark"]["start"].as_u64().unwrap() as usize;
        assert!(SUN[start..].starts_with("Morning light"));
        let wrong = answer(r#"{"step":2,"quote":"Private draft"}"#);
        assert_eq!(wrong["ok"], false);
        let moved = answer(r#"{"step":2,"quote":"Morning light","block":1,"start":0}"#);
        assert_eq!(moved["ok"], false);
        let result = answer(r#"{"step":3,"private":true}"#);
        assert_eq!(result["private"], true);
        let sources = result["content"]["sources"].as_array().unwrap();
        assert_eq!(sources.len(), 2);
        for source in sources {
            assert!(
                source["text"]
                    .as_str()
                    .unwrap()
                    .to_lowercase()
                    .contains("morning light")
            );
            assert!(source["ranges"].as_array().unwrap().len() >= 2);
            assert!(source.get("link").is_none());
        }
        let missing = answer(r#"{"step":3,"query":"blueberries"}"#);
        assert_eq!(missing["content"]["sources"][0]["text"], Value::Null);
        let end = answer(r#"{"step":4,"private":true}"#);
        assert!(end["intro"].as_str().unwrap().contains("regular window"));
    }

    #[test]
    fn tour_bounds_requests_and_cannot_invoke_a_chat_draft() {
        for input in [r#"{"step":8}"#, r#"{"step":1,"query":"\n"}"#, &"a".repeat(8193)] {
            assert_eq!(answer(input)["ok"], false);
        }
        let disabled = answer(r#"{"step":1,"query":"/ask a question"}"#);
        assert_eq!(disabled["content"]["rows"], json!([]));
        assert_eq!(answer(r#"{"step":0}"#)["step"], 0);
    }
}
