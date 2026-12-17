/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <AK/JsonArray.h>
#include <Epoch/CompareBridge.h>

using namespace Epoch::TestPage;

namespace {

class Fixture final : public Epoch::CompareBridge {
public:
    AK_ALLOC_WITH_KMALLOC;
    Fixture(u64 page, bool is_private)
        : CompareBridge(page, is_private)
        , m_page(page)
    {
    }

    bool active { false };
    bool hold { false };
    size_t captures { 0 };
    size_t lists { 0 };
    bool offer { false };
    Optional<JsonObject> held;
    Optional<String> chat_token;

    void resume()
    {
        hold = false;
        finish_read(held.release_value());
    }

private:
    virtual bool take_activation() override { return active; }
    virtual void send(String const& name, JsonValue const& payload) override
    {
        auto text = payload.serialized();
        EXPECT(!text.contains("hidden-secret"sv));
        EXPECT(!text.contains("never-picked"sv));
        EXPECT(!text.contains("\"view\":"sv));
        EXPECT(!text.contains("\"step\":"sv));
        if (chat_token.has_value())
            EXPECT(!text.contains(chat_token->bytes_as_string_view()));
        if (auto* ui = WebView::ApplicationWebUI::find(m_page))
            ui->send_to_page(name, payload);
    }
    virtual Optional<JsonObject> selected_tabs() override
    {
        if (!offer)
            return {};
        offer = false;
        return MUST(JsonValue::from_string(R"JSON({"tabs":[
            {"view":101,"title":"Island Explorer · Berlenga Grande","url":"https://island.test/ferry"},
            {"view":102,"title":"Western Passage","url":"https://west.test/sailings"}
        ]})JSON"sv))
            .as_object();
    }
    virtual Optional<JsonObject> window_tabs() override
    {
        ++lists;
        return MUST(JsonValue::from_string(R"JSON({"tabs":[
            {"view":101,"title":"Island Explorer · Berlenga Grande","url":"https://island.test/ferry"},
            {"view":102,"title":"Western Passage","url":"https://west.test/sailings"},
            {"view":103,"title":"Porto Bay Day Trips","url":"https://bay.test/tours"},
            {"view":104,"title":"Coast map","url":"https://maps.test/never-picked"},
            {"view":105,"title":"<img src=x onerror=alert(1)>","url":"https://sample.test/never-picked"},
            {"view":106,"title":"Private","url":"https://closed.test/?token=hidden-secret"},
            {"view":107,"title":"Private","url":"file:///hidden-secret"}
        ],"omitted":2})JSON"sv))
            .as_object();
    }
    virtual bool open_chat(String const& token) override
    {
        chat_token = token;
        return true;
    }
    virtual void read_tab(JsonObject next) override
    {
        ++captures;
        if (hold) {
            held = move(next);
            return;
        }
        finish_read(move(next));
    }
    void finish_read(JsonObject next)
    {
        auto view = next.get_u64("view"sv).value();
        auto blocks = MUST(JsonValue::from_string(R"JSON([
            [[2,"text","The summer fare is €32 return from Peniche. A bus connection from Porto is available for an extra €9."],
             [2,"text","Bikes travel for €7 each way. Reserve one of the ten deck spaces when you book your ticket."],
             [2,"text","Check in at least 30 minutes before sailing. The crossing takes about 40 minutes."],
             [2,"text","Bring a jacket for the upper deck."]],
            [[2,"text","An adult return fare from Nazaré starts at €38. Children under five travel free."],
             [2,"text","The direct crossing takes 35 minutes. In the afternoon, a longer route passes beneath the cliffs of Cabo Carvoeiro."],
             [2,"text","Bikes are accepted on the first sailing only, subject to space."]],
            [[2,"text","The full-day excursion includes a walking tour. The fare is €56 for adults and €34 for students."],
             [2,"text","Bikes are available for hire on the island. Private bicycles cannot be carried."],
             [2,"text","The outward crossing from Porto takes 90 minutes in fair conditions."]]
        ])JSON"sv));
        VERIFY(view >= 101 && view <= 103);
        JsonObject capture;
        capture.set("url"sv, next.get_string("url"sv).value());
        capture.set("blocks"sv, blocks.as_array().at(view - 101));
        ready(move(next), capture.serialized());
    }
    u64 m_page;
};

}

TEST_CASE(compare_selected_tabs_locally_and_review_only_these_excerpts)
{
    Test::HeadlessTestEnvironment environment { "TestEpochCompare"sv, 85 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Fixture> session;
    bool is_private = false;
    bool offer = false;
    WebView::WebUI::add_application_page("compare"_string, "Compare tabs"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session) {
                session = make<Fixture>(page, is_private);
                session->offer = offer;
            }
            session->receive(name, data); },
        .on_close = [&](u64) { session.clear(); },
    });
    auto view = make_view();
    load(*view, "about:compare"sv);
    run(*view, R"JS(
        await until(() => !$("welcome").hidden, "comparison ready");
        for (const method of ["compare:list","compare:begin","compare:step","compare:chat","compare:note","chat:capture","spaces:list","docs:create"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused = true; }
            expect(refused, "native action exposed " + method);
        }
    )JS"sv);
    screenshot(*view, "compare-start.png"sv);
    EXPECT_EQ(session->lists, 0u);
    session->active = true;
    session->hold = true;
    run(*view, R"JS(
        $("begin").click();
        await until(() => $("picker").open && !$("filter").disabled, "choose");
        window.select = i => $("choices").querySelectorAll("input")[i].click();
        expect($("choices").children.length === 5 && $("omitted").textContent.includes("4"),"filtered candidates");
        expect(!$("choices").querySelector("img"),"unsafe title");
        select(0); select(1); select(2); select(3);
        expect($("choices").querySelectorAll("input")[4].disabled, "four max");
        select(3);
        $("topic").value = "fare, bikes, crossing";
    )JS"sv);
    screenshot(*view, "compare-picker.png"sv);
    run(*view, R"JS(
        $("run").click();
        await until(() => $("count").textContent === "Reading 1 of 3","step event");
        $("cancel").click();
        await until(() => !$("picker").open && !$("begin").disabled, "stop");
    )JS"sv);
    VERIFY(session->held.has_value());
    session->resume();
    EXPECT_EQ(session->captures, 1u);
    run(*view, R"JS(
        expect($("results").hidden,"late capture after cancellation");
        $("begin").click();
        await until(() => $("picker").open && !$("filter").disabled, "reopen");
        select(0); select(1);
        $("filter").value = "porto";
        $("filter").dispatchEvent(new Event("input"));
        expect($("choices").children.length === 1,"filter by title");
        select(0);
        $("topic").value = "fare, bikes, crossing";
        $("run").click();
        await until(() => !$("results").hidden && !$("note").disabled,"compare");
        expect($("chat").hidden && !$("picker").open,"chat is off");
        expect($("columnsView").querySelectorAll("article").length === 3 && $("columnsView").querySelectorAll("mark").length === 9,"exact matches");
        expect($("columnsView").querySelector(".caption a").href.includes("#:~:text="),"source link");
        expect(!$("columnsView").textContent.includes("jacket"), "off-topic content");
        $("columnsView").querySelector("input").click();
    )JS"sv);
    EXPECT_EQ(session->captures, 4u);
    JsonObject settings;
    settings.set("enabled"sv, true);
    auto enabled = Epoch::answer("chat:enable"sv, move(settings));
    VERIFY(enabled.has_value() && enabled->as_object().get_bool("ok"sv).value_or(false));
    run(*view, R"JS(
        await until(() => !$("chat").hidden && !$("chat").disabled, "opt in");
        expect($("summary").textContent === "8 of 9 passages selected","selection");
        const columns = [...document.querySelectorAll("article")];
        for (const column of columns)
            expect([...column.querySelectorAll("mark")].map(e => e.textContent.toLowerCase()).join(",") === "fare,bikes,crossing","topic order");
        expect(columns.every(e => e.getBoundingClientRect().top === columns[0].getBoundingClientRect().top), "columns side by side");
        expect(document.documentElement.scrollWidth <= innerWidth,"desktop overflow");
    )JS"sv);
    screenshot(*view, "compare.png"sv);
    run(*view, R"JS(
        $("chat").click();
        await until(() => !$("chat").disabled,"chat handoff");
        $("note").click();
        await until(() => $("notice").querySelector("a"),"note");
        $("query").value = "jacket";
        $("find").click();
        await until(() => $("summary").textContent === "1 of 1 passages selected","refine in memory");
        expect($("chat").disabled && !$("note").disabled,"insufficient sources");
        $("all").click();
        expect($("note").disabled, "empty selection");
        $("reset").click();
        await until(() => $("summary").textContent === "10 of 10 passages selected","reset");
    )JS"sv);
    EXPECT_EQ(session->captures, 4u);
    VERIFY(session->chat_token.has_value());
    JsonObject fields;
    fields.set("id"sv, session->chat_token.value());
    auto attached = Epoch::answer("chat:inspect"sv, fields);
    VERIFY(attached.has_value());
    auto text = attached->as_object().get_object("context"sv)->get_string("text"sv).value();
    EXPECT(text.contains("west.test"sv));
    EXPECT(!text.contains("jacket"sv));
    EXPECT(!text.contains("€32"sv));
    EXPECT(!text.contains("https:"sv));
    view->reset_viewport_size({ 390, 740 });
    run(*view, R"JS(
        await until(() => innerWidth === 390,"narrow screen");
        expect(document.documentElement.scrollWidth <= innerWidth,"narrow overflow");
        expect($("chat").getBoundingClientRect().right <= innerWidth,"chat clipped");
        $("choose").click();
        await until(() => $("picker").open && !$("filter").disabled, "mobile picker");
        expect($("run").getBoundingClientRect().bottom <= innerHeight && $("picker").scrollWidth <= innerWidth,"picker clipped");
        $("cancel").click();
        window.scrollTo(0,0);
    )JS"sv);
    screenshot(*view, "compare-narrow.png"sv);
    run(*view, R"JS(
        $("clear").click();
        await until(() => !$("welcome").hidden && !$("columnsView").children.length,"clear");
    )JS"sv);
    load(*view, "about:blank"sv);
    offer = true;
    load(*view, "about:compare"sv);
    run(*view, R"JS(
        await until(() => $("picker").open && !$("run").disabled, "prefilled by native strip");
        expect($("choices").children.length === 2 && $("choices").querySelectorAll(":checked").length === 2,"picked tabs only");
        expect(!$("choices").textContent.includes("Porto") && !$("choices").textContent.includes("/ferry"), "unpicked tab or address");
        expect(!(await epoch.invoke("compare:status")).offer, "offer consumed once");
        $("run").click();
        await until(() => !$("feedback").hidden && $("feedback").textContent.includes("button"),"preselection cannot read");
    )JS"sv);
    EXPECT_EQ(session->lists, 0u);
    EXPECT_EQ(session->captures, 0u);
    session->active = true;
    run(*view, R"JS(
        $("run").click();
        await until(() => !$("results").hidden && $("columnsView").children.length === 2, "explicitly read the two checked tabs");
    )JS"sv);
    EXPECT_EQ(session->captures, 2u);
    load(*view, "about:blank"sv);
    is_private = true;
    load(*view, "about:compare"sv);
    run(*view, R"JS(
        await until(() => $("error").textContent.includes("private windows"),"private denial");
        expect($("results").hidden && $("welcome").hidden && !$("choices").children.length,"private sources");
    )JS"sv);
    EXPECT_EQ(session->lists, 0u);
}
