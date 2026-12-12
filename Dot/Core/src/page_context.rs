/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Rules shared by Chat and saved tab sets. A location can be useful for reopening
//! a page without being a suitable source of text for a provider.

use std::io;
use url::{Url, form_urlencoded};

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

/// Guard against common credential formats in short owner-provided text.
/// A negative match still requires the usual user review before sharing.
pub(crate) fn sensitive_detail(text: &str) -> bool {
    let lower = text.to_ascii_lowercase();
    let suspect = [
        "password",
        "passcode",
        "card number",
        "credit card",
        "api_key",
        "api-key",
        "api key",
        "token",
        "bearer ",
        "private key",
        "secret key",
        "one-time code",
        "security code",
        "github_pat_",
        "ghp_",
        "gho_",
        "sk-proj-",
        "sk-ant-",
        "://",
    ];
    let mut digits = 0;
    text.is_empty()
        || text.chars().count() > 240
        || text
            .chars()
            .any(|c| c.is_control() || matches!(c, '<' | '>' | '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'))
        || suspect.iter().any(|s| lower.contains(s))
        || lower
            .split(|ch: char| !ch.is_ascii_alphanumeric() && !matches!(ch, '-' | '_'))
            .any(|part| {
                matches!(part, "cvv" | "cvc" | "otp" | "pin")
                    || part.starts_with("sk-") && part.len() > 18
                    || part.len() >= 30 && part.bytes().any(|b| b.is_ascii_digit())
            })
        || text.bytes().any(|b| {
            if b.is_ascii_digit() {
                digits += 1;
            } else if b != b'-' && b != b' ' {
                digits = 0;
            }
            digits >= 13
        })
}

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

pub(crate) fn may_share(input: &str, title: &str) -> io::Result<()> {
    let blocked = || io::Error::other("Page sharing is unavailable on sign-in, account and payment pages");
    let url = restorable(input).ok_or_else(blocked)?;
    let host = url.host_str().ok_or_else(blocked)?.trim_end_matches('.');
    if RESTRICTED
        .iter()
        .any(|&base| host == base || host.strip_suffix(base).is_some_and(|s| s.ends_with('.')))
        || host.split('.').any(|label| {
            label.contains("bank")
                || label.contains("wallet")
                || matches!(label, "pay" | "credit" | "payments" | "checkout" | "cards")
        })
    {
        return Err(blocked());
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
        return Err(blocked());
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
        return Err(blocked());
    }
    Ok(())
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
}
