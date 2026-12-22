/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/NeverDestroyed.h>
#include <Epoch/Epoch.h>
#include <Epoch/Looks.h>
#include <Epoch/Paper/Paper.h>
#include <Epoch/Spaces.h>
#include <LibWebView/BrowsingSession.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/SystemAppearance.h>
#include <UI/Qt/WebContentView.h>

#include <QAccessibilityHints>
#include <QApplication>
#include <QPointer>
#include <QStyleHints>
#include <QTimeZone>
#include <QTimer>

#if defined(AK_OS_MACOS) || defined(AK_OS_LINUX)
#    include <Epoch/LooksClock.h>
#endif

namespace {

struct Frame {
    Optional<bool> dark;
    Epoch::FrameColors light_colors;
    Epoch::FrameColors dark_colors;
    Optional<int> wake;
    String key;
};

struct Current {
    Optional<Frame> frame;
    QPointer<QTimer> timer;
    HashTable<Ladybird::ThemedPage*> pages;
};

Current& current()
{
    static NeverDestroyed<Current> value;
    return *value;
}

void update_pages()
{
    for (auto* page : current().pages)
        page->update_look();
}

Optional<Epoch::FrameColors> build_colors(JsonObject const& data, int radius)
{
    auto get = [&](StringView key) {
        return QColor::fromString(qstring_from_ak_string(data.get_string(key).value_or(String {})));
    };
    for (auto key : { "bg"sv, "panel"sv, "field"sv, "fg"sv, "muted"sv, "soft"sv, "hover"sv, "active"sv, "disabled"sv, "line"sv, "edge"sv, "warn"sv, "link"sv, "fill"sv }) {
        if (!get(key).isValid())
            return {};
    }
    auto bg = get("bg"sv);
    auto panel = get("panel"sv);
    auto ink = get("fg"sv);
    auto muted = get("muted"sv);
    auto soft = get("soft"sv);
    auto line = get("line"sv);
    auto edge = get("edge"sv);
    auto hover = get("hover"sv);
    auto active = get("active"sv);
    auto accent = get("link"sv);
    auto warn = get("warn"sv);
    return Epoch::FrameColors {
        .chrome = {
            .strip = bg,
            .toolbar = bg,
            .sidebar = panel,
            .field = get("field"sv),
            .field_focused = panel,
            .text = ink,
            .muted = muted,
            .icon = soft,
            .disabled = get("disabled"sv),
            .hover = hover,
            .strip_hover = hover,
            .separator = line,
            .divider = line,
            .warning = warn,
            .warning_fill = panel,
            .warning_ink = warn,
            .frame = edge,
            .field_edge = edge,
            .active_tab_edge = Qt::transparent,
        },
        .panel = {
            .surface = panel,
            .text = ink,
            .body = soft,
            .muted = muted,
            .shortcut = muted,
            .separator = edge,
            .separator_soft = line,
            .control = hover,
            .pressed = active,
            .page = bg,
            .edge = edge,
            .link = accent,
            .warning = warn,
            .badge_background = active,
            .badge_text = accent,
            .information = active,
        },
        .accent = accent,
        .fill = get("fill"sv),
        .radius = radius,
        .page = data,
    };
}

Optional<Frame> load_look(bool update_zone = false)
{
    JsonObject request;
    if (update_zone)
        request.set("zone"sv, ak_string_from_qstring(QString::fromUtf8(QTimeZone::systemTimeZoneId())));
    auto reply = Epoch::answer("looks:frame"sv, move(request));
    if (!reply.has_value() || !reply->is_object() || !reply->as_object().get_bool("active"sv).value_or(false))
        return {};
    auto const& data = reply->as_object();
    auto mode = data.get_string("mode"sv).value_or(String {});
    auto pair = data.get_object("colors"sv);
    if (!pair.has_value())
        return {};
    auto radius = data.get_integer<int>("radius"sv).value_or(8);
    auto light = build_colors(pair->get_object("light"sv).value_or(JsonObject {}), radius);
    auto dark = build_colors(pair->get_object("dark"sv).value_or(JsonObject {}), radius);
    if (!light.has_value() || !dark.has_value())
        return {};
    Optional<bool> forced;
    if (mode == "dark"sv)
        forced = true;
    if (mode == "light"sv)
        forced = false;
    return Frame { forced, light.release_value(), dark.release_value(), data.get_integer<int>("wake"sv), data.get_string("key"sv).value_or(String {}) };
}

void arm_clock();

void check_clock()
{
    auto& frame = current().frame;
    if (!frame.has_value() || !frame->wake.has_value())
        return;
    auto next = load_look(true);
    bool changed = !next.has_value() || next->key != frame->key || next->dark != frame->dark;
    frame = move(next);
    arm_clock();
    if (changed) {
        Ladybird::notify_widgets_of_palette_change();
        update_pages();
    }
}

void arm_clock()
{
    auto& state = current();
    if (state.timer)
        state.timer->stop();
    if (!state.frame.has_value() || !state.frame->wake.has_value())
        return;
    if (!state.timer) {
        state.timer = new QTimer(qApp);
        state.timer->setObjectName("epochLookSchedule");
        state.timer->setTimerType(Qt::PreciseTimer);
        state.timer->setSingleShot(true);
        QObject::connect(state.timer, &QTimer::timeout, qApp, check_clock);
        QObject::connect(qApp, &QGuiApplication::applicationStateChanged, qApp, [](Qt::ApplicationState status) {
            if (status == Qt::ApplicationActive)
                check_clock();
        });
#if defined(AK_OS_MACOS)
        if (QGuiApplication::platformName() == "cocoa")
            Epoch::watch_look_clock(*state.timer, check_clock);
#elif defined(AK_OS_LINUX)
        if (QGuiApplication::platformName() != "offscreen")
            Epoch::watch_look_clock(*state.timer, check_clock);
#endif
    }
    state.timer->start(clamp(*state.frame->wake, 1, 86'400'000));
}

}

namespace Epoch {

Optional<bool> look_mode()
{
    auto const& frame = current().frame;
    if (!frame.has_value() || Ladybird::Theme::has_increased_contrast())
        return {};
    return frame->dark;
}

FrameColors const* look_colors(bool dark)
{
    auto const& frame = current().frame;
    if (!frame.has_value() || Ladybird::Theme::has_increased_contrast())
        return nullptr;
    return dark ? &frame->dark_colors : &frame->light_colors;
}

void refresh_look()
{
    current().frame = load_look();
    arm_clock();
    Ladybird::notify_widgets_of_palette_change();
    update_pages();
}

void initialize_looks()
{
    current().frame = load_look();
    arm_clock();
    auto& appearance = Ladybird::SystemAppearance::the();
    QObject::connect(&appearance, &Ladybird::SystemAppearance::interface_appearance_changed, qApp, update_pages);
    QObject::connect(QGuiApplication::styleHints()->accessibility(), &QAccessibilityHints::contrastPreferenceChanged, qApp, update_pages);
}

}

namespace Ladybird {

ThemedPage::ThemedPage(u64 id, WebView::IsPrivate is_private, bool preview)
    : WebUIPage(id)
    , m_regular(is_private == WebView::IsPrivate::No)
    , m_preview(preview)
{
    if (m_regular)
        current().pages.set(this);
}

ThemedPage::~ThemedPage()
{
    if (m_regular)
        current().pages.remove(this);
}

void ThemedPage::received_message(String const& name, JsonValue const& data)
{
    if (m_regular && handle_epoch_paper(web_ui_id(), name, data, [this] { return consume_user_activation(); }, [this](auto const& message, auto const& reply) { send_message(message, reply); }))
        return;
    if (m_regular && !m_ready) {
        m_ready = true;
        if (current().frame.has_value() || m_preview)
            update_look();
    }
    received_epoch_message(name, data);
}

bool ThemedPage::request_paper(WebContentView& view, String nonce)
{
    return request_control(view, "paper:request"_string, move(nonce));
}

bool ThemedPage::request_focus(WebContentView& view)
{
    return request_control(view, "dashboard:focus"_string, {});
}

bool ThemedPage::send_notes_event(WebContentView& view, StringView name)
{
    for (auto* page : current().pages) {
        if (!page->m_regular || !page->m_ready)
            continue;
        if (epoch_owner_view_id(page->web_ui_id()) != view.view_id())
            continue;
        JsonObject event;
        event.set("event"sv, MUST(String::from_utf8(name)));
        event.set("data"sv, ""_string);
        page->send_message("epoch:event"_string, move(event));
        return true;
    }
    return false;
}

bool ThemedPage::request_notes_open_in_tab(WebContentView& view)
{
    return send_notes_event(view, "docs:panel-open-tab"sv);
}

bool ThemedPage::request_notes_leave(WebContentView& view)
{
    return send_notes_event(view, "docs:panel-leave"sv);
}

bool ThemedPage::request_control(WebContentView& view, String name, String data)
{
    for (auto* page : current().pages) {
        if (!page->m_ready)
            continue;
        auto* window = regular_window_for_epoch_page(page->web_ui_id());
        if (!window || &window->view() != &view)
            continue;
        JsonObject event;
        event.set("event"sv, move(name));
        event.set("data"sv, move(data));
        page->send_message("epoch:event"_string, move(event));
        return true;
    }
    return false;
}

void ThemedPage::update_look()
{
    if (!m_regular || !m_ready)
        return;
    if (m_preview) {
        JsonObject scheme;
        scheme.set("event"sv, "looks:scheme"_string);
        scheme.set("data"sv, Theme::browser_prefers_dark());
        send_message("epoch:event"_string, move(scheme));
    }
    if (auto* look = Epoch::look_colors(Theme::is_dark()))
        send_message("epoch:appearance"_string, look->page);
    else
        send_message("epoch:appearance"_string, JsonValue {});
}

}
