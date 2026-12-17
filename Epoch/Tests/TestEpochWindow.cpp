/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Compare.h>
#include <Epoch/Epoch.h>
#include <Epoch/EpochPage.h>
#include <Epoch/FrameTheme.h>
#include <Epoch/Spaces.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabGroups.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibMain/Main.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/MuteState.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/ContextMenuRequest.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QBoxLayout>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <unistd.h>
#include "TabSleepChecks.h"
#include "OutlineChecks.h"
#include "TrailChecks.h"
#include "RecallChecks.h"
#include "ToolPaletteChecks.h"
#include "LooksChecks.h"
#include "AskBarChecks.h"
#include "SessionLayoutChecks.h"
#include "RestartChecks.h"
#include "QuickFindChecks.h"
#include "PlayerChecks.h"
#include "InspectorChecks.h"
#include "TabActionChecks.h"

#include "WindowChecks.h"
#include "AdditionalChecks.h"

TEST_CASE(offscreen_qt_tab_captures_the_page_via_the_hub_and_opens_chat_beside_it)
{
    if (qEnvironmentVariableIsSet("EPOCH_PLAYER_TEST"))
        return Ladybird::check_player();
    if (qEnvironmentVariableIsSet("EPOCH_AGENT_TEST"))
        return Ladybird::check_chat_agent();
    if (qEnvironmentVariableIsSet("EPOCH_BOARD_TEST"))
        return Ladybird::check_chat_board();
    if (qEnvironmentVariableIsSet("EPOCH_RESTYLE_TEST"))
        return Ladybird::check_restyle();
    if (qEnvironmentVariableIsSet("EPOCH_AI_MARKED_TEST"))
        return Ladybird::check_ai_marked();
    if (qEnvironmentVariableIsSet("EPOCH_PASSWORDS_TEST"))
        return Ladybird::check_passwords();
#if defined(AK_OS_MACOS)
    if (qEnvironmentVariableIsSet("EPOCH_VOICE_TEST"))
        return Ladybird::check_voice();
#endif
    if (qEnvironmentVariableIsSet("EPOCH_RESTART_PHASE"))
        return Ladybird::check_clean_restart();
    if (qEnvironmentVariableIsSet("EPOCH_TEMPORARY_PHASE"))
        return Ladybird::check_temporary_browsing();
    if (qEnvironmentVariableIsSet("EPOCH_PROFILES_PHASE"))
        return Ladybird::check_named_profiles();
    alarm(75);
    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    for (auto key : { "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR" })
        qputenv(key, scratch.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestEpochWindow";
    char profile[] = "--temporary-profile";
    char test_mode[] = "--test-mode";
    bool test_actions = qEnvironmentVariableIsSet("EPOCH_ACTIONS_TEST");
    char* argv[] = { name, test_actions ? test_mode : profile, nullptr };
    StringView strings[] = { "TestEpochWindow"sv, test_actions ? "--test-mode"sv : "--temporary-profile"sv };
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    dbgln("Initializing the offscreen Qt application");
    auto app = TRY_OR_FAIL(Ladybird::Application::create({ .argc = 2, .argv = argv, .strings = strings }));
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    VERIFY(app->profile_is_temporary());
    EXPECT(Epoch::answer("profiles:list"sv)->as_object().get_bool("ok"sv) == false);
    VERIFY(!app->exit_status_if_done().has_value());
#if defined(AK_OS_MACOS) || defined(AK_OS_LINUX)
    if (qEnvironmentVariableIsSet("EPOCH_LOCAL_TOOL_TEST")) {
        Ladybird::check_local_tool(*app);
        alarm(0);
        return;
    }
#endif
    if (qEnvironmentVariableIsSet("EPOCH_RECENT_TEST")) {
        Ladybird::check_recent_tabs(*app);
        alarm(0);
        return;
    }
#ifdef AK_OS_MACOS
    if (qEnvironmentVariableIsSet("EPOCH_LENS_TEST")) {
        Ladybird::check_text_lens(*app);
        alarm(0);
        return;
    }
#endif
    if (qEnvironmentVariableIsSet("EPOCH_SELECTION_TEST")) {
        Ladybird::check_tab_selection(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_PEEK_TEST")) {
        Ladybird::check_link_preview(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_PERFORMANCE_TEST")) {
        if (qEnvironmentVariableIsSet("EPOCH_PERFORMANCE_TIMED"))
            alarm(170);
        Ladybird::check_performance(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_HIGHLIGHTS_TEST")) {
        Ladybird::check_source_highlights(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_HOME_TEST")) {
        Ladybird::check_home_arrivals(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_CHAT_DOCK_TEST")) {
        Ladybird::check_expanding_chat(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_NOTES_DOCK_TEST")) {
        Ladybird::check_notes_dock(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_FOCUS_TEST")) {
        Ladybird::check_focus(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_BROWSER_CARDS_TEST")) {
        Ladybird::check_browser_cards(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_UNDO_TEST")) {
        Ladybird::check_closed_tabs(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_SNOOZE_TEST")) {
        Ladybird::check_snooze(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_FILES_TEST")) {
        Ladybird::check_files(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_WATCH_TEST")) {
        Ladybird::check_watches(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_GHOST_TEST")) {
        Ladybird::check_ghosts(*app);
        alarm(0);
        return;
    }
#if defined(AK_OS_MACOS)
    if (qEnvironmentVariableIsSet("EPOCH_PAPER_TEST")) {
        Ladybird::check_paper(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_LOGIN_TEST")) {
        Ladybird::check_logins(*app);
        alarm(0);
        return;
    }
#endif
    if (qEnvironmentVariableIsSet("EPOCH_VIDEO_TEST")) {
        Ladybird::check_videos(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_PRESENT_TEST")) {
        Ladybird::check_presentations(*app);
        alarm(0);
        return;
    }
    if (qEnvironmentVariableIsSet("EPOCH_TILE_TEST")) {
        Ladybird::check_tiles(*app);
        alarm(0);
        return;
    }
    if (test_actions) {
        Ladybird::check_window_actions(*app);
        alarm(0);
        return;
    }

    Vector<NonnullOwnPtr<Core::TCPSocket>> sockets;
    size_t space_loads = 0;
    auto server = TRY_OR_FAIL(Core::TCPServer::try_create());
    TRY_OR_FAIL(server->listen({ 127, 0, 0, 1 }, 0));
    server->on_ready_to_accept = [&] {
        auto socket = MUST(server->accept());
        auto* client = socket.ptr();
        client->on_ready_to_read = [client, &space_loads, request = ByteBuffer {}]() mutable {
            u8 buffer[8192];
            auto part = MUST(client->read_some(buffer));
            if (part.is_empty()) {
                client->close();
                return;
            }
            request.append(part);
            if (!StringView { request.bytes() }.contains("\r\n\r\n"sv))
                return;
            if (StringView { request.bytes() }.starts_with("GET /space/"sv))
                ++space_loads;
            auto html = StringView { request.bytes() }.starts_with("GET /shore?edit "sv)
                ? R"html(<!doctype html><link rel=icon href='data:,'><title>Test shoreline</title><input autofocus oninput="document.title='Edited form'">)html"sv
                : "<!doctype html><link rel=icon href='data:,'><title>Test shoreline</title><article><h1>Small seas</h1><p>Each tide leaves a different pattern of shells and seaweed on the shore.</p><input value=secret></article>"sv;
            if (StringView { request.bytes() }.starts_with("GET /shore?recall "sv)) {
                html = R"html(<!doctype html><link rel=icon href="data:,"><title>Where the kelp grows</title>
                    <article><h1>A coastal field guide</h1>
                    <p>A kelp forest creates a changing canopy near the water surface. The sheltered shore below is home to anemones, sea stars and the occasional seal.</p>
                    <p>Look out for the smaller species that shelter in the holdfast. A magnifying glass helps to see them in shallow water.</p></article>
                    <input value="secretdraft"><p hidden>hiddenplant</p>)html"sv;
            }
            if (StringView { request.bytes() }.starts_with("GET /shore?outline "sv)) {
                html = R"html(<!doctype html><link rel=icon href="data:,"><title>The coastal path</title>
                    <style>h1,h2,h3 {height:1120px}</style>
                    <h1>The coastal path</h1><h2>Meeting the tide</h2><h2>Rock &amp; sand</h2>
                    <h3>A living shoreline</h3><h2>Where to go next</h2><h2 hidden>Secret</h2>)html"sv;
            }
            if (StringView { request.bytes() }.starts_with("GET /shore?place="sv)) {
                html = R"html(<!doctype html><link rel=icon href="data:,"><title>Field notes</title><script>
                    document.title = {guide:'A field guide to the coast',kelp:'The kelp forest',reef:'Life along the reef',
                    cliffs:'Walking the cliffs',pools:'A tide pool calendar',shelter:'The sheltered cove'}[location.search.slice(7)];
                </script><body>Field notes</body>)html"sv;
            }
            auto response = ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", html.length(), html);
            MUST(client->write_until_depleted(response.bytes()));
            client->close();
        };
        sockets.append(move(socket));
    };
    auto url = URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/shore", server->local_port().value()))).value();
    dbgln("Creating a hidden browser window");
    auto& window = app->new_window({ url }, {}, Ladybird::BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, Ladybird::ShowWindow::No);
    auto& tab = *window.current_tab();
    auto* layout = tab.layout();
    auto& source = tab.view();
    tab.resize(1240, 800);
    source.resize(1240, 800);
    Ladybird::HubConnection::the().async_ui_did_start();
    auto& loop = Core::EventLoop::current();
    loop.spin_until([&] { return source.title() == "Test shoreline"sv && !source.is_loading(); });
    EXPECT(!tab.isVisible());

    dbgln("Inspecting the renderer response");
    bool completed = false;
    auto result = source.request_epoch_article();
    result->when_resolved([&](String const& capture) {
        EXPECT(capture.contains("seaweed"sv));
        EXPECT(!capture.contains("secret"sv));
        completed = true;
    }).when_rejected([&](auto const&) {
        FAIL("Article request rejected");
        completed = true;
    });
    loop.spin_until([&] { return completed; });
    dbgln("Capture inbox: duplicate link, native selection and editable menu");
    EXPECT(Ladybird::handle_epoch_command(source, "/capture"sv));
    EXPECT(Ladybird::handle_epoch_command(source, "/capture"sv));
    EXPECT_EQ(window.tab_count(), 1);
    auto captures = Epoch::answer("dashboard:inboxRead"sv);
    VERIFY(captures.has_value() && captures->as_object().get_u32("total"sv) == 1u);
    auto link = captures->as_object().get_object("current"sv).value();
    EXPECT_EQ(link.get_string("kind"sv).value(), "link"sv);
    EXPECT_EQ(link.get_string("url"sv).value(), url.serialize());
    EXPECT(link.get_string("text"sv).value().is_empty());
    WebView::ContextMenuRequest request;
    request.selected_text = "The seaweed in a rock pool"_string;
    QMenu menu;
    Ladybird::add_epoch_page_actions(menu, source, request);
    bool triggered = false;
    for (auto* action : menu.actions()) {
        if (action->text().contains("selection to inbox")) {
            triggered = true;
            action->trigger();
        }
    }
    VERIFY(triggered);
    auto selected = Epoch::answer("dashboard:inboxRead"sv);
    VERIFY(selected.has_value() && selected->as_object().get_u32("total"sv) == 2u);
    EXPECT_EQ(selected->as_object().get_object("current"sv)->get_string("text"sv).value(), request.selected_text.value());
    request.is_editable = true;
    QMenu editable;
    Ladybird::add_epoch_page_actions(editable, source, request);
    EXPECT(editable.isEmpty());
    dbgln("Saving through the address bar");
    EXPECT(Ladybird::handle_epoch_command(source, "/reading save"sv));
    loop.spin_until([] {
        auto list = Epoch::answer("reading:list"sv);
        return list.has_value() && list->as_object().get_integer<u64>("total"sv).value_or(0) == 1;
    });
    auto state = Epoch::answer("chat:enable"sv, MUST(JsonValue::from_string(R"({"enabled":true})"sv)));
    VERIFY(state.has_value() && state->as_object().get_bool("enabled"sv).value_or(false));
    dbgln("Opening chat in the same tab");
    EXPECT(Ladybird::handle_epoch_command(source, "/panel"sv));
    QPointer<QWidget> dock;
    loop.spin_until([&] {
        dock = tab.findChild<QWidget*>(QStringLiteral("EpochChatDock"));
        return !dock.isNull();
    });
    auto* panel = dock->findChild<Ladybird::WebContentView*>();
    VERIFY(panel);
    loop.spin_until([&] { return panel->url() == URL::URL::about("chat"sv) && !panel->is_loading(); });
    // The address is cleaned as soon as the document consumes a handoff.
    // Record the transient address when delivered, before that can happen.
    String hash;
    auto old_url_change = AK::move(panel->on_url_change);
    panel->on_url_change = [&, previous = AK::move(old_url_change)](auto const& url) {
        if (url.fragment().has_value())
            hash = MUST(String::from_utf8(*url.fragment()));
        previous(url);
    };
    EXPECT(Ladybird::handle_epoch_command(source, "/ask Which plants are visible?"sv));
    loop.spin_until([&] { return hash.bytes_as_string_view().starts_with("context="sv); });
    EXPECT_EQ(panel->url().scheme(), "about"sv);
    EXPECT_EQ(source.url(), url);
    EXPECT(!panel->url().serialize().contains("plants"sv));
    EXPECT(!hash.contains("plants"sv));
    JsonObject inspect;
    inspect.set("id"sv, MUST(String::from_utf8(hash.bytes_as_string_view().substring_view(8))));
    auto attachment = Epoch::answer("chat:inspect"sv, inspect);
    VERIFY(attachment.has_value());
    EXPECT(attachment->serialized().contains("seaweed"sv));
    EXPECT(attachment->serialized().contains("Which plants are visible?"sv));
    EXPECT(!attachment->serialized().contains("secret"sv));
    auto original_id = hash;
    EXPECT(Ladybird::handle_epoch_command(source, "/tldr"sv));
    loop.spin_until([&] { return hash.bytes_as_string_view().ends_with("&summary=1"sv); });
    EXPECT(!hash.bytes_as_string_view().starts_with(original_id));
    loop.spin_until([&] { return panel->url() == URL::URL::about("chat"sv); });
    EXPECT_EQ(layout->count(), 2);
    EXPECT(Ladybird::handle_epoch_command(source, "/panel"sv));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT(dock.isNull());
    EXPECT(!tab.isVisible());
    EXPECT(Ladybird::handle_epoch_command(source, "/pin"sv));
    EXPECT(tab.is_pinned());
    EXPECT(Ladybird::handle_epoch_command(source, "/unpin"sv));
    EXPECT(!tab.is_pinned());
    EXPECT(Ladybird::handle_epoch_command(source, "/mute"sv));
    loop.spin_until([&] { return source.page_mute_state() == Web::HTML::MuteState::Muted; });
    EXPECT(Ladybird::handle_epoch_command(source, "/unmute"sv));
    loop.spin_until([&] { return source.page_mute_state() == Web::HTML::MuteState::Unmuted; });

    dbgln("Restoring a space with 48 pages");
    JsonArray tabs;
    JsonArray keep;
    for (u64 i = 0; i < 48; ++i) {
        JsonObject page;
        page.set("url"sv, MUST(String::formatted("http://127.0.0.1:{}/space/{}", server->local_port().value(), i)));
        page.set("title"sv, MUST(String::formatted("Shoreline {}", i)));
        page.set("pinned"sv, i < 2);
        tabs.must_append(move(page));
        keep.must_append(i);
    }
    JsonObject input;
    input.set("tabs"sv, move(tabs));
    auto preview = Epoch::answer("spaces:preview"sv, move(input));
    VERIFY(preview.has_value());
    JsonObject fields;
    fields.set("draft"sv, preview->as_object().get_string("draft"sv).value());
    fields.set("name"sv, "Coast"_string);
    fields.set("color"sv, "moss"_string);
    fields.set("focus"sv, 13);
    fields.set("keep"sv, move(keep));
    auto result_space = Epoch::answer("spaces:save"sv, move(fields));
    VERIFY(result_space.has_value());
    auto const& space = result_space->as_object().get_object("space"sv).value();
    QElapsedTimer timer;
    timer.start();
    auto* workspace = Ladybird::open_epoch_space(space, Ladybird::ShowWindow::No);
    VERIFY(workspace);
    auto elapsed = timer.elapsed();
    EXPECT_EQ(workspace->tab_count(), 48);
    EXPECT_EQ(workspace->pinned_tab_count(), 2);
    EXPECT(workspace->tab_at(10)->title() == QStringLiteral("Shoreline 10"));
    EXPECT_EQ(workspace->tab_index(workspace->current_tab()), 13);
    auto loaded_count = [&] {
        int n = 0;
        workspace->for_each_tab([&](auto&) { ++n; });
        return n;
    };
    EXPECT_EQ(loaded_count(), 1);
    loop.spin_until([&] { return workspace->view().title() == "Test shoreline"sv && !workspace->view().is_loading(); });
    EXPECT(workspace->view().url().serialize().ends_with_bytes("/space/13"sv));
    EXPECT_EQ(Ladybird::epoch_window_tabs(*workspace).get_array("tabs"sv)->size(), 48u);
    EXPECT_EQ(Ladybird::open_epoch_space(space, Ladybird::ShowWindow::No), workspace);
    bool idle = false;
    QTimer::singleShot(250, [&] { idle = true; });
    loop.spin_until([&] { return idle; });
    dbgln("48 tabs restored in {} ms, {} loaded, HTTP request count {}", elapsed, loaded_count(), space_loads);
    EXPECT_EQ(loaded_count(), 1);
    EXPECT_EQ(space_loads, 1u);
    EXPECT_EQ(window.tab_count(), 1);
    EXPECT_EQ(source.url(), url);
    EXPECT(Ladybird::handle_epoch_command(workspace->view(), "/previous tab"sv));
    loop.spin_until([&] { return workspace->view().title() == "Test shoreline"sv && !workspace->view().is_loading(); });
    EXPECT_EQ(loaded_count(), 2);
    EXPECT_EQ(space_loads, 2u);
    EXPECT_EQ(workspace->tab_index(workspace->current_tab()), 12);
    EXPECT(Ladybird::handle_epoch_command(workspace->view(), "/next tab"sv));
    EXPECT_EQ(workspace->tab_index(workspace->current_tab()), 13);
    EXPECT(!workspace->isVisible());
    dbgln("Splitting two real tabs without warming any of their neighbours");
    auto* a = workspace->tab_at(13);
    auto* b = workspace->tab_at(12);
    auto* stack = qobject_cast<QStackedWidget*>(a->parentWidget());
    VERIFY(stack);
    stack->resize(1208, 700);
    EXPECT(Ladybird::handle_epoch_command(workspace->view(), "/split"sv));
    auto* divider = stack->findChild<QWidget*>("epochSplitGrip");
    auto* left = stack->findChild<QPushButton*>("epochSplitLeft");
    auto* right = stack->findChild<QPushButton*>("epochSplitRight");
    VERIFY(divider && left && right);
    EXPECT(!a->isHidden() && !b->isHidden());
    EXPECT_EQ(loaded_count(), 2);
    EXPECT_EQ(space_loads, 2u);
    EXPECT(a->geometry().right() < b->geometry().left());
    EXPECT(left->isChecked() && !right->isChecked());
    EXPECT(left->text().startsWith("http://127.0.0.1:"));
    EXPECT(!left->text().contains("shoreline"));
    right->click();
    EXPECT_EQ(workspace->current_tab(), b);
    EXPECT_EQ(&workspace->view(), &b->view());
    EXPECT(right->isChecked() && !left->isChecked());
    EXPECT(Ladybird::handle_epoch_command(workspace->view(), "/other"sv));
    EXPECT_EQ(workspace->current_tab(), a);
    auto old_width = a->width();
    QKeyEvent resize(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QApplication::sendEvent(divider, &resize);
    EXPECT(a->width() > old_width);
    auto new_width = a->width();
    EXPECT(Ladybird::handle_epoch_command(workspace->view(), "/swap"sv));
    EXPECT(b->geometry().right() < a->geometry().left());
    EXPECT_EQ(a->width(), new_width);
    EXPECT(!left->isChecked() && right->isChecked());
    stack->resize(500, 700);
    Ladybird::refresh_epoch_split(*a);
    EXPECT(divider->isHidden() && b->isHidden());
    EXPECT_EQ(a->width(), stack->width());
    stack->resize(1208, 700);
    Ladybird::refresh_epoch_split(*a);
    EXPECT(!divider->isHidden() && !b->isHidden());
    EXPECT_EQ(a->width(), new_width);
    EXPECT_EQ(loaded_count(), 2);
    EXPECT(!Ladybird::epoch_split_action(*a, "join"sv, &tab).isEmpty());
    EXPECT_EQ(window.tab_count(), 1);
    EXPECT_EQ(workspace->current_tab(), a);
    auto group = [](Ladybird::BrowserWindow& host, StringView op, StringView fields) {
        return Ladybird::epoch_group_action(host, op, MUST(JsonValue::from_string(fields)).as_object());
    };
    EXPECT(group(*workspace, "new"sv, R"({"selected":[0],"name":"Pinned"})"sv).isEmpty() == false);
    EXPECT(group(*workspace, "new"sv, R"({"selected":[13,14],"name":"Field","color":2})"sv).isEmpty());
    EXPECT(group(*workspace, "new"sv, R"({"selected":[2,3,4,5,6,7,8,9],"name":"Coast","color":0})"sv).isEmpty());
    EXPECT(group(*workspace, "fold"sv, R"({"group":0})"sv).isEmpty());
    EXPECT(!workspace->tab_widget().tab_bar()->isTabVisible(3));
    EXPECT_EQ(loaded_count(), 2);
    EXPECT_EQ(space_loads, 2u);
    auto snapshot = Ladybird::epoch_window_tabs(*workspace);
    auto saved_groups = snapshot.get_array("groups"sv);
    VERIFY(saved_groups.has_value() && saved_groups->size() == 2);
    EXPECT_EQ(saved_groups->at(1).as_object().get_array("slots"sv)->size(), 3u);
    EXPECT(saved_groups->at(0).as_object().get_bool("folded"sv).value_or(false));
    EXPECT_EQ(Ladybird::epoch_group_slots(window).size(), 0u);
    auto splits = snapshot.get_array("splits"sv);
    VERIFY(splits.has_value() && splits->size() == 1);
    EXPECT_EQ(splits->at(0).as_object().get_u64("left"sv).value(), 12u);
    EXPECT_EQ(splits->at(0).as_object().get_u64("right"sv).value(), 13u);
    EXPECT_EQ(Ladybird::epoch_split_slots(window).size(), 0u);
    // Record a real WebUI id from the Hub. Its owner must be verified even after
    // another tab or window gains focus, and when its document has gone away.
    dbgln("Checking WebUI ownership across tabs and windows");
    Optional<u64> page;
    app->web_ui_pages().register_page("epoch"_string, "Epoch Next"_string, [&](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<Ladybird::WebUIPage> {
        page = id;
        return make<Ladybird::EpochPage>(id, false, is_private);
    });
    auto& test_page = workspace->new_tab_from_url(URL::URL::about("epoch"sv), Web::HTML::ActivateTab::Yes, Ladybird::BrowserWindow::TabLocation::end());
    loop.spin_until([&] { return page.has_value() && !test_page.view().is_loading(); });
    EXPECT(a->isHidden() && b->isHidden() && divider->isHidden());
    EXPECT(!Ladybird::epoch_split_action(test_page, "join"sv, b).isEmpty());
    EXPECT_EQ(Ladybird::regular_window_for_epoch_page(*page), workspace);
    dbgln("Comparing the two loaded tabs out of 48 without waking the others");
    auto options = Ladybird::comparison_candidates(*workspace);
    EXPECT_EQ(options.get_array("tabs"sv)->size(), 2u);
    EXPECT_EQ(options.get_u64("omitted"sv).value(), 46u);
    options.set("owner"sv, *page);
    auto choices = Epoch::answer("compare:list"sv, move(options));
    VERIFY(choices.has_value());
    JsonArray chosen;
    for (auto const& entry : choices->as_object().get_array("entries"sv).value().values())
        chosen.must_append(entry.as_object().get_string("id"sv).value());
    JsonObject picks;
    picks.set("keep"sv, move(chosen));
    picks.set("owner"sv, *page);
    picks.set("pick"sv, choices->as_object().get_string("pick"sv).value());
    picks.set("topic"sv, "seaweed"_string);
    auto response = Epoch::answer("compare:begin"sv, move(picks));
    for (int i = 0; i < 2; ++i) {
        VERIFY(response.has_value());
        auto next = response->as_object().get_object("next"sv).value();
        auto* selected = Ladybird::comparison_tab(*workspace, next);
        VERIFY(selected && (selected == a || selected == b));
        auto modified = next;
        modified.set("url"sv, "http://127.0.0.1/wrong"_string);
        EXPECT(!Ladybird::comparison_tab(*workspace, modified));
        Optional<String> contents;
        selected->view().request_epoch_article()->when_resolved([&](String const& capture) {
            contents = capture;
        }).when_rejected([&](auto const&) { contents = String {}; });
        loop.spin_until([&] { return contents.has_value(); });
        VERIFY(Ladybird::comparison_tab(*workspace, next) == selected);
        next.set("owner"sv, *page);
        next.set("capture"sv, contents.release_value());
        response = Epoch::answer("compare:step"sv, move(next));
    }
    VERIFY(response.has_value());
    EXPECT_EQ(response->as_object().get_array("sources"sv)->size(), 2u);
    EXPECT(response->serialized().contains("seaweed"sv));
    EXPECT(!response->serialized().contains("secret"sv));
    EXPECT_EQ(space_loads, 2u);
    EXPECT_EQ(loaded_count(), 3); // Two sources and the WebUI document.
    JsonObject close;
    close.set("owner"sv, *page);
    (void)Epoch::answer("compare:close"sv, move(close));
    workspace->activate_tab(13);
    EXPECT(!a->isHidden() && !b->isHidden() && !divider->isHidden());
    EXPECT(b->geometry().right() < a->geometry().left());
    EXPECT(!Ladybird::regular_window_for_epoch_page(*page));
    workspace->activate_tab(48);
    EXPECT_EQ(Ladybird::regular_window_for_epoch_page(*page), workspace);
    app->set_active_window(window);
    EXPECT(!Ladybird::regular_window_for_epoch_page(*page));
    EXPECT(Ladybird::handle_epoch_command(source, "/spaces"sv));
    loop.spin_until([&] { return window.view().title() == "Coast · Spaces"sv && !window.view().is_loading(); });
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/spaces"sv));
    EXPECT_EQ(window.tab_count(), 2);
    EXPECT_EQ(source.url(), url);
    dbgln("Unpairing and closing a partner");
    workspace->activate_tab(13);
    EXPECT(Ladybird::handle_epoch_command(workspace->view(), "/unsplit"sv));
    EXPECT(divider->isHidden() && b->isHidden());
    EXPECT_EQ(a->width(), stack->width());
    EXPECT(Ladybird::epoch_split_action(*a, "join"sv, b).isEmpty());
    EXPECT(!a->isHidden() && !b->isHidden() && !divider->isHidden());
    EXPECT(workspace->definitely_close_tab(workspace->tab_index(b)));
    EXPECT_EQ(workspace->current_tab(), a);
    EXPECT(divider->isHidden());
    EXPECT_EQ(a->width(), stack->width());
    delete workspace;

    dbgln("Restoring a saved split with deferred neighbours");
    auto saved = Epoch::answer("spaces:preview"sv, move(snapshot));
    VERIFY(saved.has_value() && saved->as_object().get_bool("ok"sv).value_or(false));
    auto restored = space;
    restored.set("revision"sv, "restored-pair"_string);
    restored.set("pages"sv, saved->as_object().get_object("pages"sv).value());
    auto* paired = Ladybird::open_epoch_space(restored, Ladybird::ShowWindow::No);
    VERIFY(paired && paired->tab_count() == 48);
    auto* paired_stack = qobject_cast<QStackedWidget*>(paired->current_tab()->parentWidget());
    VERIFY(paired_stack);
    paired_stack->resize(1208, 700);
    Ladybird::refresh_epoch_split(*paired->current_tab());
    auto* peer = paired->tab_at(12);
    loop.spin_until([&] { return paired->view().title() == "Test shoreline"sv && !paired->view().is_loading(); });
    Ladybird::refresh_epoch_split(*paired->current_tab());
    EXPECT_EQ(Ladybird::epoch_split_slots(*paired).size(), 1u);
    EXPECT_EQ(paired->tab_index(paired->current_tab()), 13);
    VERIFY(peer->is_loaded());
    loop.spin_until([&] { return peer->view().title() == "Test shoreline"sv && !peer->view().is_loading(); });
    int warm = 0;
    paired->for_each_tab([&](auto&) { ++warm; });
    EXPECT_EQ(warm, 2);
    EXPECT_EQ(space_loads, 4u);
    EXPECT_EQ(paired->current_tab()->width(), new_width);
    EXPECT(peer->geometry().right() < paired->current_tab()->geometry().left());
    EXPECT_EQ(Ladybird::epoch_split_slots(*paired).size(), 1u);
    dbgln("Testing split focus and geometry on the offscreen Qt platform");
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    paired->setAttribute(Qt::WA_DontShowOnScreen);
    paired->resize(1270, 780);
    paired->show();
    bool settled = false;
    QTimer::singleShot(600, [&] { settled = true; });
    loop.spin_until([&] { return settled; });
    auto* original = paired->current_tab();
    auto* strip = paired->tab_widget().tab_bar();
    EXPECT_EQ(Ladybird::epoch_group_slots(*paired).size(), 2u);
    EXPECT(paired->tab_at(12)->property("epochGroupLabel").toString() == QStringLiteral("Field"));
    EXPECT(paired->tab_at(2)->property("epochGroupLabel").toString() == QStringLiteral("Coast · 8"));
    EXPECT(strip->isTabVisible(2) && !strip->isTabVisible(3) && strip->isTabVisible(10));
    EXPECT(strip->tabRect(3).isEmpty());
    EXPECT(strip->tabRect(10).left() == strip->tabRect(2).right() + 1);
    dbgln("Group badge extents {}, {}, visible first {}, active {}, width {}", paired->tab_at(2)->property("epochBadgeEnd").toInt(), paired->tab_at(12)->property("epochBadgeEnd").toInt(), strip->tabRect(2).left(), strip->tabRect(13).left(), strip->width());
    EXPECT(strip->tabRect(2).width() >= Epoch::FrameMetrics::TAB_MIN_WIDTH);
    EXPECT(strip->tabRect(strip->currentIndex()).width() >= Epoch::FrameMetrics::TAB_MIN_WIDTH);
    EXPECT(strip->tabRect(1).width() < strip->tabRect(2).width());
    EXPECT(strip->tabRect(47).right() > strip->width());
    EXPECT(peer->isVisible() && original->isVisible());
    EXPECT(peer->geometry().right() < original->geometry().left());
    auto* grip = paired_stack->findChild<QWidget*>("epochSplitGrip");
    VERIFY(grip && grip->isVisible());
    EXPECT_EQ(peer->width() + grip->width() + original->width(), paired_stack->width());
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(paired->grab(QRect(0, 0, paired->width(), paired_stack->mapTo(paired, QPoint(0, 0)).y() + 30)).save(path + "/split-toolbar.png"));
    auto badge_width = paired->tab_at(2)->property("epochBadgeEnd").toInt();
    EXPECT(badge_width > 0);
    QPointF badge(strip->tabRect(2).left() - strip->tabRect(0).left() + 16, strip->height() / 2);
    QMouseEvent group_down(QEvent::MouseButtonPress, badge, badge, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent group_up(QEvent::MouseButtonRelease, badge, badge, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(strip, &group_down);
    QApplication::sendEvent(strip, &group_up);
    EXPECT_EQ(paired->current_tab(), original);
    EXPECT(strip->isTabVisible(3));
    EXPECT(group(*paired, "fold"sv, R"({"group":0})"sv).isEmpty());
    paired->tab_widget().set_vertical_tabs_enabled(true);
    paired->tab_widget().set_vertical_tabs_expanded(true);
    settled = false;
    QTimer::singleShot(400, [&] { settled = true; });
    loop.spin_until([&] { return settled; });
    EXPECT(strip->tab_layout() == Ladybird::TabLayout::VerticalExpanded);
    EXPECT(!strip->isTabVisible(3));
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(strip->grab().save(path + "/group-column.png"));
    strip->setTabToolTip(3, "Hidden member");
    strip->setTabToolTip(10, "Following tab");
    bool found_next = false;
    for (int y = 0; y < strip->height(); ++y) {
        if (auto tip = strip->tooltip_at({ 55, y }); tip.has_value()) {
            EXPECT(tip->text != "Hidden member");
            if (tip->text == "Following tab")
                found_next = true;
        }
    }
    EXPECT(found_next);
    paired->tab_widget().set_vertical_tabs_enabled(false);
    EXPECT_EQ(paired->current_tab(), original);
    EXPECT(Ladybird::handle_epoch_command(paired->view(), "/expand groups"sv));
    EXPECT(strip->isTabVisible(3));
    EXPECT(group(*paired, "fold"sv, R"({"group":1})"sv).isEmpty());
    EXPECT(!strip->isTabVisible(12) && strip->isTabVisible(13) && !strip->isTabVisible(14));
    EXPECT_EQ(paired->current_tab(), original);
    EXPECT(peer->isVisible() && original->isVisible());
    paired->activate_tab(12);
    EXPECT(strip->isTabVisible(12) && strip->isTabVisible(13) && strip->isTabVisible(14));
    paired->activate_tab(13);
    EXPECT_EQ(space_loads, 4u);
    QPointF click(8, 8);
    QMouseEvent down(QEvent::MouseButtonPress, click, click, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, click, click, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&peer->view(), &down);
    QApplication::sendEvent(&peer->view(), &up);
    EXPECT_EQ(paired->current_tab(), peer);
    EXPECT_EQ(&paired->view(), &peer->view());
    EXPECT(peer->isVisible() && original->isVisible());
    paired->move_tab(paired->tab_index(peer), 8);
    EXPECT_EQ(paired->tab_index(peer), 8);
    EXPECT_EQ(paired->current_tab(), peer);
    EXPECT_EQ(Ladybird::epoch_split_slots(*paired)[0].as_object().get_u64("left"sv).value(), 8u);
    EXPECT(peer->geometry().right() < original->geometry().left());
    paired->resize(1000, 720);
    EXPECT_EQ(peer->width() + grip->width() + original->width(), paired_stack->width());
    EXPECT_EQ(peer->height(), original->height());
    dbgln("Testing site grouping and ungrouping without waking sleeping pages");
    EXPECT(Ladybird::handle_epoch_command(paired->view(), "/organize"sv));
    auto all_groups = Ladybird::epoch_group_slots(*paired);
    VERIFY(all_groups.size() == 3);
    EXPECT_EQ(paired->pinned_tab_count(), 2);
    EXPECT_EQ(paired->current_tab(), peer);
    auto* hidden = paired->tab_at(3);
    VERIFY(!hidden->is_loaded());
    paired->pin_tab(*hidden);
    QCoreApplication::processEvents();
    EXPECT(hidden->is_pinned());
    EXPECT(!hidden->property("epochGrouped").toBool());
    EXPECT_EQ(paired->pinned_tab_count(), 3);
    EXPECT_EQ(space_loads, 4u);
    EXPECT(group(*paired, "edit"sv, R"({"group":0,"name":"Wildlife","color":4})"sv).isEmpty());
    EXPECT(Ladybird::epoch_group_slots(*paired)[0].as_object().get_string("name"sv) == "Wildlife"sv);
    EXPECT(group(*paired, "ungroup"sv, R"({"group":0})"sv).isEmpty());
    EXPECT_EQ(Ladybird::epoch_group_slots(*paired).size(), 2u);
    EXPECT_EQ(paired->tab_count(), 48);
    EXPECT_EQ(space_loads, 4u);
    paired->hide();
    delete paired;
    Ladybird::check_tab_sleep(*app, url);
    Ladybird::check_tab_trail(*app, url);
    Ladybird::check_page_outline(*app, url);
    Ladybird::check_recall(*app, url);
    Ladybird::check_tools(*app, url);
    Ladybird::check_looks(*app, url);
    Ladybird::check_ask_bar(*app, url);
    Ladybird::check_session_layout(*app, window, url);
    Ladybird::check_quick_find(*app, url);
    Ladybird::check_inspector(*app, window);
    app->set_active_window(window);
    auto previous_count = window.tab_count();
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/viz"sv));
    loop.spin_until([&] { return window.view().title() == "Music visualizer"sv && !window.view().is_loading(); });
    EXPECT_EQ(window.tab_count(), previous_count + 1);
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/visualizer"sv));
    EXPECT_EQ(window.tab_count(), previous_count + 1);
    EXPECT_EQ(source.url(), url);
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/rehearse Look for low tide times"sv));
    loop.spin_until([&] { return window.view().title() == "Research"sv && !window.view().is_loading(); });
    auto address = window.view().url().serialize();
    EXPECT(address.bytes_as_string_view().starts_with("about:research#draft="sv));
    EXPECT(!address.contains("tide"sv));
    EXPECT_EQ(window.tab_count(), previous_count + 2);
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/do"sv));
    EXPECT_EQ(window.tab_count(), previous_count + 2);
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/routines"sv));
    loop.spin_until([&] { return window.view().title() == "Research"sv && !window.view().is_loading(); });
    EXPECT_EQ(window.view().url().serialize(), "about:research?view=routines"sv);
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/schedules"sv));
    EXPECT_EQ(window.tab_count(), previous_count + 3);
    EXPECT_EQ(source.url(), url);
    dbgln("Opening the inbox and creating a note in a separate tab");
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/inbox"sv));
    QTimer inbox_timer;
    inbox_timer.setSingleShot(true);
    inbox_timer.start(8000);
    loop.spin_until([&] { return window.view().title() == "Capture inbox · Dashboard"sv || !inbox_timer.isActive(); });
    EXPECT_EQ(window.view().title(), "Capture inbox · Dashboard"sv);
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/inbox"sv));
    EXPECT_EQ(window.tab_count(), previous_count + 4);
    EXPECT(Ladybird::handle_epoch_command(window.view(), "/new doc"sv));
    inbox_timer.start(8000);
    loop.spin_until([&] { return (window.view().url().serialize().starts_with_bytes("about:notes?id="sv) && !window.view().is_loading()) || !inbox_timer.isActive(); });
    EXPECT(window.view().url().serialize().starts_with_bytes("about:notes?id="sv));
    EXPECT_EQ(window.tab_count(), previous_count + 5);
    delete &window;
    alarm(0);
}
