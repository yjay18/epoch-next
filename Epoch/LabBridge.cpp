/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/LabBridge.h>

namespace Epoch {

LabJobs::~LabJobs()
{
    if (m_timer)
        m_timer->stop();
    for (auto const& job : m_jobs) {
        JsonObject fields;
        fields.set("ticket"sv, job.ticket);
        fields.set("invalidate"sv, job.invalidate);
        if (!job.board.is_empty())
            fields.set("board"sv, job.board);
        (void)answer("lab:release"sv, move(fields));
    }
}

void LabJobs::submit(StringView operation, JsonObject data, Completion finish)
{
    auto board = operation == "pin"sv ? data.get_string("board"sv).value_or(String {}) : String {};
    if (board.bytes_as_string_view().length() > 32)
        board = {};
    bool invalidate = operation.is_one_of("import"sv, "sample"sv, "save"sv, "create"sv, "trash"sv, "restore"sv, "erase"sv, "rename"sv, "pin"sv, "unpin"sv);
    JsonObject fields;
    fields.set("op"sv, MUST(String::from_utf8(operation)));
    fields.set("data"sv, move(data));
    auto receipt = answer("lab:submit"sv, move(fields));
    auto ticket = receipt.has_value() && receipt->is_object() ? receipt->as_object().get_u64("ticket"sv) : OptionalNone {};
    if (!ticket.has_value())
        return finish(receipt.value_or(JsonValue {}));
    m_jobs.append(Job { ticket.value(), invalidate, move(board), move(finish) });
    if (!m_timer)
        m_timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(4), [this] { poll(); });
    m_timer->start();
}

void LabJobs::poll()
{
    // One small queue per document. Stop polling as soon as the last job finishes.
    while (!m_jobs.is_empty()) {
        auto result = answer("lab:poll"sv, m_jobs.first().ticket);
        if (result.has_value() && result->is_object() && result->as_object().get_bool("pending"sv).value_or(false)) {
            m_timer->start(AK::Duration::from_milliseconds(10));
            return;
        }
        auto job = m_jobs.take_first();
        job.finish(result.value_or(JsonValue {}));
    }
}

LabBridge::LabBridge(bool is_private)
    : m_private(is_private)
{
    if (!m_private) {
        m_token = register_page_sender([this](auto const& name, auto const& data) {
            if (name == "epoch:event"sv && data.is_object() && data.as_object().get_string("event"sv) == "lab:changed"sv)
                send(name, data);
        });
    }
}

LabBridge::~LabBridge()
{
    if (m_token)
        unregister_page_sender(m_token);
}

void LabBridge::reject(JsonValue const& id, String error)
{
    JsonObject envelope;
    envelope.set("id"sv, id);
    envelope.set("ok"sv, false);
    envelope.set("error"sv, move(error));
    send("epoch:reply"_string, move(envelope));
}

void LabBridge::reply(JsonValue const& id, JsonValue result)
{
    if (!result.is_object())
        return reject(id, "Files is unavailable."_string);
    if (!result.as_object().get_bool("ok"sv).value_or(false))
        return reject(id, result.as_object().get_string("message"sv).value_or("Files is unavailable."_string));
    JsonObject envelope;
    envelope.set("id"sv, id);
    envelope.set("ok"sv, true);
    envelope.set("result"sv, move(result));
    send("epoch:reply"_string, move(envelope));
}

void LabBridge::run(JsonValue id, StringView op, JsonObject fields)
{
    m_jobs.submit(op, move(fields), [this, id = move(id)](JsonValue result) {
        reply(id, move(result));
    });
}

void LabBridge::file_chosen(Optional<String> path)
{
    if (!m_transfer.has_value())
        return;
    auto transfer = m_transfer.release_value();
    if (!path.has_value()) {
        JsonObject fields;
        fields.set("ok"sv, true);
        fields.set("cancelled"sv, true);
        return reply(transfer.id, move(fields));
    }
    transfer.data.set(transfer.exporting ? "destination"sv : "path"sv, path.release_value());
    run(move(transfer.id), transfer.exporting ? "export"sv : "import"sv, move(transfer.data));
}

void LabBridge::receive(StringView name, JsonValue const& message)
{
    if (name != "epoch:call"sv || !message.is_object())
        return;
    auto const& request = message.as_object();
    auto id = request.get("id"sv).value_or(JsonValue {});
    if (!id.is_number())
        return;
    if (m_private)
        return reject(id, "Files is unavailable in private windows."_string);

    auto method = request.get_string("method"sv).value_or(String {});
    auto data = request.get_object("data"sv).value_or(JsonObject {});
    if (!method.starts_with_bytes("lab:"sv) || data.has("path"sv) || data.has("destination"sv))
        return reject(id, "Unknown file action."_string);
    auto op = method.bytes_as_string_view().substring_view(4);
    if (op == "takeDraft"sv)
        return reply(id, answer(method, data).value_or(JsonValue {}));
    if (op.is_one_of("list"sv, "open"sv, "read"sv, "row"sv, "query"sv, "calculate"sv, "boards"sv))
        return run(move(id), op, move(data));
    if (!op.is_one_of("sample"sv, "create"sv, "save"sv, "rename"sv, "trash"sv, "restore"sv, "erase"sv, "import"sv, "export"sv, "pin"sv, "unpin"sv))
        return reject(id, "Unknown file action."_string);
    if (!take_activation())
        return reject(id, "Use a control in Files to continue."_string);
    if (!op.is_one_of("import"sv, "export"sv))
        return run(move(id), op, move(data));
    if (m_transfer.has_value())
        return reject(id, "Finish the open file dialog first."_string);
    if (op == "import"sv) {
        JsonObject options;
        if (auto folder = data.get_string("folder"sv); folder.has_value())
            options.set("folder"sv, folder.release_value());
        m_transfer = Transfer { move(id), move(options), false };
        return choose_path({});
    }

    // Only the stored, validated basename can be suggested to the Save dialog.
    JsonObject fields;
    fields.set("id"sv, data.get_string("id"sv).value_or(String {}));
    fields.set("rev"sv, data.get_string("rev"sv).value_or(String {}));
    m_transfer = Transfer { move(id), fields, true };
    m_jobs.submit("exportInfo"sv, move(fields), [this](JsonValue result) {
        auto filename = result.is_object() ? result.as_object().get_string("name"sv) : OptionalNone {};
        if (!filename.has_value()) {
            auto transfer = m_transfer.release_value();
            return reply(transfer.id, move(result));
        }
        choose_path(Optional<String> { *filename });
    });
}

}
