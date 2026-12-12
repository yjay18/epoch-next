/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include <AK/JsonArray.h>
#include <Dot/Ghost/Driver.h>
#include <Dot/Ghost/View.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Promise.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>

#include <QDialog>
#include <QMouseEvent>
#include <QPointer>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

void check_ghosts(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto until = [&](auto condition, WebContentView* source = nullptr) {
        QTimer wake;
        wake.start(35);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(9000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        if (!condition() && source)
            dbgln("Ghost wait ended on {} at {} loading={} visible={}", source->title(), source->url(), source->is_loading(), source->isVisible());
        VERIFY(condition());
    };
    auto ready = [&](WebContentView& view, StringView expected) {
        until([&] { return !view.is_loading() && (view.title() == expected || view.title().utf16_view().starts_with("Failure"sv)); }, &view);
        dbgln("Task view {}: {}", view.view_id(), view.title());
        VERIFY(view.title() == expected);
    };
    size_t empty_requests = 0;
    size_t cookie_requests = 0;
    size_t frame_requests = 0;
    LocalPages site([&](StringView path) {
        if (path.starts_with("/frame/"sv)) {
            ++frame_requests;
            return ByteString(R"HTML(<!doctype html><script>
            let [, ,mode,who] = location.pathname.split('/');
            const prior = localStorage.getItem('frame');
            if (mode === 'seed') localStorage.setItem('frame', who);
            parent.postMessage((mode === 'seed' ? prior === null : prior === who) ? 'correct' : 'wrong frame ' + prior, '*');
            </script>)HTML");
        }
        if (path == "/dialogs"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><script>
                alert('No native dialog'); const safe = !confirm('Cancel this') && prompt('Refuse input') === null && !window.open('/popup');
                const permissions = ['camera','microphone','notifications','geolocation'];
                Promise.all(permissions.map(name => navigator.permissions.query({name}).then(r => r.state, () => 'unsupported')))
                  .then(states => document.title = safe && states.includes('denied') && states.every(s => s === 'unsupported' || s === 'denied') ? 'Denied' : 'Failure ' + [safe,...states].join('-'));
            </script>)HTML");
        return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Seeding</title>
            <script>
                const [,mode,who] = location.pathname.split('/');
                const earlier = [document.cookie, localStorage.getItem('lane'), sessionStorage.getItem('lane')];
                const expected = mode === 'seed' ? ['', null, null] : ['lane=' + who, who, who];
                if (mode === 'seed') {
                    document.cookie = 'lane=' + who + '; path=/; SameSite=Lax';
                    localStorage.setItem('lane',who); sessionStorage.setItem('lane',who);
                }
                onmessage = e => {
                    if(e.source !== document.querySelector('iframe').contentWindow) return;
                    document.title = e.data === 'correct' && JSON.stringify(earlier) === JSON.stringify(expected)
                        ? mode + ' ' + who : 'Failure ' + who + ' ' + e.data + ' ' + JSON.stringify(earlier);
                };
            </script>
            <body><iframe title="Cross site" src="about:blank"></iframe>
            <script>document.querySelector('iframe').src = 'http://localhost:' + location.port + '/frame/' + mode + '/' + who;</script>)HTML");
    });
    site.on_request = [&](StringView path, StringView headers) {
        if (path.starts_with("/seed/"sv)) {
            EXPECT(!headers.contains("lane="sv));
            ++empty_requests;
        }
        if (path.starts_with("/verify/"sv)) {
            auto lane = path.substring_view("/verify/"sv.length()).split_view('?').first();
            auto expected = ByteString::formatted("lane={}", lane);
            EXPECT(headers.contains(expected.view()));
            ++cookie_requests;
        }
        EXPECT(path != "/popup"sv);
    };
    auto& regular = app.new_window({ site.url("/seed/ordinary"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    regular.setAttribute(Qt::WA_DontShowOnScreen);
    regular.resize(1280, 892);
    regular.show();
    auto& browsing = app.new_window({ site.url("/seed/private"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    browsing.setAttribute(Qt::WA_DontShowOnScreen);
    browsing.show();
    app.set_active_window(regular);
    ready(regular.view(), "seed ordinary"sv);
    ready(browsing.view(), "seed private"sv);
    auto check = [&](WebContentView& view, StringView lane, bool seed = false) {
        auto mode = seed ? "seed"sv : "verify"sv;
        auto turn = frame_requests + 1;
        auto url = site.url(MUST(String::formatted("/{}/{}?turn={}", mode, lane, turn)));
        view.load(url);
        // A second verification on the same origin can start with the
        // previous page's success title. Require a fresh network round trip.
        until([&] { return frame_requests >= turn && view.url() == url; }, &view);
        auto expected = MUST(String::formatted("{} {}", mode, lane));
        ready(view, expected);
    };
    dbgln("Ghost: simultaneous tasks and regular and private tabs on the same origin");
    {
        QDialog host(&regular);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(920, 660);
        auto* a = Ghost::create_view(host);
        auto* b = Ghost::create_view(host);
        VERIFY(a && b && a->view_id() != b->view_id());
        for (auto* view : { a, b }) {
            EXPECT(view->is_private() == WebView::IsPrivate::Yes);
            view->resize(host.size());
        }
        a->show();
        b->hide();
        host.show();
        check(*a, "one"sv, true);
        check(*b, "two"sv, true);
        EXPECT(a->page_mute_state() == Web::HTML::MuteState::Muted);
        EXPECT(b->page_mute_state() == Web::HTML::MuteState::Muted);
        a->hide();
        b->show();
        check(*b, "two"sv);
        check(*a, "one"sv);
        check(regular.view(), "ordinary"sv);
        check(browsing.view(), "private"sv);
        a->load(site.url("/dialogs"sv));
        ready(*a, "Denied"sv);
        delete a;
        delete b;
        auto* c = Ghost::create_view(host);
        VERIFY(c);
        c->resize(host.size());
        c->show();
        check(*c, "three"sv, true);
        check(*c, "three"sv);
        check(browsing.view(), "private"sv);
        EXPECT_EQ(empty_requests, 5u);
        EXPECT_EQ(cookie_requests, 6u);
        EXPECT_EQ(frame_requests, empty_requests + cookie_requests);
        dbgln("Ghost: {} clean starts, {} matching cookies, {} separate frame storage checks", empty_requests, cookie_requests, frame_requests);
    }
    settle(150);
    auto refused = [&](WebContentView& view, String command) {
        Optional<bool> blocked;
        view.request_dot_page_tool(move(command))->when_resolved([&](auto const&) { blocked = false; }).when_rejected([&](Error const&) { blocked = true; });
        until([&] { return blocked.has_value(); }, &view);
        EXPECT(*blocked);
    };
    refused(regular.view(), "ghost:inspect"_string);
    refused(browsing.view(), "ghost:inspect"_string);
    int loads = 0;
    LocalPages routes([&](StringView path) {
        ++loads;
        if (path == "/hours"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Winter hours</title>
                <article><h1>Winter hours</h1><p>The crossing closes at 17:00 after low tide.</p></article>)HTML");
        if (path == "/restricted"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Extra field</title>
                <input type=password><article><p>Never read this page</p></article>)HTML");
        EXPECT(path == "/guide"sv);
        return ByteString(R"HTML(<!doctype html><meta charset=utf-8><title>Shore guide</title><link rel=icon href=data:,>
            <style>body{padding:42px;font:18px system-ui} main{max-width:600px} summary{padding:14px}
            button{position:fixed;left:8px;top:8px;width:160px;height:40px;}input{display:block;width:240px}</style>
            <button onclick="document.title='Owner at helm';this.textContent='Kept'">Manual action</button>
            <main><h1>Shore guide</h1><p>Tide pools fill with seawater before sunrise.</p>
            <input id="query" type="search" aria-label="Search fields" oninput="document.title=event.isTrusted || navigator.userActivation.isActive ? 'Failure activated' : 'Inserted ' + this.value">
            <input value="Must not capture this" name="user"><input type="search" value="Do not replace" aria-label="Occupied">
            <details><summary>More tide facts</summary><p>Low tide exposes the lower trail and the rock arch.</p></details>
            <a href="/hours" onclick="location='/no';return false">Winter hours</a> <a href="/no" hidden>Invisible link</a>
            <a href="/no" download>Save a file</a>
            <a id="moving" href="/before">Current conditions</a>
            <div style="height:1320px"></div><h2>Rock pools</h2><p>Look out for the sea anemones.</p>
            <script>
            document.querySelector("details").ontoggle = function() {
                if(this.open) setTimeout(()=> { moving.href='/after'; document.title='Target moved' },900);
            };
            window.onscroll=()=>{ if(window.scrollY>750)document.title="On the rocks"; };
            </script></main>)HTML");
    });
    auto guide = qstring_from_ak_string(routes.url("/guide"sv).serialize());
    {
        QDialog host(&regular);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(920, 660);
        auto* layout = new QVBoxLayout(&host);
        layout->setContentsMargins(0, 0, 0, 0);
        host.show();
        Ghost::Driver private_driver(browsing, host, host);
        EXPECT(!private_driver.prepare({ guide }, "Tide"));
        EXPECT(!private_driver.view());
        Ghost::Driver run(regular, host, host);
        run.on_change = [&] {
            dbgln("Task: {} · {} · {}", run.phase(), run.state().get_string("message"sv).value_or(String {}), run.error());
        };
        auto finished = [&](StringView phase) {
            until([&] { return run.phase() != "running"sv; }, run.view());
            VERIFY(run.phase() == phase);
        };
        auto key = [&](StringView label) {
            for (auto const& row : run.state().get_array("choices"sv)->values()) {
                if (row.as_object().get_string("label"sv) == label)
                    return String(row.as_object().get_string("key"sv).value());
            }
            dbgln("No choice for {} in {}", label, run.state().get("choices"sv).value_or(JsonValue {}));
            VERIFY_NOT_REACHED();
        };
        auto next = [&](StringView label, QString text = {}) {
            VERIFY(run.action(key(label), text));
            VERIFY(run.phase() == "review"sv);
            EXPECT(!run.state().has("step"sv));
            VERIFY(run.approve());
        };
        VERIFY(run.prepare({ guide }, "low tide"));
        EXPECT(!run.view());
        settle(120);
        EXPECT_EQ(loads, 0);
        VERIFY(run.approve());
        VERIFY(run.change("pause"sv));
        settle(250);
        EXPECT_EQ(loads, 0);
        QPointer<WebContentView> cancelled(run.view());
        run.stop();
        settle(100);
        EXPECT(cancelled.isNull());
        VERIFY(run.prepare({ guide }, "low tide") && run.approve());
        finished("ready"sv);
        auto& current = *run.view();
        auto first_id = current.view_id();
        EXPECT(!current.isEnabled());
        EXPECT_EQ(loads, 1);
        auto raw = run.state().serialized();
        EXPECT(!raw.contains("Invisible link"sv) && !raw.contains("Must not capture"sv) && !raw.contains("Occupied"sv));
        EXPECT(!raw.contains("Save a file"sv) && !raw.contains("rock arch"sv));
        refused(current, "videos"_string);
        next("Search fields"sv, "a quiet bay");
        finished("ready"sv);
        ready(current, "Inserted a quiet bay"sv);
        EXPECT(!run.state().has("step"sv));
        next("More tide facts"sv);
        finished("ready"sv);
        EXPECT(run.state().serialized().contains("rock arch"sv));
        ready(current, "Target moved"sv);
        next("Current conditions"sv);
        finished("paused"sv);
        EXPECT_EQ(loads, 1);
        VERIFY(run.change("take"sv));
        EXPECT(current.isEnabled());
        settle(120);
        QPointF point(32, 24);
        QMouseEvent down(QEvent::MouseButtonPress, point, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, point, point, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&current, &down);
        QApplication::sendEvent(&current, &up);
        ready(current, "Owner at helm"sv);
        VERIFY(run.change("return"sv));
        EXPECT(run.phase() == "review"sv && !current.isEnabled());
        VERIFY(run.approve());
        finished("ready"sv);
        EXPECT_EQ(run.view()->view_id(), first_id);
        EXPECT_EQ(loads, 1);
        next("Rock pools"sv);
        finished("ready"sv);
        ready(current, "On the rocks"sv);
        next("Winter hours"sv);
        finished("ready"sv);
        ready(current, "Winter hours"sv);
        EXPECT_EQ(loads, 2);
        EXPECT_EQ(run.state().get_array("sources"sv)->size(), 2u);
        EXPECT(run.state().serialized().contains("17:00"sv));
        auto note = run.export_result("note"sv);
        EXPECT(note.has_value() && note->get_string("id"sv).has_value());
        dbgln("Ghost: takeover retained the view and state, two visits and a two-source note");
        run.stop();
        VERIFY(run.prepare({ qstring_from_ak_string(routes.url("/restricted"sv).serialize()) }, "Tide") && run.approve());
        finished("paused"sv);
        EXPECT(!run.state().serialized().contains("Never read"sv));
        run.stop();
    }
    settle(120);
    delete &browsing;
    delete &regular;
    settle(120);
}

}
