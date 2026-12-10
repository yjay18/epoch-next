/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Dot's own logic. The browser's C++ hands it what Dot's pages send, and shows them what it answers.

#[path = "../../../Libraries/RustDemangle.rs"]
mod rust_demangle;

#[path = "../../../Libraries/RustPanic.rs"]
mod rust_panic;

use std::ffi::c_void;

/// What Dot's core answers the message `name` from one of Dot's pages with, if it knows the message.
pub fn answer(name: &str) -> Option<String> {
    match name {
        "hello" => Some(format!("Dot core {} is running", env!("CARGO_PKG_VERSION"))),
        _ => None,
    }
}

/// Receives an answer: the caller's `context`, then the answer as UTF-8.
pub type Reply = unsafe extern "C" fn(context: *mut c_void, text: *const u8, length: usize);

/// Passes `reply` the answer to the message `name`, before returning. Returns false for a message Dot does not know.
///
/// # Safety
/// `name` points to `name_length` bytes, or `name_length` is zero. `reply` takes `context`, and copies the answer.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn dot_core_answer(
    name: *const u8,
    name_length: usize,
    context: *mut c_void,
    reply: Reply,
) -> bool {
    // SAFETY: The caller says so.
    let name = String::from_utf8_lossy(unsafe { ak::slice_from_raw_parts(name, name_length) });
    let Some(text) = answer(&name) else {
        return false;
    };
    // SAFETY: The caller says so.
    unsafe { reply(context, text.as_ptr(), text.len()) };
    true
}

#[cfg(test)]
mod tests {
    use super::answer;

    #[test]
    fn hello_names_the_core_and_its_version() {
        assert_eq!(
            answer("hello").as_deref(),
            Some(concat!("Dot core ", env!("CARGO_PKG_VERSION"), " is running"))
        );
    }

    #[test]
    fn unknown_messages_have_no_answer() {
        assert_eq!(answer("unknown"), None);
    }
}
