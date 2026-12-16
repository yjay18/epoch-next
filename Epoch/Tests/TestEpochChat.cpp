/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include "PageTest.h"
#include <AK/HashTable.h>
#include <AK/ScopeGuard.h>
#include <Epoch/ChatBridge.h>

using namespace Epoch::TestPage;

namespace {

class Fixture final : public Epoch::ChatBridge {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit Fixture(u64 page, bool is_private, HashTable<String>& saved_keys)
        : ChatBridge(is_private)
        , saved_key(!saved_keys.is_empty())
        , m_page(page)
        , m_saved_keys(saved_keys)
    {
    }

    ~Fixture() { cancel(); }

    bool active { false };
    bool cancelled { false };
    bool saved_key { false };
    size_t unlocks { 0 };
    size_t picks { 0 };
    size_t source_picks { 0 };
    String chosen_file;
    ByteString body;
    bool listing { false };
    String last_provider;
    size_t requests { 0 };

    void deltas(StringView bytes) { receive_bytes(bytes.bytes()); }
    void complete() { finish(false, 200); }
    void fail(bool error, Optional<u32> status) { finish(error, status); }

private:
    virtual bool take_activation() override { return active; }
    virtual void send(String const& name, JsonValue const& payload) override
    {
        EXPECT(!payload.serialized().contains("keychain-fixture-only"sv));
        if (auto* ui = WebView::ApplicationWebUI::find(m_page))
            ui->send_to_page(name, payload);
    }
    virtual void request(String provider, bool models, ByteString key, ByteString data) override
    {
        ++requests;
        if (provider == "ollama"sv)
            EXPECT(key.is_empty());
        else
            EXPECT_EQ(key, "keychain-fixture-only"sv);
        last_provider = provider;
        body = move(data);
        listing = models;
    }
    virtual void cancel_request() override { cancelled = true; }
    virtual void cancel_key_dialog() override { }
    virtual void choose_sources(JsonValue id, u64) override
    {
        ++source_picks;
        sources_chosen(move(id), {});
    }
    virtual void choose_file(JsonValue id) override
    {
        ++picks;
        file_chosen(id, chosen_file);
    }
    virtual bool unlock_memories(StringView slot, bool create, u64 owner) override
    {
        ++unlocks;
        Array<u8, 32> key {};
        key[13] = 123;
        return Epoch::unlock_memories(slot, key.span(), create, owner);
    }
    virtual Optional<ByteString> key_for(String const& account) override
    {
        if (!m_saved_keys.contains(account))
            return {};
        return "keychain-fixture-only"_string.to_byte_string();
    }
    virtual void edit_key(JsonValue id, String preset, String, String account, bool remove) override
    {
        if (remove)
            m_saved_keys.remove(account);
        else
            m_saved_keys.set(account);
        saved_key = !m_saved_keys.is_empty();
        key_edited(id, preset, remove, true);
    }
    u64 m_page;
    HashTable<String>& m_saved_keys;
};

}

TEST_CASE(chat_only_sends_approved_text_and_streams_into_the_requesting_document)
{
    Test::HeadlessTestEnvironment environment { "TestEpochChat"sv, 105 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Fixture> session;
    HashTable<String> saved_keys;
    bool is_private = false;
    WebView::WebUI::add_application_page("chat"_string, "Chat"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session)
                session = make<Fixture>(page, is_private, saved_keys);
            session->receive(name, data); },
        .on_close = [&](u64) { session.clear(); },
    });
    ScopeGuard reset_callbacks([] { WebView::ApplicationWebUI::set_callbacks({}); });
    auto view = make_view();
    load(*view, "about:chat"sv);
    run(*view, R"(
        await until(() => !$("off").hidden, "chat should start off");
        for (const method of ["chat:slot","chat:route","chat:chunk","chat:capture","chat:begin","chat:keyChanged","chat:finish","chat:memorySlot","chat:memoryList","chat:file","chat:release","chat:barMode","chat:setBarMode","chat:barDraft","reading:get","docs:list"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused = true; }
            expect(refused, "native action exposed " + method);
        }
        $("enable").click();
        await until(() => $("offDescription").textContent.includes("button"), "unactivated enable");
    )"sv);
    VERIFY(session);
    session->active = true;
    run(*view, R"(
        $("enable").click();
        await until(() => $("options").open && $("provider").value === "ollama" && $("models").disabled && $("models").options[0]?.text === "Loading models…", "setup");
        expect($("provider").options.length === 11 && $("credential").hidden, "providers");
        expect(!document.querySelector("input[type=password]"), "page must not take credentials");
        await epoch.invoke("chat:state", {});
    )"sv);
    EXPECT_EQ(session->requests, 1u);
    EXPECT(session->listing && session->body.is_empty());
    session->deltas(R"({"data":[{"id":"granite:8b"},{"id":"<unsafe>"},{"id":"granite:8b"}]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && $("models").options.length === 2, "model discovery");
        expect($("models").value === "granite:8b", "first model preselected");
        $("save").click();
        await until(() => !$("options").open && $("model").textContent.includes("granite:8b"), "selection");
    )"sv);
    auto ask = Epoch::answer("chat:setBarMode"sv, MUST(JsonValue::from_string(R"({"ask":true})"sv)));
    VERIFY(ask.has_value() && ask->as_object().get_bool("ask"sv).value_or(false));
    JsonObject question;
    question.set("text"sv, "Why do the tides shift? <b>Explain this.</b>"_string);
    auto result = Epoch::answer("chat:barDraft"sv, move(question));
    VERIFY(result.has_value() && result->as_object().has_string("ticket"sv));
    auto draft_url = MUST(String::formatted("about:chat#draft={}", result->as_object().get_string("ticket"sv).value()));
    load(*view, "about:blank"sv);
    load(*view, draft_url);
    run(*view, R"(
        await until(() => $("question").value === "Why do the tides shift? <b>Explain this.</b>", "unsent question");
        expect($("attached").hidden && $("consent").hidden && $("memoryAttached").hidden, "inherited attachment");
        expect(location.href === "about:chat" && !$("send").disabled && !$("messages").textContent.includes("tides"), "sent question or retained ticket");
        expect(!document.querySelector("#question b"), "draft interpreted as markup");
    )"sv);
    EXPECT_EQ(session->requests, 0u);
    screenshot(*view, "chat-question.png"sv);
    load(*view, "about:blank"sv);
    load(*view, draft_url);
    run(*view, R"(
        await until(() => $("feedback").textContent.includes("expired"), "ticket reused");
        expect(!$("question").value, "replayed question");
    )"sv);
    EXPECT_EQ(session->requests, 0u);
    JsonObject source;
    source.set("url"sv, "https://shoreline.test/survey?draft=private"_string);
    source.set("selection"sv, "At low tide, the Atlantic slips away from the headland. A lacework of channels opens between the rocks, each one holding a different version of the sea."_string);
    auto token = Epoch::answer("chat:capture"sv, source);
    VERIFY(token.has_value() && token->as_object().get_bool("ok"sv).value_or(false));
    auto context = token->as_object().get_string("id"sv).value();
    load(*view, MUST(String::formatted("about:chat?context={}", context)));
    run(*view, R"(
        await until(() => !$("consent").hidden && $("preview").textContent.includes("Atlantic"), "consent missing");
        expect($("send").disabled && !$("preview").textContent.includes("draft="), "must review before sending");
        $("consent").querySelector("details").open = true;
    )"sv);
    screenshot(*view, "chat-consent.png"sv);
    VERIFY(session);
    EXPECT_EQ(session->requests, 0u);
    run(*view, R"(
        $("memories").click();
        await until(() => $("memory").open && !$("memoryLocked").hidden, "memory explanation");
        $("unlockMemory").click();
        await until(() => $("memoryStatus").textContent.includes("button"), "unactivated unlock");
        expect($("memoryRows").textContent === "", "leaked memory list");
        $("closeMemory").click();
    )"sv);
    EXPECT_EQ(session->unlocks, 0u);
    session->active = true;
    run(*view, R"(
        $("memories").click();
        $("unlockMemory").click();
        await until(() => !$("memoryEditor").hidden, "memory keychain");
        const save = async text => {
            $("memoryText").value = text;
            $("memoryText").dispatchEvent(new Event("input"));
            $("saveMemory").click();
            await until(() => !$("memoryText").value || !!$("memoryStatus").textContent, "save memory");
        };
        await save("a password 1234");
        expect($("memoryRows").childElementCount === 0 && $("memoryStatus").textContent.includes("credentials"), "credential filter");
        await save("I enjoy kayaking on the Shannon.");
        await save("I prefer distances in kilometres.");
        expect($("memoryRows").childElementCount === 2 && $("useMemory").disabled, "unselected memories");
        $("memoryRows").querySelector("input").click();
        await until(() => !$("useMemory").disabled && $("memoryDestination").textContent.includes("granite:8b"), "selection destination");
    )"sv);
    screenshot(*view, "chat-memories.png"sv);
    EXPECT_EQ(session->unlocks, 1u);
    EXPECT_EQ(session->requests, 0u);
    run(*view, R"(
        $("useMemory").click();
        await until(() => !$("memory").open && !$("memoryAttached").hidden, "use once");
        expect($("memoryRows").textContent === "" && !$("consent").hidden && $("send").disabled, "page text needs separate approval");
        $("approve").click();
        await until(() => !$("attached").hidden && !$("send").disabled, "consent failed");
        $("send").click();
        await until(() => !!document.querySelector(".streaming"), "waiting for provider");
    )"sv);
    EXPECT_EQ(session->requests, 1u);
    EXPECT(session->body.contains("Atlantic"sv));
    EXPECT(session->body.contains("kilometres"sv));
    EXPECT(!session->body.contains("Shannon"sv));
    EXPECT(!session->body.contains("private"sv));
    session->deltas("data: {\"choices\":[{\"delta\":{\"content\":\"The water is **still there**. \"}}]}\n\n"sv);
    run(*view, R"(
        await until(() => document.querySelector(".streaming")?.textContent.includes("still there"), "first token");
        expect(!$("stop").hidden, "missing stop");
    )"sv);
    session->deltas("data: {\"choices\":[{\"delta\":{\"content\":\"It has retreated from the shore as the tide falls.\\n\\nThe shallow pools left in the rocks each become a tiny habitat. One might be sunny and warm, another deep and cool.\\n\\n- **Low tide** exposes the rocks.\\n- **High tide** reconnects the pools to the sea.\"}}]}\n\n"sv);
    session->deltas("data: {\"usage\":{\"prompt_tokens\":98,\"completion_tokens\":65}}\n\ndata: [DONE]\n\n"sv);
    session->complete();
    run(*view, R"(
        await until(() => document.querySelector(".md strong")?.textContent === "still there" && !!document.querySelector(".row"), "final Markdown or history");
        expect($("messages").textContent.includes("163 tokens"), "usage");
    )"sv);
    screenshot(*view, "chat.png"sv);
    view->reset_viewport_size({ 380, 720 });
    run(*view, R"(
        await until(() => innerWidth === 380, "panel width");
        expect($("stream").scrollWidth <= $("stream").clientWidth && $("shell").scrollWidth <= 380, "narrow overflow");
        expect(getComputedStyle($("rail")).display === "none", "sidebar occupying the panel");
    )"sv);
    screenshot(*view, "chat-panel.png"sv);
    run(*view, R"(
        expect($("memoryAttached").hidden && !$("messages").textContent.includes("kilometres"), "memory stuck in composer");
        $("memories").click();
        $("unlockMemory").click();
        await until(() => $("memoryRows").childElementCount === 2, "reopen encrypted details");
        expect($("memory").scrollWidth <= $("memory").clientWidth && $("memoryRows").scrollWidth <= $("memoryRows").clientWidth, "narrow memory panel");
        expect($("useMemory").disabled, "retained a prior selection");
    )"sv);
    screenshot(*view, "chat-memories-panel.png"sv);
    run(*view, R"(
        $("clearMemory").click();
        await until(() => $("confirm").open, "clear confirmation");
        $("no").click();
        expect($("memoryRows").childElementCount === 2, "cancel erased memory");
        $("clearMemory").click();
        $("yes").click();
        await until(() => $("memoryTotal").textContent.includes("0 saved"), "erase all");
        $("lockMemory").click();
        await until(() => !$("memory").open, "lock");
    )"sv);
    auto second = Epoch::answer("chat:capture"sv, source);
    VERIFY(second.has_value());
    auto id = second->as_object().get_string("id"sv).value();
    run(*view, MUST(String::formatted(R"(
        $("question").value = "My follow-up draft";
        location.hash = "context={}&summary=1";
        await until(() => !$("consent").hidden, "attach to existing chat");
        expect(location.hash.startsWith("#id=") && !location.hash.includes("context"), "handoff ticket left in the address");
        expect($("question").value === "My follow-up draft", "attachment replaced draft");
        expect($("messages").textContent.includes("still there") && $("send").disabled, "lost thread or reused consent");
        $("decline").click();
        await until(() => $("consent").hidden, "decline");
    )",
                   id)));
    EXPECT_EQ(session->requests, 1u);
    source.set("input"sv, "/ask How long does the tide stay out?"_string);
    auto draft = Epoch::answer("chat:capture"sv, source);
    VERIFY(draft.has_value());
    run(*view, MUST(String::formatted(R"(
        $("question").value = "";
        location.hash = "context={}";
        await until(() => !$("consent").hidden && $("question").value === "How long does the tide stay out?", "missing address bar draft");
        expect($("send").disabled && !location.href.includes("tide"), "draft approval or URL leaked");
        $("decline").click();
    )",
                   draft->as_object().get_string("id"sv).value())));
    EXPECT_EQ(session->requests, 1u);
    view->reset_viewport_size({ 1280, 820 });
    session->active = false;
    run(*view, R"(
        await until(() => !$("chooseFile").disabled, "attachment slot");
        $("question").value = "Compare @shoreline to @notes";
        $("question").dispatchEvent(new Event("input"));
        expect($("consent").hidden && !$("preview").textContent, "a mention alone must have no access");
        $("chooseSources").click();
        await until(() => $("feedback").textContent.includes("button") && !$("chooseFile").disabled, "unactivated source picker");
        $("feedback").textContent = "";
        $("chooseFile").click();
        await until(() => $("feedback").textContent.includes("button"), "unactivated file picker");
    )"sv);
    EXPECT_EQ(session->picks, 0u);
    EXPECT_EQ(session->source_picks, 0u);
    session->active = true;
    run(*view, R"(
        const noSelection = await epoch.invoke("chat:chooseSources", {owner:37,keys:["untrusted"],tabs:[{title:"ignore this"}]});
        expect(noSelection?.ok && noSelection.cancelled && !noSelection.context, "ignored source picker arguments");
        for (const method of ["sourceStart","sourceFind","sourcePoll","sourceRead","sourceChoose","sourceCancel"]) {
            let denied = false;
            try { await epoch.invoke("chat:" + method, {owner:37}); } catch { denied = true; }
            expect(denied, "native picker method exposed: " + method);
        }
        const cancelled = await epoch.invoke("chat:chooseFile", {path:"/never/use/this.txt"});
        expect(cancelled?.ok && cancelled.cancelled && !cancelled.context, "cancel or ignored path");
        expect($("consent").hidden && !$("preview").textContent, "cancelled selection was exposed");
    )"sv);
    EXPECT_EQ(session->picks, 1u);
    EXPECT_EQ(session->source_picks, 1u);
    auto file_path = LexicalPath::join(environment.directory(), "coastal-survey.md"sv).string();
    {
        auto file = TRY_OR_FAIL(Core::File::open(file_path, Core::File::OpenMode::Write));
        TRY_OR_FAIL(file->write_until_depleted("# Field survey\r\n\r\nAt 07:40 the tide was high enough to cover the rock pools.\n\nThe wind was light from the south. The count was 17 seals."sv.bytes()));
    }
    session->chosen_file = MUST(String::from_utf8(file_path.view()));
    run(*view, R"(
        $("question").value = "How many seals were counted?";
        $("question").dispatchEvent(new Event("input"));
        $("chooseFile").click();
        await until(() => !$("consent").hidden && $("preview").textContent.includes("17 seals"), "review local text");
        expect($("permissionTitle").textContent.includes("coastal-survey.md") && !$("permissionTitle").textContent.includes("/"), "only display name");
        expect($("send").disabled && $("consent").querySelector("details").open && !$("preview").textContent.includes("\r"), "review before send");
        expect(!location.href.includes("coastal-survey"), "filename exposed");
        await until(() => $("stream").getBoundingClientRect().bottom + 8 <= $("consent").getBoundingClientRect().top, "excerpt spacing");
        expect($("approve").textContent === "Attach once", "unclear next action");
        expect($("approve").getBoundingClientRect().bottom < $("consent").getBoundingClientRect().bottom, "visible approval");
        expect($("preview").getBoundingClientRect().bottom <= $("approve").getBoundingClientRect().top, "approval covers preview");
    )"sv);
    EXPECT_EQ(session->picks, 2u);
    EXPECT_EQ(session->requests, 1u);
    screenshot(*view, "chat-file.png"sv);
    run(*view, R"(
        $("approve").click();
        await until(() => !$("attached").hidden && !$("send").disabled, "approve local excerpt");
        expect($("question").value === "How many seals were counted?", "file lost the current draft");
    )"sv);
    run(*view, R"(
        $("note").click();
        await until(() => $("feedback").querySelector("a")?.href.includes("about:notes?id="), "save as note");
        $("usage").click();
        await until(() => $("meter").open && $("today").textContent.includes("1 / 30"), "meter");
        $("closeMeter").click();
        $("question").value = "How does the water return?";
        $("question").dispatchEvent(new Event("input"));
        $("send").click();
        await until(() => !!document.querySelector(".streaming"), "follow up");
    )"sv);
    EXPECT_EQ(session->requests, 2u);
    EXPECT(session->body.contains("17 seals"sv));
    EXPECT(!session->body.contains("coastal-survey"sv));
    EXPECT(!session->body.contains("Atlantic"sv));
    EXPECT(!session->body.contains("kilometres"sv));
    EXPECT(session->body.contains("still there"sv));
    session->deltas("data: {\"choices\":[{\"delta\":{\"content\":\"<img src=x onerror=alert(1)>\"}}]}\n\n"sv);
    run(*view, R"(
        await until(() => $("messages").textContent.includes("<img"), "partial output");
        expect(!$("messages").querySelector("img"), "markup from provider");
        $("stop").click();
        await until(() => $("stop").hidden && $("question").value.includes("return"), "stop");
        expect(!document.querySelector(".streaming"), "stopped turn still streaming");
        $("settings").click();
        await until(() => $("options").open && $("models").disabled, "settings auto-load");
        await epoch.invoke("chat:state", {});
        $("provider").value="openai";
        $("provider").dispatchEvent(new Event("change"));
        await until(() => $("modelPicker").hidden && $("addKey").textContent === "Add API key", "hidden picker without key");
        $("addKey").click();
        await until(() => !$("forgetKey").hidden && !$("modelPicker").hidden && $("models").disabled, "native key save");
        await epoch.invoke("chat:state", {});
    )"sv);
    EXPECT(session->cancelled && session->saved_key);
    EXPECT_EQ(session->requests, 4u);
    session->deltas(R"({"data":[{"id":"gpt-6-luna"}]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && $("models").value === "gpt-6-luna", "openai models");
        $("models").value = "*other*";
        $("models").dispatchEvent(new Event("change"));
        expect(!$("customModel").hidden, "other model input");
        $("modelId").value = "example-small";
        $("inputRate").value = "1.25";
        $("outputRate").value = "4.5";
        $("budget").value = "1.50";
    )"sv);
    screenshot(*view, "chat-options.png"sv);
    run(*view, R"(
        $("save").click();
        await until(() => !$("options").open && $("model").textContent.includes("example-small"), "saved settings");
        $("send").click();
        await until(() => $("feedback").textContent.includes("different provider"), "provider switch guard");
        $("new").click();
        await until(() => !$("intro").hidden, "new chat");
        $("question").value="What is a tide?";
        $("question").dispatchEvent(new Event("input"));
        $("send").click();
        await until(() => !!document.querySelector(".streaming"), "remote fixture send");
    )"sv);
    EXPECT_EQ(session->requests, 5u);
    EXPECT(!session->body.contains("17 seals"sv));
    EXPECT_EQ(session->last_provider, "openai"sv);
    session->cancelled = false;
    run(*view, R"(
        $("settings").click();
        await until(() => $("options").open, "settings while sending");
        $("disable").click();
        await until(() => !$("off").hidden && !$("options").open, "chat off");
        expect(!$("messages").textContent && !$("history").textContent && !$("preview").textContent, "retained data");
    )"sv);
    EXPECT(session->cancelled);
    is_private = true;
    load(*view, "about:blank"sv);
    load(*view, "about:chat"sv);
    run(*view, R"(
        await until(() => $("offDescription").textContent.includes("private windows"), "private chat");
        expect($("enable").hidden && $("shell").hidden, "chat exposed");
    )"sv);
}

TEST_CASE(chat_model_picker_loads_filters_preselects_and_switches_from_composer)
{
    Test::HeadlessTestEnvironment environment { "TestEpochChatPicker"sv, 105 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Fixture> session;
    HashTable<String> saved_keys;
    WebView::WebUI::add_application_page("chat"_string, "Chat"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session)
                session = make<Fixture>(page, false, saved_keys);
            session->receive(name, data); },
        .on_close = [&](u64) { session.clear(); },
    });
    ScopeGuard reset_callbacks([] { WebView::ApplicationWebUI::set_callbacks({}); });
    auto view = make_view();
    load(*view, "about:chat"sv);
    run(*view, R"(await until(() => !$("off").hidden, "chat off");)"sv);
    VERIFY(session);
    session->active = true;
    run(*view, R"(
        $("enable").click();
        await until(() => $("options").open && $("models").disabled && $("models").options[0]?.text === "Loading models…", "ollama auto-load");
        await epoch.invoke("chat:state", {});
    )"sv);
    EXPECT_EQ(session->requests, 1u);
    EXPECT_EQ(session->last_provider, "ollama"sv);
    session->fail(true, {});
    run(*view, R"(
        await until(() => !$("models").disabled && !!$("optionStatus").textContent, "ollama failure");
        expect($("optionStatus").textContent.includes("Ollama"), "status line error");
        expect(!$("modelPicker").hidden && $("models").value === "*other*" && !$("customModel").hidden, "other fallback usable after failure");
        $("provider").value = "openai";
        $("provider").dispatchEvent(new Event("change"));
        await until(() => $("modelPicker").hidden, "picker hidden without key");
        expect($("addKey").textContent === "Add API key" && $("forgetKey").hidden, "only add key shown");
        let missingKeyRejected = false;
        try { await epoch.invoke("chat:refresh", { provider: "openai" }); }
        catch (e) { missingKeyRejected = e.message.includes("Keychain"); }
        expect(missingKeyRejected, "bridge rejects refresh without key");
        $("addKey").click();
        await until(() => !$("forgetKey").hidden && !$("modelPicker").hidden && $("models").disabled && $("models").options[0]?.text === "Loading models…", "load right after key save");
        await epoch.invoke("chat:state", {});
    )"sv);
    EXPECT_EQ(session->requests, 1u + 1u);
    EXPECT_EQ(session->last_provider, "openai"sv);
    // Drop transient activation before models finish to verify first-setup auto-save works without extra activation.
    session->active = false;
    session->deltas(R"({"data":[
        {"id":"zeta-chat","created":400},
        {"id":"text-embedding-3-large","created":900},
        {"id":"nomic-EMBED-text"},
        {"id":"gpt-4o-mini-TTS"},
        {"id":"whisper-1"},
        {"id":"gpt-4o-transcribe"},
        {"id":"dall-e-3"},
        {"id":"gpt-image-1"},
        {"id":"omni-moderation-latest"},
        {"id":"gpt-4o-audio-preview"},
        {"id":"gpt-realtime"},
        {"id":"gpt-5-mini","created":200},
        {"id":"alpha-chat"},
        {"id":"gpt-6-luna","created":300},
        {"id":"gpt-5-mini","created":200}
    ]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && $("model").textContent.includes("gpt-6-luna") && $("choose").hidden, "first setup auto-save");
        const values = [...$("models").options].map(o => o.value);
        expect(JSON.stringify(values) === JSON.stringify(["zeta-chat", "gpt-6-luna", "gpt-5-mini", "alpha-chat", "*other*"]), "newest first, filtered: " + JSON.stringify(values));
        expect($("models").value === "gpt-6-luna" && $("customModel").hidden, "default preselected");
        $("closeOptions").click();
        await until(() => !$("options").open, "close options");
        $("question").value = "Hello";
        $("question").dispatchEvent(new Event("input"));
        expect(!$("send").disabled, "ready to send right after key save");
    )"sv);
    session->active = true;
    run(*view, R"(
        $("model").click();
        await until(() => !$("modelMenu").hidden, "open composer menu");
        const menuLabels = [...$("modelMenu").querySelectorAll(".menuItem")].map(el => el.textContent);
        expect(JSON.stringify(menuLabels) === JSON.stringify(["zeta-chat", "gpt-6-luna", "gpt-5-mini", "alpha-chat", "Chat settings…"]), "composer menu items");
        expect($("modelMenu").querySelector('[data-model="gpt-6-luna"]').getAttribute("aria-checked") === "true", "current model checked");
        $("modelMenu").dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true }));
        expect($("modelMenu").hidden && document.activeElement === $("model"), "escape restores focus");
        $("model").dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowDown", bubbles: true, cancelable: true }));
        await until(() => !$("modelMenu").hidden && document.activeElement?.dataset?.model === "gpt-6-luna", "arrow opens menu at current");
        $("modelMenu").dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowDown", bubbles: true, cancelable: true }));
        expect(document.activeElement?.dataset?.model === "gpt-5-mini", "arrow moves to next model");
        $("modelMenu").dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true, cancelable: true }));
        await until(() => $("modelMenu").hidden && $("model").textContent.includes("gpt-5-mini"), "composer switch without dialog");
        expect(!$("options").open, "dialog stayed closed");
    )"sv);
    EXPECT_EQ(session->requests, 2u);

    // Fresh page session: composer menu fetches once, shows Loading models..., then reuses session cache.
    load(*view, "about:blank"sv);
    load(*view, "about:chat"sv);
    run(*view, R"(
        await until(() => !$("shell").hidden && $("model").textContent.includes("gpt-5-mini"), "fresh session");
        expect(!$("options").open, "no modal when model already set");
    )"sv);
    VERIFY(session);
    session->active = true;
    run(*view, R"(
        $("model").click();
        await until(() => !$("modelMenu").hidden && $("modelMenu").textContent.includes("Loading models…"), "menu loading state");
        await epoch.invoke("chat:state", {});
    )"sv);
    EXPECT_EQ(session->requests, 1u);
    session->deltas(R"({"data":[{"id":"alpha-chat"},{"id":"gpt-6-luna"},{"id":"gpt-5-mini"}]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !!$("modelMenu").querySelector('[data-model="alpha-chat"]'), "menu loaded");
        expect($("modelMenu").querySelector('[data-model="gpt-5-mini"]').getAttribute("aria-checked") === "true", "saved model checked");
        $("modelMenu").querySelector('[data-model="alpha-chat"]').click();
        await until(() => $("modelMenu").hidden && $("model").textContent.includes("alpha-chat"), "click model saves");
        $("model").click();
        await until(() => !$("modelMenu").hidden && !!$("modelMenu").querySelector(".menuSettings"), "menu reused cache");
        $("modelMenu").querySelector(".menuSettings").click();
        await until(() => $("modelMenu").hidden && $("options").open && $("models").disabled, "Chat settings item opens dialog");
        await epoch.invoke("chat:state", {});
    )"sv);
    EXPECT_EQ(session->requests, 2u);
    // Saved model omitted from returned list stays visible and preselected; Other model fallback + rates follow model.
    session->deltas(R"({"data":[{"id":"gpt-6-luna"},{"id":"gpt-5-mini"}]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && $("models").value === "alpha-chat", "missing saved model kept preselected");
        $("models").value = "*other*";
        $("models").dispatchEvent(new Event("change"));
        expect(!$("customModel").hidden, "custom field revealed");
        $("modelId").value = "custom-unlisted";
        $("inputRate").value = "1.5";
        $("outputRate").value = "6";
        $("save").click();
        await until(() => !$("options").open && $("model").textContent.includes("custom-unlisted"), "saved custom model");
        $("settings").click();
        await until(() => $("options").open && $("models").disabled, "settings auto-load with saved key");
        await epoch.invoke("chat:state", {});
    )"sv);
    EXPECT_EQ(session->requests, 3u);
    session->deltas(R"({"data":[{"id":"gpt-6-luna"}]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && $("models").value === "custom-unlisted", "saved unlisted model preselected on reopen");
        expect($("inputRate").value === "1.5" && $("outputRate").value === "6", "rates loaded for chosen model");
        $("models").value = "gpt-6-luna";
        $("models").dispatchEvent(new Event("change"));
        expect($("inputRate").value === "" && $("outputRate").value === "" && $("customModel").hidden, "rates clear on model switch");
        $("models").value = "custom-unlisted";
        $("models").dispatchEvent(new Event("change"));
        expect($("inputRate").value === "1.5" && $("outputRate").value === "6", "rates restore for saved model");
        $("provider").value = "anthropic";
        $("provider").dispatchEvent(new Event("change"));
        await until(() => $("modelPicker").hidden, "unkeyed provider hides picker");
        $("provider").value = "openai";
        $("provider").dispatchEvent(new Event("change"));
        await until(() => !$("modelPicker").hidden && $("models").disabled, "re-load on keyed provider");
        await epoch.invoke("chat:state", {});
    )"sv);
    EXPECT_EQ(session->requests, 4u);
    session->deltas(R"({"data":[{"id":"gpt-6-luna"}]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && !$("forgetKey").hidden, "loaded before key removal");
        $("forgetKey").click();
        await until(() => $("confirm").open, "confirm key removal");
        $("yes").click();
        await until(() => $("modelPicker").hidden && $("forgetKey").hidden, "picker hidden after key removal");
    )"sv);
}
