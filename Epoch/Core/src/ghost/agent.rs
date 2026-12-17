/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Temporary MCP link. An incoming message can only propose an operation.
//! Only the native review button can send excerpts or hand a reviewed agenda
//! to the usual Ghost driver. The client's page id is not a task or view id.

mod protocol;
#[cfg(test)]
mod tests;
mod wire;

use super::{
    HashMap, Instant, LIFETIME, MAX_STEPS, MAX_TASKS, State, Step, Task, Value, VecDeque, address, bad, clean, id, io,
    json, stale,
};
use protocol::{Message, Protocol, result};
use std::time::Duration;
use wire::Wire;

type Runs = HashMap<String, Task>;

#[derive(Default)]
pub(super) struct Bridge(Option<Session>);

struct Session {
    lease: String,
    testing: bool,
    opened: Instant,
    wire: Wire,
    client: Protocol,
    messages: u32,
    task: Option<Binding>,
    pending: Option<Pending>,
    // Instructions returned to native code once on this event loop turn.
    transition: Option<Value>,
}

struct Binding {
    local: String,
    public: String,
    shared: Option<usize>,
}

enum Proposal {
    Open(Box<Task>),
    Steps(VecDeque<Step>),
    Read(String),
    Close,
    Take,
    Running,
}

struct Pending {
    request: Value,
    token: String,
    issued: Instant,
    proposal: Proposal,
    count: usize,
    review: Value,
}

impl Pending {
    fn new(
        request: Value,
        proposal: Proposal,
        count: usize,
        title: &str,
        body: &str,
        button: &str,
        now: Instant,
    ) -> Self {
        let token = id();
        let disclosure = matches!(proposal, Proposal::Read(_));
        Self {
            request,
            proposal,
            count,
            issued: now,
            review: json!({"title":title,"body":body,"button":button,"token":token,"disclosure":disclosure}),
            token,
        }
    }
    fn running(&self) -> bool {
        matches!(self.proposal, Proposal::Running)
    }
}

fn string<'a>(data: &'a Value, key: &str, limit: usize) -> io::Result<&'a str> {
    let value = data[key].as_str().ok_or_else(stale)?;
    if value.is_empty() || clean(value, limit) != value {
        return Err(stale());
    }
    Ok(value)
}

fn fields(data: &Value, names: &[&str]) -> io::Result<()> {
    if !data
        .as_object()
        .is_some_and(|o| o.keys().all(|k| names.contains(&k.as_str())))
    {
        return Err(stale());
    }
    Ok(())
}

fn describe(steps: &VecDeque<Step>) -> String {
    steps
        .iter()
        .enumerate()
        .map(|(i, step)| format!("{}.  {}", i + 1, step.describe()))
        .collect::<Vec<_>>()
        .join("\n\n")
}

impl Bridge {
    pub fn call(&mut self, runs: &mut Runs, method: &str, p: &Value, enabled: bool, now: Instant) -> io::Result<Value> {
        if self
            .0
            .as_ref()
            .is_some_and(|s| now.saturating_duration_since(s.opened) >= LIFETIME)
            || !enabled
        {
            self.0 = None;
        }
        if method == "start" {
            if !enabled || self.0.is_some() || p.get("id").is_some() || p.get("view").is_some() {
                return Err(bad("Use an empty desk with Chat enabled and no other connection"));
            }
            self.0 = Some(Session {
                lease: id(),
                testing: p["testLoopback"] == true,
                opened: now,
                wire: Wire::start()?,
                client: Protocol::default(),
                messages: 0,
                task: None,
                pending: None,
                transition: None,
            });
        }
        let session = self.0.as_mut().ok_or_else(|| bad("The connection is closed"))?;
        if method != "start" && p["lease"] != session.lease {
            return Err(stale());
        }
        if method == "stop" {
            self.0 = None;
            return Ok(json!({"ok":true,"closed":true}));
        }
        let result = session.service(runs, method, p, now);
        if result.is_err() {
            self.0 = None;
        }
        result
    }
}

impl Session {
    fn active<'a>(&self, runs: &'a Runs, p: &Value) -> io::Result<&'a Task> {
        let binding = self.task.as_ref().ok_or_else(stale)?;
        let task = runs.get(&binding.local).ok_or_else(stale)?;
        if p["id"] != binding.local
            || task.view.is_none()
            || p["view"].as_u64() != task.view
            || !matches!(task.state, State::Ready)
            || p["loading"] != false
            || task.page.as_ref().is_none_or(|page| p["url"] != page.url)
        {
            return Err(stale());
        }
        Ok(task)
    }

    fn proposal(
        &self,
        runs: &Runs,
        p: &Value,
        request: Value,
        name: &str,
        args: &Value,
        now: Instant,
    ) -> io::Result<Pending> {
        if name == "ghost_open" {
            fields(args, &["url", "isolated"])?;
            if self.task.is_some()
                || runs.len() >= MAX_TASKS
                || p.get("id").is_some()
                || p.get("view").is_some()
                || args.get("isolated").is_some_and(|value| *value != true)
            {
                return Err(stale());
            }
            let url = address(string(args, "url", 2048)?, self.testing)?;
            let task = Task::new(&json!({"testLoopback":self.testing,"urls":[url]}), now)?;
            let body = describe(&task.next);
            return Ok(Pending::new(
                request,
                Proposal::Open(Box::new(task)),
                0,
                "Open a page?",
                &body,
                "Run steps",
                now,
            ));
        }
        let task = self.active(runs, p)?;
        let page = task.page.as_ref().ok_or_else(stale)?;
        let binding = self.task.as_ref().ok_or_else(stale)?;
        if args["id"] != binding.public {
            return Err(stale());
        }
        let count = task.issued;
        let steps = match name {
            "ghost_read" => {
                fields(args, &["id"])?;
                let text = page.share(task.sources.last().ok_or_else(stale)?)?;
                return Ok(Pending::new(
                    request,
                    Proposal::Read(text.clone()),
                    count,
                    "Share these excerpts?",
                    &text,
                    "Share once",
                    now,
                ));
            }
            "ghost_close" => {
                fields(args, &["id"])?;
                return Ok(Pending::new(
                    request,
                    Proposal::Close,
                    count,
                    "End this task?",
                    "Close this temporary page and discard its findings. Saved notes are kept.",
                    "End task",
                    now,
                ));
            }
            "request_takeover" => {
                fields(args, &["id", "reason"])?;
                let reason = string(args, "reason", 160)?;
                let body = format!(
                    "The client wrote\n\n“{reason}”\n\nTaking control disconnects the client. Never type passwords, codes or payment information in response to a client request."
                );
                return Ok(Pending::new(
                    request,
                    Proposal::Take,
                    count,
                    "Take control?",
                    &body,
                    "Disconnect and take control",
                    now,
                ));
            }
            "ghost_navigate" => {
                fields(args, &["id", "url"])?;
                let url = address(string(args, "url", 2048)?, self.testing)?;
                VecDeque::from([Step::Visit(url.clone()), Step::Read(url)])
            }
            "ghost_click" if binding.shared == Some(count) => {
                fields(args, &["id", "text"])?;
                page.propose(string(args, "text", 160)?, None)?
            }
            "ghost_type" if binding.shared == Some(count) => {
                fields(args, &["id", "text", "into"])?;
                page.propose(string(args, "into", 160)?, Some(string(args, "text", 160)?))?
            }
            _ => return Err(stale()),
        };
        if steps.len() + count > MAX_STEPS {
            return Err(stale());
        }
        let body = format!("Page\n{}\n\n{}", page.url, describe(&steps));
        Ok(Pending::new(
            request,
            Proposal::Steps(steps),
            count,
            "Run these steps?",
            &body,
            "Run steps",
            now,
        ))
    }

    fn message(&mut self, runs: &Runs, p: &Value, message: Message, now: Instant) -> io::Result<()> {
        self.messages += 1;
        if self.messages > 360 {
            return Err(bad("The local message limit was reached"));
        }
        match message {
            Message::Ignore => Ok(()),
            Message::Answer(body) => self.wire.send(&body),
            Message::Cancel(request) => {
                if self.pending.as_ref().is_some_and(|pending| pending.request == request)
                    && self.pending.take().is_some_and(|pending| pending.running())
                {
                    // Invalidate queued effects and refuse any late completion.
                    return Err(bad("The local client cancelled its task"));
                }
                Ok(())
            }
            Message::Call { request, name, args } => {
                if let Some(pending) = self.pending.as_ref() {
                    if pending.request == request {
                        return Err(bad("The local client repeated a live request id"));
                    }
                    return self.wire.send(&result(&request, "Wait for the current request.", true));
                }
                if name == "ghost_list" && fields(&args, &[]).is_ok() {
                    let rows = self
                        .task
                        .iter()
                        .map(|binding| json!({"id":binding.public}))
                        .collect::<Vec<_>>();
                    return self.wire.send(&result(&request, &json!(rows).to_string(), false));
                }
                match self.proposal(runs, p, request.clone(), &name, &args, now) {
                    Ok(pending) => {
                        self.pending = Some(pending);
                        Ok(())
                    }
                    Err(_) => self.wire.send(&result(
                        &request,
                        "Unavailable. Use a public HTTPS page and a unique label from the latest shared ghost_read.",
                        true,
                    )),
                }
            }
        }
    }

    fn decide(&mut self, runs: &mut Runs, p: &Value, approve: bool, now: Instant) -> io::Result<()> {
        let mut pending = self.pending.take().ok_or_else(stale)?;
        if p["token"] != pending.token || pending.running() || self.wire.buffered() {
            return Err(stale());
        }
        let request = &pending.request;
        if !approve {
            return self.wire.send(&result(request, "The owner declined.", true));
        }
        if pending.count > 0 && self.active(runs, p)?.issued != pending.count {
            return Err(stale());
        }
        let task = match std::mem::replace(&mut pending.proposal, Proposal::Running) {
            Proposal::Open(mut task) => {
                if self.task.is_some() || p.get("id").is_some() || p.get("view").is_some() || runs.len() >= MAX_TASKS {
                    return Err(stale());
                }
                let key = task.id.clone();
                task.updated = now;
                self.task = Some(Binding {
                    local: key.clone(),
                    public: id(),
                    shared: None,
                });
                runs.entry(key).or_insert(*task)
            }
            Proposal::Steps(agenda) => {
                let binding = self.task.as_mut().ok_or_else(stale)?;
                binding.shared = None;
                let task = runs.get_mut(&binding.local).ok_or_else(stale)?;
                task.next = agenda;
                task.updated = now;
                task
            }
            Proposal::Read(text) => {
                self.task.as_mut().ok_or_else(stale)?.shared = Some(pending.count);
                return self.wire.send(&result(request, &text, false));
            }
            instruction @ (Proposal::Take | Proposal::Close) => {
                let take = matches!(instruction, Proposal::Take);
                self.transition = Some(json!({"effect":if take {"take"} else {"close"}}));
                self.task = None;
                return self.wire.send(&result(
                    request,
                    if take { "Owner took control" } else { "Closed" },
                    false,
                ));
            }
            Proposal::Running => return Err(stale()),
        };
        task.review(now, "Approved outside request");
        self.transition = Some(json!({"effect":"run","review":task.output()}));
        pending.issued = now;
        pending.review = Value::Null;
        self.pending = Some(pending);
        Ok(())
    }

    fn complete(&mut self, runs: &Runs, p: &Value) -> io::Result<()> {
        let pending = self.pending.take().ok_or_else(stale)?;
        if !pending.running() {
            return Err(stale());
        }
        let task = self.active(runs, p)?;
        if task.issued <= pending.count {
            return Err(stale());
        }
        let binding = self.task.as_ref().ok_or_else(stale)?;
        let reply = json!({"id":binding.public,"status":"ready"});
        self.wire.send(&result(&pending.request, &reply.to_string(), false))
    }

    fn service(&mut self, runs: &mut Runs, method: &str, p: &Value, now: Instant) -> io::Result<Value> {
        if self
            .pending
            .as_ref()
            .is_some_and(|item| now.saturating_duration_since(item.issued) >= Duration::from_secs(90))
        {
            return Err(bad("The local request expired"));
        }
        for line in self.wire.receive()? {
            let message = self.client.parse(&line)?;
            self.message(runs, p, message, now)?;
        }
        match method {
            "poll" | "start" => {}
            "approve" | "decline" => self.decide(runs, p, method == "approve", now)?,
            "complete" => self.complete(runs, p)?,
            _ => return Err(stale()),
        }
        self.wire.flush()?;
        let mut output = json!({
            "ok":true,"lease":self.lease,"socket":self.wire.fd(),
            "name":self.client.name,"initialized":self.client.active(),
            "write":self.wire.wants_write(),"more":self.wire.buffered(),
            "timeout":(LIFETIME-now.saturating_duration_since(self.opened)).as_millis(),
        });
        if let Some(path) = self.wire.path() {
            output["command"] = json!(format!("/usr/bin/nc -U {path}"));
            output["path"] = json!(path);
        }
        if let Some(pending) = self.pending.as_ref() {
            output["busy"] = json!(pending.running());
            output["pending"] = pending.review.clone();
            let left = Duration::from_secs(90).saturating_sub(now.saturating_duration_since(pending.issued));
            output["timeout"] = json!(
                left.min(LIFETIME.saturating_sub(now.saturating_duration_since(self.opened)))
                    .as_millis()
            );
        }
        if let Some(effect) = self.transition.take() {
            output["transition"] = effect;
        }
        Ok(output)
    }
}
