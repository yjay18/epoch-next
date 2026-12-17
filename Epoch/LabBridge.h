/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <AK/Vector.h>
#include <Epoch/Epoch.h>
#include <LibCore/Timer.h>

namespace Epoch {

// A page owns its outstanding Rust jobs. Tickets and file paths are native-only.
class LabJobs {
    AK_MAKE_NONCOPYABLE(LabJobs);
    AK_MAKE_NONMOVABLE(LabJobs);

public:
    using Completion = Function<void(JsonValue)>;
    LabJobs() = default;
    ~LabJobs();
    void submit(StringView operation, JsonObject, Completion);

private:
    struct Job {
        u64 ticket;
        bool invalidate;
        String board;
        Completion finish;
    };
    void poll();
    Vector<Job> m_jobs;
    RefPtr<Core::Timer> m_timer;
};

class LabBridge {
    AK_MAKE_NONCOPYABLE(LabBridge);
    AK_MAKE_NONMOVABLE(LabBridge);

public:
    explicit LabBridge(bool is_private);
    virtual ~LabBridge();
    void receive(StringView, JsonValue const&);

protected:
    virtual bool take_activation() = 0;
    virtual void send(String const&, JsonValue const&) = 0;
    virtual void choose_path(Optional<String> const& export_name) = 0;
    void file_chosen(Optional<String> path);

private:
    struct Transfer {
        JsonValue id;
        JsonObject data;
        bool exporting;
    };
    void reply(JsonValue const&, JsonValue);
    void reject(JsonValue const&, String);
    void run(JsonValue, StringView, JsonObject);
    bool m_private;
    u64 m_token { 0 };
    Optional<Transfer> m_transfer;
    LabJobs m_jobs;
};

}
