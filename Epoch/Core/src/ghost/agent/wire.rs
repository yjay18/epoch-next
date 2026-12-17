/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! One Unix-domain peer, created by a native button. Qt watches the descriptor.
//! No worker, network port, persistent identity, token file or idle polling.

use super::{bad, id};
use serde_json::Value;
use std::fs;
use std::io::{self, ErrorKind, Read, Write};
use std::os::fd::{AsRawFd, RawFd};
use std::os::unix::fs::{DirBuilderExt, PermissionsExt};
use std::os::unix::net::{UnixListener, UnixStream};
use std::path::PathBuf;

const MAX_LINE: usize = 16 * 1024;
const MAX_OUT: usize = 192 * 1024;
const BLOCK: usize = 8192;

struct Inbox(PathBuf);

impl Inbox {
    fn new() -> io::Result<Self> {
        // Keep the address short on macOS, where sockaddr_un holds 104 bytes.
        // Generate every component ourselves, including the path copied for
        // the client. Never read a discovery file from the shared directory.
        let root = PathBuf::from("/tmp").join(format!("epoch-next-{}", id()));
        fs::DirBuilder::new().mode(0o700).create(&root)?;
        Ok(Self(root))
    }

    fn path(&self) -> PathBuf {
        self.0.join("mcp")
    }
}

impl Drop for Inbox {
    fn drop(&mut self) {
        let _ = fs::remove_file(self.path());
        let _ = fs::remove_dir(&self.0);
    }
}

#[cfg(target_os = "macos")]
fn same_user(stream: &UnixStream) -> bool {
    let (mut uid, mut gid) = (0, 0);
    // SAFETY: stream owns a live descriptor and both outputs are writable.
    unsafe { libc::getpeereid(stream.as_raw_fd(), &raw mut uid, &raw mut gid) == 0 && uid == libc::geteuid() }
}

#[cfg(target_os = "linux")]
fn same_user(stream: &UnixStream) -> bool {
    let mut credentials = libc::ucred { pid: 0, uid: 0, gid: 0 };
    let mut size = size_of::<libc::ucred>() as libc::socklen_t;
    // SAFETY: the initialized output buffer exactly matches the specified size.
    unsafe {
        libc::getsockopt(
            stream.as_raw_fd(),
            libc::SOL_SOCKET,
            libc::SO_PEERCRED,
            std::ptr::from_mut(&mut credentials).cast(),
            &raw mut size,
        ) == 0
            && size as usize == size_of::<libc::ucred>()
            && credentials.uid == libc::geteuid()
    }
}

enum Endpoint {
    Waiting(UnixListener, Inbox),
    Connected(UnixStream),
}

pub(super) struct Wire {
    endpoint: Endpoint,
    input: Vec<u8>,
    output: Vec<u8>,
}

impl Wire {
    pub fn start() -> io::Result<Self> {
        let folder = Inbox::new()?;
        let path = folder.path();
        let listener = UnixListener::bind(&path)?;
        fs::set_permissions(path, fs::Permissions::from_mode(0o600))?;
        listener.set_nonblocking(true)?;
        Ok(Self {
            endpoint: Endpoint::Waiting(listener, folder),
            input: Vec::new(),
            output: Vec::new(),
        })
    }

    pub fn path(&self) -> Option<String> {
        match &self.endpoint {
            Endpoint::Waiting(_, dir) => dir.path().to_str().map(String::from),
            Endpoint::Connected(_) => None,
        }
    }

    pub fn fd(&self) -> RawFd {
        match &self.endpoint {
            Endpoint::Waiting(socket, _) => socket.as_raw_fd(),
            Endpoint::Connected(socket) => socket.as_raw_fd(),
        }
    }

    pub fn buffered(&self) -> bool {
        self.input.contains(&b'\n')
    }

    pub fn wants_write(&self) -> bool {
        !self.output.is_empty()
    }

    pub fn send(&mut self, response: &Value) -> io::Result<()> {
        let message = serde_json::to_vec(response)?;
        if self.output.len() + message.len() + 1 > MAX_OUT {
            return Err(bad("The local client is not reading responses"));
        }
        self.output.extend(message);
        self.output.push(b'\n');
        Ok(())
    }

    pub fn flush(&mut self) -> io::Result<()> {
        if let Endpoint::Connected(stream) = &mut self.endpoint
            && !self.output.is_empty()
        {
            match stream.write(&self.output) {
                Ok(0) => return Err(bad("The local client disconnected")),
                Ok(n) => drop(self.output.drain(..n)),
                Err(error) if error.kind() == ErrorKind::WouldBlock => {}
                Err(error) => return Err(error),
            }
        }
        Ok(())
    }

    /// Bound both bytes and work on one trip through the native event loop.
    pub fn receive(&mut self) -> io::Result<Vec<Vec<u8>>> {
        if let Endpoint::Waiting(listener, _) = &self.endpoint {
            let client = match listener.accept() {
                Ok((client, _)) => client,
                Err(e) if e.kind() == ErrorKind::WouldBlock => return Ok(Vec::new()),
                Err(e) => return Err(e),
            };
            if !same_user(&client) {
                return Err(bad("Only a local client from this user account may connect"));
            }
            client.set_nonblocking(true)?;
            // Dropping the listener unlinks the path immediately, before any
            // messages are parsed. A reconnect always needs another invitation.
            self.endpoint = Endpoint::Connected(client);
        }
        if !self.buffered()
            && let Endpoint::Connected(client) = &mut self.endpoint
        {
            let mut chunk = [0; BLOCK];
            match client.read(&mut chunk) {
                Ok(0) => return Err(bad("The local client disconnected")),
                Ok(n) => self.input.extend_from_slice(&chunk[..n]),
                Err(e) if e.kind() == ErrorKind::WouldBlock => {}
                Err(e) => return Err(e),
            }
        }
        let mut lines = Vec::new();
        let mut offset = 0;
        for _ in 0..8 {
            let remaining = &self.input[offset..];
            let newline = remaining.iter().position(|b| *b == b'\n');
            if newline.unwrap_or(remaining.len()) > MAX_LINE {
                return Err(bad("The local request is too large"));
            }
            let Some(length) = newline else { break };
            if length > 0 {
                lines.push(remaining[..length].to_vec());
            }
            offset += length + 1;
        }
        self.input.drain(..offset);
        Ok(lines)
    }
}
