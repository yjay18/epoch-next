/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <Epoch/ProviderRequest.h>

namespace Epoch {

// Body bytes use a pipe. Their first readable event can precede the IPC
// notification carrying the status code. Never publish unapproved bytes.
class ProviderStream final : public RefCounted<ProviderStream> {
public:
    static constexpr size_t DEFAULT_MAX_BYTES = 4 * MiB;
    static constexpr size_t MAX_ERROR_BODY = 4 * KiB;

    ProviderStream(ProviderChunk chunk, ProviderFinished finished, size_t max_bytes = DEFAULT_MAX_BYTES)
        : m_max_bytes(max_bytes)
        , m_chunk(move(chunk))
        , m_finished(move(finished))
    {
    }

    void headers(Optional<u32> status)
    {
        if (m_ended || m_status.has_value())
            return;
        m_status = status;
        if (status == 200u) {
            forward(m_early.bytes());
            m_early = {};
            return;
        }
        if (status == 400u || status == 422u) {
            m_collecting_error = true;
            if (m_early.size() >= MAX_ERROR_BODY) {
                m_early.resize(MAX_ERROR_BODY);
                finish(false);
            }
            return;
        }
        finish(false);
    }

    void receive(ReadonlyBytes data)
    {
        if (m_ended || data.is_empty())
            return;
        if (m_collecting_error) {
            auto room = MAX_ERROR_BODY - m_early.size();
            auto take = min(room, data.size());
            if (take > 0 && m_early.try_append(data.trim(take)).is_error())
                return finish(true);
            if (m_early.size() >= MAX_ERROR_BODY)
                finish(false);
            return;
        }
        if (data.size() > m_max_bytes - m_bytes)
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
        ByteString error_body;
        if (m_collecting_error && !error && !m_early.is_empty())
            error_body = ByteString::copy(m_early.bytes());
        m_early = {};
        m_finished(error || !m_status.has_value(), m_status, move(error_body));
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
    size_t m_max_bytes { DEFAULT_MAX_BYTES };
    size_t m_bytes { 0 };
    bool m_collecting_error { false };
    bool m_ended { false };
    ProviderChunk m_chunk;
    ProviderFinished m_finished;
};

}
