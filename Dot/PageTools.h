/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <Dot/Ghost/Elements.h>
#include <Dot/HeadingReader.h>
#include <Dot/VideoElements.h>

namespace Dot {

inline void run_page_tool(Web::Page& page, StringView command, StringBuilder& output)
{
    if (command.starts_with("ghost:"sv))
        return task_document(page, command.substring_view(6), output);
    if (command == "videos"sv || command.starts_with("pip:"sv))
        return video_menu(page, command, output);
    read_headings(page, command, output);
}

}
