/*
 * Copyright (c) 2026-present, the Dot developers.
 */
#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <Dot/BrowserTools.h>
#include <Dot/ChatDock.h>
#include <Dot/Dot.h>
#include <LibCore/Promise.h>
#include <QPointer>
#include <QToolButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/Tab.h>

namespace Ladybird {

void check_expanding_chat(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    LocalPages site([&](StringView path) {
        if (path != "/favicon.ico"sv)
            ++loads;
        return ByteString(R"html(<!doctype html><link rel=icon href=data:,><title>Seabirds</title>
            <style>body{background:#f8f6f1;color:#2d3837;max-width:29em;margin:4em auto;font:18px/1.6 Georgia}h1{font-size:44px;line-height:1.1}h4{letter-spacing:.15em;font:600 12px system-ui;color:#97592b}</style>
            <article><h4>FIELD GUIDE &nbsp; / &nbsp; THE ATLANTIC</h4><h1>Small islands, full skies</h1>
            <p>Every spring the northern gannets return to their breeding grounds on the cliffs. Loose groups wheel over the water, looking for a shoal of fish.</p>
            <p>Watch the tip of a diving bird's wing. Just before the plunge, it folds back against the body.</p></article>)html");
    });
    auto yes = [](StringView method, StringView data) {
        auto result = Dot::answer(method, MUST(JsonValue::from_string(data)));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
    };
    yes("chat:enable"sv, R"({"enabled":true})"sv);
    yes("chat:configure"sv, R"({"provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30})"sv);
    auto& host = app.new_window({ site.url("/gannets"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 826);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    until("start at field guide"sv, [&] { return host.view().title() == "Seabirds"sv && !host.view().is_loading(); });
    QPointer<Tab> first = host.current_tab();
    VERIFY(handle_dot_command(host.view(), "/ask When do the gannets return?"sv));
    QPointer<QWidget> dock;
    until("show Chat desk"sv, [&] {
        dock = first->findChild<QWidget*>("DotChatDock");
        return dock && dock->isVisible();
    });
    QPointer<WebContentView> panel = dock->findChild<WebContentView*>();
    auto* expand = dock->findChild<QToolButton*>("dotExpandChat");
    VERIFY(panel && expand);
    until("chat ready in its dock"sv, [&] {
        return !panel->is_loading() && panel->url() == URL::URL::about("chat"sv) && panel->title() == "Chat"sv;
    });
    settle(220);
    auto selected = [&]() {
        Optional<ByteString> text;
        panel->selected_text()->when_resolved([&](auto& value) { text = value; });
        until("read test selection"sv, [&] { return text.has_value(); });
        return text.release_value();
    };
    auto select_question = [&] {
        panel->setFocus();
        click(*panel, { panel->width() * .52, panel->height() - 116. });
        settle(70);
        panel->select_all();
        settle(90);
        return selected();
    };
    auto question = select_question();
    save_test_window(host, "move-dock", panel);
    auto corner = dock->grab().toImage().pixelColor(6, 6);
    EXPECT(corner.alpha() == 255 && corner.lightness() > 0);
    EXPECT_EQ(question, "When do the gannets return?"sv);
    auto id = panel->view_id();
    auto pid = panel->web_content_pid();
    auto width = panel->width();
    QElapsedTimer timer;
    timer.start();
    expand->click();
    auto elapsed = timer.elapsed();
    until("moving the same chat into a tab"sv, [&] { return host.tab_count() == 2 && panel && &host.view() == panel && panel->width() > width && panel->isVisible(); });
    settle(220);
    VERIFY(!dock && panel && &host.view() == panel && host.tab_index(first) == 0);
    EXPECT_EQ(panel->url().serialize(), "about:chat"sv);
    EXPECT_EQ(panel->web_content_pid(), pid);
    EXPECT_EQ(panel->view_id(), id);
    EXPECT_EQ(host.current_tab()->title(), QString("Chat"));
    EXPECT(host.current_tab()->session_tab_id().has_value());
    EXPECT(!host.current_tab()->location_edit().text().contains("context="));
    save_test_window(host, "move-expanded");
    EXPECT_EQ(selected(), "When do the gannets return?"sv);
    auto* moved = host.current_tab();
    host.activate_tab(0);
    EXPECT(!first->findChild<QWidget*>("DotChatDock"));
    EXPECT(handle_dot_command(host.view(), "/close"sv));
    until("close original source"sv, [&] { return host.tab_count() == 1 && host.current_tab() == moved; });
    settle(200);
    VERIFY(!first && panel && &host.view() == panel);
    EXPECT_EQ(select_question(), "When do the gannets return?"sv);
    EXPECT_EQ(loads, 1);
    dbgln("Move Chat to tab took {} ms. Source requests: {}", elapsed, loads);
    host.hide();
    delete &host;
}

}
