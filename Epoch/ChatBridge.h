/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/JsonObject.h>
#include <AK/OwnPtr.h>
#include <AK/Vector.h>
#include <Epoch/Epoch.h>
#include <Epoch/Voice.h>

namespace Epoch {

// A session belongs to one WebUI document. The renderer cannot address a different
// document's stream, set an endpoint, feed response bytes, read a key or start a capture.
class ChatBridge {
public:
    explicit ChatBridge(bool is_private);
    virtual ~ChatBridge();
    void receive(StringView, JsonValue const&);

protected:
    virtual bool take_activation() = 0;
    virtual void send(String const&, JsonValue const&) = 0;
    virtual void request(String provider, String kind, ByteString key, ByteString body) = 0;
    virtual void cancel_request() = 0;
    virtual Optional<ByteString> key_for(String const& account) = 0;
    virtual void edit_key(JsonValue id, String preset, String label, String account, bool remove) = 0;
    virtual void cancel_key_dialog() = 0;
    virtual bool unlock_memories(StringView slot, bool create, u64 owner) = 0;
    virtual void choose_file(JsonValue id) = 0;
    virtual void choose_save_image(JsonValue id, String name, String ext) = 0;
    virtual bool copy_image(StringView mime, ReadonlyBytes bytes) = 0;
    virtual void choose_sources(JsonValue id, u64 owner) = 0;
    virtual Optional<JsonObject> resolve_read_page_target() { return {}; }
    virtual Optional<String> resolve_front_board() const { return {}; }
    virtual bool is_temporary_profile() const { return false; }
    virtual bool notes_surface_active() const { return false; }
    virtual void run_tool_action(JsonObject const& action) { tool_action_done(action.get_string("step"sv).value_or(String {}), JsonObject {}); }
    virtual void cancel_tool_action() {}
    virtual void release_agent() {}
    virtual void release_agent_views(Vector<u64> const&) {}
    virtual bool voice_available() const { return false; }
    virtual bool speech_available() const { return false; }
    virtual OwnPtr<SpeechRecogniser> make_recogniser() { return {}; }
    virtual OwnPtr<Voice> make_voice() { return {}; }
    virtual void start_voice_silence_timer(u32, Function<void()>) { }
    virtual void stop_voice_silence_timer() { }
    virtual void on_voice_session_starting() { }
    void sources_chosen(JsonValue id, JsonObject result);
    void file_chosen(JsonValue id, String path);
    void image_save_chosen(JsonValue id, String name, String path);
    void tool_action_done(String step, JsonObject result);
    void notify_agent_tab_event(u64 view, String kind, String url, String title);
    void pause_agent(StringView reason);

    bool is_private() const { return m_private; }

    void key_edited(JsonValue id, String provider, bool remove, bool success);
    void receive_bytes(ReadonlyBytes);
    void finish(bool error, Optional<u32> status, ByteString error_body = {});
    void cancel();
    void reject(JsonValue id, String error);

private:
    void reply(JsonValue id, JsonValue result);
    void event(String name, JsonValue data);
    void start(JsonValue id, StringView method, JsonValue const& data);
    void handle_tool_step(JsonValue result);
    void enrich_voice_availability(JsonValue& value) const;
    void cancel_voice();
    void finish_voice();
    void stop_speaking();
    void speak_parts(Vector<String>);
    void speak_next_part(u64 generation);

    bool m_private;
    u64 m_token { 0 };
    bool m_has_local_data { false };
    bool m_turn_active { false };
    bool m_active_local { false };
    String m_stream;
    String m_pending_id;
    String m_active_provider;
    String m_active_account;
    String m_key_saved_provider;
    OwnPtr<SpeechRecogniser> m_recogniser;
    bool m_voice_listening { false };
    u64 m_voice_generation { 0 };
    String m_voice_transcript;
    String m_voice_draft;
    String m_voice_auto_send;
    OwnPtr<Voice> m_voice;
    bool m_speaking { false };
    u64 m_speak_generation { 0 };
    Vector<String> m_speech_queue;
    size_t m_speech_index { 0 };
};

}
