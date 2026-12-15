/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Lossless Markdown blocks and inert clipboard conversion; shared by the editor and Node regressions.
'use strict';
(function(root) {
  const listPattern = /^( *)([-+*]|\d{1,9}[.)]) +(?:\[([ xX])\] ?)?(.*)$/;
  const fencePattern = /^ {0,3}(`{3,}|~{3,})([^`]*)$/;
  const signature = b => JSON.stringify([b.type, b.text, b.level, b.indent, b.marker, b.checked, b.language, b.rows, b.align]);
  function cells(line) {
    const out = []; let text = '', ticks = 0;
    for (let i = 0; i < line.length; i++) {
      if (line[i] === '\\' && line[i + 1] === '|') { text += '\\|'; i++; continue; }
      if (line[i] === '`') { let end = i + 1; while (line[end] === '`') end++; const n = end - i; ticks = ticks === n ? 0 : ticks || n; text += line.slice(i, end); i = end - 1; continue; }
      if (line[i] === '|' && !ticks) { out.push(text.trim()); text = ''; } else text += line[i];
    }
    out.push(text.trim()); if (line.trimStart().startsWith('|')) out.shift(); if (line.trimEnd().endsWith('|')) out.pop(); return out;
  }
  function parse(markdown) {
    const lines = [], source = String(markdown); let offset = 0;
    for (const raw of source.match(/[^\r\n]*(?:\r\n|\r|\n|$)/g) || []) { if (!raw) continue; const text = raw.replace(/[\r\n]+$/, ''); lines.push({ text, start: offset, end: offset + text.length }); offset += raw.length; }
    const blocks = []; let end = 0;
    const tableAt = i => lines[i]?.text.includes('|') && lines[i + 1]?.text.includes('|') && cells(lines[i].text).length === cells(lines[i + 1].text).length && cells(lines[i + 1].text).every(s => /^:?-{3,}:?$/.test(s));
    const special = i => /^(?: {0,3}#{1,6}\s| {0,3}>| {0,3}(?:`{3,}|~{3,})| {0,3}(?:[-*_] *){3,}$| {4}|\t|<(?!https?:)|\[[^\]]+\]:|!\[\]\((?:epoch|dot)-(?:asset|draw):|:::|\$\$)/.test(lines[i].text) || listPattern.test(lines[i].text) || tableAt(i);
    for (let i = 0; i < lines.length;) {
      if (!lines[i].text.trim()) { i++; continue; }
      const start = i, text = lines[i].text, fence = fencePattern.exec(text), heading = /^ {0,3}(#{1,3}) +(.*)$/.exec(text), list = listPattern.exec(text);
      let b;
      let frontmatterEnd = start + 1;
      if (start === 0 && text === '---') while (frontmatterEnd < lines.length && !/^(?:---|\.\.\.)$/.test(lines[frontmatterEnd].text)) frontmatterEnd++;
      if (start === 0 && text === '---' && frontmatterEnd < lines.length) { i = frontmatterEnd + 1; b = { type: 'raw', text: source.slice(lines[start].start, lines[i - 1].end) }; }
      else if (fence) {
        const close = new RegExp('^ {0,3}' + fence[1][0] + '{' + fence[1].length + ',} *$');
        i++; while (i < lines.length && !close.test(lines[i].text)) i++;
        if (i < lines.length) { b = { type: 'code', language: fence[2].trim(), text: lines.slice(start + 1, i).map(l => l.text).join('\n') }; i++; }
        else b = { type: 'raw', text: source.slice(lines[start].start, lines.at(-1).end) };
      } else if (tableAt(i)) {
        const header = cells(text), align = cells(lines[i + 1].text); i += 2; const rows = [header];
        while (i < lines.length && lines[i].text.trim() && lines[i].text.includes('|')) rows.push(cells(lines[i++].text));
        b = rows.every(r => r.length === header.length) && header.length <= 64 ? { type: 'table', rows, align } : { type: 'raw', text: source.slice(lines[start].start, lines[i - 1].end) };
      } else if (/^ {0,3}([-*_])(?: *\1){2,} *$/.test(text)) { b = { type: 'rule', text: '' }; i++; }
      else if (/^!\[\]\((?:(?:epoch|dot)-asset:[a-f0-9]{32}\.(?:png|jpg|gif|webp)|(?:epoch|dot)-draw:[a-f0-9]{16})\)$/.test(text)) { b = { type: 'image', text: text.slice(4, -1) }; i++; } // a drawing (159) is an image block whose reference is epoch-draw:
      else if (heading) { b = { type: 'heading', level: heading[1].length, text: heading[2].replace(/(?:^|[ \t]+)#+[ \t]*$/, '').trim() }; i++; }
      else if (list) {
        b = { type: list[3] === undefined ? 'list' : 'task', indent: list[1].length, marker: list[2], checked: list[3] !== undefined && list[3] !== ' ', text: list[4] }; i++;
        // Continuations need a richer list grammar; retain the whole item as raw rather than flattening it.
        if (i < lines.length && lines[i].text.trim() && !listPattern.test(lines[i].text) && /^(?: +|\t)/.test(lines[i].text)) {
          while (i < lines.length && lines[i].text.trim() && !listPattern.test(lines[i].text)) i++;
          b = { type: 'raw', text: source.slice(lines[start].start, lines[i - 1].end) };
        }
      } else if (/^ {0,3}> ?/.test(text)) {
        i++; while (i < lines.length && /^ {0,3}> ?/.test(lines[i].text)) i++;
        const contents = lines.slice(start, i).map(l => l.text.replace(/^ {0,3}> ?/, ''));
        b = contents.some(t => /^(?:>|#|[-*] |\d+\. |```)/.test(t)) ? { type: 'raw', text: source.slice(lines[start].start, lines[i - 1].end) } : { type: 'quote', text: contents.join('\n') };
      } else {
        i++; while (i < lines.length && lines[i].text.trim() && !special(i)) i++;
        const content = source.slice(lines[start].start, lines[i - 1].end);
        b = { type: special(start) || (i < lines.length && /^(?:=+|-+) *$/.test(lines[i].text)) ? 'raw' : 'paragraph', text: content };
        if (i < lines.length && /^(?:=+|-+) *$/.test(lines[i].text)) { i++; b.text = source.slice(lines[start].start, lines[i - 1].end); }
      }
      b.before = source.slice(end, lines[start].start); b.source = source.slice(lines[start].start, lines[i - 1].end); b.original = signature(b); blocks.push(b); end = lines[i - 1].end;
    }
    return { blocks, trailing: source.slice(end) };
  }
  function longestRun(text) { let longest = 0; for (const run of text.matchAll(/`+/g)) longest = Math.max(longest, run[0].length); return longest; }
  const destination = url => url.replace(/[\\()]/g, '\\$&');
  function codeSpan(raw) { const tick = '`'.repeat(longestRun(raw) + 1), pad = raw.includes('`') || /^ .* $/.test(raw) && /[^ ]/.test(raw); return tick + (pad ? ' ' + raw + ' ' : raw) + tick; }
  function format(b) {
    if (b.source !== undefined && b.original === signature(b)) return b.source;
    switch (b.type) {
      case 'image': return '![](' + b.text + ')';
      case 'heading': return '#'.repeat(b.level) + ' ' + b.text;
      case 'list': case 'task': return ' '.repeat(b.indent || 0) + (b.marker || '-') + ' ' + (b.type === 'task' ? '[' + (b.checked ? 'x' : ' ') + '] ' : '') + b.text;
      case 'quote': return b.text.split('\n').map(l => '> ' + l).join('\n');
      case 'code': { const fence = '`'.repeat(Math.max(3, longestRun(b.text) + 1)); return fence + (b.language || '') + '\n' + b.text + '\n' + fence; }
      case 'rule': return '---';
      case 'table': { const row = r => '| ' + r.map(c => c.replace(/(?<!\\)\|/g, '\\|').replace(/\r?\n/g, ' ')).join(' | ') + ' |'; return [row(b.rows[0]), row(b.align), ...b.rows.slice(1).map(row)].join('\n'); }
      default: return b.text;
    }
  }
  function keepSource(b, oldText, source, cell, edit) {
    const nextText = cell ? b.rows[cell.row][cell.col] : b.text;
    if (edit ? oldText.slice(edit.start, edit.end) === edit.text : oldText === nextText) return source;
    let from = edit?.start || 0, tail = edit ? oldText.length - edit.end : 0;
    while (!edit && from < oldText.length && from < nextText.length && oldText[from] === nextText[from]) from++;
    while (!edit && tail < oldText.length - from && tail < nextText.length - from && oldText[oldText.length - tail - 1] === nextText[nextText.length - tail - 1]) tail++;
    let cellStart;
    if (cell) {
      const lines = source.match(/[^\r\n]*(?:\r\n|\r|\n|$)/g) || [], row = cell.row + (cell.row ? 1 : 0), line = lines[row], values = cells(line);
      if (values[cell.col] !== oldText) return;
      let cursor = 0;
      for (let i = 0; i <= cell.col; i++) { cellStart = line.indexOf(values[i], cursor); cursor = cellStart + values[i].length; }
      cellStart += lines.slice(0, row).join('').length;
    }
    const offset = point => {
      if (cell) return cellStart + point;
      if (b.type === 'heading') return /^ {0,3}#{1,3} +/.exec(source)[0].length + point;
      if (b.type === 'list' || b.type === 'task') return source.length - oldText.length + point;
      if (!['code', 'quote'].includes(b.type)) return point;
      let visible = 0, raw = 0, lineIndex = 0;
      for (const line of source.match(/[^\r\n]*(?:\r\n|\r|\n|$)/g) || []) {
        if (!line) continue;
        const text = line.replace(/[\r\n]+$/, ''), prefix = b.type === 'quote' ? /^ {0,3}> ?/.exec(text)[0].length : 0;
        if (b.type !== 'code' || lineIndex > 0) { if (point <= visible + text.length - prefix) return raw + prefix + point - visible; visible += text.length - prefix + 1; }
        raw += line.length; lineIndex++;
      }
      return source.length;
    };
    // An inserted fence must still be made longer than its contents by the normal serializer.
    if (b.type === 'code') { const fence = /^ {0,3}(`+|~+)/.exec(source)[1]; if (new RegExp('^ {0,3}' + fence[0] + '{' + fence.length + ',} *$', 'm').test(nextText)) return; }
    if (!edit && ['code', 'quote'].includes(b.type) && oldText.slice(from, oldText.length - tail).includes('\n')) return;
    return source.slice(0, offset(from)) + (edit ? edit.text : nextText.slice(from, nextText.length - tail)) + source.slice(offset(oldText.length - tail));
  }
  const serialize = model => model.blocks.map(b => (b.before || '') + format(b)).join('') + model.trailing;
  function shortcut(text) {
    text = text.replace(/\u00a0/g, ' ');
    const head = /^(#{1,3}) $/.exec(text);
    if (head) return { type: 'heading', level: head[1].length, text: '' };
    if (/^[-*] $/.test(text)) return { type: 'list', marker: text[0], indent: 0, text: '' };
    if (text === '1. ') return { type: 'list', marker: '1.', indent: 0, text: '' };
    if (/^(?:\[\]|\[ \]) $/.test(text)) return { type: 'task', marker: '-', indent: 0, checked: false, text: '' };
    if (text === '> ') return { type: 'quote', text: '' };
    if (text === '```') return { type: 'code', language: '', text: '' };
    if (text === '---') return { type: 'rule', text: '' };
    return null;
  }
  const safeUrl = (url, docExists) => {
    if (/^(?:epoch|dot):\/\/docs\/[a-f0-9]{16}$/.test(url)) return docExists?.(url.slice(-16)) === true ? url : null;
    if (!/^https?:\/\//i.test(url) || /[\s<>"\x00-\x1f\x7f]/.test(url)) return null;
    try { const u = new URL(url); return u.hostname ? u.href : null; } catch { return null; }
  };
  const escape = text => text.replace(/[\\`*_{}\[\]<>~|=]/g, '\\$&');
  // Text nodes retain the source of rendered literals. Splice native edits into that source,
  // so decoded escapes do not turn into active Markdown when adjacent text changes.
  function literal(node) {
    const text = node.textContent || '', old = node._markdownText, source = node._markdownSource;
    const boundaries = raw => { const out = [0]; for (let i = 0; i < raw.length;) { if (raw[i] === '\\' && /[!"#$%&'()*+,\-./:;<=>?@[\\\]^_`{|}~]/.test(raw[i + 1] || '')) i++; out.push(++i); } return out; };
    if (source === undefined) return { source: text, offsets: null };
    let raw = source;
    if (text !== old) {
      let left = 0, right = 0;
      while (left < old.length && left < text.length && old[left] === text[left]) left++;
      while (right < old.length - left && right < text.length - left && old[old.length - 1 - right] === text[text.length - 1 - right]) right++;
      const offsets = source.length === old.length ? null : boundaries(source);
      raw = source.slice(0, offsets ? offsets[left] : left) + text.slice(left, text.length - right) + source.slice(offsets ? offsets[old.length - right] : old.length - right);
      node._markdownSource = raw; node._markdownText = text;
    }
    return { source: raw, offsets: raw.length === text.length ? null : boundaries(raw) };
  }
  function domInline(node, start = 0, end = Infinity, edit) {
    let offset = 0, inserted = false;
    function readText(n, code = false) {
      const base = offset, length = n.textContent.length, from = Math.max(0, start - base), to = Math.min(length, end - base); offset += length;
      if (from > to) return '';
      const value = code ? { source: n.textContent } : literal(n);
      const slice = (a, z) => value.source.slice(value.offsets ? value.offsets[a] : a, value.offsets ? value.offsets[z] : z);
      if (!edit) return slice(from, to);
      const clip = point => Math.max(from, Math.min(to, point - base));
      let replacement = '';
      if (!inserted && edit.start >= base + from && (edit.start < base + to || edit.start === edit.end && edit.start === base + to)) { replacement = edit.literal && !code ? escape(edit.text) : edit.text; inserted = true; }
      return slice(from, clip(edit.start)) + replacement + slice(clip(edit.end), to);
    }
    function visit(n) {
      if (n.dataset?.editorControl !== undefined || (n.dataset?.editorPending !== undefined && n.textContent === '\u200b')) return '';
      if (n.nodeType === 3 || n.tagName === '#TEXT') {
        return readText(n);
      }
      if (n.tagName === 'BR') return '';
      if (n.tagName === 'CODE') {
        const raw = readText(n, true); return raw ? codeSpan(raw) : '';
      }
      const text = Array.from(n.childNodes || []).map(visit).join(''); if (!text) return '';
      switch (n.tagName?.toUpperCase()) {
        case 'STRONG': case 'B': return '**' + text + '**';
        case 'EM': case 'I': return '*' + text + '*';
        case 'MARK': return '==' + text + '==';
        case 'S': case 'DEL': case 'STRIKE': return '~~' + text + '~~';
        case 'A': return n.getAttribute('href') ? '[' + text + '](' + destination(n.getAttribute('href')) + ')' : text;
        default: return text;
      }
    }
    const result = visit(node); return result + (edit && !inserted ? edit.text : '');
  }
  function sourceOffset(node, point) {
    if (node.nodeType === 3 || node.tagName === '#TEXT') return domInline(node, 0, point).length;
    if (node.tagName === 'BR' || node.dataset?.editorControl !== undefined) return 0;
    if (node.tagName === 'CODE') { const raw = node.textContent, span = codeSpan(raw); return (span.length - raw.length) / 2 + point; }
    const prefix = { STRONG: '**', B: '**', EM: '*', I: '*', S: '~~', DEL: '~~', STRIKE: '~~', MARK: '==', A: '[' }[node.tagName] || '';
    let source = prefix.length;
    for (const child of node.childNodes || []) {
      if (child.dataset?.editorControl !== undefined) continue;
      const length = child.textContent.length;
      if (point <= length) return source + sourceOffset(child, point);
      point -= length; source += domInline(child).length;
    }
    return source;
  }
  const decode = s => s.replace(/&(#x[\da-f]+|#\d+|amp|lt|gt|quot|apos|nbsp);/gi, (all, entity) => {
    const names = { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: ' ' }; if (names[entity.toLowerCase()] !== undefined) return names[entity.toLowerCase()];
    const n = entity[1].toLowerCase() === 'x' ? parseInt(entity.slice(2), 16) : Number(entity.slice(1)); return n > 0 && n <= 0x10ffff && !(n >= 0xd800 && n <= 0xdfff) ? String.fromCodePoint(n) : '\ufffd';
  });
  // Tokenise into an inert data tree, never a browser HTML document (even inert DOMParser can fetch images).
  function pasteHTML(html, docExists) {
    const tree = { tag: 'root', children: [] }, stack = [tree], dropped = new Set('script style iframe object embed svg math template noscript head video audio picture source'.split(' ')); let skip = 0;
    for (const token of String(html).match(/<!--[\s\S]*?(?:-->|$)|<![^>]*>|<\/?[a-z][^>"']*(?:(?:"[^"]*"|'[^']*')[^>"']*)*>|[^<]+|</gi) || []) {
      if (token.startsWith('<!')) continue;
      const tag = /^<(\/?)([a-z][\w:-]*)/i.exec(token);
      if (!tag) { if (!skip) stack.at(-1).children.push(decode(token)); continue; }
      const name = tag[2].toLowerCase(), close = !!tag[1];
      if (dropped.has(name)) { if (close) skip = Math.max(0, skip - 1); else if (!/\/>$/.test(token) && !['embed', 'source'].includes(name)) skip++; continue; }
      if (skip) continue;
      if (close) { const i = stack.map(n => n.tag).lastIndexOf(name); if (i > 0) stack.length = i; continue; }
      const attrs = {}; for (const m of token.matchAll(/\s(href|alt|src|type|checked)\s*(?:=\s*(?:"([^"]*)"|'([^']*)'|([^\s>]+)))?/gi)) attrs[m[1].toLowerCase()] = decode(m[2] ?? m[3] ?? m[4] ?? '');
      const node = { tag: name, attrs, children: [] }; stack.at(-1).children.push(node);
      if (!['br', 'hr', 'img', 'input', 'meta', 'link', 'wbr'].includes(name) && !/\/>$/.test(token) && stack.length < 64) stack.push(node);
    }
    const plain = n => typeof n === 'string' ? n : n.children.map(plain).join('');
    function md(n, depth = 0) {
      if (typeof n === 'string') return escape(n);
      if (n.tag === 'ol') n.children.filter(c => c.tag === 'li').forEach((c, i) => c.ordered = i + 1);
      const t = ['pre', 'code', 'table'].includes(n.tag) ? '' : n.children.map(c => md(c, depth + (n.tag === 'ul' || n.tag === 'ol' ? 1 : 0))).join('');
      switch (n.tag) {
        case 'strong': case 'b': return '**' + t + '**';
        case 'em': case 'i': return '*' + t + '*';
        case 'mark': return '==' + t + '==';
        case 's': case 'del': case 'strike': return '~~' + t + '~~';
        case 'code': { return codeSpan(plain(n)); }
        case 'pre': return '\n\n' + format({ type: 'code', language: '', text: plain(n) }) + '\n\n';
        case 'a': { const url = safeUrl(n.attrs.href || '', docExists); return url ? '[' + t + '](' + destination(url) + ')' : t; }
        case 'img': { const url = safeUrl(n.attrs.src || ''); return url ? '![' + escape(n.attrs.alt || '') + '](' + destination(url) + ')' : escape(n.attrs.alt || ''); }
        case 'input': return n.attrs.type === 'checkbox' ? '[' + ('checked' in n.attrs ? 'x' : ' ') + '] ' : '';
        case 'br': return '\n'; case 'hr': return '\n\n---\n\n';
        case 'h1': case 'h2': case 'h3': return '\n\n' + '#'.repeat(Number(n.tag[1])) + ' ' + t.trim() + '\n\n';
        case 'li': return '  '.repeat(Math.max(0, depth - 1)) + (n.ordered ? n.ordered + '. ' : '- ') + t.trim() + '\n';
        case 'ol': return '\n' + t + '\n';
        case 'ul': return '\n' + t + '\n';
        case 'blockquote': return '\n\n' + t.trim().split('\n').map(l => '> ' + l).join('\n') + '\n\n';
        case 'table': { const rows = []; const walk = n => { if (n.tag === 'tr') rows.push(n.children.filter(c => c.tag === 'td' || c.tag === 'th').map(c => c.children.map(x => md(x)).join('').trim())); else if (n.children) n.children.forEach(walk); }; walk(n); if (!rows.length) return ''; const width = rows.reduce((width, row) => Math.max(width, row.length), 0); rows.forEach(r => { while (r.length < width) r.push(''); }); return '\n\n' + format({ type: 'table', rows, align: Array(width).fill('---') }) + '\n\n'; }
        case 'div': case 'p': case 'section': case 'article': return '\n\n' + t.trim() + '\n\n';
        default: return t;
      }
    }
    const converted = parse(md(tree).trim());
    for (const b of converted.blocks) b.before = b.before.replace(/\n{3,}/g, '\n\n');
    return serialize(converted);
  }
  class History {
    constructor(value) { this.reset(value); }
    reset(value) { this.value = value; this.past = []; this.future = []; this.group = ''; this.at = 0; }
    record(value, group = '', now = Date.now()) { if (value.title === this.value.title && value.markdown === this.value.markdown) { this.value = value; return; } if (!['typing', 'title'].includes(group) || group !== this.group || now - this.at > 800) this.past.push(this.value); this.past = this.past.slice(-100); this.value = value; this.future = []; this.group = group; this.at = now; }
    breakGroup() { this.group = ''; }
    undo() { if (!this.past.length) return null; this.future.push(this.value); this.value = this.past.pop(); this.group = ''; return this.value; }
    redo() { if (!this.future.length) return null; this.past.push(this.value); this.value = this.future.pop(); this.group = ''; return this.value; }
  }
  const api = { parse, serialize, format, signature, cells, shortcut, safeUrl, domInline, pasteHTML, History, longestRun, codeSpan, destination, sourceOffset, keepSource };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.EpochDocsBlocks = api;
})(typeof window === 'undefined' ? globalThis : window);
