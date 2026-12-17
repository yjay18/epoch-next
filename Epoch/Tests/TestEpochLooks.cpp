/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <Epoch/LooksBridge.h>

using namespace Epoch::TestPage;

TEST_CASE(looks_preview_apply_import_undo_and_private_denial)
{
    Test::HeadlessTestEnvironment environment { "TestEpochLooks"sv, 85 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Epoch::LooksBridge> session;
    bool is_private = false;
    bool activated = false;
    int refreshes = 0;
    WebView::WebUI::add_application_page("looks"_string, "Looks"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session) {
                auto refresh = [page, &refreshes] {
                    ++refreshes;
                    auto reply = Epoch::answer("looks:frame"sv);
                    VERIFY(reply.has_value() && reply->is_object());
                    auto const& frame = reply->as_object();
                    JsonValue value;
                    if (frame.get_bool("active"sv).value_or(false)) {
                        auto mode = frame.get_string("mode"sv).value_or(String {});
                        value = frame.get_object("colors"sv)->get_object(mode == "dark"sv ? "dark"sv : "light"sv).value();
                    }
                    if (auto* ui = WebView::ApplicationWebUI::find(page))
                        ui->send_to_page("epoch:appearance"_string, value);
                };
                session = make<Epoch::LooksBridge>(is_private, [&] { return activated; }, [page](String const& message, JsonValue const& payload) {
                    if (auto* ui = WebView::ApplicationWebUI::find(page))
                        ui->send_to_page(message, payload);
                }, move(refresh));
            }
            session->receive(name, data); },
        .on_close = [&](u64) { session.clear(); },
    });
    auto view = make_view();
    load(*view, "about:looks"sv);
    run(*view, R"JS(
        await until(() => $("looks").children.length === 5 && $("scene").dataset.mode, "starter collection");
        const ids = [...document.querySelectorAll("[id]")].map(e => e.id);
        expect(new Set(ids).size === ids.length, "duplicate control ID");
        expect($("undo").hidden && $("reset").hidden && $("remove").hidden, "default appearance");
        expect($("apply").getBoundingClientRect().bottom < innerHeight, "apply clipped");
        for (const method of ["looks:frame","looks:apply","looks:install","looks:undo","chat:state","docs:list"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused = true; }
            expect(refused, "native action exposed " + method);
        }
        $("mode").querySelector("[value=light]").click();
    )JS"sv);
    screenshot(*view, "looks.png"sv);
    run(*view, R"JS(
        $("looks").querySelector("[data-id=instrument]").click();
        $("mode").querySelector("[value=dark]").click();
        $("accents").children[2].click();
        $("tints").children[4].click();
        $("strength").value = 14;
        $("strength").dispatchEvent(new Event("input"));
        await until(() => $("scene").style.getPropertyValue("--preview-accent") === "#e7a222", "gold preview");
        expect($("name").textContent === "Instrument" && $("amount").textContent === "14%", "tint");
        expect($("scene").dataset.mode === "dark" && !document.documentElement.dataset.epochScheme, "preview changed application");
        $("apply").click();
        await until(() => $("status").textContent.includes("control"), "no activation");
        expect($("reset").hidden && $("current").textContent === "Preview", "unauthorized apply");
    )JS"sv);
    EXPECT_EQ(refreshes, 0);
    activated = true;
    run(*view, R"JS(
        $("apply").click();
        await until(() => $("apply").textContent === "Applied" && !($("undo").hidden) && document.documentElement.dataset.epochScheme === "dark", "applied");
        await until(() => getComputedStyle(document.body).backgroundColor !== "rgb(247, 245, 239)" && document.documentElement.dataset.epochLook === "looks", "app sheet");
        expect($("apply").disabled && !$("reset").hidden, "applied state");
        expect(document.documentElement.style.getPropertyValue("--epoch-bg") === $("scene").style.getPropertyValue("--preview-bg"), "frame match");
    )JS"sv);
    EXPECT_EQ(refreshes, 1);
    screenshot(*view, "looks-dark.png"sv);
    run(*view, R"JS(
        $("original").click();
        await until(() => $("amount").textContent === "0%" && !$("apply").disabled, "original colors");
        $("undo").click();
        await until(() => $("undo").hidden && $("reset").hidden && !document.documentElement.dataset.epochLook, "undo");
        $("import").click();
        $("importName").value = "<img onerror=alert(1)>";
        $("tokens").value = '{"color-scheme":"dark","bg":"url(bad)"}';
        $("install").click();
        await until(() => !$("error").hidden, "invalid color denied");
        expect($("importer").open && $("looks").children.length === 5, "invalid tokens applied");
        $("tokens").value = JSON.stringify({"color-scheme":"light",bg:"#f4f4ff",panel:"#ffffff",fg:"#1e1833",muted:"#333333",accent:"#7651ea",warn:"#ff3c32",sans:"url(bad)",script:"alert(1)"},null,2);
        $("install").click();
        await until(() => !$("importer").open && $("looks").children.length === 6, "local look");
        expect($("name").textContent.startsWith("<img") && !document.querySelector("img") && !$("remove").hidden, "unsafe name");
        expect(!$("apply").disabled && $("reset").hidden, "install activated look");
        $("mode").querySelector("[value=light]").click();
        expect($("scene").style.getPropertyValue("--preview-bg")==="#f4f4ff", "imported surface");
        $("apply").click();
        await until(() => document.documentElement.dataset.epochScheme==="light" && !$("reset").hidden, "apply custom");
        $("remove").click();
        expect($("removeDialog").open && $("removeInfo").textContent.includes("default"), "confirm removal");
        $("keep").click();
        $("remove").click();
        $("confirm").click();
        await until(() => !$("removeDialog").open && $("looks").children.length === 5 && $("reset").hidden, "remove custom");
        $("undo").click();
        await until(() => $("looks").children.length === 6 && $("name").textContent.startsWith("<img"), "restore removed");
        $("reset").click();
        await until(() => $("reset").hidden && $("looks").children.length === 6, "restore default");
    )JS"sv);
    EXPECT_EQ(refreshes, 7);
    run(*view, R"JS(
        $("looks").querySelector("[data-id=instrument]").click();
        $("mode").querySelector("[value=schedule]").click();
        await until(() => !$("schedule").hidden && $("times").children.length === 2, "time controls");
        const [day, night] = $("times").children;
        expect(day.querySelector("input").value === "07:00" && night.querySelector("input").value === "19:00", "day and night");
        expect(document.querySelector(".palette").hidden && $("original").hidden, "only show relevant controls");
        const themes = night.querySelector("select");
        themes.value = "ink";
        themes.dispatchEvent(new Event("change"));
        await until(() => $("scene").dataset.mode === "dark" &&
            $("scene").style.getPropertyValue("--preview-bg") === "#121212" && !$("apply").disabled, "night preview");
        expect(!document.documentElement.dataset.epochScheme, "draft applies only in preview");
        day.querySelector(".peek").click();
        expect($("scene").dataset.mode === "light" && $("time-preview").textContent.includes("Instrument"), "inspect another time");
        $("addTime").click();
        const noon = $("times").lastElementChild;
        const at = noon.querySelector("input");
        at.value = "19:00";
        at.dispatchEvent(new Event("input"));
        await until(() => $("time-error").textContent.includes("different time") && $("apply").disabled, "duplicate times");
        at.value = "12:15";
        at.dispatchEvent(new Event("input"));
        const theme = noon.querySelector("select");
        theme.value = "smoked";
        theme.dispatchEvent(new Event("change"));
        await until(() => $("time-error").hidden && !$("apply").disabled, "repaired time");
        noon.querySelector(".tone").click();
        await until(() => $("scene").dataset.mode === "dark" && !$("apply").disabled, "custom dark");
        $("now").click();
        expect($("now").hidden && $("time-preview").textContent.startsWith("Now"), "now preview");
        $("times").children[1].querySelector(".peek").click();
        expect($("time-preview").textContent === "19:00 · Ink", "evening");
        expect($("apply").getBoundingClientRect().bottom < innerHeight, "three-times controls");
    )JS"sv);
    screenshot(*view, "looks-times.png"sv);
    EXPECT_EQ(refreshes, 7);
    run(*view, R"JS(
        $("apply").click();
        await until(() => $("apply").textContent === "Applied" && document.documentElement.dataset.epochScheme, "save timeline");
        expect($("times").querySelectorAll(".live").length === 1, "one active rule");
        expect($("times").children[1].querySelector("select").value === "ink", "named night look");
        expect($("times").children[2].querySelector("input").value === "12:15", "third switch persisted");
        expect(document.documentElement.style.getPropertyValue("--epoch-bg") === $("scene").style.getPropertyValue("--preview-bg"), "runtime palette matches preview");
    )JS"sv);
    EXPECT_EQ(refreshes, 8);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 390, 740 });
    load(*view, "about:looks"sv);
    run(*view, R"JS(
        await until(() => $("looks").children.length === 6, "persisted");
        await until(() => $("times").children.length === 3 && !$("schedule").hidden, "persisted schedule");
        expect(document.documentElement.scrollWidth <= innerWidth &&
            $("times").lastElementChild.querySelector(".erase").getBoundingClientRect().right <= innerWidth, "time editor fits");
        $("times").lastElementChild.querySelector(".erase").click();
        await until(() => $("times").children.length === 2 && !$("apply").disabled, "remove time");
        $("times").children[0].querySelector(".peek").click();
    )JS"sv);
    screenshot(*view, "looks-times-narrow.png"sv);
    run(*view, R"JS(
        $("undo").click();
        await until(() => $("reset").hidden && $("schedule").hidden && !$("original").hidden, "undo schedule");
        $("looks").querySelector("[data-id=phosphor]").click();
        $("mode").querySelector("[value=dark]").click();
        await sleep(120);
        expect(document.documentElement.scrollWidth <= innerWidth, "narrow overflow");
        expect($("tints").lastElementChild.getBoundingClientRect().right <= innerWidth, "picker clipped");
        expect($("apply").getBoundingClientRect().bottom < innerHeight, "apply clipped");
    )JS"sv);
    screenshot(*view, "looks-narrow.png"sv);
    run(*view, R"JS(
        $("import").click();
        expect($("importer").open && $("install").getBoundingClientRect().right <= innerWidth, "import clipped");
    )JS"sv);
    screenshot(*view, "looks-import.png"sv);
    load(*view, "about:blank"sv);
    is_private = true;
    load(*view, "about:looks"sv);
    run(*view, R"JS(
        await until(() => $("status").textContent.includes("regular window"), "private denial");
        expect($("workspace").hidden && $("import").disabled && !$("looks").children.length, "private data");
    )JS"sv);
}
