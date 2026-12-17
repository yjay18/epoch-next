/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "LocalPages.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <Epoch/Player.h>
#include <Epoch/Visualizer.h>
#include <Epoch/VisualizerWindow.h>
#include <QAbstractButton>
#include <QDialog>
#include <QPointer>
#include <QShortcut>

namespace Ladybird {

static void check_floating_visualizer(Application& app, BrowserWindow& host, LocalPages& site, int const& pages)
{
    using namespace WindowTest;
    auto& first = *host.current_tab();
    auto id = first.view().view_id();
    auto mini = [&]() { return host.findChild<QWidget*>("epochMiniVisualizer"); };
    auto frames = [](u64 view) { return Visuals::playback_for_testing(view).frames; };
    auto source = [](u64 view) { return Visuals::playback_for_testing(view).source; };
    auto playing = [](u64 view) { return Visuals::playback_for_testing(view).metering; };
    auto expand = [&](WebContentView& view) {
        view.setFocus();
        click(view, QPointF { view.width() - 61., 28. });
    };
    VERIFY(!mini() && pages == 1);
    VERIFY(handle_epoch_command(host.view(), "/viz mic tunnel"sv));
    VERIFY(!mini() && host.tab_count() == 1);
    VERIFY(handle_epoch_command(host.view(), "/viz pip vinyl"sv));
    QPointer<QWidget> panel = mini();
    VERIFY(panel && panel->isVisible());
    auto* player = panel->findChild<WebContentView*>();
    VERIFY(player && player->view_id() != id);
    u64 floating = player->view_id();
    until("pin the original playback in a floating window"sv, [&] { return frames(floating) >= 5; });
    EXPECT_EQ(player->url().serialize(), "about:visualizer"sv);
    EXPECT_EQ(source(floating), id);
    EXPECT_EQ(host.tab_count(), 1);
    save_test_surface(*panel, "visualizer-vinyl", player);
    auto& second = host.new_tab_from_url(site.url("/second"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    until("the second audio fixture"sv, [&] { return second.view().title() == "Ready B"sv && !second.view().is_loading(); });
    settle(150);
    click(second.view(), { 40., 42. });
    until("second playback"sv, [&] { return second.view().title() == "Playing B"sv && second.view().tab_indicator_visible(WebView::TabIndicator::PlayingAudio); });
    panel->resize(298, 186);
    auto before = frames(floating);
    until("still painting the first tab"sv, [&] { return frames(floating) >= before + 4; });
    EXPECT_EQ(source(floating), id);
    save_test_surface(*panel, "visualizer-tiny", player);
    panel->showMinimized();
    until("minimized panel releases the meter"sv, [&] { return !playing(floating); });
    auto hidden = frames(floating);
    settle(600);
    EXPECT_EQ(frames(floating), hidden);
    panel->resize(440, 275);
    panel->showNormal();
    until("meter resumes"sv, [&] { return frames(floating) >= hidden + 3; });
    click(*player, { 200., 135. });
    until("the artwork visits its source"sv, [&] { return host.current_tab() == &first; });
    VERIFY(panel && source(floating) == id);
    dbgln("Floating visuals stayed pinned while B played. No samples over 600 ms minimized.");
    expand(*player);
    until("move into a full tab"sv, [&] { return !panel && host.tab_count() == 3 && frames(host.view().view_id()) > 4; });
    auto full = host.view().view_id();
    EXPECT_EQ(source(full), id);
    EXPECT_EQ(host.view().url().serialize(), "about:visualizer"sv);
    EXPECT_EQ(frames(floating), 0u);
    save_test_window(host, "visualizer-pinned");
    auto pop_out = [&] {
        auto& view = host.view();
        auto pad = qBound(16., .035 * view.height(), 36.);
        click(view, { view.width() - pad - 54 - 7 - 42 - 18, pad + 24 });
    };
    pop_out();
    until("pop out from a real in-page gesture"sv, [&] { return mini() && !playing(full) && host.current_tab() == &first; });
    panel = mini();
    player = panel->findChild<WebContentView*>();
    VERIFY(player);
    floating = player->view_id();
    until("second mini player receives the handoff"sv, [&] { return frames(floating) >= 3; });
    EXPECT_EQ(source(floating), id);
    EXPECT_EQ(source(full), 0u);
    auto previous = frames(full);
    expand(*player);
    until("return to original visualizer without another full tab"sv, [&] { return !panel && host.view().view_id() == full && frames(full) >= previous + 3; });
    EXPECT_EQ(host.tab_count(), 3);
    EXPECT_EQ(source(full), id);
    host.activate_tab(host.tab_index(&first));
    until("background viewer lets go"sv, [&] { return !playing(full); });
    VERIFY(handle_epoch_command(host.view(), "/viz"sv));
    VERIFY(host.view().view_id() == full && host.tab_count() == 3);
    until("reusing the current visualizer"sv, [&] { return playing(full); });
    // Both surfaces are on screen. Only the newly approved source should
    // keep the single mixer subscription.
    visualize_tab(second, true);
    panel = mini();
    VERIFY(panel);
    player = panel->findChild<WebContentView*>();
    VERIFY(player);
    floating = player->view_id();
    until("handover without hiding the old document"sv, [&] { return !source(full) && frames(floating) >= 3; });
    VERIFY(host.view().view_id() == full && source(floating) == second.view().view_id());
    open_epoch_player(host, &first);
    auto* media = host.findChild<QDialog*>("epochFloatingPlayer");
    VERIFY(media);
    auto* visualize = media->findChild<QAbstractButton*>("epochPlayerVisualize");
    VERIFY(visualize);
    until("the player offers live visuals"sv, [&] { return visualize->isEnabled(); });
    visualize->click();
    until("the player retakes the same full viewer"sv, [&] { return !panel && source(full) == id && playing(full); });
    media->close();
    host.activate_tab(host.tab_index(&second));
    until("background viewer lets go again"sv, [&] { return !playing(full); });
    VERIFY(handle_epoch_command(host.view(), "/visualize pip glyph rain"sv));
    panel = mini();
    VERIFY(panel);
    player = panel->findChild<WebContentView*>();
    VERIFY(player);
    floating = player->view_id();
    until("pin B"sv, [&] { return frames(floating) >= 4; });
    EXPECT_EQ(source(floating), second.view().view_id());
    save_test_surface(*panel, "visualizer-rain", player);
    auto second_id = second.view().view_id();
    second.view().toggle_page_mute_state();
    until("mute clears the floating meter"sv, [&] { return !playing(floating); });
    auto muted = frames(floating);
    settle(430);
    EXPECT_EQ(frames(floating), muted);
    second.view().toggle_page_mute_state();
    until("unmute resumes the same source"sv, [&] { return frames(floating) > muted + 2; });
    VERIFY(source(floating) == second_id);
    host.activate_tab(host.tab_index(&first));
    VERIFY(handle_epoch_command(host.view(), "/viz mini tunnel"sv));
    until("replacement releases the first window"sv, [&] { return !panel && mini(); });
    panel = mini();
    player = panel->findChild<WebContentView*>();
    VERIFY(player && host.findChildren<QWidget*>("epochMiniVisualizer").size() == 1);
    floating = player->view_id();
    until("the replacement sees only A"sv, [&] { return frames(floating) >= 5; });
    EXPECT_EQ(source(floating), id);
    first.navigate(site.url("/blank"sv));
    until("navigating the source ends the mini session"sv, [&] { return !panel && !playing(floating) && first.view().title() == "Blank"sv; });
    VERIFY(host.tab_count() == 3);
    auto* shortcut = host.findChild<QShortcut*>("epochVisualizerShortcut");
    VERIFY(shortcut);
    VERIFY(QMetaObject::invokeMethod(shortcut, "activated"));
    until("shortcut selects remaining audible tab"sv, [&] { return playing(host.view().view_id()) && source(host.view().view_id()) == second_id; });
    auto& private_window = app.new_window({ site.url("/empty"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    private_window.setAttribute(Qt::WA_DontShowOnScreen);
    private_window.show();
    EXPECT(handle_epoch_command(private_window.view(), "/viz pip"sv));
    EXPECT(handle_epoch_command(private_window.view(), "/viz"sv));
    EXPECT(!private_window.findChild<QWidget*>("epochMiniVisualizer"));
    EXPECT(!private_window.findChild<QShortcut*>("epochVisualizerShortcut"));
    EXPECT_EQ(private_window.tab_count(), 1);
    delete &private_window;
    EXPECT_EQ(pages, 2);
    dbgln("Floating visualizer: two real silent players, two music requests, handoff both ways, reuse, mute, replacement and navigation checked.");
}

}
