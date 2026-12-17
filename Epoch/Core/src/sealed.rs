/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Authenticated local records. The origin of a key, profile slot and
//! object identity all matter even if a file is moved or renamed.

use chacha20poly1305::{
    KeyInit, XChaCha20Poly1305, XNonce,
    aead::{Aead, Payload},
};
use std::io;
use zeroize::Zeroizing;

pub(crate) type Secret = Zeroizing<[u8; 32]>;

#[derive(Clone, Copy)]
pub(crate) enum Purpose {
    Recall,
    Memories,
    Passwords,
}

impl Purpose {
    fn aad(self, slot: &str, id: &str) -> String {
        let surface = match self {
            Self::Recall => "recall",
            Self::Memories => "memories",
            Self::Passwords => "passwords",
        };
        // This is authenticated file-format data. Changing it would invalidate existing records.
        format!("dot-next:{surface}:v1:{slot}:{id}")
    }
}

pub fn seal(purpose: Purpose, key: &Secret, slot: &str, id: &str, plain: &[u8]) -> io::Result<Vec<u8>> {
    let cipher = XChaCha20Poly1305::new((&**key).into());
    let mut nonce = [0u8; 24];
    getrandom::fill(&mut nonce).map_err(|_| io::Error::other("Epoch Next could not create a nonce"))?;
    let aad = purpose.aad(slot, id);
    let payload = Payload {
        msg: plain,
        aad: aad.as_bytes(),
    };
    let data = cipher
        .encrypt(XNonce::from_slice(&nonce), payload)
        .map_err(|_| io::Error::other("Epoch Next could not seal a file"))?;
    let mut out = Vec::with_capacity(nonce.len() + data.len());
    out.extend_from_slice(&nonce);
    out.extend_from_slice(&data);
    Ok(out)
}

pub fn unseal(purpose: Purpose, key: &Secret, slot: &str, id: &str, bytes: &[u8]) -> io::Result<Zeroizing<Vec<u8>>> {
    let rejected = || io::Error::other("Epoch Next could not verify this data. No records have been replaced");
    if bytes.len() < 40 {
        return Err(rejected());
    }
    let cipher = XChaCha20Poly1305::new((&**key).into());
    let (nonce, body) = bytes.split_at(24);
    let aad = purpose.aad(slot, id);
    cipher
        .decrypt(
            XNonce::from_slice(nonce),
            Payload {
                msg: body,
                aad: aad.as_bytes(),
            },
        )
        .map(Zeroizing::new)
        .map_err(|_| rejected())
}
