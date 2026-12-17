/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/VisualizerBridge.h>

namespace Epoch {

VisualizerBridge::VisualizerBridge(u64 owner, bool is_private)
    : m_owner(owner)
    , m_private(is_private)
{
    if (m_private)
        return;
    m_token = register_page_sender([this](auto const& name, JsonValue const& value) {
        if (name == "epoch:event"sv && value.is_object() && value.as_object().get_string("event"sv) == "visualizer:changed"sv)
            send(name, value);
    });
}

VisualizerBridge::~VisualizerBridge()
{
    if (m_token)
        unregister_page_sender(m_token);
    if (!m_private)
        (void)call("visualizer:close"sv);
}

JsonObject VisualizerBridge::call(StringView method, JsonObject payload)
{
    payload.set("owner"sv, m_owner);
    auto result = answer(method, move(payload));
    if (result.has_value() && result->is_object())
        return result->as_object();
    return {};
}

void VisualizerBridge::reply(JsonValue id, JsonObject result)
{
    JsonObject response;
    response.set("id"sv, move(id));
    response.set("ok"sv, true);
    response.set("result"sv, move(result));
    send("epoch:reply"_string, move(response));
}

void VisualizerBridge::reject(JsonValue id, String error)
{
    JsonObject response;
    response.set("id"sv, move(id));
    response.set("ok"sv, false);
    response.set("error"sv, move(error));
    send("epoch:reply"_string, move(response));
}

Optional<JsonObject> VisualizerBridge::claim()
{
    auto view = receiver();
    if (!view.has_value() || m_private)
        return {};
    JsonObject data;
    data.set("receiver"sv, *view);
    data.set("private"sv, false);
    auto result = call("visualizer:claim"sv, move(data));
    if (!result.get_bool("claimed"sv).value_or(false))
        return {};
    auto native = result.get_object("native"sv);
    cancel_frame();
    m_mode = Mode::Stopped;
    if (native.has_value()) {
        bool connected = connect_tab(*native);
        result.remove("native"sv);
        if (!connected) {
            (void)call("visualizer:stop"sv);
            result.remove("tab"sv);
            result.remove("lyrics"sv);
            result.set("message"sv, "The tab changed. Choose a playing tab again."_string);
        } else {
            m_mode = Mode::Tab;
            m_lyrics = result.has_object("lyrics"sv);
        }
    }
    return result;
}

bool VisualizerBridge::accept_launch()
{
    if (auto result = claim(); result.has_value()) {
        JsonObject event;
        event.set("event"sv, "visualizer:launch"_string);
        event.set("data"sv, result.release_value());
        send("epoch:event"_string, move(event));
        return true;
    }
    return false;
}

void VisualizerBridge::receive(StringView name, JsonValue const& data)
{
    if (name != "epoch:call"sv || !data.is_object())
        return;
    auto const& request = data.as_object();
    auto id = request.get("id"sv).value_or(JsonValue {});
    if (m_private)
        return reject(id, "The visualizer is unavailable in private windows."_string);

    auto method = request.get_string("method"sv).value_or(String {});
    if (method == "visualizer:open"sv) {
        auto result = call(method);
        if (result.get_bool("ok"sv).value_or(false)) {
            if (auto launch = claim(); launch.has_value())
                result.set("launch"sv, launch.release_value());
        }
        return reply(id, move(result));
    }
    auto fields = request.get_object("data"sv).value_or(JsonObject {});
    if (method == "visualizer:next"sv)
        return next_frame(move(id), fields.get_bool("reduce"sv).value_or(false));
    if (method.is_one_of("visualizer:suspend"sv, "visualizer:stop"sv)) {
        cancel_frame(method == "visualizer:stop"sv);
        if (method == "visualizer:stop"sv)
            m_mode = Mode::Stopped;
        return reply(id, call(method));
    }
    if (!method.is_one_of("visualizer:list"sv, "visualizer:attach"sv, "visualizer:look"sv, "visualizer:lyrics"sv, "visualizer:preview"sv,
            "visualizer:float"sv, "visualizer:expand"sv, "visualizer:visit"sv, "visualizer:dismiss"sv))
        return reject(id, "Unknown visualizer action"_string);
    if (!take_activation())
        return reject(id, "Use a control in the visualizer to continue."_string);

    if (method.is_one_of("visualizer:float"sv, "visualizer:expand"sv, "visualizer:visit"sv, "visualizer:dismiss"sv)) {
        bool ok = false;
        if (method == "visualizer:dismiss"sv)
            ok = dismiss_mini();
        else if (method == "visualizer:visit"sv)
            ok = m_mode == Mode::Tab && visit_source();
        else if (auto design = fields.get_string("design"sv); m_mode == Mode::Tab && design.has_value()) {
            ok = move_player(method == "visualizer:float"sv, *design);
            if (ok) {
                cancel_frame();
                m_mode = Mode::Stopped;
            }
        }
        if (!ok)
            return reject(id, "Start playback in the source tab and try again."_string);
        JsonObject result;
        result.set("ok"sv, true);
        return reply(id, move(result));
    }
    if (method == "visualizer:list"sv) {
        auto tabs = window_tabs();
        if (!tabs.has_value())
            return reject(id, "Select this tab and try again."_string);
        return reply(id, call(method, tabs.release_value()));
    }
    if (method == "visualizer:lyrics"sv) {
        if (m_mode != Mode::Tab)
            return reject(id, "Choose a playing tab first."_string);
        auto result = call(method, move(fields));
        if (result.get_bool("ok"sv).value_or(false))
            m_lyrics = result.get_integer<u64>("count"sv).value_or(0) > 0;
        return reply(id, move(result));
    }
    if (method == "visualizer:look"sv)
        return reply(id, call(method, move(fields)));

    auto result = call(method, move(fields));
    if (!result.get_bool("ok"sv).value_or(false))
        return reply(id, move(result));
    cancel_frame();
    if (method == "visualizer:preview"sv) {
        m_mode = Mode::Preview;
        return reply(id, move(result));
    }
    auto native = result.get_object("native"sv);
    if (!native.has_value() || !connect_tab(*native)) {
        m_mode = Mode::Stopped;
        (void)call("visualizer:stop"sv);
        return reject(id, "This tab changed. Choose a playing tab again."_string);
    }
    m_mode = Mode::Tab;
    result.remove("native"sv);
    reply(id, move(result));
}

void VisualizerBridge::cancel_frame(bool forget_source)
{
    ++m_generation;
    if (forget_source)
        m_lyrics = false;
    if (m_mode == Mode::Tab)
        release_meter(forget_source);
    if (m_pending.has_value()) {
        JsonObject result;
        result.set("ok"sv, true);
        result.set("skip"sv, true);
        reply(m_pending.release_value(), move(result));
    }
}

void VisualizerBridge::next_frame(JsonValue id, bool reduce)
{
    if (m_mode == Mode::Stopped)
        return reject(id, "Choose a playing tab or try the motion preview."_string);
    if (m_pending.has_value() || (m_since_request.is_valid() && m_since_request.elapsed_milliseconds() < 24)) {
        JsonObject result;
        result.set("ok"sv, true);
        result.set("skip"sv, true);
        return reply(id, move(result));
    }
    m_since_request.start();
    if (m_mode == Mode::Preview) {
        JsonObject data;
        data.set("reduce"sv, reduce);
        return reply(id, call("visualizer:sample"sv, move(data)));
    }
    m_pending = move(id);
    m_reduce = reduce;
    request_levels(++m_generation, m_lyrics);
}

void VisualizerBridge::levels_ready(u64 generation, ByteString levels, Optional<u64> position_ms)
{
    if (!m_pending.has_value() || m_generation != generation)
        return;
    auto id = m_pending.release_value();
    JsonObject data;
    if (levels.length() != 72) {
        data.set("ok"sv, true);
        data.set("quiet"sv, true);
        return reply(move(id), move(data));
    }
    JsonArray packet;
    for (u8 byte : levels.bytes())
        packet.must_append(byte);
    if (m_lyrics && position_ms.has_value())
        data.set("position"sv, *position_ms);
    data.set("levels"sv, move(packet));
    data.set("reduce"sv, m_reduce);
    reply(move(id), call("visualizer:sample"sv, move(data)));
}

void VisualizerBridge::source_lost(u64 generation)
{
    if (!m_pending.has_value() || m_generation != generation)
        return;
    auto id = m_pending.release_value();
    cancel_frame();
    m_mode = Mode::Stopped;
    (void)call("visualizer:stop"sv);
    reject(move(id), "The source tab changed or closed. Choose a playing tab again."_string);
}

void VisualizerBridge::disconnect_source(String const& reason)
{
    if (m_mode != Mode::Tab)
        return;
    cancel_frame();
    m_mode = Mode::Stopped;
    (void)call("visualizer:stop"sv);
    JsonObject event;
    event.set("event"sv, "visualizer:disconnected"_string);
    event.set("data"sv, reason);
    send("epoch:event"_string, move(event));
}

}
