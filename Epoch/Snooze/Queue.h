/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */
#pragma once
#include "Snooze.h"
#include <AK/JsonObject.h>
#include <QString>

namespace Ladybird::Snooze {

QString text(JsonObject const&, StringView);
JsonObject request(StringView, JsonObject = {});
bool available(BrowserWindow const&);
bool can_snooze(Tab&);
void close_later(Tab&, JsonObject);
bool open_now(BrowserWindow&, JsonObject const&);

}
