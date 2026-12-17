/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Converts 72 quantized levels into the drawing state used by Epoch Next's scenes.
//! Decisions use elapsed time, not the render rate. A fresh source always gets
//! fresh transients, tempo history and envelopes.

use crate::audio::{BINS, FRAME};
use serde_json::{Value, json};

fn smooth(current: f32, target: f32, dt: f32, seconds: f32) -> f32 {
    target + (current - target) * ak::math::exp(-dt / seconds)
}
fn rounded(v: f32) -> f32 {
    (v * 1000.).round() / 1000.
}
fn magnitude(byte: u8) -> f32 {
    ((byte as f32 - 34.) / 204.).clamp(0., 1.).powi(2)
}

#[derive(Default)]
struct Onset {
    last: f32,
    mean: f32,
    envelope: f32,
    cooldown: f32,
}
impl Onset {
    fn update(&mut self, value: f32, dt: f32, gap: f32, decay: f32) -> bool {
        self.cooldown -= dt;
        let rise = (value - self.last).max(0.);
        self.last = value;
        let hit = self.cooldown <= 0. && value > 0.065 && rise > 0.055 + self.mean * 1.35;
        self.mean = smooth(self.mean, rise, dt, 0.28);
        self.envelope *= ak::math::exp(-dt / decay);
        if hit {
            self.cooldown = gap;
            self.envelope = (rise * 1.7 + 0.14).min(1.0);
        }
        hit
    }
    fn view(&self, hit: bool, calm: bool) -> Value {
        json!({"hit":hit && !calm,"strength":if calm { 0. } else { rounded(self.envelope) }})
    }
}

#[derive(Default)]
struct Pulse {
    elapsed: f32,
    count: u64,
    periods: [f32; 7],
    period: f32,
    bpm: f32,
    phase: f32,
}

impl Pulse {
    fn advance(&mut self, hit: bool, dt: f32) {
        self.elapsed += dt;
        if self.elapsed > 2.4 {
            self.periods = [0.; 7];
            self.bpm = 0.;
            self.period = 0.;
        }
        if hit {
            if (0.28..=1.05).contains(&self.elapsed) && self.count > 0 {
                self.periods.rotate_right(1);
                self.periods[0] = self.elapsed;
                let mut nearby = self.periods;
                nearby.sort_by(f32::total_cmp);
                let samples = &nearby[nearby.partition_point(|x| *x == 0.)..];
                // Estimate only when three intervals support a common tempo.
                if samples.len() >= 3 {
                    let median = samples[samples.len() / 2];
                    let similar = |v: f32| (v - median).abs() < median * 0.14;
                    let agree = samples.iter().copied().filter(|v| similar(*v)).count();
                    if agree >= 3 && agree * 2 > samples.len() {
                        self.period = samples.iter().copied().filter(|v| similar(*v)).sum::<f32>() / agree as f32;
                        self.bpm = 60. / self.period;
                    } else {
                        self.period = 0.;
                        self.bpm = 0.;
                    }
                }
            }
            self.elapsed = 0.;
            self.count += 1;
        }
        self.phase = if self.period > 0. {
            (self.elapsed / self.period).fract()
        } else {
            0.
        };
    }
}

pub(super) struct Dynamics {
    last: Option<f32>,
    level: f32,
    average: f32,
    band: [f32; 7],
    spectrum: [f32; 128],
    onsets: [Onset; 4],
    beat: Pulse,
    section: &'static str,
    held: f32,
    since_drop: f32,
}

impl Default for Dynamics {
    fn default() -> Self {
        Self {
            last: None,
            level: 0.,
            average: 0.,
            band: [0.; 7],
            spectrum: [0.; 128],
            onsets: Default::default(),
            beat: Pulse::default(),
            section: "intro",
            held: 0.,
            since_drop: 10.,
        }
    }
}

impl Dynamics {
    pub(super) fn frame(&mut self, levels: &[u8; FRAME], t: f32, calm: bool) -> Value {
        if self.last.is_some_and(|last| t - last > 0.5 || t < last) {
            *self = Self::default();
        }
        let dt = (t - self.last.unwrap_or(t - 1. / 30.)).clamp(0.001, 0.15);
        let fresh = self.last.replace(t).is_none();
        let mut raw = [0f32; 7];
        for i in 0..7 {
            raw[i] = magnitude(levels[BINS + i]);
            let speed = if calm {
                0.24
            } else if raw[i] > self.band[i] {
                0.024
            } else {
                0.12
            };
            self.band[i] = smooth(self.band[i], raw[i], dt, speed);
        }
        for i in 0..128 {
            let from = levels[i / 2] as u16;
            let to = levels[i.div_ceil(2).min(BINS - 1)] as u16;
            let power = magnitude(((from + to) / 2) as u8);
            let result = smooth(self.spectrum[i], power, dt, if calm { 0.27 } else { 0.043 });
            self.spectrum[i] = rounded(result);
        }
        let rms = magnitude(levels[FRAME - 1]);
        self.level = smooth(self.level, rms, dt, if calm { 0.3 } else { 0.055 });
        self.average = smooth(self.average, self.level, dt, 1.1);
        let kick = self.onsets[0].update(raw[1] * 0.72 + raw[0] * 0.28, dt, 0.22, 0.115) && !fresh;
        let snare = self.onsets[1].update(raw[2] * 0.38 + raw[4] * 0.62, dt, 0.115, 0.098) && !fresh;
        let hat = self.onsets[2].update(raw[5] * 0.65 + raw[6] * 0.35, dt, 0.075, 0.065) && !fresh;
        let vocal = self.onsets[3].update(raw[3] * 0.73 + raw[4] * 0.27, dt, 0.10, 0.115) && !fresh;
        self.beat.advance(kick, dt);
        self.held += dt;
        self.since_drop += dt;
        let drop =
            kick && self.level > 0.28 && self.level > self.average * 1.48 && self.since_drop > 4.5 && self.held > 0.8;
        let section = if drop {
            self.since_drop = 0.;
            "drop"
        } else if self.held < 1.6 {
            self.section
        } else if self.level < 0.08 && self.average > 0.16 {
            "break"
        } else if self.level > 0.21 && self.level > self.average * 1.14 {
            "build"
        } else if self.level > 0.38 && self.since_drop < 5. {
            "drop"
        } else {
            "calm"
        };
        if self.section != section {
            self.held = 0.;
            self.section = section;
        }
        let [sub, bass, low_mid, mid, high_mid, high, air] = self.band.map(rounded);
        let pulse = if calm { 0. } else { rounded(self.onsets[0].envelope) };
        json!({"sub":sub,"bass":bass,"lowMid":low_mid,"mid":mid,"highMid":high_mid,"high":high,"air":air,
            "level":rounded(self.level),"avgLevel":rounded(self.average),"playing":rms>0.001,"pulse":pulse,
            "kick":self.onsets[0].view(kick,calm),"snare":self.onsets[1].view(snare,calm),
            "hat":self.onsets[2].view(hat,calm),"vocal":self.onsets[3].view(vocal,calm),
            "bpm":rounded(self.beat.bpm),"beatPhase":rounded(self.beat.phase),
            "barPhase":rounded(((self.beat.count.saturating_sub(1)%4) as f32+self.beat.phase)*0.25),
            "beatCount":self.beat.count,"beat":kick && !calm,"suppressSyntheticBeat":calm,
            "drop":drop && !calm,"section":if calm {"calm"} else {self.section},"spectrum":self.spectrum.as_slice()})
    }
}

/// A silent, explicitly labelled motion preview. This generates only band
/// envelopes for the artwork and never opens an input or output device.
pub(super) fn preview(t: f32) -> [u8; FRAME] {
    let kick = ak::math::exp(-((t * 2.).fract()) * 5.);
    let snare = ak::math::exp(-((t + 0.5).fract()) * 9.);
    let hat = ak::math::exp(-((t * 4. + 0.5).fract()) * 5.);
    let voice = ak::math::sin(t * 4.2) * 0.5 + 0.5;
    let mut packet = [0u8; FRAME];
    for (i, byte) in packet[..BINS].iter_mut().enumerate() {
        let v = i as f32;
        let amp = 0.36 + 0.15 * ak::math::sin(v * 0.32 + t) + 0.14 * ak::math::cos(t * 2. - v * 0.18) + 0.17 * kick;
        *byte = (amp * 215.) as u8;
    }
    for (i, v) in [
        kick * 0.82,
        kick,
        0.5 * snare,
        voice,
        0.79 * snare,
        hat,
        hat * 0.7,
        0.28 * kick + 0.18 * snare + 0.15 * voice + 0.32,
    ]
    .iter()
    .enumerate()
    {
        packet[BINS + i] = ((0.42 + v * 0.53) * 247.) as u8;
    }
    packet
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn timing_is_independent_of_draw_rate_and_silence_resets_phase() {
        for fps in [15, 30, 45] {
            let mut d = Dynamics::default();
            let mut packet = [0u8; FRAME];
            let mut hits = 0;
            for i in 0..fps * 6 {
                let t = i as f32 / fps as f32;
                packet[BINS + 1] = if (t * 2.).fract() < 0.25 { 231 } else { 40 };
                let view = d.frame(&packet, t, false);
                hits += usize::from(view["beat"] == true);
            }
            assert_eq!(hits, 11);
            assert!((d.beat.bpm - 120.).abs() < 4.);
            let fresh = d.frame(&[0; FRAME], 8., false);
            assert_eq!(fresh["playing"], false);
            assert_eq!(fresh["beatCount"], 0);
            assert_eq!(fresh["bpm"], 0.);
            assert_eq!(fresh["spectrum"].as_array().unwrap().len(), 128);
        }
    }
    #[test]
    fn calm_disables_accents_but_retains_music_energy() {
        let mut d = Dynamics::default();
        for i in 0..128 {
            let t = i as f32 / 30.;
            let frame = d.frame(&preview(t), t, true);
            assert_eq!(frame["kick"]["hit"], false);
            assert_eq!(frame["beat"], false);
            assert_eq!(frame["drop"], false);
            assert_eq!(frame["pulse"], 0.);
            assert!(frame["level"].as_f64().unwrap() > 0.);
        }
    }
}
