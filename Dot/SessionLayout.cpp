/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Dot/Dot.h>
#include <Dot/SessionLayout.h>
#include <Dot/Spaces.h>
#include <Dot/SplitView.h>
#include <Dot/TabGroups.h>
#include <QTimer>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/SessionStore.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>

namespace Ladybird {

static constexpr int MAX_LAYOUT_TABS = 2048;

BrowserWindow& restore_dot_window(RestoredSessionWindow const& restored)
{
    auto* window = new BrowserWindow({}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, restored.window_id);
    window->restore_tabs(restored.tabs, restored.active_tab_index);
    restore_dot_layout(*window, read_dot_layout(window->session(), restored));
    return *window;
}

static Optional<JsonObject> layout_input(BrowserWindow& window, DotWindowLayout const* layout = nullptr, JsonArray* pages = nullptr)
{
    if (window.is_private() == WebView::IsPrivate::Yes || window.tab_count() > MAX_LAYOUT_TABS)
        return {};
    JsonArray tabs;
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        if (!tab || !tab->session_tab_id().has_value())
            return {};
        auto id = *tab->session_tab_id();
        JsonObject info;
        info.set("id"sv, id);
        info.set("pinned"sv, tab->is_pinned());
        bool web = false;
        if (layout && pages) {
            auto opening = layout->opening.get(id);
            auto url = opening.has_value() ? *opening : tab->url();
            web = url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials();
            JsonObject page;
            page.set("url"sv, web ? url.origin().serialize() : String {});
            pages->must_append(move(page));
        }
        info.set("web"sv, web);
        tabs.must_append(move(info));
    }
    JsonObject input;
    input.set("private"sv, false);
    input.set("tabs"sv, move(tabs));
    return input;
}

Optional<String> encode_dot_layout(BrowserWindow& window)
{
    auto input = layout_input(window);
    if (!input.has_value())
        return {};
    input->set("groups"sv, dot_group_slots(window));
    input->set("splits"sv, dot_split_slots(window));
    if (auto revision = window.property("dotSpaceRevision").toString(); !revision.isEmpty())
        input->set("space"sv, ak_string_from_qstring(revision));
    auto record = Dot::answer("layout:save"sv, input.release_value());
    if (!record.has_value() || !record->is_object())
        return {};
    if (auto text = record->as_object().get_string("record"sv); text.has_value())
        return *text;
    return {};
}

static String read(SessionStore& store, SessionWindowId id)
{
    if (auto* layouts = store.dot_layouts()) {
        auto result = layouts->read(id);
        if (!result.is_error())
            return result.release_value();
        dbgln("Unable to read Epoch Next window layout: {}", result.error());
    }
    return {};
}

DotWindowLayout read_dot_layout(SessionStore& store, RestoredSessionWindow const& session)
{
    DotWindowLayout layout;
    layout.record = read(store, session.window_id);
    if (!layout.record.is_empty()) {
        for (auto const& tab : session.tabs)
            layout.opening.set(tab.tab_id, tab.url);
    }
    return layout;
}

DotWindowLayout read_dot_layout(SessionStore& store, ClosedSessionUnit const& closed)
{
    DotWindowLayout layout;
    if (closed.was_window)
        layout.record = read(store, closed.id);
    if (!layout.record.is_empty()) {
        for (auto const& tab : closed.tabs) {
            if (tab.tab_id.has_value())
                layout.opening.set(*tab.tab_id, tab.active_url);
        }
    }
    return layout;
}

void restore_dot_layout(BrowserWindow& window, DotWindowLayout const& layout)
{
    if (layout.record.is_empty())
        return;
    JsonArray pages;
    auto input = layout_input(window, &layout, &pages);
    if (!input.has_value())
        return;
    input->set("record"sv, layout.record);
    auto state = Dot::answer("layout:restore"sv, input.release_value());
    if (!state.has_value() || !state->is_object())
        return;
    auto splits = state->as_object().get_array("splits"sv);
    auto groups = state->as_object().get_array("groups"sv);
    if (!splits.has_value() || !groups.has_value())
        return;
    if (auto revision = state->as_object().get_string("space"sv); revision.has_value())
        restore_dot_space(window, *revision);
    restore_dot_splits(window, *splits, pages);
    restore_dot_groups(window, *groups);
    dot_layout_changed(window);
}

static QTimer* pending_layout(BrowserWindow& window)
{
    return window.findChild<QTimer*>("dotPendingLayout", Qt::FindDirectChildrenOnly);
}

void flush_dot_layout(BrowserWindow& window)
{
    auto* timer = pending_layout(window);
    if (!timer || !timer->isActive() || !window.session_window_id().has_value())
        return;
    timer->stop();
    auto* layouts = window.session().dot_layouts();
    if (!layouts)
        return;
    auto record = encode_dot_layout(window);
    if (!record.has_value())
        return;
    auto encoded = qbytearray_from_ak_string(*record);
    auto saved = timer->property("saved");
    if (saved.isValid() && saved.toByteArray() == encoded)
        return;
    if (auto result = layouts->write(*window.session_window_id(), *record); result.is_error()) {
        dbgln("Unable to write Epoch Next window layout: {}", result.error());
        return;
    }
    timer->setProperty("saved", encoded);
}

void dot_layout_changed(BrowserWindow& window)
{
    if (window.is_private() == WebView::IsPrivate::Yes || !window.session_window_id().has_value() || !window.session().is_persistent())
        return;

    // Coalesce divider drags, pins and group moves. The timer belongs to the
    // window. A close flushes it before Ladybird releases its session IDs.
    auto* timer = pending_layout(window);
    if (!timer) {
        timer = new QTimer(&window);
        timer->setObjectName("dotPendingLayout");
        timer->setInterval(240);
        QObject::connect(timer, &QTimer::timeout, &window, [&window] { flush_dot_layout(window); });
    }
    timer->start();
}

}
