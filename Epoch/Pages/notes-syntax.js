/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Shared inert note syntax; the derived index never supplies authority or executable markup.
'use strict';
(function(root) {
  const encode = title => title.replace(/[\\\[\]]/g, '\\$&');
  const word = c => !!c && /[\p{L}\p{N}_/-]/u.test(c);
  function inline(text, base = 0) {
    const out = [], ends = new Map(), stack = [], ticks = new Map(), nextTick = new Map(), angles = new Map();
    let angleEnd = -1; for (let i = text.length - 1; i >= 0; i--) { if (text[i] === '>') angleEnd = i; else if (text[i] === '<' && angleEnd >= 0) angles.set(i, angleEnd); }
    for (let i = 0; i < text.length; i++) {
      const c = text[i]; if (c === '\\') { i++; continue; }
      if (c === '`') { let z = i + 1; while (text[z] === '`') z++; const n = z - i; if (!ticks.has(n)) ticks.set(n, []); ticks.get(n).push(i); i = z - 1; continue; }
      if ('[('.includes(c)) stack.push(i);
      else if (c === ']' && text[stack.at(-1)] === '[' || c === ')' && text[stack.at(-1)] === '(') ends.set(stack.pop(), i);
    }
    for (const rows of ticks.values()) for (let i = 0; i + 1 < rows.length; i++) nextTick.set(rows[i], rows[i + 1]);
    for (let i = 0; i < text.length;) {
      const c = text[i];
      if (c === '\\') { i += 2; continue; }
      if (c === '`') { let z = i + 1; while (text[z] === '`') z++; i = nextTick.has(i) ? nextTick.get(i) + z - i : z; continue; }
      if (c === '<') { const z = angles.get(i); if (z !== undefined) { i = z + 1; continue; } }
      if ((i === 0 || !word(text[i - 1])) && /[a-z]/i.test(c)) {
        const scheme = /^[a-z][a-z\d+.-]*/i.exec(text.slice(i))[0];
        if (text[i + scheme.length] === ':' || /^www\./i.test(scheme)) { i += /^[^\s<>]*/.exec(text.slice(i))[0].length; continue; }
        // Skip the failed scheme as one run, so dotted prose cannot trigger repeated long scans.
        i += scheme.length; continue;
      }
      if (text.startsWith('[[', i) && ends.get(i) === ends.get(i + 1) + 1) {
        const z = ends.get(i) + 1, title = text.slice(i + 2, z - 2).trim().replace(/\\([\\\[\]])/g, '$1');
        if (title && title.length <= 200 && !/[\r\n\x00-\x1f]/.test(title)) out.push({ type: 'link', value: title, start: base + i, end: base + z });
        i = z; continue;
      }
      if (c === '[' && ends.has(i)) { const z = ends.get(i) + 1; if ((text[z] === '(' || text[z] === '[') && ends.has(z)) { i = ends.get(z) + 1; continue; } }
      if (c === '#') {
        const previous = /[\uDC00-\uDFFF]/.test(text[i - 1] || '') ? text.slice(i - 2, i) : text[i - 1];
        const tag = !word(previous) && previous !== '#' && /^#[\p{L}\p{N}_/-]+/u.exec(text.slice(i));
        if (tag) { const z = i + tag[0].length; out.push({ type: 'tag', value: tag[0].slice(1).toLowerCase(), start: base + i, end: base + z }); i = z; continue; }
      }
      i++;
    }
    return out;
  }
  function scan(markdown) {
    const out = [], lists = []; let fence = null, offset = 0, chunk = '', chunkStart = 0;
    const flush = () => { for (const token of inline(chunk, chunkStart)) out.push(token); chunk = ''; };
    for (const line of markdown.split(/(?<=\n)/)) {
      // Container removal is for detection only; token offsets still address the original source.
      const unquoted = line.replace(/^(?: {0,3}> ?)+/, ''), indentation = /^ */.exec(unquoted)[0].length;
      if (fence && unquoted.trim() && indentation < fence.indent) fence = null;
      let body = unquoted, indent = 0;
      if (fence) { indent = fence.indent; body = body.slice(indent); }
      else {
        while (unquoted.trim() && lists.length && lists.at(-1) > indentation) lists.pop();
        indent = lists.at(-1) || 0; body = body.slice(indent);
        let marker;
        while ((marker = /^ {0,3}(?:[-+*]|\d{1,9}[.)])[ \t]+/.exec(body))) { indent += marker[0].length; lists.push(indent); body = body.slice(marker[0].length); }
      }
      const match = /^ {0,3}(`{3,}|~{3,})(.*)/.exec(body);
      if (fence) { if (match && match[1][0] === fence.run[0] && match[1].length >= fence.run.length && !match[2].trim()) fence = null; }
      else if (match) { flush(); fence = { run: match[1], indent }; }
      else if (/^(?: {4}|\t)/.test(body) || /^ {0,3}\[[^\]]+\]:/.test(body)) flush();
      else { if (!chunk) chunkStart = offset; chunk += line; }
      offset += line.length;
    }
    flush(); return out;
  }
  function rename(markdown, oldTitle, title) {
    const matches = scan(markdown).filter(t => t.type === 'link' && t.value.toLowerCase() === oldTitle.toLowerCase());
    let next = '', at = 0; for (const t of matches) { next += markdown.slice(at, t.start) + '[[' + encode(title) + ']]'; at = t.end; } return next + markdown.slice(at);
  }
  function resolveTitle(notes, title) {
    const key = title.toLowerCase(); let match;
    for (const note of notes) if (note.deletedAt === undefined && note.title.toLowerCase() === key && (!match || note.updatedAt > match.updatedAt)) match = note;
    return match;
  }
  const api = { encode, inline, scan, rename, resolveTitle };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.EpochNotesSyntax = api;
})(typeof window === 'undefined' ? globalThis : window);
