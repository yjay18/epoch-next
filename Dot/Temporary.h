/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <QStringList>

namespace Ladybird {

class WebUIPages;
class WebContentView;

QStringList dot_temporary_arguments();
void open_dot_temporary_window(WebContentView&);
void register_dot_temporary_page(WebUIPages&);

}
