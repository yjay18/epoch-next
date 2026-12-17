/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Strict CSS validation for Restyle. Model and saved CSS is rejected outright if
//! it exceeds limits, uses escapes, loads external resources, or invokes unsafe rules.

pub(crate) const MAX_CSS_BYTES: usize = 16 * 1024;
const MAX_SELECTOR_BYTES: usize = 512;
const MAX_AT_DEPTH: usize = 3;

const FORBIDDEN_PROPERTIES: &[&str] = &[
    "behavior",
    "-moz-binding",
    "binding",
    "content",
    "src",
    "-o-link",
    "-o-link-source",
];

const FORBIDDEN_BARE_IDENTS: &[&str] = &[
    "expression",
    "behavior",
    "-moz-binding",
    "javascript",
    "vbscript",
    "-o-link",
    "-o-link-source",
];

const ALLOWED_SELECTOR_FUNCTIONS: &[&str] = &[
    "not",
    "is",
    "where",
    "has",
    "nth-child",
    "nth-last-child",
    "nth-of-type",
    "nth-last-of-type",
    "nth-col",
    "nth-last-col",
    "lang",
    "dir",
];

const ALLOWED_FUNCTIONS: &[&str] = &[
    "rgb",
    "rgba",
    "hsl",
    "hsla",
    "hwb",
    "lab",
    "lch",
    "oklab",
    "oklch",
    "color",
    "color-mix",
    "light-dark",
    "calc",
    "min",
    "max",
    "clamp",
    "abs",
    "sign",
    "round",
    "mod",
    "rem",
    "sin",
    "cos",
    "tan",
    "asin",
    "acos",
    "atan",
    "atan2",
    "pow",
    "sqrt",
    "hypot",
    "log",
    "exp",
    "linear-gradient",
    "radial-gradient",
    "conic-gradient",
    "repeating-linear-gradient",
    "repeating-radial-gradient",
    "repeating-conic-gradient",
    "repeat",
    "minmax",
    "fit-content",
    "var",
    "blur",
    "brightness",
    "contrast",
    "drop-shadow",
    "grayscale",
    "hue-rotate",
    "invert",
    "opacity",
    "saturate",
    "sepia",
    "translate",
    "translatex",
    "translatey",
    "translatez",
    "translate3d",
    "scale",
    "scalex",
    "scaley",
    "scalez",
    "scale3d",
    "rotate",
    "rotatex",
    "rotatey",
    "rotatez",
    "rotate3d",
    "skew",
    "skewx",
    "skewy",
    "matrix",
    "matrix3d",
    "perspective",
    "cubic-bezier",
    "steps",
    "rect",
    "inset",
    "circle",
    "ellipse",
    "polygon",
];

const URI_MARKERS: &[&str] = &[
    "http:",
    "https:",
    "data:",
    "javascript:",
    "vbscript:",
    "file:",
    "about:",
    "blob:",
    "ftp:",
    "//",
];

fn err(msg: &str) -> String {
    msg.to_owned()
}

pub(crate) fn extract_css_from_reply(raw: &str) -> Result<&str, String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return Err(err("The model returned empty CSS."));
    }
    if let Some(rest) = trimmed.strip_prefix("```") {
        let Some(body) = rest.strip_suffix("```") else {
            return Err(err("The model did not return valid CSS."));
        };
        let Some((lang, inner)) = body.split_once('\n') else {
            return Err(err("The model did not return valid CSS."));
        };
        let lang = lang.trim_end_matches('\r').trim();
        if !lang.is_empty() && !lang.eq_ignore_ascii_case("css") {
            return Err(err("The model did not return CSS."));
        }
        let inner = inner.trim();
        if inner.is_empty() || inner.contains("```") {
            return Err(err("The model did not return valid CSS."));
        }
        return Ok(inner);
    }
    if trimmed.contains("```") {
        return Err(err("The model did not return CSS only."));
    }
    Ok(trimmed)
}

fn is_ident_start(b: u8) -> bool {
    b.is_ascii_alphabetic() || b == b'_' || b == b'-'
}

fn is_ident_cont(b: u8) -> bool {
    b.is_ascii_alphanumeric() || b == b'_' || b == b'-'
}

fn check_string_content(content: &str) -> Result<(), String> {
    let lower = content.to_ascii_lowercase();
    if URI_MARKERS.iter().any(|marker| lower.contains(marker)) {
        return Err(err("CSS strings cannot contain URLs or scripts."));
    }
    Ok(())
}

/// Scans past a comment starting at `i` (`/*` already verified), returning the index after `*/`.
fn skip_comment(bytes: &[u8], i: usize) -> Result<usize, String> {
    let mut pos = i + 2;
    while pos + 1 < bytes.len() {
        if bytes[pos] == b'*' && bytes[pos + 1] == b'/' {
            return Ok(pos + 2);
        }
        pos += 1;
    }
    Err(err("Unclosed CSS comment."))
}

/// Scans past a quoted string starting at `i`, returning the index after the closing quote.
fn skip_string(s: &str, i: usize) -> Result<usize, String> {
    let bytes = s.as_bytes();
    let quote = bytes[i];
    let mut pos = i + 1;
    while pos < bytes.len() {
        let b = bytes[pos];
        if b == b'\n' || b == b'\r' {
            return Err(err("Unclosed CSS string."));
        }
        if b == quote {
            check_string_content(&s[i + 1..pos])?;
            return Ok(pos + 1);
        }
        pos += 1;
    }
    Err(err("Unclosed CSS string."))
}

fn skip_ws_and_comments(bytes: &[u8], mut i: usize) -> Result<usize, String> {
    while i < bytes.len() {
        if bytes[i].is_ascii_whitespace() {
            i += 1;
        } else if i + 1 < bytes.len() && bytes[i] == b'/' && bytes[i + 1] == b'*' {
            i = skip_comment(bytes, i)?;
        } else if i + 1 < bytes.len() && bytes[i] == b'*' && bytes[i + 1] == b'/' {
            return Err(err("Unexpected closing CSS comment."));
        } else {
            break;
        }
    }
    Ok(i)
}

/// Strips comments outside quoted strings and collapses comments to single spaces.
fn strip_comments(s: &str) -> Result<String, String> {
    let bytes = s.as_bytes();
    let mut out = String::with_capacity(s.len());
    let mut i = 0;
    while i < bytes.len() {
        let b = bytes[i];
        if b == b'"' || b == b'\'' {
            let end = skip_string(s, i)?;
            out.push_str(&s[i..end]);
            i = end;
        } else if b == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'*' {
            i = skip_comment(bytes, i)?;
            out.push(' ');
        } else if b == b'*' && i + 1 < bytes.len() && bytes[i + 1] == b'/' {
            return Err(err("Unexpected closing CSS comment."));
        } else {
            let ch = s[i..].chars().next().unwrap();
            out.push(ch);
            i += ch.len_utf8();
        }
    }
    Ok(out)
}

fn split_top_level(s: &str, delim: u8) -> Result<Vec<&str>, String> {
    let bytes = s.as_bytes();
    let mut parts = Vec::new();
    let mut start = 0;
    let mut paren = 0usize;
    let mut bracket = 0usize;
    let mut i = 0;
    while i < bytes.len() {
        let b = bytes[i];
        if b == b'"' || b == b'\'' {
            i = skip_string(s, i)?;
            continue;
        }
        if b == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'*' {
            i = skip_comment(bytes, i)?;
            continue;
        }
        if b == b'*' && i + 1 < bytes.len() && bytes[i + 1] == b'/' {
            return Err(err("Unexpected closing CSS comment."));
        }
        match b {
            b'(' => paren += 1,
            b')' => {
                paren = paren
                    .checked_sub(1)
                    .ok_or_else(|| err("Unbalanced CSS parentheses."))?;
            }
            b'[' => bracket += 1,
            b']' => {
                bracket = bracket
                    .checked_sub(1)
                    .ok_or_else(|| err("Unbalanced CSS brackets."))?;
            }
            c if c == delim && paren == 0 && bracket == 0 => {
                parts.push(&s[start..i]);
                start = i + 1;
            }
            _ => {}
        }
        i += 1;
    }
    if paren != 0 || bracket != 0 {
        return Err(err("Unbalanced CSS delimiter."));
    }
    parts.push(&s[start..]);
    Ok(parts)
}

fn validate_selector_list(raw: &str) -> Result<(), String> {
    let clean = strip_comments(raw)?;
    let parts = split_top_level(&clean, b',')?;
    if parts.is_empty() {
        return Err(err("Missing CSS selector."));
    }
    for part in parts {
        let sel = part.trim();
        if sel.is_empty() || sel.len() > MAX_SELECTOR_BYTES {
            return Err(err("Invalid CSS selector."));
        }
        let bytes = sel.as_bytes();
        let mut i = 0;
        let mut paren = 0usize;
        let mut bracket = 0usize;
        while i < bytes.len() {
            let b = bytes[i];
            if b == b'"' || b == b'\'' {
                i = skip_string(sel, i)?;
                continue;
            }
            match b {
                b'(' => paren += 1,
                b')' => {
                    paren = paren
                        .checked_sub(1)
                        .ok_or_else(|| err("Invalid CSS selector."))?;
                }
                b'[' => bracket += 1,
                b']' => {
                    bracket = bracket
                        .checked_sub(1)
                        .ok_or_else(|| err("Invalid CSS selector."))?;
                }
                b'A'..=b'Z'
                | b'a'..=b'z'
                | b'0'..=b'9'
                | b'_'
                | b'-'
                | b'.'
                | b'#'
                | b'*'
                | b'>'
                | b'+'
                | b'~'
                | b':'
                | b'|'
                | b'^'
                | b'$'
                | b'=' => {}
                b',' if paren > 0 => {}
                c if c.is_ascii_whitespace() => {}
                // Non-ASCII class and id names; CSS syntax itself is all ASCII.
                c if c >= 0x80 => {}
                _ => return Err(err("Unsupported character in CSS selector.")),
            }
            if is_ident_start(b) {
                let start = i;
                i += 1;
                while i < bytes.len() && is_ident_cont(bytes[i]) {
                    i += 1;
                }
                let ident = sel[start..i].to_ascii_lowercase();
                if FORBIDDEN_BARE_IDENTS.contains(&ident.as_str()) {
                    return Err(err("Forbidden keyword in CSS selector."));
                }
                let after = skip_ws_and_comments(bytes, i)?;
                if after < bytes.len()
                    && bytes[after] == b'('
                    && !ALLOWED_SELECTOR_FUNCTIONS.contains(&ident.as_str())
                {
                    return Err(err("Unsupported function in CSS selector."));
                }
                continue;
            }
            i += 1;
        }
        if paren != 0 || bracket != 0 {
            return Err(err("Unbalanced CSS selector."));
        }
    }
    Ok(())
}

fn validate_value_or_prelude(raw: &str, allow_colon_in_parens: bool) -> Result<(), String> {
    let bytes = raw.as_bytes();
    let mut i = 0;
    let mut paren = 0usize;
    let mut bracket = 0usize;
    let mut has_token = false;
    while i < bytes.len() {
        let b = bytes[i];
        if b.is_ascii_whitespace() {
            i += 1;
            continue;
        }
        if b == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'*' {
            i = skip_comment(bytes, i)?;
            continue;
        }
        if b == b'*' && i + 1 < bytes.len() && bytes[i + 1] == b'/' {
            return Err(err("Unexpected closing CSS comment."));
        }
        if b == b'"' || b == b'\'' {
            i = skip_string(raw, i)?;
            has_token = true;
            continue;
        }
        has_token = true;
        match b {
            b'{' | b'}' | b'@' | b';' => return Err(err("Unsupported token in CSS value.")),
            b'>' => {
                if !allow_colon_in_parens || paren == 0 {
                    return Err(err("Unsupported '>' in CSS value."));
                }
                i += 1;
            }
            b':' => {
                if !allow_colon_in_parens || paren == 0 {
                    return Err(err("Unsupported ':' in CSS value."));
                }
                i += 1;
            }
            b'(' => {
                paren += 1;
                i += 1;
            }
            b')' => {
                paren = paren
                    .checked_sub(1)
                    .ok_or_else(|| err("Unbalanced CSS parentheses."))?;
                i += 1;
            }
            b'[' => {
                bracket += 1;
                i += 1;
            }
            b']' => {
                bracket = bracket
                    .checked_sub(1)
                    .ok_or_else(|| err("Unbalanced CSS brackets."))?;
                i += 1;
            }
            c if is_ident_start(c) => {
                let start = i;
                i += 1;
                while i < bytes.len() && is_ident_cont(bytes[i]) {
                    i += 1;
                }
                let ident = raw[start..i].to_ascii_lowercase();
                if FORBIDDEN_BARE_IDENTS.contains(&ident.as_str()) {
                    return Err(err("CSS value uses a forbidden identifier."));
                }
                let after = skip_ws_and_comments(bytes, i)?;
                if after < bytes.len() && bytes[after] == b'(' {
                    let media_logic_ok = allow_colon_in_parens
                        && matches!(ident.as_str(), "and" | "or" | "not" | "selector");
                    if !media_logic_ok && !ALLOWED_FUNCTIONS.contains(&ident.as_str()) {
                        return Err(err("Unsupported CSS function."));
                    }
                    i = after;
                }
            }
            _ => {
                i += 1;
            }
        }
    }
    if paren != 0 || bracket != 0 {
        return Err(err("Unbalanced CSS value delimiters."));
    }
    if !has_token {
        return Err(err("Empty CSS value."));
    }
    Ok(())
}

fn valid_property_name(name: &str) -> bool {
    let bytes = name.as_bytes();
    if bytes.is_empty() {
        return false;
    }
    if let Some(rest) = name.strip_prefix("--") {
        return !rest.is_empty() && rest.bytes().all(is_ident_cont);
    }
    let idx = if bytes[0] == b'-' { 1 } else { 0 };
    idx < bytes.len()
        && bytes[idx].is_ascii_alphabetic()
        && bytes[idx + 1..].iter().all(|&b| is_ident_cont(b))
}

fn has_unquoted_brace(s: &str) -> Result<bool, String> {
    let bytes = s.as_bytes();
    let mut i = 0;
    while i < bytes.len() {
        let b = bytes[i];
        if b == b'"' || b == b'\'' {
            i = skip_string(s, i)?;
            continue;
        }
        if b == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'*' {
            i = skip_comment(bytes, i)?;
            continue;
        }
        if b == b'{' || b == b'}' {
            return Ok(true);
        }
        i += 1;
    }
    Ok(false)
}

fn validate_declarations(body: &str) -> Result<usize, String> {
    if has_unquoted_brace(body)? {
        return Err(err("Nested blocks are not allowed inside CSS rules."));
    }
    let decls = split_top_level(body, b';')?;
    let mut count = 0;
    for decl in decls {
        let stripped = strip_comments(decl)?;
        if stripped.trim().is_empty() {
            continue;
        }
        // Locate first top-level `:` in the raw declaration so comments/strings stay intact.
        let parts = split_top_level(decl, b':')?;
        if parts.len() < 2 {
            return Err(err("Invalid CSS declaration."));
        }
        let prop_clean = strip_comments(parts[0])?;
        let prop = prop_clean.trim();
        if !valid_property_name(prop) {
            return Err(err("Invalid CSS property name."));
        }
        let prop_lower = prop.to_ascii_lowercase();
        if FORBIDDEN_PROPERTIES.contains(&prop_lower.as_str()) {
            return Err(err("Forbidden CSS property."));
        }
        // Rejoin remainder after first `:` so any extra `:` triggers value rejection cleanly.
        let colon_offset = parts[0].len();
        let val = &decl[colon_offset + 1..];
        validate_value_or_prelude(val, false)?;
        count += 1;
    }
    Ok(count)
}

fn validate_block(s: &str, depth: usize) -> Result<(usize, usize), String> {
    let bytes = s.as_bytes();
    let mut i = 0;
    let mut rules = 0usize;
    let mut decls = 0usize;

    while i < bytes.len() {
        i = skip_ws_and_comments(bytes, i)?;
        if i >= bytes.len() {
            break;
        }
        if bytes[i] == b'}' {
            return Err(err("Unexpected '}' in CSS."));
        }

        // Scan prelude up to `{` (or reject `;` at rule level).
        let prelude_start = i;
        let mut paren = 0usize;
        let mut bracket = 0usize;
        let mut open_brace = None;
        while i < bytes.len() {
            let b = bytes[i];
            if b == b'"' || b == b'\'' {
                i = skip_string(s, i)?;
                continue;
            }
            if b == b'/' && i + 1 < bytes.len() && bytes[i + 1] == b'*' {
                i = skip_comment(bytes, i)?;
                continue;
            }
            if b == b'*' && i + 1 < bytes.len() && bytes[i + 1] == b'/' {
                return Err(err("Unexpected closing CSS comment."));
            }
            match b {
                b'(' => paren += 1,
                b')' => {
                    paren = paren
                        .checked_sub(1)
                        .ok_or_else(|| err("Unbalanced CSS parentheses."))?;
                }
                b'[' => bracket += 1,
                b']' => {
                    bracket = bracket
                        .checked_sub(1)
                        .ok_or_else(|| err("Unbalanced CSS brackets."))?;
                }
                b'{' if paren == 0 && bracket == 0 => {
                    open_brace = Some(i);
                    break;
                }
                b';' | b'}' if paren == 0 && bracket == 0 => {
                    return Err(err("Unsupported CSS statement."));
                }
                _ => {}
            }
            i += 1;
        }
        if paren != 0 || bracket != 0 {
            return Err(err("Unbalanced CSS delimiter."));
        }
        let Some(brace_idx) = open_brace else {
            return Err(err("Incomplete CSS rule."));
        };

        let prelude = &s[prelude_start..brace_idx];

        // Find matching `}` for the `{` block.
        let body_start = brace_idx + 1;
        let mut j = body_start;
        let mut level = 1usize;
        while j < bytes.len() && level > 0 {
            let b = bytes[j];
            if b == b'"' || b == b'\'' {
                j = skip_string(s, j)?;
                continue;
            }
            if b == b'/' && j + 1 < bytes.len() && bytes[j + 1] == b'*' {
                j = skip_comment(bytes, j)?;
                continue;
            }
            if b == b'*' && j + 1 < bytes.len() && bytes[j + 1] == b'/' {
                return Err(err("Unexpected closing CSS comment."));
            }
            if b == b'{' {
                level += 1;
            } else if b == b'}' {
                level -= 1;
                if level == 0 {
                    break;
                }
            }
            j += 1;
        }
        if level != 0 {
            return Err(err("Unclosed CSS block."));
        }
        let body = &s[body_start..j];
        i = j + 1;

        let prelude_trimmed = prelude.trim();
        if let Some(after_at) = prelude_trimmed.strip_prefix('@') {
            if depth >= MAX_AT_DEPTH {
                return Err(err("CSS at-rule nesting is too deep."));
            }
            let name_end = after_at
                .bytes()
                .position(|b| !is_ident_cont(b))
                .unwrap_or(after_at.len());
            let at_name = after_at[..name_end].to_ascii_lowercase();
            if !matches!(at_name.as_str(), "media" | "supports" | "container") {
                return Err(err("Unsupported CSS at-rule."));
            }
            let rest_prelude = &after_at[name_end..];
            if rest_prelude.trim().is_empty() {
                return Err(err("Incomplete CSS at-rule."));
            }
            validate_value_or_prelude(rest_prelude, true)?;
            let (sub_rules, sub_decls) = validate_block(body, depth + 1)?;
            if sub_rules == 0 {
                return Err(err("Empty CSS at-rule."));
            }
            rules += sub_rules;
            decls += sub_decls;
        } else {
            validate_selector_list(prelude)?;
            let rule_decls = validate_declarations(body)?;
            if rule_decls == 0 {
                return Err(err("Empty CSS rule."));
            }
            rules += 1;
            decls += rule_decls;
        }
    }

    Ok((rules, decls))
}

pub(crate) fn validate_css(raw: &str) -> Result<String, String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return Err(err("Empty CSS."));
    }
    if trimmed.len() > MAX_CSS_BYTES {
        return Err(err("Restyle CSS exceeds 16 KB."));
    }
    if trimmed.contains('\\') || trimmed.contains('<') {
        return Err(err("CSS contains a forbidden character or escape."));
    }
    if trimmed
        .chars()
        .any(|c| c == '\0' || (c.is_ascii_control() && !matches!(c, '\t' | '\n' | '\r')))
    {
        return Err(err("CSS contains invalid control characters."));
    }

    let (rules, decls) = validate_block(trimmed, 0)?;
    if rules == 0 || decls == 0 {
        return Err(err("No CSS rules found."));
    }
    Ok(trimmed.to_owned())
}
