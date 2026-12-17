/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use crate::notes;
use std::fs;

struct Scratch(Store);
impl Scratch {
    fn new() -> Self {
        let path = std::env::temp_dir().join(format!("epoch-paper-{}", uuid::Uuid::new_v4().simple()));
        fs::create_dir(&path).unwrap();
        Self(Store::new(path))
    }
}
impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(self.0.root());
    }
}

#[test]
fn web_print_omits_urls_and_checks_credentials_capture_and_privacy() {
    let source = "https://example.test/shore?q=not-in-pdf";
    let p = json!({"url":source,"title":"Field guide","private":false,"capture":
        json!({"url":source,"blocks":[[1,"title",".. /Headland: notes"],[1,"text","Atlantic pools"]],"partial":true,"sensitive":false}).to_string()});
    let library = Mutex::new(reading::Library::default());
    let call = |p: Value| prepare(None, &library, "page", &p.to_string());
    let result = call(p.clone()).unwrap();
    assert_eq!(result["filename"], "_Headland_ notes.pdf");
    assert_eq!(result["source"], "example.test");
    assert_eq!(result["partial"], true);
    assert!(!result.to_string().contains("not-in-pdf"));
    for (field, value) in [
        ("private", json!(true)),
        ("url", json!("https://example.test/other")),
        ("url", json!("https://a:b@example.test/")),
        ("url", json!("https://example.test/?token=key")),
        (
            "capture",
            json!(json!({"url":source,"sensitive":true,"blocks":[]}).to_string()),
        ),
    ] {
        let mut bad = p.clone();
        bad[field] = value;
        assert!(call(bad).is_err());
    }
    let marks = article(
        json!({"title":"Study","blocks":[{"kind":"text","text":"🌿 salt marsh"}],"marks":[
        {"block":0,"start":3,"quote":"salt"},{"block":0,"start":2,"quote":"salt"},{"block":null,"quote":"secret"}]}),
    );
    assert_eq!(marks["blocks"][0]["marks"], json!([[3, 4]]));
    assert!(!marks.to_string().contains("secret"));
    let list = article(json!({"blocks":[{"kind":"list","text":"🌿 salt marsh"}],
        "marks":[{"block":0,"start":3,"quote":"salt"}]}));
    assert_eq!(list["blocks"][0]["text"], "•  🌿 salt marsh");
    assert_eq!(list["blocks"][0]["marks"], json!([[6, 4]]));
}

#[test]
fn note_export_preserves_local_images_and_never_resolves_external_resources() {
    let temp = Scratch::new();
    let store = &temp.0;
    let png = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4n2DwHwAGgAKP2S4NdgAAAABJRU5ErkJggg==";
    let image = notes::store_image(store, &STANDARD.decode(png).unwrap()).unwrap();
    let legacy_image = image.replacen("epoch-asset:", "dot-asset:", 1);
    let markdown = format!(
        "# Shore\n🐚 **Tide**\n- [x] Salt\n> A quote\n![Sea]({image})\n![Legacy]({legacy_image})\n![Map](https://example.test/location)\n![Private](file:///Users/private.txt)\n\x60\x60\x60\n<b>literal</b>\n\x60\x60\x60"
    );
    let doc = notes::call(store, "create", &json!({"title":"Dry land","markdown":markdown})).unwrap()["doc"].clone();
    let library = Mutex::new(reading::Library::default());
    let plan = prepare(
        Some(store),
        &library,
        "note",
        &json!({"private":false,"id":doc["id"]}).to_string(),
    )
    .unwrap();
    assert_eq!(plan["blocks"][0]["kind"], "heading");
    assert_eq!(plan["blocks"][1]["runs"], json!([[3, 4, "**"]]));
    assert_eq!(plan["blocks"][2]["text"], "☑ Salt");
    assert_eq!(plan["blocks"][4]["kind"], "image");
    assert_eq!(plan["blocks"][5]["kind"], "image");
    assert_eq!(plan["blocks"][8]["text"], "<b>literal</b>");
    assert_eq!(plan["omitted"], 2);
    assert!(!plan.to_string().contains("example.test"));
    assert!(!plan.to_string().contains("private.txt"));
    assert!(prepare(Some(store), &library, "note", &json!({"id":doc["id"]}).to_string()).is_err());
}

#[test]
fn atomic_pdf_write_checks_file_type_destination_and_symlinks() {
    let temp = Scratch::new();
    let path = temp.0.root().join("notes.PDF");
    let dest = path.to_str().unwrap();
    let bytes = b"%PDF-1.6\nbody\n%%EOF\n";
    assert!(save(dest, b"%PDF-truncated").is_err());
    assert!(save("file.pdf", bytes).is_err());
    assert!(save(&format!("{dest}.txt"), bytes).is_err());
    save(dest, bytes).unwrap();
    assert_eq!(fs::read(&path).unwrap(), bytes);
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        assert_eq!(fs::metadata(&path).unwrap().permissions().mode() & 0o777, 0o600);
        let link = temp.0.root().join("link.pdf");
        std::os::unix::fs::symlink(&path, &link).unwrap();
        assert!(save(link.to_str().unwrap(), b"%PDF-x\nnew\n%%EOF\n").is_err());
        assert_eq!(fs::read(&path).unwrap(), bytes);
    }
}
