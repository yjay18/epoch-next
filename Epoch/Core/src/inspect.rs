/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Native design tools. Images stay on the Mac. The core receives numbers,
//! font metadata or text candidates for the selected rectangle. Saving a
//! reviewed note is a separate, explicit action.

mod recognition;
mod typeface;

use crate::{looks::contrast_rgb, page_context};
use serde::Deserialize;
use serde_json::{Value, json};

#[derive(Deserialize)]
struct Sample {
    rgb: [u8; 3],
    reference: Option<[u8; 3]>,
    format: Format,
}

#[derive(Deserialize)]
#[serde(rename_all = "lowercase")]
enum Format {
    Hex,
    Rgb,
    Hsl,
}

fn hex([r, g, b]: [u8; 3]) -> String {
    format!("#{r:02X}{g:02X}{b:02X}")
}

fn hsl([r, g, b]: [u8; 3]) -> String {
    let high = r.max(g).max(b);
    let low = r.min(g).min(b);
    let distance = f64::from(high - low);
    let sum = f64::from(high) + f64::from(low);
    let l = sum * 100. / 510.;
    let (h, s) = if high == low {
        (0., 0.)
    } else {
        let diff = |a, b| (f64::from(a) - f64::from(b)) / distance;
        let sector = if high == r {
            diff(g, b)
        } else if high == g {
            2. + diff(b, r)
        } else {
            4. + diff(r, g)
        };
        (sector.rem_euclid(6.) * 60., 100. * distance / sum.min(510. - sum))
    };
    format!("hsl({} {}% {}%)", number(h % 360.), number(s), number(l))
}

impl Sample {
    fn describe(self) -> Value {
        let [r, g, b] = self.rgb;
        let code = hex(self.rgb);
        let channels = format!("rgb({r} {g} {b})");
        let hue = hsl(self.rgb);
        let (label, copy, detail) = match self.format {
            Format::Hex => ("HEX", &code, &channels),
            Format::Rgb => ("RGB", &channels, &code),
            Format::Hsl => ("HSL", &hue, &code),
        };
        let mut result = json!({"format":label, "copy":copy, "detail":detail, "hex":code});
        if let Some(other) = self.reference {
            let contrast = contrast_rgb(self.rgb, other);
            // Judge the raw ratio. 4.499:1 must not pass a 4.5:1 threshold.
            let grade = if contrast >= 7. {
                "AAA"
            } else if contrast >= 4.5 {
                "AA"
            } else if contrast >= 3. {
                "AA large"
            } else {
                "Low"
            };
            let rounded = (contrast * 100.).round() / 100.;
            let prefix = if [3., 4.5, 7.].iter().any(|&cut| contrast < cut && rounded >= cut) {
                "<"
            } else {
                ""
            };
            result["reference"] = json!(hex(other));
            result["contrast"] = json!(format!("{prefix}{rounded:.2}:1  ·  {grade}"));
        }
        result
    }
}

fn number(n: f64) -> String {
    let s = format!("{n:.2}");
    s.trim_end_matches('0').trim_end_matches('.').to_string()
}

#[derive(Deserialize)]
struct Region {
    // Device pixel edges, not inclusive cell indexes. A drag to the right
    // or bottom edge of the viewport can select its entire width or height.
    start: [u32; 2],
    end: [u32; 2],
    frame: [u32; 2],
    density: f64,
    zoom: f64,
}

#[derive(Deserialize)]
struct Source {
    url: String,
    title: String,
    private: bool,
    capture: bool,
    #[serde(default)]
    active: u8,
    document: Document,
}

#[derive(Deserialize)]
struct Document {
    url: String,
    sensitive: bool,
}

impl Source {
    fn check(&self) -> Option<Value> {
        if self.private || self.capture || self.document.sensitive || self.url != self.document.url {
            return None;
        }
        page_context::may_share(&self.url, &self.title).ok()?;
        if self.active >= 8 {
            return Some(json!({"error":"Close a live tile first. You can have up to eight."}));
        }
        let url = page_context::restorable(&self.url)?;
        Some(json!({"host":url.host_str()?}))
    }
}

impl Region {
    fn describe(self) -> Option<Value> {
        if !(0.5..=8.).contains(&self.density) || !(0.1..=10.).contains(&self.zoom) {
            return None;
        }
        for axis in 0..2 {
            if !(1..=65536).contains(&self.frame[axis]) || self.start[axis].max(self.end[axis]) > self.frame[axis] {
                return None;
            }
        }
        let w = self.end[0].abs_diff(self.start[0]);
        let h = self.end[1].abs_diff(self.start[1]);
        let css = |v| number(f64::from(v) / (self.density * self.zoom));
        let width = css(w);
        let height = css(h);
        let left = css(self.start[0].min(self.end[0]));
        let top = css(self.start[1].min(self.end[1]));
        let copy = match (w, h) {
            (0, 0) => None,
            (0, _) => Some(format!("height: {height}px;")),
            (_, 0) => Some(format!("width: {width}px;")),
            _ => Some(format!("width: {width}px; height: {height}px;")),
        };
        // Keep a small tile responsive. Larger tiles use a lower frame rate
        // so a Retina crop cannot consume an unlimited readback budget.
        let pixels = u64::from(w) * u64::from(h);
        let selection = if w < 12 || h < 8 {
            json!({"error":"Choose a larger passage"})
        } else if pixels > 4 * 1024 * 1024 {
            json!({"error":"Select a smaller area"})
        } else {
            json!({"x":self.start[0].min(self.end[0]),"y":self.start[1].min(self.end[1]),"width":w,"height":h})
        };
        let tile = if f64::from(w) < 40. * self.density * self.zoom || f64::from(h) < 30. * self.density * self.zoom {
            json!({"error":"Select at least 40 × 30 CSS px"})
        } else if pixels > 4 * 1024 * 1024 {
            json!({"error":"Select a smaller area"})
        } else {
            let interval_ms = (pixels * 1000).div_ceil(4 * 1024 * 1024).max(100);
            json!({
                "x":self.start[0].min(self.end[0]), "y":self.start[1].min(self.end[1]),
                "width":w, "height":h, "interval":interval_ms
            })
        };
        Some(json!({
            "size":format!("{width} × {height} CSS px"),
            "origin":format!("x {left}   y {top}"),
            "device":format!("{w} × {h} pixels"),
            "copy":copy, "tile":tile,"selection":selection
        }))
    }
}

pub(crate) fn handle(method: &str, data: &str) -> Option<String> {
    let limit = match method {
        "read" | "saveText" => 192 * 1024,
        "tile" | "type" | "page" => 24 * 1024,
        _ => 512,
    };
    if data.len() > limit {
        return None;
    }
    let result = match method {
        "pixel" => serde_json::from_str::<Sample>(data).ok()?.describe(),
        "region" => serde_json::from_str::<Region>(data).ok()?.describe()?,
        "tile" | "page" => serde_json::from_str::<Source>(data).ok()?.check()?,
        "type" => typeface::describe(data)?,
        "read" => recognition::read(data)?,
        "saveText" => recognition::note(&crate::with_state(|state| state.notes.clone())?, data)?,
        _ => return None,
    };
    Some(result.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn crop_is_in_device_pixels_and_bounds_the_readback_rate() {
        let clip = |x, y| {
            Region {
                start: [x, y],
                end: [20, 10],
                frame: [65536, 65536],
                density: 2.,
                zoom: 1.25,
            }
            .describe()
            .unwrap()["tile"]
                .clone()
        };
        assert!(clip(119, 85)["error"].is_string());
        assert!(clip(120, 84)["error"].is_string());
        assert_eq!(
            clip(120, 85),
            json!({"x":20,"y":10,"width":100,"height":75,"interval":100})
        );
        assert_eq!(clip(1044, 1034)["interval"], 250);
        assert_eq!(clip(2068, 2058)["interval"], 1000);
        assert!(clip(2069, 2058)["error"].is_string());
        assert!(clip(65536, 65536)["error"].is_string());
    }

    #[test]
    fn tiles_require_a_live_regular_source_in_the_same_document() {
        let url = "https://example.test/score?match=1";
        let request = json!({"url":url,"title":"Match","private":false,"capture":false,"active":7,
            "document":{"url":url,"sensitive":false}});
        let check = |v: &Value| handle("tile", &v.to_string()).map(|s| serde_json::from_str::<Value>(&s).unwrap());
        assert_eq!(check(&request).unwrap(), json!({"host":"example.test"}));
        for field in ["private", "capture"] {
            let mut denied = request.clone();
            denied[field] = json!(true);
            assert!(check(&denied).is_none());
        }
        for address in [
            "https://example.test/checkout",
            "file:///test",
            "https://u:p@example.test/",
            "https://example.test/?token=abc",
        ] {
            let mut denied = request.clone();
            denied["url"] = json!(address);
            denied["document"]["url"] = json!(address);
            assert!(check(&denied).is_none());
        }
        let mut changed = request.clone();
        changed["document"]["url"] = json!("https://example.test/after");
        assert!(check(&changed).is_none());
        changed["document"] = json!({"url":url,"sensitive":true});
        assert!(check(&changed).is_none());
        changed["document"] = json!({"url":url});
        assert!(check(&changed).is_none());
        let mut full = request;
        full["active"] = json!(8);
        assert!(check(&full).unwrap()["error"].is_string());
    }

    #[test]
    fn color_format_and_reference_are_exact() {
        let read = |data: &str| serde_json::from_str::<Value>(&handle("pixel", data).unwrap()).unwrap();
        let dark = read(r#"{"format":"hex","rgb":[33,41,52],"reference":[255,255,255]}"#);
        assert_eq!(dark["copy"], "#212934");
        assert_eq!(dark["detail"], "rgb(33 41 52)");
        assert_eq!(dark["reference"], "#FFFFFF");
        assert!(dark["contrast"].as_str().unwrap().ends_with("AAA"));
        let white = read(r#"{"format":"hsl","rgb":[255,255,255],"reference":[0,0,0]}"#);
        assert_eq!(white["copy"], "hsl(0 0% 100%)");
        assert_eq!(white["contrast"], "21.00:1  ·  AAA");
        let fail = read(r#"{"format":"rgb","rgb":[119,119,119],"reference":[255,255,255]}"#);
        assert_eq!(fail["contrast"], "4.48:1  ·  AA large");
        let edge = read(r#"{"format":"hex","rgb":[100,124,114],"reference":[255,255,255]}"#);
        assert_eq!(edge["contrast"], "<4.50:1  ·  AA large");
        assert_eq!(fail["copy"], "rgb(119 119 119)");
        assert_eq!(hsl([255, 0, 0]), "hsl(0 100% 50%)");
        assert_eq!(hsl([0, 255, 0]), "hsl(120 100% 50%)");
        assert_eq!(hsl([0, 0, 255]), "hsl(240 100% 50%)");
        assert_eq!(hsl([255, 0, 128]), "hsl(329.88 100% 50%)");
        assert!(handle("pixel", r#"{"format":"hex","rgb":[256,0,255]}"#).is_none());
    }
    #[test]
    fn ruler_accounts_for_zoom_and_density_in_both_directions() {
        let measure = |a, b| {
            Region {
                start: a,
                end: b,
                frame: [2880, 1800],
                density: 2.,
                zoom: 1.25,
            }
            .describe()
            .unwrap()
        };
        let result = measure([410, 325], [15, 100]);
        assert_eq!(result, measure([15, 100], [410, 325]));
        assert_eq!(result["origin"], "x 6   y 40");
        assert_eq!(result["size"], "158 × 90 CSS px");
        assert_eq!(result["device"], "395 × 225 pixels");
        assert_eq!(result["copy"], "width: 158px; height: 90px;");
        assert_eq!(measure([0, 5], [1, 5])["copy"], "width: 0.4px;");
        assert_eq!(measure([2, 0], [2, 1800])["copy"], "height: 720px;");
        assert!(measure([10, 8], [10, 8])["copy"].is_null());
        for malformed in [
            r#"{"start":[0,0],"end":[2,0],"frame":[1,1],"density":1,"zoom":1}"#,
            r#"{"start":[1,1],"end":[1,1],"frame":[2,2],"density":0,"zoom":1}"#,
        ] {
            assert!(handle("region", malformed).is_none());
        }
    }
}
