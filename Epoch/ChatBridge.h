/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>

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
    void sources_chosen(JsonValue id, JsonObject result);
    void file_chosen(JsonValue id, String path);
    void image_save_chosen(JsonValue id, String name, String path);

    void key_edited(JsonValue id, String provider, bool remove, bool success);
    void receive_bytes(ReadonlyBytes);
    void finish(bool error, Optional<u32> status, ByteString error_body = {});
    void cancel();
    void reject(JsonValue id, String error);

private:
    void reply(JsonValue id, JsonValue result);
    void event(String name, JsonValue data);
    void start(JsonValue id, StringView method, JsonValue const& data);

    bool m_private;
    u64 m_token { 0 };
    bool m_has_local_data { false };
    String m_stream;
    String m_key_saved_provider;
};

}
