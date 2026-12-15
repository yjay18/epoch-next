/*
 * Copyright (c) 2026-present, the Epoch Next developers.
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
