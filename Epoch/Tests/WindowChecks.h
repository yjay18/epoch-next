/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

namespace Ladybird {

class Application;

void check_temporary_browsing();
void check_named_profiles();
void check_tiles(Application&);
void check_watches(Application&);
void check_files(Application&);
void check_recent_tabs(Application&);
void check_snooze(Application&);
void check_focus(Application&);
void check_browser_cards(Application&);
void check_expanding_chat(Application&);
void check_notes_dock(Application&);
void check_home_arrivals(Application&);
void check_closed_tabs(Application&);
void check_presentations(Application&);
void check_videos(Application&);
void check_ghosts(Application&);
void check_local_tool(Application&);
#if defined(AK_OS_MACOS)
void check_paper(Application&);
void check_logins(Application&);
#endif
void check_chat_agent();
void check_chat_board();
void check_restyle();
void check_ai_marked();
void check_passwords();
#if defined(AK_OS_MACOS)
void check_voice();
#endif

}
