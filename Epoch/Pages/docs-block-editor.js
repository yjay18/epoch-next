/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// One contenteditable document with lossless Markdown blocks; no HTML insertion or remote media.
'use strict';
(function() {
  const M = window.EpochDocsBlocks; let nextEditorId = 0;
  window.EpochDocsBlockEditor = { mount(root, { change, link, docExists, history, imageRead, imagePaste, drawing, imageError = () => {}, pendingChange = () => {}, noteTitles = () => [], noteLink = () => {}, breakGroup = () => {} }) {
    let model = M.parse(''), frozen = false, composing = false, menuIndex = 0, menuBlock = -1, menuRemainder = '', menuSelection = '', choices = [], lastSelection, restoringSelection = false;
    let wikiChoice = null;
    const dirtyNodes = new Set(), rendered = new Map(); let popover, importing;
    const el = (tag, cls, text) => { const n = document.createElement(tag); if (cls) n.className = cls; if (text !== undefined) n.textContent = text; return n; };
    root.contentEditable = 'true'; root.spellcheck = true; root.setAttribute('role', 'textbox'); root.setAttribute('aria-multiline', 'true'); root.setAttribute('aria-label', 'Doc body');
    const editorId = 'doc-block-editor-' + (++nextEditorId);
    const menu = el('div', 'doc-slash'); menu.id = editorId + '-menu'; root.setAttribute('aria-controls', menu.id); menu.hidden = true; menu.contentEditable = 'false'; menu.setAttribute('role', 'listbox'); menu.setAttribute('aria-label', 'Insert block'); root.after(menu);
    const types = [
      ['Paragraph', { type: 'paragraph', text: '' }], ['Heading 1', { type: 'heading', level: 1, text: '' }], ['Heading 2', { type: 'heading', level: 2, text: '' }], ['Heading 3', { type: 'heading', level: 3, text: '' }],
      ['Bulleted list', { type: 'list', marker: '-', indent: 0, text: '' }], ['Numbered list', { type: 'list', marker: '1.', indent: 0, text: '' }], ['Task list', { type: 'task', marker: '-', indent: 0, checked: false, text: '' }],
      ['Quote', { type: 'quote', text: '' }], ['Code block', { type: 'code', language: '', text: '' }], ['Horizontal rule', { type: 'rule', text: '' }], ['Table', { type: 'table', rows: [['', ''], ['', '']], align: ['---', '---'] }], ['Raw Markdown', { type: 'raw', text: '' }]
    ];
    if (drawing) types.push(['Drawing', { type: 'image', text: '' }]);
    function inline(target, text, mapOffsets = []) {
      const fragment = window.EpochChatMarkdown.render(text, { notesSyntax: window.EpochNotesSyntax, inlineOnly: true, editor: true, mapOffsets, docExists, link: (label, url) => { const a = el('a', 'link', label); a.href = url; return a; } });
      for (const br of fragment.querySelectorAll('br')) br.replaceWith(document.createTextNode('\n'));
      target.append(fragment);
      if (!target.childNodes.length) target.append(el('br'));
    }
    function control(tag, label, fn) {
      const b = el(tag, 'doc-block-control', label); b.type = 'button'; b.contentEditable = 'false'; b.dataset.editorControl = ''; b.setAttribute('aria-label', label); b.onmousedown = e => e.preventDefault(); b.onclick = e => { e.preventDefault(); if (!frozen) fn(); }; return b;
    }
    const sameDOM = (a, b) => a.nodeType === b.nodeType && a.tagName === b.tagName && (a.nodeType === 3 ? a.textContent === b.textContent : a.getAttribute('href') === b.getAttribute('href') && a.className === b.className && a.dataset?.noteTitle === b.dataset?.noteTitle && a.childNodes.length === b.childNodes.length && Array.from(a.childNodes).every((n, i) => sameDOM(n, b.childNodes[i])));
    function leaf(n) { return n?.querySelector('[data-leaf]') || n; }
    const images = new Map(); // a stored image never changes: one read per image, not one per render (156)
    const drawId = t => t.startsWith('epoch-draw:') ? t.slice(11) : t.startsWith('dot-draw:') ? t.slice(9) : null;
    function renderBlock(b, i, mapOffsets = []) {
        let n;
        const did = b.type === 'image' ? drawId(b.text) : null, draw = did !== null;
        if (b.type === 'image' && (draw ? drawing : imageRead)) {
          n = el('figure', draw ? 'doc-image doc-drawing' : 'doc-image'); n.contentEditable = 'false'; n.tabIndex = 0; n.setAttribute('aria-label', draw ? 'Drawing' : 'Image');
          if (draw) n.ondblclick = e => { e.preventDefault(); drawing.open(did); };
          const img = el('img'); img.alt = ''; img.draggable = false; n.append(img);
          n.onclick = e => { e.preventDefault(); const range = document.createRange(); range.selectNode(n); const s = window.getSelection(); s.removeAllRanges(); s.addRange(range); n.focus(); };
          if (!images.has(b.text)) images.set(b.text, Promise.resolve(draw ? drawing.read(did) : imageRead(b.text)).then(r => { if (r?.ok && (draw && r.url === null || /^data:image\/(?:png|jpeg|gif|webp);base64,/.test(r.url))) return r.url; throw Error('Image unavailable'); }));
          images.get(b.text).then(url => { if (url) img.src = url; else n.dataset.empty = 'true'; }, () => { images.delete(b.text); img.alt = draw ? 'Drawing unavailable' : 'Image unavailable'; });
        }
        else if (b.type === 'image') { n = el('p', 'doc-raw', M.format(b)); }
        else if (b.type === 'heading') { n = el('h' + b.level, 'h'); inline(n, b.text, mapOffsets); }
        else if (b.type === 'quote') { n = el('blockquote'); inline(n, b.text, mapOffsets); }
        else if (b.type === 'list' || b.type === 'task') {
          n = el('li', b.type === 'task' ? 'task-item' : ''); n.dataset.indent = b.indent || 0;
          const item = n;
          if (b.type === 'task') {
            const box = el('input'); box.type = 'checkbox'; box.checked = b.checked; box.contentEditable = 'false'; box.dataset.editorControl = ''; box.setAttribute('aria-label', 'Task complete'); box.disabled = frozen;
            box.onchange = () => { if (frozen) return; b.checked = box.checked; commit(selection(), 'checkbox'); }; item.append(box);
          }
          const label = el('span'); label.dataset.leaf = ''; inline(label, b.text, mapOffsets); item.append(label);
        } else if (b.type === 'code') {
          n = el('div', 'code doc-code'); const label = control('button', b.language || 'Code', () => language(Number(n.dataset.block))); label.className += ' doc-language'; const pre = el('pre'), code = el('code', '', b.text); code.dataset.leaf = ''; if (!b.text) code.append(el('br')); pre.append(code); n.append(label, pre);
        } else if (b.type === 'rule') {
          n = el('div', 'doc-rule'); n.append(el('hr')); n.setAttribute('aria-label', 'Horizontal rule');
        } else if (b.type === 'table') {
          n = el('div', 'markdown-table doc-table'); const table = el('table'), head = el('thead'), body = el('tbody');
          b.rows.forEach((row, r) => { const tr = el('tr'); row.forEach((text, c) => { const cell = el(r ? 'td' : 'th'); cell.dataset.row = r; cell.dataset.col = c; cell.setAttribute('aria-label', 'Row ' + (r + 1) + ', column ' + (c + 1)); if (!r) cell.setAttribute('scope', 'col'); const align = b.align[c]; cell.className = 'align-' + (align.startsWith(':') ? align.endsWith(':') ? 'center' : 'left' : align.endsWith(':') ? 'right' : 'left'); inline(cell, text.replace(/\\\|/g, '|')); tr.append(cell); }); (r ? body : head).append(tr); });
          table.append(head, body); const tools = el('div', 'doc-table-tools'); tools.contentEditable = 'false'; tools.dataset.editorControl = '';
          tools.append(control('button', 'Add row', () => { sync(); b.rows.push(b.rows[0].map(() => '')); commit({ block: Number(n.dataset.block), row: b.rows.length - 1, col: 0, offset: 0 }, 'table'); }));
          if (b.align.length < 64) tools.append(control('button', 'Add column', () => { sync(); b.rows.forEach(r => r.push('')); b.align.push('---'); commit({ block: Number(n.dataset.block), row: 0, col: b.align.length - 1, offset: 0 }, 'table'); })); n.append(table, tools);
        } else { n = el('p', b.type === 'raw' ? 'doc-raw' : ''); if (b.type === 'raw') { n.textContent = b.text; if (!b.text) n.append(el('br')); } else inline(n, b.text, mapOffsets); }
        n.dataset.block = i; n.dataset.type = b.type; return n;
    }
    function render(selection) {
      closeMenu(); const nodes = [], lists = [], previous = new Map(rendered); rendered.clear();
      model.blocks.forEach((b, i) => {
        const old = previous.get(b), signature = M.signature(b);
        const n = old && old.signature === signature ? old.node : renderBlock(b, i);
        n.dataset.block = i; rendered.set(b, { node: n, signature });
        for (const child of Array.from(n.children)) if (child.classList.contains('doc-list')) child.remove();
        if (b.type === 'list' || b.type === 'task') {
          const indent = b.indent || 0, ordered = /^\d/.test(b.marker);
          while (lists.length && (lists.at(-1).indent > indent || (lists.at(-1).indent === indent && lists.at(-1).ordered !== ordered))) lists.pop();
          if (!lists.length || lists.at(-1).indent < indent) {
            const group = el(ordered ? 'ol' : 'ul', 'doc-list'); if (ordered) group.start = parseInt(b.marker, 10);
            if (lists.length) lists.at(-1).last.append(group); else { group.style.marginLeft = indent * 7 + 'px'; nodes.push(group); }
            lists.push({ indent, ordered, group });
          }
          lists.at(-1).group.append(n); lists.at(-1).last = n;
        } else { lists.length = 0; nodes.push(n); }
      });
      if (!nodes.length) { const p = el('p'); p.dataset.block = 0; p.dataset.type = 'paragraph'; p.append(el('br')); nodes.push(p); }
      root.replaceChildren(...nodes);
      dirtyNodes.clear();
      if (selection) restore(selection);
    }
    function location(node, offset) {
      if (node === root || (['UL', 'OL'].includes(node?.tagName) && node.dataset.block === undefined)) {
        const atEnd = offset >= node.childNodes.length;
        for (let i = Math.min(offset, node.childNodes.length - 1); i >= 0 && i < node.childNodes.length; i += atEnd ? -1 : 1) {
          const container = node.childNodes[i], candidates = [container, ...container.querySelectorAll?.('[data-block]') || []].filter(n => n.dataset?.block !== undefined);
          const n = atEnd ? candidates.at(-1) : candidates[0];
          if (n) return { block: Number(n.dataset.block), offset: atEnd ? leaf(n).textContent.length : 0 };
        }
        return null;
      }
      const element = node?.nodeType === 3 ? node.parentElement : node;
      const block = element?.closest?.('[data-block]'); if (!block || !root.contains(block)) return null;
      const cell = element.closest('td, th'), target = cell || leaf(block), range = document.createRange();
      try { range.selectNodeContents(target); range.setEnd(node, offset); } catch { return null; }
      const point = { block: Number(block.dataset.block), offset: range.toString().length };
      if (cell) { point.row = Number(cell.dataset.row); point.col = Number(cell.dataset.col); }
      return point;
    }
    function selection() {
      const s = window.getSelection(); if (!s?.rangeCount) return null;
      const anchor = location(s.anchorNode, s.anchorOffset), focus = location(s.focusNode, s.focusOffset);
      return anchor && focus ? { anchor, focus } : null;
    }
    function position(point) {
      const n = root.querySelector('[data-block="' + point.block + '"]'); if (!n) return null;
      const target = point.row === undefined ? leaf(n) : n.querySelector('[data-row="' + point.row + '"][data-col="' + point.col + '"]'); if (!target) return null;
      const walker = document.createTreeWalker(target, 4); let offset = point.offset, text;
      while ((text = walker.nextNode())) { if (!text.length || text.parentElement.closest('[data-editor-control]')) continue; if (offset <= text.length) return [text, offset]; offset -= text.length; }
      return [target, target.childNodes.length];
    }
    function restore(value) {
      if (!value) return; const a = position(value.anchor || value), f = position(value.focus || value); if (!a || !f) return;
      restoringSelection = true; root.focus({ preventScroll: true }); window.getSelection().setBaseAndExtent(...a, ...f); lastSelection = selection(); restoringSelection = false; revealNoteLink();
    }
    function touch(s = selection()) {
      if (!s) return;
      for (const p of [s.anchor, s.focus]) { const n = root.querySelector('[data-block="' + p.block + '"]'); if (n) dirtyNodes.add(n); }
    }
    function sync() {
      if (!model.blocks.length) model.blocks.push({ type: 'paragraph', text: '', before: '' });
      // Non-cancelable native edits (including IME) can remove whole rendered blocks.
      const surviving = model.blocks.filter(b => { const n = rendered.get(b)?.node; return !n || root.contains(n); });
      if (surviving.length !== model.blocks.length) {
        model.blocks = surviving; const indices = new Map(surviving.map((b, i) => [b, i]));
        for (const [b, entry] of rendered) { if (!root.contains(entry.node)) rendered.delete(b); else { entry.node.dataset.block = indices.get(b); } }
        if (!model.blocks.length) { model.blocks.push({ type: 'paragraph', text: '', before: '' }); render({ block: 0, offset: 0 }); }
      }
      for (const n of dirtyNodes) {
        const b = model.blocks[Number(n.dataset.block)]; if (!b || !root.contains(n)) continue;
        if (b.type === 'table') b.rows = Array.from(n.querySelectorAll('tr')).map(tr => Array.from(tr.children).map(cell => M.domInline(cell)));
        else if (b.type === 'code' || b.type === 'raw') b.text = leaf(n).textContent;
        else if (!['rule', 'image'].includes(b.type)) b.text = M.domInline(leaf(n));
      }
      dirtyNodes.clear();
    }
    function syncSelection() { touch(); sync(); }
    function closeMenu() { menu.hidden = true; wikiChoice = null; menuBlock = -1; menuSelection = ''; root.removeAttribute('aria-activedescendant'); }
    function showMenu() {
      const s = selection(), b = s && model.blocks[s.focus.block];
      if (!b || JSON.stringify(s.anchor) !== JSON.stringify(s.focus) || ['code', 'raw', 'table', 'rule', 'image'].includes(b.type)) { closeMenu(); return; }
      const [command, remaining] = sliceAt(s.focus);
      const wiki = /\[\[([^\[\]\n]{0,200})$/.exec(command);
      if (wiki && !window.getSelection()?.anchorNode?.parentElement?.closest('code,a') && window.EpochNotesSyntax?.inline(command + 'x]]').some(t => t.type === 'link' && t.start === wiki.index && t.end === command.length + 3)) {
        wikiChoice = { prefix: command.slice(0, wiki.index), remainder: remaining.replace(/^\]\]/, ''), typed: wiki[0].length };
        choices = noteTitles().filter(d => d.title.toLowerCase().includes(wiki[1].toLowerCase())).slice(0, 8).map(d => [d.title]);
      } else wikiChoice = null;
      if (!wikiChoice && !/^\/[\w ]*$/.test(command)) { closeMenu(); return; }
      menuRemainder = remaining;
      const filter = command.slice(1).toLowerCase(); if (!wikiChoice) choices = types.filter(([label]) => label.toLowerCase().includes(filter)); menu.setAttribute('aria-label', wikiChoice ? 'Link note' : 'Insert block'); menuBlock = s.focus.block; menuSelection = JSON.stringify(s); menuIndex = Math.min(menuIndex, Math.max(0, choices.length - 1));
      menu.hidden = !choices.length; menu.replaceChildren(); choices.forEach(([label], i) => { const item = el('button', 'doc-slash-item', label); item.type = 'button'; item.id = editorId + '-option-' + i; item.setAttribute('role', 'option'); item.setAttribute('aria-selected', String(menuIndex === i)); item.onmousedown = e => e.preventDefault(); item.onclick = () => choose(i); menu.append(item); });
      if (choices.length) root.setAttribute('aria-activedescendant', menu.children[menuIndex].id);
    }
    function choose(index) { const s = selection(); if (frozen || !choices[index] || !s || JSON.stringify(s) !== menuSelection) { closeMenu(); return; }
      if (!wikiChoice && choices[index][0] === 'Drawing') { const target = model.blocks[menuBlock], remainder = menuRemainder; closeMenu(); insertDrawing(target, remainder); return; } if (wikiChoice) { const value = '[[' + window.EpochNotesSyntax.encode(choices[index][0]) + ']]', p = s.focus; model.blocks[menuBlock].text = wikiChoice.prefix + value + wikiChoice.remainder; commit({ ...p, offset: p.offset - wikiChoice.typed + value.length }, 'link'); return; } const i = menuBlock, before = model.blocks[i].before, remainder = menuRemainder; model.blocks[i] = { ...structuredClone(choices[index][1]), before }; if (model.blocks[i].type === 'table') model.blocks[i].rows[0][0] = remainder; else model.blocks[i].text = remainder; if (model.blocks[i].type === 'rule') insertAfter(i, { type: 'paragraph', text: remainder }); commit({ block: i + (model.blocks[i].type === 'rule' ? 1 : 0), offset: 0 }, 'block'); }
    // 159: the drawing exists before its block does; it opens in its own tab once the block is in the note.
    async function insertDrawing(target, remainder) {
      const r = await drawing.create().catch(() => null);
      if (!r?.ok || frozen) { imageError(); return; }
      let i = model.blocks.indexOf(target); if (i < 0) i = model.blocks.length - 1; else target.text = remainder;
      const block = { type: 'image', text: 'epoch-draw:' + r.id };
      if (i >= 0 && model.blocks[i] === target && !remainder && target.type === 'paragraph') { block.before = target.before; model.blocks[i] = block; } else { block.before = '\n\n'; model.blocks.splice(++i, 0, block); }
      insertAfter(i, { type: 'paragraph', text: '' }); commit({ block: i + 1, offset: 0 }, 'image'); drawing.open(r.id);
    }
    function insertAfter(i, b) { b.before = b.type === 'list' || b.type === 'task' ? '\n' : '\n\n'; model.blocks.splice(i + 1, 0, b); }
    function commit(point, group = '') { render(point); change(group); }
    function readSelection() { sync(); const s = selection(); if (s) lastSelection = s; return s; }
    function orderedPoints(s) { const key = p => [p.block, p.row ?? 0, p.col ?? 0, p.offset]; const a = key(s.anchor), f = key(s.focus); for (let i = 0; i < a.length; i++) { if (a[i] !== f[i]) return a[i] < f[i] ? [s.anchor, s.focus] : [s.focus, s.anchor]; } return [s.anchor, s.focus]; }
    function textAt(p) { const b = model.blocks[p.block]; return p.row === undefined ? b?.text || '' : b.rows[p.row][p.col]; }
    // Map a visible caret to Markdown boundaries using the current inline DOM, preserving formatting at a split.
    function sliceAt(p) {
      const n = root.querySelector('[data-block="' + p.block + '"]'), target = p.row === undefined ? leaf(n) : n.querySelector('[data-row="' + p.row + '"][data-col="' + p.col + '"]');
      if (!target) return [textAt(p), ''];
      const raw = ['code', 'raw'].includes(model.blocks[p.block]?.type);
      return raw ? [target.textContent.slice(0, p.offset), target.textContent.slice(p.offset)] : [M.domInline(target, 0, p.offset), M.domInline(target, p.offset)];
    }

    function editInline(a, z, text = '', literal = false) {
      const b = model.blocks[a.block], n = root.querySelector('[data-block="' + a.block + '"]');
      const target = a.row === undefined ? leaf(n) : n.querySelector('[data-row="' + a.row + '"][data-col="' + a.col + '"]');
      const value = ['code', 'raw'].includes(b.type) ? target.textContent.slice(0, a.offset) + text + target.textContent.slice(z.offset) : M.domInline(target, 0, Infinity, { start: a.offset, end: z.offset, text, literal });
      if (a.row === undefined) b.text = value; else b.rows[a.row][a.col] = value;
    }
    function removeSelection(s) {
      const native = window.getSelection();
      if (native.anchorNode === root && native.focusNode === root && Math.min(native.anchorOffset, native.focusOffset) === 0 && Math.max(native.anchorOffset, native.focusOffset) === root.childNodes.length) {
        model = { blocks: [{ type: 'paragraph', text: '', before: '' }], trailing: '' }; render({ block: 0, offset: 0 }); return { block: 0, offset: 0 };
      }
      const [a, z] = orderedPoints(s); if (JSON.stringify(a) === JSON.stringify(z)) return a;
      if (model.blocks[a.block]?.type === 'image' && a.block === z.block) { model.blocks.splice(a.block, 1, { type: 'paragraph', text: '', before: model.blocks[a.block].before }); render(a); return a; }
      if (a.block === z.block && a.row === z.row && a.col === z.col) { editInline(a, z); render(a); return a; }
      if (a.row !== undefined || z.row !== undefined) {
        const start = model.blocks[a.block], end = model.blocks[z.block], left = sliceAt(a)[0], right = sliceAt(z)[1];
        if (a.block === z.block) {
          const width = start.rows[0].length, first = a.row * width + a.col, last = z.row * width + z.col;
          start.rows.forEach((row, r) => row.forEach((_, c) => { const i = r * width + c; if (i >= first && i <= last) row[c] = (i === first ? left : '') + (i === last ? right : ''); }));
        } else {
          if (a.row !== undefined) { const width = start.rows[0].length; start.rows.forEach((row, r) => row.forEach((_, c) => { if (r * width + c >= a.row * width + a.col) row[c] = r === a.row && c === a.col ? left : ''; })); } else start.text = left;
          if (z.row !== undefined) { const width = end.rows[0].length; end.rows.forEach((row, r) => row.forEach((_, c) => { if (r * width + c <= z.row * width + z.col) row[c] = r === z.row && c === z.col ? right : ''; })); } else end.text = right;
          model.blocks.splice(a.block + 1, z.block - a.block - 1);
        }
        render(a); return a;
      }
      const [left] = sliceAt(a), [, right] = sliceAt(z), b = model.blocks[a.block];
      b.type = ['rule', 'image'].includes(b.type) ? 'paragraph' : b.type; b.text = left + right; model.blocks.splice(a.block + 1, z.block - a.block);
      render(a); return a;
    }
    function insertText(text, group = '', markdown = false) {
      if (frozen) return; let s = readSelection(); if (!s) { restore(lastSelection || { block: model.blocks.length - 1, offset: 0 }); s = selection(); } if (!s) return;
      let point = removeSelection(s);
      if (model.blocks[point.block]?.type === 'image') { insertAfter(point.block, { type: 'paragraph', text: '' }); point = { block: point.block + 1, offset: 0 }; render(point); }
      const b = model.blocks[point.block], [left, right] = sliceAt(point);
      const pasted = markdown ? M.parse(text) : null, structural = pasted && (/[\r\n]/.test(text) || !left && !right && pasted.blocks.some(block => block.type !== 'paragraph'));
      if (point.row !== undefined || ['code', 'raw'].includes(b.type) || !structural) {
        editInline(point, point, point.row !== undefined ? text.replace(/\n/g, ' ') : text);
        commit({ ...point, offset: point.offset + text.length }, group); return;
      }
      const combined = M.parse(left + text + right), blocks = combined.blocks;
      if (!blocks.length) { b.text = ''; if (point.block + 1 < model.blocks.length) model.blocks[point.block + 1].before = combined.trailing + model.blocks[point.block + 1].before; else model.trailing = combined.trailing + model.trailing; commit(point, group); return; }
      blocks[0].before = b.before + blocks[0].before;
      const next = model.blocks[point.block + 1];
      if (next) next.before = combined.trailing + next.before; else model.trailing = combined.trailing + model.trailing;
      model.blocks.splice(point.block, 1, ...blocks);
      const last = blocks.at(-1); commit({ block: point.block + blocks.length - 1, offset: Math.max(0, (last.text || '').length - right.length) }, group);
    }
    function selectedMarkdown() {
      const s = selection(); if (!s) return ''; const native = window.getSelection(); if (native.anchorNode === root && native.focusNode === root && Math.min(native.anchorOffset, native.focusOffset) === 0 && Math.max(native.anchorOffset, native.focusOffset) === root.childNodes.length) return M.serialize(model);
      const activeImage = document.activeElement?.closest?.('.doc-image'); if (activeImage && root.contains(activeImage)) return M.format(model.blocks[Number(activeImage.dataset.block)]);
      const [a, z] = orderedPoints(s);
      if (a.block === z.block) {
        if (model.blocks[a.block].type === 'image') return M.format(model.blocks[a.block]);
        if (a.row !== undefined || ['raw', 'code'].includes(model.blocks[a.block].type)) return window.getSelection().toString();
        return M.domInline(leaf(root.querySelector('[data-block="' + a.block + '"]')), a.offset, z.offset);
      }
      const blocks = structuredClone(model.blocks.slice(a.block, z.block + 1));
      blocks[0].before = ''; if (!['table', 'rule', 'image'].includes(blocks[0].type)) blocks[0].text = sliceAt(a)[1];
      if (!['table', 'rule', 'image'].includes(blocks.at(-1).type)) blocks.at(-1).text = sliceAt(z)[0];
      return M.serialize({ blocks, trailing: '' });
    }
    function unmarkSelection(tag, s) {
      const [a, z] = orderedPoints(s); if (a.offset === z.offset) return false;
      const b = model.blocks[a.block], n = root.querySelector('[data-block="' + a.block + '"]'), target = a.row === undefined ? leaf(n) : n.querySelector('[data-row="' + a.row + '"][data-col="' + a.col + '"]');
      const selected = el('span'); inline(selected, M.domInline(target, a.offset, z.offset));
      for (const mark of selected.querySelectorAll(tag)) mark.replaceWith(...Array.from(mark.childNodes));
      const value = M.domInline(target, 0, a.offset) + M.domInline(selected) + M.domInline(target, z.offset);
      if (a.row === undefined) b.text = value; else b.rows[a.row][a.col] = value;
      render(s); return true;
    }
    function formatInline(tag) {
      if (frozen) return; const s = readSelection(); if (!s) return;
      const selectionObject = window.getSelection(), range = selectionObject.getRangeAt(0);
      if (s.anchor.block !== s.focus.block) {
        const [a, z] = orderedPoints(s), delimiter = { strong: '**', em: '*', s: '~~', mark: '==' }[tag], parts = [];
        for (let i = a.block; i <= z.block; i++) {
          const b = model.blocks[i]; if (['code', 'raw', 'rule', 'table', 'image'].includes(b.type)) continue;
          const target = leaf(root.querySelector('[data-block="' + i + '"]')), start = i === a.block ? a.offset : 0, end = i === z.block ? z.offset : target.textContent.length;
          if (start === end) continue;
          const fragment = el('span'); inline(fragment, M.domInline(target, start, end));
          const walker = document.createTreeWalker(fragment, 4); let text, marked = true;
          while ((text = walker.nextNode())) if (text.length && !text.parentElement.closest(tag)) marked = false;
          parts.push({ b, target, start, end, fragment, marked });
        }
        const remove = parts.length && parts.every(p => p.marked);
        for (const p of parts) {
          let selected;
          for (const mark of p.fragment.querySelectorAll(tag)) mark.replaceWith(...Array.from(mark.childNodes));
          if (remove) selected = M.domInline(p.fragment);
          else selected = delimiter ? delimiter + M.domInline(p.fragment) + delimiter : M.codeSpan(p.fragment.textContent);
          p.b.text = M.domInline(p.target, 0, p.start) + selected + M.domInline(p.target, p.end);
        }
        commit(s, 'format'); return;
      }
      if (['code', 'raw', 'rule', 'image'].includes(model.blocks[s.focus.block]?.type)) return;
      const wrapper = el(tag, tag === 'code' ? 'ic' : '');
      const ancestor = range.commonAncestorContainer.nodeType === 3 ? range.commonAncestorContainer.parentElement : range.commonAncestorContainer;
      if (model.blocks[s.focus.block]?.type === 'table' && (s.anchor.row !== s.focus.row || s.anchor.col !== s.focus.col)) return;
      const inlineCode = ancestor.closest('code');
      if (inlineCode && tag !== 'code') { if (unmarkSelection('code', s)) { formatInline(tag); return; } inlineCode.replaceWith(...Array.from(inlineCode.childNodes)); syncSelection(); render(s); formatInline(tag); return; }
      const active = ancestor.closest(tag);
      if (active && root.contains(active)) { if (unmarkSelection(tag, s)) { change('format'); return; } active.replaceWith(...Array.from(active.childNodes)); syncSelection(); render(s); change('format'); return; }
      wrapper.append(range.extractContents()); for (const mark of wrapper.querySelectorAll(tag)) mark.replaceWith(...Array.from(mark.childNodes)); if (!wrapper.childNodes.length) { wrapper.dataset.editorPending = ''; wrapper.append(document.createTextNode('\u200b')); } range.insertNode(wrapper); range.selectNodeContents(wrapper); selectionObject.removeAllRanges(); selectionObject.addRange(range); syncSelection(); lastSelection = selection(); change('format');
    }
    function dialog(label, value, apply, invalid = 'Enter an http, https or existing doc link') {
      popover?.remove(); closeMenu();
      const saved = selection() || lastSelection, d = el('div', 'doc-link-dialog'), form = el('form'), input = el('input');
      popover = d; d.contentEditable = 'false'; d.dataset.editorControl = ''; d.setAttribute('role', 'dialog'); d.setAttribute('aria-label', label);
      input.value = value; input.setAttribute('aria-label', label); const save = el('button', 'doc-button', 'Save'), cancel = el('button', 'doc-button', 'Cancel'); save.type = 'submit'; cancel.type = 'button';
      form.append(input, cancel, save); d.append(form); root.append(d);
      const close = point => { d.remove(); popover = null; restore(point); };
      input.oninput = () => input.setCustomValidity(''); cancel.onclick = () => close(saved);
      d.onkeydown = e => { e.stopPropagation(); if (e.key === 'Escape') { e.preventDefault(); close(saved); } };
      form.onsubmit = e => { e.preventDefault(); if (!frozen && apply(input.value)) close(selection() || saved); else { input.setCustomValidity(invalid); input.reportValidity(); } };
      input.focus(); input.select();
    }
    function editLink() {
      const s = readSelection(); if (!s || s.anchor.block !== s.focus.block || ['code', 'raw', 'rule', 'image'].includes(model.blocks[s.focus.block]?.type) || s.anchor.row !== s.focus.row || s.anchor.col !== s.focus.col) return;
      const node = window.getSelection().anchorNode, element = node.nodeType === 3 ? node.parentElement : node, code = element.closest('code');
      if (code) { code.replaceWith(...Array.from(code.childNodes)); syncSelection(); render(s); editLink(); return; }
      const a = element.closest('a');
      dialog('Link', a?.getAttribute('href') || '', value => {
        const url = value ? M.safeUrl(value, docExists) : ''; if (value && !url) return false; restore(s);
        if (a && root.contains(a)) { if (url) a.href = url; else a.replaceWith(...Array.from(a.childNodes)); }
        else if (url) { const range = window.getSelection().getRangeAt(0), anchor = el('a', 'link'); anchor.href = url; anchor.append(range.extractContents()); if (!anchor.textContent) anchor.textContent = url; range.insertNode(anchor); range.selectNodeContents(anchor); window.getSelection().removeAllRanges(); window.getSelection().addRange(range); }
        touch(s); sync(); lastSelection = selection(); change('link'); return true;
      });
    }
    function language(i) {
      dialog('Code language', model.blocks[i].language, value => { if (/[\r\n`]/.test(value)) return false; model.blocks[i].language = value.trim(); commit({ block: i, offset: 0 }, 'language'); return true; }, 'Enter a language without line breaks or backticks');
    }
    root.oncompositionstart = e => { if (e?.target?.closest?.('[data-editor-control]')) return; const s = readSelection(); if (s && s.anchor.block !== s.focus.block) { const point = removeSelection(s); commit(point, 'composition'); } composing = true; breakGroup(); };
    root.oncompositionend = e => { if (e?.target?.closest?.('[data-editor-control]')) return; if (!composing) return; composing = false; input(); breakGroup(); };
    function commitComposition() { if (composing) { touch(); sync(); change('composition'); breakGroup(); } }
    function input(e) {
      if (frozen || e?.target?.closest?.('[data-editor-control]')) return;
      const before = selection(); touch(before);
      if (composing || e?.isComposing) return;
      sync(); let point = selection(), structural = false;
      if (point) {
        const i = point.focus.block, b = model.blocks[i];
        if (b?.type === 'paragraph') {
          const conversion = M.shortcut(b.text);
          if (conversion) { model.blocks[i] = { ...conversion, before: b.before }; point = { block: i, offset: 0 }; structural = true; if (conversion.type === 'rule') { insertAfter(i, { type: 'paragraph', text: '' }); point.block++; } }
        }
      }
      if (structural) render(point);
      else if (point) {
        for (const i of new Set([point.anchor.block, point.focus.block])) {
          const b = model.blocks[i], n = root.querySelector('[data-block="' + i + '"]'); if (!b || !n) continue;
          if (!['code', 'raw', 'rule', 'image'].includes(b.type)) {
            const points = [point.anchor, point.focus].filter(p => p.block === i), targets = new Map();
            for (const p of points) {
              const target = p.row === undefined ? leaf(n) : n.querySelector('[data-row="' + p.row + '"][data-col="' + p.col + '"]');
              if (target) { const entry = targets.get(target) || { text: p.row === undefined ? b.text : b.rows[p.row][p.col], points: [] }; entry.points.push(p); targets.set(target, entry); }
            }
            for (const [target, entry] of targets) {
              // Plain typing already has the right DOM. Parse only when inline syntax is possible.
              if (!/[#\\`*_~=\[<]|https?:/i.test(entry.text) && !target.querySelector('a,strong,em,s,code,mark,.doc-tag,.doc-wikilink')) continue;
              const maps = entry.points.map(p => ({ point: p, source: M.sourceOffset(target, p.offset) }));
              const replacement = el(target.tagName, target.className); inline(replacement, entry.text, maps);
              if (!sameDOM(target, replacement)) { target.replaceChildren(...Array.from(replacement.childNodes)); for (const map of maps) map.point.offset = map.visible ?? map.point.offset; restore(point); }
            }
          }
          rendered.set(b, { node: root.querySelector('[data-block="' + i + '"]'), signature: M.signature(b) });
        }
        // Only a replaced block needs selection restoration; native typing keeps its live range.
        const current = selection(); if (!current || JSON.stringify(current) !== JSON.stringify(point)) restore(point);
      }
      lastSelection = selection(); showMenu(); change('typing');
    }
    root.oninput = input;
    root.onbeforeinput = e => {
      if (e.target?.closest?.('[data-editor-control]')) return;
      if (frozen) { e.preventDefault(); return; }
      const current = selection();
      if (e.cancelable !== false && e.inputType.startsWith('insert') && e.data != null && current && current.anchor.block !== current.focus.block) { e.preventDefault(); insertText(e.data, composing || e.isComposing ? 'composition' : 'typing'); return; }
      touch(current);
      if (composing || e.isComposing) return;
      if (JSON.stringify(selection()) !== JSON.stringify(lastSelection)) breakGroup();
      for (const range of e.getTargetRanges?.() || []) {
        const anchor = location(range.startContainer, range.startOffset), focus = location(range.endContainer, range.endOffset);
        if (anchor && focus) touch({ anchor, focus });
      }
      if (e.inputType === 'insertParagraph' || e.inputType === 'insertLineBreak') { e.preventDefault(); enter(e.inputType === 'insertLineBreak'); }
      else if (e.inputType === 'formatBold' || e.inputType === 'formatItalic') { e.preventDefault(); formatInline(e.inputType === 'formatBold' ? 'strong' : 'em'); }
      else if (e.inputType === 'historyUndo' || e.inputType === 'historyRedo') { e.preventDefault(); history?.(e.inputType === 'historyRedo'); }
      else if (e.inputType === 'deleteContentBackward' || e.inputType === 'deleteContentForward') root.onkeydown({ key: e.inputType === 'deleteContentBackward' ? 'Backspace' : 'Delete', target: root, preventDefault: () => e.preventDefault(), stopPropagation() {} });
      else if (e.inputType === 'insertFromDrop') e.preventDefault();
    };
    function enter(soft) {
      const s = readSelection(); if (!s) return; const point = removeSelection(s), b = model.blocks[point.block];
      if (point.row !== undefined) { insertText(' ', 'typing'); return; }
      if (soft || ['code', 'raw'].includes(b.type)) { insertText('\n', 'typing'); return; }
      if (b.type === 'image') { insertAfter(point.block, { type: 'paragraph', text: '' }); commit({ block: point.block + 1, offset: 0 }, 'block'); return; }
      const [left, right] = sliceAt(point);
      if (['list', 'task', 'quote'].includes(b.type) && !b.text) { model.blocks[point.block] = { type: 'paragraph', text: '', before: point.block ? '\n\n' : b.before }; commit(point, 'block'); return; }
      b.text = left;
      const next = ['list', 'task'].includes(b.type) ? { type: b.type, text: right, indent: b.indent, marker: /^\d/.test(b.marker) ? String(parseInt(b.marker, 10) + 1) + '.' : b.marker, checked: false } : { type: 'paragraph', text: right };
      insertAfter(point.block, next); commit({ block: point.block + 1, offset: 0 }, 'split');
    }
    root.onkeydown = e => {
      if (frozen || importing || composing || e.isComposing || e.target.closest('[data-editor-control]')) return;
      if (/^(?:Arrow|Home|End|Page)/.test(e.key)) breakGroup();
      const command = e.metaKey || e.ctrlKey, key = e.key.toLowerCase();
      if (e.key === 'Enter' && e.target?.dataset?.noteTitle) { e.preventDefault(); noteLink(e.target.dataset.noteTitle); return; }
      if (!menu.hidden && JSON.stringify(selection()) !== menuSelection) closeMenu();
      if (!menu.hidden && ['ArrowDown', 'ArrowUp', 'Enter', 'Escape'].includes(e.key)) { e.preventDefault(); e.stopPropagation(); if (e.key === 'Escape') closeMenu(); else if (e.key === 'Enter') choose(menuIndex); else { menuIndex = (menuIndex + (e.key === 'ArrowUp' ? -1 : 1) + choices.length) % choices.length; showMenu(); } return; }
      if (command && (!e.shiftKey && !e.altKey && ['b', 'i', 'e', 'k'].includes(key) || e.shiftKey && !e.altKey && ['x', 'h'].includes(key))) { e.preventDefault(); e.stopPropagation(); if (key === 'k') editLink(); else formatInline({ b: 'strong', i: 'em', e: 'code', x: 's', h: 'mark' }[key]); return; }
      if (command && key === 'a') { e.preventDefault(); e.stopPropagation(); const r = document.createRange(); r.selectNodeContents(root); const s = window.getSelection(); s.removeAllRanges(); s.addRange(r); return; }
      if (e.key === 'Enter' && !command && drawing && e.target.closest('.doc-drawing')) { e.preventDefault(); const did = drawId(model.blocks[Number(e.target.closest('.doc-drawing').dataset.block)].text); if (did) drawing.open(did); return; }
      if (e.key === 'Enter') { e.preventDefault(); if (command) { const s = readSelection(); if (s) { insertAfter(s.focus.block, { type: 'paragraph', text: '' }); commit({ block: s.focus.block + 1, offset: 0 }, 'block'); } } else enter(e.shiftKey); return; }
      const image = e.target.closest('.doc-image');
      if (image && ['Backspace', 'Delete'].includes(e.key)) { e.preventDefault(); const i = Number(image.dataset.block), before = model.blocks[i].before; model.blocks.splice(i, 1); if (!model.blocks.length) model.blocks.push({ type: 'paragraph', text: '', before }); commit({ block: Math.min(i, model.blocks.length - 1), offset: 0 }, 'delete'); return; }
      const s = readSelection(); if (!s) return; const [a, z] = orderedPoints(s), b = model.blocks[a.block], collapsed = JSON.stringify(a) === JSON.stringify(z);
      if (e.key === 'Tab') {
        if (a.row !== undefined && collapsed) {
          e.preventDefault(); const cols = b.rows[0].length, step = e.shiftKey ? -1 : 1, index = a.row * cols + a.col + step;
          if (index < 0) { restore({ block: Math.max(0, a.block - 1), offset: 0 }); return; }
          if (index >= cols * b.rows.length) { b.rows.push(Array(cols).fill('')); commit({ block: a.block, row: b.rows.length - 1, col: 0, offset: 0 }, 'table'); }
          else restore({ block: a.block, row: Math.floor(index / cols), col: index % cols, offset: 0 }); return;
        }
        if (b.type === 'code') { e.preventDefault(); insertText('  ', 'typing'); return; }
        const items = model.blocks.slice(a.block, z.block + 1);
        if (items.every(b => ['list', 'task'].includes(b.type))) { e.preventDefault(); items.forEach(b => b.indent = Math.max(0, Math.min(64, (b.indent || 0) + (e.shiftKey ? -2 : 2)))); commit(s, 'indent'); } return;
      }
      if (e.key === 'Backspace' || e.key === 'Delete') {
        if (!collapsed) { e.preventDefault(); const point = removeSelection(s); commit(point, 'delete'); return; }
        if (a.row !== undefined) return;
        if (e.key === 'Delete' && b.type === 'table') { e.preventDefault(); if (model.blocks[a.block + 1]) restore({ block: a.block + 1, offset: 0 }); return; }
        if (b.type === 'image' || e.key === 'Delete' && b.type === 'rule') {
          e.preventDefault(); const before = b.before; model.blocks.splice(a.block, 1);
          if (model.blocks[a.block]) model.blocks[a.block].before = before; else if (!model.blocks.length) model.blocks.push({ type: 'paragraph', text: '', before });
          commit({ block: Math.min(a.block, model.blocks.length - 1), offset: 0 }, 'delete'); return;
        }
        if (e.key === 'Backspace' && a.offset === 0) {
          e.preventDefault();
          if (!['paragraph', 'raw'].includes(b.type)) { model.blocks[a.block] = { type: 'paragraph', text: b.type === 'table' ? M.format(b) : b.text || '', before: a.block ? '\n\n' : b.before }; commit(a, 'unwrap'); }
          else if (a.block > 0) {
            const prev = model.blocks[a.block - 1]; if (['table', 'rule', 'image'].includes(prev.type)) { restore({ block: a.block - 1, offset: 0 }); return; }
            const n = leaf(root.querySelector('[data-block="' + (a.block - 1) + '"]')), offset = n.textContent.length; prev.text += b.text; model.blocks.splice(a.block, 1); commit({ block: a.block - 1, offset }, 'merge');
          } return;
        }
        if (e.key === 'Delete' && a.offset === leaf(root.querySelector('[data-block="' + a.block + '"]')).textContent.length && model.blocks[a.block + 1]) {
          const next = model.blocks[a.block + 1]; if (['table', 'rule', 'image'].includes(next.type)) return; e.preventDefault(); b.text += next.text; model.blocks.splice(a.block + 1, 1); commit(a, 'merge');
        }
      }
      if (['ArrowLeft', 'ArrowRight'].includes(e.key) && collapsed && !e.shiftKey && a.row === undefined) {
        const n = leaf(root.querySelector('[data-block="' + a.block + '"]'));
        if (e.key === 'ArrowLeft' && a.offset === 0 && a.block > 0) { e.preventDefault(); const previous = leaf(root.querySelector('[data-block="' + (a.block - 1) + '"]')); restore({ block: a.block - 1, offset: previous.textContent.length }); }
        else if (e.key === 'ArrowRight' && a.offset >= n.textContent.length && a.block + 1 < model.blocks.length) { e.preventDefault(); restore({ block: a.block + 1, offset: 0 }); }
      }
    };
    root.oncopy = e => { if (e.target?.closest?.('[data-editor-control]')) return; sync(); const s = selection(); if (!s) return; e.preventDefault(); e.clipboardData.setData('text/plain', selectedMarkdown()); };
    root.oncut = e => { if (frozen || e.target?.closest?.('[data-editor-control]')) return; root.oncopy(e); const s = selection(); if (s) { const p = removeSelection(s); commit(p, 'cut'); } };
    function importImages(files) {
      if (!imagePaste || frozen || importing || !files.length) return;
      const saved = selection() || lastSelection || { block: Math.max(0, model.blocks.length - 1), offset: 0 };
      root.contentEditable = 'false';
      importing = (async () => {
        for (const file of files) {
          if (file.size > 10 * 1024 * 1024) { imageError(); continue; }
          try {
            const r = await imagePaste(new Uint8Array(await file.arrayBuffer()));
            if (!r?.ok || !/^(?:epoch|dot)-asset:[a-f0-9]{32}\.(?:png|jpg|gif|webp)$/.test(r.reference)) { imageError(); continue; }
            const wasFrozen = frozen; frozen = false;
            try {
              restore(saved); sync(); const s = selection(), point = s && removeSelection(s), b = point && model.blocks[point.block];
              if (b) {
                let index = point.block;
                let after = { type: 'paragraph', text: '', before: '\n\n' };
                if (!['code', 'raw', 'table', 'rule', 'image'].includes(b.type)) {
                  const [left, right] = sliceAt(point);
                  if (!left) { index--; after = { ...b, before: '\n\n' }; model.blocks.splice(point.block, 1); }
                  else { b.text = left; if (right) after = { ...b, text: right, before: '\n\n' }; }
                }
                model.blocks.splice(index + 1, 0, { type: 'image', text: r.reference, before: index < 0 ? b.before : '\n\n' }, after);
                commit({ block: index + 2, offset: 0 }, 'image');
              }
              Object.assign(saved, selection());
            }
            finally { frozen = wasFrozen; }
          } catch { imageError(); }
        }
      })().finally(() => { importing = null; root.contentEditable = String(!frozen); pendingChange(); });
      pendingChange();
    }
    root.onpaste = e => { if (e.target?.closest?.('[data-editor-control]')) return; e.preventDefault(); if (frozen || importing) return; const files = Array.from(e.clipboardData.files || []); if (files.length && imagePaste) { importImages(files); return; } const html = e.clipboardData.getData('text/html'), text = e.clipboardData.getData('text/plain'); insertText(html ? M.pasteHTML(html, docExists) : text, 'paste', true); };
    root.ondragover = e => { if (imagePaste && !frozen) e.preventDefault(); };
    root.ondrop = e => { e.preventDefault(); if (frozen || importing || !imagePaste) return; const range = document.caretRangeFromPoint?.(e.clientX, e.clientY); if (range && root.contains(range.startContainer)) { const s = window.getSelection(); s.removeAllRanges(); s.addRange(range); } importImages(Array.from(e.dataTransfer.files || [])); };
    const clickLink = e => { const note = e.target.closest('[data-note-title]'); if (note && root.contains(note)) { e.preventDefault(); if (!frozen) noteLink(note.dataset.noteTitle); return; } const a = e.target.closest('a'); if (!a || !root.contains(a)) return; e.preventDefault(); if (e.metaKey || e.ctrlKey || e.button === 1) { const url = M.safeUrl(a.getAttribute('href'), docExists); if (url) link(url); } };
    root.onclick = clickLink; root.onauxclick = clickLink;
    function revealNoteLink() {
      const s = window.getSelection(), active = document.activeElement;
      const caret = s?.rangeCount && s.anchorNode === s.focusNode && s.anchorOffset === s.focusOffset && (active === root || root.contains(active));
      const node = s?.focusNode, link = caret && (node.nodeType === 3 ? node.parentElement : node)?.closest('.doc-wikilink');
      for (const n of root.querySelectorAll('.doc-wikilink')) n.dataset.editing = String(n === link);
    }
    const remember = () => { revealNoteLink(); const s = selection(); if (!menu.hidden && (!s || JSON.stringify(s) !== menuSelection)) closeMenu(); if (!restoringSelection && s && JSON.stringify(s) !== JSON.stringify(lastSelection)) breakGroup(); if (s) lastSelection = s; };
    root.onfocus = () => { revealNoteLink(); breakGroup(); }; root.onblur = () => { for (const n of root.querySelectorAll('.doc-wikilink')) n.dataset.editing = 'false'; closeMenu(); breakGroup(); }; document.addEventListener('selectionchange', remember);
    render();
    return {
      get pending() { return importing; },
      get composing() { return composing; },
      commitComposition,
      get markdown() { sync(); return M.serialize(model); },
      get state() { sync(); return structuredClone(model); },
      set(markdown, preserve = false, state) { popover?.remove(); popover = null; const s = preserve ? selection() : null; model = state ? structuredClone(state) : M.parse(markdown); for (const b of model.blocks) if (b.type === 'image' && !(drawId(b.text) !== null ? drawing : imageRead)) { b.text = M.format(b); b.type = 'raw'; } render(s); breakGroup(); },
      /** A drawing was saved elsewhere: show its new picture. */
      refreshDrawing(id) { if (!images.delete('epoch-draw:' + id) && !images.delete('dot-draw:' + id)) return; for (const b of [...rendered.keys()]) if (b.type === 'image' && (b.text === 'epoch-draw:' + id || b.text === 'dot-draw:' + id)) rendered.delete(b); /* 161: an unchanged block keeps its node, so the stale figure is dropped by hand */ const s = document.activeElement === root || root.contains(document.activeElement) ? selection() : null; sync(); render(s); },
      selection, restore,
      format(tag) { if (tag === 'link') editLink(); else if (['strong', 'em', 's', 'code', 'mark'].includes(tag)) formatInline(tag); },
      entries() {
        sync(); const entries = [];
        model.blocks.forEach((b, block) => {
          const n = rendered.get(b)?.node || root.querySelector('[data-block="' + block + '"]'); if (!n || b.type === 'rule') return;
          if (b.type === 'table') for (const cell of n.querySelectorAll('th,td')) entries.push({ block, row: Number(cell.dataset.row), col: Number(cell.dataset.col), node: cell, text: cell.textContent });
          else entries.push({ block, node: leaf(n), text: leaf(n).textContent, language: b.type === 'code' ? b.language : undefined });
        }); return entries;
      },
      replaceMatches(matches, text) {
        if (frozen || composing || !matches.length) return false;
        sync(); breakGroup();
        let block = -1, n; const sources = new Map();
        for (const m of matches.slice().reverse()) {
          const point = { block: m.block, offset: m.start, ...(m.row === undefined ? {} : { row: m.row, col: m.col }) };
          const b = model.blocks[m.block], oldText = m.row === undefined ? b.text : b.rows[m.row][m.col], oldSource = sources.has(b) ? sources.get(b) : M.format(b), raw = ['raw', 'code'].includes(b.type);
          let replacement = raw ? text : text.replace(/[\\`*_{}\[\]<>~|=]/g, '\\$&');
          if (block !== m.block) {
            block = m.block; const old = root.querySelector('[data-block="' + block + '"]'); n = renderBlock(b, block); old.replaceWith(n);
            rendered.set(b, { node: n, signature: '' });
          }
          const target = m.row === undefined ? leaf(n) : n.querySelector('[data-row="' + m.row + '"][data-col="' + m.col + '"]');
          const walker = document.createTreeWalker(target, 4); let literal, offset = 0, source, code;
          while ((literal = walker.nextNode())) {
            if (literal.parentElement.closest('[data-editor-control]')) continue;
            if (m.start >= offset && m.end <= offset + literal.length) {
              code = literal.parentElement.closest('code');
              if (code?._markdownStart !== undefined) {
                source = [code._markdownStart, code._markdownEnd]; replacement = M.codeSpan(literal.textContent.slice(0, m.start - offset) + text + literal.textContent.slice(m.end - offset)); break;
              }
              if (literal._markdownStart !== undefined) { source = [literal._markdownStart + M.domInline(literal, 0, m.start - offset).length, literal._markdownStart + M.domInline(literal, 0, m.end - offset).length]; break; }
            }
            offset += literal.length;
          }
          // Backwards source splices retain all surrounding syntax and need no DOM rebuild per match.
          let sourceEdit;
          if (raw) { b.text = b.text.slice(0, m.start) + text + b.text.slice(m.end); sourceEdit = { start: m.start, end: m.end, text }; }
          else if (source && (m.row === undefined || !b.rows[m.row][m.col].includes('\\|'))) {
            const value = m.row === undefined ? b.text : b.rows[m.row][m.col], next = value.slice(0, source[0]) + replacement + value.slice(source[1]);
            if (m.row === undefined) b.text = next; else b.rows[m.row][m.col] = next;
            sourceEdit = { start: source[0], end: source[1], text: replacement };
            if (code) { const changed = renderBlock(b, block); n.replaceWith(changed); n = changed; rendered.set(b, { node: n, signature: '' }); }
          } else {
            // A match crossing inline wrappers needs the editor's range serializer and fresh offsets.
            const old = n; n = renderBlock(b, block); old.replaceWith(n); editInline(point, { ...point, offset: m.end }, text, true);
            if (m.row !== undefined) b.rows[m.row][m.col] = b.rows[m.row][m.col].replace(/(?<!\\)\|/g, '\\|');
            const changed = renderBlock(b, block); n.replaceWith(changed); n = changed; rendered.set(b, { node: n, signature: '' });
          }
          sources.set(b, M.keepSource(b, oldText, oldSource, m.row === undefined ? undefined : m, sourceEdit) ?? M.format({ ...b, source: undefined }));
        }
        for (const [b, source] of sources) { b.source = source; b.original = M.signature(b); }
        render(); change('replace'); breakGroup(); return true;
      },
      refreshLinks() { if (composing) return; const s = document.activeElement === root || root.contains(document.activeElement) ? selection() : null; sync(); rendered.clear(); render(s); },
      freeze(value) { if (value) { popover?.remove(); popover = null; commitComposition(); composing = false; } frozen = value; root.contentEditable = String(!value && !importing); root.setAttribute('aria-readonly', String(value)); for (const b of root.querySelectorAll('button,input')) b.disabled = value; },
      focus() { restore(lastSelection || { block: 0, offset: 0 }); },
      dispose() { popover?.remove(); document.removeEventListener('selectionchange', remember); menu.remove(); }
    };
  } };
})();
