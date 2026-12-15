/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

namespace Ladybird {

class BrowserWindow;
class Tab;
class WebContentView;

class EpochTabHost {
public:
    static Tab& adopt(BrowserWindow&, WebContentView&);
};

}
