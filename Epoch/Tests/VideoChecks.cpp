/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Promise.h>
#include <LibGfx/ShareableBitmap.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPointer>

namespace Ladybird {

void check_videos(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto asset = [](QString color) {
        QFile file(qEnvironmentVariable("LADYBIRD_SOURCE_DIR") + "/Tests/LibWeb/Assets/" + color + "-with-second-in-gray-64x36.webm");
        VERIFY(file.open(QIODevice::ReadOnly));
        return file.readAll().toBase64();
    };
    auto blue = asset("blue");
    auto red = asset("red");
    size_t requests = 0;
    LocalPages site([&](StringView path) {
        ++requests;
        if (path == "/signal"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Signal</title><script>localStorage.setItem("test","disable")</script>)HTML");
        auto html = QByteArray(R"HTML(<!doctype html><meta charset=utf-8><title>Loading</title><link rel=icon href=data:,>
        <style>
        body{padding:42px;background:#fcf9f1;color:#1b3444;font:15px/1.5 system-ui}
        h1{font:42px Georgia;letter-spacing:-.03em}video{width:100%;border-radius:8px}main{display:grid;grid-template-columns:1fr 1fr;gap:14px}
        </style>
        <h1>Color studies</h1><main>
        <div><video id="blue" muted playsinline preload="auto" src="data:video/webm;base64,BLUE"></video>01 &nbsp; Deep blue</div>
        <div><video id="red" muted playsinline preload="auto" src="data:video/webm;base64,RED"></video>02 &nbsp; Signal red</div>
        <video id="blocked" disablepictureinpicture preload="auto" muted src="data:video/webm;base64,BLUE"></video>
        <video id="hidden" hidden preload="auto" muted src="data:video/webm;base64,RED"></video></main>
        <script>
        const clips=[...document.querySelectorAll('video')];
        const ready=setInterval(()=>{
            if(clips.some(v=>v.error)){document.title='Decoder error';clearInterval(ready);return}
            if(!clips.every(v=>v.readyState>=2))return;
            clearInterval(ready);
            document.title='Ready';
        },30);
        addEventListener('storage',()=>{
            clips[0].disablePictureInPicture=true;
            document.title='Changed '+(navigator.userActivation?.isActive?'activated':'idle');
        });
        for(const v of clips){
            v.addEventListener('enterpictureinpicture',e=>document.title=v.id+' '+(e.isTrusted?'entered':'untrusted')+' '+(navigator.userActivation?.isActive?'activated':'idle'));
            v.addEventListener('leavepictureinpicture',e=>document.title=v.id+' exited');
        }
        </script>)HTML");
        html.replace("BLUE", blue);
        html.replace("RED", red);
        return ByteString(html.constData(), html.size());
    });

    auto& window = app.new_window({ site.url("/video"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    window.resize(980, 740);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    app.set_active_window(window);
    auto& view = window.view();
    auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    auto until = [&](auto condition) {
        QTimer wake;
        wake.start(40);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(7500);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        if (!condition()) {
            dbgln("Video wait ended on {} loading={} visible={}", view.title(), view.is_loading(), view.isVisible());
            for (auto* message : view.findChildren<QLabel*>())
                dbgln("Video notice: {}", ak_string_from_qstring(message->text()));
        }
        VERIFY(condition());
    };
    auto floating = []() -> WebContentView* {
        for (auto* panel : QApplication::topLevelWidgets()) {
            if (panel->isVisible() && panel->windowTitle() == "Picture-in-Picture")
                return panel->findChild<WebContentView*>();
        }
        return nullptr;
    };
    auto open = [&](int count) {
        EXPECT(handle_epoch_command(view, "/pip"sv));
        until([&] { return view.findChild<QMenu*>("epochVideoMenu") != nullptr; });
        auto* menu = view.findChild<QMenu*>("epochVideoMenu");
        settle(70);
        VERIFY(menu && menu->isVisible() && menu->actions().size() == 1 + count);
        return menu;
    };
    auto choose = [&](QMenu* menu, int index) {
        QPointer<QMenu> guard(menu);
        menu->setActiveAction(menu->actions().at(index + 1));
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(menu, &key);
        settle(110);
        EXPECT(!guard || !guard->isVisible());
    };

    until([&] { return view.title() == "Ready"sv && !view.is_loading(); });
    settle(220);
    dbgln("Video: four real decoded clips including disabled and hidden elements");
    auto expect_rejection = [&](WebContentView& source, String command) {
        Optional<bool> rejected;
        source.request_epoch_page_tool(move(command))->when_resolved([&](auto const&) { rejected = false; })
            .when_rejected([&](Error const&) { rejected = true; });
        until([&] { return rejected.has_value(); });
        EXPECT(*rejected);
    };
    expect_rejection(view, "pip:{\"id\":1}"_string);
    auto* menu = open(2);
    EXPECT(!floating());
    EXPECT(menu->actions().at(1)->text().contains("64 × 36"));
    EXPECT(menu->actions().at(2)->text().contains("Video 2"));
    EXPECT(menu->actions().at(1)->text().contains("left", Qt::CaseInsensitive));
    EXPECT(menu->actions().at(2)->text().contains("right", Qt::CaseInsensitive));
    if (!path.isEmpty())
        EXPECT(menu->grab().save(path + "/video-menu.png"));
    menu->close();
    settle(120);
    EXPECT(!floating());
    save_test_window(window, "video-source");
    // Make a selected video ineligible while the user is still choosing.
    // The test page changes in response to a background same-origin tab.
    menu = open(2);
    window.new_tab_from_url(site.url("/signal"sv), Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    until([&] { return view.title() == "Changed idle"sv; });
    choose(menu, 0);
    until([&] {
        for (auto* notice : view.findChildren<QLabel*>()) {
            if (notice->text().startsWith("The video changed"))
                return true;
        }
        return false;
    });
    EXPECT(!floating());
    dbgln("Video: stale choice refused. Select the only remaining clip by keyboard.");
    menu = open(1);
    choose(menu, 0);
    until([&] { return view.title() == "red entered idle"sv && floating(); });
    EXPECT_EQ(requests, 2u);
    QPointer<WebContentView> pip(floating());
    bool red_seen = false;
    for (int attempt = 0; attempt < 30 && !red_seen; ++attempt) {
        settle(65);
        bool done = false;
        VERIFY(pip);
        pip->take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> frame) {
            if (auto* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr) {
                auto pixel = bitmap->get_pixel(bitmap->width() / 4, bitmap->height() / 4);
                red_seen = pixel.red() > 160 && pixel.blue() < 90;
                if (red_seen) {
                    dbgln("Video: selected red clip in the native {}x{} player, pixel={}", bitmap->width(), bitmap->height(), pixel);
                    if (!path.isEmpty()) {
                        QImage image(bitmap->scanline_u8(0), bitmap->width(), bitmap->height(), bitmap->pitch(), QImage::Format_RGB32);
                        EXPECT(image.save(path + "/video-pip.png"));
                    }
                }
            }
            done = true;
        });
        until([&] { return done; });
    }
    EXPECT(red_seen);
    menu = open(1);
    EXPECT(menu->actions().at(1)->text().contains("Return to tab"));
    choose(menu, 0);
    until([&] { return view.title() == "red exited"sv && !floating(); });
    EXPECT_EQ(requests, 2u);
    dbgln("Video: entered and exited with trusted events and no media re-fetch");
    auto& other = app.new_window({ site.url("/video"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    other.setAttribute(Qt::WA_DontShowOnScreen);
    other.show();
    app.set_active_window(other);
    until([&] { return other.view().title() == "Ready"sv && !other.view().is_loading(); });
    EXPECT(handle_epoch_command(other.view(), "/pip"sv));
    expect_rejection(other.view(), "videos"_string);
    EXPECT(!other.view().findChild<QMenu*>("epochVideoMenu") && !floating());
    delete &other;
    delete &window;
    settle(100);
}

}
