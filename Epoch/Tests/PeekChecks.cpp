/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "AdditionalChecks.h"
#include "ContextClick.h"
#include "LocalPages.h"
#include "WindowShot.h"
#include <AK/JsonObject.h>
#include <LibCore/Promise.h>
#include <QAction>
#include <QDialog>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QKeyEvent>
#include <QPushButton>
#include <QToolButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>

namespace Ladybird {

void check_link_preview(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    int articles = 0;
    int unexpected = 0;
    bool referrer = false;
    LocalPages site([&](StringView path) {
        if (path == "/favicon.ico"sv)
            return ByteString {};
        ++loads;
        if (path == "/owner"sv || path == "/private"sv)
            return ByteString(R"HTML(<!doctype html><meta charset=utf-8><title>Field notes</title><link rel=icon href=data:,>
                <style>body{margin:0}a,button{display:block;width:300px;height:58px;font:18px/56px Georgia;text-align:center}</style>
                <a id=story href="/visit" onclick="document.title='Source clicked';return false">Open the island guide</a>
                <button onclick="story.dispatchEvent(new MouseEvent('click',{button:0,shiftKey:true,bubbles:true,cancelable:true}))">Test page click</button>
                <a href="/visit" referrerpolicy=no-referrer>Read privately</a>
                <script>
                if (location.pathname==='/owner') localStorage.setItem('reader','regular')
                document.addEventListener('click',e=>{ if(e.shiftKey && !e.isTrusted){document.title='Synthetic click';e.preventDefault();e.stopPropagation()} },true)
                </script>)HTML");
        if (path != "/visit"sv) {
            ++unexpected;
            return ByteString("<!doctype html><title>Unexpected</title>");
        }
        ++articles;
        return ByteString(R"HTML(<!doctype html><meta charset=utf-8><title>Loading</title><link rel=icon href=data:,>
            <style>
            *{box-sizing:border-box}body{margin:0;background:#f8f6ec;color:#193e42;font-family:system-ui;min-height:3200px}
            article{margin:auto;max-width:780px;padding:58px 42px}h1{font:clamp(42px,8vw,72px)/1.04 Georgia;letter-spacing:-.046em;margin:19px 0 24px}
            small{text-transform:uppercase;letter-spacing:.24em;font:600 11px system-ui}p{font:20px/1.58 Georgia;margin:22px 0;max-width:580px}
            svg{width:100%;display:block;background:#ecd7b5;border-radius:4px}input,button{font:15px system-ui;padding:9px}input{width:205px}form button{width:80px}
            button{cursor:pointer}form{position:fixed;left:8px;top:8px;display:none}body.editing form{display:flex}
            </style>
            <article><small>West coast　／　Field guide　03</small><h1>Islands at low tide</h1>
            <svg viewBox="0 0 720 232"><rect width="720" height="232" fill="#eedebe"/><circle cx="480" cy="94" r="52" fill="#e4844b"/>
            <path d="M0 128 Q30 116 118 117L236 137L366 129L539 140L684 103L720 112V232H0Z" fill="#88a69d"/>
            <path d="M0 144H720V232H0Z" fill="#4d8585"/>
            <path d="M0 95L52 104L79 112L96 98L142 102L166 90L209 91L222 119L266 136L291 154L333 165H0Z" fill="#234e51"/>
            <path d="M720 122L676 134L637 136L597 158L561 169L553 183L421 217L310 232H720Z" fill="#183f48"/>
            <g stroke="#ebcc91" stroke-width="2.4" stroke-linecap="round"><path d="M430 151h87m-117 12h93m-26 7h66m-111 8h55m-70 8h110m-53 8h36"/>
            <path stroke="#b6cebd" d="M100 178h72m-43 21h82m-103 17h212m-37-29h99m-43-30h42"/></g>
            <path stroke="#244b4f" stroke-width="2" fill="none" d="M256 49q11 0 15 8q5-8 16-8m34-15q9 0 13 6q6-7 12-6"/></svg>
            <p>As the water draws back, a path of pale stones appears between the two islands. A curlew is the first to cross.</p></article>
            <form onsubmit="return false"><input id="field" placeholder="Observation" oninput="document.title='Entry '+value"><button type=button onclick="history.pushState({},'', '#shore');window.scrollTo(0,1250);update()">Shore</button></form>
            <button style="position:fixed;top:12px;right:13px;border:1px solid #96aba7;color:#245158;background:#f8f6ec;border-radius:20px;font-size:12px;width:86px;height:34px" onclick="this.remove();document.body.className='editing';field.focus();document.title='Editing'">Add note</button>
            <script>
            function update(){document.title=location.hash?'Shore '+field.value:'Cove '+field.value}
            history.scrollRestoration='manual'; onpopstate=update
            document.title=localStorage.getItem('reader')?'In the channel':'Private coast'
            </script>)HTML");
    });
    site.on_request = [&](StringView url, StringView request) {
        if (url == "/visit"sv)
            referrer = request.contains("referer:"sv, CaseSensitivity::CaseInsensitive);
    };
    auto open_window = [&](WebView::IsPrivate privacy) -> BrowserWindow& {
        auto url = site.url(privacy == WebView::IsPrivate::Yes ? "/private"sv : "/owner"sv);
        auto& host = app.new_window({ url }, {}, BrowserWindow::IsPopupWindow::No, privacy, {}, ShowWindow::No);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(1200, 800);
        host.show();
        host.activateWindow();
        app.set_active_window(host);
        until("preview source"sv, [&] { return host.view().url() == url && host.view().title() == "Field notes"sv && !host.view().is_loading(); });
        settle(160);
        return host;
    };
    auto preview = [](BrowserWindow& host) { return host.findChild<QDialog*>("epochLinkPreview"); };
    auto pane_for = [](QDialog& sheet) { return sheet.findChild<WebContentView*>("epochPeekContent"); };
    auto shift = [](WebContentView& view, QPointF point) {
        QMouseEvent down(QEvent::MouseButtonPress, point, view.mapToGlobal(point), Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, point, view.mapToGlobal(point), Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
        QApplication::sendEvent(&view, &down);
        QApplication::sendEvent(&view, &up);
    };
    auto wait_for_sheet = [&](BrowserWindow& host, StringView title) {
        until("preview rendered"sv, [&] {
            auto* dialog = preview(host);
            auto* pane = dialog ? pane_for(*dialog) : nullptr;
            return pane && pane->isVisible() && pane->title() == title && !pane->is_loading()
                && dialog->findChild<QPushButton*>("epochPeekOpen")->isEnabled();
        }, 15500);
        settle(200);
        return preview(host);
    };
    auto& host = open_window(WebView::IsPrivate::No);
    auto* original = host.current_tab();
    click(host.view(), { 110, 82 });
    until("synthetic event reached page code"sv, [&] { return host.view().title() == "Synthetic click"sv; });
    EXPECT(!preview(host) && articles == 0 && loads == 1);
    auto* sleeping = &host.create_deferred_tab(site.url("/never"sv), BrowserWindow::TabLocation::end(), "Unopened");
    shift(host.view(), { 97, 28 });
    auto* sheet = wait_for_sheet(host, "In the channel"sv);
    auto* pane = pane_for(*sheet);
    EXPECT(host.current_tab() == original && host.view().title() == "Synthetic click"sv);
    EXPECT(!pane->session_tab_id().has_value() && articles == 1 && referrer);
    EXPECT(host.tab_count() == 2 && !sleeping->is_loaded());
    EXPECT(sheet->findChild<QWidget*>("epochPeekIdentity")->accessibleName().contains("http://127.0.0.1:"));
    save_test_surface(*sheet, "peek", pane);
    auto id = pane->view_id();
    auto pid = pane->web_content_pid();
    click(*pane, { pane->width() - 42., 26 });
    until("preview input"sv, [&] { return pane->title() == "Editing"sv; });
    QKeyEvent g(QEvent::KeyPress, Qt::Key_G, Qt::NoModifier, "G");
    QApplication::sendEvent(pane, &g);
    until("edited preview"sv, [&] { return pane->title() == "Entry G"sv; });
    click(*pane, { 245, 23 });
    until("same-document history"sv, [&] {
        return pane->title() == "Shore G"sv && pane->can_navigate_back()
            && pane->url().fragment().has_value() && *pane->url().fragment() == "shore"sv
            && pane->displayed_url() == pane->url();
    });
    auto top = [](WebContentView& view) {
        Optional<String> value;
        bool rejected = false;
        view.request_epoch_page_tool("position"_string)
            ->when_resolved([&](String const& result) { value = result; })
            .when_rejected([&](Error const&) { rejected = true; });
        until("preview scroll offset"sv, [&] { return value.has_value() || rejected; });
        if (rejected || value->is_empty())
            return -1;
        return MUST(JsonValue::from_string(*value)).as_object().get_integer<int>("y"sv).value_or(-1);
    };
    auto wait_for_scroll = [&](WebContentView& view, Optional<int> expected = {}) {
        QElapsedTimer timer;
        timer.start();
        int offset;
        do {
            offset = top(view);
            if (expected.has_value() ? offset == *expected : offset >= 1200)
                return offset;
            settle(30);
        } while (timer.elapsed() < 4000);
        warnln("Peek scroll did not settle, last offset {} CSS px", offset);
        return offset;
    };
    // A title change acknowledges pushState, but not the asynchronous scroll.
    // Wait before traversing history, then verify the same position on return.
    auto scroll = wait_for_scroll(*pane);
    VERIFY(scroll >= 1200);
    auto* open = sheet->findChild<QPushButton*>("epochPeekOpen");
    auto* back = sheet->findChild<QToolButton*>("epochPeekBack");
    auto* forward = sheet->findChild<QToolButton*>("epochPeekForward");
    until("Back control"sv, [&] { return back->isEnabled(); });
    back->click();
    until("preview Back retained the form"sv, [&] {
        return pane->title() == "Cove G"sv && !pane->url().fragment().has_value()
            && pane->displayed_url() == pane->url() && forward->isEnabled();
    });
    forward->click();
    until("preview Forward retained the form"sv, [&] {
        return pane->title() == "Shore G"sv && pane->url().fragment().has_value() && *pane->url().fragment() == "shore"sv
            && pane->displayed_url() == pane->url() && !pane->is_loading() && back->isEnabled();
    });
    EXPECT_EQ(wait_for_scroll(*pane, scroll), scroll);
    // Let refresh_later() commit the updated URL and Open button state before promoting.
    settle(30);
    until("Open control"sv, [&] { return open->isEnabled(); });
    QElapsedTimer elapsed;
    elapsed.start();
    open->click();
    auto duration = elapsed.elapsed();
    settle(320);
    VERIFY(!preview(host) && host.tab_count() == 3 && &host.view() == pane);
    EXPECT(host.view().view_id() == id && host.view().web_content_pid() == pid);
    EXPECT(host.view().session_tab_id().has_value() && host.view().can_navigate_back());
    EXPECT(host.view().title() == "Shore G"sv && host.current_tab()->title() == "Shore G");
    EXPECT(host.current_tab()->location_edit().text().contains("/visit#shore"));
    EXPECT_EQ(wait_for_scroll(host.view(), scroll), scroll);
    EXPECT(!sleeping->is_loaded() && articles == 1 && loads == 2);
    dbgln("Native Peek: opened as tab in {}ms. Same view {}, renderer {}, offset {} CSS px and form. {} article request.", duration, id, pid, scroll, articles);
    host.view().navigate_back_action().trigger();
    until("promoted history retained the form"sv, [&] { return host.view().title() == "Cove G"sv; });
    EXPECT(articles == 1);
    host.activate_tab(host.tab_index(original));
    settle(290);
    host.resize(657, 579);
    settle(270);
    context_click(host.view(), { 114, 139 }, "Peek at link");
    sheet = wait_for_sheet(host, "In the channel"sv);
    pane = pane_for(*sheet);
    EXPECT(!referrer && articles == 2 && !pane->session_tab_id().has_value());
    save_test_surface(*sheet, "peek-compact", pane);
    QPointer<WebContentView> closed(pane);
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(pane, &esc);
    settle(310);
    EXPECT(!preview(host) && !closed && host.current_tab() == original && host.tab_count() == 3);
    shift(host.view(), { 97, 28 });
    sheet = wait_for_sheet(host, "In the channel"sv);
    closed = pane_for(*sheet);
    host.activate_tab(1);
    settle(300);
    EXPECT(!closed && !preview(host) && host.tab_count() == 3);
    EXPECT(articles == 3 && !sleeping->is_loaded());
    auto& guest = open_window(WebView::IsPrivate::Yes);
    shift(guest.view(), { 97, 28 });
    sheet = wait_for_sheet(guest, "Private coast"sv);
    pane = pane_for(*sheet);
    EXPECT(pane->is_private() == WebView::IsPrivate::Yes && guest.tab_count() == 1);
    QKeyEvent adopt(QEvent::KeyPress, Qt::Key_Return, Qt::ControlModifier);
    QApplication::sendEvent(pane, &adopt);
    settle(330);
    EXPECT(!preview(guest) && guest.tab_count() == 2 && guest.view().is_private() == WebView::IsPrivate::Yes);
    EXPECT(&guest.view() == pane && guest.view().title() == "Private coast"sv);
    EXPECT_EQ(articles, 4);
    EXPECT_EQ(unexpected, 0);
    EXPECT_EQ(loads, 6);
    delete &guest;
    delete &host;
    settle(180);
}

}
