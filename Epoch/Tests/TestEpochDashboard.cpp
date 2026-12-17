/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <AK/JsonArray.h>
#include <Epoch/DashboardBridge.h>
#include <LibCore/Timer.h>
#include <LibWebCommon/HTML/VisibilityState.h>

using namespace Epoch::TestPage;

TEST_CASE(dashboards_track_live_libraries_and_preserve_uncommitted_layout_edits)
{
    bool clock_boundary = Core::Environment::get("EPOCH_CLOCK_BOUNDARY"sv).has_value();
    Test::HeadlessTestEnvironment environment { "TestEpochDashboard"sv, clock_boundary ? 190u : 85u };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Epoch::DashboardBridge> session;
    bool is_private = false;
    bool activated = false;
    int clock_reads = 0;
    int browser_reads = 0;
    int browser_opens = 0;
    bool miss_tabs = false;
    WebView::WebUI::add_application_page("dashboard"_string, "Dashboard"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (data.is_object() && data.as_object().get_string("method"sv) == "dashboard:clockRead"sv)
                ++clock_reads;
            if (!session) {
                session = make<Epoch::DashboardBridge>(is_private, [&] { return activated; }, [page](String const& message, JsonValue const& payload) {
                    EXPECT(!payload.serialized().contains("private note body"sv));
                    EXPECT(!payload.serialized().contains("redacted-filter"sv));
                    EXPECT(!payload.serialized().contains("excluded-group"sv));
                    EXPECT(!payload.serialized().contains("private article text"sv));
                    EXPECT(!payload.serialized().contains("station.example.test/secret-path"sv));
                    EXPECT(!payload.serialized().contains("0123456789abcdef0123456789abcdef"sv));
                    EXPECT(!payload.serialized().contains("/private-path"sv));
                    EXPECT(!payload.serialized().contains("internal-tab-identifier"sv));
                    if (auto* ui = WebView::ApplicationWebUI::find(page))
                        ui->send_to_page(message, payload);
                }, Epoch::DashboardBridge::NativeAction {}, [&](StringView kind, Optional<String> const& key) {
                    if (kind == "spend"sv) {
                        ++browser_reads;
                        return JsonObject(MUST(JsonValue::from_string(R"DATA({
                            "ok":true,"enabled":true,"price":"$0.32","total":"$0.36","held":"$0.04","requests":9,"limit":30,
                            "budget":"$1.00","percent":36,"unpriced":0,"incomplete":1,"refresh":8000000,
                            "bars":[{"at":1700000000000,"requests":2,"percent":20},{"at":1700086400000,"requests":5,"percent":50},
                                {"at":1700172800000,"requests":8,"percent":80},{"at":1700259200000,"requests":3,"percent":30},
                                {"at":1700345600000,"requests":10,"percent":100},{"at":1700432000000,"requests":6,"percent":60},
                                {"at":1700518400000,"requests":9,"percent":90}]
                        })DATA"sv)).as_object());
                    }
                    JsonObject fields;
                    fields.set("kind"sv, MUST(String::from_utf8(kind)));
                    fields.set("private"sv, false);
                    if (key.has_value())
                        fields.set("key"sv, *key);
                    else
                        ++browser_reads;
                    if (kind == "tabs"sv && miss_tabs) {
                        JsonObject inactive;
                        inactive.set("ok"sv, false);
                        return inactive;
                    }
                    if (kind == "downloads"sv) {
                        fields.set("rows"sv, MUST(JsonValue::from_string(R"DATA([
                            {"name":"Currents.pdf","received":32768,"total":51200,"status":"running","at":9,"private":false},
                            {"name":"Charts of the bay.zip","received":2191000,"status":"complete","at":8,"private":false},
                            {"name":"hidden.txt","received":109,"status":"complete","at":3,"private":true}
                        ])DATA"sv)));
                    } else {
                        fields.set("rows"sv, MUST(JsonValue::from_string(R"DATA([
                            {"title":"Sea level atlas","address":"https://coast.test/private-path?q=1","identity":"internal-tab-identifier","at":9,"private":false},
                            {"title":"Pilot book","address":"https://marina.test/private-path","identity":"2","asleep":true,"at":5,"private":false},
                            {"title":"Private trip","address":"https://coast.test/bay","identity":"3","at":11,"private":true},
                            {"title":"Sign in","address":"https://coast.test/login","identity":"4","at":10,"private":false},
                            {"title":"<b>Tide tables</b>","address":"https://tides.test/west","identity":"5","at":4,"private":false}
                        ])DATA"sv)));
                    }
                    if (kind == "recent"sv) {
                        auto now = UnixDateTime::now().milliseconds_since_epoch();
                        JsonArray visits;
                        for (auto const& item : fields.get_array("rows"sv)->values()) {
                            auto row = item.as_object();
                            row.set("at"sv, now - (12 - row.get_integer<i64>("at"sv).value()) * 1800000);
                            visits.must_append(move(row));
                        }
                        fields.set("rows"sv, move(visits));
                    }
                    auto list = Epoch::answer("dashboard:browserRows"sv, move(fields));
                    VERIFY(list.has_value() && list->is_object());
                    if (auto index = list->as_object().get_integer<u64>("index"sv); index.has_value()) {
                        EXPECT_EQ(*index, 1u);
                        ++browser_opens;
                        JsonObject opened;
                        opened.set("ok"sv, true);
                        return opened;
                    }
                    return JsonObject(list->as_object());
                });
            }
            session->receive(name, data);
        },
        .on_close = [&](u64) { session.clear(); },
    });
    auto view = make_view();
    load(*view, "about:dashboard"sv);
    run(*view, R"JS(
        await until(() => $("title").textContent === "Work" && $("readingList").children.length, "initial dashboard");
        expect($("boards").children.length === 3 && $("progress").textContent === "", "empty board");
        const dial = $("arc").getBoundingClientRect();
        const label = $("remaining").getBoundingClientRect();
        expect(dial.width > 100 && dial.left < label.left && dial.right > label.right, "timer ring must surround digits");
        const ids = [...document.querySelectorAll("[id]")].map(e => e.id);
        expect(new Set(ids).size === ids.length, "duplicate control ID");
        for (const method of ["dashboard:addTask","dashboard:note","dashboard:undoLayout","dashboard:route","dashboard:remove","dashboard:check","dashboard:inboxAdd","dashboard:inboxDelete","dashboard:inboxNote","dashboard:inboxUndo","dashboard:watchOpen","dashboard:watchCheck","dashboard:watchAck","dashboard:watchPause","dashboard:watchRemove","dashboard:watchSettings","reading:list","spaces:list","docs:list","chat:state"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused = true; }
            expect(refused, "native action exposed " + method);
        }
        expect(!document.querySelector(".row"), "sample content");
    )JS"sv);
    screenshot(*view, "dashboard-empty.png"sv);
    activated = true;
    run(*view, R"JS(
        window.addTask = async label => {
            $("task").value = label;
            $("addTask").querySelector("button").click();
            await until(() => $("task").value === "", "add task");
        };
        await addTask("<img src=x onerror=alert(1)>");
        expect(!$("todo").querySelector("img"),"task HTML executed");
        $("todo").querySelector("button").click();
        $("label").value = "Book the morning ferry";
        $("submit").click();
        await until(() => !$("compose").open && $("todo").textContent.includes("Book"), "rename task");
        await addTask("Check the tide tables");
        await addTask("Send the field notes");
        $("todo").querySelector("input").click();
        await until(() => $("progress").textContent === "1 / 3","check task");
        $("duration").value = "15";
        $("duration").dispatchEvent(new Event("change"));
        await until(() => $("remaining").textContent === "15:00","set duration");
        $("start").click();
        await until(() => $("start").textContent === "Pause" && $("remaining").textContent < "15:00", "running clock");
        $("start").click();
        await until(() => $("start").textContent === "Resume","pause clock");
        const paused = $("remaining").textContent;
        await sleep(1100);
        expect(paused === $("remaining").textContent, "paused clock ticking");
        $("newLink").click();
        $("url").value = "javascript:alert(1)";
        $("submit").click();
        await until(() => !$("compose").querySelector(".feedback").hidden,"script address");
        expect(!$("shortcuts").querySelector("a") && $("compose").open,"unsafe link");
        $("label").value = "Walking maps";
        $("url").value = "https://maps.test/west";
        $("submit").click();
        await until(() => !$("compose").open && $("shortcuts").querySelector("a"), "add link");
        expect($("shortcuts").querySelector("a").rel.includes("noopener"), "opener");
        $("newNote").click();
        $("draft").value = "Field recordings\nprivate note body";
        $("submit").click();
        await until(() => !$("compose").open && $("notesList").textContent.includes("Field recordings"), "quick note refresh");
    )JS"sv);

    JsonObject article;
    article.set("url"sv, "https://journal.test/rockpools"_string);
    article.set("title"sv, "Life between the tides"_string);
    article.set("capture"sv, R"JSON({"url":"https://journal.test/rockpools","blocks":[[2,"text","At low tide, the Atlantic slips away from the headland. A lacework of channels opens between the rocks, each one holding a different version of the sea. This is private article text."]]})JSON"_string);
    auto result = Epoch::answer("reading:capture"sv, move(article));
    VERIFY(result.has_value() && result->as_object().get_bool("ok"sv).value_or(false));
    auto tabs = MUST(JsonValue::from_string(R"JSON({"tabs":[{"title":"Map","url":"https://walks.test/maps"},{"title":"Tides","url":"https://sea.test/gauge"}]})JSON"sv));
    auto preview = Epoch::answer("spaces:preview"sv, tabs.as_object());
    VERIFY(preview.has_value());
    auto fields = MUST(JsonValue::from_string(R"JSON({"name":"Coast trip","color":"moss","keep":[0,1],"focus":0})JSON"sv));
    fields.as_object().set("draft"sv, preview->as_object().get_string("draft"sv).value());
    auto space = Epoch::answer("spaces:save"sv, fields.as_object());
    VERIFY(space.has_value() && space->as_object().get_bool("ok"sv).value_or(false));

    run(*view, R"JS(
        await until(() => $("readingList").textContent.includes("Life between") && $("spacesList").textContent.includes("Coast trip"), "library refresh");
        expect($("spacesList").querySelector("a").href.startsWith("about:spaces?id="),"space deep link");
        expect($("readingList").querySelector("a").href.startsWith("about:reading-list?id="),"reader deep link");
        expect($("unread").textContent === "1 unread","unread count");
        $("start").click();
        await until(() => $("status").textContent === "Focusing","resume");
    )JS"sv);
    screenshot(*view, "dashboard.png"sv);
    run(*view, R"JS(
        $("customise").click();
        expect($("remove").hidden, "built-in delete");
        $("scenes").querySelector("[data-scene=forest]").click();
        $("order").querySelector("button:last-child").click();
        expect($("order").querySelector("input").value === "focus","move task");
        $("order").querySelector("[value=links]").click();
        $("name").value = "Fieldwork";
    )JS"sv);
    screenshot(*view, "dashboard-edit.png"sv);
    run(*view, R"JS(
        $("save").click();
        await until(() => !$("layout").open && $("title").textContent === "Fieldwork", "save layout");
        expect($("links").hidden && document.documentElement.dataset.scene === "forest","customization");
        expect(!$("undoLayout").hidden && $("undoLayout").title.includes("Work"), "layout history");
        expect($("widgets").querySelector("section:not([hidden])").id === "focus", "move did not apply");
        $("reset").click();
        await until(() => $("status").textContent === "Ready", "reset");
        $("create").click();
        $("name").value = "Travel";
        expect(!$("layoutFields").hidden && $("order").querySelector("[value=links]").checked, "new board inherited hidden cards");
        $("order").querySelector("[value=focus]").click();
        $("scenes").querySelector("[data-scene=dusk]").click();
        $("save").click();
        await until(() => $("title").textContent === "Travel", "create board");
        expect($("boards").lastElementChild.title.includes("/travel") && $("focus").hidden && $("undoLayout").hidden, "personal shortcut and custom first layout");
        expect($("todo").querySelector(".empty") && !$("shortcuts").querySelector("a"),"local tasks and links");
        expect($("spacesList").querySelector("a") && $("notesList").querySelector("a"), "shared libraries");
        $("customise").click();
        $("remove").click();
        $("confirm").querySelector("[data-cancel]").click();
        expect($("boards").children.length === 4,"cancel deleted board");
        $("customise").click();
        $("remove").click();
        $("delete").click();
        await until(() => $("title").textContent === "Fieldwork", "delete board");
        $("customise").click();
        $("name").value = "Draft";
        const {board} = await epoch.invoke("dashboard:get", {});
        await epoch.invoke("dashboard:addTask", {id:board.id,revision:board.revision,label:"Outside edit"});
        await sleep(180);
        expect($("name").value === "Draft" && !$("todo").textContent.includes("Outside edit"),"refresh clobbered editor");
        $("save").click();
        await until(() => $("layout").querySelector(".feedback").textContent.includes("another tab"),"stale edit");
        $("layout").querySelector("[data-cancel]").click();
        await until(() => $("todo").textContent.includes("Outside edit"),"refresh after conflict");
        $("clear").click();
        $("delete").click();
        await until(() => $("progress").textContent === "0 / 3","clear done");
    )JS"sv);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 390, 740 });
    load(*view, "about:dashboard?id=work"sv);
    run(*view, R"JS(
        await until(() => $("title").textContent === "Fieldwork" && $("spacesList").querySelector("a"), "reopen");
        expect($("links").hidden && $("duration").value === "15" && $("progress").textContent === "0 / 3", "settings persisted");
        expect(document.documentElement.scrollWidth <= 390 && $("widgets").scrollWidth <= 390, "mobile overflow");
        expect($("customise").getBoundingClientRect().right <= innerWidth,"edit clipped");
        expect($("compactBoards").getBoundingClientRect().width > 115 && $("compactBoards").value === "work", "narrow switcher");
    )JS"sv);
    screenshot(*view, "dashboard-narrow.png"sv);
    run(*view, R"JS(
        $("customise").click();
        expect($("save").getBoundingClientRect().bottom <= innerHeight && $("layout").scrollWidth <= innerWidth,"save clipped");
        $("order").querySelector("[value=links]").click();
        $("save").click();
        await until(() => !$("links").hidden && $("shortcuts").querySelector("a"),"hidden links retained");
        $("undoLayout").click();
        await until(() => $("links").hidden, "undo second change");
        $("undoLayout").click();
        await until(() => $("title").textContent === "Work", "restore original");
        expect($("undoLayout").hidden && !$("links").hidden && $("shortcuts").querySelector("a"),"undo state and link");
        expect($("duration").value === "15" && $("todo").textContent.includes("Outside edit") && $("progress").textContent === "0 / 3", "undo touched current task or timer");
        $("compactBoards").value = "studio";
        $("compactBoards").dispatchEvent(new Event("change"));
        await until(() => $("title").textContent === "Studio","switch");
        expect(!$("todo").querySelector("input") && document.documentElement.dataset.scene === "dusk","separate board");
        expect(location.hash === "#board=studio", "switching boards did not update the address");
    )JS"sv);
    screenshot(*view, "dashboard-studio.png"sv);

    run(*view, R"JS(
        let denied = false;
        try { await epoch.invoke("dashboard:capturePage", {url:"https://spoofed.test",private:false}); }
        catch { denied = true; }
        expect(denied, "web page manufactured a native capture");
        $("openInbox").click();
        await until(() => $("clipTotal").textContent === "0 / 50", "empty inbox");
        expect(location.hash === "#inbox=studio", "wrong board on inbox reopen");
        $("clipInput").value = "Collect the trail maps on Friday";
        $("clipSave").click();
        await until(() => $("clipRows").children.length === 1 && !$("clipInput").value,"save idea");
        $("clipSave").click();
        $("clipInput").value = "https://walks.test/headland";
        $("clipSave").click();
        await until(() => $("clipRows").children.length === 2, "pasted link");
        expect($("clipSource").href === "https://walks.test/headland" && $("clipSource").rel.includes("noopener"),"inbox link");
        $("clipInput").value = "Draft awaiting a follow-up";
    )JS"sv);
    auto clip = MUST(JsonValue::from_string(R"JSON({"private":false,"url":"https://journal.test/rockpools","title":"Life between the tides","text":"At low tide, the Atlantic slips away from the headland. A lacework of channels opens between the rocks, each one holding a different version of the sea."})JSON"sv));
    auto saved = Epoch::answer("dashboard:capturePage"sv, clip.as_object());
    VERIFY(saved.has_value() && saved->as_object().get_bool("ok"sv).value_or(false));
    run(*view, R"JS(
        await until(() => $("clipRows").children.length === 3,"live capture");
        expect($("clipInput").value === "Draft awaiting a follow-up", "clobbered draft");
        $("clipInput").value = "";
        $("clipRows").firstElementChild.click();
        await until(() => $("clipType").textContent === "Selection","open capture");
        expect($("captures").scrollWidth <= innerWidth && $("clipRemove").getBoundingClientRect().right <= innerWidth, "inbox overflow");
        expect($("clipQuote").textContent.includes("Atlantic"), "missing selection");
    )JS"sv);
    screenshot(*view, "inbox-narrow.png"sv);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 1280, 820 });
    load(*view, "about:dashboard#inbox"sv);
    run(*view, R"JS(
        await until(() => $("captures").open && $("clipTitle").textContent === "Life between the tides", "inbox command");
        expect($("clipRows").children.length === 3 && $("clipType").textContent === "Selection", "shared captures");
        expect($("clipSource").href === "https://journal.test/rockpools","source missing");
    )JS"sv);
    screenshot(*view, "inbox.png"sv);
    run(*view, R"JS(
        $("clipNote").click();
        await until(() => $("clipStatus").querySelector("a"), "copy to notes");
        expect($("clipStatus").querySelector("a").href.startsWith("about:notes?id="), "notes link");
        $("clipTask").click();
        expect($("clipLabel").value.startsWith("At low tide"), "task title");
        $("clipLabel").value = "Photograph the shoreline";
        $("clipCreate").click();
        await until(() => $("todo").textContent.includes("Photograph the shoreline"), "make task");
        expect($("captures").open && $("clipRows").children.length === 3, "task removed capture");
        $("clipRemove").click();
        await until(() => !$("clipUndo").hidden && $("clipRows").children.length === 2, "remove");
        $("clipUndo").click();
        await until(() => $("clipUndo").hidden && $("clipRows").children.length === 3 && $("clipQuote").textContent.includes("Atlantic"), "restore");
        $("clipFilter").value = "friday";
        $("clipFilter").dispatchEvent(new Event("input"));
        await until(() => $("clipRows").children.length === 1 && $("clipType").textContent === "Note", "filter notes");
        expect($("clipSource").hidden && !$("clipSource").hasAttribute("href"), "stale address");
        $("captures").querySelector("[data-cancel]").click();
        await until(() => !location.hash && !$("clipQuote").textContent,"close");
        $("customise").click();
        $("order").querySelector("[value=inbox]").click();
        $("save").click();
        await until(() => !$("inbox").hidden && $("inboxList").children.length === 3,"inbox card");
        $("inboxList").lastElementChild.click();
        await until(() => $("clipQuote").textContent.includes("Friday"), "card deep link");
        $("clipInput").value = "<img onerror=alert(1)> is just text";
        $("clipSave").click();
        await until(() => $("clipQuote").textContent.includes("<img"),"literal text");
        expect(!$("captures").querySelector("img"),"interpreted capture");
    )JS"sv);

    load(*view, "about:blank"sv);
    auto answer = [&](StringView name, JsonObject request) {
        auto result = Epoch::answer(name, move(request));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
        return result->as_object();
    };
    auto board = answer("dashboard:get"sv, {}).get_object("board"sv).value();
    auto proposed = MUST(JsonValue::from_string(R"JSON({
        "id":"work","interval":30,"label":"Water level at East Pier",
        "page":{"url":"https://station.example.test/secret-path","private":false,"title":"Water level"},
        "reading":{"value":"2.38 m","locator":{"tag":"span","key":"0123456789abcdef0123456789abcdef",
            "region":"","anchor":"","path":"0123456789abcdef0123456789abcdef","units":{"before":"","after":"m"}}}
    })JSON"sv)).as_object();
    proposed.set("revision"sv, *board.get_string("revision"sv));
    auto snapshot = answer("dashboard:watchCreate"sv, proposed);
    for (auto sample : { "2.79 m"sv, "2.83 m"sv, "2.64 m"sv, "2.48 m"sv, "2.62 m"sv, "2.89 m"sv, "3.01 m"sv, "3.40 m"sv, "3.36 m"sv, "3.74 m"sv }) {
        auto const& watch = snapshot.get_object("board"sv)->get_array("watches"sv)->at(0).as_object();
        JsonObject key;
        key.set("id"sv, "work"_string);
        key.set("watch"sv, *watch.get_string("id"sv));
        key.set("version"sv, *watch.get_string("version"sv));
        auto job = answer("dashboard:watchFetch"sv, move(key));
        JsonObject result;
        JsonObject reading;
        reading.set("value"sv, MUST(String::from_utf8(sample)));
        result.set("reading"sv, move(reading));
        result.set("token"sv, *job.get_object("job"sv)->get_string("token"sv));
        result.set("page"sv, *proposed.get_object("page"sv));
        snapshot = answer("dashboard:watchFinish"sv, move(result));
    }
    view->reset_viewport_size({ 1280, 820 });
    load(*view, "about:dashboard?id=work"sv);
    run(*view, R"JS(
        await until(() => $("watchValue").textContent === "3.74 m", "last reading");
        expect($("watchDelta").textContent === "+0.38" && !$("watchAck").hidden,"delta and alert");
        expect($("watchTrace").querySelector("polyline").getAttribute("points").split(" ").length === 11, "sparkline");
        expect($("watchCheck").getBoundingClientRect().bottom + 7 < $("watches").getBoundingClientRect().bottom, "watch overflow");
        for (const method of ["watchStart","watchCreate","watchDue","watchTarget","watchFetch","watchFinish","watchPreview"]) {
            let denied = false;
            try { await epoch.invoke("dashboard:" + method,{private:false}); } catch { denied = true; }
            expect(denied, "native watch method exposed " + method);
        }
    )JS"sv);
    screenshot(*view, "watch-board.png"sv);
    run(*view, R"JS(
        $("watchAck").click();
        await until(() => $("watchAck").hidden,"acknowledge alert");
        $("watchEdit").click();
        expect($("watchHistory").children.length === 11, "history incomplete");
        $("watchRule").value = "above";
        $("watchRule").dispatchEvent(new Event("change"));
        $("watchLimit").value = "4.5";
        $("watchInterval").value = "15";
        $("watchName").value = "Harbour";
    )JS"sv);
    screenshot(*view, "watch-alert.png"sv);
    run(*view, R"JS(
        $("watchSave").click();
        await until(() => !$("watchPanel").open && $("watchLabel").textContent === "Harbour", "save rule");
        $("watchLabel").click();
        expect($("watchInterval").value === "15" && $("watchRule").value === "above" && $("watchLimit").valueAsNumber === 4.5, "rule did not persist");
        $("watchPause").click();
        await until(() => $("watchCheck").textContent === "Resume", "pause");
        $("watchCheck").click();
        await until(() => $("watchCheck").textContent === "Check now", "resume");
    )JS"sv);
    view->reset_viewport_size({ 390, 740 });
    run(*view, R"JS(
        await until(() => innerWidth <= 390, "resize");
        $("watchEdit").click();
        expect(document.documentElement.scrollWidth <= 390 && $("watchPanel").scrollWidth <= 390, "narrow watch");
        expect($("watchSave").getBoundingClientRect().bottom + 7 < innerHeight, "watch footer clipped");
        expect(!$("watchPastList").open, "compact history");
        $("watchChanged").click();
        await until(() => $("watchPastList").open && $("watchHistory").clientHeight, "narrow history");
        expect($("watchSave").getBoundingClientRect().bottom + 7 < innerHeight, "expanded history hid footer");
        $("watchChanged").click();
    )JS"sv);
    screenshot(*view, "watch-alert-narrow.png"sv);
    run(*view, R"JS(
        $("watchDelete").click();
        $("delete").click();
        await until(() => !$("noWatch").hidden && $("watchCard").hidden, "remove watch");
    )JS"sv);

    // The dashboard gets just the pinned summary. File writes run in the same
    // profile worker and must update an already mounted widget without polling.
    auto calculate = [](StringView name, JsonObject request) {
        Epoch::LabJobs jobs;
        Optional<JsonObject> response;
        jobs.submit(name, move(request), [&](JsonValue value) {
            VERIFY(value.is_object() && value.as_object().get_bool("ok"sv).value_or(false));
            response = value.as_object();
        });
        Core::EventLoop::current().spin_until([&] { return response.has_value(); });
        return response.release_value();
    };
    auto details = MUST(JsonValue::from_string(R"JSON({
        "name":"Travel.csv","text":"Station,Trips,Group\nWest,17,redacted-filter\nEast,13,redacted-filter\nNorth,7,redacted-filter\nSouth,290,excluded-group\n"
    })JSON"sv))
                       .as_object();
    auto entry = calculate("create"sv, details).get_object("file"sv).value();
    auto add_chart = [&](bool line) {
        JsonObject recipe;
        recipe.set("op"sv, "sum"_string);
        recipe.set("measure"sv, "Trips"_string);
        recipe.set("group"sv, "Station"_string);
        recipe.set("line"sv, line);
        recipe.set("filter"sv, "redacted-filter"_string);
        auto current = answer("dashboard:get"sv, {}).get_object("board"sv).value();
        auto fields = entry;
        fields.set("label"sv, line ? "Trips by stop"_string : "Most visited stops"_string);
        fields.set("board"sv, "work"_string);
        fields.set("boardRev"sv, *current.get_string("revision"sv));
        fields.set("recipe"sv, move(recipe));
        entry = calculate("pin"sv, move(fields)).get_object("file"sv).value();
    };
    view->reset_viewport_size({ 1280, 820 });
    add_chart(false);
    run(*view, R"JS(
        await until(() => !$("insights").hidden && $("insightsList").querySelector(".insightTotal")?.textContent === "37", "initial pin");
        expect($("insightsList").querySelectorAll(".dataEntry").length === 3 && $("insightChoice").hidden, "cards");
        const link = $("insightsList").querySelector("a");
        expect(link.textContent === "Most visited stops" && /^about:files#file=[a-f0-9]{32}&view=[a-f0-9]{32}$/.test(link.href), "chart destination");
        const data = await epoch.invoke("dashboard:insights",{board:"work",op:"open",path:"fake"});
        expect(data.items.length === 1 && !data.items[0].recipe && !data.items[0].text, "board access");
        let denied = false;
        try { await epoch.invoke("lab:open",{id:data.items[0].file}); } catch { denied = true; }
        expect(denied, "dashboard read file");
        $("insights").scrollIntoView({block:"start"});
    )JS"sv);
    screenshot(*view, "files-board-bars.png"sv);
    add_chart(true);
    run(*view, R"JS(
        await until(() => !$("insightChoice").hidden && $("insightChoice").options.length === 2, "second chart");
        const item = [...$("insightChoice").options].find(option => option.textContent === "Trips by stop");
        $("insightChoice").value = item.value;
        $("insightChoice").dispatchEvent(new Event("change"));
        expect($("insightsList").querySelectorAll(".point").length === 3,"line drawing");
        expect($("insightsList").querySelector("svg").getBoundingClientRect().width > 160,"line width");
    )JS"sv);
    auto change_data = [&](StringView contents) {
        entry.set("text"sv, MUST(String::from_utf8(contents)));
        entry = calculate("save"sv, entry).get_object("file"sv).value();
    };
    change_data("Station,Trips,Group\nWest,21,redacted-filter\nEast,13,redacted-filter\nNorth,8,redacted-filter\n"sv);
    run(*view, R"JS(
        await until(() => $("insightsList").querySelector(".insightTotal")?.textContent === "42", "live chart");
        expect($("insightsList").querySelector(".insightName").textContent === "Trips by stop","lost selection on update");
    )JS"sv);
    view->reset_viewport_size({ 390, 740 });
    run(*view, R"JS(
        await until(() => window.innerWidth === 390, "phone");
        $("insights").scrollIntoView({block:"start"});
        expect($("insightsList").scrollWidth <= 365 && $("insightsList").scrollHeight <= $("insightsList").clientHeight + 1,"clipped widget");
    )JS"sv);
    screenshot(*view, "files-board-narrow.png"sv);
    change_data("Station,Distance,Group\nWest,33,redacted-filter\n"sv);
    run(*view, R"JS(
        await until(() => $("insightsList").querySelector(".insightStale"),"stale source");
        expect($("insightsList").querySelector(".insightTotal").textContent === "42", "last value");
        $("compactBoards").value = "personal";
        $("compactBoards").dispatchEvent(new Event("change"));
        await until(() => $("insights").hidden && !$("insightsList").querySelector(".insightName"),"different board");
    )JS"sv);

    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 1280, 820 });
    auto today = answer("dashboard:get"sv, MUST(JsonValue::from_string(R"({"id":"personal"})"sv)).as_object()).get_object("board"sv).value();
    auto custom_clock = MUST(JsonValue::from_string(R"({"id":"personal","name":"Travel","scene":"dusk","widgets":["clocks","countdown","focus","tasks","spaces","links"]})"sv)).as_object();
    custom_clock.set("revision"sv, today.get_string("revision"sv).value());
    answer("dashboard:layout"sv, move(custom_clock));
    load(*view, "about:dashboard?id=personal"sv);
    activated = false;
    run(*view, R"JS(
        await until(() => $("clockRows").querySelector("time") && $("countRows").querySelector(".empty"),"clock view");
        const {board} = await epoch.invoke("dashboard:get",{id:"personal"});
        const key = {id:board.id,revision:board.revision};
        for (const method of ["clockSet","countSet","countRemove","habitAdd","habitToggle","habitRename","habitRemove","focusConfigure","focusStart","focusSleep"]) {
            let refused = false;
            try { await epoch.invoke("dashboard:"+method,{...key,cities:["Asia/Kathmandu"]}); } catch { refused=true; }
            expect(refused,"unguarded "+method);
        }
        $("clockCities").click();
        await until(()=>$("citiesPanel").open && $("cityMatches").children.length,"city picker");
        const add = async (term,zone) => {
            $("citySearch").value=term;
            $("citySearch").dispatchEvent(new Event("input"));
            const count=$("cityPins").children.length;
            const match=()=>[...$("cityMatches").children].find(row=>row.dataset.zone===zone);
            await until(()=>match()&&!match().disabled,term);
            match().click();
            await until(()=>$("cityPins").children.length===count+1,"selected "+term);
        };
        await add("new york","America/New_York");
        await add("paris","Europe/Paris");
        $("citySearch").value="";
        $("citySearch").dispatchEvent(new Event("input"));
        await until(()=>$("cityMatches").children.length>6,"all cities");
    )JS"sv);
    screenshot(*view, "cities.png"sv);
    activated = true;
    run(*view, R"JS(
        $("citySave").click();
        await until(()=>!$("citiesPanel").open && $("clockRows").querySelectorAll(".cityRow").length===3,"clock pins");
        expect($("clockRows").scrollHeight <= $("clockRows").clientHeight + 1, "three cities should fit");
        $("clockPlan").click();
        await until(()=>$("compareTimes").open,"planner");
        $("meetingDay").selectedIndex=1;
        $("meetingRange").value=930;
        $("meetingRange").dispatchEvent(new Event("input"));
        await until(()=>$("meetingTime").textContent==="15:30" && !$("clockUse").hidden,"local preview");
        expect($("timeRows").children.length===3 && $("timeRows").querySelectorAll(".cityRail").length===3,"time bars");
        expect($("timeRows").textContent.includes("Paris"),"Paris");
        expect(!$("timeRows").textContent.includes("Today"),"preview has a relative date");
    )JS"sv);
    screenshot(*view, "times.png"sv);
    run(*view, R"JS(
        $("clockOverlap").click();
        await until(()=>$("timeSummary").textContent.includes("all cities") && !$("clockUse").disabled,"meeting");
        $("clockUse").click();
        await until(()=>$("countPanel").open,"use meeting");
        expect($("countDate").value && $("countTime").value && $("countZone").children.length===3,"copied time");
        $("countName").value="Design review";
        $("countSave").click();
        await until(()=>!$("countPanel").open && $("countRows").textContent.includes("Design review"),"save countdown");
        $("countNew").click();
        await until(()=>$("countPanel").open,"second entry");
        $("countName").value="Launch <img src=x>";
        $("countZone").value="America/New_York";
        $("countDate").value="2021-01-05";
        $("countSave").click();
        await until(()=>!$("countPanel").querySelector(".feedback").hidden,"past refused");
        $("countPanel").querySelector("[data-cancel]").click();
        await sleep(100);
        $("countNew").click();
        $("countName").value="Train to Westport";
        $("countZone").value="Europe/Paris";
        $("countSave").click();
        await until(()=>$("countRows").children.length===2 && !$("countPanel").open,"new countdown");
        expect($("countRows").querySelectorAll(".countTrack").length===2,"progress");
    )JS"sv);
    screenshot(*view, "time-board.png"sv);
    auto pause = [](int ms) {
        bool done = false;
        auto timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(ms), [&] { done = true; });
        timer->start();
        Core::EventLoop::current().spin_until([&] { return done; });
    };
    pause(300);
    if (clock_boundary) {
        auto initial = clock_reads;
        pause(61000);
        dbgln("World clocks and countdowns: {} updates in 61 visible seconds", clock_reads - initial);
        EXPECT(clock_reads > initial && clock_reads <= initial + 2);
    }
    view->set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
    pause(140);
    auto before_hidden = clock_reads;
    pause(clock_boundary ? 61000 : 350);
    dbgln("World clocks and countdowns: {} hidden updates", clock_reads - before_hidden);
    EXPECT_EQ(clock_reads, before_hidden);
    view->set_system_visibility_state(Web::HTML::VisibilityState::Visible);
    pause(550);
    EXPECT(clock_reads > before_hidden);
    dbgln("World clocks and countdowns: {} updates on return", clock_reads - before_hidden);
    view->reset_viewport_size({ 390, 740 });
    run(*view, R"JS(
        await until(()=>innerWidth===390,"compact view");
        $("clockPlan").click();
        $("meetingDay").selectedIndex=2;
        $("meetingRange").value=660;
        $("meetingRange").dispatchEvent(new Event("input"));
        await until(()=>$("meetingTime").textContent==="11:00"&&!$("clockUse").hidden,"compact meeting");
        expect($("compareTimes").scrollWidth<innerWidth && $("compareTimes").getBoundingClientRect().right<=innerWidth,"clipping");
    )JS"sv);
    screenshot(*view, "times-narrow.png"sv);
    run(*view, R"JS(
        $("compareTimes").querySelector("[data-cancel]").click();
        await sleep(70);
        $("countRows").firstElementChild.click();
        const label=$("countName").value;
        expect(label && !$("countDelete").hidden,"missing selection");
        $("countDelete").click();
        await until(()=>$("countDelete").textContent.includes("Confirm"),"confirm");
        await sleep(40);
        $("countDelete").click();
        await until(()=>$("countRows").children.length===1 && !$("countRows").textContent.includes(label),"deleted");
        $("compactBoards").value="studio";
        $("compactBoards").dispatchEvent(new Event("change"));
        await until(()=>$("clocks").hidden&&!$("clockRows").children.length&&!$("countRows").children.length,"no stale times");
    )JS"sv);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 1280, 820 });
    auto active = answer("dashboard:get"sv, MUST(JsonValue::from_string(R"({"id":"studio"})"sv)).as_object()).get_object("board"sv).value();
    auto tracker = MUST(JsonValue::from_string(R"({"id":"studio","name":"Fieldwork","scene":"forest","widgets":["habits","focus","tasks","reading","spaces","links"]})"sv)).as_object();
    tracker.set("revision"sv, active.get_string("revision"sv).value());
    answer("dashboard:layout"sv, move(tracker));
    load(*view, "about:dashboard?id=studio"sv);
    run(*view, R"JS(
        await until(()=>$("habitRows").children.length===1,"automatic focus habit");
        expect(!$("habitRows").querySelector("button.habitMark"),"forged completion");
        $("focusLog").click();
        await until(()=>$("habitPanel").open&&$("habitTotals").textContent.includes("0 complete"),"history");
        expect($("habitGrid").children.length===84&&$("habitRemove").hidden&&$("habitName").disabled,"focus history");
        $("habitPanel").querySelector("[data-cancel]").click();
        await sleep(50);
        window.addHabitTest=async name=>{
            $("addHabit").click();
            $("habitName").value=name;
            $("habitSave").click();
            await until(()=>!$("habitPanel").open&&$("habitRows").textContent.includes(name),"add habit "+name);
        };
        await addHabitTest("Coastal walk");
        await addHabitTest("Write field notes");
        await addHabitTest("Read a chapter");
        for (const index of [0,1,3,4,5,6,9,10,11,12,13,15,19]) {
            const mark=$("habitRows").querySelectorAll("button.habitMark")[index];
            mark.click();
            await until(()=>!mark.isConnected&&$("habitRows").querySelectorAll("button.habitMark")[index]?.dataset.filled==="true","mark "+index);
        }
        expect($("habitRows").querySelectorAll('[aria-pressed=true]').length===13,"lost check-ins");
        const last=$("habitWeek").lastElementChild.getBoundingClientRect();
        const day=$("habitRows").firstElementChild.lastElementChild.getBoundingClientRect();
        expect(Math.abs(last.x-day.x)<8,"date alignment");
        expect($("habitRows").scrollHeight<=$("habitRows").clientHeight+1,"unexpected scroll for four habits");
    )JS"sv);
    screenshot(*view, "habits.png"sv);
    run(*view, R"JS(
        $("habitRows").querySelector(".habitName").click();
        expect($("habitStats").textContent.includes("4 days")&&$("habitStats").textContent.includes("6 / 28")&&$("habitGrid").querySelectorAll(".marked").length===6,"wrong history");
        expect($("habitGrid").getBoundingClientRect().height>135,"heat map clipped");
    )JS"sv);
    screenshot(*view, "habits-history.png"sv);
    view->reset_viewport_size({ 375, 700 });
    run(*view, R"JS(
        await until(()=>innerWidth===375,"narrow habit stats");
        expect($("habitPanel").scrollWidth<$("habitPanel").clientWidth+2 && $("habitGrid").getBoundingClientRect().right<375,"narrow clipping");
    )JS"sv);
    screenshot(*view, "habits-narrow.png"sv);
    run(*view, R"JS(
        $("habitName").value="Read a chapter";
        $("habitSave").click();
        await until(()=>$("habitPanel").querySelector(".feedback").textContent.includes("unique"),"duplicate habit");
        $("habitName").value="<b>Walk</b>";
        $("habitSave").click();
        await until(()=>!$("habitPanel").open&&$("habitRows").textContent.includes("<b>Walk</b>"),"rename");
        expect(!$("habitRows").querySelector("b"),"literal");
        let last=$("habitRows").firstElementChild.lastElementChild;
        last.click();
        await until(()=>!last.isConnected&&$("habitRows").firstElementChild.lastElementChild.dataset.filled==="false","unmark");
        $("habitRows").querySelector(".habitName").click();
        $("habitRemove").click();
        expect($("confirm").open,"confirm removal");
        $("delete").click();
        await until(()=>!$("confirm").open&&$("habitRows").children.length===3,"removed");
        $("compactBoards").value="work";
        $("compactBoards").dispatchEvent(new Event("change"));
        await until(()=>$("habits").hidden&&!$("habitRows").children.length,"no history on switch");
    )JS"sv);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 1280, 820 });
    load(*view, "about:dashboard?id=studio#focus"sv);
    run(*view, R"JS(
        await until(()=>$("focusPanel").open&&$("title").textContent==="Fieldwork"&&!location.hash,"focus shortcut");
        for (const name of ["focusMatch","focusAllow","focusEnd","focusState"]) {
            let denied=false;
            try { await epoch.invoke("dashboard:"+name,{private:false}); } catch { denied=true; }
            expect(denied,"native privilege "+name);
        }
        $("focusPresets").lastElementChild.click();
        expect($("focusLength").value==="90","preset");
        $("focusSites").value="https://news.test/";
        $("focusSave").click();
        await until(()=>$("focusPanel").querySelector(".feedback").textContent.includes("site names"),"validate domains");
        $("focusLength").value=37;
        $("focusSites").value="example.test, news.example.test, video.test";
        $("focusQuiet").click();
        $("focusPanels").click();
        $("focusSave").click();
        await until(()=>!$("focusPanel").open&&$("duration").value==="37"&&$("focusOptions").classList.contains("configured"),"save preferences");
        expect($("focusOptions").title.includes("2 sites")&&$("start").textContent==="Start","started before confirmation");
        $("focusOptions").click();
        await until(()=>$("focusPanel").open&&$("focusSites").value.includes("video.test"),"reopen");
        expect(!$("focusSites").value.includes("news.")&&$("focusQuiet").checked&&$("focusPanels").checked,"normalization");
    )JS"sv);
    screenshot(*view, "focus-settings.png"sv);
    view->reset_viewport_size({ 375, 700 });
    run(*view, R"JS(
        await until(()=>innerWidth===375,"compact focus");
        expect($("focusPanel").scrollWidth<=$("focusPanel").clientWidth+1&&$("focusBegin").getBoundingClientRect().right<375,"compact focus buttons");
        $("focusBegin").click();
        await until(()=>!$("focusPanel").open&&$("start").textContent==="Pause","focus started");
        $("focusOptions").click();
        await until(()=>$("focusPanel").open&&$("focusSites").disabled&&$("focusSave").textContent==="End session","controls locked");
        expect($("focusTitle").textContent.includes("until")&&$("focusLength").disabled,"time");
    )JS"sv);
    screenshot(*view, "focus-running.png"sv);
    run(*view, R"JS(
        $("focusBegin").click();
        await until(()=>!$("focusPanel").open&&$("start").textContent==="Resume","pause from settings");
        $("focusOptions").click();
        await until(()=>$("focusPanel").open&&$("focusBegin").textContent==="Resume"&&!$("focusLength").disabled,"resume settings");
        $("focusPresets").firstElementChild.click();
        expect($("focusStatus").textContent.includes("resets"),"lost progress warning");
        $("focusBegin").click();
        await until(()=>!$("focusPanel").open&&$("start").textContent==="Pause"&&$("duration").value==="25","restart");
        $("reset").click();
        await until(()=>$("start").textContent==="Start","reset");
    )JS"sv);
    EXPECT_EQ(browser_reads, 0);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 1280, 820 });
    auto latest = answer("dashboard:get"sv, MUST(JsonValue::from_string(R"({"id":"studio"})"sv)).as_object()).get_object("board"sv).value();
    auto sources = MUST(JsonValue::from_string(R"({"id":"studio","name":"Fieldwork","scene":"coast","widgets":["tabs","downloads","spend","recent","bookmarks","habits"]})"sv)).as_object();
    sources.set("revision"sv, latest.get_string("revision"sv).value());
    answer("dashboard:layout"sv, move(sources));
    activated = false;
    load(*view, "about:dashboard?id=studio"sv);
    run(*view, R"JS(
        await until(()=>$("tabsList").children.length===3&&$("bookmarksList").children.length===3&&$("recentList").children.length===3&&$("spendList").querySelector(".usageBody")&&$("downloadsList").children.length===2,"browser data");
        const {board} = await epoch.invoke("dashboard:get",{id:"studio"});
        const request={id:"studio",revision:board.revision,kind:"tabs"};
        for(const name of ["browserRows","browserUsage","browserAllowed","browserOpen"]) {
            let denied=false;
            try {await epoch.invoke("dashboard:"+name,{...request,key:"a".repeat(64)});} catch{denied=true;}
            expect(denied,"unsafe action "+name);
        }
        let response=await epoch.invoke("dashboard:browserRead",{...request,rows:[{title:"spoof"}]});
        expect(!JSON.stringify(response).includes("private-path") && response.items.length===3&&!JSON.stringify(response).includes("spoof"),"spoof or raw URL");
        expect($("tabsList").textContent.includes("Sleeping")&&!$("tabsList").querySelector("b"),"literal and asleep");
        expect(!$("bookmarksList").querySelector("a")&&!$("recentList").textContent.includes("Sign in"),"link leaked");
        expect($("downloadsList").textContent.includes("64%")&&$("downloadsList").firstElementChild.href==="about:downloads","status");
        expect($("spendList").querySelectorAll(".usageTrend i").length===7&&$("spendList").textContent.includes("$0.04 reserved"),"usage totals");
        $("tabsList").children[1].click();
        await until(()=>$("notice").textContent.includes("Choose an item"),"needs activation");
        $("notice").hidden=true;
    )JS"sv);
    EXPECT_EQ(browser_opens, 0);
    activated = true;
    run(*view, R"JS(
        await sleep(130);
        $("tabsList").children[1].click();
        await sleep(90);
        $("bookmarksList").children[1].click();
        await sleep(90);
        $("recentList").children[1].click();
        await sleep(90);
        expect($("notice").hidden,"source selection");
    )JS"sv);
    EXPECT_EQ(browser_opens, 3);
    screenshot(*view, "dashboard-browser.png"sv);
    auto reads_before = browser_reads;
    view->set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
    pause(250);
    EXPECT_EQ(browser_reads, reads_before);
    view->set_system_visibility_state(Web::HTML::VisibilityState::Visible);
    pause(400);
    EXPECT_EQ(browser_reads, reads_before + 5);
    miss_tabs = true;
    run(*view, R"JS(
        $("tabReload").click();
        await until(()=>$("tabsList").textContent.includes("Retry"),"missed window");
        expect(!$("tabsList").textContent.includes("Pilot book"),"stale rows");
    )JS"sv);
    miss_tabs = false;
    run(*view, R"JS(
        window.dispatchEvent(new Event("focus"));
        await until(()=>$("tabsList").children.length===3,"regained window");
        window.dispatchEvent(new Event("focus"));
        await sleep(120);
        expect($("tabsList").textContent.includes("Pilot book"),"no retry after recovery");
    )JS"sv);
    EXPECT_EQ(browser_reads, reads_before + 7);
    view->reset_viewport_size({ 382, 720 });
    run(*view, R"JS(
        await until(()=>innerWidth===382&&$("recentList").children.length===3,"compact sources");
        for(const id of ["recent","tabs","downloads","bookmarks","spend"]) {
            const node=$(id);
            expect(node.scrollWidth<=node.clientWidth+1&&node.scrollHeight<=node.clientHeight+1,"compact overflow "+id);
        }
        $("compactBoards").value="work";
        $("compactBoards").dispatchEvent(new Event("change"));
        await until(()=>$("tabs").hidden&&!$("tabsList").children.length&&!$("recentList").children.length&&$("spendList").textContent==="","old data");
        const {board}=await epoch.invoke("dashboard:get",{id:"work"});
        let refused=false;
        try { await epoch.invoke("dashboard:browserRead",{id:"work",revision:board.revision,kind:"recent"}); } catch { refused=true; }
        expect(refused,"source must be enabled");
    )JS"sv);
    load(*view, "about:blank"sv);
    is_private = true;
    load(*view, "about:dashboard"sv);
    run(*view, R"JS(
        await until(() => $("error").textContent.includes("private windows"), "private denial");
        expect($("create").disabled && $("openInbox").disabled && !$("boards").children.length && $("banner").hidden, "private data");
        let denied = false;
        try { await epoch.invoke("dashboard:inboxRead", {}); } catch { denied = true; }
        expect(denied, "private inbox access");
        denied = false;
        try { await epoch.invoke("dashboard:clockRead", {id:"personal"}); } catch { denied = true; }
        expect(denied && !$("clockRows").children.length,"private clocks");
        denied = false;
        try { await epoch.invoke("dashboard:activity", {id:"studio"}); } catch { denied = true; }
        expect(denied && !$("habitRows").children.length,"private habits");
        denied = false;
        try { await epoch.invoke("dashboard:browserRead", {id:"studio",kind:"tabs"}); } catch { denied = true; }
        expect(denied && !$("tabsList").children.length,"private tabs");
    )JS"sv);
}
