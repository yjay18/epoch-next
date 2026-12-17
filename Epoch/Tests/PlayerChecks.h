/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "LocalPages.h"
#include "FloatingChecks.h"
#include "CaptionChecks.h"
#include "WindowShot.h"
#include <Epoch/Player.h>
#include <Epoch/TabVolume.h>
#include <QAbstractButton>
#include <QDialog>
#include <QLabel>
#include <QSlider>

namespace Ladybird {

static void check_player()
{
    alarm(60);
    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    for (auto key : { "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR" })
        qputenv(key, scratch.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestEpochWindow";
    char flag[] = "--test-mode";
    char* argv[] = { name, flag, nullptr };
    StringView strings[] = { "TestEpochWindow"sv, "--test-mode"sv };
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    auto app = MUST(Application::create({ .argc = 2, .argv = argv, .strings = strings }));
    VERIFY(QGuiApplication::platformName() == "offscreen" && app->profile_is_temporary());
    VERIFY(!Application::settings().background_networking_enabled());
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto until = [&](StringView what, auto condition) {
        dbgln("Player check: {}", what);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(8000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        VERIFY(condition());
    };
    int pages = 0;
    LocalPages site([&](StringView path) {
        if (!path.is_one_of("/first"sv, "/second"sv))
            return ByteString("<!doctype html><link rel=icon href=data:,><title>Blank</title>");
        ++pages;
        return ByteString(R"HTML(<!doctype html><meta charset=utf-8><link rel=icon href=data:,>
        <style>
          body{margin:0;background:#f4efe6;color:#312e2b}
          button{position:fixed;inset:0;background:transparent;color:inherit;border:none;font:38px Georgia}
          small{display:block;font:14px system-ui;color:#7a6350;padding-top:20px;letter-spacing:2px}
        </style>
        <button id="start"></button><script>
            const a = location.pathname === "/first", marker = a ? " A" : " B";
            const samples = 8000 * 58;
            const wav = new ArrayBuffer(44 + samples * 2);
            const data = new DataView(wav);
            const word = (offset, text) => { for (let i=0; i<text.length; i++) data.setUint8(offset+i, text.charCodeAt(i)); };
            word(0,"RIFF"); data.setUint32(4,wav.byteLength-8,true); word(8,"WAVEfmt ");
            data.setUint32(16,16,true); data.setUint16(20,1,true); data.setUint16(22,1,true);
            data.setUint32(24,8000,true); data.setUint32(28,16000,true);
            data.setUint16(32,2,true); data.setUint16(34,16,true);
            word(36,"data"); data.setUint32(40,samples*2,true);
            for (let i=0;i<samples;i++) data.setInt16(44+2*i,Math.round(5800*Math.sin(i*Math.PI/(a?10:14))),true);
            const player = new Audio(URL.createObjectURL(new Blob([wav],{type:"audio/wav"})));
            document.body.append(player);
            const start = document.querySelector("button");
            function track(title) {
                navigator.mediaSession.metadata = new MediaMetadata({title,artist:"Quiet Harbour"});
                start.textContent = title;
                const line = document.createElement('small');
                line.textContent = 'QUIET HARBOUR';
                start.append(line);
            }
            track(a ? "Coastal light" : "Estuary");
            navigator.mediaSession.setActionHandler("nexttrack", () => {track("Turning tide");document.title="Next"+marker;});
            start.onclick = () => player.play();
            player.onplaying = () => document.title = "Playing"+marker;
            player.onpause = () => document.title = "Paused"+marker;
            player.onseeked = () => {if(player.paused)document.title = "Sought"+marker;};
            if (location.hash === "#captions") {
                const english=player.addTextTrack("captions","English","en");
                const irish=player.addTextTrack("subtitles","Gaeilge","ga");
                const metadata=player.addTextTrack("metadata","Internal","en");
                const extra=player.addTextTrack("captions","Off","xx");
                english.mode="showing"; irish.mode="hidden";
                metadata.mode="hidden"; extra.mode="disabled";
                english.addCue(new VTTCue(0, 1.65, "<v Narrator>Morning at the water’s edge."));
                english.addCue(new VTTCue(1.65, 12, "<v Narrator>The tide is <i>turning</i> &amp; the harbour is still."));
                english.addCue(new VTTCue(12, 31, "Meet me by the <b>old pier</b>."));
                english.addCue(new VTTCue(12, 16, "[Gulls calling]"));
                irish.addCue(new VTTCue(0,31,"Tá an fharraige ciúin."));
                metadata.addCue(new VTTCue(0,58,"Private metadata"));
                extra.addCue(new VTTCue(0,58,"Inactive track"));
                start.onclick=event=>{
                    if(event.clientX < 140) return player.play();
                    if(event.clientX < 300) { player.pause(); player.currentTime=14; return; }
                    if(event.clientX < 520) { player.pause(); player.currentTime=3.1; return; }
                    if(event.clientX < 730) { english.mode="disabled"; return; }
                    if(event.clientX < 900) {
                        document.title = english.mode==="showing" && irish.mode==="hidden" && extra.mode==="disabled" ? "Site modes unchanged" : "Changed";
                        return;
                    }
                    player.src=URL.createObjectURL(new Blob([wav],{type:"audio/wav"}));
                    player.load();
                };
            }
            document.title = "Ready"+marker;
        </script>)HTML");
    });
    auto caption_test = qEnvironmentVariableIsSet("EPOCH_CAPTIONS_TEST");
    auto& host = app->new_window({ site.url(caption_test ? "/first#captions"sv : "/first"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1200, 770);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    app->set_active_window(host);
    HubConnection::the().async_ui_did_start();
    bool confirmed = false;
    HubConnection::the().query_epoch_player({}, [&](JsonValue data) {
        VERIFY(data.is_object() && data.as_object().get_bool("silent"sv).value_or(false));
        confirmed = true;
    });
    until("Hub has a discard-only audio device"sv, [&] { return confirmed; });
    auto press = [&](QWidget& widget, QPointF point) {
        widget.setFocus();
        QMouseEvent down(QEvent::MouseButtonPress, point, point, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, point, point, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&widget, &down);
        QApplication::sendEvent(&widget, &up);
    };
    auto start = [&](Tab& tab, StringView ready, StringView playing) {
        until(ready, [&] { return tab.view().title() == ready && !tab.view().is_loading(); });
        settle(120);
        press(tab.view(), { 40., 42. });
        until(playing, [&] { return tab.view().title() == playing && tab.view().tab_indicator_visible(WebView::TabIndicator::PlayingAudio); });
    };
    auto button = [](QWidget& parent, QString const& id) {
        auto* result = parent.findChild<QAbstractButton*>(id);
        VERIFY(result);
        return result;
    };
    auto title = [](QWidget& parent) {
        auto* label = parent.findChild<QLabel*>("epochPlayerTitle");
        VERIFY(label);
        return label->accessibleName();
    };
    auto& first = *host.current_tab();
    start(first, "Ready A"sv, "Playing A"sv);
    if (caption_test) {
        check_captions(*app, host, site, pages);
        delete &host;
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_VIZ_PIN_TEST")) {
        check_floating_visualizer(*app, host, site, pages);
        delete &host;
        alarm(0);
        return;
    }
    VERIFY(handle_epoch_command(host.view(), "/player"sv));
    QPointer<QDialog> dialog = host.findChild<QDialog*>("epochFloatingPlayer");
    VERIFY(dialog && dialog->isVisible());
    auto* toggle = button(*dialog, "epochPlayerToggle");
    auto* seek = dialog->findChild<QSlider*>("epochPlayerPosition");
    auto* volume = dialog->findChild<QSlider*>("epochPlayerVolume");
    auto* choose = button(*dialog, "epochPlayerChoose");
    VERIFY(seek && volume);
    until("live track, name, timer and default play actions"sv, [&] {
        return title(*dialog) == "Coastal light" && toggle->isEnabled() && toggle->accessibleName() == "Pause" && seek->isEnabled() && seek->value() > 0;
    });
    EXPECT(!choose->isEnabled());
    EXPECT(!button(*dialog, "epochPlayerPrevious")->isEnabled());
    EXPECT_EQ(seek->maximum(), 58000);
    EXPECT_EQ(dialog->width(), 360);
    EXPECT(handle_epoch_command(host.view(), "/now playing"sv));
    EXPECT_EQ(host.findChildren<QDialog*>("epochFloatingPlayer").size(), 1);
    auto& second = host.new_tab_from_url(site.url("/second"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    start(second, "Ready B"sv, "Playing B"sv);
    until("two independent tabs, no automatic retargeting"sv, [&] { return choose->isEnabled() && title(*dialog) == "Coastal light"; });
    EXPECT_EQ(host.current_tab(), &second);
    volume->setValue(43);
    EXPECT_EQ(epoch_tab_volume(first), 43);
    EXPECT_EQ(epoch_tab_volume(second), 100);
    auto* mute = button(*dialog, "epochPlayerMute");
    mute->click();
    until("mute just A"sv, [&] { return first.view().page_mute_state() == Web::HTML::MuteState::Muted && mute->accessibleName().startsWith("Unmute"); });
    EXPECT_EQ(second.view().page_mute_state(), Web::HTML::MuteState::Unmuted);
    mute->click();
    until("unmute A"sv, [&] { return first.view().page_mute_state() == Web::HTML::MuteState::Unmuted && mute->accessibleName().startsWith("Mute"); });
    toggle->click();
    until("pause the background tab without pausing the foreground"sv, [&] {
        return first.view().title() == "Paused A"sv && toggle->isEnabled() && toggle->accessibleName() == "Play";
    });
    EXPECT_EQ(second.view().title(), "Playing B"sv);
    press(*seek, { seek->width() * .5, seek->height() * .5 });
    until("seek A to 29 seconds while paused"sv, [&] {
        return first.view().title() == "Sought A"sv && seek->isEnabled() && seek->value() > 28000 && seek->value() < 30000;
    });
    EXPECT_EQ(toggle->accessibleName(), QStringLiteral("Play"));
    button(*dialog, "epochPlayerBack")->click();
    until("skip back ten seconds"sv, [&] { return seek->isEnabled() && seek->value() > 18000 && seek->value() < 20000; });
    toggle->click();
    until("resume the same tab"sv, [&] { return first.view().title() == "Playing A"sv && toggle->accessibleName() == "Pause"; });
    auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    settle(120);
    if (!path.isEmpty())
        EXPECT(dialog->grab().save(path + "/player.png"));
    choose->click();
    settle(80);
    auto* menu = dialog->findChild<QMenu*>("epochPlayerSources");
    VERIFY(menu && menu->isVisible());
    VERIFY(menu->actions().size() == 2);
    if (!path.isEmpty())
        EXPECT(menu->grab().save(path + "/player-sources.png"));
    auto* estuary = menu->actions().first()->text().startsWith("Estuary") ? menu->actions().first() : menu->actions().last();
    VERIFY(estuary->text().startsWith("Estuary"));
    estuary->trigger();
    menu->close();
    EXPECT(!toggle->isEnabled());
    until("select B, including its volume"sv, [&] { return title(*dialog) == "Estuary" && volume->value() == 100; });
    auto* next = button(*dialog, "epochPlayerNext");
    VERIFY(next->isEnabled());
    next->click();
    until("page-provided next track handler"sv, [&] { return title(*dialog) == "Turning tide" && second.view().title() == "Next B"sv; });
    host.activate_tab(0);
    button(*dialog, "epochPlayerVisit")->click();
    EXPECT_EQ(host.current_tab(), &second);
    dialog->close();
    settle(90);
    EXPECT(!dialog);
    host.tab_widget().set_vertical_tabs_enabled(true);
    host.tab_widget().set_vertical_tabs_expanded(true);
    auto* panel = host.findChild<QWidget*>("epochSidebarPlayer");
    VERIFY(panel);
    until("a compact live player in the expanded sidebar"sv, [&] { return panel->isVisible() && title(*panel) == "Turning tide"; });
    settle(250);
    save_test_window(host, "player-sidebar");
    button(*panel, "epochPlayerExpand")->click();
    dialog = host.findChild<QDialog*>("epochFloatingPlayer");
    VERIFY(dialog);
    until("expand the selected sidebar source"sv, [&] { return title(*dialog) == "Turning tide"; });
    host.tab_widget().set_vertical_tabs_expanded(false);
    // The full column keeps its layout until the collapse animation ends.
    until("the collapsed rail releases its player"sv, [&] { return !panel->isVisible(); });
    host.tab_widget().set_vertical_tabs_enabled(false);
    VERIFY(host.definitely_close_tab(host.tab_index(&second)));
    until("closing B disarms the old player, without pausing A"sv, [&] { return title(*dialog) == "Source unavailable"; });
    EXPECT(!button(*dialog, "epochPlayerToggle")->isEnabled());
    EXPECT(button(*dialog, "epochPlayerChoose")->isEnabled());
    EXPECT_EQ(first.view().title(), "Playing A"sv);
    EXPECT_EQ(pages, 2);
    auto& private_window = app->new_window({ site.url("/empty"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    private_window.setAttribute(Qt::WA_DontShowOnScreen);
    private_window.show();
    EXPECT(handle_epoch_command(private_window.view(), "/player"sv));
    private_window.tab_widget().set_vertical_tabs_enabled(true);
    private_window.tab_widget().set_vertical_tabs_expanded(true);
    EXPECT(!private_window.findChild<QDialog*>("epochFloatingPlayer"));
    EXPECT(!private_window.findChild<QWidget*>("epochSidebarPlayer"));
    delete &private_window;
    delete &host;
    alarm(0);
}

}
