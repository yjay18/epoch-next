/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Peek/Link.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/HTML/PreparedNavigationDescriptor.h>
#include <LibWeb/Page/Page.h>

namespace Epoch::Peek {

bool request(Web::DOM::Document& document, Web::DOM::Element const& link)
{
    if (&link.document() != &document || !document.url().scheme().is_one_of("http"sv, "https"sv))
        return false;
    auto target = document.encoding_parse_url(link.hyperlink_href());
    if (!target.has_value() || !target->scheme().is_one_of("http"sv, "https"sv) || target->includes_credentials())
        return false;
    auto navigation = Web::HTML::prepare_navigation_from_document(document, target.release_value(), link.hyperlink_referrer_policy());
    document.page().client().page_did_click_link(move(navigation), {}, Web::UIEvents::Mod_Shift);
    return true;
}

}
