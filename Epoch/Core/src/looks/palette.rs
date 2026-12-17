/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::{Adjust, bad, color::Color};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::io;

#[derive(Clone, Debug, Deserialize, Serialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
pub(super) struct Tokens {
    pub bg: Color,
    pub panel: Color,
    pub fg: Color,
    pub muted: Color,
    pub accent: Color,
    pub warn: Color,
}

#[derive(Clone, Debug, Deserialize, Serialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
pub(super) struct Pair {
    pub light: Tokens,
    pub dark: Tokens,
}

impl Tokens {
    pub fn from_theme(v: &Value, dark: bool) -> io::Result<Self> {
        let mode = if dark { "dark" } else { "light" };
        let partial = &v["modes"][mode];
        if !v.is_object() || (!partial.is_null() && !partial.is_object()) {
            return Err(bad("Use the colors from an Epoch Browser theme’s tokens.json"));
        }
        let color = |key: &str| {
            let item = partial.get(key).unwrap_or(&v[key]);
            Color::parse(
                item.as_str()
                    .ok_or_else(|| bad("The theme needs bg, panel, fg, muted, accent and warn colors"))?,
            )
        };
        let tokens = Self {
            bg: color("bg")?,
            panel: color("panel")?,
            fg: color("fg")?,
            muted: color("muted")?,
            accent: color("accent")?,
            warn: color("warn")?,
        };
        tokens.validate(dark)?;
        Ok(tokens)
    }

    fn validate(&self, dark: bool) -> io::Result<()> {
        if !self.bg.valid_surface(dark) || !self.panel.valid_surface(dark) {
            return Err(bad(
                "Choose lighter surfaces for light mode or darker ones for dark mode",
            ));
        }
        Ok(())
    }

    fn mode(&self, adjust: &Adjust, dark: bool) -> Value {
        let tint = adjust.tint.unwrap_or(self.panel);
        let tint_surface = |surface: Color| {
            (0..=adjust.strength)
                .rev()
                .map(|p| surface.mix(tint, p))
                .find(|color| color.valid_surface(dark))
                .unwrap_or(surface)
        };
        let bg = tint_surface(self.bg);
        let panel = tint_surface(self.panel);
        let accent = adjust.accent.unwrap_or(self.accent);
        let hover = bg.mix(self.fg, 6);
        let field = bg.mix(self.fg, 4);
        let active = bg.mix(accent, 10);
        let endpoint = if dark { Color::WHITE } else { Color::BLACK };
        let mark = (0..=23)
            .rev()
            .map(|p| bg.mix(accent, p))
            .find(|color| color.contrast(endpoint) >= 5.0)
            .unwrap_or(active);
        let surfaces = [bg, panel, field, hover, active, mark];
        let fg = self.fg.readable(&surfaces, dark);
        let muted = self.muted.readable(&surfaces, dark);
        let soft = muted.mix(fg, 48).readable(&surfaces, dark);
        let link = accent.readable(&surfaces, dark);
        let fill = accent.readable(&[Color::WHITE], false);
        let warn = self.warn.readable(&surfaces, dark);
        json!({"dark":dark,"bg":bg,"panel":panel,"fg":fg,"muted":muted,"soft":soft,"hover":hover,
            "field":field,"active":active,"line":bg.mix(fg,16),"edge":bg.mix(fg,29),
            "link":link,"accent":accent,"fill":fill,"warn":warn,"tint":tint,
            "jade":Color::JADE.readable(&surfaces,dark),"iris":Color::IRIS.readable(&surfaces,dark),
            "sea":Color::SEA.readable(&surfaces,dark),"mark":mark,"disabled":bg.mix(fg,47)})
    }
}

impl Pair {
    pub fn bundled(light: &str, dark: &str) -> io::Result<Self> {
        Ok(Self {
            light: Tokens::from_theme(&serde_json::from_str(light)?, false)?,
            dark: Tokens::from_theme(&serde_json::from_str(dark)?, true)?,
        })
    }

    pub fn validate(&self) -> io::Result<()> {
        self.light.validate(false)?;
        self.dark.validate(true)
    }

    pub fn render(&self, adjust: &Adjust) -> Value {
        json!({"light":self.light.mode(adjust,false),"dark":self.dark.mode(adjust,true)})
    }
}
