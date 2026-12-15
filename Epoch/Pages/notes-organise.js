/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Shared owner controls for Notes organisation; all persisted changes cross the Docs boundary.
'use strict';
(function() {
  const node = (tag, cls, text) => { const n = document.createElement(tag); if (cls) n.className = cls; if (text !== undefined) n.textContent = text; return n; };
  const button = (text, fn) => { const b = node('button', 'doc-button', text); b.type = 'button'; b.onclick = fn; return b; };
  function dialog(root, title) {
    const d = node('dialog', 'doc-confirm notes-organise-dialog'), previous = document.activeElement;
    const body = node('div', 'notes-organise-body'), close = () => { d.onclose = null; d.close(); d.remove(); if (previous?.isConnected) previous.focus(); };
    d.append(node('h2', '', title), body, button('Close', close)); root.append(d); d.oncancel = e => { e.preventDefault(); close(); }; d.onclose = close; d.showModal();
    return { body, close, d };
  }
  function confirm(root, title, run, report) {
    const view = dialog(root, title); view.d.lastChild.textContent = 'Cancel';
    const yes = button(title, async () => { yes.disabled = true; try { const r = await run(); if (report(r)) view.close(); } finally { yes.disabled = false; } }); view.body.append(yes); view.d.lastChild.focus();
  }
  async function templates({ root, api, folderId, created, report, refresh = () => {}, prepare = async () => true }) {
    const r = await api.templates(); if (!report(r)) return;
    const view = dialog(root, 'New from template');
    for (const t of r.templates) {
      const row = node('div', 'notes-organise-row');
      row.append(button(t.title, async () => { if (!await prepare()) return; const r = await api.templateCreate(t.id, folderId); if (!report(r)) return; view.close(); await created(r.doc); }));
      if (!t.builtin) {
        row.append(button('Rename', () => {
          const edit = dialog(root, 'Rename template'), input = node('input'); input.value = t.title; input.maxLength = 200; input.setAttribute('aria-label', 'Template name');
          const form = node('form'); form.append(input, button('Rename', async () => { if (report(await api.templateRename(t.id, input.value))) { edit.close(); view.close(); templates({ root, api, folderId, created, report, refresh, prepare }); } }));
          form.onsubmit = e => { e.preventDefault(); form.lastChild.click(); }; edit.body.append(form); input.focus(); input.select();
        }), button('Delete', () => confirm(root, 'Delete template', async () => { const r = await api.templateDelete(t.id); if (r.ok) { row.remove(); refresh(); } return r; }, report)));
      }
      view.body.append(row);
    }
  }
  function workspace({ root, sidebar, search, api, report, newDoc, state, created, prepare }) {
    const actions = node('div', 'notes-create-actions'), tags = node('div', 'notes-tags'); tags.setAttribute('aria-label', 'Tags');
    const create = button('New note', () => newDoc()), from = button('New from template', () => templates({ root, api, report, folderId: state().folderId, created, prepare })); actions.append(create, from); search.after(actions); sidebar.append(tags);
    search.addEventListener('input', () => { for (const b of tags.children) b.setAttribute('aria-pressed', String(search.value.toLowerCase() === b.textContent)); });
    const trashButton = button('Trash', openTrash); trashButton.classList.add('notes-trash'); sidebar.append(trashButton);
    let trashView, version = 0;
    async function paintTrash() {
      const v = ++version, r = await api.trash(); if (!report(r) || v !== version || !trashView?.d.isConnected) return;
      const body = trashView.body; body.replaceChildren();
      if (r.docs.length) body.append(button('Empty trash', () => confirm(root, 'Empty trash', () => api.emptyTrash(), report)));
      for (const d of r.docs) { const row = node('div', 'notes-organise-row'); row.append(node('span', '', d.title), button('Restore', async () => { report(await api.trashRestore(d.id)); }), button('Delete forever', () => confirm(root, 'Delete forever', () => api.hardDelete(d.id), report))); body.append(row); }
    }
    async function openTrash() { trashView?.close(); trashView = dialog(root, 'Trash'); await paintTrash(); }
    return {
      async refresh(docs) {
        create.hidden = from.hidden = docs.length >= 1000;
        const r = await api.tags(); if (r.ok) { tags.replaceChildren(); for (const { tag, count } of r.tags) { const b = button('#' + tag, () => { search.value = '#' + tag; search.oninput(); for (const item of tags.children) item.setAttribute('aria-pressed', String(item === b)); }); b.title = String(count); b.setAttribute('aria-pressed', String(search.value.toLowerCase() === '#' + tag)); tags.append(b); } tags.hidden = !r.tags.length; }
        if (trashView?.d.isConnected) await paintTrash();
      }
    };
  }
  function editor({ root, bar, api, current, flush, report, open, titles, focusMode, exportItems }) {
    const backlinks = node('section', 'notes-backlinks'); backlinks.hidden = true; root.append(backlinks); let version = 0;
    const menu = node('div', 'notes-menu doc-more-menu doc-export-menu'); menu.setAttribute('popover', 'auto'); menu.setAttribute('role', 'menu'); root.append(menu);
    const more = button('More', () => {
      menu.replaceChildren(); const d = current(); if (!d) return;
      if (focusMode) menu.append(button('Focus mode', () => { menu.hidePopover(); focusMode(); }));
      if (api.pin) menu.append(button(d.pinned ? 'Unpin' : 'Pin', async () => { menu.hidePopover(); if (await flush()) report(await api.pin(d.id, !d.pinned)); }));
      if (api.templateSave) menu.append(button('Save as template', async () => { menu.hidePopover(); if (await flush()) report(await api.templateSave(d.id)); }));
      exportItems?.((label, fn) => menu.append(button(label, () => { menu.hidePopover(); return fn(); })));
      if (!menu.childNodes.length) return; for (const item of menu.children) item.setAttribute('role', 'menuitem'); menu.showPopover(); const r = more.getBoundingClientRect(); menu.style.left = Math.max(8, Math.min(r.left, innerWidth - menu.offsetWidth - 8)) + 'px'; menu.style.top = Math.max(8, Math.min(r.bottom + 4, innerHeight - menu.offsetHeight - 8)) + 'px'; menu.firstChild.focus();
    });
    if (focusMode || api.pin || api.templateSave || exportItems) bar.append(more);
    menu.onkeydown = e => { const rows = [...menu.children], i = rows.indexOf(document.activeElement); if (['ArrowDown', 'ArrowUp'].includes(e.key)) { e.preventDefault(); rows[(i + (e.key === 'ArrowUp' ? -1 : 1) + rows.length) % rows.length]?.focus(); } if (e.key === 'Escape') more.focus(); };
    return {
      freeze() { if (menu.matches(':popover-open')) menu.hidePopover(); },
      async refresh() { const d = current(), v = ++version; if (!d || !api.linkedFrom) return; const r = await api.linkedFrom(d.id); if (v !== version || !root.isConnected) return; backlinks.replaceChildren(); backlinks.hidden = !r.ok || !r.docs.length; if (r.ok && r.docs.length) { backlinks.append(node('h2', '', 'Linked from')); for (const item of r.docs) backlinks.append(button(item.title, () => open(item.id))); } },
      async link(title) {
        const d = window.EpochNotesSyntax.resolveTitle(titles(), title); if (d) { if (await flush()) open(d.id); return; }
        const view = dialog(root, title); view.body.append(button('Create note', async () => { if (!await flush()) return; const r = await api.create({ title, markdown: '' }); if (report(r)) { view.close(); await open(r.doc.id); } }));
      },
      dispose() { version++; menu.remove(); backlinks.remove(); }
    };
  }
  window.EpochNotesOrganise = { workspace, editor };
})();
