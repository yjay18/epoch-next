/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "Link.h"
#include "Disclosure.h"
#include "Driver.h"
#include <Epoch/Epoch.h>
#include <UI/Qt/StringUtils.h>

#include <QApplication>
#include <QClipboard>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSocketNotifier>
#include <QTabBar>
#include <QVBoxLayout>

namespace Ladybird::Ghost {

static QString text(JsonObject const& data, StringView name)
{
    return qstring_from_ak_string(data.get_string(name).value_or(String {}));
}

Link::Link(Driver& driver, QWidget& parent)
    : QWidget(&parent)
    , m_driver(driver)
{
    setObjectName("epochLink");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 5, 0, 0);
    layout->setSpacing(10);
    auto button = [this](QString const& name, QString const& label, bool primary = false) {
        auto* item = new QPushButton(label, this);
        item->setObjectName("epochLink" + name);
        item->setAutoDefault(false);
        item->setProperty("primary", primary);
        item->setCursor(Qt::PointingHandCursor);
        return item;
    };
    m_switch = new QTabBar;
    m_switch->setObjectName("epochLinkMode");
    m_switch->setDrawBase(false);
    m_switch->addTab("Preview");
    m_switch->addTab("Exact JSON");
    layout->addWidget(m_switch);
    m_pretty = new QTextEdit;
    m_pretty->setObjectName("epochLinkPreview");
    m_pretty->setAccessibleName("Page data to share");
    m_pretty->setReadOnly(true);
    m_pretty->setAcceptRichText(false);
    m_pretty->setTabChangesFocus(true);
    m_pretty->setMinimumSize(40, 56);
    m_pretty->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    layout->addWidget(m_pretty, 1);
    m_body = new QPlainTextEdit;
    m_body->setObjectName("epochLinkBody");
    m_body->setAccessibleName("Outside tool request");
    m_body->setReadOnly(true);
    m_body->setTabChangesFocus(true);
    m_body->setMinimumSize(40, 56);
    m_body->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    m_body->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    m_body->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(m_body, 1);
    connect(m_switch, &QTabBar::currentChanged, this, [this](int index) {
        m_body->setVisible(index == 1);
        m_pretty->setVisible(index == 0);
    });
    m_command = new QLineEdit;
    m_command->setObjectName("epochLinkCommand");
    m_command->setReadOnly(true);
    m_command->setAccessibleName("One-use client command");
    layout->addWidget(m_command);
    m_copy = button("Copy", "Copy command");
    layout->addWidget(m_copy);
    m_description = new QLabel;
    m_description->setTextFormat(Qt::PlainText);
    m_description->setWordWrap(true);
    m_description->setProperty("role", "small");
    layout->addWidget(m_description);
    m_start = button("Start", "Create one-time connection", true);
    layout->addWidget(m_start);
    auto* buttons = new QHBoxLayout;
    m_decline = button("Decline", "Decline");
    m_allow = button("Allow", {}, true);
    m_take = button("Take", "Take control and disconnect");
    buttons->addWidget(m_decline);
    buttons->addWidget(m_allow, 1);
    layout->addLayout(buttons);
    layout->addWidget(m_take);

    connect(m_start, &QPushButton::clicked, this, [this] { pump("start"sv); });
    connect(m_copy, &QPushButton::clicked, this, [this] {
        if (m_command->text().isEmpty())
            return;
        QApplication::clipboard()->setText(m_command->text());
        m_copy->setText("Copied");
    });
    connect(m_decline, &QPushButton::clicked, this, [this] {
        if (reviewing())
            pump("decline"sv, m_token);
    });
    connect(m_allow, &QPushButton::pressed, this, [this] { m_pressed = m_token; });
    connect(m_allow, &QPushButton::clicked, this, [this] {
        if (reviewing() && m_pressed == m_token)
            pump("approve"sv, m_pressed);
        m_pressed = {};
    });
    connect(m_take, &QPushButton::clicked, this, [this] {
        disconnect_client();
        (void)m_driver.change("take"sv);
    });
    for (auto* timer : { &m_timeout, &m_more }) {
        timer->setSingleShot(true);
        timer->setTimerType(Qt::PreciseTimer);
        connect(timer, &QTimer::timeout, this, [this] { pump("poll"sv); });
    }
    m_events = Epoch::register_page_sender([this](auto const&, JsonValue const& payload) {
        if (m_active && payload.is_object() && payload.as_object().get_string("event"sv) == "chat:enabled"sv
            && payload.as_object().get_object("data"sv).value_or(JsonObject {}).get_bool("enabled"sv) != true)
            disconnect_client("Chat was turned off. The local connection is closed.");
    });
}

Link::~Link()
{
    if (m_events)
        Epoch::unregister_page_sender(m_events);
    on_change = nullptr;
    if (m_active)
        stop();
}

void Link::setup()
{
    if (m_active || m_driver.view() || m_driver.phase() != "draft"sv)
        return;
    m_notice.clear();
    m_active = true;
    render();
}

void Link::notify()
{
    if (on_change)
        on_change();
}

void Link::stop()
{
    if (m_active)
        disconnect_client();
}

void Link::disable_watchers()
{
    m_timeout.stop();
    m_more.stop();
    for (auto watcher : { m_reader, m_writer }) {
        if (watcher)
            watcher->setEnabled(false);
    }
}

void Link::disconnect_client(QString const& message)
{
    disable_watchers();
    m_active = false;
    m_waiting = false;
    if (auto lease = m_data.get_string("lease"sv); lease.has_value()) {
        JsonObject query;
        query.set("lease"sv, *lease);
        (void)m_driver.request("outside:stop"sv, AK::move(query));
    }
    m_data = {};
    m_pressed = {};
    m_token = {};
    m_command->clear();
    m_body->clear();
    m_pretty->clear();
    m_notice = message;
    if (m_driver.phase() == "running"sv)
        m_driver.change("pause"sv);
    notify();
}

void Link::watch(int descriptor)
{
#if defined(AK_OS_MACOS) || defined(AK_OS_LINUX)
    if (!m_reader || m_reader->socket() != descriptor) {
        if (m_reader)
            m_reader->deleteLater();
        if (m_writer)
            m_writer->deleteLater();
        m_reader = new QSocketNotifier(descriptor, QSocketNotifier::Read, this);
        m_writer = new QSocketNotifier(descriptor, QSocketNotifier::Write, this);
        for (auto watcher : { m_reader, m_writer }) {
            connect(watcher, &QSocketNotifier::activated, this, [this] { pump("poll"sv); });
        }
    }
    m_reader->setEnabled(true);
    m_writer->setEnabled(m_data.get_bool("write"sv) == true);
    if (m_data.get_bool("more"sv) == true)
        m_more.start(4);
    m_timeout.start(qMax(1, m_data.get_integer<int>("timeout"sv).value_or(1)));
#else
    (void)descriptor;
#endif
}

void Link::pump(StringView method, String const& token)
{
    if (!m_active || m_dispatching)
        return;
    disable_watchers();
    JsonObject query;
    if (auto lease = m_data.get_string("lease"sv); lease.has_value())
        query.set("lease"sv, *lease);
    if (!token.is_empty())
        query.set("token"sv, token);
    auto reply = m_driver.request(MUST(String::formatted("outside:{}", method)), AK::move(query));
    if (!reply.has_value() || reply->get_bool("ok"sv) != true) {
        auto reason = reply.has_value() ? text(*reply, "message"sv) : QString {};
        return disconnect_client(reason.isEmpty() ? "The local connection closed." : reason);
    }
    auto fd = reply->get_integer<int>("socket"sv).value_or(-1);
    if (fd < 0)
        return disconnect_client("The local connection closed.");
    m_data = reply.release_value();
    watch(fd);
    if (auto transition = m_data.get_object("transition"sv); transition.has_value()) {
        JsonObject action = *transition;
        m_data.remove("transition"sv);
        dispatch(action);
    }
    if (m_active)
        render();
}

void Link::dispatch(JsonObject const& transition)
{
    auto effect = transition.get_string("effect"sv).value_or(String {});
    if (effect == "take"sv) {
        disconnect_client();
        (void)m_driver.change("take"sv);
        return;
    }
    if (effect == "close"sv) {
        m_driver.stop();
        return;
    }
    auto review = transition.get_object("review"sv);
    if (effect != "run"sv || !review.has_value() || review->get_string("phase"sv) != "review"sv || m_waiting)
        return disconnect_client("The proposal expired.");
    // This review was built and bound by Rust. No client-supplied object is
    // ever forwarded to the Driver or interpreted as a page-tool command.
    m_dispatching = m_waiting = true;
    m_driver.m_state = *review;
    auto started = m_driver.approve();
    m_dispatching = false;
    if (!started) {
        m_driver.stop();
        return disconnect_client("The task could not start.");
    }
}

void Link::driver_changed()
{
    if (!m_active || m_dispatching)
        return;
    auto phase = m_driver.phase();
    if (phase.is_one_of("paused"sv, "owner"sv))
        return disconnect_client("The local tool was disconnected.");
    if (!m_waiting || phase == "running"sv)
        return;
    m_waiting = false;
    if (phase != "ready"sv)
        return disconnect_client("The page stopped. The local tool was disconnected.");
    pump("complete"sv);
}

QString Link::heading() const
{
    if (auto review = m_data.get_object("pending"sv); review.has_value())
        return text(*review, "title"sv);
    if (m_waiting)
        return "Running steps";
    if (m_data.is_empty())
        return "Connect a tool";
    if (m_data.get_bool("initialized"sv) == true)
        return "Connected";
    return "Waiting for a tool";
}

QString Link::caption() const
{
    auto name = text(m_data, "name"sv);
    if (!name.isEmpty())
        return "Client name (self-reported)\n" + name;
    return "Give one local MCP client access to a new, separate session for up to 15 minutes.";
}

void Link::render()
{
    auto setup = m_data.is_empty();
    auto command = text(m_data, "command"sv);
    auto invitation = !command.isEmpty();
    auto pending = m_data.get_object("pending"sv);
    auto token = pending.has_value() ? pending->get_string("token"sv).value_or(String {}) : String {};
    auto current = !token.is_empty() && token == m_token;
    m_token = token;
    m_start->setVisible(setup);
    m_command->setVisible(invitation);
    m_copy->setVisible(invitation);
    if (m_command->text() != command) {
        m_command->setText(command);
        m_command->setCursorPosition(0);
        m_copy->setText("Copy command");
    }
    m_allow->setVisible(reviewing());
    m_decline->setVisible(reviewing());
    m_take->setVisible(m_driver.view() && !reviewing());
    if (current)
        return;
    m_switch->hide();
    m_pretty->hide();
    m_pretty->clear();
    m_body->show();
    if (pending.has_value()) {
        auto button = text(*pending, "button"sv);
        m_body->setPlainText(text(*pending, "body"sv));
        auto sharing = pending->get_bool("disclosure"sv) == true;
        if (sharing && show_disclosure(*m_pretty, m_body->toPlainText())) {
            m_switch->setCurrentIndex(0);
            m_switch->show();
            m_pretty->show();
            m_body->hide();
        }
        m_allow->setText(button);
        m_allow->setEnabled(false);
        m_decline->setFocus();
        // An incoming proposal must not land under a previous click.
        QTimer::singleShot(350, this, [this, token] {
            if (m_active && m_token == token)
                m_allow->setEnabled(true);
        });
        m_description->setText(sharing ? "The client can send this data elsewhere. Check Exact JSON to see the full message." : "Only approve a request you expected. Sites may run scripts and respond immediately.");
    } else if (setup) {
        m_body->setPlainText("1.  Create a one-time connection and copy the command into your local client.\n\n2.  Check each page and action before it runs. The tool starts signed out, with no access to your tabs or history.\n\n3.  Review the exact excerpts and control labels before sharing. Only share what you trust this tool to keep.");
        m_description->setText("Nothing listens until you create a connection. Taking control ends the client’s access.");
    } else if (invitation) {
        m_body->setPlainText("In the tool you trust, add a local MCP server using the command below.\n\nChoose standard input and output (stdio). If asked for separate arguments, use the program /usr/bin/nc, then the two arguments shown after it.\n\nThis invitation works once and expires in 15 minutes.");
        m_description->setText("The socket belongs to this user account. Treat the command as private.");
    } else if (m_waiting) {
        m_body->setPlainText(text(m_driver.state(), "message"sv));
        m_description->setText("The tool will receive a completion status. It needs your approval to read anything.");
    } else {
        m_body->setPlainText(m_driver.view() ? "The page is ready.\n\nThe tool can ask to share excerpts or propose another action. Its requests will appear here." : "Waiting for a request.\n\nThis client can propose pages and actions. Nothing opens until you approve it.");
        m_description->setText("Only approve requests from the tool you just connected. You can disconnect at any time.");
    }
    notify();
}

}
