/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibURL/URL.h>
#include <QList>
#include <QPointer>
#include <memory>

class QMenu;

namespace Ladybird {

class BrowserWindow;
class Tab;

namespace Selection {

using Tabs = QList<QPointer<Tab>>;
JsonObject strip(BrowserWindow&, bool groups);
JsonObject request(BrowserWindow&, Tabs const&, bool details);
JsonObject decide(StringView method, JsonObject request);

// A slot only has meaning for one arrangement of actual Tab objects. Keep
// weak references across menu and dialog event loops and revalidate them.
class Snapshot final {
public:
    static std::shared_ptr<Snapshot> create(BrowserWindow&, Tabs const&);
    bool current() const;
    void warn() const;
    Tabs members(StringView key) const;
    bool contains(Tab*) const;
    void transfer(BrowserWindow* destination, Optional<int> edge = {}) const;
    void reorder(Tab& clicked, int edge) const;

    QPointer<BrowserWindow> window;
    JsonObject plan;
    JsonObject input;
    Tabs picked;
    Tabs original;
    Vector<URL::URL> addresses;
};

QMenu* menu(std::shared_ptr<Snapshot> const&);
void compare(BrowserWindow&, Tabs const&);

}
}
