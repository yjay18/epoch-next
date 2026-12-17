/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Reply Markdown only: model text never becomes HTML, attributes or image requests.
'use strict';
(function(root) {
  const FENCE = /^ {0,3}(`{3,}|~{3,})(.*)$/;
  const LIST = /^( *)([-+*]|\d{1,9}[.)]) +(.*)$/;
  const HEAD = /^ {0,3}(#{1,4})[ \t]+(.*)$/;
  const RULE = /^ {0,3}([-*_])(?: *\1){2,} *$/;
  const punctuation = c => !!c && /[\p{P}\p{S}]/u.test(c);
  const space = c => !c || /\s/.test(c);
  function safeUrl(text, docExists, internalUrl) {
    if (internalUrl) {
      const mapped = internalUrl(text);
      if (mapped) return mapped;
    }
    const id = /^(?:epoch|dot):\/\/docs\/([a-f0-9]{16})$/.exec(text)?.[1];
    if (id) return docExists?.(id) === true ? text : null;
    if (!/^https?:\/\//i.test(text) || /[\s<>"\x00-\x1f\x7f]/.test(text)) return null;
    try { const url = new URL(text); return url.hostname && ['http:', 'https:'].includes(url.protocol) ? url.href : null; } catch { return null; }
  }
  function pairs(text) {
    const stack = [], ends = new Map(), ticks = new Map(), nextTick = new Map(), angles = new Map();
    let angleEnd = -1;
    for (let i = text.length - 1; i >= 0; i--) { if (text[i] === '>') angleEnd = i; else if (text[i] === '<' && angleEnd !== -1) angles.set(i, angleEnd); }
    for (let i = 0; i < text.length; i++) {
      const c = text[i];
      if (c === '\\') { i++; continue; }
      if (c === '`') {
        let end = i + 1; while (text[end] === c) end++;
        if (!ticks.has(end - i)) ticks.set(end - i, []);
        ticks.get(end - i).push(i); i = end - 1; continue;
      }
      if (c === '[' || c === '(') stack.push(i);
      else if ((c === ']' && text[stack.at(-1)] === '[') || (c === ')' && text[stack.at(-1)] === '(')) ends.set(stack.pop(), i);
    }
    for (const positions of ticks.values()) for (let i = 0; i < positions.length - 1; i++) nextTick.set(positions[i], positions[i + 1]);
    return { ends, nextTick, angles };
  }
  function render(source, options = {}) {
    const document = options.document || root.document;
    const el = (tag, cls, text) => { const node = document.createElement(tag); if (cls) node.className = cls; if (text != null) node.textContent = text; return node; };
    const textNode = text => document.createTextNode(text);
    function inline(parent, text, links = true, mapOffsets = options.mapOffsets || [], sourceBase = 0) {
      const noteTokens = new Map((options.notesSyntax?.inline(text) || []).map(t => [t.start, t]));
      const { ends, nextTick, angles } = pairs(text), tokens = [], active = [];
      const openers = Object.fromEntries(['*', '_', '~', '='].map(c => [c, Array.from({ length: 6 }, () => [])]));
      let buffer = [], bufferStart = 0;
      const flush = end => { if (buffer.length) { tokens.push({ text: buffer.join(''), source: text.slice(bufferStart, end), start: bufferStart, end }); buffer = []; } bufferStart = end; };
      for (let i = 0; i < text.length;) {
        const c = text[i], note = noteTokens.get(i);
        if (note && links) { flush(i); tokens.push({ tag: 'span', cls: note.type === 'tag' ? 'doc-tag' : 'doc-wikilink', noteTitle: note.type === 'link' ? note.value : undefined, text: text.slice(i, note.end), start: i, end: note.end }); i = note.end; bufferStart = i; continue; }
        if (c === '\\' && /[!"#$%&'()*+,\-./:;<=>?@[\\\]^_`{|}~]/.test(text[i + 1] || '')) { buffer.push(text[i + 1]); i += 2; continue; }
        if (c === '\n') { flush(i); tokens.push({ tag: 'br', start: i, end: i + 1 }); i++; bufferStart = i; continue; }
        if (c === '`') {
          let end = i + 1; while (text[end] === '`') end++;
          const close = nextTick.get(i);
          if (close != null) {
            flush(i); let code = text.slice(end, close).replace(/\n/g, ' ');
            if (/^ .* $/.test(code) && /[^ ]/.test(code)) code = code.slice(1, -1);
            tokens.push({ tag: 'code', cls: 'ic', text: code, start: i, end: close + end - i, contentStart: end + (text.slice(end, close).length > code.length ? 1 : 0) }); i = close + end - i; bufferStart = i; continue;
          }
          buffer.push(text.slice(i, end)); i = end; continue;
        }
        const image = c === '!' && text[i + 1] === '[', start = image ? i + 1 : i;
        const labelEnd = text[start] === '[' ? ends.get(start) : null;
        const urlEnd = labelEnd != null && text[labelEnd + 1] === '(' ? ends.get(labelEnd + 1) : null;
        if (urlEnd != null) {
          const raw = text.slice(labelEnd + 2, urlEnd).replace(/\\([\\()])/g, '$1'), destination = raw.startsWith('<') && raw.endsWith('>') ? raw.slice(1, -1) : raw;
          const url = safeUrl(destination, options.docExists, options.internalUrl);
          if (links && !image && url) { flush(i); tokens.push({ tag: 'a', text: text.slice(i + 1, labelEnd), url, rich: true, start: i, end: urlEnd + 1, contentStart: i + 1 }); bufferStart = urlEnd + 1; }
          else buffer.push(text.slice(i, urlEnd + 1));
          i = urlEnd + 1; continue;
        }
        if (c === '<') {
          const end = angles.get(i);
          if (end != null) {
            const raw = text.slice(i + 1, end), url = links && safeUrl(raw, options.docExists, options.internalUrl);
            if (url) { flush(i); tokens.push({ tag: 'a', text: raw, url, start: i, end: end + 1, contentStart: i + 1 }); bufferStart = end + 1; } else buffer.push(text.slice(i, end + 1));
            i = end + 1; continue;
          }
        }
        if (links && options.internalUrl && /^(?:epoch|dot):\/\//i.test(text.slice(i, i + 10)) && (i === 0 || !/[\p{L}\p{N}]/u.test(text[i - 1]))) {
          let end = i;
          while (end < text.length && !/[\s<>"`]/.test(text[end])) end++;
          while (end > i && /[.,;:!?\]\}*_'~)]/.test(text[end - 1])) end--;
          const raw = text.slice(i, end), url = safeUrl(raw, options.docExists, options.internalUrl);
          if (url) { flush(i); tokens.push({ tag: 'a', text: raw, url, start: i, end, contentStart: i }); i = end; bufferStart = i; continue; }
          buffer.push(raw); i = end; continue;
        }
        if (links && (c === 'h' || c === 'H') && /^https?:\/\//i.test(text.slice(i, i + 8)) && (i === 0 || !/[\p{L}\p{N}]/u.test(text[i - 1]))) {
          let end = i, balance = 0;
          while (end < text.length && !/[\s<>"`]/.test(text[end])) {
            if (text[end] === '(') balance++;
            if (text[end] === ')' && --balance < 0) break;
            end++;
          }
          while (end > i && /[.,;:!?\]\}*_'~]/.test(text[end - 1])) end--;
          const raw = text.slice(i, end), url = safeUrl(raw);
          if (url) { flush(i); tokens.push({ tag: 'a', text: raw, url, start: i, end, contentStart: i }); i = end; bufferStart = i; continue; }
          buffer.push(raw); i = end; continue;
        }
        if (c === '*' || c === '_' || c === '~' || c === '=') {
          let end = i + 1; while (text[end] === c) end++;
          const before = text[i - 1], after = text[end];
          const left = !space(after) && (!punctuation(after) || space(before) || punctuation(before));
          const right = !space(before) && (!punctuation(before) || space(after) || punctuation(after));
          const canOpen = left && (c !== '_' || !right || punctuation(before));
          const canClose = right && (c !== '_' || !left || punctuation(after));
          flush(i); const token = { start: i, end, text: c, count: end - i, original: end - i, canClose, position: tokens.length, open: [], close: [] };
          token.bucket = (canClose ? 3 : 0) + token.original % 3; tokens.push(token);
          if (!['~', '='].includes(c) || token.count === 2) {
            while (canClose && token.count) {
              let opener = null;
              for (const bucket of openers[c]) {
                const candidate = bucket.at(-1);
                if (!candidate) continue;
                // CommonMark's rule of three keeps intraword runs from stealing an outer pair.
                if (!['~', '='].includes(c) && (canOpen || candidate.canClose) && (candidate.original + token.original) % 3 === 0 && (candidate.original % 3 || token.original % 3)) continue;
                if (!opener || candidate.position > opener.position) opener = candidate;
              }
              if (!opener) break;
              // A delimiter cannot cross a pair already closed by another marker.
              while (active.at(-1) !== opener) { const dropped = active.pop(); openers[dropped.text][dropped.bucket].pop(); }
              const count = ['~', '='].includes(c) ? 2 : opener.count >= 2 && token.count >= 2 ? 2 : 1;
              const tag = { name: c === '=' ? 'mark' : c === '~' ? 's' : count === 2 ? 'strong' : 'em', marker: c.repeat(count) };
              opener.open.push(tag); token.close.push(tag); opener.count -= count; token.count -= count;
              if (!opener.count) { active.pop(); openers[c][opener.bucket].pop(); }
            }
            if (canOpen && token.count) { active.push(token); openers[c][token.bucket].push(token); }
          }
          i = end; bufferStart = i; continue;
        }
        buffer.push(c); i++;
      }
      flush(text.length); const parents = [parent]; let visible = 0;
      for (const token of tokens) {
        let anchor, labelPoints;
        if (token.tag === 'a') {
          anchor = options.link ? options.link('', token.url) : el('a', 'link');
          anchor.href = token.url; anchor.target = '_blank'; anchor.rel = 'noopener noreferrer';
          labelPoints = mapOffsets.map(point => ({ source: point.source - token.contentStart }));
          if (token.rich) inline(anchor, token.text, false, labelPoints, sourceBase + token.contentStart); else anchor.append(textNode(token.text));
        }
        if (options.editor) {
          const length = anchor ? anchor.textContent.length : token.close ? token.count : token.tag === 'br' ? 1 : token.text.length;
          for (const [index, point] of mapOffsets.entries()) {
            if (point.source < token.start || point.source > token.end) continue;
            let relative = point.source - (token.contentStart ?? token.start);
            if (anchor && token.rich) relative = labelPoints[index].visible ?? (relative < 0 ? 0 : length);
            if (token.close) relative -= token.close.reduce((sum, tag) => sum + tag.marker.length, 0);
            else if (!token.tag && token.source) relative = token.source.slice(0, Math.max(0, relative)).replace(/\\([!"#$%&'()*+,\-./:;<=>?@[\\\]^_`{|}~])/g, '$1').length;
            point.visible = visible + Math.max(0, Math.min(length, relative));
          }
          visible += length;
        }
        if (token.close) {
          for (const tag of token.close) { if (tag.shown) parents.pop(); else parents.at(-1).append(textNode(tag.marker)); }
          if (token.count) parents.at(-1).append(textNode(token.text.repeat(token.count)));
          for (const tag of token.open.slice().reverse()) {
            // Bound DOM depth too, so hostile 64k delimiter runs stay cheap in Chromium.
            tag.shown = parents.length < 65;
            if (tag.shown) { const node = el(tag.name); parents.at(-1).append(node); parents.push(node); }
            else parents.at(-1).append(textNode(tag.marker));
          }
        } else if (token.tag === 'a') {
          parents.at(-1).append(anchor);
        } else if (token.tag === 'span' && token.cls) {
          const n = el('span', token.cls);
          const parts = token.noteTitle ? [token.text.slice(0, 2), token.text.slice(2, -2), token.text.slice(-2)] : [token.text];
          let offset = token.start;
          parts.forEach((part, i) => {
            const literal = textNode(part); literal._markdownSource = literal._markdownText = part;
            if (options.editor) literal._markdownStart = sourceBase + offset;
            if (token.noteTitle && i !== 1) { const delimiter = el('span', 'doc-wiki-delimiter'); delimiter.append(literal); n.append(delimiter); }
            else n.append(literal);
            offset += part.length;
          });
          if (token.noteTitle) { n.dataset.noteTitle = token.noteTitle; n.setAttribute('role', 'link'); n.tabIndex = 0; }
          parents.at(-1).append(n);
        } else if (token.tag) {
          const node = el(token.tag, token.cls, token.text);
          if (options.editor && token.tag === 'code') { node._markdownStart = sourceBase + token.start; node._markdownEnd = sourceBase + token.end; }
          parents.at(-1).append(node);
        }
        else {
          const node = textNode(token.text);
          if (options.editor) { node._markdownSource = token.source; node._markdownText = token.text; node._markdownStart = sourceBase + token.start; }
          parents.at(-1).append(node);
        }
      }
    }
    function cells(line) {
      const row = [], chunks = []; let ticks = 0;
      for (let i = 0; i < line.length; i++) {
        const c = line[i];
        if (c === '\\' && i + 1 < line.length) { if (line[i + 1] !== '|') chunks.push(c); chunks.push(line[++i]); continue; }
        if (c === '`') { let end = i + 1; while (line[end] === '`') end++; const count = end - i; ticks = ticks === count ? 0 : ticks || count; chunks.push(line.slice(i, end)); i = end - 1; continue; }
        if (c === '|' && !ticks) { row.push(chunks.join('').trim()); chunks.length = 0; } else chunks.push(c);
      }
      row.push(chunks.join('').trim());
      if (line.trimStart().startsWith('|')) row.shift();
      if (line.trimEnd().endsWith('|') && row.at(-1) === '') row.pop();
      return row;
    }
    const tableHeader = (lines, i) => {
      if (!lines[i]?.includes('|') || !lines[i + 1]?.includes('|')) return null;
      const header = cells(lines[i]), separators = cells(lines[i + 1]);
      // Bound padding for sparse rows: table output must stay proportional to reply size.
      return header.length && header.length <= 64 && header.length === separators.length && separators.every(c => /^:?-+:?$/.test(c)) ? separators.map(c => c.startsWith(':') ? c.endsWith(':') ? 'center' : 'left' : c.endsWith(':') ? 'right' : 'left') : null;
    };
    const blockStart = (lines, i) => FENCE.test(lines[i]) || HEAD.test(lines[i]) || RULE.test(lines[i]) || /^ {0,3}>/.test(lines[i]) || LIST.test(lines[i]) || tableHeader(lines, i);
    function blocks(lines, depth = 0) {
      const fragment = document.createDocumentFragment();
      if (depth >= 64) { fragment.append(el('p', 'markdown-raw', lines.join('\n'))); return fragment; }
      for (let i = 0; i < lines.length;) {
        const line = lines[i], fence = FENCE.exec(line);
        if (!line.trim()) { i++; continue; }
        if (fence && (fence[1][0] !== '`' || !fence[2].includes('`'))) {
          const close = new RegExp('^ {0,3}' + fence[1][0] + '{' + fence[1].length + ',} *$');
          let end = i + 1; while (end < lines.length && !close.test(lines[end])) end++;
          if (end === lines.length) { fragment.append(el('p', 'markdown-raw', lines.slice(i).join('\n'))); break; }
          const text = lines.slice(i + 1, end).join('\n'), lang = fence[2].trim().split(/\s/)[0];
          fragment.append(options.codeBlock ? options.codeBlock(lang, text) : el('pre', null, null));
          if (!options.codeBlock) fragment.lastChild.append(el('code', null, text));
          i = end + 1; continue;
        }
        const heading = HEAD.exec(line);
        if (heading) {
          let text = heading[2].trim(), end = text.length;
          while (text[end - 1] === '#') end--;
          if (end < text.length && (end === 0 || /\s/.test(text[end - 1]))) text = text.slice(0, end).trimEnd();
          const node = el('h' + heading[1].length, 'h'); inline(node, text); fragment.append(node); i++; continue;
        }
        if (RULE.test(line)) { fragment.append(el('hr')); i++; continue; }
        if (/^ {0,3}>/.test(line)) {
          const quote = [];
          while (i < lines.length && /^ {0,3}>/.test(lines[i])) quote.push(lines[i++].replace(/^ {0,3}> ?/, ''));
          const node = el('blockquote'); node.append(blocks(quote, depth + 1)); fragment.append(node); continue;
        }
        const align = tableHeader(lines, i);
        if (align) {
          let end = i + 2; while (end < lines.length && lines[end].trim() && lines[end].includes('|') && !FENCE.test(lines[end])) end++;
          const partialRow = end === lines.length - 1 && lines[end].trim() && !blockStart(lines, end);
          if (options.streaming && (end === lines.length || partialRow)) { if (partialRow) end++; fragment.append(el('p', 'markdown-raw', lines.slice(i, end).join('\n'))); i = end; continue; }
          const wrapper = el('div', 'markdown-table'), table = el('table'), head = el('thead'), body = el('tbody');
          wrapper.tabIndex = 0; wrapper.setAttribute('role', 'region'); wrapper.setAttribute('aria-label', 'Table');
          for (let row = i; row < end; row++) {
            if (row === i + 1) continue;
            const tr = el('tr'), values = cells(lines[row]);
            for (let col = 0; col < align.length; col++) { const cell = el(row === i ? 'th' : 'td', 'align-' + align[col]); if (row === i) cell.setAttribute('scope', 'col'); inline(cell, values[col] || ''); tr.append(cell); }
            (row === i ? head : body).append(tr);
          }
          table.append(head, body); wrapper.append(table); fragment.append(wrapper); i = end; continue;
        }
        if (options.streaming && line.includes('|')) {
          let end = i + 1; while (end < lines.length && lines[end].trim() && !blockStart(lines, end)) end++;
          fragment.append(el('p', 'markdown-raw', lines.slice(i, end).join('\n'))); i = end; continue;
        }
        const first = LIST.exec(line);
        if (first) {
          const indent = first[1].length, ordered = /\d/.test(first[2]), list = el(ordered ? 'ol' : 'ul');
          if (ordered) list.start = parseInt(first[2], 10);
          while (i < lines.length) {
            const match = LIST.exec(lines[i]);
            if (!match || match[1].length !== indent || /\d/.test(match[2]) !== ordered || RULE.test(lines[i])) break;
            const item = el('li'), content = [match[3]], width = match[0].length - match[3].length;
            i++;
            while (i < lines.length) {
              if (!lines[i].trim()) { if (i + 1 < lines.length && lines[i + 1].startsWith(' '.repeat(width))) { content.push(''); i++; continue; } break; }
              const next = LIST.exec(lines[i]);
              if (next && next[1].length <= indent) break;
              if (next && next[1].length > indent) content.push(lines[i++].slice(Math.min(width, next[1].length)));
              else if (lines[i].startsWith(' '.repeat(width))) content.push(lines[i++].slice(width));
              else if (!blockStart(lines, i)) content.push(lines[i++].trimStart());
              else break;
            }
            const task = /^\[([ xX])\](?: +(.*))?$/.exec(content[0]);
            if (task) { content[0] = task[2] || ''; item.className = 'task-item'; const box = el('input'); box.type = 'checkbox'; box.disabled = true; box.checked = task[1] !== ' '; box.setAttribute('aria-label', box.checked ? 'Complete' : 'Incomplete'); item.append(box); }
            const rendered = blocks(content, depth + 1);
            if (rendered.firstChild?.tagName === 'P') { const p = rendered.firstChild; item.append(...Array.from(p.childNodes)); p.remove(); }
            item.append(rendered); list.append(item);
            if (!lines[i]?.trim()) {
              let next = i; while (next < lines.length && !lines[next].trim()) next++;
              const sibling = LIST.exec(lines[next] || '');
              if (!sibling || sibling[1].length !== indent || /\d/.test(sibling[2]) !== ordered) break;
              i = next;
            }
          }
          fragment.append(list); continue;
        }
        const paragraph = [];
        do { const text = lines[i++]; paragraph.push(text.endsWith('\\') ? text.slice(0, -1) : text.trimEnd()); } while (i < lines.length && lines[i].trim() && !blockStart(lines, i));
        const node = el('p'); inline(node, paragraph.join('\n')); fragment.append(node);
      }
      return fragment;
    }
    if (options.inlineOnly) { const fragment = document.createDocumentFragment(); inline(fragment, String(source)); return fragment; }
    return blocks(String(source).replace(/\r\n?/g, '\n').split('\n'));
  }
  const api = { render, safeUrl };
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  else root.EpochChatMarkdown = api;
})(typeof window === 'undefined' ? globalThis : window);
