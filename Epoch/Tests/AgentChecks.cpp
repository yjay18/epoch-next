/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <LibCore/EventLoop.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/WebContentView.h>

#include <QDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QTabBar>
#include <QTextEdit>
#include <QTimer>

#include "WindowShot.h"

namespace Ladybird {

void check_local_tool(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto until = [&](auto condition) {
        QTimer wake;
        wake.start(35);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(6000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        VERIFY(condition());
    };
    size_t requests = 0;
    LocalPages site([&](StringView path) {
        ++requests;
        if (path == "/hours"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><meta charset=utf-8>
            <title>Hours</title><article><h1>Coastal paths</h1><p>The path opens at 09:00.</p></article>)HTML");
        EXPECT(path == "/island"sv);
        return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><meta charset=utf-8>
            <title>Island field notes</title>
            <style>body{background:#edf3ed;color:#153a34;font:18px/1.6 system-ui;margin:9%}
            h1{font:normal 50px Georgia;margin-bottom:12px} article{max-width:620px}
            details{margin:28px 0;border-top:1px solid #99b1a3;border-bottom:1px solid #99b1a3;padding:16px 0}
            a{color:inherit}input{font:inherit;padding:10px 12px;border:1px solid #99b1a3;border-radius:12px}</style>
            <article><h1>Island field notes</h1><p>Herons feed along the eastern shore when the water falls.</p>
            <input type=search aria-label="Look up a bird" placeholder="Look up a bird" oninput="document.title='Searched for '+this.value">
            <input type=hidden value="Hidden text">
            <details><summary>The northern cove</summary><p>Gannets arrive in early June.</p></details>
            <a href="/hours">Opening hours</a><script>window.secret="Confidential"</script></article>)HTML");
    });
    auto& window = app.new_window({ URL::URL::about("blank"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.resize(1170, 794);
    window.show();
    app.set_active_window(window);
    auto enable = [](bool enabled) {
        JsonObject query;
        query.set("enabled"sv, enabled);
        auto result = Epoch::answer("chat:enable"sv, move(query));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("enabled"sv) == enabled);
    };
    enable(false);
    EXPECT(handle_epoch_command(window.view(), "/agents"sv));
    EXPECT(!window.findChild<QDialog*>("epochGhostDesk"));
    enable(true);
    EXPECT(handle_epoch_command(window.view(), "/mcp"sv));
    QPointer<QDialog> desk(window.findChild<QDialog*>("epochGhostDesk"));
    VERIFY(desk && desk->isVisible());
    auto button = [&](QString const& name) {
        auto* widget = desk->findChild<QPushButton*>("epochLink" + name);
        VERIFY(widget);
        return widget;
    };
    auto* body = desk->findChild<QPlainTextEdit*>("epochLinkBody");
    auto* command = desk->findChild<QLineEdit*>("epochLinkCommand");
    auto* allow = button("Allow");
    auto* decline = button("Decline");
    VERIFY(command && command->text().isEmpty() && body && button("Start")->isVisible());
    settle(160);
    save_test_surface(*desk, "tools-consent", nullptr);
    button("Start")->click();
    VERIFY(command->isVisible() && command->text().startsWith("/usr/bin/nc -U /tmp/epoch-next-"));
    auto socket = command->text().split(' ').last();
    EXPECT(QFileInfo::exists(socket));
    EXPECT_EQ(requests, 0u);
    QProcess fixture;
    // The test client runs the very same one-use stdio transport the native
    // panel offers. The browser itself never launches or configures a client.
    fixture.setProgram("/usr/bin/nc");
    fixture.setArguments({ "-U", socket });
    fixture.start();
    until([&] { return fixture.state() == QProcess::Running && !QFileInfo::exists(socket); });
    EXPECT(command->text().isEmpty());
    auto send = [&](QJsonObject message) {
        message["jsonrpc"] = "2.0";
        auto line = QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
        VERIFY(fixture.write(line) == line.size());
    };
    auto receive = [&] {
        until([&] { return fixture.canReadLine(); });
        auto value = QJsonDocument::fromJson(fixture.readLine()).object();
        EXPECT(value["jsonrpc"].toString() == "2.0");
        EXPECT(value.contains("result"));
        return value["result"].toObject();
    };
    send({ { "id", 1 }, { "method", "initialize" }, { "params", QJsonObject { { "protocolVersion", "2025-11-25" }, { "clientInfo", QJsonObject { { "name", "Island notes" }, { "version", "1.0" } } } } } });
    EXPECT(receive()["protocolVersion"].toString() == "2025-11-25");
    send({ { "method", "notifications/initialized" } });
    send({ { "id", 2 }, { "method", "tools/list" } });
    EXPECT_EQ(receive()["tools"].toArray().size(), 8);
    int request_id = 2;
    auto propose = [&](QString const& name, QJsonObject arguments) {
        dbgln("Native local tool: {} ({})", name, request_id + 1);
        send({ { "id", ++request_id }, { "method", "tools/call" }, { "params", QJsonObject { { "name", name }, { "arguments", arguments } } } });
    };
    auto review = [&] {
        until([&] { return allow->isVisible() && allow->isEnabled(); });
        EXPECT(!fixture.canReadLine());
        EXPECT(decline->isVisible());
        return body->toPlainText();
    };
    auto response = [&](bool failed = false) {
        auto data = receive();
        EXPECT_EQ(data["isError"].toBool(), failed);
        return data["content"].toArray().first().toObject()["text"].toString();
    };
    auto target = qstring_from_ak_string(site.url("/island"sv).serialize());
    propose("ghost_open", { { "url", target } });
    EXPECT(review().contains(target));
    EXPECT_EQ(requests, 0u);
    EXPECT(!desk->findChild<WebContentView*>("epochTaskView"));
    decline->click();
    response(true);
    EXPECT_EQ(requests, 0u);
    propose("ghost_open", { { "url", target } });
    EXPECT(review().contains(target));
    allow->click();
    auto first = response();
    EXPECT(!first.contains("Herons") && !first.contains("Island"));
    auto guest = QJsonDocument::fromJson(first.toUtf8()).object()["id"].toString();
    VERIFY(!guest.isEmpty());
    auto* page = desk->findChild<WebContentView*>("epochTaskView");
    VERIFY(page && !page->isEnabled());
    auto view = page->view_id();
    EXPECT_EQ(requests, 1u);
    QJsonObject scope { { "id", guest } };
    propose("ghost_read", scope);
    auto preview = review();
    EXPECT(preview.contains("Herons") && preview.contains("Opening hours"));
    EXPECT(!preview.contains("Hidden text") && !preview.contains("Confidential") && !preview.contains("Gannets"));
    auto* mode = desk->findChild<QTabBar*>("epochLinkMode");
    auto* readable = desk->findChild<QTextEdit*>("epochLinkPreview");
    VERIFY(mode && mode->isVisible() && readable && readable->isVisible());
    EXPECT(readable->toPlainText().contains("Herons") && readable->toPlainText().contains("Opening hours") && !body->isVisible());
    settle(80);
    save_test_surface(*desk, "tools-share", page);
    mode->setCurrentIndex(1);
    EXPECT(body->isVisible() && body->toPlainText() == preview && !readable->isVisible());
    decline->click();
    EXPECT(!response(true).contains("Herons"));
    propose("ghost_read", scope);
    EXPECT_EQ(review(), preview);
    EXPECT(mode->currentIndex() == 0 && readable->isVisible());
    allow->click();
    EXPECT_EQ(response(), preview);
    propose("ghost_type", { { "id", guest }, { "into", "Look up a bird" }, { "text", "Sandpiper" } });
    EXPECT(review().contains("Sandpiper"));
    EXPECT(page->title() == "Island field notes"sv);
    EXPECT(!mode->isVisible() && body->isVisible() && readable->toPlainText().isEmpty());
    save_test_surface(*desk, "tools-action", page);
    allow->click();
    response();
    until([&] { return page->title() == "Searched for Sandpiper"sv; });
    propose("ghost_click", { { "id", guest }, { "text", "Opening hours" } });
    response(true);
    propose("ghost_read", scope);
    EXPECT(!review().contains("Hidden text"));
    allow->click();
    response();
    propose("ghost_click", { { "id", guest }, { "text", "Opening hours" } });
    EXPECT(review().contains("/hours"));
    EXPECT_EQ(requests, 1u);
    allow->click();
    response();
    until([&] { return page->title() == "Hours"sv; });
    EXPECT_EQ(requests, 2u);
    propose("ghost_read", scope);
    EXPECT(review().contains("09:00"));
    // Revoke while an actual disclosure is waiting. The old button and
    // client cannot recover the excerpts, but the owner retains the page.
    VERIFY(handle_epoch_command(window.view(), "/takeover"sv));
    EXPECT(page->isEnabled());
    EXPECT_EQ(view, page->view_id());
    EXPECT(!allow->isVisible());
    fixture.closeWriteChannel();
    until([&] { return fixture.state() == QProcess::NotRunning; });
    EXPECT(!fixture.readAllStandardOutput().contains("09:00"));
    EXPECT(!QFileInfo::exists(socket));
    desk->close();
    settle(140);
    EXPECT(!desk);
    EXPECT(handle_epoch_command(window.view(), "/agents"sv));
    desk = window.findChild<QDialog*>("epochGhostDesk");
    VERIFY(desk && desk->isVisible());
    button("Start")->click();
    auto second = desk->findChild<QLineEdit*>("epochLinkCommand")->text().split(' ').last();
    VERIFY(!second.isEmpty() && second != socket && QFileInfo::exists(second));
    enable(false);
    until([&] { return !QFileInfo::exists(second); });
    desk->close();
    settle(100);
    EXPECT(!desk);
    EXPECT_EQ(requests, 2u);
    dbgln("MCP: user-only stdio, two approved visits, exact disclosure, search, changed page, takeover and AI-off disconnect passed");
    delete &window;
    settle(120);
}

}
