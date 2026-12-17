/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/ClosedTabs.h>
#include <Epoch/CloseReview.h>
#include "WindowWait.h"

namespace Ladybird {

static void archive_for_restart(BrowserWindow& window, auto url)
{
    // One closed item must retain more than the native 25-entry limit.
    VERIFY(window.tab_count() == 16);
    for (int i = 17; i < 47; ++i)
        window.create_deferred_tab(url(i), BrowserWindow::TabLocation::end());
    auto groups = epoch_group_slots(window);
    groups.must_append(MUST(JsonValue::from_string(R"({"slots":[20,21,22],"folded":true,"color":1,"name":"Sea caves"})"sv)));
    restore_epoch_groups(window,groups);
    JsonArray pages;
    for (int i = 0; i < window.tab_count(); ++i) {
        JsonObject page;
        page.set("url"sv,window.tab_at(i)->url().serialize());
        pages.must_append(move(page));
    }
    restore_epoch_splits(window,MUST(JsonValue::from_string(R"([{"left":17,"right":16,"ratio":390}])"sv)).as_array(),pages);
    VERIFY(epoch_split_slots(window).size()==2);
    VERIFY(epoch_group_slots(window).size()==2);
    QList<bool> picks(46,false);
    for(int i=16;i<46;++i) picks[i]=true;
    close_epoch_selection(window,picks);
    VERIFY(window.tab_count()==16);
    auto top=EpochClosedTabs::preview(window.session(),{});
    VERIFY(top.has_value() && top->tabs.size()==30);
    EXPECT_EQ(top->tabs.first().url,url(17));
    EXPECT_EQ(top->tabs.last().url,url(46));
    EXPECT_EQ(epoch_split_slots(window).size(),1u);
    EXPECT_EQ(epoch_group_slots(window).size(),1u);
    dbgln("One close archived 30 deferred tabs before restart");
}

static void reopen_after_restart(BrowserWindow& window, auto url)
{
    using namespace WindowTest;
    auto units=window.session().recently_closed_units(1);
    VERIFY(units.size()==1 && units[0].tab_count==30 && !units[0].was_window);
    QElapsedTimer timer;
    timer.start();
    EXPECT(handle_epoch_command(window.view(),"/reopen"sv));
    auto duration = timer.elapsed();
    VERIFY(window.tab_count()==47);
    until("reopened split"sv,[&]{return window.tab_at(16)->is_loaded() && window.tab_at(17)->is_loaded()
        && window.tab_at(16)->view().title()=="Field notes 17"sv && window.tab_at(17)->view().title()=="Field notes 18"sv;});
    settle(220);
    EXPECT(window.tab_at(16)==window.current_tab());
    EXPECT(!EpochClosedTabs::preview(window.session(),{}).has_value());
    EXPECT_EQ(epoch_group_slots(window).size(),2u);
    EXPECT_EQ(epoch_split_slots(window).size(),2u);
    EXPECT(!window.tab_widget().tab_bar()->isTabVisible(21));
    for (int i=0;i<47;++i) {
        auto expected=i==46 ? 16 : i<16 ? i : i+1;
        EXPECT_EQ(window.tab_at(i)->url(),url(expected));
        EXPECT_EQ(window.tab_at(i)->is_loaded(),i==4||i==5||i==16||i==17);
    }
    dbgln("After restart reassembled 30 closed tabs in {} ms. Only 2 visible panes loaded.",duration);
    window.activate_tab(4);
    settle(80);
}

}
