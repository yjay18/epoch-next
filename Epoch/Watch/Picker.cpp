/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Watch/Source.h>
#include <Epoch/Watch/Watch.h>
#include <LibCore/Promise.h>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>

namespace Ladybird::Watch {

static void query(WebContentView& view, JsonObject request, Function<void(WebContentView&, JsonObject const&)> done)
{
    auto* pending = new QTimer(&view);
    pending->setSingleShot(true);
    QObject::connect(pending, &QTimer::timeout, &view, [pending, &view] {
        pending->deleteLater();
        if (source(view, true).has_value())
            show_epoch_notice(view, "This page took too long to check");
    });
    pending->start(5000);
    auto command = MUST(String::formatted("watch:{}", request.serialized()));
    auto answer = [timer = QPointer<QTimer>(pending), target = QPointer<WebContentView>(&view), address = view.url(), zoom = view.zoom_level(), size = view.size(), pid = view.web_content_pid(), done = AK::move(done)](String const& result) {
        if (!timer || !timer->isActive() || !target)
            return;
        timer->stop();
        timer->deleteLater();
        if (!source(*target, true).has_value() || target->url() != address || target->web_content_pid() != pid || target->zoom_level() != zoom || target->size() != size)
            return;
        auto raw = JsonValue::from_string(result);
        done(*target, !raw.is_error() && raw.value().is_object() ? raw.value().as_object() : JsonObject {});
    };
    view.request_epoch_page_tool(AK::move(command))->when_resolved(AK::move(answer));
}

void begin(WebContentView& view, StringView input)
{
    auto page = source(view, true);
    if (!page.has_value() || view.width() < 260 || view.height() < 160)
        return show_epoch_notice(view, "Choose a regular web tab to watch a value");
    if (input.length() > 4096)
        return show_epoch_notice(view, "Use a shorter watch label");
    page->set("input"sv, MUST(String::from_utf8(input)));
    auto response = Epoch::answer("dashboard:watchStart"sv, page.release_value());
    if (!response.has_value() || !response->is_object() || response->as_object().get_bool("ok"sv) != true) {
        auto error = response.has_value() && response->is_object() ? response->as_object().get_string("message"sv) : OptionalNone {};
        return show_epoch_notice(view, qstring_from_ak_string(error.value_or("Can’t watch this page"_string)));
    }
    JsonObject request;
    request.set("mode"sv, "map"_string);
    query(view, AK::move(request), [label = response->as_object().get_string("label"sv).value_or(String {})](WebContentView& view, JsonObject const& result) {
        auto boxes = result.get_array("boxes"sv);
        if (!boxes.has_value() || boxes->is_empty() || boxes->size() > 1500)
            return show_epoch_notice(view, "No readable values here. Try a page without sensitive fields.");
        Picker picker;
        picker.label = label;
        auto scale = view.zoom_level();
        for (auto const& value : boxes->values()) {
            if (!value.is_array() || value.as_array().size() != 5)
                continue;
            auto const& box = value.as_array();
            if (!box.at(0).is_integer<i32>() || !box.at(1).is_integer<i32>() || !box.at(2).is_integer<i32>() || !box.at(3).is_integer<i32>() || !box.at(4).is_string())
                continue;
            auto ticket = box.at(4).as_string();
            QRectF rect(box.at(0).as_integer<i32>() * scale, box.at(1).as_integer<i32>() * scale, box.at(2).as_integer<i32>() * scale, box.at(3).as_integer<i32>() * scale);
            if (ticket.bytes().size() == 32 && !rect.isEmpty() && rect.width() < 100000 && rect.height() < 100000 && rect.intersects(view.rect()))
                picker.targets.append({ rect.intersected(view.rect()), AK::move(ticket) });
        }
        if (picker.targets.is_empty())
            return show_epoch_notice(view, "Scroll a value into view, then try again");
        overlay(view, AK::move(picker));
    });
}

void Picker::confirm(WebContentView& view)
{
    if (!selected.has_value() || !source(view, true).has_value())
        return;
    JsonObject request;
    request.set("mode"sv, "choose"_string);
    request.set("ticket"sv, targets[*selected].ticket);
    query(view, AK::move(request), [name = label, ticket = targets[*selected].ticket](WebContentView& page, JsonObject const& reply) {
        if (!reply.has_string("value"sv) || !reply.has_object("locator"sv))
            return show_epoch_notice(page, "That value changed or has more than one match. Pick it again.");
        review(page, name, ticket, reply);
    });
}

static void highlight(Picker& picker, QWidget& owner, Optional<size_t> selection, QPointF at)
{
    auto dirty = [](QRectF rect) { return rect.toAlignedRect().adjusted(-10, -10, 10, 10); };
    auto target = selection.has_value() ? picker.targets[*selection].rect : QRectF(at, QSizeF(1, 1));
    auto width = qMin(426, owner.width() - 24);
    QRect hint((owner.width() - width) / 2, owner.height() - 60, width, 40);
    if (hint.adjusted(-8, -8, 8, 8).intersects(target.toAlignedRect()))
        hint.moveTop(18);
    if (picker.selected == selection && hint == picker.hint)
        return;
    QRegion area(dirty(picker.hint));
    if (picker.selected.has_value())
        area += dirty(picker.targets[*picker.selected].rect);
    if (selection.has_value())
        area += dirty(target);
    picker.selected = selection;
    picker.hint = hint;
    owner.update(area | dirty(hint));
}

void Picker::hover(QWidget& owner, QPointF point)
{
    for (size_t i = 0; i < targets.size(); ++i)
        if (targets[i].rect.contains(point))
            return highlight(*this, owner, i, point);
    highlight(*this, owner, {}, point);
}

void Picker::step(QWidget& owner, bool reverse)
{
    if (targets.is_empty())
        return;
    auto count = targets.size();
    auto next = reverse ? (selected.value_or(0) + count - 1) % count : (selected.value_or(count - 1) + 1) % count;
    highlight(*this, owner, next, targets[next].rect.center());
}

void Picker::paint(QPainter& painter, QRect bounds)
{
    QPainterPath shade;
    shade.addRect(bounds);
    auto accent = QColor("#ff9963");
    if (selected.has_value()) {
        auto area = targets[*selected].rect.adjusted(-4, -4, 4, 4);
        shade.addRoundedRect(area, 5, 5);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(30, 25, 16, 170), 5));
        painter.drawRoundedRect(area, 5, 5);
        painter.setPen(QPen(accent, 3));
        painter.drawRoundedRect(area, 5, 5);
    }
    painter.fillPath(shade, QColor(17, 26, 34, 65));
    painter.setPen(QPen(QColor(255, 255, 255, 70), 1));
    painter.setBrush(QColor("#1c222c"));
    painter.drawRoundedRect(hint, 13, 13);
    auto font = painter.font();
    font.setPixelSize(13);
    font.setWeight(QFont::Medium);
    painter.setFont(font);
    painter.setPen(accent);
    painter.drawText(hint.adjusted(15, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, "Watch");
    painter.setPen(QColor("#fdfcf9"));
    auto text = hint.width() > 372 ? "Pick a value     ·     Tab to move     ·     Esc to cancel" : "Choose     ·     Esc to cancel";
    painter.drawText(hint.adjusted(60, 0, -9, 0), Qt::AlignCenter, text);
}

}
