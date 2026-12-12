/*
 * Copyright (c) 2026-present, the Dot developers.
 */
mod measure;

#[cfg(test)]
use crate::page_context::sensitive_detail;
#[cfg(test)]
mod sensitive {
    pub(super) use super::sensitive_detail;
}
#[cfg(test)]
#[path = "../../../Extractor/src/watch.rs"]
mod renderer;
