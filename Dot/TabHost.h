/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

namespace Ladybird {

class BrowserWindow;
class Tab;
class WebContentView;

class DotTabHost {
public:
    static Tab& adopt(BrowserWindow&, WebContentView&);
};

}
