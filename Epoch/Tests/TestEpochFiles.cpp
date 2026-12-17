/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <Epoch/LabBridge.h>

using namespace Epoch::TestPage;

namespace {

class Files final : public Epoch::LabBridge {
    AK_ALLOC_WITH_KMALLOC;

public:
    Files(u64 page, bool is_private, bool& activated)
        : LabBridge(is_private)
        , m_page(page)
        , m_activated(activated)
    {
    }

    Optional<String> selected;
    Optional<String> offered;
    int pickers { 0 };

private:
    virtual bool take_activation() override { return m_activated; }
    virtual void send(String const& name, JsonValue const& payload) override
    {
        if (selected.has_value())
            EXPECT(!payload.serialized().contains(selected->bytes_as_string_view()));
        if (auto* ui = WebView::ApplicationWebUI::find(m_page))
            ui->send_to_page(name, payload);
    }
    virtual void choose_path(Optional<String> const& filename) override
    {
        ++pickers;
        offered = filename;
        file_chosen(selected);
    }

    u64 m_page;
    bool& m_activated;
};

}

TEST_CASE(file_workspace_has_local_tables_native_path_authority_and_checked_edits)
{
    Test::HeadlessTestEnvironment environment { "TestEpochFiles"sv, 115 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Files> session;
    bool is_private = false;
    bool activated = false;
    WebView::WebUI::add_application_page("files"_string, "Files"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session)
                session = make<Files>(page, is_private, activated);
            session->receive(name, data); },
        .on_close = [&](u64) { session.clear(); },
    });
    auto view = make_view();
    load(*view, "about:files"sv);
    run(*view, R"JS(
        await until(() => !$("welcome").hidden && !$("workspace").hidden, "open Files");
        expect($("fileList").querySelectorAll("button").length === 0, "started empty");
        for (const action of ["create","sample","import","export","trash","openFile","submit","poll","shutdown","release","prepare","exportInfo","insights"]) {
            let denied = false;
            try { await epoch.invoke("lab:" + action, {}); } catch { denied = true; }
            expect(denied, "blocked action " + action);
        }
    )JS"sv);
    screenshot(*view, "files-start.png"sv);
    activated = true;
    run(*view, R"JS(
        for (const fields of [{path:"/tmp/selected.csv"},{destination:"/tmp/selected.csv"}]) {
            let denied = false;
            try { await epoch.invoke("lab:import", fields); } catch { denied = true; }
            expect(denied, "renderer path was accepted");
        }
        $("sample").click();
        await until(() => !$("records").hidden && $("rows").children.length === 18, "sample table");
        expect($("fileName").textContent === "Coastal trips.csv", "filename");
    )JS"sv);
    EXPECT_EQ(session->pickers, 0);
    screenshot(*view, "files-table.png"sv);
    run(*view, R"JS(
        const bars = document.querySelector(".dataBars");
        expect(bars.children.length === 6 && bars.scrollHeight <= bars.clientHeight + 1, "unnecessary plot scroll");
        const last = bars.firstElementChild.lastElementChild.getBoundingClientRect();
        expect(bars.getBoundingClientRect().right - last.right > 10, "values obscured by scrollbar");
        $("task").value = "line sum Trips by Month";
        $("command").requestSubmit();
        await until(() => $("total").textContent === "1018" && $("chart").querySelectorAll(".point").length === 6, "line groups");
        expect($("chart").querySelector(".readout").textContent === "Jun270", "last point");
        $("chart").querySelector(".point").focus();
        expect($("chart").querySelector(".readout").textContent === "Jan86", "first point");
        $("filter").value = "Harbour";
        $("filter").dispatchEvent(new Event("input"));
        await until(() => $("rows").children.length === 6 && $("total").textContent === "459", "filter chart and rows");
        $("head").querySelectorAll("button")[2].click();
        await until(() => $("head").querySelector("[aria-sort=ascending]"), "numeric order");
        $("head").querySelectorAll("button")[2].click();
        await until(() => $("rows").firstElementChild.children[3].textContent === "118", "reverse order");
        $("rows").querySelector("button").click();
        await until(() => $("dialog").open && $("heading").textContent === "Row 6", "row identity");
        expect($("fields").textContent.includes("Harbour"), "original data");
        $("cancel").click();
    )JS"sv);
    screenshot(*view, "files-line.png"sv);
    view->reset_viewport_size({ 390, 740 });
    run(*view, R"JS(
        await until(() => window.innerWidth === 390 && !$("pinChart").disabled, "phone layout");
        expect(document.documentElement.scrollWidth <= 390 && $("records").scrollWidth <= $("records").clientWidth + 2, "outside mobile scroll");
        expect($("tableScroll").scrollWidth > $("tableScroll").clientWidth, "table should scroll");
        expect($("pinChart").getBoundingClientRect().right < 385 && $("chart").getBoundingClientRect().width > 280, "clipped chart");
        expect($("head").getBoundingClientRect().top + 72 < innerHeight, "no visible rows");
    )JS"sv);
    screenshot(*view, "files-narrow.png"sv);
    run(*view, R"JS(
        $("pinChart").click();
        await until(() => $("dialog").open && $("pinBoard"), "pin dialog");
        expect($("dialog").scrollWidth < 390 && $("pinBoard").options.length === 3, "board choices");
        $("chartName").value = "Harbour trips";
    )JS"sv);
    screenshot(*view, "files-pin.png"sv);
    run(*view, R"JS(
        $("confirm").click();
        await until(() => !$("dialog").open && location.hash.includes("view="), "pin saved");
        expect($("total").textContent === "459" && $("filter").value === "Harbour", "recipe lost on pin");
        expect($("notice").querySelector("a").href === "about:dashboard?id=work", "board link");
        expect(!location.hash.includes("Harbour"), "raw filters leaked");
        const list = await epoch.invoke("lab:list");
        expect(list.files[0].pinned === 1, "saved");
        const opened = await epoch.invoke("lab:open",list.files[0]);
        expect(opened.pins[0].label === "Harbour trips" && opened.pins[0].stats.total === 459, "pinned stats");
        $("showRail").click();
        await until(() => $("fileList").clientWidth > 150, "narrow sidebar");
        $("hideRail").click();
    )JS"sv);
    view->reset_viewport_size({ 1280, 820 });
    run(*view, R"JS(
        await until(() => window.innerWidth === 1280 && !$("content").readOnly, "restore width");
        $("edit").click();
        await until(() => !$("editor").hidden, "open editor");
        expect($("content").value.startsWith("Month,Station,Trips") && $("save").disabled, "original content");
        $("content").value = $("content").value.replace("Harbour,42","Harbour,46");
        $("content").dispatchEvent(new Event("input"));
        expect(!$("save").disabled, "eligible save");
        $("save").click();
        await until(() => !$("records").hidden && $("total").textContent === "463" && !$("content").readOnly, "edited chart");
        const entry = (await epoch.invoke("lab:list")).files[0];
        const file = await epoch.invoke("lab:open",entry);
        expect(file.pins[0].stats.total === 463 && !file.pins[0].stale, "pinned data did not refresh");
        $("edit").click();
        await until(() => !$("editor").hidden, "editor for second change");
        $("content").value += "Jul,Harbour,100,338,59\n";
        $("content").dispatchEvent(new Event("input"));
        await epoch.invoke("lab:save",{...entry,text:file.text.replace("Harbour,46","Harbour,47")});
        await until(() => !$("stale").hidden && $("save").disabled, "stale editor");
        expect($("content").value.includes("Jul,Harbour"), "stale edit lost");
    )JS"sv);
    screenshot(*view, "files-conflict.png"sv);
    run(*view, R"JS(
        $("copy").click();
        await until(() => $("dialog").open && $("nameInput"), "save copy");
        $("nameInput").value = "Second season.csv";
        $("folderInput").value = "Reports";
        $("confirm").click();
        await until(() => $("fileName").textContent === "Second season.csv" && !$("content").readOnly, "saved copy");
        expect($("rows").children.length === 19, "lost rows on duplicate");
        const files = (await epoch.invoke("lab:list")).files;
        const earlier = await epoch.invoke("lab:open",files.find(f => f.pinned));
        expect(earlier.pins[0].stats.total === 464 && !earlier.text.includes("Jul"), "external edit overwritten");
        $("more").click();
        $("remove").click();
        $("confirm").click();
        await until(() => !$("welcome").hidden && $("trash").getAttribute("aria-pressed") === "true", "trash");
        $("fileList").querySelector("button").click();
        await until(() => !$("binView").hidden, "open trashed file");
        $("restore").click();
        await until(() => !$("records").hidden && $("fileName").textContent === "Second season.csv" && !$("content").readOnly, "restore");
        expect($("fileList").querySelectorAll("button").length === 2, "file list");
    )JS"sv);
    auto file_path = LexicalPath::join(environment.directory(), "coast.tsv"sv).string();
    auto exported = LexicalPath::join(environment.directory(), "user-chosen.tsv"sv).string();
    auto fixture = "Location\tDepth\r\n<img src=x onerror=alert(1)>\t-2\r\nHill\t30\r\n"sv;
    {
        auto file = TRY_OR_FAIL(Core::File::open(file_path, Core::File::OpenMode::Write));
        TRY_OR_FAIL(file->write_until_depleted(fixture.bytes()));
    }
    session->selected = MUST(String::from_utf8(file_path.view()));
    run(*view, R"JS(
        $("import").click();
        await until(() => $("fileName").textContent === "coast.tsv" && !$("content").readOnly, "import");
        expect(!$("rows").querySelector("img") && !$("chart").querySelector("img") && $("rows").textContent.includes("<img"), "cell executed");
        expect($("chart").querySelector(".negative") && $("total").textContent === "14", "signed values");
        expect(!location.href.includes("coast.tsv"), "filename in URL");
    )JS"sv);
    EXPECT_EQ(session->pickers, 1);
    EXPECT(!session->offered.has_value());
    session->selected = MUST(String::from_utf8(exported.view()));
    run(*view, R"JS(
        $("export").click();
        await until(() => $("notice").textContent.includes("Copy exported"), "export");
    )JS"sv);
    EXPECT_EQ(session->pickers, 2);
    EXPECT_EQ(session->offered.value_or(String {}), "coast.tsv"sv);
    for (auto const& path : { file_path, exported }) {
        auto file = TRY_OR_FAIL(Core::File::open(path, Core::File::OpenMode::Read));
        auto bytes = TRY_OR_FAIL(file->read_until_eof());
        EXPECT_EQ(StringView(bytes.bytes()), fixture);
    }
    session->selected.clear();
    run(*view, R"JS(
        const cancel = await epoch.invoke("lab:import");
        expect(cancel.cancelled && (await epoch.invoke("lab:list")).files.length === 3, "picker cancellation");
    )JS"sv);

    auto resource = LexicalPath::join(WebView::s_ladybird_resource_root, "icons"sv, "48x48"sv, "app-browser.png"sv).string();
    session->selected = MUST(String::from_utf8(resource.view()));
    run(*view, R"JS(
        $("import").click();
        await until(() => !$("imageView").hidden && $("image").naturalWidth === 48 && !$("content").readOnly, "profile image preview");
        expect($("edit").hidden && $("image").src.startsWith("data:image/png;base64,"), "image source");
        $("new").click();
        await until(() => $("dialog").open && $("nameInput"), "new file dialog");
        $("nameInput").value = "Field notes.md";
        $("confirm").click();
        await until(() => !$("editor").hidden && !$("content").readOnly, "blank file");
        $("content").value = "# Unplaced\n<script>throw Error('executed')</script>";
        $("content").dispatchEvent(new Event("input"));
        $("save").click();
        await until(() => !$("textView").hidden && !$("content").readOnly, "text file");
        expect($("preview").textContent.includes("<script>") && !$("preview").children.length, "literal text");
        $("more").click();
        $("rename").click();
        await until(() => $("dialog").open && $("nameInput"), "rename dialog");
        $("nameInput").value = "Notes.md";
        $("folderInput").value = "Piers";
        $("confirm").click();
        await until(() => $("fileName").textContent === "Notes.md" && !$("content").readOnly, "rename");
        expect($("fileInfo").textContent.includes("Piers"), "folder move");
        $("search").value = "PIERS";
        $("search").dispatchEvent(new Event("input"));
        expect($("fileList").children.length === 1, "find by folder");
        $("more").click();
        $("remove").click();
        await until(() => $("dialog").open, "trash confirmation");
        $("confirm").click();
        await until(() => !$("welcome").hidden && $("trash").getAttribute("aria-pressed") === "true", "text in trash");
        $("fileList").querySelector("button").click();
        await until(() => !$("binView").hidden, "trash view");
        $("erase").click();
        await until(() => $("dialog").open && $("confirmName"), "erase dialog");
        $("confirmName").value = "WRONG";
        $("confirm").click();
        await until(() => !$("problem").hidden && !$("confirm").disabled, "wrong confirmation");
        $("confirmName").value = "Notes.md";
        $("confirm").click();
        await until(() => !$("dialog").open && !$("welcome").hidden, "erased");
        expect((await epoch.invoke("lab:list")).files.length === 4,"file count");
    )JS"sv);

    load(*view, "about:blank"sv);
    is_private = true;
    load(*view, "about:files"sv);
    run(*view, R"JS(
        await until(() => $("unavailable").textContent.includes("private windows"), "private denial");
        expect($("workspace").hidden && !$("fileList").children.length, "workspace in private mode");
        let denied = false;
        try { await epoch.invoke("lab:import"); } catch { denied = true; }
        expect(denied, "private picker");
    )JS"sv);
    EXPECT_EQ(session->pickers, 0);
}
