/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Compiled with the Rust WebIDL bindings. Read only site-provided tracks
//! that are already active. Never change mode, start fetching or run script.
use crate::bindings::interface::InterfaceCell;
use crate::bindings::world::with_call_context;
use crate::html::custom_element_algorithms::document_relevant_realm;
use crate::html::text_track::{TextTrackKind, TextTrackMode};
use crate::html::text_track_cue::AnyTextTrackCue;
use crate::html::text_track_list::TextTrackList;
use core::ffi::c_void;
use libjs_rust::api::Vm;

const LIST: u32 = u32::MAX;
const TRACKS: u32 = 12;

unsafe extern "C" {
    fn epoch_caption_label(out: *mut c_void, index: u32, label: usize, language: usize, captions: bool, showing: bool);
    fn epoch_caption_line(out: *mut c_void, start: f64, end: f64, text: usize);
}

/// # Safety
/// LibWeb passes a live TextTrackList and document on the document thread.
/// The output is a stack collector that synchronously copies the fields it
/// needs. Its callbacks neither run script nor enter the JS allocator.
#[unsafe(no_mangle)]
pub(crate) unsafe extern "C" fn web_rust_epoch_captions(
    list: &InterfaceCell,
    document: *mut c_void,
    selected: u32,
    position: f64,
    out: *mut c_void,
) -> f64 {
    with_call_context(Vm::of_this_thread(), document_relevant_realm(document), |cx| {
        let list = list.implementation::<TextTrackList>();
        let count = list.length(cx).unwrap_or_default().min(TRACKS);
        for index in 0..count {
            if selected != LIST && selected != index {
                continue;
            }
            let Ok(track) = list.item(cx, index) else {
                continue;
            };
            let mode = track.mode_value();
            let kind = track.kind_value();
            if mode == TextTrackMode::Disabled || !matches!(kind, TextTrackKind::Subtitles | TextTrackKind::Captions) {
                continue;
            }
            let (Ok(label), Ok(language)) = (track.label(cx), track.language(cx)) else {
                continue;
            };
            if label.length_in_code_units() > 160 || language.length_in_code_units() > 48 {
                continue;
            }
            let cues = track.list_of_cues();
            if selected == LIST && cues.is_empty() {
                continue;
            }
            // SAFETY: The strings stay borrowed only for this call.
            unsafe {
                epoch_caption_label(
                    out,
                    index,
                    label.raw_identity(),
                    language.raw_identity(),
                    kind == TextTrackKind::Captions,
                    mode == TextTrackMode::Showing,
                );
            }
            if selected == LIST {
                continue;
            }

            // HTML keeps these ordered by start time. Find the boundary in
            // logarithmic time, then inspect a bounded overlap window. Neither
            // a long film nor thousands of overlapping cues can flood the UI.
            let cutoff = cues.partition_point(|cue| cue.start_time_value() <= position);
            let mut next = cues.get(cutoff).map_or(f64::INFINITY, |cue| cue.start_time_value());
            let mut remaining = 4;
            for cue in cues[..cutoff].iter().rev().take(64) {
                let start = cue.start_time_value();
                let end = cue.end_time_value();
                if !(start.is_finite() && start <= position && position < end) {
                    continue;
                }
                let AnyTextTrackCue::VTTCue(vtt) = cue else {
                    continue;
                };
                let Ok(text) = vtt.text(cx) else {
                    continue;
                };
                if text.is_empty() || text.length_in_code_units() > 2048 {
                    continue;
                }
                next = next.min(end);
                // SAFETY: Only a borrowed string crosses the boundary. C++
                // finishes copying it before this reference is released.
                unsafe {
                    epoch_caption_line(out, start, end, text.raw_identity());
                }
                remaining -= 1;
                if remaining == 0 {
                    break;
                }
            }
            if next.is_finite() && next > position {
                return next;
            }
        }
        -1.
    })
}
