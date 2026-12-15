/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <Epoch/ProviderRequest.h>

namespace Epoch {

// Body bytes use a pipe. Their first readable event can precede the IPC
// notification carrying the status code. Never publish unapproved bytes.
class ProviderStream final : public RefCounted<ProviderStream> {
public:
    ProviderStream(ProviderChunk chunk, ProviderFinished finished)
        : m_chunk(move(chunk))
        , m_finished(move(finished))
    {
    }

    void headers(Optional<u32> status)
    {
        if (m_ended || m_status.has_value())
            return;
        m_status = status;
        if (status != 200u)
            return finish(false);
        forward(m_early.bytes());
        m_early = {};
    }

    void receive(ReadonlyBytes data)
    {
        if (m_ended || data.is_empty())
            return;
        if (data.size() > 4 * MiB - m_bytes)
            return finish(true);
        m_bytes += data.size();
        if (!m_status.has_value()) {
            if (m_early.try_append(data).is_error())
                finish(true);
            return;
        }
        forward(data);
    }

    void finish(bool error)
    {
        if (m_ended)
            return;
        m_ended = true;
        m_early = {};
        m_finished(error || !m_status.has_value(), m_status);
    }

private:
    void forward(ReadonlyBytes data)
    {
        while (!m_ended && !data.is_empty()) {
            auto part = data.trim(64 * KiB);
            m_chunk(part);
            data = data.slice(part.size());
        }
    }

    ByteBuffer m_early;
    Optional<u32> m_status;
    size_t m_bytes { 0 };
    bool m_ended { false };
    ProviderChunk m_chunk;
    ProviderFinished m_finished;
};

}
