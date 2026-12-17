/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local, declarative analysis. Expressions name table columns, never paths,
//! programs or URLs. A stored view refuses changes in the selected units.
use super::table::Table;
use super::{Value, bad, io, json};
use crate::dashboard::watch::measure::Units;
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, HashSet};

const GROUP_LIMIT: usize = 2048;
const VISIBLE: usize = 12;
const PAGE: usize = 40;

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
enum Operation {
    Count,
    Sum,
    Average,
    Median,
    Min,
    Max,
}

impl Operation {
    fn title(self) -> &'static str {
        match self {
            Self::Count => "Row count",
            Self::Sum => "Sum",
            Self::Average => "Average",
            Self::Median => "Median",
            Self::Min => "Minimum",
            Self::Max => "Maximum",
        }
    }
    fn score(self, values: &mut [f64]) -> Option<f64> {
        if self != Self::Count && values.is_empty() {
            return None;
        }
        Some(match self {
            Self::Count => values.len() as f64,
            Self::Min => values.iter().copied().reduce(f64::min)?,
            Self::Max => values.iter().copied().reduce(f64::max)?,
            Self::Sum | Self::Average => {
                let mut sum: f64 = 0.;
                let mut correction = 0.;
                for &x in values.iter() {
                    let t = sum + x;
                    correction += if sum.abs() >= x.abs() {
                        (sum - t) + x
                    } else {
                        (x - t) + sum
                    };
                    sum = t;
                }
                (sum + correction) / if self == Self::Average { values.len() as f64 } else { 1. }
            }
            Self::Median => {
                let middle = values.len() / 2;
                let even = values.len().is_multiple_of(2);
                let (left, result, _) = values.select_nth_unstable_by(middle, f64::total_cmp);
                if even {
                    let lower = left.iter().copied().reduce(f64::max)?;
                    f64::midpoint(lower, *result)
                } else {
                    *result
                }
            }
        })
    }
}

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
pub(super) struct Recipe {
    op: Operation,
    measure: Option<String>,
    group: Option<String>,
    #[serde(default)]
    pub(super) filter: String,
    #[serde(default)]
    pub(super) line: bool,
}

fn valid_string(s: &str, limit: usize) -> bool {
    s.encode_utf16().count() <= limit && !s.chars().any(char::is_control)
}

impl Recipe {
    pub fn valid(&self) -> bool {
        [&self.measure, &self.group]
            .iter()
            .all(|v| v.as_ref().is_none_or(|s| !s.is_empty() && valid_string(s, 100)))
            && valid_string(&self.filter, 140)
            && (self.measure.is_some() == (self.op != Operation::Count))
    }
    pub fn title(&self) -> String {
        let with = self.measure.as_ref().map(|m| format!(" of {m}")).unwrap_or_default();
        let by = self.group.as_ref().map(|g| format!(" by {g}")).unwrap_or_default();
        format!("{}{with}{by}", self.op.title())
    }
    fn select(task: &str, table: &Table) -> (Self, Option<&'static str>) {
        let number = table.columns.iter().find(|c| c.units.is_some());
        let category = table
            .columns
            .iter()
            .enumerate()
            .find(|(i, c)| {
                if c.units.is_some() {
                    return false;
                }
                let mut labels = HashSet::new();
                for row in table.rows.iter().take(240) {
                    if !row[*i].trim().is_empty() {
                        labels.insert(row[*i].trim());
                    }
                    if labels.len() > VISIBLE {
                        return false;
                    }
                }
                labels.len() >= 2
            })
            .map(|(_, column)| column.name.clone());
        let mut recipe = Self {
            op: if number.is_some() {
                Operation::Average
            } else {
                Operation::Count
            },
            measure: number.map(|n| n.name.clone()),
            group: category,
            filter: String::new(),
            line: false,
        };
        let request = task.trim().to_lowercase();
        if request.is_empty() {
            return (recipe, None);
        }
        let mut words = request.strip_prefix("chart ").unwrap_or(&request);
        if let Some(after) = words.strip_prefix("line ") {
            words = after;
            recipe.line = true;
        }
        let (op, tail) = words.split_once(' ').unwrap_or((words, ""));
        let operation = match op {
            "sum" | "total" => Operation::Sum,
            "average" | "avg" | "mean" => Operation::Average,
            "median" => Operation::Median,
            "min" | "minimum" => Operation::Min,
            "max" | "maximum" => Operation::Max,
            "count" => Operation::Count,
            "summary" | "summarize" if tail.is_empty() => return (recipe, None),
            _ => return (recipe, Some("Choose a calculation below. Try “sum Trips by Month”.")),
        };
        let rest = tail.strip_prefix("of ").unwrap_or(tail);
        let (value, group) = if operation == Operation::Count {
            (
                "",
                rest.strip_prefix("rows ")
                    .unwrap_or(rest)
                    .strip_prefix("by ")
                    .unwrap_or(""),
            )
        } else {
            rest.rsplit_once(" by ").unwrap_or((rest, ""))
        };
        let resolve = |field: &str, number: bool| {
            table
                .columns
                .iter()
                .find(|c| c.name.to_lowercase() == field.trim() && (!number || c.units.is_some()))
                .map(|c| c.name.clone())
        };
        let by = resolve(group, false);
        let measure = resolve(value, true);
        if (!group.is_empty() && by.is_none())
            || (operation != Operation::Count && measure.is_none())
            || (operation == Operation::Count && !matches!(rest, "" | "rows") && group.is_empty())
        {
            return (
                recipe,
                Some("That request didn’t match the columns. Adjust the suggested calculation."),
            );
        }
        recipe.op = operation;
        recipe.measure = measure;
        recipe.group = by;
        (recipe, None)
    }
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Point {
    pub name: String,
    pub value: f64,
    pub display: String,
    pub samples: usize,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct ResultSet {
    pub total: Option<f64>,
    pub display: String,
    pub matches: usize,
    pub missing: usize,
    pub groups: usize,
    pub points: Vec<Point>,
    pub units: Option<Units>,
}

fn clip(text: &str, budget: usize) -> String {
    if text.len() <= budget {
        return text.into();
    }
    let mut result = text[..text.floor_char_boundary(budget)].to_owned();
    result.push('…');
    result
}

fn display(value: f64, units: Option<&Units>) -> String {
    let mut number = if value == 0. {
        "0".into()
    } else if value.abs() < 0.0001 || value.abs() >= 1e12 {
        format!("{value:.5e}")
    } else {
        format!("{value:.4}").trim_end_matches('0').trim_end_matches('.').into()
    };
    if (10_000.0..1e12).contains(&value.abs()) {
        let digits = number.find('.').unwrap_or(number.len());
        let start = usize::from(number.starts_with('-'));
        let mut at = digits;
        while at > start + 3 {
            at -= 3;
            number.insert(at, ',');
        }
    }
    if let Some(units) = units {
        if !units.before.is_empty() {
            number.insert_str(0, &units.before);
        }
        if !units.after.is_empty() {
            if !units.after.starts_with(['%', '‰', '°']) {
                number.push(' ');
            }
            number.push_str(&units.after);
        }
    }
    number
}

impl ResultSet {
    // Both surfaces draw the same zero baseline. Horizontal bars use thousandths
    // so small negative values never get folded into the positive series.
    pub fn plot(&self) -> Value {
        let low = self.points.iter().map(|p| p.value).fold(0., f64::min);
        let high = self.points.iter().map(|p| p.value).fold(0., f64::max);
        let span = if high == low { 1. } else { high - low };
        let scale = |v: f64| (((v - low) / span * 1000.).round() as i32).clamp(0, 1000);
        let zero = scale(0.);
        let points = self
            .points
            .iter()
            .enumerate()
            .map(|(i, point)| {
                let x = if self.points.len() == 1 {
                    500
                } else {
                    i * 1000 / (self.points.len() - 1)
                };
                let v = scale(point.value);
                json!({"left":v.min(zero), "width":(v-zero).abs(), "negative":point.value<0.,
                "x":x, "y":1000-v})
            })
            .collect::<Vec<_>>();
        json!({"zero":zero, "points":points})
    }

    pub fn valid(&self) -> bool {
        self.total.is_none_or(f64::is_finite)
            && self.matches <= 50_000
            && self.missing <= self.matches
            && self.points.len() <= VISIBLE
            && self.groups <= GROUP_LIMIT
            && self.points.len() <= self.groups
            && self.points.iter().all(|p| {
                p.value.is_finite() && p.name.len() <= 108 && p.samples <= self.matches && p.display.len() <= 180
            })
            && self.display.len() <= 180
    }
}

fn stale() -> io::Error {
    bad("The selected columns changed. Choose the calculation again.")
}

impl Table {
    pub fn suggestion(&self, task: &str) -> Value {
        let (recipe, advice) = Recipe::select(task, self);
        json!({"recipe":recipe,"advice":advice})
    }
    fn column(&self, key: &str) -> io::Result<usize> {
        self.columns.iter().position(|c| c.name == key).ok_or_else(stale)
    }
    fn indices(&self, filter: &str) -> Vec<usize> {
        let filter = filter.trim().to_lowercase();
        (0..self.rows.len())
            .filter(|&i| filter.is_empty() || self.search[i].contains(&filter))
            .collect()
    }
    pub fn aggregate(&self, recipe: &Recipe) -> io::Result<ResultSet> {
        self.compute(recipe, &self.indices(&recipe.filter))
    }
    fn compute(&self, recipe: &Recipe, rows: &[usize]) -> io::Result<ResultSet> {
        if !recipe.valid() {
            return Err(stale());
        }
        let column = recipe
            .measure
            .as_deref()
            .map(|m| self.column(m))
            .transpose()?
            .map(|i| &self.columns[i]);
        if column.is_some_and(|c| c.units.is_none()) {
            return Err(bad("Use a column with matching numbers and units."));
        }
        let units = column.and_then(|c| c.units.clone());
        let group = recipe.group.as_deref().map(|g| self.column(g)).transpose()?;
        let mut numbers = Vec::with_capacity(rows.len());
        let mut ordered: Vec<(&str, Vec<f64>)> = vec![];
        let mut positions = HashMap::<&str, usize>::new();
        for &i in rows {
            let value = match column {
                Some(c) => {
                    if let Some(value) = c.values[i] {
                        value
                    } else {
                        continue;
                    }
                }
                None => 1.,
            };
            numbers.push(value);
            if let Some(k) = group {
                let key = self.rows[i][k].trim();
                let index = *positions.entry(key).or_insert_with(|| {
                    ordered.push((key, Vec::new()));
                    ordered.len() - 1
                });
                if ordered.len() > GROUP_LIMIT {
                    return Err(bad(
                        "Choose a column with fewer than 2,049 groups or narrow the filter.",
                    ));
                }
                ordered[index].1.push(value);
            }
        }
        let total = recipe.op.score(&mut numbers);
        let mut categories: Vec<_> = ordered
            .into_iter()
            .filter_map(|(key, mut values)| Some((key, recipe.op.score(&mut values)?, values.len())))
            .collect();
        if !recipe.line {
            categories.sort_by(|a, b| b.1.total_cmp(&a.1).then_with(|| a.0.cmp(b.0)));
        }
        let groups = categories.len();
        let points = categories
            .into_iter()
            .take(VISIBLE)
            .map(|(key, value, samples)| Point {
                name: if key.is_empty() {
                    "(Empty)".into()
                } else {
                    clip(key, 96)
                },
                display: display(value, units.as_ref()),
                value,
                samples,
            })
            .collect();
        Ok(ResultSet {
            total,
            display: total.map(|n| display(n, units.as_ref())).unwrap_or_else(|| "—".into()),
            matches: rows.len(),
            missing: rows.len() - numbers.len(),
            groups,
            points,
            units,
        })
    }

    pub fn query(&self, p: &Value) -> io::Result<Value> {
        let recipe: Recipe = serde_json::from_value(p["recipe"].clone()).map_err(|_| stale())?;
        if !recipe.valid() {
            return Err(stale());
        }
        let mut indices = self.indices(&recipe.filter);
        let (stats, warning) = match self.compute(&recipe, &indices) {
            Ok(aggregate) => (Some(aggregate), None),
            Err(e) => (None, Some(e.to_string())),
        };
        if let Some(by) = p["order"].as_str() {
            let col = self.column(by)?;
            let numbers = &self.columns[col].values;
            let reverse = p["desc"] == true;
            indices.sort_by(|&a, &b| {
                let order = if numbers.is_empty() {
                    self.rows[a][col].cmp(&self.rows[b][col])
                } else {
                    match (numbers[a], numbers[b]) {
                        (Some(x), Some(y)) => x.total_cmp(&y),
                        (None, None) => std::cmp::Ordering::Equal,
                        (None, _) => return std::cmp::Ordering::Greater,
                        (_, None) => return std::cmp::Ordering::Less,
                    }
                };
                if reverse { order.reverse() } else { order }
            });
        }
        let pages = indices.len().div_ceil(PAGE).max(1);
        let page = p["page"].as_u64().unwrap_or_default().min((pages - 1) as u64) as usize;
        let cells = indices
            .iter()
            .skip(page * PAGE)
            .take(PAGE)
            .map(|&row| json!({"index":row+1,"cells":self.rows[row].iter().map(|s|clip(s,128)).collect::<Vec<_>>()}))
            .collect::<Vec<_>>();
        Ok(
            json!({"ok":true,"title":recipe.title(),"stats":stats,"plot":stats.as_ref().map(ResultSet::plot),"warning":warning,"rows":cells,"page":page,
            "pages":pages,"count":indices.len(),"start":page*PAGE,"recipe":recipe}),
        )
    }
}
