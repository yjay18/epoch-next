/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Bounded tabular input. Table rows keep their original spelling and order.
//! Numeric columns have a second, typed representation used for calculations.
use super::{Value, bad, io, json};
use crate::dashboard::watch::measure::{Units, reading};
use std::collections::{BTreeSet, HashSet};

const MAX_ROWS: usize = 50_000;
const MAX_COLUMNS: usize = 64;
const MAX_CELLS: usize = 250_000;
const MAX_CELL_BYTES: usize = 16384;

pub(super) struct Column {
    pub name: String,
    pub units: Option<Units>,
    pub values: Vec<Option<f64>>,
    pub missing: usize,
}

pub(super) struct Table {
    pub rows: Vec<Vec<String>>,
    pub columns: Vec<Column>,
    pub search: Vec<String>,
}

fn large() -> io::Error {
    bad("Tables support 50,000 rows, 64 columns and up to 250,000 cells. Open the text to edit it.")
}
fn ragged() -> io::Error {
    bad("A row has a different number of fields than the header. Check separators and quotes in the text.")
}
fn quote() -> io::Error {
    bad("A quoted field is unfinished or has text after its closing quote.")
}
fn cell() -> io::Error {
    bad("A cell is too long to analyze. Open the text to see it.")
}
fn object() -> io::Error {
    bad("For a JSON table, use an array of objects with named fields.")
}
fn empty() -> io::Error {
    bad("Add a header and at least one row to start analyzing this file.")
}

fn csv(text: &str, separator: char) -> io::Result<(Vec<String>, Vec<Vec<String>>)> {
    enum Mode {
        Start,
        Bare,
        Quoted,
        Closed,
    }
    let mut mode = Mode::Start;
    let mut rows: Vec<Vec<String>> = vec![];
    let mut row = vec![];
    let mut field = String::new();
    let mut iter = text.chars().peekable();
    while let Some(c) = iter.next() {
        let newline = matches!(c, '\n' | '\r');
        if matches!(mode, Mode::Quoted) {
            if c == '"' {
                if iter.peek() == Some(&'"') {
                    iter.next();
                    field.push('"');
                } else {
                    mode = Mode::Closed;
                }
            } else {
                field.push(c);
            }
        } else if c == separator || newline {
            if c == '\r' && iter.peek() == Some(&'\n') {
                iter.next();
            }
            if newline && row.is_empty() && field.is_empty() && matches!(mode, Mode::Start) {
                continue;
            }
            if row.len() >= MAX_COLUMNS {
                return Err(large());
            }
            row.push(std::mem::take(&mut field));
            if newline {
                if rows.len() > MAX_ROWS || rows.len() * row.len() > MAX_CELLS {
                    return Err(large());
                }
                if rows.first().is_some_and(|headers| headers.len() != row.len()) {
                    return Err(ragged());
                }
                rows.push(std::mem::take(&mut row));
            }
            mode = Mode::Start;
        } else if c == '"' && matches!(mode, Mode::Start) {
            mode = Mode::Quoted;
        } else if c == '"' || matches!(mode, Mode::Closed) {
            return Err(quote());
        } else {
            mode = Mode::Bare;
            field.push(c);
        }
        if field.len() > MAX_CELL_BYTES {
            return Err(cell());
        }
    }
    if matches!(mode, Mode::Quoted) {
        return Err(quote());
    }
    if !matches!(mode, Mode::Start) || !row.is_empty() {
        row.push(field);
        if rows.first().is_some_and(|headers| headers.len() != row.len()) {
            return Err(ragged());
        }
        rows.push(row);
    }
    if rows.len() < 2 {
        return Err(empty());
    }
    let headers = rows.remove(0);
    Ok((headers, rows))
}

fn json_rows(text: &str) -> io::Result<(Vec<String>, Vec<Vec<String>>)> {
    // Reject pathological arrays before materializing deeply nested Values.
    let mut count = 0;
    let mut in_string = false;
    let mut escape = false;
    for byte in text.bytes() {
        if escape {
            escape = false;
            continue;
        }
        if in_string && byte == b'\\' {
            escape = true;
            continue;
        }
        if byte == b'"' {
            in_string = !in_string;
        }
        if !in_string && matches!(byte, b'[' | b'{' | b',') {
            count += 1;
            if count > MAX_CELLS + MAX_ROWS + 1 {
                return Err(large());
            }
        }
    }
    let values: Vec<Value> = serde_json::from_str(text).map_err(|_| object())?;
    if values.len() > MAX_ROWS {
        return Err(large());
    }
    let mut headers = BTreeSet::new();
    for row in &values {
        for key in row.as_object().ok_or_else(object)?.keys() {
            headers.insert(key.clone());
            if headers.len() > MAX_COLUMNS || values.len() * headers.len() > MAX_CELLS {
                return Err(large());
            }
        }
    }
    let headers: Vec<_> = headers.into_iter().collect();
    if headers.is_empty() {
        return Err(empty());
    }
    let mut rows = Vec::with_capacity(values.len());
    for object in values {
        let mut row = Vec::with_capacity(headers.len());
        for key in &headers {
            let item = match &object[key] {
                Value::Null => String::new(),
                Value::String(s) => s.clone(),
                v => v.to_string(),
            };
            if item.len() > MAX_CELL_BYTES {
                return Err(cell());
            }
            row.push(item);
        }
        rows.push(row);
    }
    Ok((headers, rows))
}

fn numeric(raw: &str) -> Option<(Units, f64)> {
    let text = raw.trim();
    if text.len() > 96 || !text.chars().any(|c| c.is_ascii_digit()) || text.contains('=') {
        return None;
    }
    // Accounting parentheses and a sign before a currency symbol must
    // affect the value, never become part of a column's unit label.
    let accounting = text.starts_with('(');
    let text = if accounting {
        text.strip_prefix('(')?.strip_suffix(')')?.trim()
    } else {
        text
    };
    let sign = text.chars().next().filter(|c| matches!(c, '-' | '−' | '+'));
    if accounting && (sign.is_some() || text.contains(['-', '−', '+'])) {
        return None;
    }
    let negative = accounting || matches!(sign, Some('-' | '−'));
    let text = sign.map_or(text, |c| text[c.len_utf8()..].trim_start());
    if text.starts_with(['-', '−', '+']) {
        return None;
    }
    if !text.contains([',', ' '])
        && (text.contains(['e', 'E']) || text.starts_with('.') || text.ends_with('.'))
        && let Ok(v) = text.parse::<f64>()
        && v.is_finite()
        && v.abs() <= 1e15
    {
        return Some((
            Units {
                before: String::new(),
                after: String::new(),
            },
            if negative { -v } else { v },
        ));
    }
    let (unit, number) = reading(text)?;
    if unit.before.chars().any(|c| {
        !matches!(
            c,
            '$' | '€' | '£' | '¥' | '₹' | '₩' | '₺' | '₽' | '₱' | '฿' | '₫' | '₦' | '₡' | '₪' | '₴'
        )
    }) || unit.before.chars().count() > 1
        || (number.is_sign_negative() && (sign.is_some() || accounting))
        || unit.after.chars().count() > 10
        || unit.after.contains(['\n', '\r', '\t', ')', '(', '>', '<', '+', '-'])
    {
        return None;
    }
    Some((unit, if negative { -number } else { number }))
}

impl Column {
    fn from_cells(name: String, rows: &[Vec<String>], i: usize) -> Self {
        let mut values = Vec::with_capacity(rows.len());
        let mut units = None;
        let mut missing = 0;
        let mut use_numbers = true;
        for row in rows {
            let text = row[i].trim();
            if text.is_empty() {
                missing += 1;
                if use_numbers {
                    values.push(None);
                }
            } else if use_numbers {
                if let Some((u, n)) = numeric(text)
                    && units.as_ref().is_none_or(|unit| *unit == u)
                {
                    if units.is_none() {
                        units = Some(u);
                    }
                    values.push(Some(n));
                } else {
                    units = None;
                    use_numbers = false;
                    values = vec![];
                }
            }
        }
        if units.is_none() {
            values = vec![];
        }
        Self {
            name,
            units,
            values,
            missing,
        }
    }
}

impl Table {
    pub fn parse(format: &str, text: &str) -> io::Result<Self> {
        let text = text.strip_prefix('\u{feff}').unwrap_or(text);
        let (headers, rows) = match format {
            "csv" => csv(text, ',')?,
            "tsv" => csv(text, '\t')?,
            "json" => json_rows(text)?,
            _ => return Err(bad("Choose a CSV, TSV or JSON table.")),
        };
        if rows.is_empty() {
            return Err(empty());
        }
        if rows.len() > MAX_ROWS || headers.len() > MAX_COLUMNS || rows.len() * headers.len() > MAX_CELLS {
            return Err(large());
        }
        let mut names = HashSet::new();
        let mut columns = Vec::with_capacity(headers.len());
        for (i, key) in headers.into_iter().enumerate() {
            let key = key.trim();
            if key.is_empty()
                || key.encode_utf16().count() > 100
                || key.chars().any(char::is_control)
                || !names.insert(key.to_lowercase())
            {
                return Err(bad(
                    "Give each column a unique, nonempty heading of up to 100 characters.",
                ));
            }
            columns.push(Column::from_cells(key.to_string(), &rows, i));
        }
        let search = rows.iter().map(|r| r.join("\t").to_lowercase()).collect();
        Ok(Self { columns, rows, search })
    }
    pub fn schema(&self) -> Value {
        let columns = self
            .columns
            .iter()
            .map(|c| json!({"name":c.name,"numeric":c.units.is_some(),"units":c.units,"missing":c.missing}))
            .collect::<Vec<_>>();
        json!({"rows":self.rows.len(),"columns":columns})
    }
}
