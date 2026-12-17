/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::{Source, hex, number};
use serde::Deserialize;
use serde_json::{Value, json};

#[derive(Deserialize)]
struct Report {
    source: Source,
    family: String,
    size: f64,
    weight: f64,
    line: f64,
    style: String,
    rgb: [u8; 3],
    tracking: f64,
}

pub(super) fn describe(data: &str) -> Option<Value> {
    let report: Report = serde_json::from_str(data).ok()?;
    let checked = report.source.check()?;
    checked["host"].as_str()?;
    let name = report.family.trim();
    if name.is_empty()
        || name.chars().count() > 96
        || !name
            .chars()
            .all(|c| c.is_alphanumeric() || matches!(c, ' ' | '-' | '_' | '.' | '\'' | '&' | '+' | '(' | ')'))
        || !(0.01..=4096.).contains(&report.size)
        || !(0.0..=16384.).contains(&report.line)
        || !(1.0..=1000.).contains(&report.weight)
        || !(-4096.0..=4096.).contains(&report.tracking)
    {
        return None;
    }
    let slope = match report.style.as_str() {
        "italic" => "italic ",
        "oblique" => "oblique ",
        "normal" => "",
        _ => return None,
    };
    let family = if name.starts_with(|c: char| c.is_ascii_alphabetic())
        && name.chars().all(|c| c.is_ascii_alphanumeric() || c == '-')
        && !matches!(
            name.to_ascii_lowercase().as_str(),
            "initial"
                | "inherit"
                | "unset"
                | "revert"
                | "revert-layer"
                | "default"
                | "serif"
                | "sans-serif"
                | "monospace"
                | "cursive"
                | "fantasy"
                | "system-ui"
        ) {
        name.to_owned()
    } else {
        format!("\"{name}\"")
    };
    let weight = number(report.weight);
    let size = number(report.size);
    let line = number(report.line);
    let css = format!("font: {slope}{weight} {size}px/{line}px {family};");
    let tracking = format!("{}px", number(report.tracking));
    let color = hex(report.rgb);
    Some(json!({
        "name":name,
        "detail":format!("{size}px · {slope}{weight} · line {line}px"),
        "css":css,
        "styles":format!("{css}\nletter-spacing: {tracking};\ncolor: {color};"),
        "tracking":tracking, "color":color, "size":size,"line":line,"weight":weight,
        "style":report.style
    }))
}

#[cfg(test)]
mod tests {
    use super::*;
    fn report() -> Value {
        let url = "https://seals.test/story";
        json!({"family":"Georgia","size":18,"weight":600,"style":"normal","tracking":0,"line":26,"rgb":[33,41,52],
            "source":{"url":url,"private":false,"active":0,"capture":false,"title":"Field notes","document":{"url":url,"sensitive":false}}})
    }

    #[test]
    fn copied_type_is_valid_css_and_preserves_a_loaded_fallback_family() {
        let mut r = report();
        assert_eq!(describe(&r.to_string()).unwrap()["css"], "font: 600 18px/26px Georgia;");
        r["style"] = json!("italic");
        r["family"] = json!("Source Serif 4");
        r["line"] = json!(24.5);
        r["tracking"] = json!(-0.25);
        assert_eq!(
            describe(&r.to_string()).unwrap()["styles"],
            "font: italic 600 18px/24.5px \"Source Serif 4\";\nletter-spacing: -0.25px;\ncolor: #212934;"
        );
        r["family"] = json!("蘋方-繁");
        assert!(
            describe(&r.to_string()).unwrap()["css"]
                .as_str()
                .unwrap()
                .ends_with("\"蘋方-繁\";")
        );
    }

    #[test]
    fn untrusted_descriptors_and_sensitive_sources_cannot_control_the_clipboard() {
        for name in [
            "",
            "Georgia; display: none",
            "Escape\"",
            "a\\b",
            "two\nlines",
            "conceal\u{202e}",
        ] {
            let mut r = report();
            r["family"] = json!(name);
            assert!(describe(&r.to_string()).is_none());
        }
        let mut r = report();
        r["source"]["document"]["sensitive"] = json!(true);
        assert!(describe(&r.to_string()).is_none());
        let mut r = report();
        r["source"]["private"] = json!(true);
        assert!(describe(&r.to_string()).is_none());
    }
}
