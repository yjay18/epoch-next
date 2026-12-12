/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <Dot/HeadingReader.h>
#include <Dot/VideoElements.h>

namespace Dot {

inline void run_page_tool(Web::Page& page, StringView command, StringBuilder& output)
{
    if (command == "videos"sv || command.starts_with("pip:"sv))
        return video_menu(page, command, output);
    read_headings(page, command, output);
}

}
