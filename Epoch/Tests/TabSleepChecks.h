/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/TabSleep.h>
#include <Epoch/TabVolume.h>
#include <QDialog>
#include <QKeyEvent>
#include <QListWidget>
#include <QSlider>

namespace Ladybird {

static void check_tab_sleep(Application& app, URL::URL const& url)
{
    dbgln("Reviewing duplicate tabs on the offscreen Qt platform");
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto& host = app.new_window({ url }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.resize(1180, 740);
    host.show();
    app.set_active_window(host);
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool settled = false;
        QTimer::singleShot(ms, [&] { settled = true; });
        loop.spin_until([&] { return settled; });
    };
    auto loaded = [&] {
        loop.spin_until([&] { return host.view().title() == "Test shoreline"sv && !host.view().is_loading(); });
        settle(110);
    };
    loaded();
    auto* oldest = host.current_tab();
    VERIFY(oldest && oldest->is_loaded());
    EXPECT(handle_epoch_command(host.view(), "/volume 30%"sv));
    EXPECT_EQ(epoch_tab_volume(*oldest), 30);
    EXPECT(handle_epoch_command(host.view(), "/volume 101"sv));
    auto* volume = oldest->findChild<QDialog*>("epochVolumeDialog");
    VERIFY(volume);
    auto* slider = volume->findChild<QSlider*>("epochVolumeSlider");
    VERIFY(slider);
    EXPECT_EQ(slider->value(), 30);
    slider->setValue(0);
    EXPECT_EQ(epoch_tab_volume(*oldest), 0);
    slider->setValue(100);
    EXPECT(!oldest->property("epochVolume").isValid());
    slider->setValue(37);
    settle(80);
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(volume->grab().save(path + "/tab-volume.png"));
    volume->accept();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_EQ(epoch_tab_volume(*oldest), 37);
    auto add = [&](StringView suffix) {
        auto address = URL::Parser::basic_parse(MUST(String::formatted("{}{}", url.serialize(), suffix))).value();
        host.new_tab_from_url(address, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
        loaded();
        return host.current_tab();
    };
    auto* separate = add("?section=kelp"sv);
    auto* other = add(""sv);
    auto* current = add(""sv);
    VERIFY(other && current && separate);
    EXPECT_EQ(epoch_tab_volume(*other), 100);
    EXPECT_EQ(epoch_tab_volume(*current), 100);
    auto review = epoch_sleep_review(host, true);
    dbgln("Duplicate review: {} loaded, {} eligible, session registered: {}", review.loaded, review.choices.size(), oldest->session_tab_id().has_value());
    EXPECT_EQ(review.loaded, 4);
    EXPECT_EQ(review.asleep, 0);
    VERIFY(review.choices.size() == 2);
    EXPECT_EQ(review.choices[0].view_id, oldest->view().view_id());
    EXPECT_EQ(review.choices[1].view_id, other->view().view_id());
    EXPECT_EQ(epoch_sleep_review(host, false).choices.size(), 3u);
    auto stale = review.choices;
    stale.take_last();
    auto other_section = separate->url();
    auto navigate = [&](URL::URL const& address) {
        oldest->view().load_from_user_input(address);
        loop.spin_until([&] { return oldest->url() == address && !oldest->view().is_loading(); });
        settle(120);
    };
    navigate(other_section);
    // The target is still a valid duplicate, but now of the other address.
    EXPECT_EQ(epoch_sleep_review(host, true).choices.size(), 2u);
    EXPECT_EQ(request_epoch_sleep(host, stale, true), 0u);
    navigate(url);
    host.pin_tab(*other);
    EXPECT_EQ(epoch_sleep_review(host, true).choices.size(), 1u);
    host.unpin_tab(*other);
    host.move_tab(host.tab_index(oldest), 0);
    EXPECT_EQ(host.current_tab(), current);
    JsonObject fields;
    fields.set("selected"sv, MUST(JsonValue::from_string("[0]"sv)));
    fields.set("name"sv, "Tide"_string);
    EXPECT(epoch_group_action(host, "new"sv, move(fields)).isEmpty());
    EXPECT(handle_epoch_command(host.view(), "/sleep"sv));
    auto* review_dialog = host.findChild<QDialog*>("epochSleepDialog");
    VERIFY(review_dialog);
    settle(220);
    auto* list = review_dialog->findChild<QListWidget*>("epochSleepChoices");
    auto* approve = review_dialog->findChild<QPushButton*>("epochConfirmSleep");
    auto* all = review_dialog->findChild<QPushButton*>("epochToggleSleep");
    VERIFY(list && approve && all && list->count() == 3);
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(review_dialog->grab().save(path + "/tab-sleep.png"));
    all->click();
    EXPECT(!approve->isEnabled());
    all->click();
    EXPECT(approve->isEnabled());
    review_dialog->reject();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT(oldest->is_loaded() && separate->is_loaded() && other->is_loaded());
    EXPECT(handle_epoch_command(host.view(), "/duplicates"sv));
    auto* dialog = host.findChild<QDialog*>("epochSleepDialog");
    VERIFY(dialog);
    auto* rows = dialog->findChild<QListWidget*>("epochSleepChoices");
    VERIFY(rows && rows->count() == 2);
    rows->item(1)->setCheckState(Qt::Unchecked);
    auto* apply = dialog->findChild<QPushButton*>("epochConfirmSleep");
    VERIFY(apply);
    auto prior_view = oldest->view().view_id();
    auto before = host.tab_count();
    apply->click();
    auto timed_out = false;
    QTimer limit;
    limit.setSingleShot(true);
    QObject::connect(&limit, &QTimer::timeout, &limit, [&] { timed_out = true; });
    limit.start(4500);
    loop.spin_until([&] { return timed_out || !host.tab_at(0)->is_loaded(); });
    limit.stop();
    VERIFY(!timed_out);
    settle(60);
    EXPECT_EQ(host.tab_count(), before);
    EXPECT_EQ(host.current_tab(), current);
    EXPECT(other->is_loaded() && separate->is_loaded() && current->is_loaded());
    EXPECT_EQ(host.tab_at(0)->url(), url);
    EXPECT(host.tab_at(0)->property("epochGroupLabel").toString() == QStringLiteral("Tide"));
    EXPECT_EQ(epoch_sleep_review(host, false).asleep, 1);
    EXPECT_EQ(epoch_tab_volume(*host.tab_at(0)), 37);
    host.activate_tab(0);
    loaded();
    EXPECT_EQ(host.view().url(), url);
    EXPECT(host.view().view_id() != prior_view);
    EXPECT_EQ(epoch_tab_volume(*host.current_tab()), 37);
    EXPECT(handle_epoch_command(host.view(), "/volume 100"sv));
    EXPECT(!host.current_tab()->property("epochVolume").isValid());
    EXPECT_EQ(host.tab_count(), before);
    EXPECT_EQ(epoch_sleep_review(host, false).asleep, 0);
    dbgln("Restored a selected duplicate in its original group with no tab closes");
    auto* form = add("?edit"sv);
    VERIFY(form);
    auto form_id = form->view().view_id();
    form->view().setFocus();
    QMouseEvent down(QEvent::MouseButtonPress, { 22, 18 }, { 22, 18 }, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, { 22, 18 }, { 22, 18 }, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&form->view(), &down);
    QApplication::sendEvent(&form->view(), &up);
    settle(80);
    QKeyEvent key_down(QEvent::KeyPress, Qt::Key_G, Qt::NoModifier, "g");
    QKeyEvent key_up(QEvent::KeyRelease, Qt::Key_G, Qt::NoModifier, "g");
    QApplication::sendEvent(&form->view(), &key_down);
    QApplication::sendEvent(&form->view(), &key_up);
    settle(220);
    EXPECT_EQ(form->view().title(), "Edited form"sv);
    host.activate_tab(0);
    settle(100);
    auto edited = epoch_sleep_review(host, false);
    EXPECT_EQ(edited.choices.size(), 3u);
    for (auto const& item : edited.choices)
        EXPECT(item.view_id != form_id);
    EXPECT(form->is_loaded());
    dbgln("Protected a background form after typing in the renderer");
    host.hide();
    delete &host;
}

}
