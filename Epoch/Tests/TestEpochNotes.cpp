/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../../Tests/LibWebView/HeadlessTest.h"
#include <stdlib.h>
#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/ScopeGuard.h>
#include <Epoch/Epoch.h>
#include <LibCore/Directory.h>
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

TEST_CASE(notes_autosave_reload_and_change_event)
{
    Test::HeadlessTestEnvironment environment { "TestEpochNotes"sv };
    StringView arguments[] { "--temporary-profile"sv, "--log-all-js-exceptions"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    auto export_path = LexicalPath::join(WebView::Application::profile().paths().data, "test-export.md"sv).string();
    auto export_bundle = LexicalPath::join(WebView::Application::profile().paths().data, "test-export-bundle"sv).string();
    (void)TRY_OR_FAIL(Core::Directory::create(export_bundle, Core::Directory::CreateDirectories::Yes));
    HashMap<u64, u64> sender_tokens;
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
            Epoch::dispatch_page_message(name, data, [id](String const& reply_name, JsonValue const& reply_data) {
                if (auto* web_ui = WebView::ApplicationWebUI::find(id))
                    web_ui->send_to_page(reply_name, reply_data);
            }, [&](bool folder) -> Optional<String> {
                return MUST(String::from_byte_string(folder ? export_bundle : export_path));
            });
        },
        .on_close = [&](u64 id) {
            if (auto token = sender_tokens.take(id); token.has_value())
                Epoch::unregister_page_sender(*token);
        },
    });

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme_a = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto theme_b = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto first = WebView::HeadlessWebView::create(move(theme_a), { 1280, 820 });
    auto second = WebView::HeadlessWebView::create(move(theme_b), { 1280, 820 });
    auto notes = URL::URL::about("notes"sv);
    auto load = [&](auto& view) {
        view.on_web_content_crashed = [](auto) {
            warnln("TestEpochNotes: WebContent crashed while exercising about:notes");
            _Exit(EXIT_FAILURE);
        };
        bool loaded = false;
        view.on_load_finish = [&](auto const& url) { loaded = url == notes; };
        view.load_from_browser_ui(notes);
        Core::EventLoop::current().spin_until([&] { return loaded; });
        view.on_load_finish = {};
    };
    load(*first);
    load(*second);

    Utf16String first_title;
    Utf16String second_title;
    first->on_title_change = [&](Utf16String const& title) { first_title = title; dbgln("First Notes title: {}", title); };
    second->on_title_change = [&](Utf16String const& title) { second_title = title; dbgln("Second Notes title: {}", title); };

    auto capture = [&](StringView state, bool selected = false) {
        auto directory = Core::Environment::get("EPOCH_NOTES_SCREENSHOT_DIR"sv);
        if (!directory.has_value())
            return;
        for (auto theme : { "dark"sv, "light"sv }) {
            if (selected && theme != "dark"sv) continue;
            first->run_javascript(MUST(String::formatted(R"(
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
    first->run_javascript(R"(
        (function ready() {
            if (document.querySelector('[data-key="unsorted"]')) document.title = 'workspace-ready';
            else setTimeout(ready, 10);
        })();
    )"_string);
    Core::EventLoop::current().spin_until([&] { return first_title == "workspace-ready"sv; });
    capture("empty"sv);

    second->run_javascript(R"(
        epochDocs.onChange(async ({ id }) => {
            if (id && (await epochDocs.get(id)).doc?.markdown.includes('Draft paragraph!')) {
                document.title = 'change-received';
            }
        });
        document.title = 'listening';
    )"_string);
    Core::EventLoop::current().spin_until([&] { return second_title == "listening"sv; });

    first->set_has_system_focus(true);
    first->run_javascript(R"(
        (async () => {
            const folder = (await epochDocs.folderCreate({ name: 'Projects' })).folder;
            const doc = (await epochDocs.create({
                title: 'Field notes', folderId: folder.id,
                markdown: '# Observations\n\n- First item\n- Second item\n\nDraft paragraph',
            })).doc;
            const open = setInterval(() => {
                const row = document.querySelector('[data-id="' + doc.id + '"]');
                if (!row) return;
                clearInterval(open);
                row.click();
            }, 10);
            const edit = setInterval(() => {
                const paragraph = document.querySelector('.doc-editor p[data-block]');
                if (paragraph?.textContent !== 'Draft paragraph' || paragraph.closest('.doc-editor').hidden) return;
                clearInterval(edit);
                paragraph.closest('.doc-editor').focus();
                const range = document.createRange();
                range.selectNodeContents(paragraph);
                range.collapse(false);
                window.getSelection().removeAllRanges();
                window.getSelection().addRange(range);
                document.title = 'typing-in-editor';
            }, 10);
        })();
    )"_string);
    Core::EventLoop::current().spin_until([&] { return first_title == "typing-in-editor"sv; });
    first->enqueue_input_event(Web::KeyEvent {
        .type = Web::KeyEvent::Type::KeyDown,
        .key = Web::UIEvents::Key_ExclamationPoint,
        .modifiers = Web::UIEvents::Mod_None,
        .code_point = '!',
        .should_insert_text = true,
        .browser_data = nullptr,
    });
    Core::EventLoop::current().spin_until([&] { return second_title == "change-received"sv; });

    auto listing = Epoch::answer("docs:list"sv, JsonValue {}).value();
    auto const& note = listing.as_object().get_array("docs"sv)->at(0).as_object();
    auto id = note.get_string("id"sv).value();
    auto filename = MUST(String::formatted("{}.json", id));
    auto data = WebView::Application::profile().paths().data;
    auto file = TRY_OR_FAIL(Core::File::open(LexicalPath::join(data, "docs"sv, filename).string(), Core::File::OpenMode::Read));
    auto disk = TRY_OR_FAIL(JsonValue::from_string(TRY_OR_FAIL(file->read_until_eof())));
    EXPECT(disk.as_object().get_string("markdown"sv)->contains("Draft paragraph!"sv));
    EXPECT_EQ(disk.as_object().get_string("folderId"sv), note.get_string("folderId"sv));

    load(*first);
    first->run_javascript(MUST(String::formatted(R"(
        (function reopen() {{
            const row = document.querySelector('[data-id="{}"]');
            if (!row) {{ setTimeout(reopen, 10); return; }}
            row.click();
            (function check() {{
                if (document.querySelector('.doc-editor')?.textContent.includes('Draft paragraph!') &&
                    document.querySelector('.notes-tree').textContent.includes('Projects'))
                    document.title = 'reload-persisted';
                else setTimeout(check, 10);
            }})();
        }})();
    )", id)));
    Core::EventLoop::current().spin_until([&] { return first_title == "reload-persisted"sv; });
    capture("note"sv);
    first->run_javascript("document.querySelector('.notes-tree-row[data-kind=doc][aria-selected=true]').focus();"_string);
    capture("note"sv, true);

    first->run_javascript(MUST(String::formatted(R"(
        (async () => {{
            const title = document.querySelector('.doc-title');
            title.value = 'Local draft';
            title.dispatchEvent(new Event('input'));
            const current = (await epochDocs.get('{}')).doc;
            await epochDocs.update({{ id: current.id, expected: current.updatedAt, title: 'Remote edit' }});
            const flushed = await window.docsEditor.flush();
            const keep = [...document.querySelectorAll('button')].find(b => b.textContent === 'Keep my edits');
            const preserved = !flushed && title.value === 'Local draft' && !keep.hidden;
            if (preserved) await keep.onclick();
            const saved = (await epochDocs.get(current.id)).doc;
            document.title = preserved && saved.title === 'Local draft' && saved.revisions.some(r => r.title === 'Remote edit')
                ? 'conflict-pass' : 'conflict-fail';
        }})();
    )", id)));
    Core::EventLoop::current().spin_until([&] { return first_title == "conflict-pass"sv || first_title == "conflict-fail"sv; });
    EXPECT_EQ(first_title, "conflict-pass"sv);

    auto check_page = [&](String script) {
        first->run_javascript(MUST(String::formatted(R"(
            (async () => {{
                document.title = 'lane3-running';
                const until = async predicate => {{
                    for (let i = 0; i < 250; i++) {{
                        const value = predicate();
                        if (value) return value;
                        await new Promise(resolve => setTimeout(resolve, 20));
                    }}
                    throw Error('Timed out waiting for the Notes page');
                }};
                const button = (text, root = document) => root && [...root.querySelectorAll('button')].find(item => item.textContent === text);
                const open = async (id, title) => {{
                    (await until(() => document.querySelector('[data-id="' + id + '"][data-kind="doc"]'))).click();
                    await until(() => document.querySelector('.doc-title')?.value === title);
                }};
                {}
                document.title = 'lane3-pass';
            }})().catch(error => document.title = 'lane3-fail ' + error.message);
        )", script)));
        Core::EventLoop::current().spin_until([&] {
            auto title = first_title.to_well_formed_utf8();
            return first_title == "lane3-pass"sv || title.bytes_as_string_view().starts_with("lane3-fail"sv);
        });
        EXPECT_EQ(first_title, "lane3-pass"sv);
        first_title = {};
    };

    check_page(R"(
        window.testTarget = (await epochDocs.create({ title: 'Destination', markdown: 'An example' })).doc;
        window.testSource = (await epochDocs.create({ title: 'Link source', markdown: '[[Destination]] #fieldwork' })).doc;
        await open(testSource.id, testSource.title);
        button('More').click();
        (await until(() => button('Pin'))).click();
        await until(() => document.querySelector('.notes-tree').firstElementChild?.dataset.key === 'pinned');
        (await until(() => button('#fieldwork'))).click();
        await until(() => !document.querySelector('[data-id="' + testTarget.id + '"]'));
        const search = document.querySelector('.notes-search');
        search.value = ''; search.dispatchEvent(new Event('input'));
    )"_string);
    capture("tags-and-pins"sv);

    check_page(R"(
        (await until(() => document.querySelector('.doc-wikilink'))).dispatchEvent(new MouseEvent('click', { bubbles: true, [epoch.isMac ? 'metaKey' : 'ctrlKey']: true }));
        await until(() => document.querySelector('.doc-title')?.value === 'Destination');
        await until(() => button('Link source', document.querySelector('.notes-backlinks')));
    )"_string);
    capture("backlinks"sv);

    check_page(R"(
        let current = (await epochDocs.get(testSource.id)).doc;
        if (!(await epochDocs.remove(current.id, current.updatedAt)).ok) throw Error('Trash request failed');
        button('Trash').click();
        await until(() => button('Restore', document.querySelector('dialog[open]')));
    )"_string);
    capture("trash"sv);
    check_page(R"(
        button('Restore', document.querySelector('dialog[open]')).click();
        await until(() => document.querySelector('[data-id="' + testSource.id + '"]'));
        button('Close', document.querySelector('dialog[open]'))?.click();
        document.querySelector('dialog[open]')?.close();
        button('New from template').click();
        (await until(() => button('Checklist', document.querySelector('dialog[open]')))).click();
        await until(() => document.querySelector('.doc-title')?.value === 'Checklist');
        await open(testTarget.id, testTarget.title);
        const editor = document.querySelector('.doc-editor');
        editor.dispatchEvent(new KeyboardEvent('keydown', { bubbles: true, key: 'f', code: 'KeyF', [epoch.isMac ? 'metaKey' : 'ctrlKey']: true, altKey: true }));
        const find = document.querySelector('.doc-find-query');
        const replacement = document.querySelector('.doc-find-replacement');
        find.value = 'example'; find.dispatchEvent(new Event('input'));
        replacement.value = 'observation';
        button('Replace all').click();
        await until(() => editor.textContent.includes('observation'));
    )"_string);
    capture("find-replace"sv);

    check_page(R"(
        document.querySelector('.doc-editor').dispatchEvent(new KeyboardEvent('keydown', { bubbles: true, key: 'Escape' }));
        button('More').click();
        (await until(() => button('Focus mode'))).click();
        await until(() => document.querySelector('.notes-focus'));
    )"_string);
    capture("focus"sv);

    check_page(R"(
        button('More').click();
        (await until(() => button('Export as Markdown'))).click();
        const transfer = new DataTransfer();
        const png = 'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGOQaPEBAAGgAOn5+7bEAAAAAElFTkSuQmCC';
        transfer.items.add(new File([Uint8Array.from(atob(png), c => c.charCodeAt(0))], 'pixel.png', { type: 'image/png' }));
        const editor = document.querySelector('.doc-editor');
        editor.focus();
        const range = document.createRange();
        range.selectNodeContents(editor.querySelector('p'));
        range.collapse(false);
        getSelection().removeAllRanges(); getSelection().addRange(range);
        editor.dispatchEvent(new ClipboardEvent('paste', { bubbles: true, clipboardData: transfer }));
        await until(() => document.querySelector('.doc-editor img')?.naturalWidth === 1);
    )"_string);
    auto exported = TRY_OR_FAIL(Core::File::open(export_path, Core::File::OpenMode::Read));
    auto exported_bytes = TRY_OR_FAIL(exported->read_until_eof());
    EXPECT_EQ(StringView(exported_bytes.bytes()), "An observation"sv);

    check_page(R"(
        const d = await epochDocs.drawingCreate();
        const got = await window.epoch.invoke('draw:get', { id: d.id });
        const pngUrl = 'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4n2DwHwAGgAKP2S4NdgAAAABJRU5ErkJggg==';
        const saved = await window.epoch.invoke('draw:save', {
            id: d.id,
            expected: got.drawing.updatedAt,
            preview: pngUrl,
            scene: { v: 2, paper: 'white', elements: [{ id: 'rect1234', type: 'rect', x: 10, y: 10, w: 60, h: 40, seed: 1 }] }
        });
        if (!saved.ok) throw Error('draw:save failed: ' + saved.message);
        const bundleNote = (await epochDocs.create({ title: 'Drawing Bundle', kind: 'drawing', markdown: '![](epoch-draw:' + d.id + ')' })).doc;
        const listedBundle = (await epochDocs.list()).docs.find(doc => doc.id === bundleNote.id);
        if (bundleNote.kind !== 'drawing' || listedBundle?.drawing !== d.id) throw Error('Single-drawing note missing drawing metadata');
        const hostDoc = (await epochDocs.create({ title: 'Bundle Host', markdown: 'Intro\n\n![](epoch-draw:' + d.id + ')' })).doc;
        await open(hostDoc.id, hostDoc.title);
        button('More').click();
        (await until(() => button('Export as Markdown'))).click();
        (await until(() => button('Markdown with images'))).click();
        await until(() => !button('Markdown with images'));
        const titleEl = document.querySelector('.doc-title');
        titleEl.value = 'Bundle Host Edited';
        titleEl.dispatchEvent(new Event('input'));
        if (!await window.EpochDocs.backup()) throw Error('EpochDocs.backup failed');
        const latest = (await epochDocs.get(hostDoc.id)).doc;
        if (latest.title !== 'Bundle Host Edited') throw Error('Backup did not flush note title');
    )"_string);
    {
        auto md_file = TRY_OR_FAIL(Core::File::open(LexicalPath::join(export_bundle, "Bundle Host-0"sv, "Bundle Host.md"sv).string(), Core::File::OpenMode::Read));
        auto md_bytes = TRY_OR_FAIL(md_file->read_until_eof());
        EXPECT(StringView(md_bytes.bytes()).contains("(assets/"sv));
    }

    {
        auto panel_url = URL::Parser::basic_parse("about:notes?panel=1"sv).value();
        bool panel_loaded = false;
        second->on_load_finish = [&](auto const& u) { if (u == panel_url) panel_loaded = true; };
        second->load_from_browser_ui(panel_url);
        Core::EventLoop::current().spin_until([&] { return panel_loaded; });
        second->on_load_finish = {};
        second_title = {};
        second->run_javascript(R"(
            (async () => {
                for (let i = 0; i < 200; ++i) {
                    if (document.querySelector('.notes-panel [data-kind="doc"]')) break;
                    await new Promise(r => setTimeout(r, 15));
                }
                if (document.querySelector('.notes-panel .notes-heading')) throw Error('Panel should not keep an empty heading row');
                if (!document.querySelector('.notes-panel .notes-create-actions [aria-label="Notes menu"]')) throw Error('Notes menu should sit with the create buttons');
                document.querySelector('.notes-panel [data-kind="doc"]').click();
                for (let i = 0; i < 200; ++i) {
                    if (document.querySelector('.notes-panel.notes-reading .doc-title')) break;
                    await new Promise(r => setTimeout(r, 15));
                }
                if (!document.querySelector('.notes-panel.notes-reading .notes-back')) throw Error('Panel reading state invalid');
                document.title = 'notes-panel-ready';
            })().catch(e => { console.error(e); document.title = 'panel-fail'; });
        )"_string);
        Core::EventLoop::current().spin_until([&] { return second_title == "notes-panel-ready"sv || second_title == "panel-fail"sv; });
        EXPECT_EQ(second_title, "notes-panel-ready"sv);
    }

    for (auto const& [_, token] : sender_tokens)
        Epoch::unregister_page_sender(token);
    WebView::ApplicationWebUI::set_callbacks({});
}

TEST_CASE(private_notes_shows_unavailable_status)
{
    Test::HeadlessTestEnvironment environment { "TestPrivateNotes"sv };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));

    Optional<u64> private_page;
    WebView::WebUI::add_application_page("notes"_string, "Notes"_string);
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
    auto url = URL::URL::about("notes"sv);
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
            const status = document.querySelector('.doc-status[role="status"]');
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
    EXPECT_EQ(title, "Notes aren't available in private windows."sv);
    view->on_title_change = {};
}
