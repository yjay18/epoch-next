/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <Epoch/SpacesBridge.h>

using namespace Epoch::TestPage;

namespace {

class Fixture final : public Epoch::SpacesBridge {
public:
    AK_ALLOC_WITH_KMALLOC;

    Fixture(u64 page, bool is_private)
        : SpacesBridge(is_private)
        , m_page(page)
    {
    }

    bool active { false };
    size_t captures { 0 };
    size_t opens { 0 };

private:
    virtual bool take_activation() override { return active; }
    virtual void send(String const& name, JsonValue const& payload) override
    {
        EXPECT(!payload.serialized().contains("hidden-secret"sv));
        if (auto* ui = WebView::ApplicationWebUI::find(m_page))
            ui->send_to_page(name, payload);
    }
    virtual Optional<JsonObject> window_tabs() override
    {
        ++captures;
        return MUST(JsonValue::from_string(R"JSON({"tabs":[
            {"url":"https://maps.test/west","title":"Rota Vicentina · coastal map","pinned":true},
            {"url":"https://parks.test/portugal","title":"Peneda National Park","active":true},
            {"url":"https://trails.test/cedar-hill","title":"Cedar Hill walking trails"},
            {"url":"https://islands.test/berlenga","title":"Berlenga Grande and the Berlengas"},
            {"url":"https://museum.test/visit","title":"Porto City Museum · visitor guide"},
            {"url":"https://radio.test/archive","title":"<img src=x onerror=alert(1)>"},
            {"url":"https://maps.test/west","title":"Duplicate page"},
            {"url":"https://t.test/?access_token=hidden-secret"},
            {"url":"file:///hidden-secret"},
            {"url":"about:spaces"}
        ]})JSON"sv)).as_object();
    }

    virtual bool is_open(JsonObject const&) override { return opens > 0; }

    virtual bool open_space(JsonObject const& space) override
    {
        auto pages = space.get_object("pages"sv);
        EXPECT(pages.has_value());
        EXPECT_EQ(pages->get_integer<u64>("focus"sv).value_or(99), 2u);
        EXPECT_EQ(pages->get_array("tabs"sv)->size(), 5u);
        ++opens;
        return true;
    }

    u64 m_page;
};

}

TEST_CASE(spaces_are_native_previews_with_revisions_and_a_lazy_starting_tab)
{
    Test::HeadlessTestEnvironment environment { "TestEpochSpaces"sv, 85 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Fixture> session;
    bool is_private = false;
    WebView::WebUI::add_application_page("spaces"_string, "Spaces"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session)
                session = make<Fixture>(page, is_private);
            session->receive(name, data);
        },
        .on_close = [&](u64) { session.clear(); },
    });
    auto view = make_view();
    load(*view, "about:spaces"sv);
    run(*view, R"(
        await until(() => $("title").textContent === "Save your first space", "initial view");
        const ids = [...document.querySelectorAll("[id]")].map(e => e.id);
        expect(new Set(ids).size === ids.length, "duplicate control ID");
        for (const method of ["spaces:preview", "spaces:blank", "spaces:prepareEditor", "spaces:identity", "spaces:collect", "spaces:open", "spaces:save", "docs:list", "chat:state"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused = true; }
            expect(refused, "native action exposed " + method);
        }
        $("create").click();
        await until(() => $("notice").textContent.includes("button"), "unactivated capture");
    )"sv);
    VERIFY(session);
    EXPECT_EQ(session->captures, 0u);
    session->active = true;
    run(*view, R"(
        window.newSpace = async (name, color) => {
            $("create").click();
            await until(() => $("editor").open, "editor");
            expect($("choices").children.length === 6 && !$("choices").querySelector("img"), "unsafe or duplicate tabs");
            $("name").value = name;
            $("name").dispatchEvent(new Event("input"));
            document.querySelector('#colors [data-color="' + color + '"]').click();
            $("choices").lastElementChild.querySelector("input").click();
            $("choices").children[2].querySelector("button").click();
            $("save").click();
            await until(() => !$("editor").open && $("title").textContent === name, "save " + name + " " + $("feedback").textContent);
            await sleep(50);
        };
        await newSpace("Weekend reading", "amber");
        await newSpace("Studio", "violet");
        await newSpace("North of Portugal", "moss");
        expect($("pages").children.length === 5 && $("list").children.length === 3, "list count");
        expect($("pages").children[2].textContent.includes("Opens first"), "chosen focus");
        expect($("pages").children[0].querySelector('[aria-label="Pinned"]'), "pin");
    )"sv);
    EXPECT_EQ(session->captures, 3u);
    EXPECT_EQ(session->opens, 0u);
    screenshot(*view, "spaces.png"sv);
    run(*view, R"(
        $("open").click();
        await until(() => $("open").textContent.includes("Switch"), "open did not mark live");
        $("query").value = "studio";
        $("query").dispatchEvent(new Event("input"));
        await until(() => $("title").textContent === "Studio" && $("list").children.length === 1, "search");
        $("note").click();
        await until(() => $("notice").querySelector("a")?.href.includes("about:notes?id="), "note");
        $("query").value = "";
        $("query").dispatchEvent(new Event("input"));
        await until(() => $("list").children.length === 3, "clear search");
        $("edit").click();
        await until(() => $("editor").open, "editing");
        $("name").value = "Studio visits";
        $("name").dispatchEvent(new Event("input"));
        $("choices").firstElementChild.querySelector("input").click();
        expect(!$("save").disabled, "valid edit");
    )"sv);
    EXPECT_EQ(session->opens, 1u);
    screenshot(*view, "spaces-edit.png"sv);
    run(*view, R"(
        $("save").click();
        await until(() => !$("editor").open && $("title").textContent === "Studio visits", "edit saved");
        expect($("pages").children.length === 4, "failed to drop page");
        $("remove").click();
        await until(() => $("confirm").open, "confirm delete");
        $("erase").click();
        await until(() => $("list").children.length === 2 && $("title").textContent === "North of Portugal", "delete saved space");
    )"sv);
    view->reset_viewport_size({ 390, 740 });
    run(*view, R"(
        await until(() => innerWidth === 390, "mobile width");
        expect(document.documentElement.scrollWidth <= 390 && $("canvas").scrollWidth <= 390, "mobile overflow");
        expect($("pages").firstElementChild.getBoundingClientRect().right <= innerWidth, "page link clipped");
    )"sv);
    screenshot(*view, "spaces-narrow.png"sv);
    run(*view, R"(
        $("edit").click();
        await until(() => $("editor").open, "narrow editor");
        $("replace").click();
        await until(() => $("choices").children.length === 6, "replace from window");
        expect($("save").getBoundingClientRect().bottom <= innerHeight && $("editor").scrollWidth <= innerWidth, "save clipped");
        $("cancel").click();
        await until(() => !$("editor").open, "cancel");
        expect($("pages").children.length === 5, "cancel mutated space");
    )"sv);
    auto captures = session->captures;
    run(*view, R"(
        let refused = false;
        try { await epoch.invoke("spaces:prepareEditor", {edit:"new", query:"Anything"}); } catch { refused = true; }
        expect(refused, "native-only editor exposed");
        $("blank").click();
        await until(() => $("editor").open, "blank editor");
        expect($("choices").children.length === 0 && $("all").hidden, "blank captured tabs");
        expect($("save").disabled, "empty name");
        $("name").value = "North of Portugal";
        $("name").dispatchEvent(new Event("input"));
        $("save").click();
        await until(() => $("feedback").textContent.includes("already"), "duplicate name");
        $("name").value = "New York";
        $("name").dispatchEvent(new Event("input"));
        expect(!$("save").disabled && !$("replace").hidden, "blank space is editable");
        expect($("blank").getBoundingClientRect().right < $("create").getBoundingClientRect().left, "blank button overlap");
        expect($("editor").scrollWidth <= innerWidth, "blank editor overflow");
    )"sv);
    screenshot(*view, "spaces-blank.png"sv);
    run(*view, R"(
        $("save").click();
        await until(() => !$("editor").open && $("title").textContent === "New York", "save blank space");
        expect(!$("pages").children.length && $("note").hidden && !$("open").hidden, "blank page actions");
        expect($("count").textContent.includes("Home"), "blank start page");
        $("edit").click();
        await until(() => $("editor").open, "edit existing blank");
        expect($("name").value === "New York" && !$("save").disabled, "existing blank");
        $("cancel").click();
    )"sv);
    EXPECT_EQ(session->captures, captures);
    run(*view, R"(
        $("edit").click();
        await until(() => $("editor").open, "edit blank");
        $("cancel").click();
        $("edit").click();
        await sleep(50);
        $("replace").click();
        await until(() => $("choices").children.length === 6, "select pages");
        $("save").click();
        await until(() => !$("editor").open && $("pages").children.length === 6, "add pages");
        expect(!$("note").hidden && $("title").textContent === "New York", "links available");
    )"sv);
    EXPECT_EQ(session->captures, captures + 1);
    load(*view, "about:blank"sv);
    is_private = true;
    load(*view, "about:spaces"sv);
    run(*view, R"(
        await until(() => $("subtitle").textContent.includes("private windows"), "private denial");
        expect($("blank").disabled && $("create").disabled && !$("list").children.length && $("content").hidden, "private data");
    )"sv);
    EXPECT_EQ(session->opens, 0u);
    EXPECT_EQ(session->captures, 0u);
}
