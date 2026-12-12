/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <Dot/Captions/Elements.h>
#include <Dot/Extractor/Document.h>
#include <Dot/Ghost/Elements.h>
#include <Dot/HeadingReader.h>
#include <Dot/Highlights/Paint.h>
#include <Dot/Inspector/Type.h>
#include <Dot/Logins/Elements.h>
#include <Dot/VideoElements.h>
#include <Dot/Watch/Elements.h>

namespace Dot {

inline void run_page_tool(Web::Page& page, StringView command, StringBuilder& output)
{
    if (command.starts_with("type:"sv))
        return identify_type(page, command.substring_view(5), output);
    if (command.starts_with("marks:"sv))
        return page_highlights(page, command.substring_view(6), output, locate_highlights);
    if (command.starts_with("captions:"sv))
        return caption_tracks(page, command.substring_view(9), output);
    if (command.starts_with("watch:"sv))
        return watch_elements(page, command.substring_view(6), output);
    if (command.starts_with("login:"sv))
        return fill_login(page, command.substring_view(6), output);
    if (command.starts_with("ghost:"sv))
        return task_document(page, command.substring_view(6), output);
    if (command == "videos"sv || command.starts_with("pip:"sv))
        return video_menu(page, command, output);
    read_headings(page, command, output);
}

}
