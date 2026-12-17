/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/Outline.h>
#include <LibCore/Promise.h>
#include <UI/Qt/StringUtils.h>
#include <QLabel>

namespace Ladybird {

static void check_page_outline(Application& app, URL::URL const& base)
{
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto address = URL::Parser::basic_parse(MUST(String::formatted("{}?outline", base.serialize()))).value();
    auto& host = app.new_window({ address }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.resize(1180, 740);
    host.show();
    app.set_active_window(host);

    auto& loop = Core::EventLoop::current();
    auto wait_for = [&](auto condition, int ms = 5000) {
        bool timeout = false;
        QTimer limit;
        limit.setSingleShot(true);
        QObject::connect(&limit, &QTimer::timeout, &limit, [&] { timeout = true; });
        limit.start(ms);
        loop.spin_until([&] { return timeout || condition(); });
        return !timeout;
    };
    auto settle = [&](int ms) { (void)wait_for([] { return false; }, ms); };
    VERIFY(wait_for([&] { return host.view().title() == "The coastal path"sv && !host.view().is_loading(); }));
    settle(120);
    auto popup = [&] {
        EXPECT(handle_epoch_command(host.view(), "/outline"sv));
        auto found = wait_for([&] { return host.view().findChild<QMenu*>("epochPageOutline") != nullptr; }, 1350);
        if (!found) {
            for (auto* message : host.view().findChildren<QLabel*>())
                dbgln("Outline notice: {}", ak_string_from_qstring(message->text()));
        }
        VERIFY(found);
        settle(70);
        auto* menu = host.view().findChild<QMenu*>("epochPageOutline");
        VERIFY(menu);
        return menu;
    };
    auto select = [&](QMenu* menu, int index) {
        VERIFY(index >= 0 && index < menu->actions().size());
        menu->actions().at(index)->trigger();
        menu->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        settle(200);
    };
    auto top = [&]() {
        Optional<String> value;
        host.view().request_epoch_page_tool("position"_string)->when_resolved([&](String const& result) { value = result; });
        VERIFY(wait_for([&] { return value.has_value(); }));
        return MUST(JsonValue::from_string(*value)).as_object().get_integer<int>("y"sv).value_or(-1);
    };
    auto* menu = popup();
    VERIFY(menu->actions().size() == 5);
    EXPECT(menu->actions().at(2)->text().contains("Rock && sand"));
    select(menu, 2);
    auto stop = top();
    VERIFY(stop > 1700);
    // Store the position on switch. Leave the document mounted and return.
    host.new_tab_from_url(base, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    VERIFY(wait_for([&] { return host.view().title() == "Test shoreline"sv && !host.view().is_loading(); }));
    settle(160);
    host.activate_tab(0);
    settle(180);
    menu = popup();
    VERIFY(menu->actions().size() == 5);
    EXPECT(menu->actions().at(2)->text().contains("You stopped here"));
    select(menu, 0);
    VERIFY(top() < 150);
    menu = popup();
    VERIFY(menu->actions().size() == 7);
    EXPECT(menu->actions().first()->text() == QStringLiteral("Where you stopped"));
    EXPECT(menu->actions().at(1)->isSeparator());
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(menu->grab().save(path + "/outline.png"));
    select(menu, 0);
    EXPECT(abs(top() - stop) < 3);
    clear_epoch_positions();
    menu = popup();
    EXPECT(!menu->actions().at(2)->text().contains("You stopped here"));
    menu->close();
    dbgln("Restored an outline mark at {} CSS pixels with unchanged URL", stop);
    EXPECT(host.view().url() == address);
    host.hide();
    delete &host;
}

}
