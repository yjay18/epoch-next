/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::fs;
use std::path::PathBuf;

struct Fixture(PathBuf);

impl Fixture {
    fn new() -> Self {
        Self(std::env::temp_dir().join(format!("epoch-profiles-{}", Uuid::new_v4())))
    }
    fn root(&self) -> PathBuf {
        self.0.join("EpochNext")
    }
    fn scope(&self, id: &str) -> Scope {
        let path = self.root().join("Profiles").join(id);
        fs::create_dir_all(&path).unwrap();
        Scope::bind(&Store::new(path), &json!({"identifier":id,"primary":"default"})).unwrap()
    }
    fn launch(&self) -> Value {
        startup(&json!({"root":self.root(),"primary":"default"})).unwrap()
    }
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.0);
    }
}

fn create(owner: &Scope, name: &str) -> Value {
    let list = owner.call("list", &json!({})).unwrap();
    owner
        .call(
            "create",
            &json!({"revision":list["revision"],"name":name,"color":COLORS[2]}),
        )
        .unwrap()
}

#[test]
fn fresh_profiles_separate_custom_paths_and_external_names() {
    let f = Fixture::new();
    let owner = f.scope("default");
    assert_eq!(f.launch(), Value::Null);
    let list = owner.call("list", &json!({})).unwrap();
    assert_eq!(list["items"][0]["name"], "Personal");
    assert!(!f.root().join(FILENAME).exists());
    for id in [
        "temporary",
        "custom",
        "default2",
        "developer",
        "p-abc",
        "../default",
        "",
    ] {
        let root = Store::new(f.root().join("Profiles").join(id));
        assert!(Scope::bind(&root, &json!({"identifier":id,"primary":"default"})).is_err());
    }
    for path in [
        "profile/data",
        "Data/Profiles/default",
        "EpochNext/profile/default",
        "EpochNext/Profiles/default2",
    ] {
        assert!(
            Scope::bind(
                &Store::new(f.0.join(path)),
                &json!({"identifier":"default","primary":"default"})
            )
            .is_err()
        );
    }
    let list = create(&owner, "North Shore");
    let id = list["created"].as_str().unwrap();
    assert!(generated(id));
    assert!(!id.contains("north"));
    assert_eq!(list["items"][1]["initials"], "NS");
    assert_eq!(
        owner.call("manage", &json!({"input":"/profile NORTH shore"})).unwrap()["open"],
        id
    );
    assert_eq!(
        owner.call("manage", &json!({"input":"/profiles new 私の旅"})).unwrap()["draft"],
        "私の旅"
    );
    assert!(
        owner
            .call("manage", &json!({"input":"/profiles new --profile testing"}))
            .unwrap()["open"]
            .is_null()
    );
    assert!(!list.to_string().contains(f.root().to_str().unwrap()));
    assert!(!f.root().join("Profiles").join(id).exists());
}

#[test]
fn another_instance_sees_edits_stale_writes_fail_and_a_busy_file_never_blocks() {
    let f = Fixture::new();
    let owner = f.scope("default");
    let first = create(&owner, "Work");
    let id = first["created"].as_str().unwrap();
    let work = f.scope(id);
    let params = json!({"id":id,"revision":first["revision"],"name":"Séjour","color":COLORS[4]});
    let lock = work.lock().unwrap();
    assert!(owner.call("save", &params).is_err());
    drop(lock);
    let saved = work.call("save", &params).unwrap();
    assert!(owner.call("save", &params).is_err());
    assert!(owner.call("open", &params).is_err());
    let updated = owner.call("list", &json!({})).unwrap();
    assert_eq!(updated["revision"], saved["revision"]);
    assert_eq!(updated["items"][1]["current"], false);
    assert_eq!(saved["items"][1]["current"], true);
    for key in ["name", "color", "id", "initials"] {
        assert_eq!(updated["items"][1][key], saved["items"][1][key]);
    }
    assert_eq!(saved["items"][1]["id"], id);
    for name in ["sÉjour", "personal", "", "\u{202e}name", "hi\nthere", &"a".repeat(33)] {
        assert!(
            work.call(
                "create",
                &json!({"name":name,"color":COLORS[1],"revision":saved["revision"]})
            )
            .is_err()
        );
    }
    assert!(
        owner
            .call(
                "save",
                &json!({"id":id,"revision":saved["revision"],"name":"New","color":"red"})
            )
            .is_err()
    );
    assert!(
        owner
            .call("open", &json!({"id":"../x","revision":saved["revision"]}))
            .is_err()
    );
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        assert_eq!(
            f.root().join(FILENAME).metadata().unwrap().permissions().mode() & 0o777,
            0o600
        );
    }
}

#[test]
fn opt_in_recent_startup_hidden_profiles_keep_their_contents() {
    let f = Fixture::new();
    let owner = f.scope("default");
    let first = create(&owner, "School");
    let id = first["created"].as_str().unwrap();
    let school = f.scope(id);
    let marker = f.root().join("Profiles").join(id).join("owner-document");
    fs::write(&marker, b"own data").unwrap();
    school.call("activated", &Value::Null).unwrap();
    assert!(f.launch().is_null());
    let pref = owner
        .call("prefer", &json!({"id":id,"revision":first["revision"]}))
        .unwrap();
    owner.call("activated", &Value::Null).unwrap();
    assert_eq!(f.launch(), id);
    let recent = owner
        .call("prefer", &json!({"id":LAST,"revision":pref["revision"]}))
        .unwrap();
    assert!(f.launch().is_null());
    school.call("activated", &Value::Null).unwrap();
    assert_eq!(f.launch(), id);
    let action = json!({"id":id,"revision":recent["revision"]});
    assert!(school.call("hide", &action).is_err());
    assert!(
        school
            .call("hide", &json!({"id":"default","revision":recent["revision"]}))
            .is_err()
    );
    let hidden = owner.call("hide", &action).unwrap();
    assert!(f.launch().is_null());
    school.call("activated", &Value::Null).unwrap();
    assert!(f.launch().is_null());
    let action = json!({"id":id,"revision":hidden["revision"]});
    assert!(owner.call("open", &action).is_err());
    owner.call("restore", &action).unwrap();
    assert_eq!(fs::read(marker).unwrap(), b"own data");
    assert_eq!(
        owner.call("manage", &json!({"input":"/profile School"})).unwrap()["open"],
        id
    );
}

#[test]
fn damaged_or_untrusted_registry_never_becomes_a_launch_or_a_replacement() {
    let f = Fixture::new();
    let owner = f.scope("default");
    let list = create(&owner, "Reading");
    let file = f.root().join(FILENAME);
    let valid: Value = serde_json::from_slice(&fs::read(&file).unwrap()).unwrap();
    let params = json!({"root":f.root(),"primary":"default"});
    for evil in ["--private", "other", "../../guest", "p-12345", "temporary", "p-bb\u{0}"] {
        let mut bad = valid.clone();
        bad["items"][1]["id"] = json!(evil);
        bad["startup"] = json!(evil);
        let bytes = serde_json::to_vec(&bad).unwrap();
        fs::write(&file, &bytes).unwrap();
        assert!(startup(&params).is_err());
        assert!(
            owner
                .call(
                    "create",
                    &json!({"revision":list["revision"],"name":"Work","color":COLORS[1]})
                )
                .is_err()
        );
        assert_eq!(fs::read(&file).unwrap(), bytes);
    }
    for bytes in [vec![b' '; MAX_SIZE + 1], b"{invalid".to_vec()] {
        fs::write(&file, &bytes).unwrap();
        assert!(owner.call("list", &Value::Null).is_err());
        assert_eq!(fs::read(&file).unwrap(), bytes);
    }
}

#[cfg(unix)]
#[test]
fn linked_profiles_registry_and_lock_are_refused() {
    use std::os::unix::fs::symlink;
    let f = Fixture::new();
    let owner = f.scope("default");
    let list = create(&owner, "Library");
    let id = list["created"].as_str().unwrap();
    let args = json!({"revision":list["revision"],"id":id});
    owner.call("prefer", &args).unwrap();
    symlink(f.root().join("Profiles/default"), f.root().join("Profiles").join(id)).unwrap();
    assert!(startup(&json!({"root":f.root(),"primary":"default"})).is_err());
    assert!(owner.call("manage", &json!({"input":"/profile Library"})).is_err());
    let path = f.root().join(FILENAME);
    let bytes = fs::read(&path).unwrap();
    let lock = f.root().join(".epoch-profiles.lock");
    fs::remove_file(&lock).unwrap();
    symlink(&path, lock).unwrap();
    assert!(owner.lock().is_err());
    let outside = f.0.join("other");
    fs::rename(&path, &outside).unwrap();
    symlink(&outside, &path).unwrap();
    assert!(owner.call("list", &Value::Null).is_err());
    assert_eq!(fs::read(&outside).unwrap(), bytes);
}

#[test]
fn command_arguments_stay_out_of_addresses_and_private_suggestions() {
    use crate::bar::{resolve, suggestions};
    for command in [
        "/profile new North Lane",
        "/profiles North Lane",
        "/PROFILE new foo.bar/xyz",
        "/profile new !g store",
    ] {
        assert_eq!(resolve(command, &[], true).unwrap().url, "about:epoch?action=profiles");
        let choices = suggestions(command, false, false, 8).unwrap();
        assert_eq!(choices[0]["draft"], true);
        assert_eq!(choices[0]["command"], "/profiles");
        assert!(!choices.to_string().contains("North Lane"));
        assert_eq!(suggestions(command, true, true, 8), Some(json!([])));
    }
    let long = format!("/profile {}", "!".repeat(80000));
    assert_eq!(resolve(&long, &[], true).unwrap().url, "about:epoch?action=profiles");
    assert_eq!(suggestions(&long, false, true, 8), Some(json!([])));
    assert!(resolve("/profile/dir", &[], true).is_none());
    let f = Fixture::new();
    let owner = f.scope("default");
    let store = Store::new(f.root().join("Profiles/default"));
    let mut profiles = Profiles::default();
    let payload = r#"{"primary":"default"}"#;
    assert_eq!(profiles.answer(Some(&store), "focus", payload), false);
    assert_eq!(profiles.answer(Some(&store), "list", "{}")["ok"], false);
    create(&owner, "School");
    assert_eq!(profiles.answer(Some(&store), "focus", payload), true);
    assert_eq!(
        profiles.answer(Some(&store), "bind", r#"{"primary":"default","identifier":"default"}"#)["ok"],
        true
    );
    assert_eq!(
        profiles.answer(Some(&store), "list", "{}")["items"][1]["name"],
        "School"
    );
    assert_eq!(
        profiles.answer(Some(&store), "bind", r#"{"primary":"default","identifier":"custom"}"#)["ok"],
        false
    );
    assert_eq!(profiles.answer(Some(&store), "list", "{}")["ok"], false);
}

#[cfg(unix)]
#[test]
fn each_platform_root_resists_redirecting_an_identity() {
    use std::os::unix::fs::symlink;
    let f = Fixture::new();
    let owner = f.scope("default");
    let list = create(&owner, "Reading");
    let id = list["created"].as_str().unwrap();
    let roots: Vec<PathBuf> = (0..4).map(|i| f.0.join(format!("base-{i}/EpochNext"))).collect();
    let args = json!({"id":id,"primary":"default","roots":roots});
    assert_eq!(paths(&args).unwrap(), true);
    for root in &roots {
        fs::create_dir_all(root.join("Profiles")).unwrap();
        let link = root.join("Profiles").join(id);
        symlink(f.root().join("Profiles/default"), &link).unwrap();
        assert!(paths(&args).is_err());
        fs::remove_file(link).unwrap();
        assert_eq!(paths(&args).unwrap(), true);
    }
}

#[test]
fn loads_legacy_dot_profiles_catalog_and_writes_epoch_profiles() {
    let f = Fixture::new();
    let owner = f.scope("default");
    create(&owner, "Studio");
    fs::rename(f.root().join(FILENAME), f.root().join(LEGACY_FILENAME)).unwrap();

    let list = owner.call("list", &json!({})).unwrap();
    assert_eq!(list["items"][1]["name"], "Studio");
    assert!(!f.root().join(FILENAME).exists());

    create(&owner, "Journal");
    assert!(f.root().join(FILENAME).is_file());
    let reloaded = owner.call("list", &json!({})).unwrap();
    assert_eq!(reloaded["items"].as_array().unwrap().len(), 3);
}
