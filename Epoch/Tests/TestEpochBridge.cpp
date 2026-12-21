/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../../Tests/LibWebView/HeadlessTest.h"
#include <AK/HashMap.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/Utf16String.h>
#include <Epoch/Epoch.h>
#include <Epoch/Tour.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/URL.h>
#include <LibWebView/Application.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebUI.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>
#include <sys/stat.h>

static JsonObject read_json_object(StringView path)
{
    auto file = MUST(Core::File::open(path, Core::File::OpenMode::Read));
    auto bytes = MUST(file->read_until_eof());
    auto parsed = MUST(JsonValue::from_string(bytes));
    VERIFY(parsed.is_object());
    return parsed.as_object();
}

static String wait_for_title_prefix(Utf16String& title, StringView prefix)
{
    Core::EventLoop::current().spin_until([&] {
        return title.utf16_view().starts_with(prefix);
    });
    return MUST(title.utf16_view().to_utf8());
}

TEST_CASE(epoch_bridge_handles_replies_unknown_methods_pushed_events_and_fresh_store_persistence)
{
    Test::HeadlessTestEnvironment environment { "TestEpochBridge"sv };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));

    auto data_dir = WebView::Application::profile().paths().data;
    auto settings_path = LexicalPath::join(data_dir, "epoch-settings.json"sv).string();
    auto backup_path = LexicalPath::join(data_dir, "epoch-settings.json.bak.1"sv).string();

    auto expected_hello_value = Epoch::answer("hello"sv);
    VERIFY(expected_hello_value.has_value() && expected_hello_value->is_string());
    auto expected_hello = expected_hello_value->as_string();

    HashMap<u64, u64> sender_tokens;
    WebView::WebUI::add_application_page("epoch"_string, "Epoch Next"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = [&](u64 id, String const&, WebView::IsPrivate) {
            auto token = Epoch::register_page_sender([id](String const& name, JsonValue const& data) {
                if (auto* web_ui = WebView::ApplicationWebUI::find(id))
                    web_ui->send_to_page(name, data);
            });
            sender_tokens.set(id, token);
        },
        .on_message = [&](u64 id, String name, JsonValue data) {
            Epoch::PageMessageSender send = [id](String const& reply_name, JsonValue const& reply_data) {
                if (auto* web_ui = WebView::ApplicationWebUI::find(id))
                    web_ui->send_to_page(reply_name, reply_data);
            };
            // Use the real guide for startup and the generic test dispatcher
            // for the bridge calls that this fixture injects afterwards.
            if (data.is_object() && data.as_object().get_string("method"sv) == "bar:guide"sv)
                return Epoch::dispatch_reference_message(Epoch::Reference::Guide, name, data, false, send);
            Epoch::dispatch_page_message(name, data, send);
        },
        .on_close = [&](u64 id) {
            if (auto token = sender_tokens.take(id); token.has_value())
                Epoch::unregister_page_sender(*token);
        },
    });

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme_a = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto theme_b = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view_a = WebView::HeadlessWebView::create(move(theme_a), { 800, 600 });
    auto view_b = WebView::HeadlessWebView::create(move(theme_b), { 800, 600 });

    size_t loads_a = 0;
    size_t loads_b = 0;
    Utf16String title_a;
    Utf16String title_b;
    view_a->on_load_finish = [&](auto const&) { ++loads_a; };
    view_b->on_load_finish = [&](auto const&) { ++loads_b; };
    view_a->on_title_change = [&](Utf16String const& t) { title_a = t; };
    view_b->on_title_change = [&](Utf16String const& t) { title_b = t; };
    Core::EventLoop::current().spin_until([&] { return loads_a >= 1 && loads_b >= 1; });

    view_a->load_from_browser_ui(URL::URL::about("epoch"sv));
    view_b->load_from_browser_ui(URL::URL::about("epoch"sv));
    Core::EventLoop::current().spin_until([&] {
        return title_a == "Epoch Next field guide"sv
            && title_b == "Epoch Next field guide"sv
            && sender_tokens.size() == 2;
    });

    // 1. Known method reply + unknown method rejection (never hangs).
    view_a->run_javascript(R"(
        (async () => {
            const hello = await window.epoch.invoke("hello");
            let unknownError = "";
            try {
                await window.epoch.invoke("doesNotExist", { probe: 1 });
            } catch (err) {
                unknownError = err instanceof Error ? err.message : String(err);
            }
            document.title = "step1:" + JSON.stringify({ hello, unknownError });
        })();
    )"_string);
    auto step1 = wait_for_title_prefix(title_a, "step1:"sv);
    auto step1_json = MUST(JsonValue::from_string(step1.bytes_as_string_view().substring_view(6))).as_object();
    EXPECT_EQ(step1_json.get_string("hello"sv), expected_hello);
    EXPECT(step1_json.get_string("unknownError"sv).value_or(String {}).contains("Unknown method: doesNotExist"sv));

    // Dedicated pages and native-only actions are inaccessible on both bridge paths.
    for (auto method : { "inspect:saveText"sv, "inspect:read"sv, "inspect:type"sv, "inspect:page"sv, "highlights:add"sv, "highlights:remove"sv, "highlights:plan"sv, "highlights:site"sv, "highlights:page"sv, "highlights:since"sv, "snooze:add"sv, "snooze:remove"sv, "snooze:list"sv, "snooze:due"sv, "snooze:now"sv, "snooze:change"sv, "snooze:delivered"sv, "recent:order"sv, "recent:step"sv, "lab:submit"sv, "lab:poll"sv, "lab:shutdown"sv, "lab:import"sv, "lab:export"sv, "lab:list"sv, "dashboard:insights"sv, "profiles:bind"sv, "profiles:manage"sv, "profiles:startup"sv, "profiles:open"sv, "profiles:list"sv, "profiles:create"sv, "profiles:hide"sv, "dashboard:watchPreview"sv, "dashboard:watchCreate"sv, "dashboard:watchDue"sv, "dashboard:watchFinish"sv, "peek:describe"sv, "performance:read"sv, "performance:save"sv, "performance:probe"sv, "performance:sample"sv, "performance:tick"sv, "split:pick"sv, "split:selection"sv, "split:reorder"sv, "split:transfer"sv, "split:batch"sv, "inspect:pixel"sv, "inspect:region"sv, "inspect:tile"sv, "ghost:outside:start"sv, "ghost:outside:approve"sv, "ghost:outside:poll"sv, "ghost:shutdown"sv, "ghost:prepare"sv, "ghost:approve"sv, "ghost:complete"sv, "ghost:action"sv, "ghost:note"sv, "paper:preview"sv, "paper:note"sv, "paper:page"sv, "paper:reading"sv, "paper:drawing"sv, "paper:layout"sv, "captions:open"sv, "captions:select"sv, "captions:note"sv, "captions:tick"sv, "captions:history"sv, "captions:seek"sv, "video:list"sv, "video:choose"sv, "present:begin"sv, "present:show"sv, "present:notify"sv, "player:describe"sv, "player:action"sv, "player:order"sv, "spaces:switcher"sv, "spaces:landing"sv, "layout:save"sv, "layout:restore"sv, "tour:practice"sv, "looks:frame"sv, "looks:get"sv, "looks:apply"sv, "looks:install"sv, "recall:allowed"sv, "recall:submit"sv, "recall:poll"sv, "recall:draft"sv, "recall:shutdown"sv, "outline:mark"sv, "outline:menu"sv, "trail:list"sv, "trail:visit"sv, "trail:select"sv, "research:address"sv, "research:routines"sv, "research:saveRoutine"sv, "research:loadRoutine"sv, "research:editRoutine"sv, "research:due"sv, "research:run"sv, "research:finish"sv, "groups:sites"sv, "groups:new"sv, "sleep:plan"sv, "visualizer:list"sv, "visualizer:attach"sv, "visualizer:sample"sv, "visualizer:stage"sv, "visualizer:claim"sv, "visualizer:command"sv, "visualizer:discard"sv, "compare:list"sv, "compare:step"sv, "compare:chat"sv, "dashboard:get"sv, "dashboard:capturePage"sv, "dashboard:inboxRead"sv, "dashboard:inboxAdd"sv, "dashboard:inboxNote"sv, "dashboard:inboxDelete"sv, "dashboard:inboxUndo"sv, "dashboard:addTask"sv, "reading:list"sv, "reading:capture"sv, "chat:state"sv, "chat:barMode"sv, "chat:setBarMode"sv, "chat:barDraft"sv, "chat:takeDraft"sv, "chat:send"sv, "chat:chooseFile"sv, "chat:chooseSources"sv, "chat:sourceStart"sv, "chat:sourceFind"sv, "chat:sourcePoll"sv, "chat:sourceRead"sv, "chat:sourceChoose"sv, "chat:sourceCancel"sv, "chat:file"sv, "chat:release"sv, "chat:memoryUnlock"sv, "chat:memoryList"sv, "chat:memoryUse"sv, "chat:memorySave"sv, "chat:keepBoard"sv, "chat:undoBoard"sv, "draw:draft"sv, "spaces:list"sv, "spaces:preview"sv, "spaces:collect"sv, "home:arrive"sv, "bar:guide"sv, "bar:commands"sv, "bar:lookup:request"sv, "bar:lookup:rank"sv, "bar:tools:run"sv, "bar:tools:star"sv, "bar:tools:list"sv, "split:plan"sv, "split:layout"sv, "passwords:list"sv, "passwords:reveal"sv, "passwords:delete"sv, "passwords:deleteNever"sv, "passwords:startOver"sv }) {
        JsonObject call;
        call.set("method"sv, MUST(String::from_utf8(method)));
        bool refused = false;
        Epoch::PageMessageSender reply = [&](String const&, JsonValue const& data) {
            refused = !data.as_object().get_bool("ok"sv).value_or(true);
        };
        EXPECT(!Epoch::dispatch_page_message(method, {}, reply));
        EXPECT(Epoch::dispatch_page_message("epoch:call"sv, move(call), reply));
        EXPECT(refused);
    }

    // 2. Subscribe both open pages to pushed events (via epoch.on and epoch.scoped), trigger from page A.
    view_a->run_javascript(R"(
        window.__eventsA = [];
        window.__offA = window.epoch.on("epoch:settings-changed", data => {
            window.__eventsA.push(data.home);
            document.title = "eventA:" + window.__eventsA.length + ":" + data.home;
        });
        document.title = "subA:ready";
    )"_string);
    view_b->run_javascript(R"(
        window.__eventsB = [];
        window.__offB = window.epoch.scoped("epoch").on("settings-changed", data => {
            window.__eventsB.push(data.home);
            document.title = "eventB:" + window.__eventsB.length + ":" + data.home;
        });
        document.title = "subB:ready";
    )"_string);
    (void)wait_for_title_prefix(title_a, "subA:ready"sv);
    (void)wait_for_title_prefix(title_b, "subB:ready"sv);

    view_a->run_javascript(R"(
        (async () => {
            const reply = await window.epoch.invoke("setEpochSettings", { home: "road", quiet_launch: false });
            window.__reply1 = reply;
            if (window.__eventsA.length >= 1)
                document.title = "step2:" + reply.home + ":" + reply.quiet_launch + ":" + window.__eventsA.join(",");
        })();
    )"_string);
    (void)wait_for_title_prefix(title_b, "eventB:1:road"sv);
    Core::EventLoop::current().spin_until([&] {
        return title_a.utf16_view().starts_with("step2:"sv) || title_a.utf16_view().starts_with("eventA:1:road"sv);
    });

    // Unsubscribe page B and write a second time so rolling backup is created and page B gets no 2nd event.
    view_b->run_javascript(R"(
        window.__offB();
        document.title = "unsubB:done";
    )"_string);
    (void)wait_for_title_prefix(title_b, "unsubB:done"sv);

    view_a->run_javascript(R"(
        (async () => {
            const reply = await window.epoch.invoke("setEpochSettings", { home: "lunar" });
            document.title = "step3:" + reply.home + ":" + window.__eventsA.join(",");
        })();
    )"_string);
    auto step3 = wait_for_title_prefix(title_a, "step3:"sv);
    EXPECT_EQ(step3, "step3:lunar:road,lunar"sv);

    view_b->run_javascript("document.title = 'countB:' + window.__eventsB.length;"_string);
    auto count_b = wait_for_title_prefix(title_b, "countB:"sv);
    EXPECT_EQ(count_b, "countB:1"sv);

    // 3. Verify owner-only permissions and rolling backup on disk, then reopen a fresh store.
    EXPECT(FileSystem::exists(settings_path));
    EXPECT(FileSystem::exists(backup_path));
    EXPECT_EQ(read_json_object(settings_path).get_string("home"sv), "lunar"sv);
    EXPECT_EQ(read_json_object(backup_path).get_string("home"sv), "road"sv);

    struct stat st {};
    EXPECT_EQ(stat(settings_path.characters(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0600);

    struct stat directory_stat {};
    VERIFY(stat(data_dir.characters(), &directory_stat) == 0);
    VERIFY(chmod(data_dir.characters(), 0500) == 0);
    view_a->run_javascript(R"(
        (async () => {
            const rejected = await window.epoch.invoke("setEpochSettings", { home: "road" })
                .then(() => false, () => true);
            const current = await window.epoch.invoke("loadEpochSettings");
            document.title = "failedSave:" + rejected + ":" + current.home;
        })();
    )"_string);
    auto failed_save = wait_for_title_prefix(title_a, "failedSave:"sv);
    VERIFY(chmod(data_dir.characters(), directory_stat.st_mode & 0777) == 0);
    EXPECT_EQ(failed_save, "failedSave:true:lunar"sv);
    EXPECT_EQ(read_json_object(settings_path).get_string("home"sv), "lunar"sv);
    EXPECT_EQ(read_json_object(backup_path).get_string("home"sv), "road"sv);
    EXPECT(!FileSystem::exists(LexicalPath::join(data_dir, "epoch-settings.json.bak.2"sv).string()));

    Epoch::init(data_dir);
    view_a->run_javascript(R"(
        (async () => {
            const loaded = await window.epoch.invoke("loadEpochSettings");
            document.title = "fresh:" + loaded.home + ":" + loaded.quiet_launch;
        })();
    )"_string);
    auto fresh = wait_for_title_prefix(title_a, "fresh:"sv);
    EXPECT_EQ(fresh, "fresh:lunar:false"sv);

    auto bridge_path = LexicalPath::join(WebView::s_ladybird_resource_root, "ladybird"sv, "about-pages"sv, "epoch-bridge.js"sv);
    auto bridge_file = TRY_OR_FAIL(Core::File::open(bridge_path.string(), Core::File::OpenMode::Read));
    auto bridge_bytes = TRY_OR_FAIL(bridge_file->read_until_eof());
    auto bridge_source = TRY_OR_FAIL(String::from_utf8(bridge_bytes));
    view_a->run_javascript(MUST(String::formatted("{}\n{}\n{}", R"(
        (() => {
            const page = window.document;
            const document = new EventTarget();
            const globalThis = {};
    )"sv, bridge_source, R"(
            const first = globalThis.epoch.invoke("throws").then(() => "resolved", error => error.message);
            const next = globalThis.epoch.invoke("works");
            globalThis.ladybird = { sendMessage(name, payload) {
                if (payload.method === "throws") throw new Error("send failed");
                document.dispatchEvent(new CustomEvent("WebUIMessage", { detail: {
                    name: "epoch:reply", data: { id: payload.id, ok: true, result: "received" },
                }}));
            }};
            document.dispatchEvent(new Event("WebUILoaded"));
            const immediate = globalThis.epoch.invoke("throws").then(() => "resolved", error => error.message);
            Promise.all([first, next, immediate]).then(results => {
                page.title = "queue:" + results.join(":");
            });
        })();
    )"sv)));
    EXPECT_EQ(wait_for_title_prefix(title_a, "queue:"sv), "queue:send failed:received:send failed"sv);

    for (auto const& [_, token] : sender_tokens)
        Epoch::unregister_page_sender(token);
    sender_tokens.clear();
    WebView::ApplicationWebUI::set_callbacks({});
}
