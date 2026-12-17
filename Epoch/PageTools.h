/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/Captions/Elements.h>
#include <Epoch/Extractor/Document.h>
#include <Epoch/Ghost/Elements.h>
#include <Epoch/HeadingReader.h>
#include <Epoch/Highlights/Paint.h>
#include <Epoch/Inspector/Type.h>
#include <Epoch/Logins/Elements.h>
#include <Epoch/Restyle/Elements.h>
#include <Epoch/VideoElements.h>
#include <Epoch/Watch/Elements.h>

namespace Epoch {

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
    if (command.starts_with("agent:"sv))
        return agent_document(page, command.substring_view(6), output);
    if (command.starts_with("restyle:"sv))
        return restyle_document(page, command.substring_view(8), output);
    if (command == "videos"sv || command.starts_with("pip:"sv))
        return video_menu(page, command, output);
    read_headings(page, command, output);
}

}
