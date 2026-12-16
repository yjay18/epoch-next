/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Whiteboard scene rules and geometry as pure functions (§159, §161): shared by the page, main's validation and the Node checks.
// World coordinates are doubles. Every element carries `k`, the size of one of its own units in world units (1 / the zoom it
// was made at), so strokes, text and roughness look the same at any depth; geometry for drawing is built in those local units.
(function (root) {
'use strict';
const SHAPES = ['rect', 'ellipse', 'diamond', 'triangle', 'hexagon', 'star', 'cloud', 'pill', 'para', 'document', 'cylinder', 'sticky', 'frame'];
const TYPES = ['pen', 'line', 'arrow', 'text', 'image', 'card', ...SHAPES]; // card: §181, a board card
const COLOURS = ['ink', 'muted', 'accent', 'blue', 'green', 'red', 'yellow', 'purple', 'pink', 'teal', 'orange', 'brown'], WIDTHS = [1, 2, 4], ROUGH = [0, 1, 2];
const FILL_STYLES = ['hachure', 'cross', 'tint', 'solid'], FONTS = ['hand', 'sans', 'mono', 'serif', 'dots', 'round'], ALIGNS = ['left', 'center', 'right'];
const HEX = /^#[0-9a-f]{6}$/i, validColour = c => typeof c === 'string' && (COLOURS.includes(c) || HEX.test(c));
const DASHES = ['dashed', 'dotted'], ROUTES = ['elbow', 'curve'], HEADS = ['none', 'arrow', 'dot', 'bar', 'triangle', 'triangle_outline', 'diamond', 'diamond_outline', 'circle', 'circle_outline', 'crowfoot_one', 'crowfoot_many', 'crowfoot_one_or_many', 'crowfoot_zero_or_many', 'crowfoot_zero_or_one'], PAPERS = ['white', 'look'];
const LIMITS = { elements: 5000, points: 20000, text: 5000, bytes: 4 * 1024 * 1024, coord: 1e9, size: [1e-7, 1e9], k: [1e-9, 1e9], zoom: [1e-3, 1e5] };
const ASSET = /^(?:epoch|dot)-asset:[a-f0-9]{32}\.(?:png|jpg|gif|webp)$/, ID = /^[a-z0-9]{8}$/;
// White paper is the same in every Look; the Look's own paper takes its colours from the Look and these hues by its brightness.
const WHITE = { paper: '#ffffff', ink: '#1b1b1d', muted: '#8a8883', accent: '#ff5a1f', blue: '#2f6fde', green: '#2f9e63', red: '#d9453d', yellow: '#d99b00', purple: '#7c4dff', pink: '#d6336c', teal: '#0c8599', orange: '#e8590c', brown: '#8d5b2d' };
const HUES = {
  dark: { blue: '#6ea3ff', green: '#5fd08f', red: '#ff7a70', yellow: '#ffd43b', purple: '#b197fc', pink: '#f783ac', teal: '#3bc9db', orange: '#ff922b', brown: '#c89b6e' },
  light: { blue: WHITE.blue, green: WHITE.green, red: WHITE.red, yellow: WHITE.yellow, purple: WHITE.purple, pink: WHITE.pink, teal: WHITE.teal, orange: WHITE.orange, brown: WHITE.brown }
};
const bad = () => { throw Error('Invalid drawing'); };
const num = (v, lo = -LIMITS.coord, hi = LIMITS.coord) => typeof v === 'number' && Number.isFinite(v) && v >= lo && v <= hi;
const linear = type => type === 'pen' || type === 'line' || type === 'arrow';
const connector = e => e.type === 'line' || e.type === 'arrow';
const closed = e => SHAPES.includes(e.type) || e.type === 'card';
const K = e => e.k || 1;
const HAND = '"Excalifont", "Noteworthy", "Chalkboard SE", "Bradley Hand", cursive'; // §309: bundled SIL OFL Excalifont with OS fallbacks
const FONT_STACKS = { dots: '"Doto", "Geist Mono", ui-monospace, monospace', round: '"Nunito", "Arial Rounded MT Bold", system-ui, sans-serif', hand: HAND, sans: '"Geist", Inter, system-ui, -apple-system, sans-serif', mono: '"Geist Mono", ui-monospace, SFMono-Regular, Menlo, monospace', serif: 'Georgia, "Iowan Old Style", "Times New Roman", serif' };
const fontOf = (font, sceneHand, bodySans) => font ? (font === 'sans' && bodySans ? bodySans : FONT_STACKS[font] || FONT_STACKS.sans) : (sceneHand ? HAND : bodySans || FONT_STACKS.sans);
const resolveColour = (pal, c) => pal[c] || (HEX.test(c) ? c : pal.ink);
const fillStyleOf = e => e.fillStyle || (e.solid ? 'solid' : 'tint');
const turnable = e => SHAPES.includes(e.type) && e.type !== 'frame' || e.type === 'text' || e.type === 'image';
/** A point turned by the element's own rotation about its centre (sign -1 turns it back into the element's frame). */
function turn(e, x, y, sign = 1) {
  if (!e.r) return { x, y };
  const cx = e.x + e.w / 2, cy = e.y + e.h / 2, c = Math.cos(e.r * sign), n = Math.sin(e.r * sign), dx = x - cx, dy = y - cy;
  return { x: cx + dx * c - dy * n, y: cy + dx * n + dy * c };
}

/** look: { fg, muted, accent, bg } as CSS colours. @returns the colours a scene on this paper draws with */
function palette(paper, look) {
  if (paper === 'dark') return palette('look', {bg:'#101113',fg:'#ecebe6',muted:'#999992',accent:'#ff6a2b'});
  if (paper !== 'look' || !look) return { ...WHITE };
  const m = /^#?([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})/i.exec(String(look.bg).trim()), light = m ? (parseInt(m[1], 16) * 299 + parseInt(m[2], 16) * 587 + parseInt(m[3], 16) * 114) / 1000 > 140 : false;
  return { paper: look.bg, ink: look.fg, muted: look.muted, accent: look.accent, ...HUES[light ? 'light' : 'dark'] };
}

/** A clean copy of one element, or throws. Nothing outside these fields survives. */
function validLink(value) {
  if (typeof value !== 'string' || value.length > 2048 || /[\s\\\x00-\x1f\x7f]/.test(value)) return false;
  if (/^(?:epoch|dot):\/\/(?:docs\/[a-f0-9]{16}|draw\/[a-f0-9]{16}(?:#[a-z0-9]{8})?)$/.test(value)) return true;
  if (!/^https?:\/\/[^/]/i.test(value)) return false;
  try { return !!new URL(value).hostname; } catch { return false; }
}
const TEXT_STYLES = {
  title: { scale: 2, weight: 700 }, heading: { scale: 1.5, weight: 700 },
  subheading: { scale: 1.2, weight: 600 }, body: { scale: 1, weight: 400 },
  caption: { scale: .8, weight: 400 }
};
const LINE_SPACINGS = [1, 1.25, 1.5, 2];
const plainText = blocks => blocks.map(b => b.runs.map(r => r.text).join('')).join('\n');
const plainBlocks = text => text.split('\n').map(line => ({ runs: line ? [{ text: line }] : [] }));
const mdStyles = ['title','heading','subheading','caption'];
const mdMarks = [['**','**','b'],['*','*','i'],['<u>','</u>','u'],['~~','~~','strike'],['==','==','hl']];
function toMarkdown(blocks) {
  return blocks.map(block => {
    const prefix = block.list ? '  '.repeat(block.indent || 0) + (block.list === 'check' ? (block.done ? '- [x] ' : '- [ ] ') : block.list === 'number' ? '1. ' : '- ') : '';
    const style = block.style ? '#'.repeat(mdStyles.indexOf(block.style)+1) + ' ' : '';
    const line = block.runs.map(run => {
      const [,left,word,right] = /^(\s*)(.*?)(\s*)$/su.exec(run.text);
      let label = word.replace(/[*_~=[\]<\\]/g,'\\$&');
      if (!label) return run.text;
      for (const [open,close,key] of mdMarks) if (run[key]) label = open + label + close;
      if (run.link) label = '[' + label + '](' + run.link.replace(/[()]/g,'\\$&') + ')';
      return left + label + right;
    }).join('');
    return prefix + style + line.replace(/^( *)([#-]|\d+[.)])/, '$1\\$2');
  }).join('\n');
}
function markdownRuns(line) {
  const runs = [], stack = [];
  let buffer = '';
  const flush = () => { if (buffer) runs.push({text:buffer}); buffer = ''; };
  for (let i=0;i<line.length;) {
    if (line[i] === '\\' && i+1 < line.length) { buffer += line[i+1]; i+=2; continue; }
    const top = stack.at(-1);
    const opensBold = top?.close==='*' && line.startsWith('**',i) && !line.startsWith('***',i);
    if (top && !opensBold && line.startsWith(top.close,i)) {
      let link, end = i + top.close.length;
      if (top.key === 'link') {
        const match = /^\(((?:\\.|[^()\\]|\([^()\n]*\))*)\)/.exec(line.slice(end));
        if (!match || !validLink(link = match[1].replace(/\\(.)/g,'$1'))) {buffer += line[i++]; continue;}
        end += match[0].length;
      }
      flush(); stack.pop();
      if (runs.length===top.start+1){buffer+=top.close;i=end;continue;}
      runs[top.start].text = '';
      for (let j=top.start+1;j<runs.length;j++) runs[j][top.key] = link || (top.key==='hl'?'yellow':true);
      i=end;continue;
    }
    const token = [...mdMarks,['_','_','i'],['[',']','link']].find(([open])=>line.startsWith(open,i));
    if (!token) {buffer+=line[i++];continue;}
    const [open,close,key]=token;
    flush();stack.push({close,key,start:runs.length});runs.push({text:open});i+=open.length;
  }
  flush();return runs.filter(r=>r.text);
}
function fromMarkdown(md) {
  if (typeof md !== 'string') bad();
  const blocks = md.replace(/\r\n?/g,'\n').split('\n').map(line => {
    const block = {};
    const list = /^( *)(- \[([ xX])\]|-|\d+[.)]) /.exec(line);
    if (list) {
      block.list = list[3] ? 'check' : list[2]==='-' ? 'bullet' : 'number';
      if (list[3]?.toLowerCase()==='x') block.done=true;
      const indent=Math.min(4,Math.floor(list[1].length/2));if(indent)block.indent=indent;
      line=line.slice(list[0].length);
    }
    const heading=/^(#{1,4}) /.exec(line);
    if (heading) {block.style=mdStyles[heading[1].length-1];line=line.slice(heading[0].length);}
    block.runs=markdownRuns(line);return block;
  });
  const text=plainText(blocks);
  if(text.length>LIMITS.text)bad();
  return normalizeRich(blocks,text) || plainBlocks(text);
}
function normalizeRich(blocks, text) {
  if (!Array.isArray(blocks) || !blocks.length || blocks.length > 5000) bad();
  let count = 0, length = 0;
  const normalized = blocks.map(block => {
    if (!block || !Array.isArray(block.runs) || Object.keys(block).some(k => !['style','list','done','indent','runs'].includes(k))) bad();
    const out = { runs: [] };
    if (block.style !== undefined) {
      if (typeof block.style !== 'string' || !Object.hasOwn(TEXT_STYLES, block.style) || block.style === 'body') bad();
      out.style = block.style;
    }
    if (block.list !== undefined) {
      if (!['bullet','number','check'].includes(block.list)) bad();
      out.list = block.list;
    }
    if (block.indent !== undefined) {
      if (!block.list || !Number.isInteger(block.indent) || block.indent < 1 || block.indent > 4) bad();
      out.indent = block.indent;
    }
    if (block.done !== undefined && (block.list !== 'check' || typeof block.done !== 'boolean')) bad();
    if (block.done) out.done = true;
    let last;
    for (const run of block.runs) {
      if (++count > 5000 || !run || typeof run.text !== 'string' || !run.text || /[\n\0]/.test(run.text)) bad();
      if ((length += run.text.length) > LIMITS.text || Object.keys(run).some(k => !['text','b','i','u','strike','hl','colour','scale','font','link'].includes(k))) bad();
      const marks = {};
      for (const k of ['b','i','u','strike']) {
        if (run[k] !== undefined && typeof run[k] !== 'boolean') bad();
        if (run[k]) marks[k] = true;
      }
      for (const k of ['hl','colour','scale','font']) if (run[k] !== undefined) {
        if (!(k === 'font' ? FONTS.includes(run[k]) : k === 'scale' ? num(run[k], .25, 8) : validColour(run[k]))) bad();
        marks[k] = run[k];
      }
      if (run.link !== undefined) { if (!validLink(run.link)) bad(); marks.link = run.link; }
      const signature = JSON.stringify(marks);
      if (last === signature) out.runs.at(-1).text += run.text;
      else out.runs.push({ text: run.text, ...marks });
      last = signature;
    }
    return out;
  });
  const first = normalized[0];
  if (plainText(normalized) !== text || normalized.length === 1 && !first.style && !first.list && first.runs.length <= 1 && !Object.keys(first.runs[0] || {}).some(k => k !== 'text')) return undefined;
  return normalized;
}
function element(e) {
  if (!e || typeof e !== 'object' || Array.isArray(e) || !ID.test(e.id) || !TYPES.includes(e.type)) bad();
  if (![e.x, e.y].every(v => num(v)) || ![e.w, e.h].every(v => num(v, 0)) || !validColour(e.stroke) || !WIDTHS.includes(e.width) || !ROUGH.includes(e.rough) || !Number.isInteger(e.seed) || e.seed < 0 || e.seed > 0x7fffffff) bad();
  const out = { id: e.id, type: e.type, x: e.x, y: e.y, w: e.w, h: e.h, stroke: e.stroke, width: e.width, rough: e.rough, seed: e.seed };
  if (validLink(e.link)) out.link = e.link;
  if (e.k !== undefined && e.k !== 1) { if (!num(e.k, ...LIMITS.k)) bad(); out.k = e.k; }
  if (e.fill !== undefined) {
    if (!validColour(e.fill)) bad();
    out.fill = e.fill;
    if (e.solid === true) out.solid = true;
    if (e.fillStyle !== undefined) { if (!FILL_STYLES.includes(e.fillStyle)) bad(); out.fillStyle = e.fillStyle; if (e.fillStyle === 'solid') out.solid = true; else delete out.solid; }
  }
  if (e.dash !== undefined) { if (!DASHES.includes(e.dash)) bad(); out.dash = e.dash; }
  if (e.round === true) out.round = true;
  if (e.op !== undefined && e.op !== 1) { if (!num(e.op, 0.05, 1)) bad(); out.op = Math.round(e.op * 100) / 100; }
  if (e.font !== undefined) { if (!FONTS.includes(e.font)) bad(); out.font = e.font; }
  if (e.align !== undefined) { if (!ALIGNS.includes(e.align)) bad(); out.align = e.align; }
  if (e.type === 'text' && e.wrap === true) out.wrap = true;
  if (e.flipX === true) out.flipX = true;
  if (e.flipY === true) out.flipY = true;
  if (e.type === 'frame' && e.clip === true) out.clip = true;
  if (e.g !== undefined) { if (!ID.test(e.g)) bad(); out.g = e.g; }
  if (e.lock === true) out.lock = true;
  // §215: a turn in radians about the box's centre, for shapes (not frames), text and images
  if (e.r !== undefined && e.r !== 0) { if (!num(e.r, -Math.PI, Math.PI) || !turnable(e)) bad(); out.r = e.r; }
  const label = need => {
    if (e.text === undefined || e.text === '') { if (need) bad(); return; }
    if (typeof e.text !== 'string' || e.text.length > LIMITS.text || e.text.includes('\0') || !num(e.size, ...LIMITS.size)) bad();
    out.text = e.text; out.size = e.size;
  };
  if (linear(e.type)) {
    const p = e.points;
    if (!Array.isArray(p) || p.length % 2 || p.length < 2 || p.length > LIMITS.points * 2 || e.type !== 'pen' && (p.length < 4 || p.length > 200) || !p.every(v => num(v))) bad();
    out.points = p.slice();
    if (e.type === 'pen') { if (e.pr !== undefined) { if (!Array.isArray(e.pr) || e.pr.length !== p.length / 2 || !e.pr.every(v => num(v, 0, 1))) bad(); out.pr = e.pr.slice(); } }
    else {
      for (const end of ['a', 'b']) if (e[end] !== undefined) { if (!ID.test(e[end])) bad(); out[end] = e[end]; }
      // an end pinned to a point of its shape: fractions of the shape's box, kept only with that end's binding
      for (const [end, pin] of [['a', 'pa'], ['b', 'pb']]) if (e[pin] !== undefined) { if (!Array.isArray(e[pin]) || e[pin].length !== 2 || !e[pin].every(v => num(v, 0, 1))) bad(); if (out[end]) out[pin] = e[pin].slice(); }
      if (e.route !== undefined) { if (!ROUTES.includes(e.route)) bad(); out.route = e.route; }
      for (const end of ['ha', 'hb']) if (e[end] !== undefined) { if (!HEADS.includes(e[end])) bad(); out[end] = e[end]; }
      label(false);
    }
  } else if (e.type === 'text') label(true);
  else if (e.type === 'image') { if (typeof e.ref !== 'string' || !ASSET.test(e.ref)) bad(); out.ref = e.ref; }
  else if (e.type === 'card') out.card = card(e.card);
  else label(false);
  if (e.lh !== undefined) {
    if (!out.text || !LINE_SPACINGS.includes(e.lh)) bad();
    if (e.lh !== LINE) out.lh = e.lh;
  }
  if (e.rich !== undefined) {
    if (!out.text || ['frame','card','image','pen'].includes(e.type)) bad();
    const rich = normalizeRich(e.rich, out.text);
    if (rich) out.rich = rich;
  }
  return out;
}
/** §181: what a board card points at. link: a web page (with an optional snapshot); note and draw: a Notes page or drawing by id; clip: words from a page. */
const CARDS = ['link', 'note', 'draw', 'clip'];
function card(c) {
  if (!c || typeof c !== 'object' || Array.isArray(c) || !CARDS.includes(c.kind)) bad();
  const str = (v, n) => typeof v === 'string' && v.length <= n && !v.includes('\0');
  const out = { kind: c.kind, title: '' };
  if (!str(c.title, 200)) bad(); out.title = c.title;
  if (c.sub !== undefined) { if (!str(c.sub, 400)) bad(); out.sub = c.sub; }
  if (c.kind === 'link' || c.kind === 'clip') { if (!str(c.url, 2048) || !/^https?:\/\//i.test(c.url)) bad(); out.url = c.url; }
  else { if (typeof c.id !== 'string' || !/^[a-f0-9]{16}$/.test(c.id)) bad(); out.id = c.id; }
  if (c.shot !== undefined) { if (typeof c.shot !== 'string' || !ASSET.test(c.shot)) bad(); out.shot = c.shot; }
  return out;
}
/**
 * A clean copy of a whole scene, or throws: version, count, unique ids, paper, camera. Main also caps its stored bytes.
 * A version 1 scene (§159) loads on the Look's paper it was drawn on; a binding to a shape that is gone is dropped.
 */
function scene(s) {
  if (!s || typeof s !== 'object' || s.v !== 1 && s.v !== 2 || !Array.isArray(s.elements) || s.elements.length > LIMITS.elements) bad();
  if (s.paper !== undefined && !PAPERS.includes(s.paper)) bad();
  const elements = s.elements.map(element), shapes = new Set(elements.filter(attachable).map(e => e.id));
  if (new Set(elements.map(e => e.id)).size !== elements.length) bad();
  for (const e of elements) if (connector(e)) for (const end of ['a', 'b']) if (e[end] && !shapes.has(e[end])) delete e[end];
  const out = { v: 2, elements, paper: s.paper || (s.v === 1 ? 'look' : 'white') };
  if (s.grid === true) out.grid = true;
  if (s.hand === true) out.hand = true; // §215: labels in a hand-drawn font
  if (s.cover !== undefined) { const c = s.cover; if (!c || typeof c !== 'object' || !num(c.x) || !num(c.y) || !num(c.w, 1e-12) || !num(c.h, 1e-12)) bad(); out.cover = { x: c.x, y: c.y, w: c.w, h: c.h }; }
  if (s.camera !== undefined) { const c = s.camera; if (!c || typeof c !== 'object' || !num(c.x) || !num(c.y) || !num(c.z, ...LIMITS.zoom)) bad(); out.camera = { x: c.x, y: c.y, z: c.z }; }
  return out;
}
/**
 * §183: labelled boxes as a dashboard layout. The boxes' bounds become 12 columns; a row is 0.8 of a column, as on a
 * dashboard. -> [{ label, x, y, w, h }] in reading order, at most 8; boxes without a label are left out.
 */
function sketchLayout(list) {
  const boxes = list.filter(e => closed(e) && e.type !== 'frame' && e.type !== 'card' && typeof e.text === 'string' && e.text.trim()).slice(0, 8);
  if (!boxes.length) return [];
  const b = union(boxes), col = b.w / 12 || 1, row = col * .8, n = v => Math.round(v);
  return boxes.map(e => { const w = Math.max(2, Math.min(12, n(e.w / col))); return { label: e.text.trim().split('\n')[0].slice(0, 80), x: Math.max(0, Math.min(12 - w, n((e.x - b.x) / col))), y: Math.max(0, Math.min(1000, n((e.y - b.y) / row))), w, h: Math.max(1, Math.min(12, n(e.h / row))) }; })
    .sort((p, q) => p.y - q.y || p.x - q.x);
}
/** The image references a scene uses. */
const assets = s => [...new Set(s.elements.flatMap(e => e.type === 'image' ? [e.ref] : e.type === 'card' && e.card?.shot ? [e.card.shot] : []))];

// ---- boxes ----
/** The box an element covers, turned ones included. */
function bounds(e) {
  if (!e.r) return { x: e.x, y: e.y, w: e.w, h: e.h };
  const c = Math.abs(Math.cos(e.r)), n = Math.abs(Math.sin(e.r)), w = e.w * c + e.h * n, h = e.w * n + e.h * c;
  return { x: e.x + (e.w - w) / 2, y: e.y + (e.h - h) / 2, w, h };
}
function union(list) {
  if (!list.length) return null;
  let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity;
  for (const e of list) { const b = e.r ? bounds(e) : e; x0 = Math.min(x0, b.x); y0 = Math.min(y0, b.y); x1 = Math.max(x1, b.x + b.w); y1 = Math.max(y1, b.y + b.h); }
  return { x: x0, y: y0, w: x1 - x0, h: y1 - y0 };
}
/** Absolute points [x,y,...] -> the box they span and the same points relative to it. */
function fromPoints(abs) {
  let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity;
  for (let i = 0; i < abs.length; i += 2) { x0 = Math.min(x0, abs[i]); y0 = Math.min(y0, abs[i + 1]); x1 = Math.max(x1, abs[i]); y1 = Math.max(y1, abs[i + 1]); }
  return { x: x0, y: y0, w: x1 - x0, h: y1 - y0, points: abs.map((v, i) => v - (i % 2 ? y0 : x0)) };
}
const absolute = e => e.points.map((v, i) => v + (i % 2 ? e.y : e.x));
const translate = (e, dx, dy) => ({ ...e, x: e.x + dx, y: e.y + dy });
/** Map an element from box `from` to box `to` (both with positive size): the selection's resize. */
function scale(e, from, to) {
  const sx = from.w ? to.w / from.w : 1, sy = from.h ? to.h / from.h : 1;
  const out = { ...e, x: to.x + (e.x - from.x) * sx, y: to.y + (e.y - from.y) * sy, w: e.w * sx, h: e.h * sy };
  if (e.points) out.points = e.points.map((v, i) => v * (i % 2 ? sy : sx));
  if (e.type === 'text') out.size = Math.max(LIMITS.size[0], Math.min(LIMITS.size[1], e.size * sy));
  return out;
}
const snap = (v, step) => step ? Math.round(v / step) * step : v;
const enclosed = (e, r) => { const b = e.r ? bounds(e) : e; return b.x >= r.x && b.y >= r.y && b.x + b.w <= r.x + r.w && b.y + b.h <= r.y + r.h; };
/** Does any part of element `e` touch or lie inside rectangle `r`? Used for intersect-to-select marquee (§309). */
function intersects(e, r, scene) {
  const path = connector(e) && route(e,scene);
  const b = path ? fromPoints(path.pts) : e.r ? bounds(e) : e;
  if (b.x + b.w < r.x || b.x > r.x + r.w || b.y + b.h < r.y || b.y > r.y + r.h) return false;
  if (enclosed(b, r)) return true;
  const rx1 = r.x + r.w, ry1 = r.y + r.h;
  const solidBody = e.type === 'text' || e.type === 'image' || e.type === 'sticky' || e.type === 'card' || closed(e) && e.type !== 'frame' && (!!e.fill || !!e.text);
  if (solidBody) for (const [cx, cy] of [[r.x, r.y], [rx1, r.y], [rx1, ry1], [r.x, ry1]]) if (inside(e, cx, cy)) return true;
  const o = path || outline(e, 24), pts = o.pts, n = pts.length / 2, box = [r.x, r.y, rx1, ry1];
  if (n === 1) return pts[0] >= r.x && pts[0] <= rx1 && pts[1] >= r.y && pts[1] <= ry1;
  for (let i = 0; i < n - (o.closed ? 0 : 1); i++) {
    const j = (i + 1) % n;
    if (clipSegment(pts[i * 2], pts[i * 2 + 1], pts[j * 2], pts[j * 2 + 1], box)) return true;
  }
  return false;
}
/** Resize a single (possibly rotated) element in its own local frame, keeping the opposite anchor fixed in world space. */
function localScale(e, anchorLocal, ptrWorld, axis, even, minSize) {
  const q = e.r ? turn(e, ptrWorld.x, ptrWorld.y, -1) : ptrWorld;
  let w = Math.max(minSize, Math.abs(q.x - anchorLocal.x)), h = Math.max(minSize, Math.abs(q.y - anchorLocal.y));
  if (axis === 'x') h = e.h; else if (axis === 'y') w = e.w;
  else if (even && e.w && e.h) { const f = Math.max(w / e.w, h / e.h); w = e.w * f; h = e.h * f; }
  const lx = axis === 'y' ? e.x : q.x < anchorLocal.x ? anchorLocal.x - w : anchorLocal.x;
  const ly = axis === 'x' ? e.y : q.y < anchorLocal.y ? anchorLocal.y - h : anchorLocal.y;
  const dcx = (lx + w / 2) - (e.x + e.w / 2), dcy = (ly + h / 2) - (e.y + e.h / 2);
  const c = e.r ? Math.cos(e.r) : 1, n = e.r ? Math.sin(e.r) : 0;
  const ncx = (e.x + e.w / 2) + dcx * c - dcy * n, ncy = (e.y + e.h / 2) + dcx * n + dcy * c;
  const out = { ...e, x: ncx - w / 2, y: ncy - h / 2, w, h };
  if (e.points && e.w && e.h) out.points = e.points.map((v, i) => v * (i % 2 ? h / e.h : w / e.w));
  return out;
}
/** Rotate a set of elements around a shared world centre (cx, cy) by `delta` radians. */
function rotateGroup(list, cx, cy, delta) {
  const c = Math.cos(delta), n = Math.sin(delta), norm = a => { a = ((a + Math.PI) % (2 * Math.PI) + 2 * Math.PI) % (2 * Math.PI) - Math.PI; return Math.abs(a) < 1e-6 ? 0 : a; };
  const rot = (x, y) => [cx + (x - cx) * c - (y - cy) * n, cy + (x - cx) * n + (y - cy) * c];
  return list.map(e => {
    if (linear(e.type)) {
      const p = absolute(e), next = [];
      for (let i = 0; i < p.length; i += 2) { const q = rot(p[i], p[i + 1]); next.push(q[0], q[1]); }
      return { ...e, ...fromPoints(next) };
    }
    const ec = centre(e), [ncx, ncy] = rot(ec.x, ec.y);
    const out = { ...e, x: ncx - e.w / 2, y: ncy - e.h / 2 };
    if (turnable(e)) { const r = norm((e.r || 0) + delta); if (r) out.r = r; else delete out.r; }
    return out;
  });
}
/** Flip an element across its horizontal ('x') or vertical ('y') axis. */
function flip(e, axis) {
  if (linear(e.type)) {
    const pts = e.points.map((v, i) => axis === 'x' ? (i % 2 ? v : e.w - v) : (i % 2 ? e.h - v : v));
    return { ...e, points: pts };
  }
  const key = axis === 'x' ? 'flipX' : 'flipY', out = { ...e };
  if (out[key]) delete out[key]; else out[key] = true;
  if (out.r) out.r = -out.r;
  return out;
}
const centre = e => ({ x: e.x + e.w / 2, y: e.y + e.h / 2 });

// ---- shapes, in a box from the origin (the caller scales and places them) ----
/** How much of a shape's width a centred label may use. */
const ROOM = { ellipse: .72, diamond: .52, triangle: .5, hexagon: .76, star: .42, cloud: .7, para: .74, pill: .86 };
/** The exact outline of a shape w by h: { pts, closed, smooth?, extra? }. n: points on a curve. */
function form(type, w, h, n = 48) {
  const arc = (cx, cy, rx, ry, a0, a1, m, out) => { for (let i = 0; i <= m; i++) { const a = a0 + (a1 - a0) * i / m; out.push(cx + Math.cos(a) * rx, cy + Math.sin(a) * ry); } };
  const P = Math.PI;
  if (type === 'ellipse') { const pts = []; for (let i = 0; i < n; i++) { const a = i / n * P * 2; pts.push(w / 2 + Math.cos(a) * w / 2, h / 2 + Math.sin(a) * h / 2); } return { pts, closed: true, smooth: true }; }
  if (type === 'diamond') return { pts: [w / 2, 0, w, h / 2, w / 2, h, 0, h / 2], closed: true };
  if (type === 'triangle') return { pts: [w / 2, 0, w, h, 0, h], closed: true };
  if (type === 'hexagon') return { pts: [w * .25, 0, w * .75, 0, w, h / 2, w * .75, h, w * .25, h, 0, h / 2], closed: true };
  if (type === 'para') { const s = Math.min(w * .22, h * .6); return { pts: [s, 0, w, 0, w - s, h, 0, h], closed: true }; }
  if (type === 'star') { const pts = []; for (let i = 0; i < 10; i++) { const a = -P / 2 + i * P / 5, r = i % 2 ? .5 : 1; pts.push(w / 2 + Math.cos(a) * r * w / 2 / Math.cos(P / 10), (Math.sin(a) * r + 1) / (1 + Math.cos(P / 5)) * h); } return { pts, closed: true }; }
  if (type === 'cloud') { const pts = [], m = Math.max(96, n * 2); for (let i = 0; i < m; i++) { const a = i / m * P * 2, r = .8 + .2 * Math.abs(Math.sin(a * 4 + .5)); pts.push(w / 2 + Math.cos(a) * r * w / 2, h / 2 + Math.sin(a) * r * h / 2); } return { pts, closed: true }; }
  if (type === 'pill') { if (h > w) return { pts: pillTall(w, h, Math.max(8, n >> 1)), closed: true, smooth: true }; const r = h / 2, pts = [], m = Math.max(8, n >> 1); arc(w - r, r, r, r, -P / 2, P / 2, m, pts); arc(r, r, r, r, P / 2, P * 1.5, m, pts); return { pts, closed: true, smooth: true }; }
  if (type === 'document') { const pts = [0, 0, w, 0, w, h * .86], m = Math.max(16, n >> 1); for (let i = 1; i <= m; i++) { const t = i / m; pts.push(w - w * t, h * .86 + Math.sin(t * P * 2) * h * .1); } return { pts, closed: true }; }
  if (type === 'cylinder') {
    const ry = Math.min(h * .16, w * .3), pts = [], m = Math.max(12, n >> 1), front = [];
    arc(w / 2, ry, w / 2, ry, P, P * 2, m, pts); arc(w / 2, h - ry, w / 2, ry, 0, P, m, pts); arc(w / 2, ry, w / 2, ry, 0, P, m, front);
    return { pts, closed: true, extra: [{ pts: front, closed: false, smooth: true }] };
  }
  return { pts: [0, 0, w, 0, w, h, 0, h], closed: true };
}
function pillTall(w, h, m) { const r = w / 2, pts = [], P = Math.PI; for (let i = 0; i <= m; i++) { const a = P + P * i / m; pts.push(r + Math.cos(a) * r, r + Math.sin(a) * r); } for (let i = 0; i <= m; i++) { const a = P * i / m; pts.push(r + Math.cos(a) * r, h - r + Math.sin(a) * r); } return pts; }
/** Round sharp corners of a closed polygon (`round: true`), keeping arcs well inside adjacent edges. */
function roundedPts(pts, radius) {
  const n = pts.length / 2; if (n < 3 || radius <= 0) return pts;
  const out = [];
  for (let i = 0; i < n; i++) {
    const p = (i - 1 + n) % n, q = (i + 1) % n;
    const ax = pts[p * 2], ay = pts[p * 2 + 1], bx = pts[i * 2], by = pts[i * 2 + 1], cx = pts[q * 2], cy = pts[q * 2 + 1];
    const l1 = Math.hypot(bx - ax, by - ay), l2 = Math.hypot(cx - bx, cy - by), r = Math.min(radius, l1 * .35, l2 * .35);
    if (r <= 0.5) { out.push(bx, by); continue; }
    const sx = bx - (bx - ax) / l1 * r, sy = by - (by - ay) / l1 * r, ex = bx + (cx - bx) / l2 * r, ey = by + (cy - by) / l2 * r;
    for (let j = 0; j <= 4; j++) { const t = j / 4, u = 1 - t; out.push(u * u * sx + 2 * u * t * bx + t * t * ex, u * u * sy + 2 * u * t * by + t * t * ey); }
  }
  return out;
}
/** Mirror a local polygon (in 0..w, 0..h) when flipX/flipY is set. */
function flipPts(pts, w, h, fx, fy) {
  if (!fx && !fy) return pts;
  return pts.map((v, i) => i % 2 ? (fy ? h - v : v) : (fx ? w - v : v));
}
const ROUNDABLE = new Set(['rect', 'diamond', 'triangle', 'hexagon', 'para', 'sticky', 'frame']);
/** Shape geometry in local (0..w, 0..h) with optional corner rounding and flips applied. */
function shapeForm(e, w, h, n = 48) {
  const f = form(e.type, w, h, n);
  let pts = f.pts, smooth = f.smooth;
  if (e.round && ROUNDABLE.has(e.type)) { pts = roundedPts(pts, Math.min(w, h) * .18); smooth = true; }
  if (e.flipX || e.flipY) {
    pts = flipPts(pts, w, h, e.flipX, e.flipY);
    const extra = f.extra?.map(x => ({ ...x, pts: flipPts(x.pts, w, h, e.flipX, e.flipY) }));
    return { ...f, pts, smooth, ...(extra ? { extra } : {}) };
  }
  return { ...f, pts, smooth };
}

// ---- connectors ----
const heads = e => ({ ha: e.ha || 'none', hb: e.hb || (e.type === 'arrow' ? 'arrow' : 'none') });
/** Outward unit normal for a pinned box edge fraction [fx, fy], or null for corners/unpinned. */
function pinNormal(f) {
  if (!f) return null;
  if (f[0] === 0 && f[1] === .5) return [-1, 0];
  if (f[0] === 1 && f[1] === .5) return [1, 0];
  if (f[1] === 0 && f[0] === .5) return [0, -1];
  if (f[1] === 1 && f[0] === .5) return [0, 1];
  return null;
}
/** Round interior vertices of an open polyline with quadratic corner arcs. */
function roundOpen(corners, radius) {
  const n = corners.length / 2;
  if (!radius || n < 3) return corners;
  const pts = [corners[0], corners[1]];
  for (let i = 1; i < n - 1; i++) {
    const ax = corners[(i - 1) * 2], ay = corners[(i - 1) * 2 + 1], bx = corners[i * 2], by = corners[i * 2 + 1], cx = corners[(i + 1) * 2], cy = corners[(i + 1) * 2 + 1];
    const l1 = Math.hypot(bx - ax, by - ay), l2 = Math.hypot(cx - bx, cy - by), r = Math.min(radius, l1 / 2, l2 / 2);
    if (r <= .5) { pts.push(bx, by); continue; }
    const sx = bx - (bx - ax) / l1 * r, sy = by - (by - ay) / l1 * r, ex = bx + (cx - bx) / l2 * r, ey = by + (cy - by) / l2 * r;
    for (let j = 0; j <= 4; j++) { const t = j / 4, u = 1 - t; pts.push(u * u * sx + 2 * u * t * bx + t * t * ex, u * u * sy + 2 * u * t * by + t * t * ey); }
  }
  pts.push(corners[(n - 1) * 2], corners[(n - 1) * 2 + 1]);
  return pts;
}
/** Smooth Catmull-Rom spline passing through every control point of a multi-point curve (§310). */
function catmullRom(pts, steps = 14) {
  const n = pts.length / 2; if (n < 3) return pts;
  const at = i => { const k = Math.max(0, Math.min(n - 1, i)); return [pts[k * 2], pts[k * 2 + 1]]; };
  const out = [];
  for (let i = 0; i < n - 1; i++) {
    const [x0, y0] = at(i - 1), [x1, y1] = at(i), [x2, y2] = at(i + 1), [x3, y3] = at(i + 2);
    for (let j = 0; j < steps; j++) {
      const t = j / steps, t2 = t * t, t3 = t2 * t;
      out.push(
        .5 * (2 * x1 + (-x0 + x2) * t + (2 * x0 - 5 * x1 + 4 * x2 - x3) * t2 + (-x0 + 3 * x1 - 3 * x2 + x3) * t3),
        .5 * (2 * y1 + (-y0 + y2) * t + (2 * y0 - 5 * y1 + 4 * y2 - y3) * t2 + (-y0 + 3 * y1 - 3 * y2 + y3) * t3)
      );
    }
  }
  out.push(pts[(n - 1) * 2], pts[(n - 1) * 2 + 1]);
  return out;
}
/** Orthogonal stub-exiting elbow path when one or both ends have explicit side normals (§310). */
function stubElbow(x0, y0, x1, y1, dA, dB, k) {
  const stub = Math.min(24*k, Math.max(8*k, Math.hypot(x1 - x0, y1 - y0) * .25));
  const sx = dA ? x0 + dA[0] * stub : x0, sy = dA ? y0 + dA[1] * stub : y0;
  const tx = dB ? x1 + dB[0] * stub : x1, ty = dB ? y1 + dB[1] * stub : y1;
  const pts = [x0, y0];
  if (dA) pts.push(sx, sy);
  const hA = dA ? Math.abs(dA[0]) > 0 : Math.abs(tx - sx) >= Math.abs(ty - sy);
  const hB = dB ? Math.abs(dB[0]) > 0 : hA;
  if (hA === hB) {
    if (hA) {
      const mx = (sx + tx) / 2;
      if ((dA && (mx - sx) * dA[0] < 0) || (dB && (tx - mx) * -dB[0] < 0)) {
        const my = (sy + ty) / 2; pts.push(sx, my, tx, my);
      } else pts.push(mx, sy, mx, ty);
    } else {
      const my = (sy + ty) / 2;
      if ((dA && (my - sy) * dA[1] < 0) || (dB && (ty - my) * -dB[1] < 0)) {
        const mx = (sx + tx) / 2; pts.push(mx, sy, mx, ty);
      } else pts.push(sx, my, tx, my);
    }
  } else if (hA) pts.push(tx, sy);
  else pts.push(sx, ty);
  if (dB) pts.push(tx, ty);
  pts.push(x1, y1);
  // strip duplicate consecutive vertices
  const clean = [pts[0], pts[1]];
  for (let i = 2; i < pts.length; i += 2) if (Math.hypot(pts[i] - clean[clean.length - 2], pts[i + 1] - clean[clean.length - 1]) > 1e-6) clean.push(pts[i], pts[i + 1]);
  return clean;
}
/** The line a 2-point connector follows between (x0,y0)-(x1,y1): { pts, smooth }. */
function routed(route, x0, y0, x1, y1, radius = 0, dirA = null, dirB = null, k = 1) {
  const dx = x1 - x0, dy = y1 - y0;
  if (route === 'curve') {
    const pts = [], horizontal = Math.abs(dx) >= Math.abs(dy), cx0 = horizontal ? x0 + dx / 2 : x0, cy0 = horizontal ? y0 : y0 + dy / 2, cx1 = horizontal ? x1 - dx / 2 : x1, cy1 = horizontal ? y1 : y1 - dy / 2;
    for (let i = 0; i <= 24; i++) { const t = i / 24, u = 1 - t; pts.push(u * u * u * x0 + 3 * u * u * t * cx0 + 3 * u * t * t * cx1 + t * t * t * x1, u * u * u * y0 + 3 * u * u * t * cy0 + 3 * u * t * t * cy1 + t * t * t * y1); }
    return { pts, smooth: true };
  }
  if (route !== 'elbow') return { pts: [x0, y0, x1, y1] };
  if (dirA || dirB) { const corners = stubElbow(x0, y0, x1, y1, dirA, dirB, k); return { pts: roundOpen(corners, radius) }; }
  if (Math.abs(dx) < 1e-9 * (Math.abs(dy) + 1) || Math.abs(dy) < 1e-9 * (Math.abs(dx) + 1)) return { pts: [x0, y0, x1, y1] };
  const corners = Math.abs(dx) >= Math.abs(dy) ? [x0, y0, x0 + dx / 2, y0, x0 + dx / 2, y1, x1, y1] : [x0, y0, x0, y0 + dy / 2, x1, y0 + dy / 2, x1, y1];
  return { pts: roundOpen(corners, radius) };
}
/** Route a 2-point or multi-point connector (`pts` = [x0,y0, ...]). */
function routedPts(route, pts, radius = 0, dirA = null, dirB = null, k = 1) {
  if (pts.length === 4) return routed(route, pts[0], pts[1], pts[2], pts[3], radius, dirA, dirB, k);
  if (route === 'curve') return { pts: catmullRom(pts, 14), smooth: true };
  return { pts: roundOpen(pts, radius), smooth: false };
}
/** A connector's path in world coordinates (what hit-testing and labels use). */
const routeScenes = new WeakMap();
function route(e, scene) {
  if (!scene) return computeRoute(e, []);
  let cache = routeScenes.get(scene);
  if (!cache) { cache = new WeakMap(); routeScenes.set(scene, cache); }
  if (!cache.has(e)) {
    if (e.route === 'elbow' && scene.includes(e)) indexElbows(scene, cache);
    else cache.set(e, computeRoute(e, scene));
  }
  return cache.get(e);
}
function indexElbows(scene, cache) {
  const rows = new Map(), columns = new Map(), offsets = new Map();
  for (const e of scene) {
    if (!connector(e) || e.route !== 'elbow') continue;
    const path = computeRoute(e, scene);
    cache.set(e, path);
    if (e.points.length > 4) continue;
    const p = path.pts;
    for (let i = 2; i < p.length; i += 2) {
      const horizontal = p[i-1] === p[i+1], axis = horizontal ? rows : columns;
      const position = horizontal ? p[i-1] : p[i-2];
      const start = horizontal ? p[i-2] : p[i-1], end = horizontal ? p[i] : p[i+1];
      if (Math.abs(end-start) < 40*K(e)) continue;
      if (!axis.has(position)) axis.set(position, []);
      axis.get(position).push({e,i,lo:Math.min(start,end),hi:Math.max(start,end)});
    }
  }
  for (const axis of [rows,columns]) for (const segments of axis.values()) {
    if (segments.length < 2 || segments.length > 64) continue;
    for (const segment of segments) {
      const peers = segments.filter(other => (other === segment || other.e !== segment.e) &&
        Math.min(other.hi,segment.hi)-Math.max(other.lo,segment.lo) >= 40*K(segment.e));
      if (peers.length < 2) continue;
      const offset = (peers.indexOf(segment)-(peers.length-1)/2)*10*K(segment.e);
      if (!offset) continue;
      if (!offsets.has(segment.e)) offsets.set(segment.e,new Map());
      offsets.get(segment.e).set(segment.i,offset);
    }
  }
  for (const [e, shifts] of offsets) {
    const p=cache.get(e).pts, result=p.slice(0,2);
    for(let i=2;i<p.length;i+=2){
      const offset=shifts.get(i);
      if(offset){
        const x=p[i-2],y=p[i-1],u=p[i],v=p[i+1],dx=Math.sign(u-x),dy=Math.sign(v-y);
        const inset=12*K(e), x1=x+dx*inset,y1=y+dy*inset,x2=u-dx*inset,y2=v-dy*inset;
        const deviation=[x1,y1,x1+(dy?offset:0),y1+(dx?offset:0),x2+(dy?offset:0),y2+(dx?offset:0),x2,y2];
        const blocked=scene.some(shape=>{
          if(linear(shape.type)||shape.type==='frame'||shape.id===e.a||shape.id===e.b) return false;
          const b=bounds(shape),pad=12*K(e);
          const box=[b.x-pad,b.y-pad,b.x+b.w+pad,b.y+b.h+pad];
          if (box[0]>Math.max(x1,x2)+Math.abs(offset) || box[2]<Math.min(x1,x2)-Math.abs(offset) ||
              box[1]>Math.max(y1,y2)+Math.abs(offset) || box[3]<Math.min(y1,y2)-Math.abs(offset)) return false;
          return [2,4,6].some(j=>clipSegment(...deviation.slice(j-2,j+2),box));
        });
        if(!blocked) result.push(...deviation);
      }
      result.push(p[i],p[i+1]);
    }
    cache.set(e,{pts:result});
  }
}
function computeRoute(e, scene) {
  const p = absolute(e), k = K(e);
  const horizontal = Math.abs(p[2]-p[0]) >= Math.abs(p[3]-p[1]);
  const normal = horizontal ? [Math.sign(p[2]-p[0]) || 1,0] : [0,Math.sign(p[3]-p[1]) || 1];
  const a = e.a && (e.pa ? pinNormal(e.pa) : normal), b = e.b && (e.pb ? pinNormal(e.pb) : normal.map(v=>-v));
  const fallback = routedPts(e.route, p, 0, a, b, k);
  if (p.length !== 4 || !scene.length) return fallback;
  let [x,y,u,v] = p;
  const peers = e.a && e.b ? scene.filter(t => connector(t) && ((t.a === e.a && t.b === e.b) || (t.a === e.b && t.b === e.a))) : [];
  const index = peers.findIndex(t => t.id === e.id);
  const lane = index < 0 ? 0 : (index - (peers.length - 1)/2) * Math.max(16*k,...peers.map(t=>(15+3*(t.width||2))*K(t)));

  if (lane) {
    // Spread attachment points along each side while remaining on the bound shape.
    const left=scene.find(t=>t.id===e.a), right=scene.find(t=>t.id===e.b);
    const shift=(shape,normal,x,y)=>{
      if(!shape || !normal) return [x,y];
      return normal[0] ? [x,Math.min(shape.y+shape.h,Math.max(shape.y,y+lane))] :
        [Math.min(shape.x+shape.w,Math.max(shape.x,x+lane)),y];
    };
    [x,y]=shift(left,a,x,y); [u,v]=shift(right,b,u,v);
    if(left && right && e.route!=='elbow') return routedPts(e.route,[x,y,u,v],0,a,b,k);
  }
  if (e.route !== 'elbow') {
    if (!lane) return fallback;
    const dx = horizontal ? 0 : lane, dy = horizontal ? lane : 0;
    return routedPts(e.route,[x,y,x+(u-x)*.2+dx,y+(v-y)*.2+dy,x+(u-x)*.8+dx,y+(v-y)*.8+dy,u,v]);
  }
  const pad = 12*k, stub = 24*k;
  const sx=x+(a?.[0] || 0)*stub, sy=y+(a?.[1] || 0)*stub;
  const tx=u+(b?.[0] || 0)*stub, ty=v+(b?.[1] || 0)*stub;
  const boxes=[];
  for (const t of scene) {
    if (t.id===e.a || t.id===e.b || t.type==='frame' || linear(t.type)) continue;
    const r=bounds(t), l=r.x-pad, top=r.y-pad, right=r.x+r.w+pad, bot=r.y+r.h+pad;
    if (right < Math.min(x,u)-stub || l > Math.max(x,u)+stub || bot < Math.min(y,v)-stub || top > Math.max(y,v)+stub) continue;
    boxes.push([l,top,right,bot]);
    if (boxes.length>48) return fallback;
  }
  function clear(q) {
    for(let i=2;i<q.length;i+=2) {
      const ax=q[i-2], ay=q[i-1], bx=q[i], by=q[i+1];
      if(boxes.some(([l,t,r,b]) => Math.max(ax,bx)>l && Math.min(ax,bx)<r && Math.max(ay,by)>t && Math.min(ay,by)<b)) return false;
    }
    return true;
  }
  if (!boxes.length && (!lane || (scene.some(t=>t.id===e.a) && scene.some(t=>t.id===e.b)))) return lane ? routedPts(e.route,[x,y,u,v],0,a,b,k) : fallback;
  let best=null, bends=Infinity, length=Infinity;
  function candidate(mid) {
    const raw=[x,y,sx,sy,...mid,tx,ty,u,v], q=[];
    for(let i=0;i<raw.length;i+=2) {
      const x=raw[i], y=raw[i+1], n=q.length;
      if(n && q[n-2]===x && q[n-1]===y) continue;
      if(n>=4 && ((q[n-4]===x && q[n-2]===x) || (q[n-3]===y && q[n-1]===y))) q.splice(-2);
      q.push(x,y);
    }
    if(q.length<4 || !clear(q)) return;
    if (a && ((q[2]-x)*a[0]+(q[3]-y)*a[1]<=0 || (q[2]-x)*a[1] !== (q[3]-y)*a[0])) return;
    const end=q.length-4;
    if (b && ((q[end]-u)*b[0]+(q[end+1]-v)*b[1]<=0 || (q[end]-u)*b[1] !== (q[end+1]-v)*b[0])) return;
    let dist=0;
    for(let i=2;i<q.length;i+=2) dist+=Math.hypot(q[i]-q[i-2],q[i+1]-q[i-1]);
    if(q.length<bends || (q.length===bends && dist<length)) {best=q; bends=q.length; length=dist;}
  }
  if(!lane) {candidate([sx,ty]); candidate([tx,sy]);}
  const margin=Math.abs(lane);
  if(!lane || horizontal) for(const row of [(sy+ty)/2+lane,...boxes.flatMap(r=>lane<0?[r[1]-margin]:lane>0?[r[3]+margin]:[r[1],r[3]])]) candidate([sx,row,tx,row]);
  if(!lane || !horizontal) for(const col of [(sx+tx)/2+lane,...boxes.flatMap(r=>lane<0?[r[0]-margin]:lane>0?[r[2]+margin]:[r[0],r[2]])]) candidate([col,sy,col,ty]);
  // Search a visibility grid for corridors that require turns around multiple obstacles.
  // The axis candidates already cover every path with at most two interior turns.
  if (!best && boxes.length) {
    const xs=[...new Set([sx,tx,...boxes.flatMap(r=>[r[0],r[2]])])].sort((a,b)=>a-b);
    const ys=[...new Set([sy,ty,...boxes.flatMap(r=>[r[1],r[3]])])].sort((a,b)=>a-b);
    const queue=[{i:xs.indexOf(sx),j:ys.indexOf(sy),axis:a?(a[0]?1:2):0,bends:0,length:0,parent:null}];
    const seen=new Set();
    for(let budget=0;queue.length && budget<600;budget++){
      queue.sort((a,b)=>b.bends-a.bends || b.length-a.length);
      const n=queue.pop(), key=n.i+','+n.j+','+n.axis;
      if(seen.has(key)) continue;
      seen.add(key);
      if(xs[n.i]===tx && ys[n.j]===ty){
        const path=[]; for(let at=n;at;at=at.parent) path.unshift(xs[at.i],ys[at.j]);
        candidate(path);
        if(best) break;
      }
      for(const [di,dj] of [[1,0],[0,1],[-1,0],[0,-1]]){
        const i=n.i+di,j=n.j+dj,axis=di?1:2;
        if(i<0||i>=xs.length||j<0||j>=ys.length||seen.has(i+','+j+','+axis)) continue;
        if(!clear([xs[n.i],ys[n.j],xs[i],ys[j]])) continue;
        queue.push({i,j,axis,bends:n.bends+Number(!!n.axis&&n.axis!==axis),length:n.length+Math.abs(xs[i]-xs[n.i])+Math.abs(ys[j]-ys[n.j]),parent:n});
      }
    }
  }
  return best ? {pts:best} : fallback;
}
function drawingBounds(elements, scene=elements) {
  return union(elements.map(e => connector(e) ? fromPoints(route(e,scene).pts) : e));
}
function midpoint(pts) {
  let total = 0; const n = pts.length / 2, lens = [];
  for (let i = 1; i < n; i++) { const l = Math.hypot(pts[i * 2] - pts[i * 2 - 2], pts[i * 2 + 1] - pts[i * 2 - 1]); lens.push(l); total += l; }
  let at = total / 2;
  for (let i = 0; i < lens.length; i++) { if (at <= lens[i] || i === lens.length - 1) { const t = lens[i] ? Math.min(1, at / lens[i]) : 0; return { x: pts[i * 2] + (pts[i * 2 + 2] - pts[i * 2]) * t, y: pts[i * 2 + 1] + (pts[i * 2 + 3] - pts[i * 2 + 1]) * t }; } at -= lens[i]; }
  return { x: pts[0], y: pts[1] };
}

// ---- hit-testing, at any depth: `tol` is in world units ----
function segmentDistance(px, py, ax, ay, bx, by) {
  const dx = bx - ax, dy = by - ay, len = dx * dx + dy * dy, t = len ? Math.max(0, Math.min(1, ((px - ax) * dx + (py - ay) * dy) / len)) : 0;
  return Math.hypot(px - ax - t * dx, py - ay - t * dy);
}
function polylineDistance(px, py, pts, loop) {
  let best = Infinity; const n = pts.length / 2;
  if (n === 1) return Math.hypot(px - pts[0], py - pts[1]);
  for (let i = 0; i < n - (loop ? 0 : 1); i++) { const j = (i + 1) % n; best = Math.min(best, segmentDistance(px, py, pts[i * 2], pts[i * 2 + 1], pts[j * 2], pts[j * 2 + 1])); }
  return best;
}
/** The exact outline of an element in world coordinates, without jitter. */
function outline(e, n, flat = false) {
  if (e.type === 'pen') return { pts: absolute(e), closed: false };
  if (connector(e)) return { ...route(e), closed: false };
  const f = shapeForm(e, e.w, e.h, n), pts = f.pts.map((v, i) => v + (i % 2 ? e.y : e.x));
  if (e.r && !flat) for (let i = 0; i < pts.length; i += 2) { const q = turn(e, pts[i], pts[i + 1]); pts[i] = q.x; pts[i + 1] = q.y; }
  return { pts, closed: true, smooth: f.smooth };
}
function inside(e, px, py) {
  if (e.r) ({ x: px, y: py } = turn(e, px, py, -1));
  if (px < e.x || py < e.y || px > e.x + e.w || py > e.y + e.h) return false;
  if (!closed(e) || ['rect', 'sticky', 'frame', 'card'].includes(e.type)) return true;
  if (e.type === 'ellipse') { const u = e.w ? (px - e.x) / e.w - .5 : 0, v = e.h ? (py - e.y) / e.h - .5 : 0; return u * u + v * v <= .25; }
  const p = outline(e, 24, true).pts; let hit = false;
  for (let i = 0, j = p.length / 2 - 1; i < p.length / 2; j = i++) { const xi = p[i * 2], yi = p[i * 2 + 1], xj = p[j * 2], yj = p[j * 2 + 1]; if (yi > py !== yj > py && px < (xj - xi) * (py - yi) / (yj - yi) + xi) hit = !hit; }
  return hit;
}
/** Is the point on this element? Text, images, filled or labelled shapes take their whole area; outlines take `tol` around the line. */
function hit(e, px, py, tol = 6, scene = []) {
  const t = tol + e.width * K(e), tag = e.type === 'frame' ? 20 * K(e) : 0, b = e.r ? bounds(e) : e;
  if (connector(e)) return polylineDistance(px, py, route(e, scene).pts, false) <= t;
  if (px < b.x - t || py < b.y - t - tag || px > b.x + b.w + t || py > b.y + b.h + t) return false;
  if (e.type === 'frame' && py < e.y && px <= e.x + Math.min(e.w, 180 * K(e))) return true;
  if (e.type === 'text' || e.type === 'image' || e.type === 'sticky' || e.type === 'card') return inside(e, px, py);
  const o = outline(e, 24);
  return closed(e) && e.type !== 'frame' && (!!e.fill || !!e.text) && inside(e, px, py) || polylineDistance(px, py, o.pts, o.closed) <= t;
}
/** The topmost unlocked element under a point, or null. */
function pick(elements, px, py, tol) { for (let i = elements.length - 1; i >= 0; i--) if (!elements[i].lock && hit(elements[i], px, py, tol, elements)) return elements[i]; return null; }
/** The smallest shape whose area holds the point (frames only when asked), ignoring ones larger than `max` across. */
function shapeAt(elements, px, py, max = Infinity, frames = false) {
  let best = null;
  for (const e of elements) if (closed(e) && !e.lock && (frames || e.type !== 'frame') && Math.max(e.w, e.h) <= max && inside(e, px, py) && (!best || e.w * e.h < best.w * best.h)) best = e;
  return best;
}
/** What a connector end at (px, py) attaches to (§328): a text box on top, else the smallest shape holding the point, else the shape whose outline is nearest within `near`. */
function attachAt(elements, px, py, max = Infinity, near = 0) {
  const top = pick(elements, px, py, 0);
  if (top?.type === 'text') return top;
  const held = shapeAt(elements, px, py, max);
  if (held || !near) return held;
  let best = null, d = near;
  for (const e of elements) if (closed(e) && !e.lock && e.type !== 'frame' && Math.max(e.w, e.h) <= max) { const r = polylineDistance(px, py, outline(e, 24).pts, true); if (r <= d) { d = r; best = e; } }
  return best;
}
/** Can a connector end be bound to this element? Shapes and cards, and text boxes (§328). */
const attachable = e => closed(e) && e.type !== 'frame' || e.type === 'text';
/** Everything a frame or shape holds: the other elements wholly inside its box. */
const contents = (elements, c) => { const box = bounds(c); return elements.filter(e => e !== c && e.id !== c.id && enclosed(e, box)); };

// ---- bindings: a connector end follows its shape ----
/** Where the ray from a shape's centre towards (tx,ty) leaves its outline, pushed out by `gap`. */
function border(shape, tx, ty, gap = 0) {
  const c = centre(shape), p = outline(shape, 48).pts, n = p.length / 2, dx = tx - c.x, dy = ty - c.y, len = Math.hypot(dx, dy);
  if (!len) return c;
  let best = 0;
  for (let i = 0; i < n; i++) {
    const j = (i + 1) % n, ax = p[i * 2] - c.x, ay = p[i * 2 + 1] - c.y, ex = p[j * 2] - p[i * 2], ey = p[j * 2 + 1] - p[i * 2 + 1], d = dx * ey - dy * ex;
    if (!d) continue;
    const t = (ax * ey - ay * ex) / d, u = (ax * dy - ay * dx) / d;
    if (t > best && u >= 0 && u <= 1) best = t;
  }
  const t = best ? Math.min(1, best + gap / len) : 0;
  return { x: c.x + dx * t, y: c.y + dy * t };
}
/** The four side middles of a shape, a `gap` outside its box: right, bottom, left, top. */
const sides = (s, gap = 0) => [{ x: s.x + s.w + gap, y: s.y + s.h / 2 }, { x: s.x + s.w / 2, y: s.y + s.h + gap }, { x: s.x - gap, y: s.y + s.h / 2 }, { x: s.x + s.w / 2, y: s.y - gap }].map(p => turn(s, p.x, p.y));
/**
 * Re-aim every bound connector at its shapes. Straight and curved ends leave the outline towards the other end;
 * elbow ends leave the facing side middles. @returns the same array when nothing moved
 */
/** The eight points an end can be pinned to: corners and side middles, as fractions of the shape's box. */
const ANCHORS = [[0, 0], [.5, 0], [1, 0], [1, .5], [1, 1], [.5, 1], [0, 1], [0, .5]];
/** The pin under (x, y) on a shape, within tol, else null (the end then aims itself). */
function anchorAt(shape, x, y, tol) {
  let best = null, d = tol;
  for (const f of ANCHORS) { const q = pinned(shape, f), r = Math.hypot(q.x - x, q.y - y); if (r <= d) { d = r; best = f; } }
  return best;
}
/** Where a pin sits: on the shape's own outline, towards that point of its box. */
function pinned(shape, f, gap = 0) { const q = turn(shape, shape.x + f[0] * shape.w, shape.y + f[1] * shape.h); return border(shape, q.x, q.y, gap); }
function rebind(elements) {
  const by = new Map(elements.map(e => [e.id, e])); let changed = false;
  const out = elements.map(e => {
    if (!connector(e) || !e.a && !e.b) return e;
    const A = e.a && by.get(e.a), B = e.b && by.get(e.b), p = absolute(e), m = p.length, gap = 4 * K(e);
    const multi = m > 4;
    const ca = A ? centre(A) : { x: p[0], y: p[1] }, cb = B ? centre(B) : { x: p[m - 2], y: p[m - 1] };
    const aimA = multi ? { x: p[2], y: p[3] } : cb, aimB = multi ? { x: p[m - 4], y: p[m - 3] } : ca;
    let s = { x: p[0], y: p[1] }, t = { x: p[m - 2], y: p[m - 1] };
    if (e.route === 'elbow' && !multi) {
      const horizontal = Math.abs(cb.x - ca.x) >= Math.abs(cb.y - ca.y), forward = horizontal ? cb.x >= ca.x : cb.y >= ca.y;
      if (A) s = sides(A, gap)[horizontal ? (forward ? 0 : 2) : (forward ? 1 : 3)];
      if (B) t = sides(B, gap)[horizontal ? (forward ? 2 : 0) : (forward ? 3 : 1)];
    } else { if (A) s = border(A, aimA.x, aimA.y, gap); if (B) t = border(B, aimB.x, aimB.y, gap); }
    // a pinned end stays on its point of the shape however either shape moves
    if (A && e.pa) s = pinned(A, e.pa, gap); if (B && e.pb) t = pinned(B, e.pb, gap);
    if (Math.abs(s.x - p[0]) + Math.abs(s.y - p[1]) + Math.abs(t.x - p[m - 2]) + Math.abs(t.y - p[m - 1]) < 1e-9 * (Math.abs(p[0]) + Math.abs(p[1]) + K(e))) return e;
    const next = p.slice(); next[0] = s.x; next[1] = s.y; next[m - 2] = t.x; next[m - 1] = t.y;
    changed = true; return { ...e, ...fromPoints(next) };
  });
  return changed ? out : elements;
}
/** Selecting one member of a group selects the group. */
function expand(elements, ids) { const groups = new Set(elements.filter(e => ids.has(e.id) && e.g).map(e => e.g)); return groups.size ? new Set([...ids, ...elements.filter(e => groups.has(e.g)).map(e => e.id)]) : ids; }
/** What moves with a selection: the contents of every selected frame. */
function carried(elements, ids) {
  const out = new Set(ids);
  // §328: a shape carries what was put on it (wholly inside and above it), so a box with text boxes moves as one
  elements.forEach((f, i) => { if (ids.has(f.id) && closed(f)) for (const e of contents(f.type === 'frame' ? elements : elements.slice(i + 1), f)) out.add(e.id); });
  return out;
}
/** The shapes joined to this one by a connector, with the way to each. */
function neighbours(elements, id) {
  const by = new Map(elements.map(e => [e.id, e])), out = [];
  for (const e of elements) if (connector(e) && e.a && e.b && (e.a === id || e.b === id)) { const other = by.get(e.a === id ? e.b : e.a); if (other) out.push(other); }
  return out;
}
/** The neighbour lying most in a direction (dx,dy of -1, 0 or 1), or null. */
function walk(elements, id, dx, dy) {
  const from = elements.find(e => e.id === id); if (!from) return null;
  const c = centre(from); let best = null, score = .5;
  for (const n of neighbours(elements, id)) { const o = centre(n), len = Math.hypot(o.x - c.x, o.y - c.y), s = len ? ((o.x - c.x) * dx + (o.y - c.y) * dy) / len : 0; if (s > score) { score = s; best = n; } }
  return best;
}

// ---- smart guides ----
/**
 * Snap a moving box to the edges, centres and equal gaps of the boxes around it.
 * @returns {{dx:number, dy:number, lines:number[][]}} the nudge and the guide segments [x0,y0,x1,y1] in world units
 */
function guides(box, others, tol) {
  const out = { dx: 0, dy: 0, lines: [], gaps: [] };
  for (const axis of ['x', 'y']) {
    const size = axis === 'x' ? 'w' : 'h', cross = axis === 'x' ? 'y' : 'x', csize = axis === 'x' ? 'h' : 'w';
    const mine = [box[axis], box[axis] + box[size] / 2, box[axis] + box[size]];
    let best = tol, shift = 0, at = null, mate = null;
    for (const o of others) for (const v of [o[axis], o[axis] + o[size] / 2, o[axis] + o[size]]) for (const m of mine) if (Math.abs(v - m) < best) { best = Math.abs(v - m); shift = v - m; at = v; mate = o; }
    if (mate) {
      const lo = Math.min(box[cross], mate[cross]), hi = Math.max(box[cross] + box[csize], mate[cross] + mate[csize]);
      out[axis === 'x' ? 'dx' : 'dy'] = shift; out.lines.push(axis === 'x' ? [at, lo, at, hi] : [lo, at, hi, at]); continue;
    }
    // equal spacing: the gap to the nearest box on this axis matches the gap between two others beyond it
    const row = others.filter(o => o[cross] < box[cross] + box[csize] && o[cross] + o[csize] > box[cross]).sort((p, q) => p[axis] - q[axis]);
    for (let i = 0; i + 1 < row.length && !out[axis === 'x' ? 'dx' : 'dy']; i++) {
      const p = row[i], q = row[i + 1], gap = q[axis] - (p[axis] + p[size]); if (gap <= 0) continue;
      const after = q[axis] + q[size] + gap, before = p[axis] - gap - box[size], mid = box[cross] + box[csize] / 2;
      for (const [want, from, to] of [[after, q[axis] + q[size], after], [before, before + box[size], p[axis]]]) if (Math.abs(want - box[axis]) < tol) {
        out[axis === 'x' ? 'dx' : 'dy'] = want - box[axis];
        const a1 = axis === 'x' ? [from, mid, to, mid] : [mid, from, mid, to];
        const a2 = axis === 'x' ? [p[axis] + p[size], mid, q[axis], mid] : [mid, p[axis] + p[size], mid, q[axis]];
        out.lines.push(a1, a2);
        out.gaps.push({ x: (a1[0] + a1[2]) / 2, y: (a1[1] + a1[3]) / 2, gap }, { x: (a2[0] + a2[2]) / 2, y: (a2[1] + a2[3]) / 2, gap });
        break;
      }
    }
  }
  return out;
}
/** mode: left, centre, right, top, middle, bottom, across, down. @returns Map id -> [dx, dy] */
function align(list, mode) {
  const b = union(list), out = new Map();
  if (!b || list.length < 2) return out;
  if (mode === 'across' || mode === 'down') {
    const axis = mode === 'across' ? 'x' : 'y', size = mode === 'across' ? 'w' : 'h', row = [...list].sort((p, q) => p[axis] - q[axis]), free = b[size] - row.reduce((n, e) => n + e[size], 0);
    let at = b[axis];
    for (const e of row) { out.set(e.id, axis === 'x' ? [at - e.x, 0] : [0, at - e.y]); at += e[size] + free / (row.length - 1); }
    return out;
  }
  for (const e of list) out.set(e.id, mode === 'left' ? [b.x - e.x, 0] : mode === 'right' ? [b.x + b.w - e.x - e.w, 0] : mode === 'centre' ? [b.x + b.w / 2 - e.x - e.w / 2, 0] : mode === 'top' ? [0, b.y - e.y] : mode === 'bottom' ? [0, b.y + b.h - e.y - e.h] : [0, b.y + b.h / 2 - e.y - e.h / 2]);
  return out;
}

// ---- the camera: (x, y) is the world point at the middle of the window, z the zoom ----
const clampZoom = z => Math.max(LIMITS.zoom[0], Math.min(LIMITS.zoom[1], z));
/** The camera that shows a box in a w by h window, using `fill` of it. */
function fit(box, w, h, fill = .86, max = LIMITS.zoom[1]) {
  const z = clampZoom(Math.min(max, fill * w / Math.max(box.w, 1e-12), fill * h / Math.max(box.h, 1e-12)));
  return { x: box.x + box.w / 2, y: box.y + box.h / 2, z };
}
/** A camera between two, eased t in 0..1: the zoom moves evenly in scale, the middle as if zooming about one point. */
function between(a, b, t) {
  const z = a.z * Math.pow(b.z / a.z, t), same = Math.abs(a.z - b.z) < 1e-12 * a.z, w = same ? 1 - t : (1 / z - 1 / b.z) / (1 / a.z - 1 / b.z);
  return { x: b.x + (a.x - b.x) * w, y: b.y + (a.y - b.y) * w, z };
}
/** "45%", "100%", "12×", "1.2k×": short at every depth. */
function zoomText(z) {
  if (z < 10) { const p = z * 100; return (p >= 10 ? Math.round(p) : p >= 1 ? Math.round(p * 10) / 10 : Math.round(p * 100) / 100) + '%'; }
  return z < 1000 ? Math.round(z) + '×' : Math.round(z / 100) / 10 + 'k×';
}
/** The dot grid on screen: the world step fully shown, and how far the next finer level has faded in (0..1). */
function gridLevel(z, base = 24) { const level = Math.floor(Math.log2(z)), step = base / Math.pow(2, level); return { step, fine: z / Math.pow(2, level) - 1 }; }
const NAMES = { card: 'Card', rect: 'Rectangle', ellipse: 'Ellipse', diamond: 'Decision', triangle: 'Triangle', hexagon: 'Hexagon', star: 'Star', cloud: 'Cloud', pill: 'Terminator', para: 'Data', document: 'Document', cylinder: 'Database', sticky: 'Sticky note', frame: 'Frame', line: 'Line', arrow: 'Arrow', pen: 'Pen', text: 'Text', image: 'Image' };
const nameOf = e => (e.text && closed(e) ? e.text.split('\n')[0].slice(0, 28) : '') || NAMES[e.type];
/** The shapes and frames the view is inside of, outermost first: each holds the middle of the window and nearly fills it one way. */
function crumbs(elements, cam, w, h) {
  return elements.filter(e => closed(e) && inside(e, cam.x, cam.y) && (e.w * cam.z >= w * .85 || e.h * cam.z >= h * .85)).sort((p, q) => q.w * q.h - p.w * p.h);
}

// ---- strokes: clean, soft or sketchy (Rough.js-grade organic bowing + hachure fills, deterministic by seed) ----
function rng(seed) { let a = seed >>> 0; return () => { a = a + 0x6D2B79F5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296; }; }
/** Organic hand-drawn line between (ax,ay) and (bx,by): gentle bow, tiny endpoint offset and micro-overshoot. */
function wobble(ax, ay, bx, by, amp, rand, out) {
  const dx = bx - ax, dy = by - ay, len = Math.hypot(dx, dy);
  if (len < 1e-6) { out.push(ax, ay, bx, by); return; }
  const ux = dx / len, uy = dy / len, nx = -uy, ny = ux;
  const maxOff = Math.min(amp, len / 18), bow = (rand() - .5) * 2 * Math.min(amp * 1.15, len / 22);
  const sOff = (rand() - .5) * maxOff * .8, eOff = (rand() - .5) * maxOff * .8;
  const over = (rand() - .35) * maxOff * .75;
  const sx = ax - ux * over + nx * sOff, sy = ay - uy * over + ny * sOff;
  const ex = bx + ux * over + nx * eOff, ey = by + uy * over + ny * eOff;
  const n = Math.max(3, Math.min(9, Math.round(len / 48) + 2));
  for (let i = 0; i <= n; i++) {
    const t = i / n, bell = Math.sin(t * Math.PI);
    const jitter = i === 0 || i === n ? 0 : (rand() - .5) * maxOff * .55;
    out.push(sx + (ex - sx) * t + nx * (bow * bell + jitter), sy + (ey - sy) * t + ny * (bow * bell + jitter));
  }
}
/** A hand's version of one exact path: straight edges get bowed passes; curves drift organically with slight overlap. */
function roughen(base, rough, rand, out) {
  const amp = rough === 1 ? 1.35 : 2.6, passes = rough === 1 ? 1 : 2, p = base.pts, n = p.length / 2;
  for (let pass = 0; pass < passes; pass++) {
    if (n > 12) {
      const pts = [], phase = rand() * 6.283, lift = (rand() - .5) * amp, shx = (rand() - .5) * amp * .7, shy = (rand() - .5) * amp * .7;
      const cx = p.reduce((s, v, i) => i % 2 ? s : s + v, 0) / n, cy = p.reduce((s, v, i) => i % 2 ? s + v : s, 0) / n;
      const extra = base.closed ? (pass ? 3 : 1) : 0, step = Math.max(1, Math.floor(n / 48));
      for (let i = 0; i < n + extra; i += step) {
        const idx = i % n, x = p[idx * 2], y = p[idx * 2 + 1], d = Math.hypot(x - cx, y - cy) || 1;
        const o = Math.sin(idx / n * 12.566 + phase) * amp * .55 + Math.cos(idx / n * 6.283 - phase) * amp * .35 + lift * .4;
        pts.push(x + shx + (x - cx) / d * o, y + shy + (y - cy) / d * o);
      }
      if (!base.closed) pts.push(p[(n - 1) * 2] + shx, p[(n - 1) * 2 + 1] + shy);
      out.push({ pts, closed: base.closed && !extra, smooth: true });
    } else for (let i = 0; i < n - (base.closed ? 0 : 1); i++) { const j = (i + 1) % n, pts = []; wobble(p[i * 2], p[i * 2 + 1], p[j * 2], p[j * 2 + 1], amp, rand, pts); out.push({ pts, closed: false, smooth: true }); }
  }
}
/** Scanline hachure strokes clipped inside polygon `pts`, angled at `deg` degrees (Rough.js style). */
function hachure(pts, deg, gap, rough, rand) {
  const n = pts.length / 2; if (n < 3) return [];
  const rad = deg * Math.PI / 180, c = Math.cos(rad), s = Math.sin(rad);
  const rx = new Float64Array(n), ry = new Float64Array(n);
  let minY = Infinity, maxY = -Infinity;
  for (let i = 0; i < n; i++) {
    const x = pts[i * 2], y = pts[i * 2 + 1];
    rx[i] = x * c + y * s; ry[i] = -x * s + y * c;
    if (ry[i] < minY) minY = ry[i]; if (ry[i] > maxY) maxY = ry[i];
  }
  const span = maxY - minY; if (span <= 1) return [];
  const step = Math.max(gap, span / 96), amp = rough === 0 ? 0 : rough === 1 ? .85 : 1.5, out = [];
  for (let y = minY + step * .5; y < maxY; y += step) {
    const xs = [];
    for (let i = 0; i < n; i++) {
      const j = (i + 1) % n, y0 = ry[i], y1 = ry[j];
      if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y)) xs.push(rx[i] + (y - y0) / (y1 - y0) * (rx[j] - rx[i]));
    }
    xs.sort((a, b) => a - b);
    for (let i = 0; i + 1 < xs.length; i += 2) {
      if (xs[i + 1] - xs[i] < 1.5) continue;
      const ax = xs[i] * c - y * s, ay = xs[i] * s + y * c, bx = xs[i + 1] * c - y * s, by = xs[i + 1] * s + y * c;
      if (!amp) out.push([ax, ay, bx, by]);
      else { const seg = []; wobble(ax, ay, bx, by, amp, rand, seg); out.push(seg); }
    }
  }
  return out;
}
/** A pen stroke as the outline of a ribbon whose width follows the pressure at each point. */
function ribbon(points, pr, width) {
  const n = points.length / 2;
  if (n < 2) return null;
  const left = [], right = [];
  for (let i = 0; i < n; i++) {
    const a = Math.max(0, i - 1), b = Math.min(n - 1, i + 1), dx = points[b * 2] - points[a * 2], dy = points[b * 2 + 1] - points[a * 2 + 1], len = Math.hypot(dx, dy) || 1;
    const taper = Math.min(1, Math.min(i, n - 1 - i) / 3 + .35), half = width * (.35 + .9 * (pr ? pr[i] : .5)) * taper / 2, nx = -dy / len * half, ny = dx / len * half;
    left.push(points[i * 2] + nx, points[i * 2 + 1] + ny); right.unshift(points[i * 2] - nx, points[i * 2 + 1] - ny);
  }
  return left.concat(right);
}
/** Break text into lines no wider than `room`; measure(text, size) gives a width. */
function wrap(text, room, size, measure) {
  const out = [];
  for (const para of text.split('\n')) {
    let line = '';
    for (const word of para.split(' ')) { const next = line ? line + ' ' + word : word; if (line && measure(next, size) > room) { out.push(line); line = word; } else line = next; }
    out.push(line);
  }
  return out;
}
const roughWidth = (text, size) => text.length * size * .56; // shortcut: main has no font to measure with, so an exported SVG may wrap a label one word early or late; measure in a hidden page if that matters
const PAD = 10, LINE = 1.25;
function listMarkers(blocks) {
  const counts = [];
  return blocks.map(block => {
    const level = block.indent || 0;
    if (!block.list) { counts.length = 0; return ''; }
    if (block.list !== 'number') {
      counts.length = level;
      return block.list === 'check' ? '' : ['•','◦','▪'][level % 3];
    }
    counts.length = level + 1;
    let n = counts[level] = (counts[level] || 0) + 1;
    if (level % 3 === 0) return n + '.';
    let marker = '';
    if (level % 3 === 1) {
      while (n) { n--; marker = String.fromCharCode(97 + n % 26) + marker; n = Math.floor(n / 26); }
    } else {
      for (const [value, glyph] of [[1000,'m'],[900,'cm'],[500,'d'],[400,'cd'],[100,'c'],[90,'xc'],[50,'l'],[40,'xl'],[10,'x'],[9,'ix'],[5,'v'],[4,'iv'],[1,'i']])
        while (n >= value) { marker += glyph; n -= value; }
    }
    return marker + '.';
  });
}
function richLayout(e, room, measure = roughWidth) {
  const lines = [], spacing = e.lh || LINE;
  let top = 0, width = 0;
  const blocks = e.rich || plainBlocks(e.text), labels = listMarkers(blocks);
  for (const [index, block] of blocks.entries()) {
    const style = TEXT_STYLES[block.style || 'body'], base = e.size * style.scale;
    const indent = block.list ? ((block.indent || 0) + 1) * 1.3 * base : 0;
    let marker = block.list && { type: block.list, text: labels[index], x: (block.indent || 0) * 1.3 * base, size: base, done: block.done, index };
    let segs = [], x = indent;
    const finish = () => {
      const size = segs.length ? Math.max(...segs.map(s => s.size), marker ? base : 0) : base;
      const h = size * spacing;
      lines.push({ top, base: top + size * (.96 + (spacing - LINE) / 2), h, x: 0, w: x, marker, segs });
      width = Math.max(width, x); top += h; marker = undefined; segs = []; x = indent;
    };
    const append = (seg, text, w) => { segs.push({ ...seg, text, x, w }); x += w; };
    let word = [], wordWidth = 0;
    const flush = () => {
      if (!word.length) return;
      if (room != null && x > indent && x + wordWidth > room) finish();
      for (const { seg, text, w } of word) {
        if (room == null || x + w <= room) append(seg, text, w);
        else for (const ch of text) {
          const cw = measure(ch, seg.size, seg.font, seg.weight, seg.italic);
          if (x > indent && x + cw > room) finish();
          append(seg, ch, cw);
        }
      }
      word = []; wordWidth = 0;
    };
    for (const r of block.runs) {
      const seg = { size: base * (r.scale || 1), font: r.font || e.font, weight: Math.max(style.weight, r.b ? 700 : 400), italic: !!r.i, u: r.u, strike: r.strike, hl: r.hl, link: r.link, colour: r.link ? r.colour || 'accent' : block.done ? 'muted' : r.colour || (block.style === 'caption' ? 'muted' : e.stroke) };
      for (const text of r.text.match(/\s+|\S+/gu)) {
        const w = measure(text, seg.size, seg.font, seg.weight, seg.italic);
        if (/^\s/u.test(text)) { flush(); if (room == null || x + w <= room) append(seg, text, w); else finish(); }
        else { word.push({ seg, text, w }); wordWidth += w; }
      }
    }
    flush(); finish();
  }
  const w = room ?? width;
  for (const line of lines) line.x = (w - line.w) * (e.align === 'center' ? .5 : e.align === 'right' ? 1 : 0);
  return { w, h: top, lines };
}
function richPaint(layout, ox, oy, e, markers) {
  const ops = [];
  for (const l of layout.lines) {
    const x = ox + l.x, y = oy + l.base, m = l.marker;
    const stroke = (pts, size, colour, closed = false) => ops.push({ t: 'stroke', pts, closed, smooth: false, colour, width: Math.max(.75, size * .065) });
    if (m?.type === 'check') {
      const d = .62 * m.size, top = y - d, c = m.done ? 'muted' : e.stroke;
      const x = ox + l.x + m.x;
      markers?.push({x,y:top,size:d,index:m.index});
      stroke([x,top,x+d,top,x+d,y,x,y], m.size, c, true);
      if (m.done) stroke([x+.12*d,top+.5*d,x+.42*d,top+.8*d,x+.88*d,top+.18*d],m.size,c);
    } else if (m) ops.push({ t:'text', lines:[m.text], x:x+m.x, y, size:m.size, lh:l.h, align:'left', colour:e.stroke, font:e.font });
    for (const s of l.segs) {
      const a = x + s.x, b = a + s.w, top = oy + l.top + l.h * .05;
      if (s.hl) ops.push({ t:'fill', pts:[a,top,b,top,b,top+l.h*.9,a,top+l.h*.9], colour:s.hl, alpha:.32 });
      ops.push({ t:'text', lines:[s.text], x:a, y, size:s.size, lh:l.h, align:'left', colour:s.colour, font:s.font, ...(s.weight !== 400 ? {wt:s.weight} : {}), ...(s.link ? {link:s.link} : {}), ...(s.italic ? {it:true} : {}) });
      if (s.link) markers?.push({link:s.link,x:a,y:oy+l.top,w:s.w,h:l.h});
      if (s.u || s.link) stroke([a,y+.12*s.size,b,y+.12*s.size],s.size,s.colour);
      if (s.link) ops.at(-1).alpha = .55;
      if (s.strike) stroke([a,y-.3*s.size,b,y-.3*s.size],s.size,s.colour);
    }
  }
  return ops;
}
/** Compute world-unit { w, h, lines } for standalone text (auto-width or fixed-width wrapped). */
function textBox(text, size, maxW, wrapOn, measure = roughWidth, element) {
  if (element?.rich || element?.lh) return richLayout({ ...element, text, size }, wrapOn ? maxW : null, measure);
  const body = text || ' ';
  if (wrapOn && maxW > 0) {
    const lines = wrap(body, Math.max(size, maxW), size, measure);
    return { w: Math.max(size, maxW), h: Math.max(size * LINE, lines.length * size * LINE), lines };
  }
  const lines = body.split('\n');
  return { w: Math.max(size * .6, ...lines.map(l => measure(l, size))), h: lines.length * size * LINE, lines };
}
/** §328: the box a shape's own label covers, in world units on the unturned shape (a little margin added), or null. */
function labelBox(e, measure = roughWidth) {
  if (!e.text || !closed(e) || e.type === 'frame') return null;
  const k = K(e), size = e.size / k, room = Math.max(size, e.w / k * (ROOM[e.type] || 1) - PAD * 2);
  const layout = e.rich || e.lh ? richLayout({ ...e, size }, room, measure) : (() => { const lines = wrap(e.text, room, size, measure); return { h: lines.length * size * LINE, lines: lines.map(l => ({ w: measure(l, size) })) }; })();
  const wide = Math.min(room, Math.max(...layout.lines.map(l => l.w))), al = e.align || 'center', m = size * .4;
  const cy = e.type === 'cylinder' ? e.h / k / 2 + Math.min(e.h / k * .16, e.w / k * .3) / 2 : e.type === 'triangle' ? e.h / k * (e.flipY ? .38 : .62) : e.h / k / 2;
  const left = al === 'left' ? e.w / k / 2 - room / 2 : al === 'right' ? e.w / k / 2 + room / 2 - wide : e.w / k / 2 - wide / 2;
  return { x: e.x + (left - m) * k, y: e.y + (cy - layout.h / 2 - m) * k, w: (wide + m * 2) * k, h: (layout.h + m * 2) * k };
}
/** The height a shape needs for its label, in world units. */
function labelHeight(e, measure = roughWidth) {
  if (!e.text) return 0;
  const k = K(e), size = e.size / k, room = Math.max(size, e.w / k * (ROOM[e.type] || 1) - PAD * 2);
  if (e.rich || e.lh) return (richLayout({ ...e, size }, room, measure).h + PAD * 2) * k;
  return (wrap(e.text, room, size, measure).length * size * LINE + PAD * 2) * k;
}
/**
 * Everything to draw for one element, in its own units from its own corner (multiply by k, add x and y for the world):
 * fill { pts, colour, alpha }, stroke { pts, closed, smooth, colour, width, dash? }, text { lines, x, y, size, align, colour }, image { ref, w, h }.
 * A colour is a palette name; 'paper' is the paper itself. n: points on a curve (more when it is very large on screen).
 */
function paint(e, measure = roughWidth, n = 48, scene = [], markers) {
  const k = K(e), w = e.w / k, h = e.h / k, out = [], rand = rng(e.seed), dash = e.dash === 'dashed' ? [e.width * 3 + 4, e.width * 2 + 4] : e.dash === 'dotted' ? [.01, e.width * 2 + 3] : null;
  const line = (s, width = e.width, colour = e.stroke, dashed = dash, alpha = 1) => out.push({ t: 'stroke', pts: s.pts, closed: !!s.closed, smooth: !!s.smooth, colour, width, ...(dashed ? { dash: dashed } : {}), ...(alpha < 1 ? { alpha } : {}) });
  const drawn = (base, rough) => { if (!rough) return [base]; const list = []; roughen(base, rough, rand, list); return list; };
  const fontProp = e.font ? { font: e.font } : {};
  const label = (cx, cy, room, colour, backing) => {
    if (e.rich || e.lh) {
      const safe = Math.max(e.size / k, room);
      const styled = { ...e, size: e.size / k, align: e.align || 'center', stroke: colour };
      const layout = richLayout(styled, safe, measure);
      if (backing) {
        const half = Math.max(...layout.lines.map(l => l.w)) / 2 + styled.size * .3;
        out.push({ t:'fill', pts:[cx-half,cy-layout.h/2,cx+half,cy-layout.h/2,cx+half,cy+layout.h/2,cx-half,cy+layout.h/2], colour:'paper', alpha:1 });
      }
      for (const op of richPaint(layout, cx-safe/2, cy-layout.h/2, styled, markers)) out.push(op);
      return;
    }
    const size = e.size / k, safe = Math.max(size, room), lines = wrap(e.text, safe, size, measure), height = lines.length * size * LINE;
    const al = e.align || 'center', tx = al === 'left' ? cx - safe / 2 : al === 'right' ? cx + safe / 2 : cx;
    if (backing) { const width = Math.max(...lines.map(l => measure(l, size))) + size * .6; out.push({ t: 'fill', pts: [cx - width / 2, cy - height / 2, cx + width / 2, cy - height / 2, cx + width / 2, cy + height / 2, cx - width / 2, cy + height / 2], colour: 'paper', alpha: 1 }); }
    out.push({ t: 'text', lines, x: tx, y: cy - height / 2 + size * .96, size, lh: size * LINE, align: al, colour, ...fontProp });
  };
  if (e.type === 'image') return [{ t: 'image', ref: e.ref, w, h, ...(e.flipX ? { flipX: true } : {}), ...(e.flipY ? { flipY: true } : {}) }];
  if (e.type === 'card') { // §181: paper, a quiet edge, the snapshot or preview, a title and one muted line
    const c = e.card, pad = 10, base = shapeForm(e, w, h), title = Math.min(15, Math.max(9, w / 16)), small = title * .78;
    out.push({ t: 'fill', pts: base.pts, colour: 'paper', alpha: 1 }); line(base, 1, 'muted', null);
    let y = pad;
    if (c.shot) { const ih = Math.max(0, Math.min(h * .6, h - pad * 2 - title * 2.6)); if (ih > 8) { out.push({ t: 'image', ref: c.shot, x: pad, y, w: w - pad * 2, h: ih }); y += ih + 8; } }
    const name = wrap(c.title || NAMES.card, w - pad * 2, title, measure).slice(0, 2);
    out.push({ t: 'text', lines: name, x: pad, y: y + title, size: title, lh: title * LINE, align: 'left', colour: 'ink' }); y += name.length * title * LINE + 4;
    const rest = Math.max(0, Math.floor((h - y - pad) / (small * LINE)));
    if (c.sub && rest) out.push({ t: 'text', lines: wrap(c.sub, w - pad * 2, small, measure).slice(0, rest), x: pad, y: y + small, size: small, lh: small * LINE, align: 'left', colour: 'muted' });
    return out;
  }
  if (e.type === 'text') {
    if (e.rich || e.lh) return richPaint(richLayout({ ...e, size:e.size/k }, e.wrap ? w : null, measure), 0, 0, e, markers);
    const size = e.size / k, al = e.align || 'left', lines = e.wrap ? wrap(e.text, Math.max(size, w), size, measure) : e.text.split('\n');
    const tx = al === 'center' ? w / 2 : al === 'right' ? w : 0;
    return [{ t: 'text', lines, x: tx, y: size * .96, size, lh: size * LINE, align: al, colour: e.stroke, ...fontProp }];
  }
  if (e.type === 'pen') {
    const p = e.points.map(v => v / k), shape = ribbon(p, e.pr, e.width * 1.6);
    if (e.pr && shape) out.push({ t: 'fill', pts: shape, colour: e.stroke, alpha: 1, smooth: true }); else line({ pts: p, closed: false, smooth: true }, e.width, e.stroke, null);
    return out;
  }
  if (connector(e)) {
    const p = e.points.map(v => v / k);
    const world = route(e, scene), path = { ...world, pts: world.pts.map((v,i) => (v - (i%2 ? e.y : e.x))/k) }, { ha, hb } = heads(e), q = path.pts, m = q.length;
    for (const s of drawn({ pts: q, closed: false, smooth: path.smooth }, e.rough)) line({ ...s, smooth: s.smooth || !!path.smooth });
    const head = (kind, tx, ty, fx, fy) => {
      const len = Math.hypot(tx - fx, ty - fy); if (kind === 'none' || !len) return;
      const ux = (tx - fx) / len, uy = (ty - fy) / len, span = Math.max(len, Math.hypot(p[p.length - 2] - p[0], p[p.length - 1] - p[1])), size = Math.min(9 + e.width * 3, span / 2);
      const point = (back, side) => [tx-size*(ux*back+uy*side), ty-size*(uy*back-ux*side)];
      const ring = (center, radius) => Array.from({length:24}, (_,i) => point(center+radius*Math.cos(i*Math.PI/12),radius*Math.sin(i*Math.PI/12))).flat();
      if (kind.startsWith('crowfoot')) {
        const segment = (...pts) => line({pts:pts.flat()}, e.width, e.stroke, null);
        if (kind.includes('many')) {
          segment(point(0,-.48),point(.8,0),point(0,.48));
        }
        if (kind.includes('one') && !kind.includes('zero')) segment(point(.85,-.45),point(.85,.45));
        if (kind==='crowfoot_one' || kind==='crowfoot_zero_or_one') segment(point(.35,-.45),point(.35,.45));
        if (kind.includes('zero')) line({pts:ring(1.13,.27), closed:true},e.width,e.stroke,null);
        return;
      }
      if (/^(triangle|diamond|circle)/.test(kind)) {
        const pts = kind.startsWith('circle') ? ring(.48,.48) : [point(0,0),point(kind.startsWith('diamond')?.55:1,-.48),...(kind.startsWith('diamond')?[point(1.1,0)]:[]),point(kind.startsWith('diamond')?.55:1,.48)].flat();
        if (!kind.endsWith('_outline')) out.push({t:'fill',pts,colour:e.stroke,alpha:1});
        line({pts,closed:true},e.width,e.stroke,null); return;
      }
      if (kind === 'dot') { const r = 2.5 + e.width, pts = []; for (let i = 0; i < 16; i++) pts.push(tx - ux * r + Math.cos(i / 16 * 6.2832) * r, ty - uy * r + Math.sin(i / 16 * 6.2832) * r); out.push({ t: 'fill', pts, colour: e.stroke, alpha: 1 }); return; }
      if (kind === 'bar') { line({ pts: [tx - uy * size * .55, ty + ux * size * .55, tx + uy * size * .55, ty - ux * size * .55] }, e.width, e.stroke, null); return; }
      const a = Math.atan2(uy, ux), wing = [tx - Math.cos(a - .45) * size, ty - Math.sin(a - .45) * size, tx, ty, tx - Math.cos(a + .45) * size, ty - Math.sin(a + .45) * size];
      if (!e.rough) line({ pts: wing }, e.width, e.stroke, null);
      else for (let i = 0; i < 2; i++) { const pts = []; wobble(wing[i * 2], wing[i * 2 + 1], wing[i * 2 + 2], wing[i * 2 + 3], e.rough === 1 ? .6 : 1.3, rand, pts); line({ pts, smooth: true }, e.width, e.stroke, null); }
    };
    const first = path.pts, fm = first.length;
    head(hb, q[m - 2], q[m - 1], first[fm - 4], first[fm - 3]); head(ha, q[0], q[1], first[2], first[3]);
    if (e.text) { const mid = midpoint(q); label(mid.x, mid.y, 220, e.stroke, true); }
    return out;
  }
  const base = shapeForm(e, w, h, n);
  if (e.type === 'frame') {
    if (e.fill) {
      const fs = fillStyleOf(e);
      out.push({ t: 'fill', pts: base.pts, colour: e.fill, alpha: fs === 'solid' ? .22 : .06, smooth: !!base.smooth });
    }
    line({ pts: base.pts, closed: true, smooth: !!base.smooth }, 1, e.clip ? e.stroke || 'muted' : 'muted', e.clip ? null : [5, 4]);
    out.push({ t: 'text', lines: [e.text || 'Frame'], x: 0, y: -7, size: 12, lh: 15, align: 'left', colour: 'muted', ...fontProp });
    return out;
  }
  const fstyle = e.fill ? fillStyleOf(e) : null;
  if (e.type === 'sticky') out.push({ t: 'fill', pts: base.pts, colour: e.fill || e.stroke, alpha: .22, smooth: !!base.smooth });
  else if (e.fill) {
    if (fstyle === 'hachure' || fstyle === 'cross') {
      const gap = Math.max(5.5, e.width * 3.5 + 3), hw = Math.max(.9, e.width * .52), ha = e.fill === 'ink' ? .34 : .52, hrand = rng((e.seed ^ 0x9e3779b9) >>> 0);
      for (const seg of hachure(base.pts, -41, gap, e.rough, hrand)) line({ pts: seg, closed: false, smooth: seg.length > 4 }, hw, e.fill, null, ha);
      if (fstyle === 'cross') for (const seg of hachure(base.pts, 49, gap, e.rough, hrand)) line({ pts: seg, closed: false, smooth: seg.length > 4 }, hw, e.fill, null, ha);
    } else out.push({ t: 'fill', pts: base.pts, colour: e.fill, alpha: fstyle === 'solid' ? 1 : .14, smooth: !!base.smooth });
  }
  if (e.type !== 'sticky') { for (const s of drawn(base, e.rough)) line(s); for (const x of base.extra || []) for (const s of drawn(x, e.rough)) line(s); }
  if (e.text) label(w / 2, e.type === 'cylinder' ? h / 2 + Math.min(h * .16, w * .3) / 2 : e.type === 'triangle' ? h * (e.flipY ? .38 : .62) : h / 2, w * (ROOM[e.type] || 1) - PAD * 2, e.type === 'sticky' ? 'ink' : e.fill && fstyle === 'solid' ? 'paper' : e.stroke, false);
  return out;
}

// ---- hold to tidy: what a rough pen stroke was meant to be ----
function simplify(pts, tol) {
  const n = pts.length / 2, keep = new Uint8Array(n), stack = [[0, n - 1]]; keep[0] = keep[n - 1] = 1;
  while (stack.length) {
    const [a, b] = stack.pop(); let far = -1, best = tol;
    for (let i = a + 1; i < b; i++) { const d = segmentDistance(pts[i * 2], pts[i * 2 + 1], pts[a * 2], pts[a * 2 + 1], pts[b * 2], pts[b * 2 + 1]); if (d > best) { best = d; far = i; } }
    if (far > 0) { keep[far] = 1; stack.push([a, far], [far, b]); }
  }
  const out = []; for (let i = 0; i < n; i++) if (keep[i]) out.push(pts[i * 2], pts[i * 2 + 1]); return out;
}
/**
 * A pen stroke's absolute points -> the clean shape it resembles, or null:
 * { type: 'rect'|'ellipse'|'diamond'|'triangle', x, y, w, h } or { type: 'line'|'arrow', points: [x0,y0,x1,y1] }.
 */
function recognise(pts) {
  const n = pts.length / 2; if (n < 4) return null;
  const b = fromPoints(pts), diag = Math.hypot(b.w, b.h); if (diag === 0) return null;
  let length = 0, far = 0, farAt = 0;
  for (let i = 1; i < n; i++) { length += Math.hypot(pts[i * 2] - pts[i * 2 - 2], pts[i * 2 + 1] - pts[i * 2 - 1]); const d = Math.hypot(pts[i * 2] - pts[0], pts[i * 2 + 1] - pts[1]); if (d > far) { far = d; farAt = i; } }
  const gap = Math.hypot(pts[n * 2 - 2] - pts[0], pts[n * 2 - 1] - pts[1]);
  if (gap > diag * .3) { // open: a line, or an arrow when the stroke doubles back in a short hook at its far end
    if (gap / length > .93) return { type: 'line', points: [pts[0], pts[1], pts[n * 2 - 2], pts[n * 2 - 1]] };
    let shaft = 0; for (let i = 1; i <= farAt; i++) shaft += Math.hypot(pts[i * 2] - pts[i * 2 - 2], pts[i * 2 + 1] - pts[i * 2 - 1]);
    const hook = length - shaft;
    return far / shaft > .93 && hook > shaft * .08 && hook < shaft * .7 ? { type: 'arrow', points: [pts[0], pts[1], pts[farAt * 2], pts[farAt * 2 + 1]] } : null;
  }
  if (length < diag * 1.6) return null;
  // closed: score each candidate by how far the stroke strays from it, relative to its size
  const error = type => { const o = form(type, b.w, b.h, 48).pts.map((v, i) => v + (i % 2 ? b.y : b.x)); let sum = 0; for (let i = 0; i < n; i++) sum += polylineDistance(pts[i * 2], pts[i * 2 + 1], o, true); return sum / n / diag; };
  const corners = simplify(pts, diag * .09).length / 2 - 1; let best = null, score = .045;
  for (const type of ['rect', 'ellipse', 'diamond', 'triangle']) { const e = error(type) * (type === 'triangle' && corners !== 3 ? 1.6 : type === 'ellipse' && corners <= 4 ? 1.25 : 1); if (e < score) { score = e; best = type; } }
  return best && { type: best, x: b.x, y: b.y, w: b.w, h: b.h };
}

// ---- paste a flow: "A -> B -> C", or indented lines ----
/** @returns {{nodes:string[], edges:number[][]}|null} null when the text is not a flow */
function flow(text) {
  if (typeof text !== 'string' || text.length > 4000) return null;
  const lines = text.replace(/\r/g, '').split('\n').filter(l => l.trim()), nodes = [], edges = [], index = new Map();
  const node = name => { const key = name.toLowerCase(); if (!index.has(key)) { index.set(key, nodes.length); nodes.push(name); } return index.get(key); };
  const arrows = /\s*(?:-+>|=+>|→)\s*/;
  if (lines.some(l => arrows.test(l))) {
    for (const l of lines) { const parts = l.split(arrows).map(s => s.trim().slice(0, 120)).filter(Boolean); parts.forEach((p, i) => { const at = node(p); if (i) edges.push([node(parts[i - 1]), at]); }); }
  } else {
    if (lines.length < 2 || !lines.some(l => /^\s/.test(l))) return null;
    const stack = []; // [indent, node]
    for (const l of lines) { const indent = /^\s*/.exec(l)[0].replace(/\t/g, '  ').length, at = nodes.length; nodes.push(l.trim().replace(/^[-*•]\s+/, '').slice(0, 120)); while (stack.length && stack[stack.length - 1][0] >= indent) stack.pop(); if (stack.length) edges.push([stack[stack.length - 1][1], at]); stack.push([indent, at]); }
  }
  return nodes.length >= 2 && nodes.length <= 80 && edges.length ? { nodes, edges } : null;
}
/**
 * Lay a flow out left to right in layers, as bound shapes and elbow arrows.
 * style: { stroke, width, rough }, k: the element scale, at: the top-left corner, measure(text, size), rand.
 */
function flowElements(graph, style, k, at, measure = roughWidth, rand = Math.random) {
  const n = graph.nodes.length, layer = new Array(n).fill(0), size = 16;
  for (let pass = 0; pass < n; pass++) for (const [a, b] of graph.edges) if (a !== b && layer[b] <= layer[a] && layer[a] < n) layer[b] = layer[a] + 1; // a cycle stops at n layers
  const cols = []; for (let i = 0; i < n; i++) (cols[layer[i]] = cols[layer[i]] || []).push(i);
  const make = type => ({ id: id(rand), type, stroke: style.stroke, width: style.width, rough: style.rough, seed: Math.floor(rand() * 0x7fffffff), ...(k !== 1 ? { k } : {}) });
  const shapes = [], tall = Math.max(...cols.filter(Boolean).map(c => c.length)); let x = 0;
  for (const col of cols.filter(Boolean)) {
    const widths = col.map(i => Math.max(110, Math.min(240, measure(graph.nodes[i], size) + 56))), wide = Math.max(...widths);
    col.forEach((i, row) => {
      const decision = /\?$/.test(graph.nodes[i]), w = widths[row] * (decision ? 1.35 : 1), h = decision ? 92 : 56, y = (row + (tall - col.length) / 2) * 104;
      const e = { ...make(decision ? 'diamond' : 'rect'), x: at.x + (x + (wide * (decision ? 1.35 : 1) - w) / 2) * k, y: at.y + (y + (92 - h) / 2) * k, w: w * k, h: h * k, text: graph.nodes[i], size: size * k };
      e.h = Math.max(e.h, labelHeight(e, measure)); shapes[i] = e;
    });
    x += wide * 1.35 + 72;
  }
  const links = graph.edges.filter(([a, b]) => a !== b).map(([a, b]) => ({ ...make('arrow'), x: 0, y: 0, w: 0, h: 0, points: [0, 0, 0, 0], a: shapes[a].id, b: shapes[b].id, route: 'elbow', ...fromPoints([shapes[a].x, shapes[a].y, shapes[b].x, shapes[b].y]) }));
  return rebind([...shapes, ...links]);
}

// ---- §310: Mermaid flowchart & subgraph parser (zero external deps) ----
/** Parse a Mermaid `flowchart`/`graph` snippet into { dir, nodes, edges, groups }, or null if not Mermaid. */
function structuredDiagram(lines, sequence) {
  const nodes=[], edges=[], events=[], groups=[], names=new Map();
  function node(key) {
    if (!names.has(key)) { names.set(key,nodes.length); nodes.push({key,label:key,type:'rect'}); }
    return names.get(key);
  }
  let attrs=null, number=false, serial=0;
  const cardinal = token => token.includes('{') || token.includes('}') ? (token.includes('o')?'crowfoot_zero_or_many':'crowfoot_one_or_many') : token.includes('o')?'crowfoot_zero_or_one':'crowfoot_one';
  for(const line of lines.slice(1)) {
    let m;
    if(sequence) {
      if((m=/^(?:participant|actor)\s+(\w+)(?:\s+as\s+(.+))?$/i.exec(line))) nodes[node(m[1])].label=m[2]||m[1];
      else if(/^autonumber$/i.test(line)) number=true;
      else if((m=/^(\w+)\s*(--?>>?|--?[x)])\s*([+-]?)(\w+)\s*:\s*(.*)$/.exec(line))) {
        const edge={from:node(m[1]),to:node(m[4]),text:(number?(++serial)+'. ':'')+m[5],dash:m[2].startsWith('--'),cross:m[2].endsWith('x'),hb:m[2].endsWith('>>')?'triangle':m[2].endsWith(')')?'arrow':'none'};
        edges.push(edge); events.push(edge);
        if(m[3]) events.push({activation:m[3]==='+'?'activate':'deactivate',from:m[3]==='+'?edge.to:edge.from});
      } else if((m=/^Note\s+(left of|right of|over)\s+(\w+)(?:\s*,\s*(\w+))?\s*:\s*(.+)$/i.exec(line))) events.push({note:m[4],where:m[1].toLowerCase(),from:node(m[2]),to:node(m[3]||m[2])});
      else if((m=/^(activate|deactivate)\s+(\w+)$/i.exec(line))) events.push({activation:m[1].toLowerCase(),from:node(m[2])});
      else if((m=/^(loop|alt|opt|par)\b(.*)/i.exec(line))) { const group={label:line,start:events.length}; groups.push(group); events.push({}); }
      else if(line==='end') {const g=groups.findLast(g=>g.end===undefined);if(g) g.end=events.length;}
    } else if(attrs!==null) {
      if(line==='}') attrs=null; else nodes[attrs].label+='\n'+line;
    } else if((m=/^(\w+)\s*\{$/.exec(line))) attrs=node(m[1]);
    else if((m=/^(\w+)\s*([|o}{]{2})(--|\.\.)([|o}{]{2})\s*(\w+)\s*:\s*(.*)$/.exec(line))) edges.push({from:node(m[1]),to:node(m[5]),ha:cardinal(m[2]),hb:cardinal(m[4]),dash:m[3]==='..',text:m[6].replace(/^"|"$/g,'')});
    else if(/^\w+$/.test(line)) node(line);
    if(nodes.length>100 || events.length>300 || edges.length>300) return null;
  }
  return nodes.length ? {sequence,er:!sequence,nodes,edges,events,groups,dir:'LR'} : null;
}
function toMermaid(elements, ids) {
  const only = ids && new Set(ids), list = elements.filter(e => !only || only.has(e.id));
  const nodes = list.filter(e => closed(e) && e.type !== 'frame' && (e.card?.title || e.text)).sort((a,b) => a.y-b.y || a.x-b.x || a.id.localeCompare(b.id));
  const names = new Map(nodes.map((e,i) => [e.id,'n'+(i+1)])), by = new Map(nodes.map(e => [e.id,e]));
  const edges = list.filter(e => connector(e) && names.has(e.a) && names.has(e.b));
  const horizontal = edges.filter(e => {
    const a=centre(by.get(e.a)), b=centre(by.get(e.b));
    return Math.abs(a.x-b.x)>Math.abs(a.y-b.y);
  }).length;
  const lines = ['flowchart '+(horizontal>edges.length/2?'LR':'TD')];
  const escape = s => String(s).replace(/[&#";|<>\[\]{}%-]/g,c=>'#'+c.charCodeAt(0)+';').replace(/\n/g,'<br/>');
  const shapes = {ellipse:['((', '))'],diamond:['{','}'],hexagon:['{{','}}'],cylinder:['[(',')]'],para:['[/','/]']};
  function emit(e) {
    const [left,right]=shapes[e.type] || (e.round?['(',')']:['[',']']);
    lines.push('  '+names.get(e.id)+left+'"'+escape(e.card?.title || e.text)+'"'+right);
  }
  const done=new Set();
  for (const frame of list.filter(e=>e.type==='frame')) {
    const members=contents(nodes,frame).filter(e=>!done.has(e.id));
    if (!members.length) continue;
    lines.push('  subgraph "'+escape(frame.text||'Frame')+'"');
    for (const e of members) { emit(e); done.add(e.id); }
    lines.push('  end');
  }
  for (const e of nodes) if (!done.has(e.id)) emit(e);
  for (const e of edges) {
    const {ha,hb}=heads(e), reversed=ha!=='none' && hb==='none';
    const op=ha!=='none' && hb!=='none'?'<-->':ha==='none' && hb==='none'?'---':e.dash?'-.->':'-->';
    lines.push('  '+names.get(reversed?e.b:e.a)+' '+op+(e.text?'|'+escape(e.text)+'|':'')+' '+names.get(reversed?e.a:e.b));
  }
  for (const e of nodes) if (validLink(e.link) && /^http/i.test(e.link)) lines.push('  click '+names.get(e.id)+' href "'+e.link.replace(/"/g,'%22')+'"');
  return lines.join('\n');
}
function mermaid(text) {
  if (typeof text !== 'string' || text.length > 20000) return null;
  let src = text.replace(/\r/g, '').trim();
  const fence = /^```(?:mermaid)?\s*\n([\s\S]*?)\n```$/i.exec(src);
  if (fence) src = fence[1].trim();
  const rawLines = src.split('\n').map(l => l.replace(/%%.*$/, '').trim()).filter(Boolean);
  if (rawLines.length < 2) return null;
  if (/^(sequenceDiagram|erDiagram)$/i.test(rawLines[0])) return structuredDiagram(rawLines,/^sequence/i.test(rawLines[0]));
  const head = /^(?:flowchart|graph)\s+(TD|TB|LR|RL|BT)\b/i.exec(rawLines[0]);
  if (!head) return null;
  const dir = head[1].toUpperCase(), nodes = [], byKey = new Map(), edges = [], groups = [], groupStack = [];
  const cleanLabel = s => s.trim().replace(/^"(.*)"$/, '$1').replace(/<br\s*\/?>/gi, '\n').replace(/#(\d{1,3});/g, (_, n) => String.fromCharCode(+n)).slice(0, 160);
  const parseNode = raw => {
    const t = raw.trim(); if (!t) return null;
    const m = /^([A-Za-z0-9_.-]+)(?:\s*(.*))?$/.exec(t);
    if (!m) return null;
    const key = m[1], rest = (m[2] || '').trim();
    let type = null, round = false, label = null;
    const shapes = [
      [/^\[\(([\s\S]+)\)\]$/, 'cylinder', false], [/^\(\[([\s\S]+)\]\)$/, 'pill', false],
      [/^\(\(\(([\s\S]+)\)\)\)$/, 'ellipse', false], [/^\(\(([\s\S]+)\)\)$/, 'ellipse', false],
      [/^\{\{([\s\S]+)\}\}$/, 'hexagon', false], [/^\[\/([\s\S]+)\/\]$/, 'para', false],
      [/^\{([\s\S]+)\}$/, 'diamond', false], [/^\(([\s\S]+)\)$/, 'rect', true], [/^\[([\s\S]+)\]$/, 'rect', false]
    ];
    for (const [re, tp, rd] of shapes) { const sm = re.exec(rest); if (sm) { type = tp; round = rd; label = cleanLabel(sm[1]); break; } }
    let idx = byKey.get(key);
    if (idx === undefined) {
      idx = nodes.length; byKey.set(key, idx);
      nodes.push({ key, label: label || key, type: type || 'rect', round: type ? round : true });
    } else if (type) { nodes[idx].type = type; nodes[idx].round = round; if (label) nodes[idx].label = label; }
    if (groupStack.length) { const g = groupStack[groupStack.length - 1]; if (!g.members.includes(idx)) g.members.push(idx); }
    return idx;
  };
  const edgeRe = /(<-->|<==>|-\.\s*([^.\n]+?)\s*\.->|-\.->|-\.-|--\s+([^-\n]+?)\s+-->|--\s+([^-\n]+?)\s+---|==\s+([^=\n]+?)\s+==>|==>|===|-->|---)(?:\s*\|([^|\n]+)\|)?/;
  for (const line of rawLines.slice(1)) {
    for (const stmt of line.split(/(?<!#\d{1,3});/).map(s => s.trim()).filter(Boolean)) {
      if (/^(?:style|classDef|class|click|linkStyle|direction)\b/i.test(stmt)) continue;
      if (/^end$/i.test(stmt)) { groupStack.pop(); continue; }
      const sub = /^subgraph\s+(?:[A-Za-z0-9_.-]+\s*\[([^\]]+)\]|"([^"]+)"|(.+))$/i.exec(stmt);
      if (sub) { const g = { title: cleanLabel(sub[1] || sub[2] || sub[3] || 'Group'), members: [] }; groups.push(g); groupStack.push(g); continue; }
      // parse chained edges: A --> B -->|yes| C
      let cur = stmt, prev = null;
      while (cur) {
        const em = edgeRe.exec(cur);
        if (!em) {
          const idx = parseNode(cur);
          if (prev !== null && idx !== null) edges[edges.length - 1].to = idx;
          break;
        }
        const left = cur.slice(0, em.index).trim(), op = em[1], lbl = cleanLabel(em[6] || em[2] || em[3] || em[4] || em[5] || '');
        const from = left ? parseNode(left) : prev;
        if (prev !== null && from !== null && edges.length && edges[edges.length - 1].to === null) edges[edges.length - 1].to = from;
        const dashed = op.startsWith('-.'), bold = op.startsWith('==') || op === '<==>', bidir = op.startsWith('<');
        const arrow = op.includes('>');
        edges.push({ from, to: null, label: lbl || undefined, dash: dashed ? 'dashed' : undefined, width: bold ? 4 : undefined, type: arrow ? 'arrow' : 'line', ha: bidir ? 'arrow' : undefined, hb: arrow ? 'arrow' : 'none' });
        prev = from; cur = cur.slice(em.index + em[0].length).trim();
      }
    }
  }
  const cleanEdges = edges.filter(e => e.from !== null && e.to !== null && e.from !== e.to);
  return nodes.length >= 1 && nodes.length <= 120 ? { dir, nodes, edges: cleanEdges, groups: groups.filter(g => g.members.length) } : null;
}
/** Lay a parsed Mermaid diagram out as Epoch shapes, bound elbow arrows, and subgraph frames (§310). */
function mermaidElements(parsed, style, k, at, measure = roughWidth, rand = Math.random) {
  const n = parsed.nodes.length, layer = new Array(n).fill(0), size = 16;
  for (let pass = 0; pass < n; pass++) for (const e of parsed.edges) if (layer[e.to] <= layer[e.from] && layer[e.from] < n) layer[e.to] = layer[e.from] + 1;
  const maxL = Math.max(0, ...layer);
  const rev = parsed.dir === 'RL' || parsed.dir === 'BT';
  const horiz = parsed.dir === 'LR' || parsed.dir === 'RL';
  const layers = []; for (let i = 0; i < n; i++) { const l = rev ? maxL - layer[i] : layer[i]; (layers[l] = layers[l] || []).push(i); }
  const cols = layers.filter(Boolean), maxCross = Math.max(1, ...cols.map(c => c.length));
  const make = (type, extra = {}) => ({ id: id(rand), type, stroke: style.stroke || 'ink', width: style.width || 2, rough: style.rough ?? 1, seed: Math.floor(rand() * 0x7fffffff), ...(k !== 1 ? { k } : {}), ...(style.font ? { font: style.font } : {}), ...extra });
  if(parsed.sequence || parsed.er) {
    const sequence=parsed.sequence, stride=Math.max(270,...parsed.nodes.map(nd=>Math.max(...nd.label.split('\n').map(l=>measure(l,size)))+100));
    const boxes=parsed.nodes.map((nd,i)=>make('rect',{x:at.x+i*stride*k,y:at.y,w:(stride-(sequence?85:55))*k,h:(48+22*(nd.label.split('\n').length-1))*k,text:nd.label,size:size*k}));
    const output=[...boxes], center=i=>boxes[i].x+boxes[i].w/2;
    const link=(type,pts,props)=>make(type,{...fromPoints(pts),...props});
    if(!sequence) {
      const gap=(Math.max(0,...parsed.edges.map(edge=>measure(edge.text,size)))+96)*k;
      const height=Math.max(...boxes.map(box=>box.h));
      let left=at.x;
      for(const col of cols) {
        col.forEach((i,r)=>{
          const box=boxes[i], rows=box.text.split('\n'), g=id(rand);
          Object.assign(box,{x:left,y:at.y+(r+(maxCross-col.length)/2)*(height+64*k),g,rough:0});
          delete box.text;
          const text=(value,x,y,stroke)=>output.push(make('text',{g,text:value,x,y,w:measure(value,size)*k,h:22*k,size:size*k,stroke}));
          text(rows[0],left+(box.w-measure(rows[0],size)*k)/2,box.y+7*k,box.stroke);
          output.push(link('line',[left,box.y+33*k,left+box.w,box.y+33*k],{g,rough:0,width:1,stroke:'muted'}));
          rows.slice(1).forEach((value,row)=>{
            const match=/^(.*?)\s+((?:PK|FK|UK)\b.*)$/.exec(value), y=box.y+(40+22*row)*k;
            text(match?match[1]:value,left+10*k,y,box.stroke);
            if(match) text(match[2],left+box.w-(measure(match[2],size)+10)*k,y,'muted');
          });
        });
        left+=boxes[col[0]].w+gap;
      }
      for(const edge of parsed.edges) output.push(link('arrow',[center(edge.from),at.y,center(edge.to),at.y],{a:boxes[edge.from].id,b:boxes[edge.to].id,route:'elbow',ha:edge.ha,hb:edge.hb,...(edge.text?{text:edge.text,size:size*k}:{}),...(edge.dash?{dash:'dashed'}:{})}));
      return rebind(output);
    }
    const row=i=>at.y+(100+i*80)*k;
    const rows=[], messageRows=[];
    let nextRow=0;
    for(const event of parsed.events) {
      rows.push(nextRow);
      if(event.hb) messageRows.push(nextRow);
      if(event.note || event.hb) nextRow++;
    }
    rows.push(nextRow);
    let lastMessage;
    for(let i=0;i<n;i++) output.push(link('line',[center(i),at.y+48*k,center(i),row(Math.max(0,nextRow-1))+32*k],{dash:'dashed'}));
    for(const g of parsed.groups) output.unshift(make('frame',{x:at.x-20*k,y:row(rows[g.start])-35*k,w:(n*stride-45)*k,h:row(rows[g.end??parsed.events.length])-row(rows[g.start])+40*k,text:g.label,size:size*k}));
    const active=new Map();
    for(const [i,event] of parsed.events.entries()) {
      if(event.from===undefined) continue;
      if(event.hb) lastMessage=rows[i];
      const y=row(event.activation?(lastMessage??messageRows[0]??0):rows[i]), x=center(event.from), dest=center(event.to??event.from);
      if(event.activation==='activate') active.set(event.from,y);
      else if(event.activation==='deactivate' && active.has(event.from)) {
        const top=active.get(event.from); output.push(make('rect',{x:x-5*k,y:top,w:10*k,h:y-top,fill:'muted'}));active.delete(event.from);
      } else if(event.note) output.push(make('sticky',{x:(x+dest)/2+(event.where==='left of'?-185:event.where==='right of'?15:-80)*k,y:y-30*k,w:160*k,h:60*k,text:event.note,size:size*k}));
      else if(event.hb) {
        const self=x===dest, pts=self?[x,y,x+60*k,y,x+60*k,y+30*k,x,y+30*k]:[x,y,dest,y];
        const g=event.cross ? id(rand) : undefined;
        output.push(link('arrow',pts,{hb:event.hb,...(g?{g}:{}),...(event.text?{text:event.text,size:size*k}:{}),...(event.dash?{dash:'dashed'}:{})}));
        if(event.cross) {
          const endY=pts.at(-1), radius=5*k;
          for(const sign of [-1,1]) output.push(link('line',[dest-radius,endY+sign*radius,dest+radius,endY-sign*radius],{g}));
        }
      }
    }
    return output;
  }
  const shapes = new Array(n);
  const allDims = cols.map(col => col.map(i => {
    const nd = parsed.nodes[i], lines = nd.label.split('\n');
    const tw = Math.max(...lines.map(l => measure(l, size)));
    const mult = nd.type === 'diamond' ? 1.4 : nd.type === 'ellipse' ? 1.2 : 1;
    const w = Math.max(116, Math.min(240, (tw + 52) * mult));
    const h = nd.type === 'diamond' ? 96 : nd.type === 'cylinder' ? 88 : Math.max(58, lines.length * size * 1.25 + 32);
    return { w, h };
  }));
  const globalW = Math.max(120, ...allDims.flat().map(d => d.w)), globalH = Math.max(60, ...allDims.flat().map(d => d.h));
  let mainOff = 0;
  cols.forEach((col, ci) => {
    const dims = allDims[ci], maxW = Math.max(...dims.map(d => d.w)), maxH = Math.max(...dims.map(d => d.h));
    col.forEach((i, row) => {
      const nd = parsed.nodes[i], { w, h } = dims[row];
      const cx = horiz ? mainOff + maxW / 2 : (row + (maxCross - col.length) / 2) * (globalW + 64) + globalW / 2;
      const cy = horiz ? (row + (maxCross - col.length) / 2) * (globalH + 54) + globalH / 2 : mainOff + maxH / 2;
      const e = { ...make(nd.type, { ...(nd.round ? { round: true } : {}), ...(style.fill ? { fill: style.fill, ...(style.fillStyle && style.fillStyle !== 'tint' ? { fillStyle: style.fillStyle } : {}), ...(style.fillStyle === 'solid' ? { solid: true } : {}) } : {}) }), x: at.x + (cx - w / 2) * k, y: at.y + (cy - h / 2) * k, w: w * k, h: h * k, text: nd.label, size: size * k };
      const nh = Math.max(e.h, labelHeight(e, measure)); e.y -= (nh - e.h) / 2; e.h = nh; shapes[i] = e;
    });
    mainOff += (horiz ? maxW + 84 : maxH + 76);
  });
  const frames = parsed.groups.map(g => {
    const b = union(g.members.map(i => shapes[i]).filter(Boolean)), pad = 34 * k;
    return make('frame', { stroke: 'muted', width: 1, rough: 0, x: b.x - pad, y: b.y - pad, w: b.w + pad * 2, h: b.h + pad * 2, text: g.title, size: 13 * k });
  });
  const links = parsed.edges.map(ed => ({
    ...make(ed.type, { ...(ed.width ? { width: ed.width } : {}), ...(ed.dash ? { dash: ed.dash } : {}), ...(ed.ha ? { ha: ed.ha } : {}), ...(ed.hb ? { hb: ed.hb } : {}), ...(ed.label ? { text: ed.label, size: 14 * k } : {}) }),
    x: 0, y: 0, w: 0, h: 0, points: [0, 0, 0, 0], a: shapes[ed.from].id, b: shapes[ed.to].id, route: 'elbow',
    ...fromPoints([shapes[ed.from].x, shapes[ed.from].y, shapes[ed.to].x, shapes[ed.to].y])
  }));
  return rebind([...frames, ...shapes, ...links]);
}

// ---- §310: Excalidraw (.excalidraw v2) lossless import & export ----
const EX_FONT_IN = { 1: 'hand', 5: 'hand', 2: 'sans', 6: 'sans', 3: 'mono', 8: 'mono', 4: 'serif', 7: 'serif' };
const EX_FONT_OUT = { dots: 3, round: 2, hand: 5, sans: 6, mono: 8, serif: 4 };
function normHex(c) {
  if (typeof c !== 'string') return null;
  const t = c.trim().toLowerCase();
  if (!t || t === 'transparent' || t === 'none') return null;
  if (t === '#1e1e1e' || t === '#000000' || t === '#000' || t === '#1b1b1d') return 'ink';
  if (/^#[0-9a-f]{3}$/.test(t)) return '#' + t[1] + t[1] + t[2] + t[2] + t[3] + t[3];
  return HEX.test(t) ? t : null;
}
/** Parse an Excalidraw v2 JSON file or clipboard payload into a validated Epoch scene ({ v: 2, elements, paper }). */
function fromExcalidraw(raw, rand = Math.random) {
  let data = raw;
  if (typeof raw === 'string') { if (raw.length > LIMITS.bytes) bad(); try { data = JSON.parse(raw); } catch { bad(); } }
  if (!data || typeof data !== 'object' || !Array.isArray(data.elements) || (data.type !== 'excalidraw' && data.type !== 'excalidraw/clipboard')) bad();
  const alive = data.elements.filter(e => e && typeof e === 'object' && !e.isDeleted);
  const idMap = new Map(), grpMap = new Map(), boundText = new Map();
  for (const e of alive) {
    if (e.type === 'text' && e.containerId) { boundText.set(e.containerId, e); continue; }
    if (e.id) idMap.set(e.id, id(rand));
  }
  const mapHead = h => HEADS.includes(h) ? h : 'none';
  const mapWidth = w => !num(w) ? 2 : w <= 1.5 ? 1 : w <= 3 ? 2 : 4;
  const mapRough = r => !num(r) ? 1 : r <= 0 ? 0 : r === 1 ? 1 : 2;
  const mapGroup = gs => { if (!Array.isArray(gs) || !gs.length) return undefined; const k = String(gs[0]); if (!grpMap.has(k)) grpMap.set(k, id(rand)); return grpMap.get(k); };
  const out = [];
  for (const e of alive) {
    if (e.type === 'text' && e.containerId) continue;
    const type = e.type === 'rectangle' ? 'rect' : e.type === 'freedraw' ? 'pen' : ['ellipse', 'diamond', 'line', 'arrow', 'text', 'frame'].includes(e.type) ? e.type : null;
    if (!type || !num(e.x) || !num(e.y)) continue;
    const stroke = normHex(e.strokeColor) || 'ink';
    const fill = normHex(e.backgroundColor);
    const fillStyle = fill ? (e.fillStyle === 'cross-hatch' ? 'cross' : e.fillStyle === 'solid' ? 'solid' : e.fillStyle === 'hachure' ? 'hachure' : 'tint') : undefined;
    const dash = e.strokeStyle === 'dashed' || e.strokeStyle === 'dotted' ? e.strokeStyle : undefined;
    const op = num(e.opacity, 5, 100) && e.opacity < 100 ? Math.max(.05, Math.min(1, Math.round(e.opacity) / 100)) : undefined;
    const g = mapGroup(e.groupIds);
    const r = num(e.angle) && Math.abs(e.angle) > 1e-6 && turnable({ type }) ? (((e.angle + Math.PI) % (2 * Math.PI) + 2 * Math.PI) % (2 * Math.PI) - Math.PI) : undefined;
    const base = {
      ...(validLink(e.link) && /^http/i.test(e.link) ? { link: e.link } : {}),
      id: idMap.get(e.id) || id(rand), type, x: e.x, y: e.y, w: Math.max(0, num(e.width) ? e.width : 0), h: Math.max(0, num(e.height) ? e.height : 0),
      stroke, width: mapWidth(e.strokeWidth), rough: type === 'frame' ? 0 : mapRough(e.roughness),
      seed: Number.isInteger(e.seed) && e.seed >= 0 ? (e.seed & 0x7fffffff) : Math.floor(rand() * 0x7fffffff),
      ...(fill ? { fill, ...(fillStyle === 'solid' ? { fillStyle: 'solid', solid: true } : fillStyle && fillStyle !== 'tint' ? { fillStyle } : {}) } : {}),
      ...(dash ? { dash } : {}), ...(e.roundness && ROUNDABLE.has(type) ? { round: true } : {}), ...(op ? { op } : {}), ...(g ? { g } : {}), ...(e.locked ? { lock: true } : {}), ...(r ? { r } : {})
    };
    if (linear(type)) {
      const rawPts = Array.isArray(e.points) ? e.points : [[0, 0], [base.w || 40, base.h || 0]];
      const abs = [];
      for (const pt of rawPts) if (Array.isArray(pt) && num(pt[0]) && num(pt[1])) abs.push(e.x + pt[0], e.y + pt[1]);
      if (abs.length < 4) continue;
      if (type !== 'pen' && abs.length > 200) abs.length = 200;
      if (type === 'pen' && abs.length > LIMITS.points * 2) abs.length = LIMITS.points * 2;
      Object.assign(base, fromPoints(abs));
      if (type === 'pen') {
        if (Array.isArray(e.pressures) && e.pressures.length === abs.length / 2 && e.pressures.every(v => num(v, 0, 1))) base.pr = e.pressures.slice();
      } else {
        const a = e.startBinding?.elementId && idMap.get(e.startBinding.elementId);
        const b = e.endBinding?.elementId && idMap.get(e.endBinding.elementId);
        if (a) base.a = a; if (b) base.b = b;
        if (e.elbowed) base.route = 'elbow'; else if (e.roundness && abs.length >= 6) base.route = 'curve';
        const ha = mapHead(e.startArrowhead), hb = mapHead(e.endArrowhead);
        if (ha !== 'none') base.ha = ha;
        if (type === 'arrow' ? hb !== 'arrow' : hb !== 'none') base.hb = hb;
        const bt = boundText.get(e.id);
        if (bt && typeof bt.text === 'string' && bt.text.trim()) {
          base.text = bt.text.slice(0, LIMITS.text); base.size = Math.max(8, num(bt.fontSize) ? bt.fontSize : 16);
          if (EX_FONT_IN[bt.fontFamily]) base.font = EX_FONT_IN[bt.fontFamily];
        }
      }
    } else if (type === 'text') {
      const txt = typeof e.text === 'string' ? e.text.slice(0, LIMITS.text) : '';
      if (!txt) continue;
      base.text = txt; base.size = Math.max(8, num(e.fontSize) ? e.fontSize : 16);
      if (EX_FONT_IN[e.fontFamily]) base.font = EX_FONT_IN[e.fontFamily];
      if (ALIGNS.includes(e.textAlign)) base.align = e.textAlign;
      if (e.autoResize === false && base.w > 0) base.wrap = true;
      if (!base.w || !base.h) { const tb = textBox(txt, base.size, base.wrap ? base.w : 0, !!base.wrap); base.w = base.w || tb.w; base.h = base.h || tb.h; }
    } else if (type === 'frame') {
      if (typeof e.name === 'string' && e.name.trim()) { base.text = e.name.slice(0, LIMITS.text); base.size = 12; }
    } else {
      const bt = boundText.get(e.id);
      if (bt && typeof bt.text === 'string' && bt.text.trim()) {
        base.text = bt.text.slice(0, LIMITS.text); base.size = Math.max(8, num(bt.fontSize) ? bt.fontSize : 16);
        if (EX_FONT_IN[bt.fontFamily]) base.font = EX_FONT_IN[bt.fontFamily];
        if (ALIGNS.includes(bt.textAlign)) base.align = bt.textAlign;
      }
    }
    out.push(base);
  }
  const bg = String(data.appState?.viewBackgroundColor || '').trim().toLowerCase();
  const paper = bg && bg !== '#ffffff' && bg !== '#fff' && bg !== 'white' ? 'look' : 'white';
  return scene({ v: 2, paper, hand: true, elements: rebind(out) });
}
/** Export an Epoch scene (or element subset) as a standards-compliant Excalidraw v2 JSON object (§310). */
function toExcalidraw(sc, pal = WHITE, routing) {
  const list = Array.isArray(sc) ? sc : sc.elements || [];
  routing ??= list;
  const present = new Set(list.map(e=>e.id));
  const out = [], now = Date.now();
  const baseOf = (e, exType) => ({
    id: e.id, type: exType, x: e.x, y: e.y, width: e.w, height: e.h, angle: e.r || 0,
    strokeColor: resolveColour(pal, e.stroke),
    backgroundColor: e.fill ? resolveColour(pal, e.fill) : e.type === 'sticky' ? resolveColour(pal, e.stroke) : 'transparent',
    fillStyle: e.fill ? (fillStyleOf(e) === 'cross' ? 'cross-hatch' : fillStyleOf(e) === 'hachure' ? 'hachure' : 'solid') : 'hachure',
    strokeWidth: e.width, strokeStyle: e.dash || 'solid', roughness: e.rough, opacity: Math.round((e.op ?? 1) * 100),
    groupIds: e.g ? [e.g] : [], frameId: null, roundness: e.round ? { type: 3 } : null,
    seed: e.seed, version: 1, versionNonce: e.seed ^ 1, isDeleted: false, boundElements: [], updated: now, link: validLink(e.link) && /^http/i.test(e.link) ? e.link : null, locked: !!e.lock
  });
  for (const e of list) {
    if (e.type === 'image' || e.type === 'card') continue;
    if (e.type === 'text') {
      const f = e.font ? EX_FONT_OUT[e.font] || 5 : (sc.hand ? 5 : 6);
      out.push({ ...baseOf(e, 'text'), text: e.text, fontSize: e.size, fontFamily: f, textAlign: e.align || 'left', verticalAlign: 'top', containerId: null, originalText: e.text, autoResize: !e.wrap, lineHeight: e.lh || LINE });
      continue;
    }
    if (e.type === 'frame') {
      out.push({ ...baseOf(e, 'frame'), name: e.text || 'Frame' });
      continue;
    }
    if (linear(e.type)) {
      const abs = connector(e) && e.points.length === 4 ? route(e, routing).pts : absolute(e), ox = abs[0], oy = abs[1], pts = [];
      for (let i = 0; i < abs.length; i += 2) pts.push([abs[i] - ox, abs[i + 1] - oy]);
      const exType = e.type === 'pen' ? 'freedraw' : e.type;
      const item = { ...baseOf(e, exType), x: ox, y: oy, points: pts };
      if (e.type === 'pen') { item.pressures = e.pr ? e.pr.slice() : []; item.simulatePressure = !e.pr; }
      else {
        const { ha, hb } = heads(e);
        item.startBinding = present.has(e.a) ? { elementId: e.a, focus: 0, gap: 4 } : null;
        item.endBinding = present.has(e.b) ? { elementId: e.b, focus: 0, gap: 4 } : null;
        const exHead = h => h === 'none' ? null : h === 'crowfoot_zero_or_many' ? 'crowfoot_many' : h === 'crowfoot_zero_or_one' ? 'crowfoot_one' : h;
        item.startArrowhead = exHead(ha); item.endArrowhead = exHead(hb);
        if (e.route === 'elbow') item.elbowed = true;
        if (e.route === 'curve') item.roundness = { type: 2 };
      }
      if (e.text) {
        const tid = e.id + '_t', mid = midpoint(route(e, routing).pts), f = e.font ? EX_FONT_OUT[e.font] || 5 : (sc.hand ? 5 : 6), tb = textBox(e.text, e.size, 220, true);
        item.boundElements.push({ id: tid, type: 'text' });
        out.push(item, { ...baseOf(e, 'text'), id: tid, x: mid.x - tb.w / 2, y: mid.y - tb.h / 2, width: tb.w, height: tb.h, angle: 0, backgroundColor: 'transparent', text: e.text, fontSize: e.size, fontFamily: f, textAlign: e.align || 'center', verticalAlign: 'middle', containerId: e.id, originalText: e.text, autoResize: true, lineHeight: e.lh || LINE });
      } else out.push(item);
      continue;
    }
    const exType = e.type === 'ellipse' ? 'ellipse' : e.type === 'diamond' ? 'diamond' : 'rectangle';
    const item = baseOf(e, exType);
    if (e.type === 'pill') item.roundness = { type: 3 };
    if (e.text) {
      const tid = e.id + '_t', f = e.font ? EX_FONT_OUT[e.font] || 5 : (sc.hand ? 5 : 6), tb = textBox(e.text, e.size, Math.max(e.size, e.w - 20), true);
      item.boundElements.push({ id: tid, type: 'text' });
      out.push(item, { ...baseOf(e, 'text'), id: tid, x: e.x + (e.w - tb.w) / 2, y: e.y + (e.h - tb.h) / 2, width: tb.w, height: tb.h, backgroundColor: 'transparent', text: e.text, fontSize: e.size, fontFamily: f, textAlign: e.align || 'center', verticalAlign: 'middle', containerId: e.id, originalText: e.text, autoResize: true, lineHeight: e.lh || LINE });
    } else out.push(item);
  }
  return { type: 'excalidraw', version: 2, source: 'epoch://draw', elements: out, appState: { viewBackgroundColor: pal.paper, gridSize: sc.grid ? 24 : null }, files: {} };
}

// ---- SVG ----
/** SVG path data for one polyline; smooth ones run through their midpoints. */
function pathData(s) {
  const p = s.pts, n = p.length / 2, f = v => Math.round(v * 100) / 100;
  if (n === 1) return `M${f(p[0])} ${f(p[1])}l.01 0`;
  let d = `M${f(p[0])} ${f(p[1])}`;
  if (s.smooth && n > 2) { for (let i = 1; i < n - 1; i++) d += `Q${f(p[i * 2])} ${f(p[i * 2 + 1])} ${f((p[i * 2] + p[i * 2 + 2]) / 2)} ${f((p[i * 2 + 1] + p[i * 2 + 3]) / 2)}`; d += `L${f(p[n * 2 - 2])} ${f(p[n * 2 - 1])}`; }
  else for (let i = 1; i < n; i++) d += `L${f(p[i * 2])} ${f(p[i * 2 + 1])}`;
  return d + (s.closed ? 'Z' : '');
}
const xml = s => String(s).replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&apos;' })[c]);
/** The topmost clipping frame that owns element `elements[idx]`, or null (§310). */
function clipFrameOf(elements, idx) {
  const e = elements[idx];
  if (!e || e.type === 'frame') return null;
  const c = centre(e), ea = e.w * e.h;
  for (let i = elements.length - 1; i >= 0; i--) {
    const f = elements[i];
    if (f.type !== 'frame' || f.clip !== true || i === idx) continue;
    if (connector(e) ? enclosed(e, f) : inside(f, c.x, c.y) && (idx > i || enclosed(e, f) || ea < f.w * f.h)) return f;
  }
  return null;
}

/**
 * A standalone SVG of the elements. colours: palette(...) for the scene's paper; images: { ref: dataURL };
 * clear: no paper behind. Each element is drawn in its own units inside a group that places and scales it.
 */
function toSVG(elements, colours, images = {}, font = 'sans-serif', clear = false, pad = 24, routing = elements, measure) {
  const b = drawingBounds(elements,routing) || { x: 0, y: 0, w: 1, h: 1 }, unit = Math.max(b.w, b.h) / 1000 || 1, x = b.x - pad * unit, y = b.y - pad * unit, w = b.w + pad * 2 * unit, h = b.h + pad * 2 * unit, f = v => +v.toPrecision(12);
  const clippers = elements.filter(e => e.type === 'frame' && e.clip === true);
  let defs = '';
  if (clippers.length) {
    defs = '<defs>' + clippers.map(fr => {
      const k = K(fr), base = shapeForm(fr, fr.w / k, fr.h / k);
      const pts = base.pts.map((v, i) => v * k + (i % 2 ? fr.y : fr.x));
      return `<clipPath id="clip-${fr.id}"><path d="${pathData({ pts, closed: true, smooth: base.smooth })}"/></clipPath>`;
    }).join('') + '</defs>';
  }
  let body = defs + (clear ? '' : `<rect x="${f(x)}" y="${f(y)}" width="${f(w)}" height="${f(h)}" fill="${xml(colours.paper)}"/>`);
  for (let idx = 0; idx < elements.length; idx++) {
    const e = elements[idx], cf = clippers.length ? clipFrameOf(elements, idx) : null;
    const linked = validLink(e.link) && /^http/i.test(e.link);
    if (linked) body += `<a href="${xml(e.link)}">`;
    body += `<g${cf ? ` clip-path="url(#clip-${cf.id})"` : ''} transform="translate(${f(e.x)} ${f(e.y)})${e.r ? ` rotate(${f(e.r * 180 / Math.PI)} ${f(e.w / 2)} ${f(e.h / 2)})` : ''} scale(${f(K(e))})"${e.op !== undefined && e.op < 1 ? ` opacity="${e.op}"` : ''}>`;
    for (const p of paint(e, measure, 48, routing)) {
      const colour = xml(resolveColour(colours, p.colour));
      if (p.t === 'image') {
        if (images[p.ref]) {
          const ft = p.flipX || p.flipY ? ` transform="translate(${p.flipX ? f(p.w) : 0} ${p.flipY ? f(p.h) : 0}) scale(${p.flipX ? -1 : 1} ${p.flipY ? -1 : 1})"` : '';
          body += `<image${p.x ? ` x="${f(p.x)}"` : ''}${p.y ? ` y="${f(p.y)}"` : ''} width="${f(p.w)}" height="${f(p.h)}" preserveAspectRatio="none"${ft} href="${xml(images[p.ref])}"/>`;
        }
      } else if (p.t === 'text') {
        const fam = p.font ? FONT_STACKS[p.font] || font : font;
        const anc = p.align === 'center' ? ' text-anchor="middle"' : p.align === 'right' ? ' text-anchor="end"' : '';
        const href = !linked && validLink(p.link) && /^https?:/i.test(p.link);
        if (href) body += `<a href="${xml(p.link)}">`;
        body += `<text font-family="${xml(fam)}" font-size="${f(p.size)}" fill="${colour}"${anc}${p.wt ? ` font-weight="${p.wt}"` : ''}${p.it ? ' font-style="italic"' : ''} xml:space="preserve">` + p.lines.map((l, i) => `<tspan x="${f(p.x)}" y="${f(p.y + i * p.lh)}">${xml(l)}</tspan>`).join('') + '</text>';
        if (href) body += '</a>';
      } else if (p.t === 'fill') body += `<path d="${pathData({ pts: p.pts, closed: true, smooth: p.smooth })}" fill="${colour}"${p.alpha < 1 ? ` fill-opacity="${p.alpha}"` : ''}/>`;
      else body += `<path d="${pathData(p)}" fill="none" stroke="${colour}" stroke-width="${p.width}" stroke-linecap="round" stroke-linejoin="round"${p.dash ? ` stroke-dasharray="${p.dash.join(' ')}"` : ''}${p.alpha < 1 ? ` stroke-opacity="${p.alpha}"` : ''}/>`;
    }
    body += linked ? '</g></a>' : '</g>';
  }
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="${f(x)} ${f(y)} ${f(w)} ${f(h)}" width="${Math.ceil(Math.min(4096, w / unit))}" height="${Math.ceil(Math.min(4096, h / unit))}">${body}</svg>`;
}

// ---- very large shapes: cut to the window in doubles before the canvas (which draws in floats) ever sees them ----
/** The part of a segment inside a box [x0,y0,x1,y1], or null. */
function clipSegment(ax, ay, bx, by, box) {
  let t0 = 0, t1 = 1; const dx = bx - ax, dy = by - ay;
  for (const [p, q] of [[-dx, ax - box[0]], [dx, box[2] - ax], [-dy, ay - box[1]], [dy, box[3] - ay]]) {
    if (p === 0) { if (q < 0) return null; continue; }
    const r = q / p; if (p < 0) { if (r > t1) return null; if (r > t0) t0 = r; } else { if (r < t0) return null; if (r < t1) t1 = r; }
  }
  return [ax + dx * t0, ay + dy * t0, ax + dx * t1, ay + dy * t1];
}
/** A polygon cut to a box. */
function clipPolygon(pts, box) {
  let out = pts;
  for (const [axis, limit, keep] of [[0, box[0], 1], [0, box[2], -1], [1, box[1], 1], [1, box[3], -1]]) {
    const src = out, n = src.length / 2; out = [];
    for (let i = 0; i < n; i++) {
      const j = (i + 1) % n, a = [src[i * 2], src[i * 2 + 1]], b = [src[j * 2], src[j * 2 + 1]], ain = (a[axis] - limit) * keep >= 0, bin = (b[axis] - limit) * keep >= 0;
      if (ain) out.push(a[0], a[1]);
      if (ain !== bin) { const t = (limit - a[axis]) / (b[axis] - a[axis]); out.push(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t); }
    }
    if (!out.length) break;
  }
  return out;
}

/**
 * Two edits of one scene, joined by element id: `theirs` plus what `mine` added, changed or removed since `base`.
 * Used when a save meets a newer scene, and to undo the model's edits without losing the owner's strokes (§161).
 */
function merge(base, mine, theirs) {
  const was = new Map(base.map(e => [e.id, JSON.stringify(e)])), now = new Map(mine.map(e => [e.id, e])), out = [];
  for (const e of theirs) { const m = now.get(e.id); if (!m) { if (!was.has(e.id)) out.push(e); } else out.push(JSON.stringify(m) === was.get(e.id) ? e : m); }
  const there = new Set(theirs.map(e => e.id));
  for (const e of mine) if (!there.has(e.id) && JSON.stringify(e) !== was.get(e.id)) out.push(e); // mine alone: added, or changed after they removed it
  return out;
}

/** Undo and redo over whole element lists (elements are never mutated, so a state is one array). */
function History(initial, cap = 200) {
  let past = [], present = initial, future = [], last = '';
  return {
    get state() { return present; },
    get canUndo() { return past.length > 0; }, get canRedo() { return future.length > 0; },
    /** group: consecutive records with the same non-empty group are one step (a drag, a run of nudges). */
    record(next, group = '') { if (next === present) return; if (!group || group !== last) { past.push(present); if (past.length > cap) past.shift(); } present = next; future = []; last = group; },
    breakGroup() { last = ''; },
    undo() { if (!past.length) return null; future.push(present); present = past.pop(); last = ''; return present; },
    redo() { if (!future.length) return null; past.push(present); present = future.pop(); last = ''; return present; },
    reset(state) { past = []; future = []; present = state; last = ''; }
  };
}
function id(rand = Math.random) { return Array.from({ length: 8 }, () => 'abcdefghijklmnopqrstuvwxyz0123456789'[Math.floor(rand() * 36)]).join(''); }

const tidyable = e => !e.lock && !['frame','pen'].includes(e.type) && !connector(e);
/** §314: align, space and size the selection. A group moves as one piece, and neighbours in a row or column end up at least 24 units apart at their level. */
function tidy(elements, ids) {
  const selected = new Set(ids), units = new Map(), counts = new Map();
  for (const e of elements) if (selected.has(e.id) && (e.g || tidyable(e))) {
    const key = e.g ? 'g ' + e.g : e.id;
    if (!units.has(key)) units.set(key, e.g ? elements.filter(m => m.g === e.g) : [e]);
  }
  const movable = [...units.values()].filter(m => !m.some(e => e.lock || e.type === 'frame'));
  const band = m => Math.round(Math.log2(K(m[0]))); // drawn at 75% or 133% zoom still counts as the same size
  for (const m of movable) counts.set(band(m), (counts.get(band(m)) || 0) + 1);
  const best = [...counts].sort((a,b) => b[1]-a[1] || a[0]-b[0])[0]?.[0], scale = 2 ** best;
  const items = movable.filter(m => band(m) === best).map(m => m.length > 1 ? { members: m, ...union(m) } : { ...m[0] });
  if (items.length < 2) return elements;
  function median(values) {
    values.sort((a,b) => a-b);
    const mid = Math.floor(values.length/2);
    return values.length % 2 ? values[mid] : (values[mid-1]+values[mid])/2;
  }
  for (const type of new Set(items.filter(e => !e.members && closed(e)).map(e => e.type))) {
    const group = items.filter(e => !e.members && e.type === type), w = median(group.map(e => e.w)), h = median(group.map(e => e.h));
    for (const e of group) if (Math.abs(e.w-w)<=w*.2 && Math.abs(e.h-h)<=h*.2) {
      e.x+=(e.w-w)/2; e.y+=(e.h-h)/2; e.w=w; e.h=h;
    }
  }
  const axes = [['y','h','x','w'],['x','w','y','h']];
  const plans = axes.map(([a,size,b,span]) => {
    const centre = e => e[a]+e[size]/2, tolerance = median(items.map(e => e[size]))/2;
    const groups = [];
    for (const e of [...items].sort((l,r) => centre(l)-centre(r))) {
      if (!groups.length || centre(e)-centre(groups.at(-1)[0])>tolerance) groups.push([]);
      groups.at(-1).push(e);
    }
    return groups.map(g => ({g:g.sort((l,r)=>l[b]-r[b]),a,size,b,span,at:median(g.map(centre))}));
  }).flat();
  for (const {g,a,size,at} of plans) for (const e of g) e[a]=at-e[size]/2;
  for (const {g,b,span} of plans) if (g.length>=2) {
    const gaps=g.slice(1).map((e,i)=>e[b]-g[i][b]-g[i][span]);
    const gap=Math.max(24*scale, g.length>=3 ? median(gaps) : gaps[0]);
    for (let i=1;i<g.length;i++) g[i][b]=g[i-1][b]+g[i-1][span]+gap;
  }
  // A lone item can still sit on another: longest rows keep their places, the rest step right or down, whichever is shorter.
  const placed = [], pad = 24*scale;
  for (const e of plans.filter(p => p.a === 'y').sort((l,r) => r.g.length-l.g.length || l.at-r.at).flatMap(p => p.g)) {
    for (let o; (o = placed.find(o => e.x<o.x+o.w+pad && o.x<e.x+e.w+pad && e.y<o.y+o.h+pad && o.y<e.y+e.h+pad));) {
      const right = o.x+o.w+pad-e.x, down = o.y+o.h+pad-e.y;
      if (right < down) e.x += right; else e.y += down;
    }
    placed.push(e);
  }
  const out = new Map();
  for (const e of items) {
    if (!e.members) { out.set(e.id, e); continue; }
    const was = union(e.members);
    for (const m of e.members) out.set(m.id, translate(m, e.x-was.x, e.y-was.y));
  }
  return rebind(elements.map(e=>out.get(e.id)||e));
}
const api = { fromMarkdown, toMarkdown, listMarkers, richLayout, plainBlocks, plainText, normalizeRich, TEXT_STYLES, LINE_SPACINGS, toMermaid, tidy, tidyable, validLink, sketchLayout, SHAPES, TYPES, COLOURS, FILL_STYLES, FONTS, ALIGNS, FONT_STACKS, WIDTHS, ROUGH, DASHES, ROUTES, HEADS, PAPERS, LIMITS, ASSET, WHITE, NAMES, ROOM, HEX, validColour, resolveColour, fillStyleOf, fontOf, palette, element, scene, assets, bounds, union, fromPoints, absolute, translate, scale, localScale, rotateGroup, flip, snap, enclosed, intersects, centre,
  ANCHORS, anchorAt, pinned, form, shapeForm, outline, drawingBounds, route, routedPts, catmullRom, midpoint, heads, inside, hit, pick, shapeAt, attachAt, attachable, contents, border, sides, rebind, expand, carried, neighbours, walk, guides, align, clampZoom, fit, between, zoomText, gridLevel, nameOf, crumbs,
  clipSegment, clipPolygon, clipFrameOf, merge, rng, ribbon, wrap, textBox, labelBox, labelHeight, paint, hachure, recognise, flow, flowElements, mermaid, mermaidElements, fromExcalidraw, toExcalidraw, pathData, toSVG, History, id, linear, connector, closed, K, turn, turnable, HAND };
if (typeof module === 'object') module.exports = api; else root.EpochDrawCore = api;
})(globalThis);
