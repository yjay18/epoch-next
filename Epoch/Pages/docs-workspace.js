/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The Notes tab and native panel share a workspace; chat keeps the compact editor.
'use strict';
if (window.epochDocs && document.getElementById('docsPage')) (async () => {
  const root = document.getElementById('docsPage');
  if (new URL(location.href).searchParams.get('panel') === '1') root.classList.add('notes-panel');
  const api = window.epochDocs, panel = root.classList.contains('notes-panel');
  const node = (tag, cls, text) => { const n = document.createElement(tag); if (cls) n.className = cls; if (text !== undefined) n.textContent = text; return n; };
  const button = (text, fn, label) => { const b = node('button', 'doc-button', text); b.type = 'button'; b.onclick = fn; if (label) { b.setAttribute('aria-label', label); b.title = label; } return b; };
  const sidebar = node('aside', 'notes-sidebar'), heading = node('header', 'notes-heading'), tree = node('div', 'notes-tree'), search = node('input', 'notes-search'), content = node('div', 'notes-content'), toolbar = node('header', 'notes-toolbar'), pane = node('div', 'notes-pane'), empty = node('div', 'notes-empty'), toast = node('div', 'notes-toast'), resize = node('div', 'notes-resize');
  let docs = [], folders = [], prefs, selected = null, folderId = null, editor, seq = 0, focusKey = 'unsorted', switching = false, opening, leaving = false, toastTimer;
  tree.setAttribute('role', 'tree'); tree.setAttribute('aria-label', 'Notes'); sidebar.setAttribute('aria-label', 'Notes sidebar');
  search.type = 'search'; search.placeholder = 'Search'; search.maxLength = 200; search.setAttribute('aria-label', 'Search notes');
  toast.setAttribute('role', 'status'); toast.hidden = true;
  const showToast = (text, undo) => { clearTimeout(toastTimer); toast.replaceChildren(node('span', '', text)); toast.hidden = false; if (undo) toast.append(button('Undo', async () => { const r = await undo(); if (r?.ok === false) return showToast(r.message); toast.hidden = true; await refresh(); })); toastTimer = setTimeout(() => { if (!toast.matches(':focus-within')) toast.hidden = true; }, 6500); };
  const result = r => { if (!r?.ok) { showToast(r?.message || 'Could not save'); return false; } return true; };
  const depthOf = id => { let depth = 0, f = folders.find(f => f.id === id); while (f) { depth++; f = folders.find(p => p.id === f.parentId); } return depth; };
  const pathOf = id => { const parts = []; let f = folders.find(f => f.id === id); while (f) { parts.unshift(f.name); f = folders.find(p => p.id === f.parentId); } return parts.join('/'); };
  const savePrefs = async p => { const r = await api.preferences(p); if (result(r)) { prefs = r.preferences; layout(); paintTree(); } };
  const toggle = button('', () => savePrefs({ sidebarHidden: !prefs.sidebarHidden }), 'Toggle sidebar'); toggle.setAttribute('aria-expanded', 'true');
  toggle.innerHTML = '<svg aria-hidden="true" width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"><path d="M4 6h16M4 12h16M4 18h16"/></svg>';
  const more = button('...', e => menu(e, null, true), 'Notes menu');
  heading.append(node('h1', '', 'Notes'), more); sidebar.append(heading, search, tree);
  const meetings = button('Meeting notes', () => api.meetings()); meetings.classList.add('notes-meetings'); sidebar.append(meetings);
  const back = button('‹ Notes', async () => {
    if (switching || leaving || editor && !await editor.dispose()) return;
    editor = window.docsEditor = null; selected = null; pane.replaceChildren(empty); empty.hidden = false; setURL(null); layout(); paintTree(); tree.querySelector('[tabindex="0"]')?.focus();
  }, 'Back to Notes'); back.classList.add('notes-back');
  const inTab = button('Open in tab', async () => { if (selected && (!editor || await editor.flush())) api.open(selected); }); inTab.classList.add('notes-open-tab');
  if (panel) toolbar.append(back, button('New note', () => newDoc()), inTab);
  toolbar.append(toggle); empty.append(button('New note', () => newDoc())); pane.append(empty); content.append(toolbar, pane); root.append(sidebar, resize, content, toast);
  let focusMode = false;
  const toggleFocus = () => { focusMode = !focusMode; root.classList.toggle('notes-focus', focusMode); };
  root.addEventListener('keydown', e => {
    if (!editor || e.isComposing || e.target.closest('dialog,.doc-link-dialog')) return;
    if ((e.metaKey || e.ctrlKey) && e.shiftKey && e.key === 'Enter') { e.preventDefault(); e.stopPropagation(); toggleFocus(); editor.focus(); }
  }, true);
  root.addEventListener('keydown', e => { if (focusMode && e.key === 'Escape' && !e.defaultPrevented && !e.target.closest('dialog,.doc-link-dialog')) { e.preventDefault(); toggleFocus(); editor?.focus(); } });
  const organising = window.EpochNotesOrganise?.workspace({ root, sidebar, search, api, report: result, newDoc, prepare: async () => !leaving && !switching && (!editor || await editor.flush()), state: () => ({ folderId }), created: async doc => { await refresh(); await open(doc.id); } });
  // The panel's own header names it, so the Notes menu joins the create buttons instead of an otherwise empty row.
  if (panel) { const row = sidebar.querySelector('.notes-create-actions'); if (row) { row.append(more); heading.remove(); } }
  function layout() { if (panel) { root.classList.toggle('notes-reading', !!selected); sidebar.hidden = !!selected; resize.hidden = toggle.hidden = true; back.hidden = inTab.hidden = !selected; return; } root.style.setProperty('--sidebar-width', prefs.width + 'px'); root.classList.toggle('sidebar-hidden', prefs.sidebarHidden); sidebar.hidden = resize.hidden = prefs.sidebarHidden; toggle.setAttribute('aria-expanded', String(!prefs.sidebarHidden)); resize.setAttribute('aria-valuenow', String(prefs.width)); }
  async function refresh() {
    const version = ++seq, [r, w] = await Promise.all([api.list(), api.workspace()]); if (version !== seq) return;
    if (!r?.ok || !w?.ok) {
      const failure = !r?.ok ? r : w;
      if (prefs) return result(failure);
      const status = node('p', 'doc-status', failure?.message || 'Notes could not be loaded');
      status.setAttribute('role', 'status');
      root.replaceChildren(status);
      return false;
    }
    docs = r.docs; folders = w.folders; prefs = w.preferences;
    if (folderId && !folders.some(f => f.id === folderId)) folderId = null;
    if (selected && focusKey === 'doc:' + selected) folderId = docs.find(d => d.id === selected)?.folderId ?? null;
    empty.firstChild.hidden = docs.length >= 1000;
    if (selected && !docs.some(d => d.id === selected)) { if (editor && !await editor.dispose()) return; editor = window.docsEditor = null; selected = null; pane.replaceChildren(empty); empty.hidden = false; document.title = 'Notes'; setURL(null); }
    organising?.refresh(docs);
    meetings.hidden = w.canMeetings === false; layout(); paintTree();
    return true;
  }
  function setURL(id) { const url = new URL(location.href); id ? url.searchParams.set('id', id) : url.searchParams.delete('id'); try { history.replaceState(null, '', url.href); } catch (error) { if (error.name !== 'SecurityError') throw error; } }
  function open(id) {
    if (switching || leaving || selected === id) return Promise.resolve();
    if (!docs.some(d => d.id === id)) { showToast('Doc not found'); return Promise.resolve(); }
    { const drawing = docs.find(d => d.id === id).drawing; if (drawing) return api.drawingOpen(drawing).then(result); } // 159: a drawing opens in its own tab
    switching = true; opening = (async () => { try {
      if (editor && !await editor.dispose()) return;
      selected = null; const host = node('div', 'notes-document'); pane.replaceChildren(host); empty.hidden = true;
      editor = window.docsEditor = window.EpochDocs.mount(host, api, { focusMode: toggleFocus, open: async id => { await refresh(); return open(id); }, removed: (id, undo) => { showToast('Deleted', undo ? () => api.undo(undo) : null); refresh(); } });
      if (!await editor.load(id)) { await editor.dispose(); editor = window.docsEditor = null; pane.replaceChildren(empty); empty.hidden = false; return; }
      editor.freeze?.(leaving);
      selected = id; folderId = docs.find(d => d.id === id)?.folderId ?? null;
      let parent = folders.find(f => f.id === folderId); const expanded = new Set(); while (parent) { expanded.add(parent.id); parent = folders.find(f => f.id === parent.parentId); }
      if (prefs.collapsed.some(id => expanded.has(id))) await savePrefs({ collapsed: prefs.collapsed.filter(id => !expanded.has(id)) });
      focusKey = 'doc:' + id; setURL(id); layout(); paintTree(); if (panel) back.focus();
    } finally { switching = false; } })(); return opening;
  }
  async function newDoc(parent = folderId) {
    if (leaving || switching || editor && !await editor.flush()) return;
    const r = await api.create({ title: 'Untitled', markdown: '', folderId: parent }); if (!result(r)) return;
    await refresh(); if (leaving) return; await open(r.doc.id); if (!editor || selected !== r.doc.id) return; document.querySelector('.notes-document .doc-title')?.focus();
  }
  function form(title, control, submit) {
    const dialog = node('dialog', 'doc-confirm notes-dialog'), h = node('h2', '', title), form = node('form'), actions = node('div', 'notes-dialog-actions'), error = node('p', 'doc-status');
    const previous = document.activeElement;
    // Chromium queues close events; remove now so a later form cannot hit a stale dialog or lose focus to it.
    const close = () => { dialog.onclose = null; dialog.close(); dialog.remove(); if (previous?.isConnected) previous.focus(); };
    control.setAttribute('aria-label', title); const cancel = button('Cancel', close), save = button(title, null); save.type = 'submit';
    actions.append(cancel, save); form.append(control, error, actions); dialog.append(h, form); root.append(dialog);
    form.onsubmit = async e => { e.preventDefault(); save.disabled = true; try { const r = await submit(control.value); if (r?.ok === false) { error.textContent = r.message || 'Could not save'; return; } close(); await refresh(); } finally { save.disabled = false; } };
    dialog.onclose = close; dialog.oncancel = e => { e.preventDefault(); close(); }; dialog.showModal(); control.focus(); control.select?.();
  }
  function newFolder(parent = folderId) { const input = node('input'); input.maxLength = 100; form('New folder', input, name => api.folderCreate({ name, parentId: parent })); }
  function rename(item) {
    const input = node('input'); input.maxLength = item.kind === 'folder' ? 100 : 200; input.value = item.name || item.title;
    form('Rename', input, async name => {
      if (item.kind === 'folder') return api.folderUpdate({ id: item.id, name });
      if (selected === item.id && editor && !await editor.flush()) return { ok: false, message: 'Doc could not be saved' };
      const r = await api.get(item.id); return r.ok ? api.update({ id: item.id, title: name, expected: r.doc.updatedAt }) : r;
    });
  }
  function descendant(id, parentId) { let f = folders.find(f => f.id === parentId); while (f) { if (f.id === id) return true; f = folders.find(p => p.id === f.parentId); } return false; }
  function movePicker(item) {
    const select = node('select'), option = (value, text) => { const o = node('option', '', text); o.value = value ?? ''; select.append(o); };
    option(null, item.kind === 'folder' ? 'Notes' : 'Unsorted');
    const height = item.kind === 'folder' ? Math.max(...folders.filter(f => descendant(item.id, f.id)).map(f => depthOf(f.id) - depthOf(item.id) + 1)) : 0;
    for (const f of folders.filter(f => item.kind !== 'folder' || !descendant(item.id, f.id) && depthOf(f.id) + height <= 8).sort((a, b) => pathOf(a.id).localeCompare(pathOf(b.id)))) option(f.id, pathOf(f.id));
    select.value = (item.kind === 'folder' ? item.parentId : item.folderId) ?? '';
    form('Move to…', select, value => move(item, value || null));
  }
  async function move(item, parent) {
    const previous = item.kind === 'folder' ? item.parentId : item.folderId;
    const r = item.kind === 'folder' ? await api.folderUpdate({ id: item.id, parentId: parent }) : await api.move({ id: item.id, folderId: parent });
    if (r.ok) { if (parent) await savePrefs({ collapsed: prefs.collapsed.filter(id => id !== parent) }); showToast('Moved', () => item.kind === 'folder' ? api.folderUpdate({ id: item.id, parentId: previous, expectedPlacement: r.folder.placementVersion }) : api.move({ id: item.id, folderId: previous, expectedFolder: parent, expectedPlacement: r.doc.placementVersion })); await refresh(); } return r;
  }
  async function remove(item) {
    if (item.kind === 'doc' && selected === item.id && editor) { if (!await editor.flush()) return; await api.lock(item.id, false); }
    const r = item.kind === 'folder' ? await api.folderDelete(item.id) : await api.remove(item.id, selected === item.id && editor ? editor.updatedAt : item.updatedAt);
    if (result(r)) { showToast('Deleted', r.undo ? () => api.undo(r.undo) : null); await refresh(); }
  }
  let popup;
  function menu(e, item, workspace = false) {
    e.preventDefault(); e.stopPropagation(); popup?.remove(); const previous = document.activeElement;
    popup = node('div', 'notes-menu'); popup.setAttribute('popover', 'auto'); popup.setAttribute('role', 'menu'); root.append(popup);
    const add = (text, action, checked) => { const b = button(text, () => { popup.hidePopover(); action(); }); b.setAttribute('role', checked === undefined ? 'menuitem' : 'menuitemcheckbox'); if (checked !== undefined) b.setAttribute('aria-checked', String(checked)); popup.append(b); };
    const parent = item?.kind === 'folder' ? item.id : item?.kind === 'doc' ? item.folderId : folderId;
    if (docs.length < 1000) { add('New note', () => newDoc(parent)); if (api.drawingNew) add('Canvas', async () => { if (result(await api.drawingNew(parent))) await refresh(); }); } if (folders.length < 500 && depthOf(parent) < 8) add('New folder', () => newFolder(parent));
    if (item?.kind === 'doc') add(item.pinned ? 'Unpin' : 'Pin', async () => { if (!await (editor?.flush() ?? true)) return; result(await api.pin(item.id, !item.pinned)); });
    if (item?.id) { add('Rename', () => rename(item)); add('Move to…', () => movePicker(item)); add('Delete', () => remove(item)); }
    if (workspace) { if (selected) add('Focus mode', toggleFocus, focusMode); add('Updated time', () => savePrefs({ sort: 'updated' }), prefs.sort === 'updated'); add('Manual order', () => savePrefs({ sort: 'manual' }), prefs.sort === 'manual'); }
    popup.onkeydown = event => { const rows = [...popup.children], index = rows.indexOf(document.activeElement); if (['ArrowDown', 'ArrowUp', 'Home', 'End'].includes(event.key)) { event.preventDefault(); rows[event.key === 'Home' ? 0 : event.key === 'End' ? rows.length - 1 : (index + (event.key === 'ArrowUp' ? -1 : 1) + rows.length) % rows.length].focus(); } if (event.key === 'Escape') previous?.focus(); };
    popup.showPopover(); const box = e.currentTarget.getBoundingClientRect(); popup.style.left = Math.max(8, Math.min(e.type === 'contextmenu' ? e.clientX : box.left, innerWidth - popup.offsetWidth - 8)) + 'px'; popup.style.top = Math.max(8, Math.min(e.type === 'contextmenu' ? e.clientY : box.bottom + 4, innerHeight - popup.offsetHeight - 8)) + 'px'; popup.firstChild.focus();
  }
  function paintTree() {
    const focused = tree.contains(document.activeElement), query = search.value.trim().toLowerCase(); tree.replaceChildren();
    const shown = new Set(), matches = docs.filter(d => query.startsWith('#') ? d.tags?.includes(query.slice(1)) : d.title.toLowerCase().includes(query));
    if (query && !query.startsWith('#')) for (const f of folders) if (f.name.toLowerCase().includes(query)) { let parent = f; while (parent) { shown.add(parent.id); parent = folders.find(p => p.id === parent.parentId); } for (const d of docs) if (d.folderId === f.id && !matches.includes(d)) matches.push(d); }
    for (const d of matches) { let f = folders.find(f => f.id === d.folderId); while (f) { shown.add(f.id); f = folders.find(p => p.id === f.parentId); } }
    function row(item, level, parentKey) {
      const key = item.kind === 'unsorted' ? 'unsorted' : item.kind === 'pinned' ? 'pinned' : (parentKey === 'pinned' ? 'pin:' : item.kind + ':') + item.id, r = node('div', 'notes-tree-row'), label = node('span', 'notes-tree-label', item.name || item.title || (item.kind === 'pinned' ? 'Pinned' : 'Unsorted'));
      r.dataset.key = key; r.dataset.kind = item.kind; if (item.id) r.dataset.id = item.id; if (parentKey) r.dataset.parent = parentKey;
      r.style.setProperty('--level', level); r.setAttribute('role', 'treeitem'); r.setAttribute('aria-level', String(level + 1)); r.setAttribute('aria-label', label.textContent); r.tabIndex = key === focusKey ? 0 : -1;
      r.setAttribute('aria-selected', String(item.kind === 'doc' ? selected === item.id : focusKey === key && folderId === (item.id ?? null)));
      if (item.kind === 'folder') { const collapsed = !query && prefs.collapsed.includes(item.id); r.setAttribute('aria-expanded', String(!collapsed)); const chevron = node('span', 'notes-chevron', collapsed ? '+' : '−'); chevron.setAttribute('aria-hidden', 'true'); r.append(chevron); }
      else { const chevron = node('span', 'notes-chevron'); if (item.drawing) chevron.innerHTML = '<svg aria-hidden="true" width="10" height="10" viewBox="0 0 12 12"><path d="M6 1.5 10.5 6 6 10.5 1.5 6Z" fill="none" stroke="currentColor" stroke-width="1.3"/></svg>'; r.append(chevron); }
      r.append(label); if (item.kind === 'unsorted') r.append(node('span', 'notes-count', String(docs.filter(d => !d.folderId).length)));
      const choose = () => { focusKey = key; if (item.kind === 'doc') open(item.id); else if (item.kind !== 'pinned') { folderId = item.id ?? null; if (item.kind === 'folder') savePrefs({ collapsed: prefs.collapsed.includes(item.id) ? prefs.collapsed.filter(id => id !== item.id) : [...prefs.collapsed, item.id] }); } };
      r.onclick = choose; r.onfocus = () => { focusKey = key; for (const n of tree.children) n.tabIndex = n === r ? 0 : -1; }; r.oncontextmenu = e => { r.focus(); folderId = item.kind === 'doc' ? item.folderId : item.id ?? null; menu(e, item); };
      r.onkeydown = e => {
        const rows = [...tree.children], at = rows.indexOf(r), expanded = r.getAttribute('aria-expanded');
        if (['ArrowDown', 'ArrowUp', 'Home', 'End'].includes(e.key)) { e.preventDefault(); rows[e.key === 'Home' ? 0 : e.key === 'End' ? rows.length - 1 : Math.max(0, Math.min(rows.length - 1, at + (e.key === 'ArrowUp' ? -1 : 1)))].focus(); }
        else if (e.key === 'ArrowRight') { e.preventDefault(); if (expanded === 'false') choose(); else if (rows[at + 1]?.dataset.parent === key) rows[at + 1].focus(); }
        else if (e.key === 'ArrowLeft') { e.preventDefault(); if (expanded === 'true') choose(); else rows.find(n => n.dataset.key === parentKey)?.focus(); }
        else if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); choose(); }
        else if (e.key === 'F2' && item.id) { e.preventDefault(); rename(item); }
        else if (e.key === 'ContextMenu' || e.key === 'F10' && e.shiftKey) { e.preventDefault(); menu(e, item); }
      };
      if (item.id && parentKey !== 'pinned') { r.draggable = true; r.ondragstart = e => { e.dataTransfer.setData('application/x-epoch-note', JSON.stringify({ kind: item.kind, id: item.id })); e.dataTransfer.effectAllowed = 'move'; }; }
      r.ondragover = e => { if (e.dataTransfer.types.includes('application/x-epoch-note')) { e.preventDefault(); r.classList.add('drop-target'); } }; r.ondragleave = () => r.classList.remove('drop-target');
      r.ondrop = async e => {
        if (item.kind === 'pinned' || parentKey === 'pinned') return;
        e.preventDefault(); e.stopPropagation(); r.classList.remove('drop-target'); let data; try { data = JSON.parse(e.dataTransfer.getData('application/x-epoch-note')); } catch { return; }
        const source = data.kind === 'doc' ? docs.find(d => d.id === data.id) : data.kind === 'folder' ? folders.find(f => f.id === data.id) : null; if (!source || source.id === item.id) return;
        const dragged = { ...source, kind: data.kind }, parent = item.kind === 'doc' ? item.folderId : item.id ?? null;
        if (data.kind === 'folder' && descendant(source.id, parent)) return;
        if (item.kind === 'doc' && data.kind === 'doc' && prefs.sort === 'manual') {
          const siblings = docs.filter(d => d.folderId === parent && d.id !== source.id).sort((a, b) => a.order - b.order); siblings.splice(siblings.findIndex(d => d.id === item.id), 0, source);
          result(await api.reorder({ kind: 'doc', parentId: parent, ids: siblings.map(d => d.id) }));
        } else if (item.kind === 'folder' && data.kind === 'folder' && e.shiftKey) {
          const siblings = folders.filter(f => f.parentId === item.parentId && f.id !== source.id).sort((a, b) => a.order - b.order); siblings.splice(siblings.findIndex(f => f.id === item.id), 0, source);
          result(await api.reorder({ kind: 'folder', parentId: item.parentId, ids: siblings.map(f => f.id) }));
        } else result(await move(dragged, parent));
      };
      tree.append(r); return key;
    }
    const pins = matches.filter(d => d.pinned); if (pins.length) { row({ kind: 'pinned' }, 0); for (const d of pins) row({ ...d, kind: 'doc' }, 1, 'pinned'); }
    const unsorted = row({ kind: 'unsorted' }, 0);
    const sortedDocs = parent => matches.filter(d => d.folderId === parent).sort((a, b) => prefs.sort === 'manual' ? a.order - b.order : b.updatedAt - a.updatedAt);
    for (const d of sortedDocs(null)) row({ ...d, kind: 'doc' }, 1, unsorted);
    function branch(parent, level, parentKey) {
      for (const f of folders.filter(f => f.parentId === parent && (!query || shown.has(f.id))).sort((a, b) => a.order - b.order || a.name.localeCompare(b.name))) {
        const key = row({ ...f, kind: 'folder' }, level, parentKey); if (!query && prefs.collapsed.includes(f.id)) continue;
        branch(f.id, level + 1, key); for (const d of sortedDocs(f.id)) row({ ...d, kind: 'doc' }, level + 1, key);
      }
    }
    branch(null, 0); if (![...tree.children].some(r => r.tabIndex === 0)) { focusKey = 'unsorted'; tree.firstChild.tabIndex = 0; }
    if (focused) [...tree.children].find(r => r.dataset.key === focusKey)?.focus();
  }
  search.oninput = paintTree; tree.oncontextmenu = e => { if (e.target === tree) menu(e, null); };
  resize.tabIndex = 0; resize.setAttribute('role', 'separator'); resize.setAttribute('aria-label', 'Sidebar width'); resize.setAttribute('aria-orientation', 'vertical'); resize.setAttribute('aria-valuemin', '200'); resize.setAttribute('aria-valuemax', '420');
  resize.onpointerdown = e => { resize.setPointerCapture(e.pointerId); };
  resize.onpointermove = e => { if (!resize.hasPointerCapture(e.pointerId)) return; const width = Math.round(Math.min(420, Math.max(200, e.clientX - root.getBoundingClientRect().left))); root.style.setProperty('--sidebar-width', width + 'px'); resize.setAttribute('aria-valuenow', String(width)); };
  resize.onpointerup = e => { resize.releasePointerCapture(e.pointerId); savePrefs({ width: parseInt(root.style.getPropertyValue('--sidebar-width')) }); };
  resize.onkeydown = e => { if (['ArrowLeft', 'ArrowRight', 'Home', 'End'].includes(e.key)) { e.preventDefault(); savePrefs({ width: e.key === 'Home' ? 200 : e.key === 'End' ? 420 : Math.min(420, Math.max(200, prefs.width + (e.key === 'ArrowLeft' ? -16 : 16))) }); } };
  window.EpochDocs.guard({ freeze(value) { leaving = value; root.inert = value; }, pending: () => switching, async flush() { if (opening) await opening; return editor ? editor.flush() : true; } });
  window.EpochNotesPanel = { openInTab: async () => { if (leaving || switching) return; if (editor && !await editor.flush()) return; api.open(selected || null); } };
  if (panel && window.epoch?.on) {
    window.epoch.on('docs:panel-open-tab', () => window.EpochNotesPanel.openInTab());
    window.epoch.on('docs:panel-leave', async () => {
      const saved = leaving || await window.EpochDocs.leave();
      window.epoch.invoke(saved ? 'docs:panel-ready-to-close' : 'docs:panel-stay', {}).catch(() => {});
    });
  }
  if (panel) root.addEventListener('keydown', e => { if (e.key === 'Escape' && selected && !e.defaultPrevented && !e.target.closest?.('dialog, [popover]') && !editor?.pending()) { e.preventDefault(); back.onclick(); } });
  if (!await refresh()) return;
  api.onChange(async event => { await refresh(); if (event.filed) showToast('Filed in ' + event.folder, () => api.move({ id: event.id, folderId: event.previous, expectedFolder: event.filed, expectedPlacement: event.placementVersion })); });
  const id = new URL(location.href).searchParams.get('id'); if (id) await open(id);
})();
