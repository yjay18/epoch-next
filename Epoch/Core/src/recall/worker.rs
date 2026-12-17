/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::{Engine, Preferences, Secret, Store, Value, json};
use std::collections::HashMap;
use std::sync::{Arc, Mutex, mpsc};
use std::thread;
use std::time::{Duration, Instant};

type Policy = Arc<Mutex<Option<(u64, Preferences)>>>;
type Replies = HashMap<u64, (Instant, mpsc::Receiver<String>)>;

enum Request {
    Call(String),
    Unlock {
        slot: String,
        key: Secret,
        create: bool,
        owner: u64,
    },
    Shutdown,
}

struct Job {
    request: Request,
    result: mpsc::Sender<String>,
}

struct Worker {
    sender: mpsc::SyncSender<Job>,
    thread: Option<thread::JoinHandle<()>>,
    policy: Policy,
}

fn error(message: &str) -> String {
    json!({"ok":false,"message":message}).to_string()
}

impl Worker {
    fn start(store: Store) -> Option<Self> {
        let (sender, jobs) = mpsc::sync_channel::<Job>(12);
        let policy = Policy::default();
        let shared = policy.clone();
        let thread = thread::Builder::new()
            .name("Epoch Next Recall".into())
            .spawn(move || {
                let mut engine = Engine::new(store);
                while let Ok(job) = jobs.recv() {
                    let mut background = false;
                    let result = match job.request {
                        Request::Shutdown => break,
                        Request::Unlock {
                            slot,
                            key,
                            create,
                            owner,
                        } if owner == engine.owner => engine.unlock(slot, key, create),
                        Request::Unlock { .. } => Err(super::bad("Reopen Recall and try again")),
                        Request::Call(raw) => serde_json::from_str::<Value>(&raw)
                            .map_err(std::io::Error::from)
                            .and_then(|p| {
                                background = p["op"] == "capture";
                                engine.call(p)
                            }),
                    };
                    if let Err(e) = &result
                        && (background || engine.archive.is_some() && e.kind() != std::io::ErrorKind::Other)
                    {
                        // A write failure must not leave the UI claiming capture is running.
                        engine.archive = None;
                        engine.generation += 1;
                        engine.last_error = Some("Recall stopped. Reopen this collection to try again.".to_string());
                    }
                    let allowed = engine
                        .archive
                        .as_ref()
                        .filter(|a| !a.prefs.paused)
                        .map(|a| (engine.generation, a.prefs.clone()));
                    *shared.lock().unwrap_or_else(|e| e.into_inner()) = allowed;
                    let response = result.map_or_else(|e| error(&e.to_string()), |v| v.to_string());
                    let _ = job.result.send(response);
                }
            })
            .ok()?;
        Some(Self {
            sender,
            thread: Some(thread),
            policy,
        })
    }
}

impl Drop for Worker {
    fn drop(&mut self) {
        let (result, _) = mpsc::channel();
        let _ = self.sender.send(Job {
            request: Request::Shutdown,
            result,
        });
        if let Some(thread) = self.thread.take() {
            let _ = thread.join();
        }
    }
}

#[derive(Default)]
pub(crate) struct Service {
    worker: Option<Worker>,
    next: u64,
    replies: Replies,
}

impl Service {
    fn submit(&mut self, store: &Store, request: Request) -> u64 {
        if self.worker.is_none() {
            self.worker = Worker::start(store.clone());
        }
        let Some(worker) = &self.worker else {
            return 0;
        };
        let (result, reply) = mpsc::channel();
        self.replies
            .retain(|_, (stamp, _)| stamp.elapsed() < Duration::from_secs(90));
        if self.replies.len() >= 48 || worker.sender.try_send(Job { request, result }).is_err() {
            return 0;
        }
        self.next += 1;
        self.replies.insert(self.next, (Instant::now(), reply));
        self.next
    }

    pub(crate) fn unlock(&mut self, store: &Store, slot: String, key: Secret, create: bool, owner: u64) -> u64 {
        self.submit(
            store,
            Request::Unlock {
                slot,
                key,
                create,
                owner,
            },
        )
    }

    fn poll(&mut self, ticket: u64) -> String {
        let Some((_, reply)) = self.replies.get(&ticket) else {
            return error("Local search expired");
        };
        let response = match reply.try_recv() {
            Ok(raw) => raw,
            Err(mpsc::TryRecvError::Empty) => return r#"{"pending":true}"#.into(),
            Err(mpsc::TryRecvError::Disconnected) => error("Local search stopped"),
        };
        self.replies.remove(&ticket);
        response
    }

    fn allowed(&self, data: &str) -> Option<u64> {
        let worker = self.worker.as_ref()?;
        let guard = worker.policy.lock().ok()?;
        let (generation, prefs) = guard.as_ref()?;
        let page: Value = serde_json::from_str(data).ok()?;
        prefs.address(page["url"].as_str()?, page["title"].as_str()?)?;
        Some(*generation)
    }

    pub fn handle(&mut self, store: &Store, method: &str, data: &str) -> String {
        match method {
            "submit" if data.len() <= 4 * 1024 * 1024 => {
                let ticket = self.submit(store, Request::Call(data.to_string()));
                json!({"ticket":ticket}).to_string()
            }
            "poll" if data.len() < 32 => self.poll(serde_json::from_str(data).unwrap_or_default()),
            "allowed" if data.len() <= 16 * 1024 => self.allowed(data).unwrap_or_default().to_string(),
            "shutdown" => {
                self.worker = None;
                self.replies.clear();
                "null".into()
            }
            _ => error("Unsupported Recall request"),
        }
    }
}
