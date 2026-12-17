/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <AK/JsonArray.h>
#include <Epoch/ResearchBridge.h>
#include <Epoch/ResearchRequest.h>
#include <LibCore/ElapsedTimer.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibCore/Timer.h>
#include <LibWebCommon/WebView/PageInfo.h>

using namespace Epoch::TestPage;

TEST_CASE(only_visible_link_text_is_available_for_an_explicit_research_read)
{
    Test::HeadlessTestEnvironment environment { "TestEpochSources"sv, 45 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    auto view = make_view();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    view->load_html(R"HTML(<!doctype html><title>Seas</title><article>
      <a href="https://ocean.test/maps">Tidal <strong>maps</strong></a>
      <a href="https://secret.test/hidden" style="display:none">Hidden</a>
      <a href="javascript:alert(1)">Script</a>
      <a href="https://u:pass@secret.test/file">File</a>
      <a href="https://secret.test/file" download>File</a>
      <form><a href="https://secret.test/fields">Private</a></form>
      </article>)HTML"sv);
    Core::EventLoop::current().spin_until([&] { return loaded; });
    auto parse = [&](WebView::PageInfoType type, ByteString source = {}) {
        Optional<String> value;
        view->request_internal_page_info(type, move(source))->when_resolved([&](String const& result) { value = result; });
        Core::EventLoop::current().spin_until([&] { return value.has_value(); });
        return value.release_value();
    };
    auto article = parse(WebView::PageInfoType::EpochArticle);
    EXPECT(!article.contains("ocean.test"sv));
    auto references = parse(WebView::PageInfoType::EpochReferences);
    EXPECT(references.contains("ocean.test/maps"sv));
    EXPECT(!references.contains("secret.test"sv));
    auto capture = MUST(JsonValue::from_string(references));
    VERIFY(capture.as_object().get_array("links"sv)->size() == 1);
    EXPECT_EQ(capture.as_object().get_array("links"sv)->at(0).as_array().at(1).as_string(), "Tidal maps"sv);
    auto extract = [&](StringView source) {
        return parse(WebView::PageInfoType::EpochSource, ByteString { source });
    };
    auto raw = extract(R"HTML(<!doctype html><title>Low &amp; high</title>
          <style>.any { color: red }</style><script>document.title="private-script"; const a = "<p>private-fake</p>"</script>
          <nav>private-nav</nav><main><article><h1>Tides</h1>
          <p>Sea <em>stars</em> &amp; moon snails 🦀. <a href="/charts">More <b>charts</b></a></p>
          <form><input value="private-value"><textarea>private-field</textarea>private-form</form>
          <div hidden>private-hidden</div><p style="display: none">private-css</p>
          <p aria-hidden="true">private-aria</p><p contenteditable>private-edit</p>
          <iframe src="https://private-frame.test/">private-frame</iframe>
          <template><div>private-template</div></template><p>Last paragraph</p>
          </article></main>)HTML"sv);
    EXPECT(raw.contains("Low & high"sv));
    EXPECT(raw.contains("Sea stars & moon snails 🦀."sv));
    EXPECT(raw.contains("Last paragraph"sv));
    EXPECT(!raw.contains("private-"sv));
    auto doc = MUST(JsonValue::from_string(raw));
    EXPECT_EQ(doc.as_object().get_array("links"sv)->size(), 1u);
    EXPECT_EQ(doc.as_object().get_array("links"sv)->at(0).as_array().at(0).as_string(), "/charts"sv);
    EXPECT_EQ(doc.as_object().get_array("links"sv)->at(0).as_array().at(1).as_string(), "More charts"sv);
    EXPECT_EQ(view->title(), "Seas"sv);
    for (auto html : {
             "<form><input type=password value=secret></form>"sv,
             "<input autocomplete='billing cc-number' value=secret>"sv,
             "<input autocomplete='one-time-code' value=secret>"sv,
         }) {
        auto body = extract(html);
        EXPECT(MUST(JsonValue::from_string(body)).as_object().get_bool("sensitive"sv).value_or(false));
        EXPECT(!body.contains("secret"sv));
    }
    auto base = extract("<base href='https://other.test/'><a href='map'>Map</a><a href='https://e.test/'>E</a>"sv);
    EXPECT_EQ(MUST(JsonValue::from_string(base)).as_object().get_array("links"sv)->size(), 1u);
    auto input = ByteString::repeated('a', 250000);
    auto timer = Core::ElapsedTimer::start_new();
    auto bounded = extract(input);
    outln("Parsed 250 kB in {} ms including IPC", timer.elapsed_milliseconds());
    EXPECT(MUST(JsonValue::from_string(bounded)).as_object().get_bool("partial"sv).value_or(false));
    EXPECT(bounded.bytes().size() < 200 * KiB);
    EXPECT(extract(ByteString::repeated('b', 1024 * 1024 + 1)).is_empty());
    EXPECT(extract("\xff\xff"sv).is_empty());
}

TEST_CASE(research_uses_one_bounded_credential_free_request_per_approved_source)
{
    Test::HeadlessTestEnvironment environment { "TestEpochSourceNetwork"sv, 45 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    EXPECT(Epoch::research_address("https://docs.test/sky"_string).has_value());
    EXPECT(!Epoch::research_address("http://docs.test/sky"_string).has_value());
    EXPECT(!Epoch::research_address("https://127.0.0.1/"_string).has_value());
    EXPECT(!Epoch::research_address("https://docs.test/login"_string).has_value());
    EXPECT(!Epoch::research_address("https://docs.test/sky#secret"_string).has_value());
    // Exercise the underlying transport on loopback. A production destination
    // must independently pass the address check above in the UI and Hub.
    auto server = TRY_OR_FAIL(Core::TCPServer::try_create());
    TRY_OR_FAIL(server->listen({ 127, 0, 0, 1 }, 0));
    Vector<NonnullOwnPtr<Core::TCPSocket>> sockets;
    RefPtr<Core::Timer> stream;
    size_t requests = 0;
    server->on_ready_to_accept = [&] {
        auto socket = MUST(server->accept());
        auto* client = socket.ptr();
        client->on_ready_to_read = [client, &requests, &stream, request = ByteBuffer {}]() mutable {
            u8 buffer[8192];
            auto part = MUST(client->read_some(buffer));
            if (part.is_empty()) {
                client->close();
                return;
            }
            request.append(part);
            auto text = StringView { request.bytes() };
            if (!text.contains("\r\n\r\n"sv))
                return;
            ++requests;
            EXPECT(text.starts_with("GET /"sv));
            EXPECT(!text.contains("Cookie:"sv, CaseSensitivity::CaseInsensitive));
            EXPECT(!text.contains("Authorization:"sv, CaseSensitivity::CaseInsensitive));
            EXPECT(!text.contains("Referer:"sv, CaseSensitivity::CaseInsensitive));
            EXPECT(!text.contains("GET /trap"sv));
            auto status = text.starts_with("GET /redirect "sv) ? "302 Found\r\nLocation: /trap"sv : "200 OK"sv;
            auto mime = text.starts_with("GET /pdf "sv) ? "application/pdf"sv : "text/html; charset=UTF-8"sv;
            auto body = text.starts_with("GET /large "sv) ? ByteString::repeated('x', 1024 * 1024 + 8) : ByteString { "<article><p>Blue tide</p></article>"sv };
            auto headers = ByteString::formatted("HTTP/1.1 {}\r\nContent-Type: {}\r\nContent-Length: {}\r\nSet-Cookie: forbidden=yes\r\nConnection: close\r\n\r\n", status, mime, body.length());
            MUST(client->write_until_depleted(headers.bytes()));
            if (body.length() > 16384) {
                stream = Core::Timer::create_repeating(AK::Duration::from_milliseconds(2), [client, &stream, data = move(body), offset = size_t { 0 }]() mutable {
                    auto sent = client->write_some(data.bytes().slice(offset).trim(16384));
                    if (sent.is_error() && sent.error().code() == EAGAIN)
                        return;
                    offset += MUST(move(sent));
                    if (offset >= data.length()) {
                        stream->stop();
                        client->close();
                    }
                });
                stream->start();
                return;
            }
            MUST(client->write_until_depleted(body.bytes()));
            client->close();
        };
        sockets.append(move(socket));
    };
    for (auto path : { "first"sv, "second"sv, "redirect"sv, "pdf"sv, "large"sv }) {
        bool finished = false;
        auto url = URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/{}", server->local_port().value(), path))).value();
        auto request = Epoch::read_research_source(url, [&](Optional<u32> status, ByteString content) {
            EXPECT(!finished);
            EXPECT_EQ(status.value_or(0), path == "redirect"sv ? 302u : 200u);
            dbgln("Research transport {} returned {} bytes", path, content.length());
            if (path.is_one_of("first"sv, "second"sv))
                EXPECT(content.contains("Blue tide"sv));
            else
                EXPECT(content.is_empty());
            finished = true;
        });
        VERIFY(request);
        Core::EventLoop::current().spin_until([&] { return finished; });
        request->stop();
    }
    EXPECT_EQ(requests, 5u);
}

namespace {

class Desk final : public Epoch::ResearchBridge {
public:
    AK_ALLOC_WITH_KMALLOC;
    Desk(u64 owner, bool is_private)
        : ResearchBridge(owner, is_private)
        , m_owner(owner)
    {
    }

    bool focused { true };
    bool activated { false };
    size_t lists { 0 };
    size_t reads { 0 };
    size_t cancelled { 0 };
    Optional<JsonObject> pending;
    Optional<JsonObject> late;
    Optional<String> chat;

    void deliver(JsonObject next)
    {
        auto url = next.get_string("url"sv).value();
        auto capture = MUST(JsonValue::from_string(R"JSON({
            "sensitive":false,"blocks":[[2,"text","Spring tides have a greater range than neap tides. At low water more of the rocky shore is exposed."],
            [2,"text","Small pools hold seawater between tides. Periwinkles shelter under rock ledges until the next incoming tide."]],
            "links":[["/field-guide","Identifying intertidal species"],["https://secret.test/login","hidden-secret"],["/forecast","Local tide forecast"]]
        })JSON"sv))
                           .as_object();
        if (next.get_integer<u64>("view"sv).has_value())
            capture.set("url"sv, url);
        else {
            capture.set("title"sv, "A field guide to the rocky shore"_string);
            auto text = MUST(JsonValue::from_string(R"JSON([[2,"text","Coastal habitats form distinct bands. Spring tides can expose the lowest band of kelp for just a few minutes."]])JSON"sv));
            capture.set("blocks"sv, text);
        }
        finish(move(next), capture.serialized());
    }

    void advance_one() { deliver(pending.release_value()); }

private:
    virtual bool active() override { return focused; }
    virtual bool take_activation() override { return activated; }
    virtual void send(String const& name, JsonValue const& payload) override
    {
        auto text = payload.serialized();
        for (auto hidden : { "hidden-secret"sv, "\"view\":"sv, "\"next\":"sv, "\"ticket\":"sv, "\"owner\":"sv })
            EXPECT(!text.contains(hidden));
        if (chat.has_value())
            EXPECT(!text.contains(chat->bytes_as_string_view()));
        if (auto* ui = WebView::ApplicationWebUI::find(m_owner))
            ui->send_to_page(name, payload);
    }
    virtual Optional<JsonObject> window_tabs() override
    {
        ++lists;
        return MUST(JsonValue::from_string(R"JSON({"tabs":[
            {"view":101,"title":"Life between the tides","url":"https://ocean.test/intertidal"},
            {"view":102,"title":"Reading the tide tables","url":"https://survey.test/charts"},
            {"view":103,"title":"<img src=x onerror=alert(1)>","url":"https://extra.test/science"},
            {"view":104,"title":"Account","url":"https://private.test/?token=hidden-secret"}
        ],"omitted":4})JSON"sv))
            .as_object();
    }
    virtual void read_source(JsonObject next) override
    {
        ++reads;
        VERIFY(!pending.has_value());
        pending = move(next);
    }
    virtual void cancel_read() override
    {
        if (pending.has_value()) {
            ++cancelled;
            late = pending.release_value();
        }
    }
    virtual bool open_chat(String const& token) override
    {
        chat = token;
        return true;
    }
    u64 m_owner;
};

}

TEST_CASE(review_reorder_pause_follow_and_export_in_the_research_document)
{
    Test::HeadlessTestEnvironment environment { "TestEpochResearch"sv, 100 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Desk> session;
    bool is_private = false;
    WebView::WebUI::add_application_page("research"_string, "Research"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session)
                session = make<Desk>(page, is_private);
            session->receive(name, data); },
        .on_close = [&](u64) { session.clear(); },
    });
    auto view = make_view();
    load(*view, "about:research"sv);
    run(*view, R"JS(
        await until(() => !$("editor").hidden, "research open");
        for (const method of ["research:list","research:plan","research:start","research:step","research:address","research:draft","research:note","research:saveRoutine","research:loadRoutine","research:editRoutine","research:skipRoutine","research:deleteRoutine","chat:capture","spaces:list","docs:create"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused=true; }
            expect(refused,"unguarded "+method);
        }
        expect($("review").disabled,"review without sources");
    )JS"sv);
    screenshot(*view, "research-start.png"sv);
    EXPECT_EQ(session->lists, 0u);
    session->activated = true;
    run(*view, R"JS(
        $("goal").value="How do spring tides affect coastal habitats?";
        $("goal").dispatchEvent(new Event("input"));
        $("openTabs").click();
        await until(() => $("picker").open, "open picker");
        const rows = $("tabList").querySelectorAll("input");
        expect(rows.length===3 && !$("tabList").querySelector("img"),"sensitive or unsafe tab leaked");
        rows[0].click();
        $("pick").click();
        $("openLinks").click();
        $("addresses").value="https://guide.test/shore";
        $("add").click();
        expect(!$("review").disabled && $("chosen").children.length===2, "choose two");
        $("chosen").querySelector("[title='Move down']").click();
        expect($("chosen").firstChild.textContent.includes("guide.test"), "order");
        $("review").click();
        await until(() => !$("plan").hidden && !$("start").disabled, "review sources");
        expect($("queue").children.length===2 && $("queue").textContent.includes("https://guide.test/shore"), "destination missing");
    )JS"sv);
    EXPECT_EQ(session->reads, 0u);
    screenshot(*view, "research-review.png"sv);
    run(*view, R"JS(
        $("edit").click();
        await until(() => !$("editor").hidden && !$("review").disabled, "edit");
        expect($("chosen").children.length===2 && $("goal").value.includes("spring"),"lost draft");
        $("review").click();
        await until(() => !$("start").hidden && !$("start").disabled,"review again");
        $("start").click();
        await until(() => !$("pause").hidden, "run");
        $("pause").click();
        await until(() => !$("resume").hidden, "pause");
    )JS"sv);
    EXPECT_EQ(session->reads, 1u);
    EXPECT_EQ(session->cancelled, 1u);
    session->deliver(session->late.release_value());
    EXPECT(!session->pending.has_value());
    run(*view, R"JS(
        $("resume").click();
        await until(() => !$("pause").hidden,"resume");
    )JS"sv);
    session->advance_one();
    EXPECT_EQ(session->pending->get_integer<u64>("view"sv).value_or(0), 101u);
    run(*view, R"JS(
        await until(() => $("counter").textContent.startsWith("1 of 2"),"first source");
    )JS"sv);
    session->advance_one();
    run(*view, R"JS(
        await until(() => !$("brief").hidden,"brief");
        expect($("evidence").children.length===2 && $("evidence").querySelectorAll("mark").length>4,"quotes");
        expect($("evidence").querySelector("a[href*=':~:text=']"),"citation");
        expect($("visits").children.length===2 && $("ask").hidden,"receipt and Chat off");
        expect($("suggestions").children.length===4 && $("follow").disabled,"unexpected followup");
        expect(!$("save").disabled,"export");
        expect($("saveRoutine").hidden,"saving interrupted plan");
        expect($("actions").getBoundingClientRect().bottom <= $("evidence").getBoundingClientRect().top,"toolbar covers evidence");
    )JS"sv);
    screenshot(*view, "research-brief.png"sv);
    auto enable = Epoch::answer("chat:enable"sv, MUST(JsonValue::from_string(R"({"enabled":true})"sv)));
    VERIFY(enable.has_value());
    run(*view, R"JS(
        await until(() => !$("ask").hidden,"Chat enabled");
        $("toggle").click();
        expect($("save").disabled && $("ask").disabled,"empty selection");
        $("evidence").querySelector("input").click();
        $("ask").click();
        await until(() => !$("save").disabled, "attachment");
        $("save").click();
        await until(() => $("notice").querySelector("a[href^='about:notes?id=']"),"save to Notes");
        $("notice").hidden=true;
        window.scrollTo(0,0);
    )JS"sv);
    VERIFY(session->chat.has_value());
    JsonObject inspect;
    inspect.set("id"sv, *session->chat);
    auto attachment = Epoch::answer("chat:inspect"sv, move(inspect));
    VERIFY(attachment.has_value());
    auto text = attachment->as_object().get_object("context"sv)->get_string("text"sv).value();
    EXPECT(text.contains("guide.test"sv));
    EXPECT(!text.contains("ocean.test"sv));
    EXPECT(!text.contains("https:"sv));
    view->reset_viewport_size({ 390, 740 });
    run(*view, R"JS(
        await until(() => innerWidth===390,"mobile layout");
        expect(document.documentElement.scrollWidth <= innerWidth,"mobile overflow");
        expect($("save").getBoundingClientRect().right <= innerWidth,"export clipped");
        expect($("actions").getBoundingClientRect().bottom <= $("evidence").getBoundingClientRect().top,"toolbar covers mobile evidence");
    )JS"sv);
    screenshot(*view, "research-narrow.png"sv);
    run(*view, R"JS(
        $("suggestions").querySelector("input").click();
        $("follow").click();
        await until(() => !$("plan").hidden && !$("start").disabled, "review reference");
        expect($("queue").children.length===1 && $("queue").textContent.includes("https://"), "extra source");
        expect(document.documentElement.scrollWidth <= innerWidth,"review width");
    )JS"sv);
    EXPECT_EQ(session->reads, 3u);
    run(*view, R"JS(
        $("start").click();
        await until(() => !$("stop").hidden,"start followup");
        $("stop").click();
        await until(() => !$("brief").hidden && $("outcome").textContent==="Stopped","stop");
        expect($("visits").children.length===2 && $("evidence").children.length===2,"previous evidence lost");
        $("reset").click();
        $("fresh").click();
        await until(() => !$("editor").hidden && !$("goal").value,"new brief");
        expect(!$("evidence").textContent && !$("chosen").textContent, "old content still present");
        expect(document.documentElement.scrollWidth <= innerWidth,"editor mobile width");
    )JS"sv);
    EXPECT_EQ(session->cancelled, 2u);
    screenshot(*view, "research-mobile.png"sv);
    run(*view, R"JS(
        $("goal").value="How do spring tides affect coastal habitats?";
        $("goal").dispatchEvent(new Event("input"));
        $("openTabs").click();
        await until(() => $("picker").open, "routine picker");
        $("tabList").querySelector("input").click();
        $("pick").click();
        $("openLinks").click();
        $("addresses").value="https://guide.test/shore";
        $("add").click();
        $("review").click();
        await until(() => !$("plan").hidden && !$("start").disabled, "routine review");
        $("start").click();
        await until(() => !$("pause").hidden, "test the routine");
    )JS"sv);
    VERIFY(session->pending.has_value());
    session->advance_one();
    session->advance_one();
    run(*view, R"JS(
        await until(() => !$("brief").hidden && !$("saveRoutine").hidden, "successful plan");
        $("saveRoutine").click();
        $("routineName").value = "Shoreline watch";
        $("remind").click();
        $("reminderTime").value = "99:90";
        $("commitRoutine").click();
        await until(() => !$("routineError").hidden && !$("commitRoutine").disabled, "invalid time");
        $("reminderTime").value = "08:30";
        $("routineError").hidden = true;
        expect($("week").querySelectorAll('[aria-pressed=true]').length === 5,"wrong week");
        expect($("routineEditor").scrollWidth <= $("routineEditor").clientWidth,"mobile editor width");
    )JS"sv);
    screenshot(*view, "routine-edit.png"sv);
    run(*view, R"JS(
        $("commitRoutine").click();
        await until(() => !$("routineEditor").open && !$("runSummary").hidden, "saved");
        expect($("runSummary").textContent.includes("Shoreline watch") && $("saveRoutine").hidden,"duplicate save");
    )JS"sv);
    load(*view, "about:blank"sv);
    load(*view, "about:research?view=routines"sv);
    run(*view, R"JS(
        await until(() => $("library").open && $("routineList").querySelector(".loadRoutine"), "reopen library");
        $("routineList").querySelector("summary").click();
        expect($("routineList").textContent.includes("Shoreline watch"), "missing routine");
        expect($("routineList").textContent.includes("Open tab") && $("routineList").textContent.includes("Web link"), "lost kind");
        expect(!$("routineList").textContent.includes("Periwinkles"),"stored page content");
        expect($("library").scrollWidth <= $("library").clientWidth,"mobile library width");
    )JS"sv);
    screenshot(*view, "routine-mobile.png"sv);
    run(*view, R"JS(
        $("closeLibrary").click();
        expect(!$("library").open,"close library");
    )JS"sv);
    Epoch::broadcast_event("research:openLibrary"sv, JsonObject {});
    run(*view, R"JS(
        await until(() => $("library").open, "invoke routines again");
    )JS"sv);
    EXPECT_EQ(session->reads, 0u);
    EXPECT_EQ(session->lists, 0u);
    session->activated = true;
    view->reset_viewport_size({ 1280, 820 });
    run(*view, R"JS(
        await until(() => innerWidth===1280,"desktop layout");
        $("routineList").querySelector(".editRoutine").click();
        expect($("routineEditor").open && $("reminderTime").value==="08:30" && !$("paused").checked,"reminder settings");
        $("paused").click();
        $("commitRoutine").click();
        await until(() => $("routineList").textContent.includes("Reminders paused"),"pause schedule");
        $("routineList").querySelector("summary").click();
    )JS"sv);
    screenshot(*view, "routine-library.png"sv);
    run(*view, R"JS(
        $("routineList").querySelector(".loadRoutine").click();
        await until(() => !$("library").open && !$("plan").hidden, "prepare routine");
        expect($("stage").textContent.includes("Shoreline watch"),"lost label");
        expect($("queue").children.length===2 && $("queue").textContent.includes("Open tab") && $("queue").textContent.includes("Web link"),"changed plan");
    )JS"sv);
    EXPECT_EQ(session->lists, 1u);
    EXPECT_EQ(session->reads, 0u);
    run(*view, R"JS(
        $("start").click();
        await until(() => !$("pause").hidden, "repeat reviewed plan");
    )JS"sv);
    VERIFY(session->pending.has_value());
    EXPECT_EQ(session->pending->get_integer<u64>("view"sv).value_or(0), 101u);
    session->advance_one();
    session->advance_one();
    run(*view, R"JS(
        await until(() => !$("brief").hidden && $("evidence").querySelectorAll(".delta").length===2, "repeat report");
        expect(!$("evidence").querySelector(".changed") && $("runSummary").textContent.includes("unchanged"),"false difference");
    )JS"sv);
    EXPECT_EQ(session->reads, 2u);
    screenshot(*view, "routine-repeat.png"sv);
    run(*view, R"JS(
        $("routines").click();
        await until(() => $("library").open, "routine list");
        $("routineList").querySelector(".editRoutine").click();
        $("deleteRoutine").click();
        expect($("routineConfirm").open,"delete confirmation");
        $("confirmRepeat").click();
        await until(() => $("library").open && $("routineList").querySelector(".empty"),"delete routine");
    )JS"sv);
    is_private = true;
    load(*view, "about:blank"sv);
    load(*view, "about:research"sv);
    run(*view, R"JS(
        await until(() => !$("unavailable").hidden && $("reason").textContent.includes("private"),"private window");
        expect($("editor").hidden && $("brief").hidden,"private content");
    )JS"sv);
    EXPECT_EQ(session->lists, 0u);
    EXPECT_EQ(session->reads, 0u);
    view->on_title_change = {};
    WebView::ApplicationWebUI::set_callbacks({});
}
