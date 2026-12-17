/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/JsonObject.h>
#include <QObject>
#include <QPointer>
#include <QTimer>

namespace Ladybird {

class BrowserWindow;
class WebContentView;

namespace Ghost {

// One instance per native desk. Rust owns the agenda, reviewed actions,
// limits and receipts. These methods are not exposed through WebUI.
class Driver final : public QObject {
public:
    Driver(BrowserWindow&, QWidget& surface, QObject& owner);
    virtual ~Driver() override;

    Function<void()> on_change;
    JsonObject const& state() const { return m_state; }
    String phase() const;
    QString error() const { return m_error; }
    WebContentView* view() const;
    Optional<JsonObject> draft(StringView input);
    String suggest(String const& address) const;
    bool prepare(QStringList const& urls, QString const& topic);
    bool approve();
    bool action(String const& key, QString const& value);
    bool change(StringView);
    Optional<JsonObject> export_result(StringView method);
    void stop();

private:
    friend class Link;
    Optional<JsonObject> request(StringView, JsonObject = {}) const;
    bool apply(StringView, JsonObject = {});
    void changed();
    bool create_surface();
    void issue(u64);
    void complete(u64, Optional<JsonValue> = {});
    void expire();
    void release();

    BrowserWindow& m_window;
    QWidget& m_surface;
    QPointer<WebContentView> m_view;
    JsonObject m_state;
    QString m_error;
    QTimer m_timeout;
    QTimer m_expiry;
    u64 m_generation { 0 };
    bool m_visiting { false };
};

}

}
