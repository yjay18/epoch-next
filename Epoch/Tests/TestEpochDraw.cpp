/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../../Tests/LibWebView/HeadlessTest.h"
#include <stdlib.h>
#include <AK/Base64.h>
#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/ScopeGuard.h>
#include <Epoch/Epoch.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebCommon/Page/InputEvent.h>
#include <LibWebCommon/UIEvents/KeyCode.h>
#include <LibWebView/Application.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebUI.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>

TEST_CASE(draw_save_reload_and_export)
{
    Test::HeadlessTestEnvironment environment { "TestEpochDraw"sv };
    StringView arguments[] { "--temporary-profile"sv, "--log-all-js-exceptions"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    auto export_path = LexicalPath::join(WebView::Application::profile().paths().data, "draw-export"sv).string();
    HashMap<u64, u64> sender_tokens;
    Optional<URL::URL> drawing_from_note;
    Vector<int> print_widths;
    WebView::WebUI::add_application_page("draw"_string, "Drawing"_string);
    WebView::WebUI::add_application_page("notes"_string, "Notes"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = [&](u64 id, String const&, WebView::IsPrivate) {
            auto token = Epoch::register_page_sender([id](String const& name, JsonValue const& data) {
                if (auto* web_ui = WebView::ApplicationWebUI::find(id))
                    web_ui->send_to_page(name, data);
            });
            sender_tokens.set(id, token);
        },
        .on_message = [&](u64 id, String name, JsonValue data) {
            if (name == "epoch:call"sv && data.is_object() && data.as_object().get_string("method"sv) == "paper:preview"sv) {
                // This headless test exercises the editor's exact export plus the Rust
                // validation. TestEpochPaper covers the native preview and file picker.
                JsonObject payload = data.as_object().get_object("data"sv).value();
                payload.set("private"sv, false);
                auto result = Epoch::answer("paper:drawing"sv, move(payload));
                VERIFY(result->as_object().get_bool("ok"sv) == true);
                auto png = MUST(decode_base64(result->as_object().get_string("drawing"sv)->bytes_as_string_view()));
                VERIFY(png.size() > 24 && png[16] == 0 && png[17] == 0);
                print_widths.append(png[18] * 256 + png[19]);
                JsonObject reply;
                reply.set("id"sv, data.as_object().get("id"sv).value());
                reply.set("ok"sv, true);
                reply.set("result"sv, MUST(JsonValue::from_string(R"({"ok":true})"sv)));
                WebView::ApplicationWebUI::find(id)->send_to_page("epoch:reply"_string, move(reply));
                return;
            }
            Epoch::dispatch_page_message(name, data, [&](String const& reply_name, JsonValue const& reply_data) {
                if (auto* web_ui = WebView::ApplicationWebUI::find(id))
                    web_ui->send_to_page(reply_name, reply_data);
                auto method = data.is_object() ? data.as_object().get_string("method"sv) : Optional<String const&> {};
                if (method == "docs:drawing-open"sv) {
                    auto result = reply_data.as_object().get_object("result"sv);
                    if (result.has_value() && result->get_bool("ok"sv).value_or(false)) {
                        auto drawing_id = result->get_string("id"sv).value();
                        auto address = MUST(String::formatted("about:draw?id={}", drawing_id));
                        drawing_from_note = URL::Parser::basic_parse(address);
                    }
                }
            }, [&](bool folder) -> Optional<String> {
                EXPECT(!folder);
                auto payload = data.as_object().get_object("data"sv);
                auto format = payload->get_string("format"sv).value_or(String {});
                return MUST(String::formatted("{}.{}", export_path, format == "mermaid"sv ? "mmd"sv : format.bytes_as_string_view()));
            });
        },
        .on_close = [&](u64 id) {
            if (auto token = sender_tokens.take(id); token.has_value())
                Epoch::unregister_page_sender(*token);
        },
    });

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme_a = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto first = WebView::HeadlessWebView::create(move(theme_a), { 1280, 820 });
    Utf16String first_title;
    first->on_title_change = [&](Utf16String const& title) { first_title = title; dbgln("Draw title: {}", title); };
    first->on_web_content_crashed = [](auto) { _Exit(EXIT_FAILURE); };
    auto run = [&](String script, StringView done) {
        first_title = {};
        first->run_javascript(MUST(String::formatted("document.title = 'draw-running';\n{}", script)));
        Core::EventLoop::current().spin_until([&] { return first_title == done || first_title == "draw-test-failed"sv; });
        EXPECT_EQ(first_title == done, true);
    };
    auto load = [&](URL::URL const& page) {
        bool loaded = false;
        first->on_load_finish = [&](auto const&) { loaded = true; };
        first->load_from_browser_ui(page);
        Core::EventLoop::current().spin_until([&] { return loaded; });
        first->on_load_finish = {};
    };
    auto capture = [&](StringView state, bool selected = false) {
        auto directory = Core::Environment::get("EPOCH_DRAW_SCREENSHOT_DIR"sv);
        if (!directory.has_value())
            return;
        for (auto theme : { "dark"sv, "light"sv }) {
            if (selected && theme != "dark"sv) continue;
            first->run_javascript(MUST(String::formatted(R"(
                document.title = 'draw-capturing';
                document.documentElement.dataset.theme = '{}';
                setTimeout(() => requestAnimationFrame(() => document.title = '{}-{}'), 400);
            )", theme, state, theme)));
            auto title = MUST(String::formatted("{}-{}", state, theme));
            Core::EventLoop::current().spin_until([&] { return first_title == title.bytes_as_string_view(); });
            Optional<ErrorOr<LexicalPath>> screenshot;
            first->take_screenshot(WebView::ViewImplementation::ScreenshotType::Full)
                ->when_resolved([&](auto const& path) { screenshot = path; })
                .when_rejected([&](auto& error) { screenshot = move(error); });
            Core::EventLoop::current().spin_until([&] { return screenshot.has_value(); });
            auto path = MUST(screenshot.release_value());
            auto source = MUST(Core::File::open(path.string(), Core::File::OpenMode::Read));
            auto filename = MUST(String::formatted("{}{}.png", title, selected ? "-selected"sv : ""sv));
            auto output = MUST(Core::File::open(LexicalPath::join(*directory, filename).string(), Core::File::OpenMode::Write));
            MUST(output->write_until_depleted(MUST(source->read_until_eof())));
            (void)FileSystem::remove(path.string(), FileSystem::RecursionMode::Disallowed);
        }
    };

    load(URL::URL::about("draw"sv));
    run(R"JS(
        (function ready() {
            if (window.EpochDraw) document.title = 'draw-empty';
            else setTimeout(ready, 10);
        })();
    )JS"_string, "draw-empty"sv);
    capture("empty"sv);
    run(R"JS(
        (async () => {
            const canvas = document.querySelector('.draw-canvas');
            const key = (key, extra = {}) => canvas.dispatchEvent(new KeyboardEvent('keydown', { key, bubbles: true, ...extra }));
            const pointer = (kind, x, y) => canvas.dispatchEvent(new PointerEvent('pointer' + kind, {
                pointerId: 1, pointerType: 'mouse', isPrimary: true, bubbles: true, button: 0,
                buttons: kind === 'up' ? 0 : 1, clientX: x, clientY: y
            }));
            const drag = (x, y, x2, y2) => { pointer('down', x, y); pointer('move', x2, y2); pointer('up', x2, y2); };
            key('r');
            drag(360, 260, 550, 385);
            if (EpochDraw.state().tool !== 'select') throw Error('Tool did not reset');
            key('q');
            key('a');
            drag(555, 323, 700, 323);
            if (EpochDraw.state().tool !== 'arrow' || !EpochDraw.state().toolLock) throw Error('Tool lock failed');
            key('q');
            key('t');
            pointer('down', 725, 300);
            pointer('up', 725, 300);
            const editor = document.querySelector('.draw-text[contenteditable="true"]');
            if (!editor) throw Error('Text editor did not open');
            if (typeof InputEvent === 'function')
                editor.dispatchEvent(new InputEvent('beforeinput', { inputType: 'insertText', data: 'Next step', bubbles: true, cancelable: true }));
            else {
                editor.textContent = 'Next step';
                editor.dispatchEvent(new Event('input', { bubbles: true }));
            }
            editor.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', [epoch.isMac ? 'metaKey' : 'ctrlKey']: true, bubbles: true }));
            if (EpochDraw.state().count !== 3 || !await EpochDraw.flush()) throw Error('Diagram did not save');
            const id = 'ca11ab1e00000000';
            const { drawing } = await epochDraw.get(id);
            const bytes = Uint8Array.from(atob('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4n2DwHwAGgAKP2S4NdgAAAABJRU5ErkJggg=='), c => c.charCodeAt(0));
            const image = await epochDraw.imageAdd(id, bytes);
            if (!image.ok) throw Error(image.message);
            const rect = drawing.scene.elements.find(e => e.type === 'rect');
            rect.op = undefined;
            for (const button of document.querySelectorAll('.draw-bar .draw-tool svg')) {
                if (button.getAttribute('viewBox') !== '0 0 24 24' || !button.querySelector('path'))
                    throw Error('Expected line icon');
            }
            rect.text = 'Start'; rect.size = 18;
            drawing.scene.elements.push({ ...rect, id: 'drawimg1', type: 'image', ref: image.reference,
                x: rect.x + rect.w + 30, y: rect.y + rect.h + 30, w: 70, h: 45 });
            if (!(await epochDraw.save(id, drawing.scene, drawing.updatedAt)).ok) throw Error('Image did not save');
            const reloaded = await epochDraw.get(id);
            if ('op' in reloaded.drawing.scene.elements.find(e => e.id === rect.id))
                throw Error('Bridge retained undefined property');
            while (EpochDraw.state().count !== 4) await new Promise(resolve => setTimeout(resolve, 10));
            document.title = 'draw-diagram';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-diagram"sv);
    capture("diagram"sv);
    run(R"JS(
        (async () => {
            const canvas = document.querySelector('.draw-canvas');
            const key = (key, extra = {}) => canvas.dispatchEvent(new KeyboardEvent('keydown', { key, bubbles: true, ...extra }));
            canvas.focus(); key("Escape"); key("Tab");
            if (EpochDraw.state().selected.length !== 1) throw Error("No single selection for export");
            for (const scope of ["Whole drawing", "Selection"]) {
                key("e", {[epoch.isMac ? 'metaKey' : 'ctrlKey']: true, shiftKey: true});
                const modal = document.querySelector(".draw-export");
                const choose = (label, value) => {
                    const input = modal.querySelector('select[aria-label="' + label + '"]');
                    input.value = value;
                    if (input.value !== value) throw Error("Missing export option " + value);
                    input.dispatchEvent(new Event('change', {bubbles:true}));
                };
                choose("Format", "PDF");
                choose("Scope", scope);
                choose("Paper", "White");
                modal.querySelector("footer [data-primary]").click();
                for (let i=0; modal.isConnected && i<200; i++) await new Promise(resolve => setTimeout(resolve, 10));
                if (modal.isConnected) throw Error("PDF dialog stayed open");
            }
            key("Escape");
            document.title = 'draw-pdf';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-pdf"sv);
    VERIFY(print_widths.size() == 2);
    dbgln("Draw PDF: {} pixels for the diagram, {} for the selection", print_widths[0], print_widths[1]);
    EXPECT(print_widths[1] > 170 && print_widths[1] < 240 && print_widths[0] > print_widths[1] * 2);
    run(R"JS(
        (async () => {
            const canvas = document.querySelector('.draw-canvas');
            canvas.dispatchEvent(new WheelEvent('wheel', { ctrlKey: true, deltaY: -1200, clientX: 440, clientY: 310 }));
            await new Promise(resolve => setTimeout(resolve, 450));
            if (EpochDraw.state().zoom < 1000 || !await EpochDraw.flush()) throw Error('Deep zoom did not save');
            document.title = 'draw-deep';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-deep"sv);
    capture("deep"sv);
    load(URL::URL::about("notes"sv));
    run(R"JS(
        (async () => {
            const drawing = await epochDocs.drawingCreate();
            const note = await epochDocs.create({ title: 'Canvas note', markdown: '![](epoch-draw:' + drawing.id + ')' });
            if (!note.ok || !(await epochDocs.drawingRead(drawing.id)).ok) throw Error('Note drawing did not persist');
            if (!(await epochDocs.drawingOpen(drawing.id)).ok) throw Error('Drawing open failed');
            document.title = 'notes-drawing-linked';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "notes-drawing-linked"sv);
    VERIFY(drawing_from_note.has_value());
    load(*drawing_from_note);
    run(R"JS(
        (async () => {
            while (!window.EpochDraw) await new Promise(resolve => setTimeout(resolve, 10));
            if (EpochDraw.state().count !== 0 || !location.search.startsWith('?id=')) throw Error('Wrong linked drawing');
            document.title = 'notes-drawing-open';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "notes-drawing-open"sv);
    load(URL::URL::about("draw"sv));
    run(R"JS(
        (async () => {
            while (!window.EpochDraw) await new Promise(resolve => setTimeout(resolve, 10));
            if (EpochDraw.state().zoom < 1000 || EpochDraw.state().count < 4) throw Error('Drawing did not reload');
            const id = 'ca11ab1e00000000';
            const { drawing } = await epochDraw.get(id);
            const core = EpochDrawCore;
            const data = core.toSVG(drawing.scene.elements, core.palette('white'));
            if (!(await epochDraw.export(id, 'svg', { data })).ok) throw Error('SVG failed');
            const png = document.querySelector('.draw-canvas').toDataURL('image/png');
            if (!(await epochDraw.export(id, 'png', { data: png })).ok) throw Error('PNG failed');
            document.querySelector('[aria-label="Library"]').click();
            document.title = 'draw-library-open';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-library-open"sv);
    capture("library"sv);
    run(R"JS(
        (async () => {
            const shelf = document.querySelector('.draw-library');
            if (!shelf || shelf.hidden) throw Error('Library shelf missing');
            const headings = [...shelf.querySelectorAll('.draw-lib-heading')];
            const names = headings.map(h => h.dataset.section);
            for (const s of ['Stickers', 'People', 'Architecture', 'Wireframes']) {
                if (!names.includes(s)) throw Error('Missing kit section: ' + s);
            }
            const arch = headings.find(h => h.dataset.section === 'Architecture');
            arch.click();
            const wide = await (async () => {
                for (let i = 0; i < 40; ++i) {
                    const el = shelf.querySelector('.draw-lib-wide');
                    if (el) return el;
                    await new Promise(r => setTimeout(r, 20));
                }
            })();
            if (!wide) throw Error('Missing wide kit tile');
            wide.scrollIntoView({ block: 'center' });
            for (let i = 0; i < 40; ++i) {
                if (wide.querySelector('img')?.src.startsWith('data:image')) break;
                await new Promise(r => setTimeout(r, 25));
            }
            for (const item of shelf.querySelectorAll('.draw-lib-item')) {
                const img = item.querySelector('img');
                if (!img?.src) continue;
                const ir = img.getBoundingClientRect(), pr = item.getBoundingClientRect();
                if (ir.left < pr.left - 1 || ir.right > pr.right + 1 || ir.top < pr.top - 1 || ir.bottom > pr.bottom + 1)
                    throw Error('Library thumbnail overflowed tile');
            }
            document.title = 'draw-kits-loaded';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-kits-loaded"sv);
    capture("kits"sv);
    run(R"JS(
        (async () => {
            const shelf = document.querySelector('.draw-library');
            const search = shelf.querySelector('.draw-lib-search');
            search.value = 'architecture';
            search.dispatchEvent(new Event('input', { bubbles: true }));
            const firstItem = shelf.querySelector('.draw-lib-item');
            if (!firstItem) throw Error('Search returned no kit pieces');
            search.value = '';
            search.dispatchEvent(new Event('input', { bubbles: true }));
            const beforeCount = EpochDraw.state().count;
            shelf.querySelector('.draw-lib-item').click();
            if (EpochDraw.state().count <= beforeCount) throw Error('Kit piece was not added to canvas');
            shelf.querySelector('.draw-lib-fold').click();
            if (!shelf.classList.contains('folded')) throw Error('Library fold failed');
            if (!await EpochDraw.flush()) throw Error('Flush after library failed');
            document.title = 'draw-kits-tested';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-kits-tested"sv);
    load(URL::URL::about("draw"sv));
    run(R"JS(
        (async () => {
            while (!window.EpochDraw) await new Promise(resolve => setTimeout(resolve, 10));
            const shelf = document.querySelector('.draw-library');
            if (!shelf || shelf.hidden || !shelf.classList.contains('folded'))
                throw Error('Library folded preference did not persist');
            shelf.querySelector('.draw-lib-handle').click();
            document.querySelector('[aria-label="Library"]').click();

            const id = 'ca11ab1e00000000';
            const { drawing } = await epochDraw.get(id);
            const canvas = document.querySelector('.draw-canvas');
            const key = (k, extra = {}) => canvas.dispatchEvent(new KeyboardEvent('keydown', { key: k, bubbles: true, ...extra }));
            const pointer = (kind, x, y) => canvas.dispatchEvent(new PointerEvent('pointer' + kind, {
                pointerId: 1, pointerType: 'mouse', isPrimary: true, bubbles: true, button: 0,
                buttons: kind === 'up' ? 0 : 1, clientX: x, clientY: y
            }));
            key('1', { shiftKey: true });
            for (let i = 0; i < 40 && EpochDraw.state().zoom > 10; ++i) await new Promise(r => setTimeout(r, 25));
            key('0', { [epoch.isMac ? 'metaKey' : 'ctrlKey']: true });
            for (let i = 0; i < 40 && Math.abs(EpochDraw.state().zoom - 1) > 0.05; ++i) await new Promise(r => setTimeout(r, 25));
            key('t');
            pointer('down', 320, 600);
            pointer('up', 320, 600);
            const ed = document.querySelector('.draw-text[contenteditable="true"]');
            if (!ed) throw Error('Rich editor did not open');
            const typeText = txt => ed.dispatchEvent(new InputEvent('beforeinput', { inputType: 'insertText', data: txt, bubbles: true, cancelable: true }));
            typeText('#');
            typeText(' ');
            typeText('Plan');
            ed.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true }));
            typeText('[ ]');
            typeText(' ');
            typeText('Check item');
            ed.dispatchEvent(new KeyboardEvent('keydown', { key: 'Tab', bubbles: true }));
            ed.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', [epoch.isMac ? 'metaKey' : 'ctrlKey']: true, bubbles: true }));
            document.querySelector('[aria-label="Font: Dots"]')?.click();
            if (!EpochDraw.state().selected.length) throw Error('Expected selected rich text element');
            document.querySelector('[aria-label="Font: Rounded"]')?.click();
            const styleField = document.querySelector('select[aria-label="Text style"]');
            if (styleField?.options[styleField.selectedIndex]?.textContent !== 'Mixed') throw Error('Text style should read Mixed for a title plus body');
            if (!await EpochBoards.backup()) throw Error('EpochBoards.backup failed');

            const saved = (await epochDraw.get(id)).drawing;
            const richEl = saved.scene.elements.find(e => e.rich && e.font === 'round');
            if (!richEl || richEl.rich[0]?.style !== 'title' || richEl.rich[1]?.list !== 'check' || richEl.rich[1]?.indent !== 1)
                throw Error('Rich text structure not saved: ' + JSON.stringify(saved.scene.elements.filter(e => e.rich)));
            richEl.link = 'https://example.com/spec';
            if (!(await epochDraw.save(id, saved.scene, saved.updatedAt)).ok) throw Error('Failed saving link element');
            const core = EpochDrawCore;
            const svgWithLink = core.toSVG(saved.scene.elements, core.palette('white'));
            if (!svgWithLink.includes('https://example.com/spec')) throw Error('SVG missing element link');
            document.title = 'draw-richtext';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-richtext"sv);
    capture("richtext"sv);
    run(R"JS(
        (async () => {
            const canvas = document.querySelector('.draw-canvas');
            const key = (k, extra = {}) => canvas.dispatchEvent(new KeyboardEvent('keydown', { key: k, bubbles: true, ...extra }));
            key('e', { [epoch.isMac ? 'metaKey' : 'ctrlKey']: true, shiftKey: true });
            const modal = document.querySelector('.draw-export');
            const fmt = modal.querySelector('select[aria-label="Format"]');
            fmt.value = 'Mermaid';
            fmt.dispatchEvent(new Event('change', { bubbles: true }));
            const scope = modal.querySelector('select[aria-label="Scope"]');
            if (scope) { scope.value = 'Whole drawing'; scope.dispatchEvent(new Event('change', { bubbles: true })); }
            const mermaidText = modal.querySelector('pre').textContent;
            if (!mermaidText.includes('flowchart') || !mermaidText.includes('Start'))
                throw Error('Mermaid export preview invalid: ' + mermaidText);
            document.title = 'draw-rich-mermaid';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-rich-mermaid"sv);
    capture("mermaid"sv);
    run(R"JS(
        (async () => {
            const modal = document.querySelector('.draw-export');
            modal.querySelector('footer [data-primary]').click();
            for (let i = 0; modal.isConnected && i < 200; ++i) await new Promise(r => setTimeout(r, 10));
            if (modal.isConnected) throw Error('Mermaid save stayed open');
            document.title = 'draw-mermaid-saved';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-mermaid-saved"sv);
    {
        auto mmd_file = TRY_OR_FAIL(Core::File::open(MUST(String::formatted("{}.mmd", export_path)), Core::File::OpenMode::Read));
        auto mmd_bytes = TRY_OR_FAIL(mmd_file->read_until_eof());
        EXPECT(StringView(mmd_bytes.bytes()).contains("flowchart"sv));
    }
    VERIFY(Epoch::answer("chat:enable"sv, MUST(JsonValue::from_string(R"({"enabled":true})"sv)))->as_object().get_bool("ok"sv) == true);
    run(R"JS(
        (async () => {
            const r = await epochDraw.aiAction('critique', []);
            if (!r.ok || !r.context) throw Error('draw:aiAction failed: ' + JSON.stringify(r));
            window.__aiContext = r.context;
            document.title = 'draw-ai-done';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-ai-done"sv);
    {
        String context_id;
        first->run_javascript("document.title = 'ctx:' + window.__aiContext;"_string);
        Core::EventLoop::current().spin_until([&] {
            auto utf8 = first_title.to_well_formed_utf8();
            return utf8.bytes_as_string_view().starts_with("ctx:"sv);
        });
        auto utf8 = first_title.to_well_formed_utf8();
        context_id = MUST(String::from_utf8(utf8.bytes_as_string_view().substring_view(4)));
        JsonObject inspect_req;
        inspect_req.set("id"sv, context_id);
        auto inspected = Epoch::answer("chat:inspect"sv, move(inspect_req));
        VERIFY(inspected.has_value() && inspected->is_object());
        EXPECT_EQ(inspected->as_object().get_object("context"sv)->get_string("kind"sv), "drawing"sv);
    }
    for (auto extension : { "png"sv, "svg"sv }) {
        auto filename = MUST(String::formatted("{}.{}", export_path, extension));
        auto file = TRY_OR_FAIL(Core::File::open(filename, Core::File::OpenMode::Read));
        auto bytes = TRY_OR_FAIL(file->read_until_eof());
        EXPECT(bytes.size() > 8);
        EXPECT(extension == "png"sv ? bytes[0] == 0x89 : bytes[0] == '<');
    }
    run(R"JS(
        (async () => {
            const id = 'ca11ab1e00000000';
            const { drawing } = await epochDraw.get(id);
            const rect = drawing.scene.elements.find(e => e.type === 'rect');
            const elements = Array.from({ length: 500 }, (_, i) => ({ ...rect,
                id: i.toString(36).padStart(8, '0'), x: (i % 25) * 44 - 550,
                y: Math.floor(i / 25) * 31 - 310, w: 40, h: 28, text: undefined, rich: undefined, size: undefined }));
            const scene = { ...drawing.scene, elements, camera: { x: 0, y: 0, z: 1 } };
            if (!(await epochDraw.save(id, scene, drawing.updatedAt)).ok) throw Error('Benchmark scene did not save');
            document.title = 'draw-benchmark-saved';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-benchmark-saved"sv);
    load(URL::URL::about("draw"sv));
    run(R"JS(
        (async () => {
            while (!window.EpochDraw) await new Promise(resolve => setTimeout(resolve, 10));
            if (EpochDraw.state().count !== 500) throw Error('Benchmark scene did not load');
            const canvas = document.querySelector('.draw-canvas');
            const frame = () => new Promise(resolve => requestAnimationFrame(resolve));
            let previous = await frame();
            const durations = [];
            for (let i = 0; i < 60; ++i) {
                canvas.dispatchEvent(new WheelEvent('wheel', i % 2
                    ? { deltaX: i % 4 === 1 ? 12 : -12 }
                    : { ctrlKey: true, deltaY: i % 4 === 0 ? 8 : -8, clientX: 640, clientY: 410 }));
                const time = await frame();
                durations.push(time - previous);
                previous = time;
            }
            durations.sort((a, b) => a - b);
            console.log('Draw 500 elements, pan and zoom frame interval (ms): median='
                + durations[30].toFixed(1) + ', p95=' + durations[56].toFixed(1));
            document.title = 'draw-benchmark-done';
        })().catch(error => { console.error(error); document.title = 'draw-test-failed'; });
    )JS"_string, "draw-benchmark-done"sv);
    for (auto const& [_, token] : sender_tokens)
        Epoch::unregister_page_sender(token);
    WebView::ApplicationWebUI::set_callbacks({});
}

TEST_CASE(private_draw_shows_unavailable_status)
{
    Test::HeadlessTestEnvironment environment { "TestPrivateDraw"sv };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));

    Optional<u64> private_page;
    WebView::WebUI::add_application_page("draw"_string, "Draw"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = [&](u64 id, String const&, WebView::IsPrivate is_private) {
            EXPECT_EQ(is_private, WebView::IsPrivate::Yes);
            if (is_private == WebView::IsPrivate::Yes)
                private_page = id;
        },
        .on_message = [&](u64 id, String name, JsonValue data) {
            if (private_page != id)
                return;
            Epoch::refuse_private_notes_call(name, data, [id](String const& reply_name, JsonValue const& reply) {
                if (auto* page = WebView::ApplicationWebUI::find(id))
                    page->send_to_page(reply_name, reply);
            });
        },
        .on_close = {},
    });
    ScopeGuard reset_callbacks([] { WebView::ApplicationWebUI::set_callbacks({}); });

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 }, WebView::IsPrivate::Yes);
    auto url = URL::URL::about("draw"sv);
    bool loaded = false;
    view->on_load_finish = [&](auto const& finished_url) { loaded = finished_url == url; };
    view->load_from_browser_ui(url);
    Core::EventLoop::current().spin_until([&] { return loaded; });
    view->on_load_finish = {};

    Utf16String title;
    view->on_title_change = [&](Utf16String const& value) { title = value; };
    view->run_javascript(R"JS(
        const deadline = performance.now() + 5000;
        function checkStatus() {
            const status = document.querySelector('.draw-status[role="status"]');
            if (status?.innerText)
                document.title = status.innerText;
            else if (performance.now() < deadline)
                setTimeout(checkStatus, 20);
            else
                document.title = 'Missing status';
        }
        checkStatus();
    )JS"_string);
    Core::EventLoop::current().spin_until([&] { return !title.is_empty(); });
    EXPECT_EQ(title, "Drawings aren't available in private windows."sv);
    view->on_title_change = {};
}
