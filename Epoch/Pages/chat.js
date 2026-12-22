/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const make = (tag, text, cls) => {
        const node = document.createElement(tag);
        if (text != null) node.textContent = text;
        if (cls) node.className = cls;
        return node;
    };
    function icon(name, cls = "") {
        const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
        const use = document.createElementNS(svg.namespaceURI, "use");
        use.setAttribute("href", "#i-" + name);
        svg.setAttribute("class", cls);
        svg.append(use);
        return svg;
    }
    function iconButton(name, label, action) {
        const button = make("button", "", "icon");
        button.title = label;
        button.setAttribute("aria-label", label);
        button.append(icon(name));
        button.onclick = action;
        return button;
    }
    const bridge = epoch.scoped("chat");
    const query = new URLSearchParams(location.search);
    const narrow = matchMedia("(max-width: 820px)");
    const dollars = n => n == null ? "" : String(n / 1000000);
    const money = n => n == null ? "—" : "$" + (n / 1000000).toFixed(n && n < 10000 ? 5 : 2);
    const number = n => n.toLocaleString();
    const OTHER = "*other*";
    let state, current, attachment, confirmed = false, busy = "", pending, streamNode;
    let summaries = [], generation = 0, listVersion = 0, attachmentVersion = 0;
    let listening = false, speaking = false, voiceDraftBefore = "";
    const modelLists = new Map(), imageModelLists = new Map(), suggestedModels = new Map(), suggestedImageModels = new Map(), imageCache = new Map();
    let modelFetch = 0, modelTarget = "", modelProvider = "", modelReady = false, autoSaveProvider = "", menuError = "", menuFocus = "current";
    const provider = () => state.providers.find(p => p.id === state.provider);
    const target = () => ({ provider: state.provider, model: state.model });
    const selected = () => state.providers.find(p => p.id === $("provider").value);
    const canLoad = preset => !!preset && (preset.local || !!state?.choices?.[preset.id]?.has_key);
    const chosenModel = () => $("modelPicker").hidden ? "" : $("models").value === OTHER ? $("modelId").value : $("models").value;
    const chosenImageModel = () => $("imageModelPicker").hidden ? "" : $("imageModels").value === OTHER ? $("imageModelId").value : $("imageModels").value;
    function cancelModels() {
        ++modelFetch;
        if (busy !== "models") return;
        busy = modelTarget = modelProvider = "";
        modelReady = false;
        controls();
        call("stop").catch(() => {});
    }
    const nearEnd = () => $("stream").scrollHeight - $("stream").scrollTop - $("stream").clientHeight < 110;
    function scrollDown() { $("stream").scrollTop = $("stream").scrollHeight; }
    function hideRail() { document.body.classList.remove("showRail"); }
    function status(text = "", error = false) {
        const node = $("options").open ? $("optionStatus") : $("feedback");
        node.textContent = text;
        node.classList.toggle("error", error);
        if (node === $("optionStatus") && text) node.scrollIntoView({ block: "nearest" });
    }
    function failed(error) { status(error?.message || "Chat is unavailable", true); }
    const action = fn => event => Promise.resolve().then(() => fn(event)).catch(failed);
    async function call(method, data) {
        const reply = await bridge.call(method, data);
        if (!reply?.ok) throw new Error(reply?.message || "Chat is unavailable");
        return reply;
    }
    function confirmAction(title, button, callback) {
        $("confirmTitle").textContent = title;
        $("yes").textContent = button;
        $("yes").onclick = action(() => {
            $("confirm").close();
            return callback();
        });
        $("confirm").showModal();
    }
    $("no").onclick = () => $("confirm").close();

    let editor, memory, editing = "", memoryVersion = 0, memoryTimeout = 0, savingMemory = false;
    const marked = new Set();
    function clearMemories(notify = true) {
        ++memoryVersion;
        clearTimeout(memoryTimeout);
        savingMemory = false;
        if (notify && (memory || editor)) call("memoryClose", {}).catch(() => {});
        editor = memory = null;
        editing = "";
        marked.clear();
        $("memoryRows").replaceChildren();
        $("memoryText").value = "";
        $("memoryCount").textContent = $("memoryStatus").textContent = "";
        $("memoryAttached").hidden = $("memoryEditor").hidden = $("memoryActions").hidden = true;
        $("memoryLocked").hidden = $("unlockMemory").disabled = false;
        if ($("memory").open) $("memory").close();
    }
    function expireMemory() {
        clearTimeout(memoryTimeout);
        memoryTimeout = setTimeout(() => {
            clearMemories();
            status("Memories locked after ten minutes. Choose your details again.");
        }, 600000);
    }
    function openMemories() {
        if (busy === "reply" || busy === "choosing" || !state.enabled || state.memoriesAvailable === false) return;
        cancelModels();
        closeModelMenu(false);
        clearMemories();
        $("memory").showModal();
    }
    function memoryControls() {
        const draft = $("memoryText").value;
        $("memoryLength").textContent = draft.length + " / 240";
        $("saveMemory").disabled = !draft.trim();
        $("saveMemory").textContent = editing ? "Save edit" : "Save detail";
        $("cancelEdit").hidden = !editing;
        $("useMemory").disabled = !state?.model || !marked.size || !!draft.trim();
        if (editor) $("memoryTotal").textContent = editor.items.length + (editor.items.length === 1 ? " saved detail" : " saved details")
            + (marked.size ? " · " + marked.size + " selected" : "");
    }
    function editMemory(entry) {
        editing = entry?.id || "";
        $("memoryText").value = entry?.text || "";
        $("memoryStatus").textContent = "";
        memoryControls();
        if (entry) $("memoryText").focus();
    }
    function paintMemories(data) {
        editor = data;
        $("memoryLocked").hidden = true;
        $("memoryEditor").hidden = $("memoryActions").hidden = false;
        $("clearMemory").hidden = !data.items.length;
        $("memoryDestination").textContent = !state.model ? "Choose a model to attach details." :
            "Checked details go to " + provider().name + " · " + state.model + " with your next message only. Replies can quote them and are saved with the chat.";
        $("memoryRows").replaceChildren(...data.items.map(entry => {
            const row = make("div", "", "memoryRow");
            const check = make("input");
            check.type = "checkbox";
            check.checked = marked.has(entry.id);
            check.onchange = () => {
                if (check.checked) marked.add(entry.id);
                else marked.delete(entry.id);
                memoryControls();
            };
            const label = make("label");
            label.append(check, make("span", entry.text));
            const edit = iconButton("new", "Edit detail", () => editMemory(entry));
            const id = entry.id;
            const remove = iconButton("trash", "Remove detail", () => {
                confirmAction("Remove this detail?", "Remove", () => updateMemory("memoryRemove", { entry: id }));
            });
            row.append(label, edit, remove);
            return row;
        }));
        editMemory();
    }
    async function updateMemory(method, data = {}) {
        if (!$("memory").open || !state.enabled || savingMemory) return;
        savingMemory = true;
        const version = ++memoryVersion;
        $("memoryStatus").textContent = "";
        $("unlockMemory").disabled = true;
        try {
            const result = await call(method, { revision: editor?.revision, ...data });
            if (version !== memoryVersion || !$("memory").open || !state.enabled) {
                if (method === "memoryUnlock" || method === "memoryUse") call("memoryClose", {}).catch(() => {});
                return;
            }
            if (method === "memoryUse") {
                clearMemories(false);
                memory = result;
                $("memoryCount").textContent = result.count === 1 ? "1 detail · next message" : result.count + " details · next message";
                $("memoryAttached").hidden = false;
                expireMemory();
                $("question").focus();
                return;
            }
            if (method === "memoryUnlock") expireMemory();
            if (method === "memoryClear") marked.clear();
            if (data.entry) marked.delete(data.entry);
            paintMemories(result);
        } catch (error) {
            if (version === memoryVersion) $("memoryStatus").textContent = error.message;
        } finally {
            if (version === memoryVersion) savingMemory = $("unlockMemory").disabled = false;
        }
    }
    $("memories").onclick = openMemories;
    $("closeMemory").onclick = $("lockMemory").onclick = $("forgetSelection").onclick = () => clearMemories();
    $("memory").oncancel = event => { event.preventDefault(); clearMemories(); };
    $("memoryText").oninput = memoryControls;
    $("unlockMemory").onclick = () => updateMemory("memoryUnlock");
    $("saveMemory").onclick = () => updateMemory("memorySave", { text: $("memoryText").value, entry: editing });
    $("cancelEdit").onclick = () => editMemory();
    $("clearMemory").onclick = () => confirmAction("Erase all saved details?", "Erase all", () => updateMemory("memoryClear", { confirm: true }));
    $("useMemory").onclick = () => updateMemory("memoryUse", { ...target(), id: current?.id || "", ids: [...marked] });
    document.addEventListener("visibilitychange", () => {
        if (document.hidden && $("memory").open) clearMemories();
    });

    function controls() {
        const sending = busy === "reply", locked = sending || busy === "choosing";
        const draft = $("question").value.trim();
        const imageCommand = !!provider()?.images && /^\/image(?:\s|$)/i.test(draft);
        const restyleOff = /^\/restyle\s+off$/i.test(draft);
        $("stop").hidden = !sending && !speaking;
        $("stop").title = speaking && !sending ? "Stop speaking" : "Stop reply";
        $("stop").setAttribute("aria-label", $("stop").title);
        $("send").hidden = sending;
        $("send").disabled = locked || listening || !draft || (!restyleOff && (imageCommand ? !state?.imageModel : !state?.model)) || (!!attachment && !confirmed);
        $("question").readOnly = sending || listening;
        $("chooseSources").disabled = $("chooseFile").disabled = $("createImage").disabled = locked || listening || !!attachment;
        $("chooseSources").title = attachment ? "Remove the current attachment first" : "Add tabs, notes and saved articles";
        $("chooseFile").title = attachment ? "Remove the current attachment first" : "Attach file";
        $("createImage").title = attachment ? "Remove the current attachment first" : "Create image";
        $("mic").disabled = locked || !state?.voiceAvailable;
        $("mic").classList.toggle("active", listening);
        $("mic").setAttribute("aria-pressed", listening ? "true" : "false");
        $("listening").hidden = !listening;
        for (const id of ["provider", "modelId", "imageModelId", "addKey", "forgetKey", "save", "new", "model", "approve", "note", "memories", "forgetSelection"]) $(id).disabled = locked;
        $("models").disabled = locked || (busy === "models" && modelTarget === "settings") || $("modelPicker").hidden;
        $("imageModels").disabled = locked || (busy === "models" && modelTarget === "settings") || $("imageModelPicker").hidden;
        $("approve").disabled = locked || !state?.model;
        $("note").hidden = !current;
    }
    function sideList() {
        const filter = $("search").value.trim().toLowerCase();
        const results = summaries.filter(row => row.title.toLowerCase().includes(filter));
        $("history").replaceChildren(...results.map(row => {
            const item = make("div", "", row.id === current?.id ? "row current" : "row");
            const title = make("button", row.title, "title");
            title.title = row.title;
            title.onclick = action(() => openThread(row.id));
            const remove = iconButton("trash", "Delete chat", () => confirmAction("Delete this chat?", "Delete", async () => {
                await call("remove", { id: row.id });
                if (current?.id === row.id) clear();
                await list();
            }));
            remove.classList.add("delete");
            item.append(title, remove);
            return item;
        }));
        if (!results.length) $("history").append(make("p", filter ? "No matching chats" : "No saved chats"));
    }
    async function list() {
        const version = ++listVersion;
        const next = await call("list");
        if (version !== listVersion || !state.enabled) return;
        summaries = next.items;
        if (current && !busy && !summaries.some(s => s.id === current.id)) clear();
        sideList();
    }
    function question(text, source) {
        const bubble = make("div", "", "question");
        if (source) bubble.append(make("small", source));
        bubble.append(document.createTextNode(text));
        $("messages").append(bubble);
    }
    function answer(model, turn, generating = false) {
        const wrap = make("article", "", "reply");
        const name = make("div", "", "name");
        name.append(icon("star", "sun"), make("span", "Epoch Next"));
        const body = make("div", "", turn ? (turn.image ? "generated" : "md") : generating ? "streaming generating" : "streaming");
        wrap.append(name, body);
        if (turn?.image) {
            const imageName = turn.image;
            const figure = make("figure", "", "generatedFigure");
            const img = make("img", "", "generatedImage");
            img.alt = turn.question.replace(/^\/image\s*/i, "") || "Generated image";
            const cached = imageCache.get(imageName);
            if (cached) {
                img.src = cached;
            } else {
                const threadGen = generation;
                call("image", { name: imageName }).then(reply => {
                    if (threadGen !== generation || !img.isConnected) return;
                    imageCache.set(imageName, reply.url);
                    img.src = reply.url;
                }).catch(() => {
                    if (threadGen !== generation || !figure.isConnected) return;
                    figure.replaceWith(make("p", "Image no longer saved", "imageMissing"));
                });
            }
            const actions = make("div", "", "imageActions");
            const saveBtn = make("button", "");
            saveBtn.type = "button";
            saveBtn.append(icon("download"), make("span", "Save"));
            saveBtn.onclick = action(async () => {
                const res = await call("saveImage", { name: imageName });
                if (!res.cancelled) status("Image saved");
            });
            const copyBtn = make("button", "");
            copyBtn.type = "button";
            copyBtn.append(icon("copy"), make("span", "Copy"));
            copyBtn.onclick = action(async () => {
                await call("copyImage", { name: imageName });
                status("Image copied");
            });
            actions.append(saveBtn, copyBtn);
            figure.append(img, actions);
            body.append(figure);
            const meta = make("div", "", "meta");
            meta.append(make("span", model));
            if (turn.cost > 0) meta.append(make("span", "≈ " + money(turn.cost)));
            wrap.append(meta);
        } else if (turn) {
            // Rendering is text-only during streaming. Build the Markdown tree once at the end.
            // A restyle's Keep/Undo card below already says what happened.
            if (turn.restyleDraft) body.hidden = true;
            else {
                try {
                    body.append(EpochChatMarkdown.render(turn.answer, {
                        internalUrl: url => {
                            const doc = /^(?:epoch|dot):\/\/docs\/([a-f0-9]{16})$/.exec(url);
                            if (doc) return "about:notes?id=" + doc[1];
                            const draw = /^(?:epoch|dot):\/\/draw\/([a-f0-9]{16})(?:#([a-z0-9]{8}))?$/.exec(url);
                            if (!draw) return null;
                            const base = draw[1] === "ca11ab1e00000000" ? "about:draw" : "about:draw?id=" + draw[1];
                            return draw[2] ? base + "#" + draw[2] : base;
                        },
                    }));
                }
                catch { body.textContent = turn.answer; }
            }
            if (Array.isArray(turn.noteDrafts) && turn.noteDrafts.length) {
                const drafts = make("div", "", "noteDrafts");
                for (const d of turn.noteDrafts) {
                    const row = make("div", "", "noteDraft");
                    const titleText = d.title ? `“${d.title}”` : "note";
                    const verb = d.status === "kept"
                        ? "Kept"
                        : d.status === "undone"
                            ? "Undone"
                            : d.action === "created"
                                ? "Created"
                                : d.action === "moved"
                                    ? "Moved"
                                    : "Updated";
                    row.append(make("span", `${verb} ${titleText}`, "noteDraftLabel"));
                    if (d.status === "pending" && current?.id) {
                        const actions = make("div", "", "noteDraftActions");
                        const undoBtn = make("button", "Undo", "noteUndo");
                        undoBtn.type = "button";
                        const keepBtn = make("button", "Keep", "primary noteKeep");
                        keepBtn.type = "button";
                        const runDraft = op => action(async () => {
                            undoBtn.disabled = keepBtn.disabled = true;
                            try {
                                const res = await call(op, { conversationId: current.id, draftId: d.draftId });
                                if (res?.thread) {
                                    current = res.thread;
                                    paintThread();
                                }
                            } catch (error) {
                                undoBtn.disabled = keepBtn.disabled = false;
                                failed(error);
                            }
                        });
                        undoBtn.onclick = runDraft("undoNote");
                        keepBtn.onclick = runDraft("keepNote");
                        actions.append(undoBtn, keepBtn);
                        row.append(actions);
                    }
                    drafts.append(row);
                }
                wrap.append(drafts);
            }
            if (Array.isArray(turn.boardDrafts) && turn.boardDrafts.length) {
                const drafts = make("div", "", "noteDrafts");
                for (const d of turn.boardDrafts) {
                    const row = make("div", "", "noteDraft boardDraft");
                    const verb = d.status === "kept"
                        ? "Kept"
                        : d.status === "undone"
                            ? "Undone"
                            : d.status === "resolved"
                                ? "Updated"
                                : "Edited";
                    const label = make("span", `${verb} `, "noteDraftLabel");
                    const boardLink = make("a", d.title || "Drawing", "boardDraftLink");
                    boardLink.href = d.boardId === "ca11ab1e00000000"
                        ? "about:draw"
                        : "about:draw?id=" + encodeURIComponent(d.boardId);
                    boardLink.target = "_blank";
                    boardLink.rel = "noopener";
                    label.append(boardLink);
                    row.append(label);
                    if (d.status === "pending" && current?.id) {
                        const actions = make("div", "", "noteDraftActions");
                        const undoBtn = make("button", "Undo", "noteUndo boardUndo");
                        undoBtn.type = "button";
                        const keepBtn = make("button", "Keep", "primary noteKeep boardKeep");
                        keepBtn.type = "button";
                        const runBoardDraft = op => action(async () => {
                            undoBtn.disabled = keepBtn.disabled = true;
                            try {
                                const res = await call(op, { conversationId: current.id, draftId: d.draftId });
                                if (res?.thread) {
                                    current = res.thread;
                                    paintThread();
                                }
                            } catch (error) {
                                undoBtn.disabled = keepBtn.disabled = false;
                                failed(error);
                            }
                        });
                        undoBtn.onclick = runBoardDraft("undoBoard");
                        keepBtn.onclick = runBoardDraft("keepBoard");
                        actions.append(undoBtn, keepBtn);
                        row.append(actions);
                    }
                    drafts.append(row);
                }
                wrap.append(drafts);
            }
            if (turn.restyleDraft) {
                const d = turn.restyleDraft;
                const drafts = make("div", "", "noteDrafts");
                const row = make("div", "", "noteDraft");
                const labelText = d.status === "pending"
                    ? `Restyled ${d.host}`
                    : d.status === "kept"
                        ? `Restyled ${d.host} · Kept`
                        : d.status === "undone"
                            ? `Restyled ${d.host} · Undone`
                            : d.status === "replaced"
                                ? `Restyled ${d.host} · Replaced`
                                : `Restyled ${d.host} · Expired`;
                row.append(make("span", labelText, "noteDraftLabel"));
                if (d.status === "pending" && current?.id) {
                    const actions = make("div", "", "noteDraftActions");
                    const undoBtn = make("button", "Undo", "noteUndo");
                    undoBtn.type = "button";
                    const keepBtn = make("button", "Keep", "primary noteKeep");
                    keepBtn.type = "button";
                    const runRestyle = op => action(async () => {
                        undoBtn.disabled = keepBtn.disabled = true;
                        try {
                            const res = await call(op, { conversationId: current.id, draftId: d.draftId });
                            if (res?.thread) {
                                current = res.thread;
                                paintThread();
                            }
                        } catch (error) {
                            undoBtn.disabled = keepBtn.disabled = false;
                            failed(error);
                        }
                    });
                    undoBtn.onclick = runRestyle("undoRestyle");
                    keepBtn.onclick = runRestyle("keepRestyle");
                    actions.append(undoBtn, keepBtn);
                    row.append(actions);
                }
                drafts.append(row);
                wrap.append(drafts);
            }
            const meta = make("div", "", "meta");
            const copy = iconButton("copy", "Copy reply", action(async () => {
                await navigator.clipboard.writeText(turn.answer);
                status("Reply copied");
            }));
            meta.append(copy, make("span", model));
            if (turn.input != null && turn.output != null)
                meta.append(make("span", number(turn.input + turn.output) + " tokens"));
            if (turn.cost > 0) meta.append(make("span", "≈ " + money(turn.cost)));
            if (turn.truncated) meta.append(make("span", "Reply limit reached"));
            wrap.append(meta);
        }
        $("messages").append(wrap);
        return body;
    }
    function paintThread() {
        $("messages").replaceChildren();
        document.title = current?.title || "Chat";
        $("intro").hidden = !!current;
        for (const turn of current?.turns || []) {
            question(turn.question, turn.source);
            answer(turn.model, turn);
        }
        sideList();
        controls();
        requestAnimationFrame(scrollDown);
    }
    function setAddress() {
        try {
            // Same-document updates on about: pages can only change a fragment.
            const url = new URL(location.href);
            url.hash = current ? new URLSearchParams({ id: current.id }).toString() : "";
            history.replaceState(null, "", url);
        } catch { /* The current conversation also remains accessible in history. */ }
    }
    async function openThread(id) {
        if (busy === "reply" || busy === "choosing") return status("Stop the current request first");
        if (listening) {
            call("voiceCancel", {}).catch(() => {});
            listening = false;
            voiceDraftBefore = "";
        }
        if (speaking) {
            call("stop", {}).catch(() => {});
            speaking = false;
        }
        cancelModels();
        closeModelMenu(false);
        const seq = ++generation;
        const reply = await call("get", { id });
        if (seq !== generation || !state.enabled) return;
        clearMemories();
        if (attachment) discard();
        current = reply.thread;
        $("question").value = "";
        hideRail();
        paintThread();
        setAddress();
        status();
    }
    function clear() {
        if (listening) {
            call("voiceCancel", {}).catch(() => {});
            listening = false;
            voiceDraftBefore = "";
        }
        if (speaking) {
            call("stop", {}).catch(() => {});
            speaking = false;
        }
        cancelModels();
        closeModelMenu(false);
        ++generation;
        clearMemories();
        current = null;
        if (attachment) discard();
        $("question").value = "";
        hideRail();
        paintThread();
        setAddress();
        status();
        $("question").focus();
    }
    function applyDeviceCopy() {
        const device = state?.deviceLabel || (epoch.isMac ? "this Mac" : "this computer");
        const storeLabel = state?.secretStoreLabel || (epoch.isMac ? "Keychain" : "keyring");
        const storeName = state?.secretStoreName || (epoch.isMac ? "macOS Keychain" : "system keyring");
        if ($("offTitle").textContent === "Chat is off")
            $("offDescription").textContent = "Use Ollama on " + device + " or connect your own provider. Epoch Next asks before sharing page text.";
        $("memoryIntro").textContent = "Save details you write here, encrypted on " + device + ". Choose which ones to share each time you send a message.";
        $("unlockMemory").textContent = "Open with " + storeLabel;
        $("keyStoreHint").textContent = "Stored in " + storeName;
        $("localHint").textContent = "Ollama must be running on " + device + ". Choose an installed local model.";
    }
    function showState(next) {
        state = next;
        applyDeviceCopy();
        $("off").hidden = state.enabled;
        $("shell").hidden = !state.enabled;
        if (!state.enabled) {
            closeModelMenu(false);
            clearMemories(false);
            ++generation;
            ++listVersion;
            ++modelFetch;
            modelLists.clear();
            imageModelLists.clear();
            imageCache.clear();
            for (const dialog of document.querySelectorAll("dialog[open]")) dialog.close();
            busy = modelTarget = modelProvider = autoSaveProvider = menuError = "";
            listening = speaking = false;
            voiceDraftBefore = "";
            modelReady = false;
            attachment = current = pending = streamNode = null;
            summaries = [];
            for (const id of ["history", "messages", "preview", "feedback", "source", "models", "imageModels", "modelMenu", "provider", "permissionTitle"]) $(id).replaceChildren();
            $("question").value = $("search").value = $("modelId").value = $("imageModelId").value = "";
            $("previewMedia").hidden = true;
            $("previewImage").removeAttribute("src");
            $("modelPicker").hidden = $("customModel").hidden = $("imageModelPicker").hidden = $("customImageModel").hidden = $("createImage").hidden = $("mic").hidden = $("listening").hidden = $("speakRepliesRow").hidden = true;
            $("mic").classList.remove("active");
            $("mic").setAttribute("aria-pressed", "false");
            document.title = "Chat";
            return;
        }
        for (const p of state.providers) {
            if (!p.local && !state.choices[p.id]?.has_key) {
                modelLists.delete(p.id);
                imageModelLists.delete(p.id);
            }
        }
        $("createImage").hidden = !provider()?.images;
        $("memories").hidden = state.memoriesAvailable === false;
        if (state.memoriesAvailable === false) clearMemories(false);
        $("mic").hidden = !state.voiceAvailable;
        $("speakRepliesRow").hidden = !state.speechAvailable;
        if (!state.voiceAvailable && listening) {
            listening = false;
            voiceDraftBefore = "";
        }
        $("model").querySelector("span").textContent = state.model || "Choose model";
        $("destination").textContent = !state.model ? "No model selected" : provider().local ? "Ollama · 127.0.0.1" : provider().name;
        const device = state.deviceLabel || (epoch.isMac ? "this Mac" : "this computer");
        $("introText").textContent = !state.model ? "Pick a provider and model to get started."
            : provider().local ? "Messages go to Ollama on " + device + "." : "Messages go to " + provider().name + ".";
        $("choose").hidden = !!state.model;
        paintAttachment();
        controls();
    }
    async function sync() {
        showState(await call("state"));
        if (state.enabled) await list();
    }

    function paintAttachment() {
        $("intro").hidden = !!current || busy === "reply";
        const bundle = attachment?.kind === "sources";
        const picture = attachment?.kind === "picture";
        const local = bundle || attachment?.kind === "file" || picture;
        $("intro").classList.toggle("hasSource", !!attachment);
        $("intro").querySelector("h1").textContent = bundle ? "Ask about " + attachment.host : attachment ? "Ask about this " + attachment.kind : "Ask Epoch Next";
        $("introText").hidden = !!attachment;
        $("consent").hidden = !attachment || confirmed;
        $("attached").hidden = !attachment || !confirmed;
        $("approve").textContent = local ? "Attach once" : "Yes";
        $("decline").textContent = local ? "Cancel" : "No";
        $("preview").textContent = attachment?.text || "";
        const details = $("consent").querySelector("details");
        if (!attachment) {
            $("previewMedia").hidden = true;
            $("previewImage").removeAttribute("src");
            details.hidden = false;
            $("permissionReason").textContent = "";
            $("permissionReason").hidden = true;
            $("source").textContent = $("permissionTitle").textContent = $("permissionHint").textContent = "";
            return;
        }
        $("permissionReason").textContent = attachment.account ? "It's an account or billing page." : "";
        $("permissionReason").hidden = !attachment.account;
        if (picture) {
            details.hidden = true;
            $("previewMedia").hidden = false;
            $("previewImage").src = attachment.thumbnail || "";
            $("previewImage").alt = attachment.filename || "Attached picture";
            $("permissionTitle").textContent = "Share “" + attachment.filename + "”?";
            $("permissionHint").textContent = state.model ? "One message to " + provider().name + " · " + state.model + "." : "Choose a model first.";
            $("source").textContent = attachment.filename;
            return;
        }
        $("previewMedia").hidden = true;
        $("previewImage").removeAttribute("src");
        details.hidden = false;
        if (attachment.kind === "file") {
            $("permissionTitle").textContent = "Share the text from “" + attachment.filename + "”?";
            const pagesNote = attachment.shownPages && attachment.totalPages && attachment.shownPages < attachment.totalPages
                ? "First " + attachment.shownPages + (attachment.shownPages === 1 ? " page" : " pages") + " of " + attachment.totalPages + ". "
                : attachment.partial ? "Only the previewed excerpt will be sent. " : "";
            $("permissionHint").textContent = (state.model ? "One message to " + provider().name + " · " + state.model + ". " : "Choose a model first. ")
                + pagesNote
                + "The file name stays here. Replies may quote this text.";
            $("source").textContent = attachment.filename;
            return;
        }
        const source = bundle ? "text from " : ["comparison", "research"].includes(attachment.kind) ? "chosen excerpts from "
            : attachment.kind === "selection" ? "selection from " : attachment.kind === "drawing" ? "drawing from " : "page text from ";
        $("permissionTitle").textContent = "Share the " + source + attachment.host + "?";
        $("permissionHint").textContent = (state.model ? "For one message to " + provider().name + " · " + state.model + ". " : "Choose a model first. ")
            + (attachment.partial ? "Only the previewed excerpt will be sent." : "You can review the text before sending.");
        $("source").textContent = attachment.host;
    }
    async function chooseLocal(method) {
        if (busy === "reply" || busy === "choosing" || attachment) return;
        cancelModels();
        closeModelMenu(false);
        busy = "choosing";
        const version = ++attachmentVersion, thread = generation;
        controls();
        status();
        try {
            const result = await call(method, {});
            if (result.cancelled) return;
            if (!state.enabled || version !== attachmentVersion || thread !== generation || busy !== "choosing") {
                if (result.context) call("discard", { id: result.context.id }).catch(() => {});
                return;
            }
            attachment = result.context;
            confirmed = false;
            $("consent").querySelector("details").open = true;
            paintAttachment();
            requestAnimationFrame(scrollDown);
        } finally {
            if (busy === "choosing") busy = "";
            controls();
        }
    }
    $("chooseFile").onclick = action(() => chooseLocal("chooseFile"));
    $("chooseSources").onclick = action(() => chooseLocal("chooseSources"));
    $("createImage").onclick = () => {
        if ($("createImage").disabled) return;
        const q = $("question");
        if (!/^\/image(?:\s|$)/i.test(q.value.trimStart())) {
            q.value = q.value.trim() ? "/image " + q.value.trimStart() : "/image ";
            q.dispatchEvent(new Event("input"));
        }
        q.focus();
    };
    async function attach(first = false) {
        const version = ++attachmentVersion;
        const thread = generation;
        const hash = new URLSearchParams(location.hash.slice(1));
        const token = hash.get("context") || (first && query.get("context"));
        if (!token || attachment?.id === token) return;
        if (hash.has("context")) setAddress();
        if (busy) return status("Stop the current reply before adding a page");
        const result = await call("inspect", { id: token });
        if (!state.enabled || version !== attachmentVersion || thread !== generation || busy) return;
        if (attachment) discard();
        attachment = result.context;
        confirmed = false;
        $("consent").querySelector("details").open = false;
        const summary = hash.has("summary") || query.has("summary");
        if (attachment.draft) {
            const draft = $("question");
            draft.value = draft.value ? draft.value + "\n" + attachment.draft : attachment.draft;
            draft.dispatchEvent(new Event("input"));
        } else if (summary && !$("question").value) $("question").value = "Summarize this page and list the most important details.";
        else if (attachment.kind === "selection" && !$("question").value) $("question").value = "Explain this passage in plain language.";
        paintAttachment();
        controls();
    }
    function discard() {
        if (attachment) call("discard", { id: attachment.id }).catch(() => {});
        attachment = null;
        confirmed = false;
        $("intro").hidden = !!current;
        paintAttachment();
        controls();
    }
    $("decline").onclick = $("detach").onclick = discard;
    $("approve").onclick = action(async () => {
        const source = attachment;
        const destination = target();
        await call("approve", { id: source.id, ...destination });
        if (attachment !== source || destination.model !== state.model || destination.provider !== state.provider) return;
        confirmed = true;
        paintAttachment();
        controls();
        $("question").focus();
    });
    window.addEventListener("hashchange", action(() => attach()));

    async function submit() {
        if ($("send").disabled) return;
        cancelModels();
        closeModelMenu(false);
        const text = $("question").value.trim();
        const imageMatch = provider()?.images ? /^\/image(?:\s+([\s\S]*))?$/i.exec(text) : null;
        if (imageMatch) {
            const prompt = (imageMatch[1] || "").trim();
            if (!prompt) return status("Describe the image to create", true);
            if (attachment) return status("Remove the attachment first", true);
        }
        status();
        busy = "reply";
        pending = { text };
        controls();
        const id = current?.id || "";
        try {
            if (imageMatch) {
                const prompt = imageMatch[1].trim();
                await call("generateImage", { provider: state.provider, model: state.model, prompt, id, turns: current?.turns.length || 0 });
                clearMemories(false);
                if (busy !== "reply") return;
                if ($("messages").querySelector(".stopped")) paintThread();
                $("intro").hidden = true;
                question(text);
                streamNode = answer(state.imageModel || state.model, null, true);
            } else {
                const res = await call("send", { ...target(), question: text, id, turns: current?.turns.length || 0, context: attachment?.id || "", memory: memory?.token || "" });
                clearMemories(false);
                if (busy !== "reply") return;
                if (res?.continue === "done" && res?.thread) {
                    clearToolCards();
                    busy = "";
                    pending = streamNode = null;
                    current = res.thread;
                    paintThread();
                    setAddress();
                    controls();
                    await sync();
                    $("question").value = "";
                    $("question").style.height = "";
                    $("question").focus();
                    scrollDown();
                    return;
                }
                if ($("messages").querySelector(".stopped")) paintThread();
                $("intro").hidden = true;
                question(text, attachment?.host);
                streamNode = answer(state.model);
                attachment = null;
                confirmed = false;
                paintAttachment();
            }
            $("question").value = "";
            $("question").style.height = "";
            scrollDown();
        } catch (error) {
            busy = "";
            pending = null;
            controls();
            failed(error);
        }
    }
    function clearToolCards() {
        const box = $("toolCard");
        box.hidden = true;
        box.replaceChildren();
        delete box.dataset.cardId;
    }
    bridge.on("card", card => {
        if (busy !== "reply" || !card?.id) return;
        const box = $("toolCard");
        box.replaceChildren();
        box.dataset.cardId = card.id;
        box.append(make("strong", card.title || ""));
        if (card.reason) box.append(make("p", card.reason, "reason"));
        if (card.detail) box.append(make("p", card.detail, "hint"));
        const controlsRow = make("div", "", "controls");
        const noBtn = make("button", card.noLabel || "No", "toolNo");
        noBtn.type = "button";
        const yesBtn = make("button", card.yesLabel || "Yes", "primary toolYes");
        yesBtn.type = "button";
        const answerWith = approved => action(async () => {
            noBtn.disabled = yesBtn.disabled = true;
            try {
                await call("cardAnswer", { cardId: card.id, approved });
                clearToolCards();
            } catch (error) {
                clearToolCards();
                failed(error);
            }
        });
        noBtn.onclick = answerWith(false);
        yesBtn.onclick = answerWith(true);
        controlsRow.append(noBtn, yesBtn);
        box.append(controlsRow);
        box.hidden = false;
        scrollDown();
    });
    function stopped(message) {
        clearToolCards();
        busy = "";
        if (pending) {
            $("question").value = pending.text;
            if (streamNode) {
                if (!streamNode.textContent) streamNode.textContent = "Reply stopped";
                streamNode.classList.add("stopped");
                streamNode.classList.remove("streaming");
            }
        }
        pending = streamNode = null;
        status(message, true);
        controls();
    }
    async function stop() {
        if (!busy && !speaking && !listening) return;
        const res = await call("stop");
        if (busy) {
            if (res?.thread) {
                current = res.thread;
                paintThread();
                setAddress();
                clearToolCards();
                busy = "";
                pending = streamNode = null;
                status("Stopped", true);
                controls();
            } else {
                stopped("Stopped");
            }
            await sync();
        } else {
            speaking = listening = false;
            controls();
        }
    }
    $("send").onclick = action(submit);
    $("stop").onclick = action(stop);
    $("mic").onclick = action(async () => {
        if (listening) {
            await call("voiceStop", {});
            return;
        }
        if (busy === "reply" || busy === "choosing" || !state?.voiceAvailable) return;
        cancelModels();
        closeModelMenu(false);
        voiceDraftBefore = $("question").value;
        await call("voiceStart", { draft: voiceDraftBefore });
        listening = true;
        controls();
    });
    bridge.on("voicePartial", text => {
        if (!listening) return;
        const base = voiceDraftBefore.trim();
        $("question").value = base ? (text ? base + " " + text : base) : (text || "");
        $("question").dispatchEvent(new Event("input"));
    });
    bridge.on("voiceDone", action(async res => {
        const wasListening = listening;
        listening = false;
        if (!wasListening && !res) return;
        if (res?.cancelled) {
            $("question").value = voiceDraftBefore;
            $("question").dispatchEvent(new Event("input"));
            voiceDraftBefore = "";
            controls();
            $("question").focus();
            return;
        }
        voiceDraftBefore = "";
        $("question").value = res?.text || "";
        $("question").dispatchEvent(new Event("input"));
        controls();
        if (res?.autoSend && !res?.empty && !$("send").disabled && !attachment && !busy) {
            await submit();
        } else {
            $("question").focus();
        }
    }));
    bridge.on("voiceAvailability", info => {
        if (!state) return;
        state.voiceAvailable = !!info?.voiceAvailable;
        if (info?.speechAvailable != null) state.speechAvailable = !!info.speechAvailable;
        $("mic").hidden = !state.voiceAvailable;
        $("speakRepliesRow").hidden = !state.speechAvailable;
        if (!state.voiceAvailable && listening) {
            listening = false;
            $("question").value = voiceDraftBefore;
            $("question").dispatchEvent(new Event("input"));
            voiceDraftBefore = "";
        }
        controls();
    });
    bridge.on("speaking", info => {
        speaking = !!info?.speaking;
        controls();
    });
    $("question").oninput = () => {
        $("question").style.height = "";
        $("question").style.height = Math.min($("question").scrollHeight, Math.floor(innerHeight * .22)) + "px";
        controls();
    };
    $("question").onkeydown = event => {
        if (event.key === "Enter" && !event.shiftKey && !event.isComposing) {
            event.preventDefault();
            submit().catch(failed);
        }
    };
    bridge.on("delta", delta => {
        if (!streamNode || busy !== "reply") return;
        const follow = nearEnd();
        if (streamNode.firstChild) streamNode.firstChild.appendData(delta);
        else streamNode.textContent = delta;
        if (follow) scrollDown();
    });
    bridge.on("finished", action(async result => {
        if (!busy) return;
        if (busy === "models") {
            if (!modelReady) return;
            const target = modelTarget, prov = modelProvider;
            busy = modelTarget = modelProvider = "";
            modelReady = false;
            controls();
            if (!result.ok) {
                if (target === "settings" && $("options").open && $("provider").value === prov) {
                    paintModelPicker(false);
                    paintImageModelPicker(false);
                    status(result.message, true);
                } else if (target === "menu" && !$("modelMenu").hidden) {
                    menuError = result.message;
                    paintModelMenu("first");
                    status(result.message, true);
                }
                return;
            }
            if (!result.models) return;
            modelLists.set(result.provider, result.models);
            imageModelLists.set(result.provider, result.imageModels || []);
            suggestedModels.set(result.provider, result.suggested || "");
            suggestedImageModels.set(result.provider, result.discoveredImageModel || "");
            if ($("options").open && $("provider").value === result.provider) {
                paintModelPicker(false);
                paintImageModelPicker(false);
                status();
                const picked = $("models").value;
                if (!state.model && autoSaveProvider === result.provider && picked && picked !== OTHER) {
                    autoSaveProvider = "";
                    await autoSaveModel(result.provider, picked);
                }
            }
            if (!$("modelMenu").hidden && state.provider === result.provider) {
                paintModelMenu(menuFocus);
            }
            return;
        }
        if (!result.ok) {
            if (result.thread) {
                current = result.thread;
                paintThread();
                setAddress();
                clearToolCards();
                busy = "";
                pending = streamNode = null;
                status(result.message, true);
                controls();
            } else {
                stopped(result.message);
            }
            await sync();
            return;
        }
        clearToolCards();
        busy = "";
        pending = streamNode = null;
        controls();
        if (result.image && result.imageUrl) imageCache.set(result.image, result.imageUrl);
        if (!result.models) {
            current = result.thread;
            paintThread();
            setAddress();
            await sync();
            $("question").focus();
        }
    }));

    function keyLabel() {
        const preset = selected();
        const key = state.choices[preset.id]?.has_key;
        $("credential").hidden = preset.local;
        $("addKey").textContent = key ? "Replace key" : "Add API key";
        $("forgetKey").hidden = !key;
    }
    function rates() {
        const choice = state.choices[selected().id];
        const prices = choice?.model === chosenModel().trim() ? choice?.rates : null;
        $("inputRate").value = dollars(prices?.input);
        $("outputRate").value = dollars(prices?.output);
    }
    function paintModelPicker(loading = false) {
        const preset = selected();
        const available = canLoad(preset);
        $("modelPicker").hidden = !available;
        if (!available) {
            $("customModel").hidden = true;
            $("models").replaceChildren();
            $("modelId").value = "";
            controls();
            rates();
            return;
        }
        if (loading) {
            $("models").replaceChildren(new Option("Loading models…", ""));
            $("customModel").hidden = true;
            controls();
            return;
        }
        const list = modelLists.get(preset.id) || [];
        const saved = state.choices[preset.id]?.model || "";
        const options = [
            ...list.map(m => new Option(m, m)),
            ...(saved && !list.includes(saved) ? [new Option(saved, saved)] : []),
            new Option("Other model…", OTHER)
        ];
        $("models").replaceChildren(...options);
        const suggested = suggestedModels.get(preset.id);
        $("models").value = saved || (list.includes(suggested) ? suggested : list[0]) || OTHER;
        const custom = $("models").value === OTHER;
        $("customModel").hidden = !custom;
        if (!custom) $("modelId").value = "";
        controls();
        rates();
    }
    function paintImageModelPicker(loading = false) {
        const preset = selected();
        const available = !!preset?.images && canLoad(preset);
        $("imageModelPicker").hidden = !available;
        if (!available) {
            $("customImageModel").hidden = true;
            $("imageModels").replaceChildren();
            $("imageModelId").value = "";
            controls();
            return;
        }
        if (loading) {
            $("imageModels").replaceChildren(new Option("Loading models…", ""));
            $("customImageModel").hidden = true;
            controls();
            return;
        }
        const list = imageModelLists.get(preset.id) || [];
        const saved = state.choices[preset.id]?.image_model || "";
        const auto = suggestedImageModels.has(preset.id)
            ? suggestedImageModels.get(preset.id)
            : (state.choices[preset.id]?.discovered_image_model || list[0] || "");
        const options = [
            new Option(auto ? "Automatic (" + auto + ")" : "Automatic", ""),
            ...list.map(m => new Option(m, m)),
            ...(saved && !list.includes(saved) ? [new Option(saved, saved)] : []),
            new Option("Other model…", OTHER)
        ];
        $("imageModels").replaceChildren(...options);
        $("imageModels").value = saved || "";
        const custom = $("imageModels").value === OTHER;
        $("customImageModel").hidden = !custom;
        if (!custom) $("imageModelId").value = "";
        controls();
    }
    function paintModelMenu(focusTarget = "") {
        const menu = $("modelMenu");
        const children = [];
        if (busy === "models" && modelTarget === "menu") {
            children.push(make("div", "Loading models…", "menuNote"));
        } else {
            if (menuError) children.push(make("div", menuError, "menuNote error"));
            const items = [...(modelLists.get(state.provider) || [])];
            if (state.model && !items.includes(state.model)) items.push(state.model);
            for (const m of items) {
                const item = make("button", "", "menuItem");
                item.type = "button";
                item.setAttribute("role", "menuitemradio");
                item.setAttribute("aria-checked", String(m === state.model));
                item.dataset.model = m;
                item.title = m;
                item.append(icon("check", "check"), make("span", m, "label"));
                item.onclick = action(() => pickModel(m));
                children.push(item);
            }
        }
        children.push(make("div", "", "menuDivider"));
        const settingsItem = make("button", "Chat settings…", "menuItem menuSettings");
        settingsItem.type = "button";
        settingsItem.setAttribute("role", "menuitem");
        settingsItem.onclick = action(() => {
            closeModelMenu(false);
            openSettings();
        });
        children.push(settingsItem);
        menu.replaceChildren(...children);
        if (focusTarget === "current") {
            (menu.querySelector('[aria-checked="true"]') || menu.querySelector(".menuItem"))?.focus();
        } else if (focusTarget === "first") {
            menu.querySelector(".menuItem")?.focus();
        } else if (focusTarget === "last") {
            const all = menu.querySelectorAll(".menuItem");
            all[all.length - 1]?.focus();
        }
    }
    function closeModelMenu(restoreFocus = false) {
        if ($("modelMenu").hidden) return;
        $("modelMenu").hidden = true;
        $("model").setAttribute("aria-expanded", "false");
        if (busy === "models" && modelTarget === "menu") cancelModels();
        if (restoreFocus) $("model").focus();
    }
    function openModelMenu(focusLast = false) {
        if (!state?.enabled || busy === "reply" || busy === "choosing") return;
        menuError = "";
        const focusTarget = focusLast ? "last" : "current";
        $("modelMenu").hidden = false;
        $("model").setAttribute("aria-expanded", "true");
        if (modelLists.has(state.provider)) {
            paintModelMenu(focusTarget);
        } else if (canLoad(provider())) {
            loadModels(state.provider, "menu", focusTarget).catch(failed);
        } else {
            paintModelMenu("first");
        }
    }
    async function pickModel(model) {
        if (model === state.model) {
            closeModelMenu(true);
            return;
        }
        const choice = state.choices[state.provider];
        const next = await call("configure", {
            provider: state.provider,
            model,
            length: state.length,
            dailyRequests: state.limits.calls,
            dailyBudget: state.limits.budget ? dollars(state.limits.budget) : "",
            inputRate: dollars(choice?.rates?.input),
            outputRate: dollars(choice?.rates?.output)
        });
        confirmed = false;
        showState(next);
        closeModelMenu(false);
        status();
        $("question").focus();
    }
    async function autoSaveModel(prov, model) {
        const next = await call("configure", {
            provider: prov,
            model,
            length: state.length,
            dailyRequests: state.limits.calls,
            dailyBudget: state.limits.budget ? dollars(state.limits.budget) : "",
            inputRate: "",
            outputRate: ""
        });
        confirmed = false;
        showState(next);
        if ($("options").open && $("provider").value === prov) {
            paintModelPicker(false);
            paintImageModelPicker(false);
        }
    }
    async function loadModels(presetId, target, focusTarget = "current") {
        if (busy === "reply" || busy === "choosing") return;
        if (busy === "models") cancelModels();
        const seq = ++modelFetch;
        busy = "models";
        modelTarget = target;
        modelProvider = presetId;
        modelReady = false;
        menuError = "";
        menuFocus = focusTarget;
        modelLists.delete(presetId);
        imageModelLists.delete(presetId);
        if (target === "settings") {
            paintModelPicker(true);
            paintImageModelPicker(true);
        } else {
            paintModelMenu("first");
        }
        controls();
        try {
            await call("refresh", { provider: presetId });
            if (seq === modelFetch) modelReady = true;
        } catch (error) {
            if (seq !== modelFetch) return;
            busy = modelTarget = modelProvider = "";
            modelReady = false;
            controls();
            if (target === "settings" && $("options").open && $("provider").value === presetId) {
                paintModelPicker(false);
                paintImageModelPicker(false);
                status(error.message, true);
            } else if (target === "menu" && !$("modelMenu").hidden) {
                menuError = error.message;
                paintModelMenu("first");
                status(error.message, true);
            }
        }
    }
    function chooseProvider() {
        const preset = selected();
        const choice = state.choices[preset.id];
        autoSaveProvider = "";
        if (busy === "models" && modelTarget === "settings") cancelModels();
        $("modelId").value = "";
        $("imageModelId").value = "";
        $("modelId").placeholder = preset.local ? "Installed model ID" : "Enter a model ID";
        $("endpoint").textContent = preset.base;
        $("billing").hidden = preset.local;
        $("localHint").hidden = !preset.local;
        $("optionStatus").textContent = "";
        keyLabel();
        $("inputRate").value = choice?.model ? dollars(choice?.rates?.input) : "";
        $("outputRate").value = choice?.model ? dollars(choice?.rates?.output) : "";
        if (canLoad(preset) && busy !== "reply" && busy !== "choosing") {
            loadModels(preset.id, "settings").catch(failed);
        } else {
            paintModelPicker(false);
            paintImageModelPicker(false);
        }
    }
    function openSettings() {
        closeModelMenu(false);
        hideRail();
        $("provider").replaceChildren(...state.providers.map(p => new Option(p.name + (p.local ? " (local)" : ""), p.id)));
        $("provider").value = state.provider;
        $("length").value = state.length;
        $("requests").value = state.limits.calls;
        $("budget").value = state.limits.budget ? dollars(state.limits.budget) : "";
        $("speakReplies").checked = !!state.speakReplies;
        $("options").showModal();
        chooseProvider();
        controls();
    }
    $("provider").onchange = chooseProvider;
    $("modelId").oninput = rates;
    $("models").onchange = () => {
        const custom = $("models").value === OTHER;
        $("customModel").hidden = !custom;
        if (custom) {
            $("modelId").value = "";
            $("modelId").focus();
        }
        rates();
    };
    $("imageModels").onchange = () => {
        const custom = $("imageModels").value === OTHER;
        $("customImageModel").hidden = !custom;
        if (custom) {
            $("imageModelId").value = "";
            $("imageModelId").focus();
        }
    };
    async function keyAction(remove) {
        if (busy === "models") cancelModels();
        const preset = selected().id;
        await call(remove ? "removeKey" : "saveKey", { provider: preset });
        modelLists.delete(preset);
        imageModelLists.delete(preset);
        showState(await call("state"));
        if (state.enabled && $("options").open && $("provider").value === preset) {
            keyLabel();
            if (remove) {
                if (autoSaveProvider === preset) autoSaveProvider = "";
                paintModelPicker(false);
                paintImageModelPicker(false);
                status("Key removed");
            } else {
                if (!state.model) autoSaveProvider = preset;
                status("Key saved in " + (state.secretStoreLabel || (epoch.isMac ? "Keychain" : "keyring")));
                await loadModels(preset, "settings");
            }
        }
    }
    $("addKey").onclick = action(() => keyAction(false));
    $("forgetKey").onclick = () => confirmAction("Remove the " + selected().name + " key?", "Remove", () => keyAction(true));
    $("save").onclick = action(async () => {
        autoSaveProvider = "";
        if (busy === "models") cancelModels();
        const next = await call("configure", {
            provider: $("provider").value, model: chosenModel(), imageModel: chosenImageModel(),
            length: Number($("length").value), dailyRequests: Number($("requests").value), dailyBudget: $("budget").value,
            inputRate: $("inputRate").value, outputRate: $("outputRate").value,
            speakReplies: $("speakReplies").checked
        });
        confirmed = false;
        showState(next);
        $("options").close();
        if (current && current.turns[0].provider !== next.provider)
            status("Start a new chat to use " + provider().name);
        else status();
        $("question").focus();
    });
    $("disable").onclick = action(async () => showState(await call("enable", { enabled: false })));
    $("enable").onclick = action(async () => {
        try {
            showState(await call("enable", { enabled: true }));
            paintThread();
            openSettings();
            await list();
        } catch (error) { $("offDescription").textContent = error.message; }
    });
    $("closeOptions").onclick = () => $("options").close();
    $("options").addEventListener("close", () => {
        autoSaveProvider = "";
        if (busy === "models" && modelTarget === "settings") cancelModels();
    });
    function moveMenuFocus(delta) {
        const items = [...$("modelMenu").querySelectorAll(".menuItem")];
        if (!items.length) return;
        const index = items.indexOf(document.activeElement);
        const next = index < 0 ? (delta > 0 ? 0 : items.length - 1) : (index + delta + items.length) % items.length;
        items[next].focus();
    }
    $("model").onclick = action(() => {
        if (!$("modelMenu").hidden) closeModelMenu(false);
        else openModelMenu(false);
    });
    $("model").onkeydown = event => {
        if (event.key === "ArrowDown") {
            event.preventDefault();
            openModelMenu(false);
        } else if (event.key === "ArrowUp") {
            event.preventDefault();
            openModelMenu(true);
        } else if (event.key === "Escape" && !$("modelMenu").hidden) {
            event.preventDefault();
            closeModelMenu(true);
        }
    };
    $("modelMenu").onkeydown = event => {
        if (event.key === "ArrowDown") {
            event.preventDefault();
            moveMenuFocus(1);
        } else if (event.key === "ArrowUp") {
            event.preventDefault();
            moveMenuFocus(-1);
        } else if (event.key === "Home") {
            event.preventDefault();
            $("modelMenu").querySelector(".menuItem")?.focus();
        } else if (event.key === "End") {
            event.preventDefault();
            const items = $("modelMenu").querySelectorAll(".menuItem");
            items[items.length - 1]?.focus();
        } else if (event.key === "Enter") {
            event.preventDefault();
            const active = document.activeElement;
            if (active?.classList?.contains("menuItem") && $("modelMenu").contains(active)) active.click();
            else $("modelMenu").querySelector(".menuItem")?.click();
        } else if (event.key === "Escape") {
            event.preventDefault();
            event.stopPropagation();
            closeModelMenu(true);
        } else if (event.key === "Tab") {
            closeModelMenu(false);
        }
    };
    $("settings").onclick = $("choose").onclick = $("manage").onclick = action(openSettings);
    $("limits").onclick = () => {
        $("meter").close();
        openSettings();
    };
    async function usage() {
        closeModelMenu(false);
        showState(await call("state"));
        if (!state.enabled) return;
        const { today, month, resets } = state.usage;
        $("today").replaceChildren(make("span", "Requests today"), make("span", today.requests + " / " + state.limits.calls));
        $("track").firstElementChild.style.width = Math.min(100, 100 * today.requests / state.limits.calls) + "%";
        $("resetTime").textContent = "Resets " + new Date(resets).toLocaleString(undefined, { weekday: "short", hour: "numeric", minute: "2-digit" });
        const rows = [
            ["", "Today", "30 days"],
            ["Requests", number(today.requests), number(month.requests)],
            ["Input tokens", number(today.input), number(month.input)],
            ["Output tokens", number(today.output), number(month.output)],
            ["Est. cost", money(today.spent), money(month.spent)],
        ];
        if (month.unpriced) rows.push(["Without rates", number(today.unpriced), number(month.unpriced)]);
        if (month.incomplete) rows.push(["Unconfirmed", number(today.incomplete), number(month.incomplete)]);
        $("totals").replaceChildren(...rows.flat().map(cell => make("span", cell)));
        const notes = [];
        if (state.limits.budget) notes.push("Daily budget " + money(state.limits.budget) + ".");
        if (today.held) notes.push(money(today.held) + " reserved for unconfirmed usage until reset.");
        notes.push("Totals include reported tokens. Cost estimates use the rates you saved. Unpriced requests are excluded from cost.");
        $("billingNote").textContent = notes.join(" ");
        $("meter").showModal();
    }
    $("usage").onclick = action(usage);
    $("closeMeter").onclick = () => $("meter").close();
    $("note").onclick = action(async () => {
        const reply = await call("note", { id: current.id });
        const link = make("a", "Open note");
        link.href = "about:notes?id=" + encodeURIComponent(reply.id);
        link.target = "_blank";
        link.rel = "noopener";
        status("Saved to Notes");
        $("feedback").append(link);
    });
    $("toggle").onclick = () => document.body.classList.toggle(narrow.matches ? "showRail" : "collapsed");
    $("new").onclick = clear;
    $("railClose").onclick = $("shade").onclick = hideRail;
    $("search").oninput = sideList;
    document.addEventListener("click", event => {
        if (!$("modelMenu").hidden && !$("modelWrap").contains(event.target)) closeModelMenu(false);
    });
    window.addEventListener("keydown", event => {
        if (event.key === "Escape") {
            if (listening) {
                event.preventDefault();
                call("voiceCancel", {}).catch(failed);
            } else if (!$("modelMenu").hidden) closeModelMenu(true);
            else if (!document.querySelector("dialog[open]")) hideRail();
        }
    });
    bridge.on("changed", action(async ev => {
        if (!state?.enabled) return;
        await list();
        if (ev?.board && current && !busy) {
            const id = current.id, gen = generation;
            const reply = await call("get", { id });
            if (gen !== generation || !state?.enabled || busy || current?.id !== id) return;
            current = reply.thread;
            paintThread();
        }
    }));
    bridge.on("enabled", action(async event => {
        if (!event.enabled) showState({ enabled: false });
        else {
            await sync();
            paintThread();
        }
    }));
    bridge.on("settings", action(async () => {
        clearMemories();
        confirmed = false;
        showState(await call("state"));
    }));
    applyDeviceCopy();
    (async () => {
        try { showState(await call("state")); }
        catch (error) {
            $("off").hidden = false;
            $("offTitle").textContent = "Chat unavailable";
            $("offDescription").textContent = error.message;
            $("enable").hidden = true;
            return;
        }
        if (!state.enabled) return;
        paintThread();
        const draftTicket = new URLSearchParams(location.hash.slice(1)).get("draft");
        if (draftTicket && !location.search && /^#draft=[a-f0-9]{32}$/.test(location.hash)) {
            const before = generation;
            try {
                const draft = await call("takeDraft", { ticket: draftTicket });
                if (state.enabled && before === generation && !busy && !current && !$("question").value) {
                    $("question").value = draft.text;
                    $("question").dispatchEvent(new Event("input"));
                    status("Draft from the address bar. Review it before sending.");
                }
            } catch (error) {
                status(error.message);
            } finally {
                if (before === generation && location.hash === "#draft=" + draftTicket) setAddress();
            }
        }
        await list();
        const conversation = new URLSearchParams(location.hash.slice(1)).get("id") || query.get("id");
        if (conversation) await openThread(conversation);
        await attach(true);
        if (query.get("view") === "memory" && state.memoriesAvailable !== false) openMemories();
        else if (query.get("view") === "usage") await usage();
        else if (query.get("view") === "models" || !state.model) openSettings();
        else $("question").focus();
    })().catch(failed);
})();
