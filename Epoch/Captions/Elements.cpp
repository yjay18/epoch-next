/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/Utf16String.h>
#include <Epoch/Captions/Elements.h>
#include <Epoch/DocumentCheck.h>
#include <LibWeb/HTML/HTMLMediaElement.h>
#include <LibWeb/HTML/HTMLVideoElement.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/HTML/TextTrackList.h>
#include <LibWeb/HTML/TimeRanges.h>
#include <LibWeb/Page/Page.h>
#include <math.h>

namespace Epoch {

struct CueSnapshot {
    JsonArray tracks;
    JsonArray lines;
};

static String borrowed_text(FlatPtr identity)
{
    auto borrowed = Utf16String::from_raw(identity);
    auto text = borrowed.utf16_view().to_utf8(AllowLonelySurrogates::No);
    return text.is_error() ? String {} : text.release_value();
}

extern "C" {

double web_rust_epoch_captions(Web::HTML::TextTrackList const&, Web::DOM::Document*, u32 selected, double position, CueSnapshot&);
void epoch_caption_label(CueSnapshot&, u32 index, FlatPtr label, FlatPtr language, bool captions, bool showing);
void epoch_caption_line(CueSnapshot&, double start, double end, FlatPtr text);

void epoch_caption_label(CueSnapshot& snapshot, u32 index, FlatPtr label, FlatPtr language, bool captions, bool showing)
{
    JsonObject row;
    row.set("index"sv, index);
    row.set("label"sv, borrowed_text(label));
    row.set("language"sv, borrowed_text(language));
    row.set("captions"sv, captions);
    row.set("showing"sv, showing);
    snapshot.tracks.must_append(move(row));
}

void epoch_caption_line(CueSnapshot& snapshot, double start, double end, FlatPtr text)
{
    JsonObject row;
    row.set("start"sv, static_cast<i64>(round(clamp(start, 0., 8640000.) * 1000)));
    if (isfinite(end))
        row.set("end"sv, static_cast<i64>(round(clamp(end, 0., 8640000.) * 1000)));
    row.set("text"sv, borrowed_text(text));
    snapshot.lines.must_append(move(row));
}
}

static bool eligible(Web::HTML::HTMLMediaElement& media)
{
    return !media.error() && !media.current_src().is_empty() && media.can_change_playback_rate()
        && media.is_connected() && isfinite(media.current_time()) && media.current_time() >= 0. && media.current_time() < 8640000.;
}

static JsonObject describe(Web::HTML::HTMLMediaElement& media)
{
    JsonObject row;
    row.set("node"sv, media.unique_id().value());
    row.set("video"sv, is<Web::HTML::HTMLVideoElement>(media));
    row.set("asset"sv, media.current_src().hash());
    row.set("playing"sv, media.potentially_playing());
    return row;
}

void caption_tracks(Web::Page& page, StringView command, StringBuilder& output)
{
    if (!page.has_local_traversable() || command.length() > 4096)
        return;
    auto document = page.local_traversable()->active_document();
    if (!document || !document->is_fully_active() || !document->body() || !document->window())
        return;
    auto id = document->id();
    JsonObject report;
    report.set("namespace"sv, id.namespace_id);
    report.set("doc"sv, id.local_id);
    if (command == "list"sv) {
        document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
        Web::Layout::ForcedReadScope read { *document };
        if (has_sensitive_fields(*document, read))
            return;
        JsonArray rows;
        size_t visited = 0;
        document->body()->for_each_in_inclusive_subtree([&](Web::DOM::Node& node) {
            if (++visited > 60000 || rows.size() >= 8)
                return Web::TraversalDecision::Break;
            auto* media = as_if<Web::HTML::HTMLMediaElement>(node);
            if (!media || !eligible(*media))
                return Web::TraversalDecision::Continue;
            auto row = describe(*media);
            CueSnapshot snapshot;
            web_rust_epoch_captions(*media->text_tracks(), document.ptr(), NumericLimits<u32>::max(), 0, snapshot);
            row.set("tracks"sv, move(snapshot.tracks));
            rows.must_append(move(row));
            return Web::TraversalDecision::Continue;
        });
        report.set("media"sv, move(rows));
        output.append(report.serialized());
        return;
    }

    // Only the initial picker walks the document. Later samples look up the
    // selected node directly and never touch layout or another frame.
    auto data = JsonValue::from_string(command);
    if (data.is_error() || !data.value().is_object())
        return;
    auto const& request = data.value().as_object();
    auto node = request.get_integer<i64>("node"sv);
    auto track = request.get_u32("index"sv);
    if (!node.has_value() || !track.has_value() || *track > 12 || request.get_u64("namespace"sv) != id.namespace_id || request.get_u64("doc"sv) != id.local_id)
        return;
    auto* media = as_if<Web::HTML::HTMLMediaElement>(Web::DOM::Node::from_unique_id(Web::UniqueNodeID { *node }));
    if (!media || &media->document() != document.ptr() || !eligible(*media) || request.get_u32("asset"sv) != media->current_src().hash())
        return;
    auto position = media->current_time();
    auto rate = media->playback_rate();
    auto row = describe(*media);
    CueSnapshot snapshot;
    double next = -1.;
    if (*track < 12) {
        auto shift = request.get_integer<i64>("shift"sv).value_or(0);
        if (shift < -15000 || shift > 15000)
            return;
        next = web_rust_epoch_captions(*media->text_tracks(), document.ptr(), *track, position - static_cast<double>(shift) / 1000., snapshot);
        if (snapshot.tracks.size() != 1)
            return;
        row.set("track"sv, snapshot.tracks.at(0));
    }
    if (auto seek = request.get_u64("seek"sv); seek.has_value()) {
        auto desired = static_cast<double>(*seek) / 1000.;
        auto ranges = media->seekable();
        for (size_t i = 0; i < ranges->length(); ++i) {
            auto range = ranges->range(i);
            if (desired >= range.start && desired < range.end) {
                media->set_current_time(desired);
                output.append("moved"sv);
                return;
            }
        }
        output.append("unavailable"sv);
        return;
    }
    row.set("position"sv, static_cast<i64>(round(position * 1000.)));
    row.set("rate"sv, isfinite(rate) && rate > 0 && rate <= 32 ? rate : 0.);
    if (next >= 0. && next < 8640000.)
        row.set("next"sv, static_cast<i64>(round(next * 1000.)));
    row.set("lines"sv, move(snapshot.lines));
    report.set("source"sv, move(row));
    output.append(report.serialized());
}

}
