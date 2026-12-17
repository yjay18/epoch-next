/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/JsonObject.h>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSocketNotifier;
class QTabBar;
class QTextEdit;

namespace Ladybird::Ghost {

class Driver;

// Native controls only. Rust owns every byte exchanged with a client,
// the task binding, the proposal and its exact, one-use disclosure.
class Link final : public QWidget {
public:
    Link(Driver&, QWidget&);
    virtual ~Link() override;
    Function<void()> on_change;
    void setup();
    bool active() const { return m_active; }
    bool reviewing() const { return !m_token.is_empty(); }
    bool inviting() const { return m_data.has("lease"sv); }
    QString heading() const;
    QString caption() const;
    QString notice() const { return m_notice; }
    void driver_changed();
    void stop();

private:
    void pump(StringView, String const& = {});
    void watch(int descriptor);
    void disable_watchers();
    void render();
    void disconnect_client(QString const& message = {});
    void dispatch(JsonObject const& transition);
    void notify();

    Driver& m_driver;
    JsonObject m_data;
    String m_token;
    String m_pressed;
    QString m_notice;
    bool m_active { false };
    bool m_dispatching { false };
    bool m_waiting { false };
    QPointer<QSocketNotifier> m_reader;
    QPointer<QSocketNotifier> m_writer;
    QTimer m_timeout;
    QTimer m_more;
    u64 m_events { 0 };
    QPlainTextEdit* m_body;
    QTabBar* m_switch;
    QTextEdit* m_pretty;
    QLabel* m_description;
    QLineEdit* m_command;
    QPushButton* m_copy;
    QPushButton* m_start;
    QPushButton* m_decline;
    QPushButton* m_allow;
    QPushButton* m_take;
};

}
