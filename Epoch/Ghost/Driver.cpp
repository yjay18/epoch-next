/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/Epoch.h>
#include <Epoch/Ghost/Driver.h>
#include <Epoch/Ghost/View.h>
#include <Epoch/Presentation.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>

#include <QLayout>

namespace Ladybird::Ghost {

Driver::Driver(BrowserWindow& window, QWidget& surface, QObject& owner)
    : QObject(&owner)
    , m_window(window)
    , m_surface(surface)
{
    m_timeout.setSingleShot(true);
    m_expiry.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] {
        auto loading = m_visiting;
        complete(m_generation);
        if (loading && m_view)
            m_view->stop_loading();
    });
    connect(&m_expiry, &QTimer::timeout, this, &Driver::expire);
}

Driver::~Driver()
{
    on_change = nullptr;
    release();
}

void Driver::expire()
{
    release();
    m_error = "The task expired. Its temporary page was closed.";
    changed();
}

String Driver::phase() const
{
    return m_state.get_string("phase"sv).value_or("draft"_string);
}

WebContentView* Driver::view() const
{
    return m_view;
}

Optional<JsonObject> Driver::request(StringView method, JsonObject fields) const
{
    auto closing = method.is_one_of("close"sv, "outside:stop"sv);
    if (!closing && (m_window.is_private() == WebView::IsPrivate::Yes || (epoch_presenting(m_window) && !method.is_one_of("pause"sv, "complete"sv))))
        return {};
    fields.set("private"sv, false);
    if (method.is_one_of("draft"sv, "suggest"sv, "prepare"sv, "outside:start"sv) && QGuiApplication::platformName() == "offscreen" && Application::the().profile_is_temporary())
        fields.set("testLoopback"sv, true);
    if (auto id = m_state.get_string("id"sv); id.has_value())
        fields.set("id"sv, *id);
    if (m_view && !closing) {
        fields.set("view"sv, m_view->view_id());
        fields.set("url"sv, m_view->url().serialize());
        fields.set("loading"sv, m_view->is_loading());
        auto title = m_view->title().utf16_view();
        auto text = title.substring_view(0, min(title.length_in_code_units(), static_cast<size_t>(1000))).to_utf8(AllowLonelySurrogates::No);
        fields.set("title"sv, text.is_error() ? String {} : text.release_value());
    }
    auto reply = Epoch::answer(MUST(String::formatted("ghost:{}", method)), move(fields));
    if (!reply.has_value() || !reply->is_object())
        return {};
    return move(reply->as_object());
}

Optional<JsonObject> Driver::draft(StringView input)
{
    JsonObject fields;
    fields.set("input"sv, input);
    auto result = request("draft"sv, move(fields));
    if (result.has_value() && result->get_bool("ok"sv) == true)
        return result;
    m_error = result.has_value() ? qstring_from_ak_string(result->get_string("message"sv).value_or(String {})) : "Enter a shorter task";
    return {};
}

String Driver::suggest(String const& address) const
{
    JsonObject fields;
    fields.set("url"sv, address);
    auto result = request("suggest"sv, move(fields));
    if (result.has_value() && result->get_bool("ok"sv) == true)
        return result->get_string("url"sv).value_or(String {});
    return {};
}

bool Driver::prepare(QStringList const& urls, QString const& topic)
{
    if (!m_state.is_empty())
        return false;
    if (urls.size() > 8) {
        m_error = "Choose up to eight pages";
        changed();
        return false;
    }
    JsonObject fields;
    JsonArray targets;
    for (auto const& url : urls)
        targets.must_append(ak_string_from_qstring(url.trimmed()));
    fields.set("urls"sv, move(targets));
    fields.set("goal"sv, ak_string_from_qstring(topic.trimmed()));
    return apply("prepare"sv, move(fields));
}

bool Driver::create_surface()
{
    auto* view = create_view(m_surface);
    if (!view)
        return false;
    m_view = view;
    m_surface.layout()->addWidget(view);
    view->setEnabled(false);
    view->setFocusPolicy(Qt::NoFocus);
    view->show();

    // A site may navigate between the review and the action, even while the
    // desk is hidden. Revoke consent on new loads, including same-URL reloads.
    QPointer<Driver> guard(this);
    view->on_load_start = [guard, view] {
        if (!guard || guard->view() != view || guard->m_visiting)
            return;
        auto phase = guard->phase();
        if (phase.is_one_of("ready"sv, "running"sv, "review"sv))
            guard->change("pause"sv);
    };
    view->on_url_change = [guard, view](auto const& url) {
        if (!guard || guard->view() != view)
            return;
        if (!guard->m_visiting && guard->phase().is_one_of("ready"sv, "review"sv)
            && guard->m_state.get_string("url"sv) != url.serialize())
            guard->change("pause"sv);
        else
            guard->changed();
    };
    view->on_load_finish = [guard, view](auto const&) {
        if (!guard || guard->view() != view)
            return;
        if (!guard->m_visiting) {
            guard->changed();
            return;
        }
        // Give the document a turn to settle. Never infer success from a
        // spinner or the previous address before an actual load completion.
        QTimer::singleShot(140, guard, [guard, view, serial = guard->m_generation] {
            if (guard && guard->view() == view && guard->m_visiting && !view->is_loading())
                guard->complete(serial, JsonObject {});
        });
    };
    auto closed = [guard, view] {
        if (!guard || guard->view() != view)
            return;
        QTimer::singleShot(0, guard, [guard, view] {
            if (guard && guard->view() == view) {
                guard->release();
                guard->m_error = "The task page closed. Start a new task to try again.";
                guard->changed();
            }
        });
    };
    view->on_close = [closed] { closed(); };
    view->on_web_content_crashed = [closed](auto) { closed(); };
    return true;
}

bool Driver::approve()
{
    auto token = m_state.get_string("approval"sv);
    if (!token.has_value() || phase() != "review"sv || m_window.is_private() == WebView::IsPrivate::Yes || epoch_presenting(m_window))
        return false;
    if (!m_view && !create_surface()) {
        m_error = "Could not open a temporary page.";
        changed();
        return false;
    }
    JsonObject fields;
    fields.set("approval"sv, *token);
    return apply("approve"sv, move(fields));
}

bool Driver::action(String const& key, QString const& value)
{
    if (!m_view || m_view->is_loading() || phase() != "ready"sv)
        return false;
    JsonObject fields;
    fields.set("key"sv, key);
    fields.set("value"sv, ak_string_from_qstring(value));
    return apply("action"sv, move(fields));
}

bool Driver::change(StringView method)
{
    if (!method.is_one_of("pause"sv, "take"sv, "return"sv, "cancel"sv) || !m_view)
        return false;
    return apply(method);
}

Optional<JsonObject> Driver::export_result(StringView method)
{
    if (!method.is_one_of("note"sv, "chat"sv) || !m_view)
        return {};
    auto result = request(method);
    if (!result.has_value() || result->get_bool("ok"sv) != true) {
        m_error = result.has_value() ? qstring_from_ak_string(result->get_string("message"sv).value_or(String {})) : "Export unavailable";
        changed();
        return {};
    }
    return result;
}

void Driver::changed()
{
    if (on_change)
        on_change();
}

bool Driver::apply(StringView method, JsonObject fields)
{
    auto reply = request(method, move(fields));
    if (!reply.has_value() || reply->get_bool("ok"sv) != true) {
        if (method.is_one_of("approve"sv, "complete"sv, "pause"sv))
            release();
        m_error = reply.has_value() ? qstring_from_ak_string(reply->get_string("message"sv).value_or("Review this step again."_string)) : "Task unavailable";
        changed();
        return false;
    }
    ++m_generation;
    m_timeout.stop();
    m_visiting = false;
    m_state = reply.release_value();
    m_error.clear();
    m_expiry.start(15 * 60 * 1000);
    auto state = phase();
    if (m_view) {
        auto owner = state == "owner"sv;
        m_view->setEnabled(owner);
        m_view->setFocusPolicy(owner ? Qt::StrongFocus : Qt::NoFocus);
        if (owner)
            m_view->setFocus();
    }
    if (state == "running"sv) {
        // Queue one effect. Stop, close, pause or takeover invalidates both
        // this callback and any late result of an already issued operation.
        auto step = m_state.get_object("step"sv);
        m_visiting = step.has_value() && step->get_string("kind"sv) == "visit"sv;
        QTimer::singleShot(0, this, [this, serial = m_generation] { issue(serial); });
    }
    changed();
    return true;
}

void Driver::issue(u64 serial)
{
    if (m_generation != serial || !m_view || phase() != "running"sv)
        return;
    if (epoch_presenting(m_window)) {
        change("pause"sv);
        return;
    }
    m_timeout.start(20000);
    auto step = m_state.get_object("step"sv);
    if (!step.has_value())
        return complete(serial);
    auto url = step->get_string("url"sv).value_or(String {});
    if (m_visiting) {
        auto destination = URL::Parser::basic_parse(url);
        if (!destination.has_value() || destination->serialize() != url || destination->includes_credentials() || !destination->scheme().is_one_of("http"sv, "https"sv))
            return complete(serial);
        m_view->load(*destination);
        return;
    }
    if (m_view->is_loading() || m_view->url().serialize() != url)
        return complete(serial);
    auto command = step->get_string("command"sv);
    if (!command.has_value() || !command->bytes_as_string_view().starts_with("ghost:"sv))
        return complete(serial);
    QPointer<Driver> guard(this);
    m_view->request_epoch_page_tool(*command)->when_resolved([guard, serial](String const& result) {
                                               if (!guard || guard->m_generation != serial)
                                                   return;
                                               auto parsed = JsonValue::from_string(result);
                                               if (parsed.is_error() || !parsed.value().is_object())
                                                   return guard->complete(serial);
                                               guard->complete(serial, parsed.release_value());
                                           })
        .when_rejected([guard, serial](auto const&) {
            if (guard)
                guard->complete(serial);
        });
}

void Driver::complete(u64 serial, Optional<JsonValue> result)
{
    if (serial != m_generation || !m_view || phase() != "running"sv)
        return;
    if (epoch_presenting(m_window)) {
        change("pause"sv);
        return;
    }
    JsonObject fields;
    auto step = m_state.get_object("step"sv);
    if (step.has_value())
        fields.set("ticket"sv, step->get_string("ticket"sv).value_or(String {}));
    fields.set("failed"sv, !result.has_value());
    if (result.has_value())
        fields.set("result"sv, result.release_value());
    apply("complete"sv, move(fields));
}

void Driver::release()
{
    ++m_generation;
    m_timeout.stop();
    m_expiry.stop();
    m_visiting = false;
    if (m_state.has("id"sv))
        (void)request("close"sv);
    m_state = {};
    if (m_view) {
        auto* view = m_view.data();
        m_view.clear();
        view->hide();
        view->deleteLater();
    }
}

void Driver::stop()
{
    release();
    m_error.clear();
    changed();
}

}
