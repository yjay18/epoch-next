/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "PageTest.h"
#include <Dot/LooksBridge.h>

using namespace Dot::TestPage;

TEST_CASE(looks_preview_apply_import_undo_and_private_denial)
{
    Test::HeadlessTestEnvironment environment { "TestDotLooks"sv, 85 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Dot::LooksBridge> session;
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
                    auto reply = Dot::answer("looks:frame"sv);
                    VERIFY(reply.has_value() && reply->is_object());
                    auto const& frame = reply->as_object();
                    JsonValue value;
                    if (frame.get_bool("active"sv).value_or(false)) {
                        auto mode = frame.get_string("mode"sv).value_or(String {});
                        value = frame.get_object("colors"sv)->get_object(mode == "dark"sv ? "dark"sv : "light"sv).value();
                    }
                    if (auto* ui = WebView::ApplicationWebUI::find(page))
                        ui->send_to_page("dot:appearance"_string, value);
                };
                session = make<Dot::LooksBridge>(is_private, [&] { return activated; }, [page](String const& message, JsonValue const& payload) {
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
            try { await dot.invoke(method, {}); } catch { refused = true; }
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
        expect($("scene").dataset.mode === "dark" && !document.documentElement.dataset.dotScheme, "preview changed application");
        $("apply").click();
        await until(() => $("status").textContent.includes("control"), "no activation");
        expect($("reset").hidden && $("current").textContent === "Preview", "unauthorized apply");
    )JS"sv);
    EXPECT_EQ(refreshes, 0);
    activated = true;
    run(*view, R"JS(
        $("apply").click();
        await until(() => $("apply").textContent === "Applied" && !($("undo").hidden) && document.documentElement.dataset.dotScheme === "dark", "applied");
        await until(() => getComputedStyle(document.body).backgroundColor !== "rgb(247, 245, 239)" && document.documentElement.dataset.dotLook === "looks", "app sheet");
        expect($("apply").disabled && !$("reset").hidden, "applied state");
        expect(document.documentElement.style.getPropertyValue("--dot-bg") === $("scene").style.getPropertyValue("--preview-bg"), "frame match");
    )JS"sv);
    EXPECT_EQ(refreshes, 1);
    screenshot(*view, "looks-dark.png"sv);
    run(*view, R"JS(
        $("original").click();
        await until(() => $("amount").textContent === "0%" && !$("apply").disabled, "original colors");
        $("undo").click();
        await until(() => $("undo").hidden && $("reset").hidden && !document.documentElement.dataset.dotLook, "undo");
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
        await until(() => document.documentElement.dataset.dotScheme==="light" && !$("reset").hidden, "apply custom");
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
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 390, 740 });
    load(*view, "about:looks"sv);
    run(*view, R"JS(
        await until(() => $("looks").children.length === 6, "persisted");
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
