/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Rules shared by Chat and saved tab sets. A location can be useful for reopening
//! a page without being a suitable source of text for a provider.

use std::io;
use url::{Url, form_urlencoded};

pub(crate) fn display_text(input: &str, max: usize) -> String {
    input
        .split_whitespace()
        .flat_map(|word| word.chars().chain(std::iter::once(' ')))
        .filter(|&ch| {
            !ch.is_control()
                && !matches!(ch, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{200b}'..='\u{200f}')
        })
        .take(max)
        .collect::<String>()
        .trim()
        .to_owned()
}

const RESTRICTED: &[&str] = &[
    "accounts.google.com",
    "appleid.apple.com",
    "idmsa.apple.com",
    "login.microsoftonline.com",
    "login.microsoft.com",
    "login.live.com",
    "okta.com",
    "auth0.com",
    "id.atlassian.com",
    "login.yahoo.com",
    "challenges.cloudflare.com",
    "hcaptcha.com",
    "recaptcha.net",
    "aib.ie",
    "ptsb.ie",
    "revolut.com",
    "n26.com",
    "wise.com",
    "chase.com",
    "wellsfargo.com",
    "hsbc.com",
    "barclays.co.uk",
    "monzo.com",
    "americanexpress.com",
    "capitalone.com",
    "citi.com",
    "schwab.com",
    "fidelity.com",
    "vanguard.com",
    "coinbase.com",
    "venmo.com",
    "boi.ie",
    "stripe.com",
    "stripe.network",
    "adyen.com",
    "braintreegateway.com",
    "braintreepayments.com",
    "klarna.com",
    "squareup.com",
    "paypal.com",
];

mod sensitive;
pub(crate) use sensitive::sensitive_detail;

fn parameter_sensitive(raw: &str) -> bool {
    form_urlencoded::parse(raw.as_bytes()).any(|(key, _)| {
        let key = key.trim_start_matches(['?', '#']).to_ascii_lowercase();
        let key = key.rsplit_once('?').map_or(key.as_str(), |(_, key)| key);
        matches!(
            key,
            "code"
                | "access_token"
                | "refresh_token"
                | "id_token"
                | "session"
                | "sessionid"
                | "session_id"
                | "auth"
                | "authorization"
                | "token"
                | "secret"
                | "key"
                | "password"
                | "passwd"
                | "api_key"
                | "apikey"
                | "signature"
                | "sig"
                | "x-amz-signature"
                | "x-goog-signature"
        )
    })
}

/// Keep hash routes like documentation anchors, excluding sign-in or signed URLs.
pub(crate) fn restorable(input: &str) -> Option<Url> {
    if input.trim() != input
        || !input
            .split_once("://")
            .is_some_and(|(scheme, _)| scheme.eq_ignore_ascii_case("https") || scheme.eq_ignore_ascii_case("http"))
    {
        return None;
    }
    let mut url = crate::reading::web_url(input).ok()?;
    let hash = input.split_once('#').map(|(_, v)| v);
    if url.query().is_some_and(parameter_sensitive) || hash.is_some_and(parameter_sensitive) {
        return None;
    }
    url.set_fragment(hash);
    (url.as_str().len() <= 4096).then_some(url)
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum SharePolicy {
    Allowed,
    NeedsApproval,
    Refused,
}

pub(crate) fn site_origin(input: &str) -> Option<String> {
    Some(restorable(input)?.origin().ascii_serialization())
}

pub(crate) fn display_host(input: &str) -> Option<String> {
    Some(restorable(input)?.host_str()?.trim_end_matches('.').to_owned())
}

pub(crate) fn classify(input: &str, title: &str) -> SharePolicy {
    let Some(url) = restorable(input) else {
        return SharePolicy::Refused;
    };
    let Some(host) = url.host_str().map(|h| h.trim_end_matches('.')) else {
        return SharePolicy::Refused;
    };
    if RESTRICTED
        .iter()
        .any(|&base| host == base || host.strip_suffix(base).is_some_and(|s| s.ends_with('.')))
        || host.split('.').any(|label| {
            label.contains("bank")
                || label.contains("wallet")
                || label.contains("credit")
                || label.contains("cards")
                || label.contains("payments")
                || label.contains("checkout")
                || label.split('-').any(|part| part == "pay")
        })
    {
        return SharePolicy::Refused;
    }
    let decoded = form_urlencoded::parse(url.as_str().as_bytes())
        .flat_map(|(k, v)| [k, v])
        .collect::<Vec<_>>()
        .join(" ")
        .to_lowercase();
    let route = decoded
        .split(|c: char| !c.is_alphanumeric())
        .filter(|w| !w.is_empty())
        .collect::<Vec<_>>();
    if route.iter().any(|word| {
        matches!(
            *word,
            "login"
                | "signin"
                | "signup"
                | "oauth"
                | "oauth2"
                | "auth"
                | "accounts"
                | "account"
                | "banking"
                | "bank"
                | "checkout"
                | "cart"
                | "billing"
                | "pay"
                | "payment"
                | "payments"
                | "password"
                | "passkey"
                | "recaptcha"
        )
    }) || route
        .windows(2)
        .any(|w| matches!(w, ["sign" | "log", "in"] | ["sign", "up"] | ["github", "session"]))
        || (host == "github.com" && url.path().starts_with("/session"))
    {
        return SharePolicy::NeedsApproval;
    }
    let title = title.to_lowercase();
    let words = title
        .split(|c: char| !c.is_alphanumeric())
        .filter(|w| !w.is_empty())
        .collect::<Vec<_>>();
    if words.iter().any(|word| {
        matches!(
            *word,
            "signin" | "login" | "billing" | "checkout" | "payment" | "banking"
        )
    }) || words
        .windows(2)
        .any(|w| matches!(w, ["sign" | "log", "in"] | ["my", "account"] | ["account", "settings"]))
    {
        return SharePolicy::NeedsApproval;
    }
    SharePolicy::Allowed
}

pub(crate) fn may_share(input: &str, title: &str) -> io::Result<()> {
    match classify(input, title) {
        SharePolicy::Allowed => Ok(()),
        SharePolicy::NeedsApproval | SharePolicy::Refused => {
            Err(io::Error::other("Page sharing is unavailable on sign-in, account and payment pages"))
        }
    }
}

pub(crate) fn chat_share(input: &str, title: &str) -> io::Result<bool> {
    match classify(input, title) {
        SharePolicy::Allowed => Ok(false),
        SharePolicy::NeedsApproval => Ok(true),
        SharePolicy::Refused => Err(io::Error::other("Page sharing is unavailable on payment and bank pages")),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn credentials_and_transient_tokens_never_go_into_spaces() {
        for url in [
            "about:notes",
            "file:///Users/name/file",
            "https://x:y@a.test",
            "https://a.test/?%74oken=x",
            "https://a.test/#access_token=x",
            "https://a.test/#/auth?code=secret",
            "https://a.test/?X-Amz-Signature=secret",
            "http:example.test",
            "data:text/html,test",
        ] {
            assert!(restorable(url).is_none(), "{url}");
        }
        let address = "https://docs.test/guide?lang=fr#section-2";
        assert_eq!(restorable(address).unwrap().as_str(), address);
    }

    #[test]
    fn private_account_pages_are_excluded_from_context() {
        for url in [
            "https://my.chase.com",
            "https://login.example.test",
            "https://a.test/%62illing",
            "https://a.test/#/sign-in",
            "https://mybank.test",
            "https://github.com/session",
        ] {
            assert!(may_share(url, "").is_err(), "{url}");
        }
        assert!(may_share("https://a.test", "My account • Example").is_err());
        assert!(may_share("https://newschase.com/billingham", "Shorebirds").is_ok());
        assert!(may_share("https://a.test", "Design in nature").is_ok());
    }

    #[test]
    fn refused_vs_needs_approval_classification() {
        for refused in [
            "https://my.chase.com/overview",
            "https://mybank.test/dashboard",
            "https://wallet.example.test/cards",
            "https://pay.example.test/invoice",
            "https://user:pass@example.test/billing",
            "https://example.test/billing?token=secret",
            "about:settings",
        ] {
            assert_eq!(classify(refused, ""), SharePolicy::Refused, "{refused}");
            assert!(chat_share(refused, "").is_err(), "{refused}");
            assert!(may_share(refused, "").is_err(), "{refused}");
        }
        for (url, title) in [
            ("https://example.test/login", ""),
            ("https://example.test/%62illing", ""),
            ("https://example.test/account/plan", ""),
            ("http://127.0.0.1:8080/billing", "Billing statement"),
            ("https://github.com/session", ""),
            ("https://example.test/home", "My account • Example"),
            ("https://example.test/step2", "Checkout"),
        ] {
            assert_eq!(classify(url, title), SharePolicy::NeedsApproval, "{url} / {title}");
            assert_eq!(chat_share(url, title).unwrap(), true, "{url} / {title}");
            assert!(may_share(url, title).is_err(), "{url} / {title}");
        }
        assert_eq!(classify("https://example.test/docs", "API Reference"), SharePolicy::Allowed);
        assert_eq!(chat_share("https://example.test/docs", "API Reference").unwrap(), false);
        assert!(may_share("https://example.test/docs", "API Reference").is_ok());
    }
}
