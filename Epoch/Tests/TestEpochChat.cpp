/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <AK/Base64.h>
#include <AK/HashTable.h>
#include <AK/ScopeGuard.h>
#include <Epoch/ChatBridge.h>
#include <Epoch/ChatPdf.h>
#include <Epoch/Voice.h>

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
    String save_image_path;
    ByteString body;
    String last_kind;
    String last_provider;
    size_t requests { 0 };
    size_t saved_images { 0 };
    size_t copied_images { 0 };
    String last_copied_mime;
    ByteString last_copied_image;

    bool has_voice { false };
    bool has_speech { false };
    size_t recogniser_starts { 0 };
    size_t recogniser_stops { 0 };
    bool recogniser_listening { false };
    Epoch::RecognitionCallbacks recogniser_callbacks;
    size_t speak_calls { 0 };
    size_t voice_stops { 0 };
    Vector<String> spoken_texts;
    Function<void(bool)> speak_done;
    Function<void()> silence_callback;
    bool hold_ready { false };

    void emit_partial(StringView text)
    {
        if (recogniser_listening && recogniser_callbacks.on_partial)
            recogniser_callbacks.on_partial(MUST(String::from_utf8(text)));
    }
    void emit_final(StringView text)
    {
        if (recogniser_listening && recogniser_callbacks.on_final) {
            recogniser_listening = false;
            recogniser_callbacks.on_final(MUST(String::from_utf8(text)));
        }
    }
    void emit_error(bool denied)
    {
        if (recogniser_listening && recogniser_callbacks.on_error) {
            recogniser_listening = false;
            recogniser_callbacks.on_error(denied);
        }
    }
    void ready()
    {
        if (recogniser_listening && recogniser_callbacks.on_ready)
            recogniser_callbacks.on_ready();
    }
    void fire_silence()
    {
        if (silence_callback)
            silence_callback();
    }
    void finish_speaking(bool ok = true)
    {
        auto cb = move(speak_done);
        if (cb)
            cb(ok);
    }

    void deltas(StringView bytes) { receive_bytes(bytes.bytes()); }
    void complete() { finish(false, 200); }
    void fail(bool error, Optional<u32> status, ByteString error_body = {}) { finish(error, status, move(error_body)); }

private:
    virtual bool take_activation() override { return active; }
    virtual bool voice_available() const override { return has_voice; }
    virtual bool speech_available() const override { return has_speech; }
    virtual OwnPtr<Epoch::SpeechRecogniser> make_recogniser() override
    {
        class FakeRecogniser final : public Epoch::SpeechRecogniser {
        public:
            explicit FakeRecogniser(Fixture& owner)
                : m_owner(owner)
            {
            }
            virtual Epoch::VoiceAvailability availability() const override
            {
                return m_owner.has_voice ? Epoch::VoiceAvailability::Available : Epoch::VoiceAvailability::Unavailable;
            }
            virtual void start(Epoch::RecognitionCallbacks cb) override
            {
                ++m_owner.recogniser_starts;
                m_owner.recogniser_listening = true;
                m_owner.recogniser_callbacks = move(cb);
                if (!m_owner.hold_ready)
                    m_owner.ready();
            }
            virtual void stop() override
            {
                if (m_owner.recogniser_listening) {
                    m_owner.recogniser_listening = false;
                    m_owner.recogniser_callbacks = {};
                }
                ++m_owner.recogniser_stops;
            }
            virtual bool is_listening() const override { return m_owner.recogniser_listening; }

        private:
            Fixture& m_owner;
        };
        return make<FakeRecogniser>(*this);
    }
    virtual OwnPtr<Epoch::Voice> make_voice() override
    {
        class FakeVoice final : public Epoch::Voice {
        public:
            explicit FakeVoice(Fixture& owner)
                : m_owner(owner)
            {
            }
            virtual bool speak(String const& text, u32, Function<void(bool)> done) override
            {
                ++m_owner.speak_calls;
                m_owner.spoken_texts.append(text);
                m_owner.speak_done = move(done);
                return true;
            }
            virtual void stop() override
            {
                ++m_owner.voice_stops;
                m_owner.speak_done = nullptr;
            }

        private:
            Fixture& m_owner;
        };
        return make<FakeVoice>(*this);
    }
    virtual void start_voice_silence_timer(u32, Function<void()> cb) override { silence_callback = move(cb); }
    virtual void stop_voice_silence_timer() override { silence_callback = nullptr; }
    virtual void send(String const& name, JsonValue const& payload) override
    {
        EXPECT(!payload.serialized().contains("keychain-fixture-only"sv));
        if (auto* ui = WebView::ApplicationWebUI::find(m_page))
            ui->send_to_page(name, payload);
    }
    virtual void request(String provider, String kind, ByteString key, ByteString data, ByteString) override
    {
        ++requests;
        if (provider == "ollama"sv)
            EXPECT(key.is_empty());
        else
            EXPECT_EQ(key, "keychain-fixture-only"sv);
        last_provider = provider;
        last_kind = move(kind);
        body = move(data);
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
    virtual void choose_save_image(JsonValue id, String name, String) override
    {
        ++saved_images;
        image_save_chosen(move(id), move(name), save_image_path);
    }
    virtual bool copy_image(StringView mime, ReadonlyBytes bytes) override
    {
        ++copied_images;
        last_copied_mime = MUST(String::from_utf8(mime));
        last_copied_image = ByteString::copy(bytes);
        return true;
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
        for (const method of ["chat:slot","chat:route","chat:chunk","chat:capture","chat:begin","chat:beginImage","chat:imageCheck","chat:exportImage","chat:keyChanged","chat:finish","chat:memorySlot","chat:memoryList","chat:file","chat:release","chat:barMode","chat:setBarMode","chat:barDraft","chat:toolDone","chat:agentTabEvent","chat:agentPause","reading:get","docs:list","restyle:state","restyle:effective","restyle:forPage","restyle:activeList","restyle:setEnabled","restyle:remove","restyle:turnOff","voice:canDictate","voice:prepareDictation","voice:prepareQuestion","voice:prepareSpeech"]) {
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
    EXPECT(session->last_kind == "models"sv && session->body.is_empty());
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
        catch (e) { missingKeyRejected = e.message.includes("Keychain") || e.message.includes("keyring"); }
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
        {"id":"gpt-image-2.6-flare"},
        {"id":"omni-moderation-latest"},
        {"id":"gpt-4o-audio-preview"},
        {"id":"gpt-realtime"},
        {"id":"gpt-6.1-terra","created":200},
        {"id":"alpha-chat"},
        {"id":"gpt-6-luna","created":300},
        {"id":"gpt-6.1-terra","created":200}
    ]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && $("model").textContent.includes("gpt-6-luna") && $("choose").hidden, "first setup auto-save");
        const values = [...$("models").options].map(o => o.value);
        expect(JSON.stringify(values) === JSON.stringify(["zeta-chat", "gpt-6-luna", "gpt-6.1-terra", "alpha-chat", "*other*"]), "newest first, filtered: " + JSON.stringify(values));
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
        expect(JSON.stringify(menuLabels) === JSON.stringify(["zeta-chat", "gpt-6-luna", "gpt-6.1-terra", "alpha-chat", "Chat settings…"]), "composer menu items");
        expect($("modelMenu").querySelector('[data-model="gpt-6-luna"]').getAttribute("aria-checked") === "true", "current model checked");
        $("modelMenu").dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true, cancelable: true }));
        expect($("modelMenu").hidden && document.activeElement === $("model"), "escape restores focus");
        $("model").dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowDown", bubbles: true, cancelable: true }));
        await until(() => !$("modelMenu").hidden && document.activeElement?.dataset?.model === "gpt-6-luna", "arrow opens menu at current");
        $("modelMenu").dispatchEvent(new KeyboardEvent("keydown", { key: "ArrowDown", bubbles: true, cancelable: true }));
        expect(document.activeElement?.dataset?.model === "gpt-6.1-terra", "arrow moves to next model");
        $("modelMenu").dispatchEvent(new KeyboardEvent("keydown", { key: "Enter", bubbles: true, cancelable: true }));
        await until(() => $("modelMenu").hidden && $("model").textContent.includes("gpt-6.1-terra"), "composer switch without dialog");
        expect(!$("options").open, "dialog stayed closed");
    )"sv);
    EXPECT_EQ(session->requests, 2u);

    // Fresh page session: composer menu fetches once, shows Loading models..., then reuses session cache.
    load(*view, "about:blank"sv);
    load(*view, "about:chat"sv);
    run(*view, R"(
        await until(() => !$("shell").hidden && $("model").textContent.includes("gpt-6.1-terra"), "fresh session");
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
    session->deltas(R"({"data":[{"id":"alpha-chat"},{"id":"gpt-6-luna"},{"id":"gpt-6.1-terra"}]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !!$("modelMenu").querySelector('[data-model="alpha-chat"]'), "menu loaded");
        expect($("modelMenu").querySelector('[data-model="gpt-6.1-terra"]').getAttribute("aria-checked") === "true", "saved model checked");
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
    session->deltas(R"({"data":[{"id":"gpt-6-luna"},{"id":"gpt-6.1-terra"}]})"sv);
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

namespace {

u32 crc32(ReadonlyBytes data)
{
    u32 crc = 0xffffffffu;
    for (u8 byte : data) {
        crc ^= byte;
        for (int i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
    }
    return ~crc;
}

void append_be32(ByteBuffer& out, u32 value)
{
    u8 bytes[4] = {
        static_cast<u8>((value >> 24) & 0xff),
        static_cast<u8>((value >> 16) & 0xff),
        static_cast<u8>((value >> 8) & 0xff),
        static_cast<u8>(value & 0xff),
    };
    MUST(out.try_append(bytes, 4));
}

void append_png_chunk(ByteBuffer& png, ReadonlyBytes kind, ReadonlyBytes body)
{
    append_be32(png, static_cast<u32>(body.size()));
    MUST(png.try_append(kind));
    MUST(png.try_append(body));
    ByteBuffer crc_input;
    MUST(crc_input.try_append(kind));
    MUST(crc_input.try_append(body));
    append_be32(png, crc32(crc_input.bytes()));
}

ByteBuffer make_test_png(u32 width, u32 height, StringView secret_text)
{
    ByteBuffer raw;
    for (u32 y = 0; y < height; ++y) {
        MUST(raw.try_append(static_cast<u8>(0))); // Filter 0
        for (u32 x = 0; x < width; ++x) {
            // Coastal sky, horizon, Prussian blue sea, and a warm lighthouse silhouette.
            bool in_tower = x >= width * 68 / 100 && x <= width * 75 / 100 && y >= height * 28 / 100 && y <= height * 62 / 100;
            bool in_lantern = x >= width * 69 / 100 && x <= width * 74 / 100 && y >= height * 24 / 100 && y < height * 28 / 100;
            u8 r = 0, g = 0, b = 0;
            if (in_lantern) {
                r = 246;
                g = 91;
                b = 35;
            } else if (in_tower) {
                r = 248;
                g = 246;
                b = 240;
            } else if (y < height * 58 / 100) {
                r = static_cast<u8>(232 - y * 24 / height);
                g = static_cast<u8>(235 - y * 16 / height);
                b = static_cast<u8>(238 - y * 8 / height);
            } else {
                u32 sea = y - height * 58 / 100;
                r = static_cast<u8>(28 + sea * 10 / height);
                g = static_cast<u8>(68 + sea * 16 / height);
                b = static_cast<u8>(104 + sea * 20 / height);
            }
            u8 rgb[3] = { r, g, b };
            MUST(raw.try_append(rgb, 3));
        }
    }

    ByteBuffer zlib;
    u8 zlib_hdr[2] = { 0x78, 0x01 };
    MUST(zlib.try_append(zlib_hdr, 2));
    size_t offset = 0;
    while (offset < raw.size()) {
        size_t len = min<size_t>(65535, raw.size() - offset);
        bool final_block = (offset + len == raw.size());
        u8 block_hdr[5] = {
            static_cast<u8>(final_block ? 0x01 : 0x00),
            static_cast<u8>(len & 0xff),
            static_cast<u8>((len >> 8) & 0xff),
            static_cast<u8>((~len) & 0xff),
            static_cast<u8>(((~len) >> 8) & 0xff),
        };
        MUST(zlib.try_append(block_hdr, 5));
        MUST(zlib.try_append(raw.bytes().slice(offset, len)));
        offset += len;
    }
    u32 s1 = 1, s2 = 0;
    for (u8 byte : raw.bytes()) {
        s1 = (s1 + byte) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    append_be32(zlib, (s2 << 16) | s1);

    ByteBuffer png;
    static constexpr u8 sig[8] = { 0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a };
    MUST(png.try_append(sig, 8));
    ByteBuffer ihdr;
    append_be32(ihdr, width);
    append_be32(ihdr, height);
    u8 ihdr_tail[5] = { 8, 2, 0, 0, 0 };
    MUST(ihdr.try_append(ihdr_tail, 5));
    append_png_chunk(png, "IHDR"sv.bytes(), ihdr.bytes());
    if (!secret_text.is_empty())
        append_png_chunk(png, "tEXt"sv.bytes(), secret_text.bytes());
    append_png_chunk(png, "IDAT"sv.bytes(), zlib.bytes());
    append_png_chunk(png, "IEND"sv.bytes(), {});
    return png;
}

ByteString make_test_pdf(Vector<Vector<ByteString>> const& pages)
{
    StringBuilder pdf;
    pdf.append("%PDF-1.4\n"sv);
    Vector<size_t> offsets;
    auto add_obj = [&](StringView body) {
        offsets.append(pdf.length());
        pdf.appendff("{} 0 obj\n{}\nendobj\n", offsets.size(), body);
    };
    add_obj("<< /Type /Catalog /Pages 2 0 R >>"sv);
    StringBuilder kids;
    for (size_t i = 0; i < pages.size(); ++i) {
        if (i > 0)
            kids.append(' ');
        kids.appendff("{} 0 R", 4 + i * 2);
    }
    add_obj(MUST(String::formatted("<< /Type /Pages /Kids [{}] /Count {} >>", kids.string_view(), pages.size())));
    add_obj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"sv);
    for (size_t i = 0; i < pages.size(); ++i) {
        size_t content_id = 5 + i * 2;
        add_obj(MUST(String::formatted("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> /Contents {} 0 R >>", content_id)));
        StringBuilder stream_body;
        stream_body.append("BT /F1 12 Tf 72 740 Td "sv);
        for (size_t line_idx = 0; line_idx < pages[i].size(); ++line_idx) {
            if (line_idx > 0)
                stream_body.append("0 -16 Td "sv);
            stream_body.append('(');
            for (char c : pages[i][line_idx]) {
                if (c == '(' || c == ')' || c == '\\')
                    stream_body.append('\\');
                stream_body.append(c);
            }
            stream_body.append(") Tj "sv);
        }
        stream_body.append("ET"sv);
        add_obj(MUST(String::formatted("<< /Length {} >>\nstream\n{}\nendstream", stream_body.length(), stream_body.string_view())));
    }
    size_t xref_offset = pdf.length();
    pdf.appendff("xref\n0 {}\n0000000000 65535 f \n", offsets.size() + 1);
    for (size_t off : offsets)
        pdf.appendff("{:010} 00000 n \n", off);
    pdf.appendff("trailer\n<< /Size {} /Root 1 0 R >>\nstartxref\n{}\n%%EOF\n", offsets.size() + 1, xref_offset);
    return pdf.to_byte_string();
}

}

TEST_CASE(chat_handles_pictures_pdfs_and_image_generation)
{
    Test::HeadlessTestEnvironment environment { "TestEpochChatMedia"sv, 120 };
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

    // 1. Enable on Ollama and check image controls are hidden for non-image providers.
    run(*view, R"(
        $("enable").click();
        await until(() => $("options").open && $("provider").value === "ollama", "enable ollama");
        expect($("imageModelPicker").hidden && $("createImage").hidden, "image controls hidden on ollama");
        $("provider").value = "openai";
        $("provider").dispatchEvent(new Event("change"));
        await until(() => $("modelPicker").hidden && $("imageModelPicker").hidden, "wait for openai key");
        $("addKey").click();
        await until(() => !$("modelPicker").hidden && !$("imageModelPicker").hidden && $("models").disabled, "openai models loading");
        await epoch.invoke("chat:state", {});
    )"sv);
    session->deltas(R"({"data":[
        {"id":"gpt-6-luna","created":500},
        {"id":"dall-e-3","created":100},
        {"id":"gpt-image-2.6-flare","created":400}
    ]})"sv);
    session->complete();
    run(*view, R"JS(
        await until(() => !$("models").disabled && $("model").textContent.includes("gpt-6-luna"), "openai ready");
        const imgOpts = [...$("imageModels").options].map(o => o.value);
        expect(JSON.stringify(imgOpts) === JSON.stringify(["", "gpt-image-2.6-flare", "dall-e-3", "*other*"]), "image models newest first: " + JSON.stringify(imgOpts));
        expect($("imageModels").options[0].text === "Automatic (gpt-image-2.6-flare)", "automatic image model label");
        expect($("imageModels").value === "", "automatic selected");
        $("closeOptions").click();
        await until(() => !$("options").open && !$("createImage").hidden, "createImage shown for openai");
    )JS"sv);

    // 2. Picture attachment: consent thumbnail, metadata stripped, OpenAI vision body, provider error.
    auto png_bytes = make_test_png(240, 160, "GPS_SECRET_51_5074"sv);
    auto png_path = LexicalPath::join(environment.directory(), "harbour-photo.png"sv).string();
    {
        auto file = TRY_OR_FAIL(Core::File::open(png_path, Core::File::OpenMode::Write));
        TRY_OR_FAIL(file->write_until_depleted(png_bytes.bytes()));
    }
    session->chosen_file = MUST(String::from_utf8(png_path.view()));
    run(*view, R"(
        $("question").value = "What is shown on this headland?";
        $("question").dispatchEvent(new Event("input"));
        $("chooseFile").click();
        await until(() => !$("consent").hidden && !$("previewMedia").hidden && $("previewImage").complete && $("previewImage").naturalWidth === 240, "picture thumbnail consent");
        expect($("consent").querySelector("details").hidden, "text details hidden for picture");
        expect($("permissionTitle").textContent.includes("harbour-photo.png"), "picture filename in consent");
        expect($("approve").textContent === "Attach once" && $("send").disabled, "consent gating");
        const raw = atob($("previewImage").src.split(",")[1]);
        expect(!raw.includes("tEXt") && !raw.includes("GPS_SECRET"), "metadata stripped from thumbnail");
    )"sv);
    screenshot(*view, "chat-picture.png"sv);
    run(*view, R"(
        $("approve").click();
        await until(() => !$("attached").hidden && !$("send").disabled, "approve picture");
        $("send").click();
        await until(() => !!document.querySelector(".streaming"), "sending picture");
    )"sv);
    EXPECT_EQ(session->last_kind, "chat"sv);
    EXPECT(!session->body.contains("harbour-photo"sv));
    EXPECT(!session->body.contains("GPS_SECRET"sv));
    auto openai_body = MUST(JsonValue::from_string(session->body)).as_object();
    auto const& openai_input = openai_body.get_array("input"sv).value();
    auto const& openai_content = openai_input.at(openai_input.size() - 1).as_object().get_array("content"sv).value();
    EXPECT_EQ(openai_content.size(), 2u);
    EXPECT_EQ(openai_content.at(0).as_object().get_string("type"sv), "input_text"sv);
    EXPECT_EQ(openai_content.at(1).as_object().get_string("type"sv), "input_image"sv);
    EXPECT(openai_content.at(1).as_object().get_string("image_url"sv)->starts_with_bytes("data:image/png;base64,"sv));

    // Model that cannot take pictures surfaces the sanitized provider error.
    session->fail(false, 400, R"({"error":{"message":"This model does not accept image inputs"}})"_string.to_byte_string());
    run(*view, R"(
        await until(() => $("feedback").textContent.includes("does not accept image inputs"), "vision error surfaced");
        expect($("question").value.includes("headland"), "prompt preserved on failure");
    )"sv);

    // 3. Switch to Anthropic: verify image creation stays hidden and Anthropic image block precedes text.
    run(*view, R"(
        $("settings").click();
        await until(() => $("options").open, "settings");
        $("provider").value = "anthropic";
        $("provider").dispatchEvent(new Event("change"));
        await until(() => $("modelPicker").hidden && $("imageModelPicker").hidden, "anthropic unkeyed");
        $("addKey").click();
        await until(() => !$("modelPicker").hidden && $("imageModelPicker").hidden && $("models").disabled, "anthropic loading");
        await epoch.invoke("chat:state", {});
    )"sv);
    session->deltas(R"({"data":[{"id":"claude-sonnet-5-6"}]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && $("models").value === "claude-sonnet-5-6", "anthropic models");
        $("save").click();
        await until(() => !$("options").open && $("createImage").hidden, "createImage hidden on anthropic");
        const gen = await epoch.invoke("chat:generateImage", { provider: "anthropic", prompt: "Wave" });
        expect(gen && !gen.ok && gen.message.includes("provider"), "generateImage refused for anthropic");
        $("chooseFile").click();
        await until(() => !$("consent").hidden && $("previewImage").naturalWidth === 240, "reattach picture on anthropic");
        $("approve").click();
        await until(() => !$("attached").hidden && !$("send").disabled, "approve anthropic picture");
        $("send").click();
        await until(() => !!document.querySelector(".streaming"), "sending anthropic picture");
    )"sv);
    auto ant_body = MUST(JsonValue::from_string(session->body)).as_object();
    auto const& ant_messages = ant_body.get_array("messages"sv).value();
    auto const& ant_content = ant_messages.at(ant_messages.size() - 1).as_object().get_array("content"sv).value();
    EXPECT_EQ(ant_content.size(), 2u);
    EXPECT_EQ(ant_content.at(0).as_object().get_string("type"sv), "image"sv);
    EXPECT_EQ(ant_content.at(0).as_object().get_object("source"sv)->get_string("media_type"sv), "image/png"sv);
    EXPECT_EQ(ant_content.at(1).as_object().get_string("type"sv), "text"sv);
    session->deltas("data: {\"type\":\"content_block_delta\",\"delta\":{\"type\":\"text_delta\",\"text\":\"A white lighthouse stands above the tide.\"}}\n\ndata: {\"type\":\"message_stop\"}\n\n"sv);
    session->complete();
    run(*view, R"(
        await until(() => $("messages").textContent.includes("white lighthouse"), "anthropic reply finished");
        const savedThread = await epoch.invoke("chat:get", { id: new URLSearchParams(location.hash.slice(1)).get("id") });
        expect(!JSON.stringify(savedThread).includes("data:image/png"), "attached image not saved in thread");
    )"sv);

    // 4. PDF attachment: multi-page PDF truncated with "First N pages" note + short PDF without truncation.
    Vector<Vector<ByteString>> long_pages;
    for (int i = 1; i <= 20; ++i) {
        Vector<ByteString> lines;
        lines.append(ByteString::formatted("Page {} of the coastal tide survey.", i));
        for (int j = 0; j < 28; ++j)
            lines.append("Tidal range observation along the rocky foreshore.");
        long_pages.append(move(lines));
    }
    auto long_pdf = make_test_pdf(long_pages);
    auto long_pdf_path = LexicalPath::join(environment.directory(), "tide-survey.pdf"sv).string();
    {
        auto file = TRY_OR_FAIL(Core::File::open(long_pdf_path, Core::File::OpenMode::Write));
        TRY_OR_FAIL(file->write_until_depleted(long_pdf.bytes()));
    }
    auto portable_long = Epoch::extract_pdf_text_portable(long_pdf_path.view(), 24 * 1024);
    VERIFY(portable_long.has_value());
    EXPECT(portable_long->text.contains("Page 1 of the coastal tide survey"sv));
    EXPECT_EQ(portable_long->total_pages, 20u);
    EXPECT(portable_long->truncated);
    EXPECT(portable_long->shown_pages < 20u);
    session->chosen_file = MUST(String::from_utf8(long_pdf_path.view()));
    run(*view, R"(
        $("new").click();
        await until(() => !$("intro").hidden, "new chat for pdf");
        $("question").value = "Summarise this PDF";
        $("question").dispatchEvent(new Event("input"));
        $("chooseFile").click();
        await until(() => !$("consent").hidden && $("preview").textContent.includes("Page 1 of the coastal tide survey"), "pdf consent");
        expect($("consent").querySelector("details").open && $("previewMedia").hidden, "pdf shows text details");
        expect($("permissionTitle").textContent.includes("tide-survey.pdf"), "pdf name in title");
        expect(/First \d+ pages? of 20/.test($("permissionHint").textContent), "pdf truncation note: " + $("permissionHint").textContent);
        $("approve").click();
        await until(() => !$("attached").hidden && !$("send").disabled, "approve pdf");
        $("send").click();
        await until(() => !!document.querySelector(".streaming"), "send pdf");
    )"sv);
    EXPECT(session->body.contains("Page 1 of the coastal tide survey"sv));
    EXPECT(!session->body.contains("tide-survey"sv));
    session->deltas("data: {\"type\":\"content_block_delta\",\"delta\":{\"type\":\"text_delta\",\"text\":\"Recorded tidal measurements.\"}}\n\ndata: {\"type\":\"message_stop\"}\n\n"sv);
    session->complete();
    run(*view, R"(
        await until(() => $("messages").textContent.includes("Recorded tidal measurements"), "pdf reply done");
    )"sv);

    auto short_pdf = make_test_pdf({ { "Single page tide summary." } });
    auto short_pdf_path = LexicalPath::join(environment.directory(), "short-note.pdf"sv).string();
    {
        auto file = TRY_OR_FAIL(Core::File::open(short_pdf_path, Core::File::OpenMode::Write));
        TRY_OR_FAIL(file->write_until_depleted(short_pdf.bytes()));
    }
    auto portable_short = Epoch::extract_pdf_text_portable(short_pdf_path.view(), 24 * 1024);
    VERIFY(portable_short.has_value());
    EXPECT_EQ(portable_short->text, "Single page tide summary."sv);
    EXPECT_EQ(portable_short->shown_pages, 1u);
    EXPECT_EQ(portable_short->total_pages, 1u);
    EXPECT(!portable_short->truncated);
    session->chosen_file = MUST(String::from_utf8(short_pdf_path.view()));
    run(*view, R"(
        $("chooseFile").click();
        await until(() => !$("consent").hidden && $("preview").textContent.includes("Single page tide summary"), "short pdf consent");
        expect(!$("permissionHint").textContent.includes("First "), "untruncated pdf omits page limit note");
        $("decline").click();
        await until(() => $("consent").hidden, "decline short pdf");
    )"sv);

    // 5. Image generation via /image on OpenAI, Save/Copy, reload persistence, override, and Gemini support.
    run(*view, R"(
        $("new").click();
        $("settings").click();
        await until(() => $("options").open, "settings for openai image");
        $("provider").value = "openai";
        $("provider").dispatchEvent(new Event("change"));
        await until(() => !$("models").disabled || $("models").options[0]?.text === "Loading models…", "openai reload");
        if ($("models").disabled) await epoch.invoke("chat:state", {});
    )"sv);
    session->deltas(R"({"data":[
        {"id":"gpt-6-luna","created":500},
        {"id":"dall-e-3","created":100},
        {"id":"gpt-image-2.6-flare","created":400}
    ]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("models").disabled && !$("imageModelPicker").hidden, "openai ready for images");
        $("save").click();
        await until(() => !$("options").open && !$("createImage").hidden, "createImage visible");
        $("createImage").click();
        expect($("question").value === "/image " && document.activeElement === $("question"), "createImage inserts /image prefix");
        $("question").value = "/image A lighthouse at low tide";
        $("question").dispatchEvent(new Event("input"));
        $("send").click();
        await until(() => !!document.querySelector(".streaming.generating"), "creating image indicator");
    )"sv);
    EXPECT_EQ(session->last_kind, "images"sv);
    auto img_req = MUST(JsonValue::from_string(session->body)).as_object();
    EXPECT_EQ(img_req.get_string("model"sv), "gpt-image-2.6-flare"sv);
    EXPECT_EQ(img_req.get_string("prompt"sv), "A lighthouse at low tide"sv);
    EXPECT_EQ(img_req.get_u64("n"sv), 1u);
    EXPECT_EQ(img_req.get_string("size"sv), "1024x1024"sv);
    EXPECT(!img_req.has("response_format"sv));

    auto clean_png = make_test_png(240, 160, {});
    auto clean_png_b64 = MUST(encode_base64(clean_png.bytes()));
    session->deltas(MUST(String::formatted(R"({{"data":[{{"b64_json":"{}"}}]}})", clean_png_b64)));
    session->complete();
    run(*view, R"(
        await until(() => {
            const img = document.querySelector(".generatedImage");
            return img && img.complete && img.naturalWidth === 240;
        }, "generated image displayed");
        const buttons = [...document.querySelectorAll(".imageActions button")].map(b => b.textContent.trim());
        expect(JSON.stringify(buttons) === JSON.stringify(["Save", "Copy"]), "save and copy buttons");
        expect($("messages").textContent.includes("gpt-image-2.6-flare") && $("messages").textContent.includes("$0.04"), "model and estimated cost shown");
    )"sv);
    screenshot(*view, "chat-image.png"sv);

    auto saved_png_path = LexicalPath::join(environment.directory(), "saved-lighthouse.png"sv).string();
    session->save_image_path = MUST(String::from_utf8(saved_png_path.view()));
    run(*view, R"(
        const btns = document.querySelectorAll(".imageActions button");
        btns[1].click();
        await until(() => $("feedback").textContent === "Image copied", "copy image");
        btns[0].click();
        await until(() => $("feedback").textContent === "Image saved", "save image");
    )"sv);
    EXPECT_EQ(session->copied_images, 1u);
    EXPECT_EQ(session->last_copied_mime, "image/png"sv);
    EXPECT(session->last_copied_image.starts_with("\x89PNG"sv));
    EXPECT_EQ(session->saved_images, 1u);
    {
        auto saved_file = TRY_OR_FAIL(Core::File::open(saved_png_path, Core::File::OpenMode::Read));
        auto saved_bytes = TRY_OR_FAIL(saved_file->read_until_eof());
        EXPECT(StringView { saved_bytes.bytes() }.starts_with("\x89PNG"sv));
    }

    // Reload Chat and reopen saved thread from history to verify profile image persistence.
    load(*view, "about:blank"sv);
    load(*view, "about:chat"sv);
    run(*view, R"(
        await until(() => !$("shell").hidden && document.querySelectorAll(".row .title").length >= 1, "history listed");
        const targetRow = [...document.querySelectorAll(".row .title")].find(el => el.textContent.includes("lighthouse") || el.textContent.includes("/image"));
        expect(!!targetRow, "image thread listed in history");
        targetRow.click();
        await until(() => {
            const img = document.querySelector(".generatedImage");
            return img && img.complete && img.naturalWidth === 240;
        }, "saved image reloaded from profile");
    )"sv);
    VERIFY(session);
    session->active = true;

    // Override image model in settings and check Gemini exposes image creation too.
    run(*view, R"(
        $("settings").click();
        await until(() => $("options").open && $("models").disabled, "open settings for override");
        await epoch.invoke("chat:state", {});
    )"sv);
    session->deltas(R"({"data":[
        {"id":"gpt-6-luna","created":500},
        {"id":"dall-e-3","created":100},
        {"id":"gpt-image-2.6-flare","created":400}
    ]})"sv);
    session->complete();
    run(*view, R"(
        await until(() => !$("imageModels").disabled && [...$("imageModels").options].some(o => o.value === "dall-e-3"), "image models loaded");
        $("imageModels").value = "dall-e-3";
        $("imageModels").dispatchEvent(new Event("change"));
        $("save").click();
        await until(() => !$("options").open, "saved dall-e-3 override");
        $("new").click();
        $("question").value = "/image Rocky headland";
        $("question").dispatchEvent(new Event("input"));
        $("send").click();
        await until(() => !!document.querySelector(".streaming.generating"), "send dall-e-3");
    )"sv);
    auto dalle_req = MUST(JsonValue::from_string(session->body)).as_object();
    EXPECT_EQ(dalle_req.get_string("model"sv), "dall-e-3"sv);
    EXPECT_EQ(dalle_req.get_string("response_format"sv), "b64_json"sv);
    session->deltas(MUST(String::formatted(R"({{"data":[{{"b64_json":"{}"}}]}})", clean_png_b64)));
    session->complete();
    run(*view, R"(
        await until(() => document.querySelector(".generatedImage")?.naturalWidth === 240 && $("messages").textContent.includes("dall-e-3"), "dall-e-3 finished");
        $("settings").click();
        await until(() => $("options").open, "settings for gemini");
        $("provider").value = "gemini";
        $("provider").dispatchEvent(new Event("change"));
        $("addKey").click();
        await until(() => !$("modelPicker").hidden && !$("imageModelPicker").hidden && $("models").disabled, "gemini loading");
        await epoch.invoke("chat:state", {});
    )"sv);
    session->deltas(R"({"data":[
        {"id":"gemini-3.8-flash"},
        {"id":"models/other-image"},
        {"id":"models/gemini-3.1-flash-image"}
    ]})"sv);
    session->complete();
    run(*view, R"JS(
        await until(() => !$("models").disabled && !$("imageModelPicker").hidden, "gemini models ready");
        expect($("imageModels").options[0].text === "Automatic (models/gemini-3.1-flash-image)", "gemini auto image model");
        $("save").click();
        await until(() => !$("options").open && !$("createImage").hidden, "createImage visible for gemini");
    )JS"sv);
}

TEST_CASE(voice_chat_dictates_questions_speaks_replies_and_hides_when_denied)
{
    Test::HeadlessTestEnvironment environment { "TestEpochChatVoice"sv, 105 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Fixture> session;
    bool want_voice = false;
    bool want_speech = false;
    HashTable<String> saved_keys;
    WebView::WebUI::add_application_page("chat"_string, "Chat"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session) {
                session = make<Fixture>(page, false, saved_keys);
                session->has_voice = want_voice;
                session->has_speech = want_speech;
            }
            session->receive(name, data); },
        .on_close = [&](u64) { session.clear(); },
    });
    ScopeGuard reset_callbacks([] { WebView::ApplicationWebUI::set_callbacks({}); });

    auto view = make_view();
    load(*view, "about:chat"sv);
    run(*view, R"(await until(() => !$("off").hidden, "chat starts off");)"sv);
    VERIFY(session);
    session->active = true;

    run(*view, R"JS(
        $("enable").click();
        await until(() => $("options").open && $("models").disabled, "settings open");
        await epoch.invoke("chat:state", {});
    )JS"sv);
    session->deltas(R"({"data":[{"id":"small:latest"}]})"sv);
    session->complete();
    run(*view, R"JS(
        await until(() => !$("models").disabled && $("models").value === "small:latest", "models populated");
        expect($("speakRepliesRow").hidden, "speak switch hidden when speech unavailable");
        $("save").click();
        await until(() => !$("options").open && $("model").textContent.includes("small:latest"), "model selected");
        expect($("mic").hidden, "mic hidden when recognition unavailable");
    )JS"sv);

    // Enable voice + speech and reload Chat so state reflects availability.
    want_voice = true;
    want_speech = true;
    load(*view, "about:blank"sv);
    session.clear();
    load(*view, "about:chat"sv);
    run(*view, R"JS(
        await until(() => !$("shell").hidden && !$("mic").hidden, "mic visible when available");
    )JS"sv);
    VERIFY(session);
    session->active = false;

    run(*view, R"JS(
        let denied = false;
        try { await epoch.invoke("chat:voiceStart", {}); } catch { denied = true; }
        expect(denied, "voiceStart requires activation");
    )JS"sv);

    session->active = true;
    session->hold_ready = true;
    run(*view, R"JS(
        $("question").value = "Draft";
        $("question").dispatchEvent(new Event("input"));
        $("mic").click();
        await until(() => !$("listening").hidden && $("mic").getAttribute("aria-pressed") === "true", "listening indicator shown");
    )JS"sv);
    EXPECT_EQ(session->recogniser_starts, 1u);
    // The silence timer waits until the microphone is recording, after any permission prompts.
    EXPECT(!session->silence_callback);
    session->ready();
    EXPECT(static_cast<bool>(session->silence_callback));
    session->hold_ready = false;
    session->emit_partial("cancelled words"sv);
    run(*view, R"JS(
        await until(() => $("question").value.includes("cancelled words"), "partial shown in composer");
        window.dispatchEvent(new KeyboardEvent("keydown", { key: "Escape", bubbles: true }));
        await until(() => $("listening").hidden && $("question").value === "Draft", "Escape cancels without overwriting draft");
    )JS"sv);
    EXPECT_EQ(session->recogniser_stops, 1u);
    EXPECT_EQ(session->requests, 0u);

    // Very short transcript stays in the composer for review rather than auto-sending.
    run(*view, R"JS(
        $("question").value = "";
        $("question").dispatchEvent(new Event("input"));
        $("mic").click();
        await until(() => !$("listening").hidden, "second listening session");
    )JS"sv);
    session->emit_partial("Hi"sv);
    run(*view, R"JS(
        await until(() => $("question").value === "Hi", "short partial shown");
        $("mic").click();
        await until(() => $("listening").hidden && $("question").value === "Hi", "short transcript kept in composer without auto-send");
    )JS"sv);
    EXPECT_EQ(session->recogniser_stops, 2u);
    EXPECT_EQ(session->requests, 0u);

    // Empty silence produces nothing and never auto-sends.
    run(*view, R"JS(
        $("question").value = "";
        $("question").dispatchEvent(new Event("input"));
        $("mic").click();
        await until(() => !$("listening").hidden, "empty listening session");
    )JS"sv);
    session->fire_silence();
    run(*view, R"JS(
        await until(() => $("listening").hidden && $("question").value === "", "silence with empty transcript stays unsent");
    )JS"sv);
    EXPECT_EQ(session->requests, 0u);

    // Full spoken question auto-sends as a normal question, and Speak replies reads the Markdown-stripped answer.
    run(*view, R"JS(
        $("settings").click();
        await until(() => $("options").open && !$("speakRepliesRow").hidden && $("models").disabled, "speakReplies switch visible and models loading");
        await epoch.invoke("chat:state", {});
    )JS"sv);
    session->deltas(R"({"data":[{"id":"small:latest"}]})"sv);
    session->complete();
    auto const requests_before_voice = session->requests;
    run(*view, R"JS(
        await until(() => !$("models").disabled && $("models").value === "small:latest", "models reloaded for speakReplies");
        $("speakReplies").checked = true;
        $("save").click();
        await until(() => !$("options").open, "settings saved with speakReplies");
        $("mic").click();
        await until(() => !$("listening").hidden, "listening for full question");
    )JS"sv);
    session->emit_partial("What is the tide"sv);
    session->emit_final("What is the tide today?"sv);
    run(*view, R"JS(
        await until(() => $("listening").hidden && !!document.querySelector(".streaming"), "full question auto-sent");
    )JS"sv);
    EXPECT_EQ(session->requests, requests_before_voice + 1u);
    EXPECT(session->body.contains("What is the tide today?"sv));
    EXPECT(!session->recogniser_listening);

    session->deltas("data: {\"choices\":[{\"delta\":{\"content\":\"**High** water at 18:00. Clear skies.\"}}]}\n\ndata: [DONE]\n\n"sv);
    session->complete();
    run(*view, R"JS(
        await until(() => $("messages").textContent.includes("High water at 18:00") && !$("stop").hidden, "stop visible while speaking");
    )JS"sv);
    EXPECT_EQ(session->speak_calls, 1u);
    EXPECT_EQ(session->spoken_texts.last(), "High water at 18:00. Clear skies."sv);

    // Stop button stops speaking immediately.
    run(*view, R"JS(
        $("stop").click();
        await until(() => $("stop").hidden, "stop hides after stopping speech");
    )JS"sv);
    EXPECT(session->voice_stops >= 1u);

    // Sending a new question stops any active speech playback.
    run(*view, R"JS(
        $("question").value = "First follow-up";
        $("question").dispatchEvent(new Event("input"));
        $("send").click();
        await until(() => !!document.querySelector(".streaming"), "follow-up sent");
    )JS"sv);
    session->deltas("data: {\"choices\":[{\"delta\":{\"content\":\"Calm bay all afternoon.\"}}]}\n\ndata: [DONE]\n\n"sv);
    session->complete();
    run(*view, R"JS(
        await until(() => $("messages").textContent.includes("Calm bay") && !$("stop").hidden, "speaking second reply");
    )JS"sv);
    auto stops_before_new_question = session->voice_stops;
    run(*view, R"JS(
        $("question").value = "Interrupt speech";
        $("question").dispatchEvent(new Event("input"));
        $("send").click();
        await until(() => !!document.querySelector(".streaming"), "new question sent while speaking");
    )JS"sv);
    EXPECT(session->voice_stops > stops_before_new_question);
    session->deltas("data: {\"choices\":[{\"delta\":{\"content\":\"Stopped previous speech.\"}}]}\n\ndata: [DONE]\n\n"sv);
    session->complete();
    run(*view, R"JS(
        await until(() => $("messages").textContent.includes("Stopped previous speech"), "interrupted reply finished");
        $("stop").click();
        await until(() => $("stop").hidden, "speech stopped cleanly");
    )JS"sv);

    // Permission denial hides voice controls with no explanation.
    run(*view, R"JS(
        $("mic").click();
        await until(() => !$("listening").hidden, "listening before denial");
    )JS"sv);
    session->has_voice = false;
    session->emit_error(true);
    run(*view, R"JS(
        await until(() => $("listening").hidden && $("mic").hidden, "mic hidden on permission denial");
        expect($("feedback").textContent === "", "no explanation shown when permission denied");
    )JS"sv);

    // Closing a Chat surface while it listens ends the session without touching the page.
    session->has_voice = true;
    session->active = true;
    run(*view, R"JS(
        await epoch.invoke("chat:voiceStart", {});
    )JS"sv);
    VERIFY(session->recogniser_listening);
    session.clear();
}
