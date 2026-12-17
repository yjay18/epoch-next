/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Ghost/View.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Promise.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/WebContentView.h>

#include <CommonCrypto/CommonCrypto.h>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QTemporaryDir>

namespace Ladybird {

// Seals a vault the way Electron's safeStorage does on macOS, with Apple's
// own CommonCrypto: an independent check of the Rust reader.
static QByteArray seal(QByteArray const& secret, QByteArray const& plain)
{
    u8 key[16];
    VERIFY(CCKeyDerivationPBKDF(kCCPBKDF2, secret.constData(), secret.size(), reinterpret_cast<u8 const*>("saltysalt"), 9, kCCPRFHmacAlgSHA1, 1003, key, sizeof(key)) == kCCSuccess);
    QByteArray iv(16, ' ');
    QByteArray sealed(plain.size() + 16, 0);
    size_t written = 0;
    VERIFY(CCCrypt(kCCEncrypt, kCCAlgorithmAES128, kCCOptionPKCS7Padding, key, sizeof(key), iv.constData(), plain.constData(), plain.size(), sealed.data(), sealed.size(), &written) == kCCSuccess);
    sealed.truncate(written);
    return "v10" + sealed;
}

void check_logins(Application& app)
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
        wake.start(40);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(7500);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        if (!condition()) {
            if (auto* window = app.active_window_if_any(); window && window->current_tab())
                dbgln("Logins wait ended on {}", window->view().title());
            for (auto* label : QApplication::allWidgets()) {
                if (auto* text = qobject_cast<QLabel*>(label))
                    dbgln("Logins notice: {}", ak_string_from_qstring(text->text()));
            }
        }
        VERIFY(condition());
    };

    // Pages report their own field values and events through the title; the
    // fill itself never reads anything back.
    auto const* report = R"HTML(<script>
        const seen = [];
        for (const kind of ['input', 'change'])
            document.addEventListener(kind, e => { seen.push(kind + ':' + (e.target.name || e.target.id) + (e.bubbles ? '' : '!') + (kind === 'input' && !e.composed ? '?' : '')); show(); }, true);
        function show() {
            const values = [...document.querySelectorAll('input')].map(i => i.value).join('|');
            document.title = 'Filled ' + values + ' ' + seen.join(',');
        }
        addEventListener('load', () => document.title = 'Ready');
        </script>)HTML";
    LocalPages site([&](StringView path) {
        StringView body;
        if (path == "/both"sv)
            body = R"HTML(<form><input name=search type=search><input name=user autocomplete=username><input name=other><input name=pass type=password></form>)HTML"sv;
        else if (path == "/temp-submit"sv)
            body = R"HTML(<form onsubmit="event.preventDefault();document.title='TempSub'"><input name=user value="temp-user"><input name=pass type=password value="temp-secret"><button id=go type=submit style="position:fixed;left:0;top:0;width:200px;height:60px">Go</button></form>)HTML"sv;
        else if (path == "/password"sv)
            body = R"HTML(<form><input name=pass type=password></form>)HTML"sv;
        else if (path == "/email"sv)
            body = R"HTML(<input name=query><form><input id=account-email type=email><button>Next</button></form>)HTML"sv;
        else if (path == "/signup"sv)
            body = R"HTML(<form><input name=email type=email><input name=pass type=password autocomplete=new-password></form>)HTML"sv;
        else if (path == "/hidden"sv)
            body = R"HTML(<input name=decoy type=password style="opacity:0"><div style="visibility:hidden"><input name=ghost type=password></div><input name=gone type=password hidden><form><input name=user><input name=pass type=password></form>)HTML"sv;
        else if (path == "/frame"sv)
            body = R"HTML(<iframe srcdoc="<form><input name=user><input name=pass type=password></form>"></iframe>)HTML"sv;
        else
            body = "<p>Elsewhere</p>"sv;
        return ByteString::formatted("<!doctype html><meta charset=utf-8><link rel=icon href=data:,><title>Loading</title>{}{}", body, report);
    });

    QTemporaryDir fixture;
    VERIFY(fixture.isValid());
    auto write = [&](QString const& relative, QByteArray const& bytes) {
        QDir(fixture.path()).mkpath(QFileInfo(relative).path());
        QFile file(fixture.path() + "/" + relative);
        VERIFY(file.open(QIODevice::WriteOnly));
        VERIFY(file.write(bytes) == bytes.size());
    };
    auto origin = ByteString::formatted("http://127.0.0.1:{}", site.url("/"sv).port_or_default());
    write("profiles.json", R"({"v":1,"last":"abcd1234"})");
    write("Profiles/abcd1234/profile.json", R"({"name":"Work"})");
    auto vault = QString(R"({"v":1,"logins":[
        {"id":"00112233445566aa","site":"x","origin":"%1","username":"ann@example.test","password":"correct \"horse\"","at":2},
        {"id":"00112233445566bb","site":"x","origin":"%1","username":"","password":"no-name","at":1},
        {"id":"00112233445566cc","site":"x","origin":"https://elsewhere.test","username":"zed","password":"z","at":3}]})")
                     .arg(QString::fromUtf8(origin.characters(), origin.length()));
    write("Profiles/abcd1234/vault.bin", seal("fixture-safe-storage-secret", vault.toUtf8()));
    qputenv("EPOCH_IMPORT_FROM", fixture.path().toUtf8());
    qputenv("EPOCH_LINK_SECRET", "fixture-safe-storage-secret");
    // Fixture mode never reaches the real Keychain: this reader must not run.
    Epoch::KeychainReader forbidden = [](String const&, Function<void(Optional<ByteBuffer>)>) { VERIFY_NOT_REACHED(); };

    auto& window = app.new_window({ site.url("/both"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    window.resize(900, 640);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    app.set_active_window(window);
    auto& view = window.view();
    auto notice = [&](QString const& text) {
        until([&] {
            for (auto* label : view.findChildren<QLabel*>()) {
                if (label->text() == text)
                    return true;
                if (!label->property("seen").toBool() && !label->text().isEmpty()) {
                    label->setProperty("seen", true);
                    dbgln("Logins: other notice {}", ak_string_from_qstring(label->text()));
                }
            }
            return false;
        });
        settle(2500);
    };
    auto load = [&](StringView path) {
        view.load(site.url(path));
        until([&] { return view.url() == site.url(path) && view.title() == "Ready"sv && !view.is_loading(); });
        settle(60);
    };
    auto open = [&](int count) {
        EXPECT(handle_epoch_command(view, "/fill"sv));
        until([&] { return view.findChild<QMenu*>("epochLoginMenu") != nullptr; });
        auto* menu = view.findChild<QMenu*>("epochLoginMenu");
        settle(60);
        VERIFY(menu && menu->isVisible() && menu->actions().size() == 1 + count);
        return menu;
    };
    auto choose = [&](QMenu* menu, int index) {
        menu->setActiveAction(menu->actions().at(index + 1));
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(menu, &key);
    };
    auto filled = [&](StringView expected) {
        until([&] { return view.title() == expected; });
    };

    until([&] { return view.title() == "Ready"sv && !view.is_loading(); });
    dbgln("Logins: off by default");
    EXPECT(handle_epoch_command(view, "/login"sv));
    notice("Turn on Epoch Browser logins in Epoch Next settings");

    JsonObject none;
    auto page = [&](bool settings, bool activated) { return Epoch::LinkCaller { .settings_page = settings, .activated = activated, .temporary = true }; };
    EXPECT_EQ(Epoch::link_page_call("link:enable"sv, none, page(false, true), forbidden).get_bool("ok"sv), false);
    EXPECT_EQ(Epoch::link_page_call("link:enable"sv, none, page(true, false), forbidden).get_bool("ok"sv), false);
    auto on = Epoch::link_page_call("link:enable"sv, none, page(true, true), forbidden);
    EXPECT_EQ(on.get_bool("unlocked"sv), true);
    EXPECT_EQ(on.get_integer<int>("count"sv), 3);
    EXPECT(!on.has("service"sv));

    dbgln("Logins: exact origin, newest first, username and password");
    auto* menu = open(2);
    EXPECT(menu->actions().at(0)->text() == "127.0.0.1");
    EXPECT(menu->actions().at(1)->text() == "ann@example.test");
    EXPECT(menu->actions().at(2)->text() == "No username");
    choose(menu, 0);
    filled(R"(Filled |ann@example.test||correct "horse" input:user,change:user,input:pass,change:pass)"sv);

    dbgln("Logins: empty saved username fills the password only");
    load("/both"sv);
    choose(open(2), 1);
    filled("Filled |||no-name input:pass,change:pass"sv);

    load("/password"sv);
    choose(open(2), 0);
    filled(R"(Filled correct "horse" input:pass,change:pass)"sv);

    dbgln("Logins: email-first page gets the username only");
    load("/email"sv);
    choose(open(2), 0);
    filled("Filled |ann@example.test input:account-email,change:account-email"sv);

    dbgln("Logins: hidden and transparent password fields are skipped");
    load("/hidden"sv);
    choose(open(2), 0);
    filled(R"(Filled |||ann@example.test|correct "horse" input:user,change:user,input:pass,change:pass)"sv);

    dbgln("Logins: sign-up and framed forms are not filled");
    for (auto path : { "/signup"sv, "/frame"sv }) {
        load(path);
        choose(open(2), 0);
        notice("No sign-in fields found on this page");
        EXPECT_EQ(view.title(), "Ready"sv);
    }

    dbgln("Logins: navigating between the menu and the pick fills nothing");
    load("/password"sv);
    menu = open(2);
    load("/both"sv);
    QPointer<QMenu> stale(menu);
    if (stale)
        choose(menu, 0);
    settle(400);
    EXPECT_EQ(view.title(), "Ready"sv);

    dbgln("Logins: no saved login for another origin");
    auto elsewhere = URL::Parser::basic_parse(MUST(String::formatted("http://localhost:{}/both", site.url("/"sv).port_or_default()))).value();
    view.load(elsewhere);
    until([&] { return view.url() == elsewhere && view.title() == "Ready"sv && !view.is_loading(); });
    EXPECT(handle_epoch_command(view, "/fill"sv));
    notice(QStringLiteral("No login saved in Epoch Browser for localhost"));

    auto refused = [&](WebContentView& target, String command) {
        Optional<bool> blocked;
        target.request_epoch_page_tool(move(command))->when_resolved([&](auto const&) { blocked = false; }).when_rejected([&](Error const&) { blocked = true; });
        until([&] { return blocked.has_value(); });
        EXPECT(*blocked);
    };
    auto command = R"(login:{"username":"ann@example.test","password":"correct horse"})"_string;

    dbgln("Logins: private windows and Ghost task views are refused at the Hub");
    auto& other = app.new_window({ site.url("/both"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    other.setAttribute(Qt::WA_DontShowOnScreen);
    other.show();
    app.set_active_window(other);
    until([&] { return other.view().title() == "Ready"sv && !other.view().is_loading(); });
    EXPECT(handle_epoch_command(other.view(), "/fill"sv));
    EXPECT(!other.view().findChild<QMenu*>("epochLoginMenu"));
    refused(other.view(), command);
    settle(200);
    EXPECT_EQ(other.view().title(), "Ready"sv);
    delete &other;
    app.set_active_window(window);
    {
        QDialog host(&window);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(900, 640);
        auto* task = Ghost::create_view(host);
        VERIFY(task);
        task->resize(host.size());
        task->show();
        host.show();
        task->load(site.url("/both"sv));
        until([&] { return task->title() == "Ready"sv && !task->is_loading(); });
        refused(*task, command);
        settle(200);
        EXPECT_EQ(task->title(), "Ready"sv);
        delete task;
    }

    dbgln("Logins: turning off forgets the key; the page can't reach link methods");
    auto off = Epoch::link_page_call("link:disable"sv, none, page(true, false), forbidden);
    EXPECT_EQ(off.get_bool("on"sv), false);
    EXPECT_EQ(off.get_bool("unlocked"sv), false);
    EXPECT(Epoch::link_fill("00112233445566aa"sv, site.url("/both"sv).serialize(), true).get_bool("ok"sv) == false);
    {
        auto temp_url = site.url("/temp-submit"sv);
        window.current_tab()->navigate(temp_url);
        until([&] { return window.view().url() == temp_url && window.view().title() == "Ready"sv && !window.view().is_loading(); });
        QPointF go_pos(60., 30.);
        QMouseEvent down(QEvent::MouseButtonPress, go_pos, go_pos, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, go_pos, go_pos, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&window.view(), &down);
        QApplication::sendEvent(&window.view(), &up);
        until([&] { return window.view().title() == "TempSub"sv; });
        settle(250);
        EXPECT(!window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")));
    }
    qunsetenv("EPOCH_IMPORT_FROM");
    qunsetenv("EPOCH_LINK_SECRET");
    delete &window;
    settle(100);
}

}
