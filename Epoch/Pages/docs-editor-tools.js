/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Local editor tools; paint-only ranges never enter the editable DOM or saved Markdown.
'use strict';
(function(scope) {
  const aliases = { javascript: 'js', jsx: 'js', typescript: 'js', ts: 'js', tsx: 'js', py: 'python', sh: 'shell', bash: 'shell', zsh: 'shell', xml: 'html', htm: 'html' };
  const keywords = new Set('async await break case catch class const continue debugger default delete do else export extends false finally for from function if import in instanceof let new null of return static super switch this throw true try typeof undefined var void while with yield as interface type implements private public readonly def elif except False None True and assert del global is lambda nonlocal not or pass raise fi then done esac local'.split(' '));
  function tokenize(text, language = '') {
    const lang = aliases[language.toLowerCase()] || language.toLowerCase();
    if (!['js', 'json', 'python', 'css', 'html', 'shell'].includes(lang)) return [];
    // Alternatives consume strings/comments whole, so their contents cannot become active tokens.
    const literals = /"""[\s\S]*?(?:"""|$)|'''[\s\S]*?(?:'''|$)|"(?:\\[\s\S]|[^"\\])*"?|'(?:\\[\s\S]|[^'\\])*'?|`(?:\\[\s\S]|[^`\\])*`?|<\/?[A-Za-z][\w:-]*|\b(?:0x[\da-fA-F]+|\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)|\$\{?[\w]+\}?|[A-Za-z_$][\w$]*/g;
    const tokens = [];
    const comments = lang === 'html' ? /<!--[\s\S]*?(?:-->|$)|/.source : ['js', 'css'].includes(lang) ? /\/\*[\s\S]*?(?:\*\/|$)|/.source + (lang === 'js' ? /\/\/[^\n]*|/.source : '') : ['python', 'shell'].includes(lang) ? /#[^\n]*|/.source : '';
    const identifiers = ['css', 'html', 'shell'].includes(lang) ? literals.source.replace('[A-Za-z_$][\\w$]*', '--?[\\w-]+|[A-Za-z_$][\\w$-]*') : literals.source;
    const grammar = new RegExp(comments + identifiers, 'g');
    for (const m of text.matchAll(grammar)) {
      const value = m[0], before = text.slice(0, m.index), previous = before.trimEnd(), after = text.slice(m.index + value.length); let kind, start = m.index;
      if (value.startsWith('<!--') && lang === 'html' || value.startsWith('/*') && ['js', 'css'].includes(lang) || value.startsWith('//') && lang === 'js' || value.startsWith('#') && ['python', 'shell'].includes(lang)) kind = 'comment';
      else if (/^["'`]/.test(value)) kind = lang === 'json' && /^\s*:/.test(after) ? 'property' : 'string';
      else if (/^\d/.test(value)) kind = 'number';
      else if (value.startsWith('<') && lang === 'html') { kind = 'keyword'; start += value.startsWith('</') ? 2 : 1; }
      else if (['js', 'python', 'css', 'shell'].includes(lang) && !keywords.has(value) && /^\s*\(/.test(after)) kind = 'function';
      else if (['js', 'python'].includes(lang) && previous.endsWith('.') || ['json', 'css', 'js'].includes(lang) && /^\s*:/.test(after) || lang === 'html' && /^\s*=/.test(after) || lang === 'shell' && value.startsWith('$')) kind = 'property';
      else if (keywords.has(value)) kind = 'keyword';
      else if (lang === 'shell' && (!previous || /[;|&]$/.test(previous) || before.slice(previous.length).includes('\n'))) kind = 'function';
      if (kind) tokens.push({ start, end: m.index + value.length, kind });
    }
    return tokens;
  }
  const words = text => (String(text).match(/[\p{L}\p{N}]+(?:['’\-][\p{L}\p{N}]+)*/gu) || []).length;
  const countLabel = count => count + (count === 1 ? ' word' : ' words') + ' · ' + Math.max(1, Math.ceil(count / 220)) + ' min';
  function find(entries, query, matchCase = false) {
    if (!query) return [];
    // Escaped literal regexp retains original UTF-16 offsets even when Unicode case folding changes length.
    const re = new RegExp(query.replace(/[.*+?^${}()|[\]\\]/g, '\\$&'), matchCase ? 'gu' : 'giu'), matches = [];
    for (const entry of entries) for (const m of entry.text.matchAll(re)) matches.push({ ...entry, start: m.index, end: m.index + m[0].length });
    return matches;
  }
  const painters = new Map(); let nextId = 0;
  function mount(host, root, editor, title) {
    const document = root.ownerDocument, win = document.defaultView, id = ++nextId;
    const node = (tag, cls, text) => { const n = document.createElement(tag); n.className = cls; if (text !== undefined) n.textContent = text; return n; };
    const button = (label, fn) => { const b = node('button', 'doc-button', label); b.type = 'button'; b.onclick = fn; return b; };
    const format = node('div', 'doc-format-bar'), findBar = node('section', 'doc-find-bar'), counter = node('p', 'doc-word-count');
    format.setAttribute('role', 'toolbar'); format.setAttribute('aria-label', 'Text formatting'); format.hidden = findBar.hidden = true;
    findBar.setAttribute('aria-label', 'Find in note');
    let savedSelection, dismissed = '', matches = [], index = 0, timer, fullCount = 0, countTimer, dead = false, beforeFind;
    const same = s => s && JSON.stringify(s.anchor) === JSON.stringify(s.focus);
    const hideFormat = () => { format.hidden = true; dismissed = JSON.stringify(editor.selection()); };
    const marks = [['Bold', 'strong', 'Meta+B'], ['Italic', 'em', 'Meta+I'], ['Strikethrough', 's', 'Meta+Shift+X'], ['Inline code', 'code', 'Meta+E'], ['Link', 'link', 'Meta+K'], ['Highlight', 'mark', 'Meta+Shift+H']];
    for (const [label, tag, shortcut] of marks) {
      const b = button(label, () => { editor.restore(savedSelection); editor.format(tag); hideFormat(); schedule(); }); b.dataset.mark = tag; b.setAttribute('aria-keyshortcuts', shortcut); b.onmousedown = e => e.preventDefault(); format.append(b);
    }
    host.append(counter, format); title.before(findBar);
    const query = node('input', 'doc-find-query'), replacement = node('input', 'doc-find-replacement'), result = node('span', 'doc-find-count'), replaceRow = node('div', 'doc-replace-row');
    query.type = replacement.type = 'text'; query.placeholder = 'Find'; replacement.placeholder = 'Replace'; query.setAttribute('aria-label', 'Find in note'); replacement.setAttribute('aria-label', 'Replace with'); result.setAttribute('role', 'status');
    const caseButton = button('Aa', () => { caseButton.setAttribute('aria-pressed', String(caseButton.getAttribute('aria-pressed') !== 'true')); updateFind(); }); caseButton.setAttribute('aria-label', 'Match case'); caseButton.setAttribute('aria-pressed', 'false');
    const replaceToggle = button('Replace', () => { replaceRow.hidden = !replaceRow.hidden; replaceToggle.setAttribute('aria-expanded', String(!replaceRow.hidden)); if (!replaceRow.hidden) replacement.focus(); }); replaceToggle.setAttribute('aria-expanded', 'false');
    const prev = button('↑', () => navigate(-1)), next = button('↓', () => navigate(1)), close = button('×', closeFind); prev.setAttribute('aria-label', 'Previous match'); next.setAttribute('aria-label', 'Next match'); close.setAttribute('aria-label', 'Close find');
    const replaceOne = button('Replace', () => replace(false)), replaceAll = button('Replace all', () => replace(true));
    replaceRow.hidden = true; replaceRow.append(replacement, replaceOne, replaceAll); const firstRow = node('div', 'doc-find-row'); firstRow.append(query, result, prev, next, caseButton, replaceToggle, close); findBar.append(firstRow, replaceRow);
    query.oninput = () => { index = 0; updateFind(); };
    function range(entry, start, end) {
      const walker = document.createTreeWalker(entry.node, 4); let n, offset = 0, a, z;
      while ((n = walker.nextNode())) {
        if (n.parentElement.closest('[data-editor-control]')) continue;
        if (!a && start <= offset + n.length) a = [n, Math.max(0, start - offset)];
        if (end <= offset + n.length) { z = [n, Math.max(0, end - offset)]; break; } offset += n.length;
      }
      if (!a || !z) return null; const r = document.createRange(); r.setStart(...a); r.setEnd(...z); return r;
    }
    function paint() {
      if (!win.CSS?.highlights || !win.Highlight) return;
      const categories = ['comment', 'keyword', 'string', 'number', 'function', 'property', 'find', 'current'];
      for (const kind of categories) {
        const h = new win.Highlight();
        for (const data of painters.values()) for (const r of data[kind] || []) h.add(r);
        win.CSS.highlights.set('doc-' + kind, h);
      }
    }
    function updateFind() {
      const entries = editor.entries(); matches = find(entries, findBar.hidden ? '' : query.value, caseButton.getAttribute('aria-pressed') === 'true'); index = Math.max(0, Math.min(index, matches.length - 1));
      result.textContent = matches.length ? (index + 1) + ' of ' + matches.length : '0 of 0';
      prev.disabled = next.disabled = replaceOne.disabled = replaceAll.disabled = !matches.length || root.contentEditable === 'false';
      const data = painters.get(id) || {}; data.find = matches.map(m => range(m, m.start, m.end)).filter(Boolean); data.current = matches[index] ? [range(matches[index], matches[index].start, matches[index].end)].filter(Boolean) : []; painters.set(id, data); paint();
    }
    function navigate(step) {
      updateFind(); if (!matches.length) return; index = (index + step + matches.length) % matches.length; updateFind();
      matches[index].node.scrollIntoView({ block: 'center', inline: 'nearest' });
    }
    function replace(all) {
      updateFind(); if (editor.replaceMatches(all ? matches : matches[index] ? [matches[index]] : [], replacement.value)) { updateFind(); schedule(); }
    }
    function openFind(withReplace = false) {
      if (root.hidden) return false;
      if (findBar.hidden) beforeFind = { selection: editor.selection(), title: document.activeElement === title, start: title.selectionStart, end: title.selectionEnd };
      hideFormat(); findBar.hidden = false; if (withReplace) { replaceRow.hidden = false; replaceToggle.setAttribute('aria-expanded', 'true'); }
      query.focus(); query.select(); updateFind(); return true;
    }
    function closeFind() {
      findBar.hidden = true; updateFind();
      if (beforeFind?.title) { title.focus(); title.setSelectionRange(beforeFind.start, beforeFind.end); } else if (beforeFind?.selection) editor.restore(beforeFind.selection); else editor.focus();
    }
    function updateSelection() {
      clearTimeout(countTimer); countTimer = win.setTimeout(() => { const s = editor.selection(); let count = fullCount; if (s && !same(s)) { const selected = win.getSelection().getRangeAt(0).cloneContents(); for (const control of selected.querySelectorAll('[data-editor-control]')) control.remove(); for (const block of selected.querySelectorAll('[data-block],th,td')) block.after(document.createTextNode(' ')); count = words(selected.textContent); } counter.textContent = countLabel(count); }, 100);
      const s = editor.selection(), active = document.activeElement;
      if (!s || same(s)) dismissed = '';
      if (format.contains(active)) return;
      if (root.contentEditable === 'false' || !s || same(s) || active !== root && !root.contains(active) || !findBar.hidden || JSON.stringify(s) === dismissed) { format.hidden = true; return; }
      const points = [s.anchor, s.focus];
      if (points.some(p => ['code', 'raw', 'rule'].includes(root.querySelector('[data-block="' + p.block + '"]')?.dataset.type)) || s.anchor.row !== s.focus.row || s.anchor.col !== s.focus.col) { format.hidden = true; return; }
      savedSelection = s; format.querySelector('[data-mark="link"]').hidden = s.anchor.block !== s.focus.block;
      const rect = win.getSelection().getRangeAt(0).getBoundingClientRect(), column = root.getBoundingClientRect(), hostRect = host.getBoundingClientRect();
      let top = 0, bottom = win.innerHeight, left = Math.max(8, column.left, hostRect.left), right = Math.min(win.innerWidth - 8, column.right, hostRect.right);
      for (let p = root.parentElement; p; p = p.parentElement) {
        const style = win.getComputedStyle(p), r = p.getBoundingClientRect();
        if (/(auto|scroll|hidden|clip)/.test(style.overflowY)) { top = Math.max(top, r.top); bottom = Math.min(bottom, r.bottom); }
        if (/(auto|scroll|hidden|clip)/.test(style.overflowX)) { left = Math.max(left, r.left); right = Math.min(right, r.right); }
      }
      if (right <= left || rect.top < top || rect.bottom > bottom) { format.hidden = true; return; }
      format.style.maxWidth = right - left + 'px'; format.hidden = false;
      const height = format.offsetHeight, width = format.offsetWidth, above = rect.top - height - 8;
      const y = above >= top ? above : rect.bottom + 8;
      if (y + height > bottom || width > right - left) { format.hidden = true; return; }
      format.style.top = y + 'px'; format.style.left = Math.max(left, Math.min(rect.left + rect.width / 2 - width / 2, right - width)) + 'px';
    }
    function refresh() {
      if (dead) return;
      const data = {};
      const entries = editor.entries(); fullCount = words(entries.map(e => e.text).join('\n'));
      for (const entry of entries) if (entry.language !== undefined) for (const t of tokenize(entry.text, entry.language)) { const r = range(entry, t.start, t.end); if (r) (data[t.kind] ||= []).push(r); }
      painters.set(id, data); updateFind(); updateSelection();
    }
    function schedule() { clearTimeout(timer); timer = win.setTimeout(refresh, 140); }
    function keydown(e) {
      if (e.isComposing || editor.composing || e.target.closest('dialog,.doc-link-dialog')) return;
      const command = epoch.hasCommandMod(e);
      if (command && (e.key.toLowerCase() === 'f' || e.altKey && e.code === 'KeyF')) { e.preventDefault(); e.stopImmediatePropagation(); openFind(e.altKey); }
      else if (e.key === 'Escape' && !findBar.hidden) { e.preventDefault(); e.stopImmediatePropagation(); closeFind(); }
      else if (e.key === 'Escape' && !format.hidden) { e.preventDefault(); e.stopImmediatePropagation(); const wasInside = format.contains(document.activeElement); hideFormat(); if (wasInside) editor.restore(savedSelection); }
      else if (e.key === 'Enter' && (e.target === query || e.target === replacement)) { e.preventDefault(); e.stopImmediatePropagation(); if (e.target === replacement) replace(false); else navigate(e.shiftKey ? -1 : 1); }
      else if (e.key === 'Tab' && e.target === root && !e.shiftKey && !format.hidden) { e.preventDefault(); e.stopImmediatePropagation(); format.firstChild.focus(); }
    }
    const blur = () => { Promise.resolve().then(() => { if (!dead && !format.contains(document.activeElement) && document.activeElement !== root && !root.contains(document.activeElement)) hideFormat(); }); };
    const surfaceBlur = () => hideFormat();
    const observer = new win.MutationObserver(schedule); observer.observe(root, { childList: true, subtree: true, characterData: true, attributes: true, attributeFilter: ['contenteditable'] });
    host.addEventListener('keydown', keydown, true); host.addEventListener('focusout', blur); document.addEventListener('selectionchange', updateSelection); document.addEventListener('scroll', hideFormat, true); win.addEventListener('resize', hideFormat); win.addEventListener('blur', surfaceBlur);
    schedule();
    return { openFind, dispose() { dead = true; clearTimeout(timer); clearTimeout(countTimer); observer.disconnect(); painters.delete(id); paint(); format.remove(); findBar.remove(); counter.remove(); host.removeEventListener('keydown', keydown, true); host.removeEventListener('focusout', blur); document.removeEventListener('selectionchange', updateSelection); document.removeEventListener('scroll', hideFormat, true); win.removeEventListener('resize', hideFormat); win.removeEventListener('blur', surfaceBlur); } };
  }
  const api = { tokenize, words, countLabel, find, mount };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else scope.EpochDocsEditorTools = api;
})(typeof window === 'undefined' ? globalThis : window);
