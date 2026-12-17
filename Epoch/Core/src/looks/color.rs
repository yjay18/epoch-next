/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Epoch Next's theme inputs and every exported color are six-digit, opaque sRGB.
//! Text and control colors are checked against the actual blended surfaces.

use super::bad;
use serde::{Deserialize, Serialize};
use std::io;

#[derive(Clone, Copy, PartialEq, Eq, Debug, Serialize, Deserialize)]
#[serde(try_from = "String", into = "String")]
pub(super) struct Color([u8; 3]);

pub(crate) fn contrast_rgb(left: [u8; 3], right: [u8; 3]) -> f32 {
    Color(left).contrast(Color(right))
}

impl TryFrom<String> for Color {
    type Error = io::Error;
    fn try_from(s: String) -> io::Result<Self> {
        Self::parse(&s)
    }
}

impl From<Color> for String {
    fn from(Color([r, g, b]): Color) -> String {
        format!("#{r:02x}{g:02x}{b:02x}")
    }
}

impl Color {
    pub const BLACK: Self = Self([0; 3]);
    pub const WHITE: Self = Self([255; 3]);
    pub const JADE: Self = Self([42, 113, 93]);
    pub const IRIS: Self = Self([117, 87, 154]);
    pub const SEA: Self = Self([36, 105, 155]);

    pub fn parse(value: &str) -> io::Result<Self> {
        let invalid = || bad("Choose an opaque color such as #e95f25");
        let s = value
            .strip_prefix('#')
            .filter(|v| v.len() == 6 && v.bytes().all(|c| c.is_ascii_hexdigit()))
            .ok_or_else(invalid)?;
        let packed = u32::from_str_radix(s, 16).map_err(|_| invalid())?;
        let [_, r, g, b] = packed.to_be_bytes();
        Ok(Self([r, g, b]))
    }

    pub fn mix(self, other: Self, percent: u8) -> Self {
        let amount = u32::from(percent.min(100));
        Self(std::array::from_fn(|i| {
            ((u32::from(self.0[i]) * (100 - amount) + u32::from(other.0[i]) * amount + 50) / 100) as u8
        }))
    }

    fn luminance(self) -> f32 {
        static CHANNEL: std::sync::LazyLock<[f32; 256]> = std::sync::LazyLock::new(|| {
            std::array::from_fn(|i| {
                let x = i as f32 / 255.0;
                if x <= 0.04045 {
                    x / 12.92
                } else {
                    ak::math::pow((x + 0.055) / 1.055, 2.4)
                }
            })
        });
        let [r, g, b] = self.0.map(|c| CHANNEL[usize::from(c)]);
        0.2126 * r + 0.7152 * g + 0.0722 * b
    }

    pub fn contrast(self, other: Self) -> f32 {
        let a = self.luminance();
        let b = other.luminance();
        (a.max(b) + 0.05) / (a.min(b) + 0.05)
    }

    pub fn readable(self, surfaces: &[Self], dark: bool) -> Self {
        let legible = |candidate: Self| surfaces.iter().all(|&s| candidate.contrast(s) >= 4.5);
        if legible(self) {
            return self;
        }
        let endpoint = if dark { Self::WHITE } else { Self::BLACK };
        let (mut lo, mut hi) = (0, 100);
        while hi - lo > 1 {
            let at = (hi + lo) / 2;
            if legible(self.mix(endpoint, at)) {
                hi = at;
            } else {
                lo = at;
            }
        }
        self.mix(endpoint, hi)
    }

    pub fn valid_surface(self, dark: bool) -> bool {
        // Leave contrast headroom for secondary text, hover and custom tint.
        if dark {
            self.luminance() <= 0.10
        } else {
            self.luminance() >= 0.55
        }
    }
}
