/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Inert HTML extraction for an approved research link, inside WebContent.
//! Tokenize once. Do not construct a navigable document, create a JS realm,
//! follow links, run CSS, or start a speculative loader. Treat every string
//! as untrusted text, including titles and anchors.

#[path = "../../../Libraries/RustDemangle.rs"]
mod rust_demangle;
#[path = "../../../Libraries/RustPanic.rs"]
mod rust_panic;

#[path = "../../Core/src/dashboard/watch/measure.rs"]
mod measure;
#[path = "../../Core/src/page_context/sensitive.rs"]
mod sensitive;
#[path = "../../Core/src/highlights/fingerprint.rs"]
mod fingerprint;
mod locator;
mod watch;

use libweb_html_tokenizer::token::{Attribute, Token, TokenPayload, TokenType};
use libweb_html_tokenizer::tokenizer::{HtmlTokenizer, State};
use serde_json::json;
use std::ffi::c_void;

const MAX_SOURCE: usize = 1024 * 1024;
const MAX_TEXT: usize = 192 * 1024;
const MAX_LINKS: usize = 64;
const MAX_DEPTH: usize = 96;
type Block = (u16, &'static str, String);

#[derive(Default)]
struct Extract {
    stack: Vec<Node>,
    text: String,
    title: String,
    parts: Vec<Block>,
    links: Vec<(String, String)>,
    link: Option<(usize, String, String)>,
    region: u16,
    size: usize,
    partial: bool,
    sensitive: bool,
    no_relative_links: bool,
}
struct Node {
    name: String,
    skip: bool,
    region: u16,
    kind: &'static str,
}

fn attr(attrs: &[Attribute], name: &str, limit: usize) -> Option<String> {
    let a = attrs.iter().find(|a| a.local_name.equals(name))?;
    (a.value.len() <= limit).then(|| String::from_utf16_lossy(&a.value.to_utf16()))
}

fn void(name: &str) -> bool {
    matches!(
        name,
        "area"
            | "base"
            | "br"
            | "col"
            | "embed"
            | "hr"
            | "img"
            | "input"
            | "link"
            | "meta"
            | "param"
            | "source"
            | "track"
            | "wbr"
    )
}
fn block(name: &str) -> bool {
    matches!(
        name,
        "article"
            | "main"
            | "section"
            | "div"
            | "p"
            | "li"
            | "blockquote"
            | "h1"
            | "h2"
            | "h3"
            | "h4"
            | "h5"
            | "h6"
            | "br"
            | "pre"
            | "tr"
            | "figure"
            | "figcaption"
            | "header"
            | "title"
            | "hr"
            | "address"
            | "dt"
            | "dd"
            | "ul"
            | "ol"
    )
}
fn skip(name: &str, attrs: &[Attribute]) -> bool {
    matches!(
        name,
        "script"
            | "style"
            | "noscript"
            | "textarea"
            | "form"
            | "select"
            | "input"
            | "button"
            | "output"
            | "iframe"
            | "template"
            | "object"
            | "svg"
            | "math"
            | "nav"
            | "footer"
            | "aside"
            | "dialog"
            | "audio"
            | "video"
            | "canvas"
            | "datalist"
    ) || attrs.iter().any(|a| {
        a.local_name.equals("hidden") || a.local_name.equals("inert") || a.local_name.equals("contenteditable")
    }) || attr(attrs, "aria-hidden", 16).is_some_and(|s| s.trim().eq_ignore_ascii_case("true"))
        || attr(attrs, "style", 1024).is_some_and(|s| {
            let style: String = s
                .chars()
                .filter(|c| !c.is_whitespace())
                .map(|c| c.to_ascii_lowercase())
                .collect();
            style.contains("display:none") || style.contains("visibility:hidden")
        })
}

fn append(text: &mut String, c: char) {
    if c.is_whitespace() {
        if !text.is_empty() && !text.ends_with(' ') {
            text.push(' ');
        }
    } else if !c.is_control() {
        text.push(c);
    }
}

impl Extract {
    fn flush(&mut self) {
        let text = std::mem::take(&mut self.text);
        let text = text.trim();
        if text.is_empty() {
            return;
        }
        let (region, kind) = self.stack.last().map_or((0, "text"), |n| (n.region, n.kind));
        if kind == "document" {
            if self.title.is_empty() {
                self.title = text.chars().take(240).collect();
            }
        } else {
            self.parts.push((region, kind, text.to_owned()));
        }
    }

    fn character(&mut self, cp: u32) {
        if self.stack.last().is_some_and(|n| n.skip) {
            return;
        }
        let Some(c) = char::from_u32(cp) else { return };
        let before = self.text.len();
        append(&mut self.text, c);
        self.size += self.text.len() - before;
        if let Some((_, _, label)) = &mut self.link
            && label.len() < 600
        {
            append(label, c);
        }
    }

    fn close(&mut self, i: usize) {
        if self.stack[i..].iter().any(|n| block(&n.name)) {
            self.flush();
        }
        if self.link.as_ref().is_some_and(|(start, _, _)| *start >= i)
            && let Some((_, address, label)) = self.link.take()
            && !label.trim().is_empty()
            && self.links.len() < MAX_LINKS
        {
            self.links.push((address, label));
        }
        self.stack.truncate(i);
    }

    fn open(&mut self, name: String, attrs: &[Attribute]) {
        if name == "base" {
            // Do not guess a destination when a site changes its base URL.
            self.no_relative_links = true;
        }
        if name == "input" {
            self.sensitive |= attrs
                .iter()
                .any(|a| (a.local_name.equals("type") || a.local_name.equals("autocomplete")) && a.value.len() > 256)
                || attr(attrs, "type", 256).is_some_and(|v| v.trim().eq_ignore_ascii_case("password"))
                || attr(attrs, "autocomplete", 256).is_some_and(|v| {
                    let v = v.to_ascii_lowercase();
                    v.contains("cc-") || v.contains("one-time-code") || v.contains("password")
                });
        }
        if block(&name) {
            self.flush();
        } else if matches!(name.as_str(), "th" | "td") {
            self.character(' ' as u32);
        }
        if void(&name) {
            return;
        }
        // Handle the common optional closing tags without building a DOM. On
        // malformed or deeply nested input prefer omitting text to unmasking it.
        if (block(&name) && self.stack.last().is_some_and(|n| n.name == "p"))
            || (matches!(name.as_str(), "li" | "tr" | "td" | "th") && self.stack.last().is_some_and(|n| n.name == name))
        {
            self.close(self.stack.len() - 1);
        }
        let parent = self.stack.last();
        let hidden = parent.is_some_and(|n| n.skip) || skip(&name, attrs);
        let region = match name.as_str() {
            "article" => {
                self.region += 1;
                self.region
            }
            "main" => 1,
            _ => parent.map_or(0, |n| n.region),
        };
        let kind = match name.as_str() {
            "title" => "document",
            "h1" => "title",
            "h2" | "h3" | "h4" | "h5" | "h6" => "heading",
            "li" => "list",
            "blockquote" => "quote",
            "pre" => "code",
            _ => parent.map_or("text", |n| n.kind),
        };
        if !hidden
            && name == "a"
            && self.links.len() < MAX_LINKS
            && self.link.is_none()
            && !attrs.iter().any(|a| a.local_name.equals("download"))
            && let Some(href) = attr(attrs, "href", 2048)
            && !href.is_empty()
            && href.len() <= 2048
            && !href.starts_with('#')
        {
            self.link = Some((self.stack.len(), href, String::new()));
        }
        self.stack.push(Node {
            name,
            skip: hidden,
            region,
            kind,
        });
    }

    fn parse(source: &str) -> Vec<u8> {
        let mut me = Extract {
            region: 1,
            ..Default::default()
        };
        let input = source.encode_utf16().collect::<Vec<_>>();
        let mut tokenizer = HtmlTokenizer::new(input);
        let mut token = Token::default();
        let mut tags = 0;
        loop {
            if me.sensitive {
                return br#"{"sensitive":true}"#.to_vec();
            }
            if me.size >= MAX_TEXT || me.parts.len() >= 2048 || tags >= 40000 || me.stack.len() > MAX_DEPTH {
                me.partial = true;
                break;
            }
            if let Some(cp) = tokenizer.try_fast_data_char() {
                me.character(cp);
                continue;
            }
            if !tokenizer.next_token_into(&mut token, false, false) {
                break;
            }
            match token.token_type {
                TokenType::StartTag => {
                    let TokenPayload::Tag {
                        tag_name, attributes, ..
                    } = &token.payload
                    else {
                        break;
                    };
                    let name = String::from_utf16_lossy(&tag_name.to_utf16());
                    match name.as_str() {
                        "script" => tokenizer.switch_to(State::ScriptData),
                        "style" | "xmp" | "iframe" | "noembed" | "noframes" | "noscript" => {
                            tokenizer.switch_to(State::RAWTEXT);
                        }
                        "title" | "textarea" => tokenizer.switch_to(State::RCDATA),
                        "plaintext" => tokenizer.switch_to(State::PLAINTEXT),
                        _ => (),
                    }
                    me.open(name, attributes);
                    tags += 1;
                }
                TokenType::EndTag => {
                    let name = String::from_utf16_lossy(&token.tag_name().to_utf16());
                    if let Some(i) = me.stack.iter().rposition(|n| n.name == name) {
                        me.close(i);
                    }
                    tags += 1;
                }
                TokenType::Character => me.character(token.code_point),
                TokenType::EndOfFile => break,
                _ => (),
            }
        }
        me.flush();
        if me.no_relative_links {
            me.links.retain(|(url, _)| url.starts_with("https://"));
        }
        let result = json!({"title":me.title,"blocks":me.parts,"partial":me.partial,
            "sensitive":false,"links":me.links});
        serde_json::to_vec(&result).unwrap_or_default()
    }
}

pub type Reply = unsafe extern "C" fn(context: *mut c_void, data: *const u8, size: usize);

/// # Safety
/// The immutable projection stays live for this call. The reply copies it synchronously.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_locate_highlights(input: *const u8, length: usize, context: *mut c_void, reply: Reply) {
    if input.is_null() || length == 0 || length > 2 * MAX_SOURCE {
        return;
    }
    let bytes = unsafe { ak::slice_from_raw_parts(input, length) };
    if let Ok(Some(report)) = std::panic::catch_unwind(|| locator::project(bytes)) {
        let result = serde_json::to_vec(&report).unwrap_or_default();
        if result.len() <= 64 * 1024 {
            unsafe { reply(context, result.as_ptr(), result.len()) }
        }
    }
}

/// # Safety
/// Caller retains input for this call. The reply copies the bytes before it returns.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_watch_projection(input: *const u8, length: usize, context: *mut c_void, reply: Reply) {
    if input.is_null() || length == 0 || length > 2 * MAX_SOURCE {
        return;
    }
    let bytes = unsafe { ak::slice_from_raw_parts(input, length) };
    if let Ok(Some(report)) = std::panic::catch_unwind(|| watch::project(bytes)) {
        let result = serde_json::to_vec(&report).unwrap_or_default();
        if result.len() <= 160 * 1024 {
            unsafe { reply(context, result.as_ptr(), result.len()) }
        }
    }
}

/// # Safety
/// Caller retains input for this call. The reply copies the bytes before it returns.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_extract_html(input: *const u8, length: usize, context: *mut c_void, reply: Reply) {
    if input.is_null() || length == 0 || length > MAX_SOURCE {
        return;
    }
    let bytes = unsafe { ak::slice_from_raw_parts(input, length) };
    let Ok(source) = std::str::from_utf8(bytes) else { return };
    if let Ok(result) = std::panic::catch_unwind(|| Extract::parse(source))
        && result.len() <= MAX_SOURCE
    {
        unsafe { reply(context, result.as_ptr(), result.len()) }
    }
}
