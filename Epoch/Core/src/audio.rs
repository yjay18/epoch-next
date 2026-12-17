/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Epoch Next's AudioServer boundary. The playback callback adjusts gain and
//! downmixes in caller-owned memory. The control thread estimates band
//! levels and discards phase. No waveform leaves the audio process.

use std::f32::consts::TAU;
use std::sync::OnceLock;

/// Apply a linear amplitude control to only this group's mix. Slew by at
/// most one full-scale change per five milliseconds, once per frame (never
/// per channel). Keep the steady state vectorizable, without a scratch buffer.
pub(crate) fn gain(samples: &mut [f32], channels: usize, rate: u32, mut current: f32, percent: u8) -> f32 {
    if channels == 0
        || !samples.len().is_multiple_of(channels)
        || rate == 0
        || percent > 100
        || !(0.0..=1.0).contains(&current)
    {
        return current;
    }
    let target = f32::from(percent) / 100.0;
    let step = 200.0 / rate as f32;
    let mut remaining = samples;
    while current != target && !remaining.is_empty() {
        let (frame, tail) = remaining.split_at_mut(channels);
        current = if current < target {
            (current + step).min(target)
        } else {
            (current - step).max(target)
        };
        for sample in frame {
            *sample *= current;
        }
        remaining = tail;
    }
    if current == 0.0 {
        remaining.fill(0.0);
    } else if current != 1.0 {
        for sample in remaining {
            *sample *= current;
        }
    }
    current
}

pub(crate) const N: usize = 2048;
pub(crate) const BINS: usize = 64;
pub(crate) const FRAME: usize = BINS + 8;
const EDGES: [(f32, f32); 7] = [
    (20., 62.),
    (45., 150.),
    (150., 450.),
    (450., 1800.),
    (1800., 4500.),
    (4500., 10000.),
    (10000., 16000.),
];

pub(crate) fn append(ring: &mut [f32; N], mut cursor: usize, samples: &[f32], channels: usize) -> usize {
    if cursor >= N || channels == 0 || channels > 64 {
        return cursor;
    }
    let frames = samples.len() / channels;
    let skip = frames.saturating_sub(N);
    let scale = 1.0 / channels as f32;
    for frame in samples[skip * channels..].chunks_exact(channels) {
        let v = frame.iter().sum::<f32>() * scale;
        ring[cursor] = if v.is_finite() { v.clamp(-1., 1.) } else { 0. };
        cursor = (cursor + 1) & (N - 1);
    }
    cursor
}

struct Plan {
    window: [f32; N],
    reversed: [usize; N],
    twiddle: [(f32, f32); N / 2],
    limits: [f32; BINS + 1],
}

impl Plan {
    fn get() -> &'static Self {
        static PLAN: OnceLock<Plan> = OnceLock::new();
        PLAN.get_or_init(|| Self {
            window: std::array::from_fn(|i| 0.5 - 0.5 * ak::math::cos(TAU * i as f32 / N as f32)),
            reversed: std::array::from_fn(|i| i.reverse_bits() >> (usize::BITS - N.ilog2())),
            twiddle: std::array::from_fn(|i| ak::math::sincos(-TAU * i as f32 / N as f32)),
            limits: std::array::from_fn(|i| 24.0 * ak::math::pow(16000.0_f32 / 24.0, i as f32 / BINS as f32)),
        })
    }
}

/// Map signal power to a byte over the useful range of a music visualization.
fn level(power: f32) -> u8 {
    if !power.is_finite() || power < 1e-7 {
        return 0;
    }
    let db = 10.0 * ak::math::log10(power);
    ((db + 70.) * (255. / 70.)).round().clamp(0., 255.) as u8
}

pub(crate) fn analyze(ring: &[f32; N], cursor: usize, rate: u32, output: &mut [u8; FRAME]) {
    output.fill(0);
    if cursor >= N || !(8000..=384000).contains(&rate) {
        return;
    }
    let plan = Plan::get();
    let mut re = [0f32; N];
    let mut im = [0f32; N];
    let mut energy = 0.;
    let mean = ring.iter().sum::<f32>() / N as f32;
    for (i, &dst) in plan.reversed.iter().enumerate() {
        let v = ring[(cursor + i) & (N - 1)] - mean;
        re[dst] = v * plan.window[i];
        energy += v * v;
    }
    if energy < N as f32 * 1e-7 {
        return;
    }
    let mut half = 1;
    while half < N {
        let stride = N / (2 * half);
        for base in (0..N).step_by(2 * half) {
            for j in 0..half {
                let (sin, cos) = plan.twiddle[stride * j];
                let lo = base + j;
                let hi = lo + half;
                let r = re[hi] * cos - im[hi] * sin;
                let i = re[hi] * sin + im[hi] * cos;
                re[hi] = re[lo] - r;
                im[hi] = im[lo] - i;
                re[lo] += r;
                im[lo] += i;
            }
        }
        half *= 2;
    }
    // A real sinusoid in a Hann window has max magnitude N/4 at its bin.
    let scale = (4.0 / N as f32).powi(2);
    let power = std::array::from_fn::<_, { N / 2 }, _>(|i| scale * (re[i] * re[i] + im[i] * im[i]));
    let bin = |hz: f32| ((hz * N as f32 / rate as f32).round() as usize).max(1);
    let peak = |a: f32, b: f32| {
        let lo = bin(a);
        let hi = bin(b).max(lo + 1).min(N / 2);
        if lo >= hi {
            return 0;
        }
        level(power[lo..hi].iter().copied().fold(0., f32::max))
    };
    for (i, edges) in plan.limits.windows(2).enumerate() {
        output[i] = peak(edges[0], edges[1]);
    }
    for (i, (a, b)) in EDGES.iter().copied().enumerate() {
        output[BINS + i] = peak(a, b);
    }
    output[FRAME - 1] = level(energy / N as f32);
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn gain_slews_across_buffers_in_stereo_and_leaves_unity_bit_exact() {
        let mut a = [1.0; 128];
        let mut b = [1.0; 512];
        let middle = gain(&mut a, 2, 48_000, 1.0, 0);
        assert!((middle - 176.0 / 240.0).abs() < 0.0001);
        assert_eq!(gain(&mut b, 2, 48_000, middle, 0), 0.0);
        let mut previous = 1.0;
        for pair in a.as_chunks::<2>().0.iter().chain(b.as_chunks::<2>().0) {
            assert_eq!(pair[0], pair[1]);
            assert!((0.0..=1.0 / 240.0 + 1e-6).contains(&(previous - pair[0])));
            previous = pair[0];
        }
        assert_eq!(previous, 0.0);
        let mut original = [-0.0, f32::MIN_POSITIVE, -0.75, 0.984];
        let before = original.map(f32::to_bits);
        assert_eq!(gain(&mut original, 2, 48_000, 1.0, 100), 1.0);
        assert_eq!(original.map(f32::to_bits), before);
    }

    #[test]
    fn volume_starts_quiet_and_bad_inputs_cannot_boost_the_output() {
        let mut a = [0.5; 48];
        assert_eq!(gain(&mut a, 6, 96_000, 0.3, 30), 0.3);
        assert_eq!(a, [0.15; 48]);
        for (c, rate, vol) in [(0, 44100, 50), (6, 0, 50), (5, 8000, 50), (6, 48000, 255)] {
            assert_eq!(gain(&mut a, c, rate, 0.3, vol), 0.3);
            assert_eq!(a, [0.15; 48]);
        }
        let mut b = [0.75; 1024];
        assert_eq!(gain(&mut b, 1, 96_000, 0.0, 100), 1.0);
        assert!(b[0] < 0.002 && b[1] > b[0]);
        assert_eq!(b[500], 0.75);
    }
    fn tone(rate: u32, hz: f32, gain: f32) -> [f32; N] {
        std::array::from_fn(|i| gain * ak::math::sin(TAU * hz * i as f32 / rate as f32))
    }
    #[test]
    fn interleaved_downmix_wraps_and_keeps_only_recent_complete_samples() {
        let mut ring = [0.; N];
        let pos = append(&mut ring, N - 1, &[1., 0., 0.4, -0.4, 2., 5., f32::NAN, 0., 0.5], 2);
        assert_eq!(pos, 3);
        assert_eq!(ring[N - 1], 0.5);
        assert_eq!(ring[..3], [0., 1., 0.]);
        let mut whole = [0.1; N + 200];
        whole[200] = -0.75;
        let pos = append(&mut ring, pos, &whole, 1);
        assert_eq!(ring[pos], -0.75);
        assert_eq!(ring[(pos + N - 1) % N], 0.1);
        assert_eq!(append(&mut ring, pos, &whole, 0), pos);
    }
    #[test]
    fn silence_dc_invalid_values_and_invalid_formats_never_make_bands() {
        for samples in [[0f32; N], [0.2f32; N], [f32::NAN; N]] {
            let mut out = [255; FRAME];
            analyze(&samples, 0, 48000, &mut out);
            assert_eq!(out, [0; FRAME]);
        }
        let mut out = [255; FRAME];
        analyze(&tone(48000, 440., 1.), 0, 0, &mut out);
        assert_eq!(out, [0; FRAME]);
    }
    #[test]
    fn spectral_bands_follow_pitch_and_gain_across_output_devices() {
        for rate in [32000, 44100, 48000, 96000] {
            for (index, hz) in [(1, 96.), (2, 330.), (3, 1046.), (4, 3150.), (5, 7500.), (6, 13400.)] {
                let mut out = [0; FRAME];
                analyze(&tone(rate, hz, 0.65), 0, rate, &mut out);
                assert!(out[BINS + index] > 222, "{rate} {hz} {:?}", &out[BINS..]);
                for i in 1..7 {
                    if i != index && i.abs_diff(index) > 1 {
                        assert!(out[BINS + i] < 100, "{rate} {hz} {:?}", &out[BINS..]);
                    }
                }
                let mut quiet = [0; FRAME];
                analyze(&tone(rate, hz, 0.065), 0, rate, &mut quiet);
                assert!((71..=74).contains(&(out[FRAME - 1] - quiet[FRAME - 1])));
            }
        }
    }
    #[test]
    fn analysis_cost_per_window() {
        if std::env::var_os("EPOCH_AUDIO_BENCH").is_none() {
            return;
        }
        let mut ring = tone(48000, 440., 0.7);
        let mut out = [0; FRAME];
        let block = [0.23; 1024];
        let start = std::time::Instant::now();
        for cursor in 0..10000 {
            std::hint::black_box(append(&mut ring, cursor % N, std::hint::black_box(&block), 2));
        }
        let callback = start.elapsed().as_nanos() / 10000;
        let ring = tone(48000, 440., 0.7);
        let start = std::time::Instant::now();
        for cursor in 0..3000 {
            analyze(&ring, cursor % N, 48000, &mut out);
            std::hint::black_box(&out);
        }
        eprintln!(
            "512 stereo frames: {callback} ns downmix, {} ns per full analysis",
            start.elapsed().as_nanos() / 3000
        );
    }
}
