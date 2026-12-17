/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Shared editor for the Docs page and the chat viewer's lightweight doc host.
'use strict';
const docHosts = new Set();
window.epoch?.on("paper:request", nonce => {
  for (const host of docHosts) if (host.print?.(nonce)) return;
  window.epoch.invoke("paper:preview", { nonce });
});
window.addEventListener('beforeunload', e => { if ([...docHosts].some(h => h.pending())) { e.preventDefault(); e.returnValue = ''; } });
window.EpochDocs = {
  guard(host) { docHosts.add(host); },
  findFocused() { for (const h of docHosts) if (h.findFocused?.()) return true; return false; },
  async backup() { const saved = await Promise.all([...docHosts].map(h => h.backup ? h.backup() : !h.pending())); return saved.every(Boolean) && [...docHosts].every(h => !h.pending()); },
  async leave() {
    for (const h of docHosts) h.freeze(true);
    const ok = (await Promise.all([...docHosts].map(h => h.flush()))).every(Boolean);
    if (!ok) this.resume();
    return ok;
  },
  resume() { for (const h of docHosts) h.freeze(false); },
  mount(root, api, { open = id => api.open(id), removed = () => {}, focusMode } = {}) {
  const node = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; };
  const bar = node('div', 'docs-actions'), title = node('input', 'doc-title'), editor = node('article', 'md doc-markdown doc-editor'), history = node('section', 'doc-history'), status = node('p', 'doc-status');
  title.setAttribute('aria-label', 'Doc title'); title.maxLength = 200;
  status.setAttribute('role', 'status'); history.setAttribute('aria-label', 'Version history');
  bar.hidden = title.hidden = editor.hidden = history.hidden = true; root.classList.add('docs-host'); root.append(bar, title, editor, history, status);
  let doc, dirty = false, generation = 0, timer, saving, restoring = false, resolving = false, dead = false, surfaceFocused = true, ids = new Set(), noteTitles = [], canExport = true;
  const error = r => { if (r?.error === 'conflict' && dirty) keep.hidden = reload.hidden = false; if (r?.error === 'missing' && dirty) recover.hidden = false; status.textContent = r?.message || 'Doc could not be saved'; return false; };
  const action = (text, fn) => { const b = node('button', 'doc-button', text); b.type = 'button'; b.onclick = fn; bar.append(b); return b; };
  const focused = () => surfaceFocused && (document.activeElement === title || document.activeElement === editor || editor.contains?.(document.activeElement) || root.querySelector?.('.doc-format-bar')?.contains(document.activeElement) || root.querySelector?.('.doc-find-bar')?.contains(document.activeElement));
  const updateLock = () => !dead && doc && api.lock(doc.id, !!(dirty || blocks.composing || blocks.pending || focused()));
  const blocks = window.EpochDocsBlockEditor.mount(editor, { change: group => change(group), history: redo => restoreHistory(redo), pendingChange: () => updateLock(), imageRead: api.imageRead, drawing: api.drawingRead && { read: api.drawingRead, create: api.drawingCreate, open: api.drawingOpen }, imagePaste: api.imageAdd && (bytes => api.imageAdd(doc.id, bytes)), imageError: () => error({ message: 'Image could not be added' }), breakGroup: () => undo.breakGroup(), docExists: id => ids.has(id), noteTitles: () => noteTitles, noteLink: title => organising?.link(title), link: url => { const id = /^(?:epoch|dot):\/\/docs\/([a-f0-9]{16})$/.exec(url)?.[1]; id ? open(id) : api.link(url).then(r => r.ok || error({ message: 'Opening links is unavailable' })); } });
  const tools = window.EpochDocsEditorTools?.mount(root, editor, blocks, title);
  const snapshot = () => ({ title: title.value, markdown: blocks.markdown, body: blocks.state, selection: blocks.selection(), titleSelection: document.activeElement === title ? [title.selectionStart, title.selectionEnd] : null });
  const undo = new window.EpochDocsBlocks.History({ title: '', markdown: '' });
  const paint = (preserve = false) => { bar.hidden = title.hidden = editor.hidden = false; title.value = doc.title; blocks.set(doc.markdown, preserve); undo.reset(snapshot()); if (root.closest?.('#docsPage')) document.title = doc.title; }; // the chat pane host keeps the chat page's title
  const freeze = value => { value ||= restoring || resolving; if (value) organising?.freeze(); title.readOnly = value; blocks.freeze(value); for (const b of bar.children) b.disabled = value; };
  let titleComposing = false;
  title.addEventListener('compositionstart', () => { titleComposing = true; });
  title.addEventListener('compositionend', () => { titleComposing = false; });
  async function flush(reason) {
    if (reason === 'backup' && (blocks.composing || titleComposing || blocks.pending || restoring || resolving)) return false;
    if (blocks.pending) await blocks.pending;
    if (reason !== 'backup') blocks.commitComposition();
    clearTimeout(timer);
    if (saving) { const ok = await saving; return ok && dirty ? flush(reason) : ok; }
    if (!dirty || !doc) return true;
    const version = generation, input = { id: doc.id, title: title.value.trim() ? title.value : 'Untitled', markdown: blocks.markdown, expected: doc.updatedAt };
    saving = (async () => {
      const r = await api.update(input);
      if (!r.ok) return error(r);
      doc = r.doc; if (root.closest?.('#docsPage')) document.title = doc.title;
      if (version === generation) { dirty = false; await updateLock(); status.textContent = ''; keep.hidden = reload.hidden = true; }
      return true;
    })().catch(() => error());
    const ok = await saving; saving = null;
    if (ok && dirty) return flush(reason);
    return ok;
  }
  const change = (group = 'typing') => { if (!doc) return; generation++; dirty = true; undo.record(snapshot(), group); updateLock(); clearTimeout(timer); timer = setTimeout(flush, 600); };
  title.oninput = () => change('title');
  title.onblur = flush;
  root.addEventListener('focusin', () => { undo.breakGroup(); surfaceFocused = true; updateLock(); });
  const surfaceBlur = () => { undo.breakGroup(); surfaceFocused = false; flush(); updateLock(); }, surfaceFocus = () => { surfaceFocused = true; updateLock(); };
  window.addEventListener('blur', surfaceBlur); window.addEventListener('focus', surfaceFocus);
  root.addEventListener('focusout', () => { undo.breakGroup(); flush(); Promise.resolve().then(updateLock); });
  action('Copy markdown', async () => { const r = await api.copy(doc.id, blocks.markdown); if (!r.ok) error(r); });
  async function printNote(nonce) {
    if (blocks.pending) await blocks.pending;
    if (dead || !doc) return;
    const r = await window.epoch.invoke("paper:preview", { id: doc.id, title: title.value, markdown: blocks.markdown, nonce });
    if (!r.ok) error(r);
  }
  const exportItems = api.export && ((item) => {
    if (!canExport) return;
    const output = async (format, folder = false) => { if (blocks.pending) await blocks.pending; const r = await api.export({ id: doc.id, title: title.value, markdown: blocks.markdown, format, folder }); if (!r.ok) error(r); };
    item('Print or save as PDF…', () => printNote());
    item('Export as Markdown', () => {
      if (!/(?:epoch|dot)-asset:[a-f0-9]{32}\.(?:png|jpg|gif|webp)|(?:epoch|dot)-draw:[a-f0-9]{16}/.test(blocks.markdown)) return output('markdown');
      const choices = node('div', 'notes-menu doc-export-menu'); choices.setAttribute('popover', 'auto');
      for (const [label, folder] of [['Markdown only', false], ['Markdown with images', true]]) { const b = node('button', 'doc-button', label); b.onclick = () => { choices.hidePopover(); output('markdown', folder); }; choices.append(b); }
      root.append(choices); choices.addEventListener('toggle', e => { if (e.newState === 'closed') choices.remove(); }); choices.showPopover();
    });
  });
  async function resolve(keepLocal) {
    if (restoring || resolving) return; resolving = true; freeze(true);
    try {
      if (saving) await saving;
      const r = await api.get(doc.id); if (!r.ok) return error(r);
      doc = r.doc;
      if (keepLocal) return await flush();
      clearTimeout(timer); dirty = false; generation++; await updateLock();
      keep.hidden = reload.hidden = true; status.textContent = ''; history.hidden = true; paint();
    } finally { resolving = false; freeze(false); }
  }
  const keep = action('Keep my edits', () => resolve(true)), reload = action('Use saved version', () => resolve(false)); keep.hidden = reload.hidden = true;
  const recover = action('Save edits as a new note', async () => {
    if (resolving) return;
    resolving = true; freeze(true);
    let id;
    try {
      clearTimeout(timer);
      if (saving) await saving;
      const r = await api.create({ title: title.value.trim() || 'Untitled', markdown: blocks.markdown });
      if (!r.ok) return error(r);
      dirty = false; doc = r.doc; id = doc.id; recover.hidden = true;
    } finally { resolving = false; freeze(false); }
    await open(id);
  });
  recover.hidden = true;
  action('Version history', async () => {
    if (!await flush()) return; history.hidden = !history.hidden; if (history.hidden) return;
    const r = await api.get(doc.id); if (!r.ok) return error(r); const snapshot = r.doc, historyAt = snapshot.updatedAt; history.replaceChildren();
    for (let i = snapshot.revisions.length - 1; i >= 0; i--) {
      const v = snapshot.revisions[i], row = node('div', 'doc-version'), label = node('span', '', v.title + ' · ' + new Date(v.at).toLocaleString() + (v.by === 'ai' ? ' · by AI' : ''));
      const restore = node('button', 'doc-button', 'Restore'); restore.type = 'button'; restore.onclick = async () => {
        if (restoring || resolving || title.readOnly) return; restoring = true; freeze(true);
        try { if (!await flush()) return; const r = await api.restore(doc.id, i, historyAt); if (!r.ok) return error(r); doc = r.doc; paint(); history.hidden = true; }
        finally { restoring = false; freeze(false); }
      };
      row.append(label, restore); history.append(row);
    }
  });
  action('Delete', async () => {
    if (!await flush()) return;
    await api.lock(doc.id, false); const r = await api.remove(doc.id, doc.updatedAt); if (!r.ok) { updateLock(); return error(r); } removed(doc.id, r.undo);
  });
  const organising = window.EpochNotesOrganise?.editor({ root, bar, api, current: () => doc, flush, report: r => r?.ok || error(r), open, titles: () => noteTitles, exportItems, focusMode: focusMode && (() => { focusMode(); blocks.focus(); }) });

  root.addEventListener('keydown', e => {
    if (e.target?.closest?.('dialog,.doc-link-dialog')) return;
    const command = epoch.hasCommandMod(e);
    if (command && e.key.toLowerCase() === 's') { e.preventDefault(); e.stopPropagation(); flush(); }
    else if (command && e.key.toLowerCase() === 'z' && !title.readOnly) {
      e.preventDefault(); e.stopPropagation(); restoreHistory(e.shiftKey);
    }
  });
  function restoreHistory(redo) {
    if (title.readOnly) return;
    const value = redo ? undo.redo() : undo.undo(); if (!value) return;
    title.value = value.title; blocks.set(value.markdown, false, value.body); if (value.titleSelection) { title.focus(); title.setSelectionRange(...value.titleSelection); } else blocks.restore(value.selection);
    generation++; dirty = true; updateLock(); clearTimeout(timer); timer = setTimeout(flush, 600);
  }
  const refreshIds = async () => { const r = await api.list(); if (!r.ok || dead) return; noteTitles = r.docs; const next = new Set(r.docs.map(d => d.id)), changed = next.size !== ids.size || [...next].some(id => !ids.has(id)); ids = next; if (changed && doc) blocks.refreshLinks(); organising?.refresh(); };
  const off = api.onChange(async ({ id, drawing }) => {
    if (drawing) { blocks.refreshDrawing(drawing); return; } // 159: only that picture is stale
    await refreshIds(); if (!doc || id !== null && id !== doc.id || blocks.composing || blocks.pending || dirty || saving || restoring || resolving) return;
    const r = await api.get(doc.id); if (dead || blocks.composing || blocks.pending || dirty || saving || restoring || resolving) return;
    if (r.ok) { const changed = r.doc.title !== doc.title || r.doc.markdown !== doc.markdown; doc = r.doc; if (changed) { history.hidden = true; paint(focused()); } } else { root.replaceChildren(node('p', 'doc-status', 'Doc not found')); }
  });
  refreshIds();
  const host = {
    print(nonce) {
      if (dead || !doc || !canExport || !root.getClientRects().length || editor.hidden) return false;
      void printNote(nonce);
      return true;
    },
    findFocused: () => !!tools && root.contains(document.activeElement) && tools.openFind(),
    freeze, pending: () => blocks.composing || blocks.pending || dirty || !!saving || restoring || resolving,
    backup: async () => await flush('backup') && !titleComposing,
    async flush() { if (restoring || resolving) return error({ message: 'Wait for the doc operation to finish' }); return flush(); },
    async load(id) { const r = await api.get(id); if (!r.ok) return error(r); if (dead) return false; doc = r.doc; canExport = r.canSave !== false; paint(); organising?.refresh(); return true; },
    focus: () => blocks.focus(),
    get updatedAt() { return doc?.updatedAt; },
    get markdown() { return blocks.markdown; },
    async dispose() { if (!await host.flush()) return false; dead = true; docHosts.delete(host); clearTimeout(timer); window.removeEventListener?.('blur', surfaceBlur); window.removeEventListener?.('focus', surfaceFocus); tools?.dispose(); blocks.dispose(); organising?.dispose(); off(); if (doc) await api.lock(doc.id, false); root.remove(); return true; }
  };
  docHosts.add(host); return host;
} };
