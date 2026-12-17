/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Per-platform capabilities. Holding OS and keyring policy here lets Mac unit
//! tests cover what Linux offers (both with and without a desktop keyring).

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Os {
    MacOS,
    Linux,
    Other,
}

impl Os {
    pub const fn current() -> Self {
        if cfg!(target_os = "macos") {
            Self::MacOS
        } else if cfg!(target_os = "linux") {
            Self::Linux
        } else {
            Self::Other
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Platform {
    pub os: Os,
    pub secret_store: bool,
}

impl Default for Platform {
    fn default() -> Self {
        Self::current()
    }
}

impl Platform {
    pub const fn current() -> Self {
        let os = Os::current();
        Self {
            os,
            secret_store: matches!(os, Os::MacOS | Os::Linux),
        }
    }

    pub const fn macos() -> Self {
        Self {
            os: Os::MacOS,
            secret_store: true,
        }
    }

    pub const fn linux(secret_store: bool) -> Self {
        Self {
            os: Os::Linux,
            secret_store,
        }
    }

    pub const fn is_macos(self) -> bool {
        matches!(self.os, Os::MacOS)
    }

    pub const fn shortcut_modifier(self) -> &'static str {
        if self.is_macos() { "Cmd" } else { "Ctrl" }
    }

    pub const fn voice_dictation(self) -> bool {
        self.is_macos()
    }

    pub const fn voice_chat(self) -> bool {
        self.is_macos()
    }

    pub const fn speech(self) -> bool {
        self.is_macos()
    }

    pub const fn text_lens(self) -> bool {
        self.is_macos()
    }

    pub const fn electron_link(self) -> bool {
        self.is_macos()
    }

    pub const fn sparkle_updates(self) -> bool {
        self.is_macos()
    }

    pub const fn device_auth_for_password_reveal(self) -> bool {
        self.is_macos()
    }

    pub const fn local_agents(self) -> bool {
        matches!(self.os, Os::MacOS | Os::Linux)
    }

    pub const fn passwords(self) -> bool {
        self.secret_store
    }

    pub const fn chat_memories(self) -> bool {
        self.secret_store
    }

    pub const fn chat_cloud_providers(self) -> bool {
        self.secret_store
    }

    pub const fn recall_archive(self) -> bool {
        self.secret_store
    }

    pub const fn secret_store_label(self) -> &'static str {
        if self.is_macos() { "Keychain" } else { "keyring" }
    }

    pub const fn secret_store_name(self) -> &'static str {
        if self.is_macos() { "macOS Keychain" } else { "system keyring" }
    }

    pub const fn device_label(self) -> &'static str {
        if self.is_macos() { "this Mac" } else { "this computer" }
    }

    pub fn command_visible(self, url: &str) -> bool {
        match url {
            "about:epoch?action=dictate" => self.voice_dictation(),
            "about:reading-list?action=speak" | "about:reading-list?action=listen" => self.speech(),
            "about:epoch?action=ocr" => self.text_lens(),
            "about:epoch?action=electron" => self.electron_link(),
            "about:epoch?action=agents" => self.local_agents(),
            "about:passwords" => self.passwords(),
            "about:epoch?action=fill" => self.passwords() || self.electron_link(),
            "about:chat?view=memory" => self.chat_memories(),
            _ => true,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{bar, chat, companion, storage::Store};
    use serde_json::{Value, json};
    use uuid::Uuid;

    struct TempDir(std::path::PathBuf);
    impl TempDir {
        fn new(label: &str) -> Self {
            let path = std::env::temp_dir().join(format!("epoch-platform-{label}-{}", Uuid::new_v4()));
            std::fs::create_dir_all(&path).unwrap();
            Self(path)
        }
    }
    impl Drop for TempDir {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(&self.0);
        }
    }

    #[test]
    fn linux_hides_mac_only_commands_and_keyring_dependent_commands_when_locked_down() {
        let mac = Platform::macos();
        let linux_with_keyring = Platform::linux(true);
        let linux_no_keyring = Platform::linux(false);

        for cmd in ["/dictate", "/read aloud", "/listen", "/ocr", "/text lens", "/electron"] {
            assert!(bar::resolve_for(mac, cmd, &[], false).is_some(), "{cmd} visible on mac");
            assert!(bar::resolve_for(linux_with_keyring, cmd, &[], false).is_none(), "{cmd} hidden on linux");
            assert!(bar::resolve_for(linux_no_keyring, cmd, &[], false).is_none(), "{cmd} hidden on linux without keyring");
        }

        for cmd in ["/agents", "/mcp"] {
            assert!(bar::resolve_for(mac, cmd, &[], false).is_some(), "{cmd} visible on mac");
            assert!(bar::resolve_for(linux_with_keyring, cmd, &[], false).is_some(), "{cmd} visible on linux");
            assert!(bar::resolve_for(linux_no_keyring, cmd, &[], false).is_some(), "{cmd} visible on linux");
        }

        for cmd in ["/passwords", "/fill", "/login", "/memory"] {
            assert!(bar::resolve_for(mac, cmd, &[], false).is_some(), "{cmd} visible on mac");
            assert!(bar::resolve_for(linux_with_keyring, cmd, &[], false).is_some(), "{cmd} visible with keyring");
            assert!(bar::resolve_for(linux_no_keyring, cmd, &[], false).is_none(), "{cmd} hidden without keyring");
        }

        // Suggestions keep matching behaviour and exclude hidden items.
        assert!(bar::suggestions_for(linux_with_keyring, "/ocr", false, true, 8).is_none());
        assert!(bar::suggestions_for(linux_no_keyring, "/passwords", false, true, 8).is_none());
        assert_eq!(bar::suggestions_for(linux_with_keyring, "/passwords", false, true, 8).unwrap()[0]["command"], "/passwords");
        assert_eq!(bar::suggestions_for(linux_with_keyring, "/agents", false, true, 8).unwrap()[0]["command"], "/agents");

        // Field guide reports Ctrl on Linux and excludes hidden commands.
        let guide_linux: Value = serde_json::from_str(&bar::tools::guide::answer_for(linux_no_keyring, r#"{"private":false,"query":""}"#).unwrap()).unwrap();
        assert_eq!(guide_linux["modifier"], "Ctrl");
        let cmds: Vec<_> = guide_linux["rows"].as_array().unwrap().iter().filter_map(|r| r["command"].as_str()).collect();
        assert!(!cmds.contains(&"/ocr") && !cmds.contains(&"/dictate") && !cmds.contains(&"/electron") && !cmds.contains(&"/passwords") && !cmds.contains(&"/memory"));
        assert!(cmds.contains(&"/agents") && cmds.contains(&"/pdf"));
        let tools_row = guide_linux["rows"].as_array().unwrap().iter().find(|r| r["command"] == "/tools").unwrap();
        assert_eq!(tools_row["shortcut"], "Ctrl+K");
    }

    #[test]
    fn linux_tool_palette_hides_mac_only_and_keyring_tools_when_unavailable() {
        let dir = TempDir::new("tools");
        let store = Store::new(dir.0.clone());
        let mut tools = bar::tools::Tools::default();
        let req = json!({"page":true,"private":false,"muted":false,"pinned":false,"paired":false,"tabs":2}).to_string();

        let with_keyring = tools.answer_for(Platform::linux(true), &store, true, "list", &req);
        let names_with: Vec<_> = with_keyring["items"].as_array().unwrap().iter().filter_map(|r| r["name"].as_str()).collect();
        assert!(!names_with.contains(&"/ocr") && !names_with.contains(&"/dictate") && !names_with.contains(&"/read aloud") && !names_with.contains(&"/listen") && !names_with.contains(&"/electron"));
        assert!(names_with.contains(&"/passwords") && names_with.contains(&"/memory") && names_with.contains(&"/agents"));

        let without_keyring = tools.answer_for(Platform::linux(false), &store, true, "list", &req);
        let names_without: Vec<_> = without_keyring["items"].as_array().unwrap().iter().filter_map(|r| r["name"].as_str()).collect();
        assert!(!names_without.contains(&"/passwords") && !names_without.contains(&"/fill") && !names_without.contains(&"/memory"));
        assert!(names_without.contains(&"/pdf") && names_without.contains(&"/agents"));
    }

    #[test]
    fn linux_chat_capabilities_reflect_keyring_and_disable_voice() {
        let dir = TempDir::new("chat");
        let store = Store::new(dir.0.clone());
        let locks = std::collections::HashMap::new();
        let mut restyle = crate::restyle::RestyleStore::default();
        let mut chat = chat::Chat::default();

        chat.call_with_platform(Platform::linux(true), &store, "enable", &json!({"enabled":true}), &locks, &mut restyle).unwrap();

        let with_keyring = chat.call_with_platform(Platform::linux(true), &store, "state", &Value::Null, &locks, &mut restyle).unwrap();
        assert_eq!(with_keyring["voiceAvailable"], false);
        assert_eq!(with_keyring["speechAvailable"], false);
        assert_eq!(with_keyring["memoriesAvailable"], true);
        assert_eq!(with_keyring["secretStoreAvailable"], true);
        assert_eq!(with_keyring["deviceLabel"], "this computer");
        assert_eq!(with_keyring["secretStoreLabel"], "keyring");
        assert_eq!(with_keyring["secretStoreName"], "system keyring");
        assert!(with_keyring["providers"].as_array().unwrap().len() > 1);
        assert!(chat.call_with_platform(Platform::linux(true), &store, "slot", &json!({"provider":"openai"}), &locks, &mut restyle).is_ok());
        assert!(chat.call_with_platform(Platform::linux(true), &store, "memorySlot", &json!({"owner":1}), &locks, &mut restyle).is_ok());

        let without_keyring = chat.call_with_platform(Platform::linux(false), &store, "state", &Value::Null, &locks, &mut restyle).unwrap();
        assert_eq!(without_keyring["memoriesAvailable"], false);
        assert_eq!(without_keyring["secretStoreAvailable"], false);
        let providers = without_keyring["providers"].as_array().unwrap();
        assert_eq!(providers.len(), 1);
        assert_eq!(providers[0]["id"], "ollama");
        assert!(chat.call_with_platform(Platform::linux(false), &store, "slot", &json!({"provider":"openai"}), &locks, &mut restyle).is_err());
        assert!(chat.call_with_platform(Platform::linux(false), &store, "slot", &json!({"provider":"ollama"}), &locks, &mut restyle).is_ok());
        assert!(chat.call_with_platform(Platform::linux(false), &store, "memorySlot", &json!({"owner":1}), &locks, &mut restyle).is_err());
    }

    #[test]
    fn epoch_browser_link_is_unavailable_on_linux() {
        let dir = TempDir::new("companion");
        let mut store = crate::settings::Store::open(&dir.0);
        let mut session = companion::Session::default();

        let mac = session.status_for(Platform::macos(), &store, true);
        assert_eq!(mac["available"], true);

        let linux = session.status_for(Platform::linux(true), &store, true);
        assert_eq!(linux["available"], false);
        assert_eq!(linux["found"], false);
        assert!(session.set_for(Platform::linux(true), &mut store, true, None, true).is_err());
        assert!(session.unlock_for(Platform::linux(true), &store, None, true).is_err());
        assert!(session.logins_for(Platform::linux(true), &store, "https://example.test/", true).is_err());
        assert!(session.fill_for(Platform::linux(true), &store, "00112233445566aa", "https://example.test/", true).is_err());
    }
}
