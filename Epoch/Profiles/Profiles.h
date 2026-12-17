/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <QStringList>

class QIcon;
class QToolButton;
class QWidget;

namespace Ladybird {

class BrowserWindow;
class WebContentView;

void bind_epoch_profiles(StringView identifier, bool temporary);
QToolButton* create_epoch_profile_button(QWidget&);
void manage_epoch_profiles(WebContentView&, StringView input);

namespace Profiles {

QString text(JsonObject const&, StringView);
QIcon medallion(QString const& color, QString const& initials, int size);
void refresh_buttons(JsonObject const&);
QStringList arguments(JsonObject const& plan);
bool launch(BrowserWindow&, JsonObject const&);
void show_manager(BrowserWindow&, JsonObject);

}

}
