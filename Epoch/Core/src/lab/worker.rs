/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::{Boards, Engine, Store, Value, bad, id, invalid, io, json, required};
use std::collections::{HashMap, VecDeque};
use std::sync::mpsc;
use std::thread;
use std::time::{Duration, Instant};
use zeroize::Zeroizing;

const MAX_REQUEST: usize = 4 * 1024 * 1024 + 16384;
const QUEUE_LIMIT: usize = 8;
const EXPIRY: Duration = Duration::from_secs(60);

pub(crate) struct LabReply {
    pub raw: String,
    pub changed: bool,
    pub board: Option<String>,
}
impl LabReply {
    fn new(result: io::Result<Value>) -> Self {
        let value = result.unwrap_or_else(|e| json!({"ok":false,"message":e.to_string()}));
        Self {
            changed: value["ok"] == true && value["changed"] == true,
            board: value["board"].as_str().map(str::to_string),
            raw: value.to_string(),
        }
    }
}

struct Job {
    input: String,
    reply: mpsc::Sender<LabReply>,
}

struct Background {
    sender: Option<mpsc::SyncSender<Job>>,
    thread: Option<thread::JoinHandle<()>>,
}

impl Background {
    fn start(store: Store, boards: Boards) -> io::Result<Self> {
        let (sender, incoming) = mpsc::sync_channel::<Job>(QUEUE_LIMIT);
        let thread = thread::Builder::new()
            .name("Epoch Next Files".into())
            .spawn(move || {
                let mut engine = Engine::new(store, boards);
                loop {
                    // Keep one parsed table while it is being explored. Once idle
                    // drop its data, then block without a polling timer.
                    let task = if engine.cached.is_some() {
                        match incoming.recv_timeout(Duration::from_secs(45)) {
                            Ok(job) => job,
                            Err(mpsc::RecvTimeoutError::Disconnected) => break,
                            Err(mpsc::RecvTimeoutError::Timeout) => {
                                engine.cached = None;
                                continue;
                            }
                        }
                    } else if let Ok(job) = incoming.recv() {
                        job
                    } else {
                        break;
                    };
                    let result = serde_json::from_str::<Value>(&task.input)
                        .map_err(|_| invalid())
                        .and_then(|v| {
                            let op = required(&v, "op")?;
                            engine.call(op, &v["data"])
                        });
                    let _ = task.reply.send(LabReply::new(result));
                }
            })
            .map_err(|_| bad("Couldn’t start Files."))?;
        Ok(Self {
            sender: Some(sender),
            thread: Some(thread),
        })
    }
}
impl Drop for Background {
    fn drop(&mut self) {
        self.sender.take();
        if let Some(worker) = self.thread.take() {
            let _ = worker.join();
        }
    }
}

#[derive(Default)]
pub(super) struct Drafts(VecDeque<(Instant, String, Zeroizing<String>)>);

impl Drafts {
    fn command(&mut self, method: &str, data: &str) -> io::Result<Value> {
        self.0.retain(|(start, ..)| start.elapsed() < EXPIRY);
        if data.len() > 4096 {
            return Err(bad("Keep this calculation under 256 characters."));
        }
        let v: Value = serde_json::from_str(data).map_err(|_| invalid())?;
        if method == "prepare" {
            let task = crate::bar::lab_input(required(&v, "input")?).ok_or_else(invalid)?;
            if task.chars().any(char::is_control) || task.encode_utf16().count() > 256 {
                return Err(bad("Keep this calculation under 256 characters."));
            }
            if task.is_empty() {
                return Ok(json!({"ok":true,"url":"about:files#lab"}));
            }
            if self.0.len() >= 4 {
                self.0.pop_front();
            }
            let token = id();
            let url = format!("about:files#request={token}");
            self.0.push_back((Instant::now(), token, Zeroizing::new(task.into())));
            return Ok(json!({"ok":true,"url":url}));
        }
        let index = self
            .0
            .iter()
            .position(|(_, token, _)| v["token"] == *token)
            .ok_or_else(|| bad("This calculation request expired. Type it again."))?;
        let (_, _, task) = self.0.remove(index).ok_or_else(invalid)?;
        Ok(json!({"ok":true,"task":task.as_str()}))
    }
}

#[derive(Default)]
pub(crate) struct Service {
    worker: Option<Background>,
    waiting: HashMap<u64, (Instant, mpsc::Receiver<LabReply>)>,
    next: u64,
    drafts: Drafts,
}

impl Service {
    fn submit(&mut self, store: &Store, boards: Boards, input: &str) -> io::Result<Value> {
        if input.len() > MAX_REQUEST {
            return Err(bad("This request is too large for Files."));
        }
        let full = || bad("Files is busy. Try again in a moment.");
        self.waiting.retain(|_, (time, _)| time.elapsed() < EXPIRY);
        if self.waiting.len() >= QUEUE_LIMIT {
            return Err(full());
        }
        if self.worker.is_none() {
            self.worker = Some(Background::start(store.clone(), boards)?);
        }
        let sender = self.worker.as_ref().and_then(|w| w.sender.as_ref()).ok_or_else(full)?;
        let (reply, receiver) = mpsc::channel();
        sender
            .try_send(Job {
                reply,
                input: input.to_string(),
            })
            .map_err(|_| full())?;
        self.next += 1;
        self.waiting.insert(self.next, (Instant::now(), receiver));
        Ok(json!({"ticket":self.next}))
    }
    fn poll(&mut self, ticket: u64) -> LabReply {
        let Some((_, receiver)) = self.waiting.get(&ticket) else {
            return LabReply::new(Err(bad("The file request expired.")));
        };
        let result = match receiver.try_recv() {
            Ok(message) => message,
            Err(mpsc::TryRecvError::Empty) => return LabReply::new(Ok(json!({"pending":true}))),
            Err(mpsc::TryRecvError::Disconnected) => LabReply::new(Err(invalid())),
        };
        self.waiting.remove(&ticket);
        result
    }
    pub fn call(&mut self, store: Option<&Store>, boards: Boards, method: &str, input: &str) -> LabReply {
        let answer = match method {
            "prepare" | "takeDraft" => self.drafts.command(method, input),
            "submit" => store.ok_or_else(invalid).and_then(|s| self.submit(s, boards, input)),
            "poll" if input.len() <= 24 => return self.poll(serde_json::from_str(input).unwrap_or_default()),
            "release" if input.len() <= 512 => {
                // A closed page can have an approved write in the queue. Drop
                // the receiver now and let other tabs read behind that write.
                if let Ok(data) = serde_json::from_str::<Value>(input)
                    && let Some(ticket) = data["ticket"].as_u64()
                    && self.waiting.remove(&ticket).is_some()
                    && data["invalidate"] == true
                {
                    return LabReply {
                        raw: "null".into(),
                        changed: true,
                        board: data["board"].as_str().map(str::to_owned),
                    };
                }
                Ok(Value::Null)
            }
            "shutdown" => {
                *self = Self::default();
                Ok(Value::Null)
            }
            _ => Err(invalid()),
        };
        LabReply::new(answer)
    }
}
