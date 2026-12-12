/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! A local design inspector. Only the sampled pixels or two endpoints ever
//! enter the core. There is no page, clipboard, history or profile access here.

use crate::looks::contrast_rgb;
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
        Some(json!({
            "size":format!("{width} × {height} CSS px"),
            "origin":format!("x {left}   y {top}"),
            "device":format!("{w} × {h} pixels"),
            "copy":copy
        }))
    }
}

pub(crate) fn handle(method: &str, data: &str) -> Option<String> {
    if data.len() > 512 {
        return None;
    }
    let result = match method {
        "pixel" => serde_json::from_str::<Sample>(data).ok()?.describe(),
        "region" => serde_json::from_str::<Region>(data).ok()?.describe()?,
        _ => return None,
    };
    Some(result.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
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
