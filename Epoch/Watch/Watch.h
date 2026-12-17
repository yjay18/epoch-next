/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Forward.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <QRectF>
#include <QString>

class QPainter;
class QWidget;

namespace Ladybird {

class WebContentView;

namespace Watch {

struct Target {
    QRectF rect;
    String ticket;
};

struct Picker {
    Vector<Target> targets;
    String label;
    Optional<size_t> selected;
    QRect hint;

    void hover(QWidget&, QPointF);
    void step(QWidget&, bool reverse);
    void paint(QPainter&, QRect);
    void confirm(WebContentView&);
};

void begin(WebContentView&, StringView input);
void overlay(WebContentView&, Picker);
void review(WebContentView&, String const& name, String const& ticket, JsonObject const&);
void schedule();
bool command(u64 page, StringView method, JsonObject const& data);

}

}
