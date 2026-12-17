/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// epoch://draw (§159, §161, §309): one deep canvas. Scene rules and geometry live in draw-core.js; main validates every save.
// The camera is the world point at the middle of the window and a zoom; everything is placed on screen in doubles here,
// so the 2D context only ever sees window-sized numbers, at any depth.
// The board mounts into any root: the draw page itself, or a page of the chat's viewer (where the model's edits are watched).
'use strict';
(() => {
const C = window.EpochDrawCore, boards = new Map();
// Main asks every open board of a drawing to save before the model reads or edits it.
window.EpochBoards = {
  flush: async id => { const b = boards.get(id); return b ? b.flush() : true; },
  backup: async () => (await Promise.all([...boards.values()].map(b => b.backup()))).every(Boolean),
  picture: (id, scene) => boards.get(id)?.picture(scene) ?? null // §214: what the model sees of a board
};
/** page: the board owns the whole document (title, leave checks, global keys). @returns {{flush, dispose, state}|null} */
async function mount(root, api, id, { page = false } = {}) {
  const off = [], listen = (target, type, fn, options) => { target.addEventListener(type, fn, options); off.push(() => target.removeEventListener(type, fn, options)); };
  const here = e => page || root.contains(e.target) || root.contains(document.activeElement);
  root.classList.add('draw-page'); if (!page) root.classList.add('draw-embedded');
  const el = (tag, cls, text) => { const n = document.createElement(tag); if (cls) n.className = cls; if (text !== undefined) n.textContent = text; return n; };
  const canvas = el('canvas', 'draw-canvas'), ctx = canvas.getContext('2d'), title = el('input', 'draw-title'), status = el('div', 'draw-status');
  const bar = el('div', 'draw-bar'), zoomBox = el('div', 'draw-zoom'), trail = el('nav', 'draw-trail'), context = el('div', 'draw-context'), inspector = el('aside', 'draw-inspector'), finder = el('div', 'draw-find'), draftBar = el('div', 'draw-draft'), presenter = el('div', 'draw-presenter');
  const fileIn = el('input'); fileIn.type = 'file'; fileIn.accept = '.excalidraw,.json'; fileIn.hidden = true;
  canvas.tabIndex = 0; canvas.setAttribute('role', 'img'); canvas.setAttribute('aria-label', 'Drawing canvas');
  title.maxLength = 200; title.setAttribute('aria-label', 'Drawing name'); status.setAttribute('role', 'status');
  bar.setAttribute('role', 'toolbar'); bar.setAttribute('aria-label', 'Drawing tools'); context.setAttribute('role', 'toolbar'); context.setAttribute('aria-label', 'Selection');
  inspector.setAttribute('aria-label', 'Style inspector'); trail.setAttribute('aria-label', 'Where you are'); zoomBox.setAttribute('role', 'group'); zoomBox.setAttribute('aria-label', 'Zoom');
  presenter.setAttribute('role', 'toolbar'); presenter.setAttribute('aria-label', 'Presentation');
  trail.hidden = context.hidden = inspector.hidden = finder.hidden = draftBar.hidden = presenter.hidden = true;
  root.append(canvas, title, trail, inspector, status, finder, draftBar, context, zoomBox, bar, presenter, fileIn);
  const linkIcon = new Path2D('M10 13l4-4m-5 2-3 3a3 3 0 004 5l4-4m1-2 3-3a3 3 0 00-4-5l-4 4');
  const first = await api.get(id);
  if (!first.ok) { status.textContent = first.message || 'Drawing not found'; bar.hidden = title.hidden = zoomBox.hidden = true; return null; }
  if (page) {
    document.documentElement.dataset.epochAi = first.chatEnabled ? 'on' : 'off';
    if (api.onChatEnabled) off.push(api.onChatEnabled(d => { document.documentElement.dataset.epochAi = d?.enabled ? 'on' : 'off'; }));
  }
  const prefs = first.preferences || {};
  const savePref = patch => api.preferences?.(patch).catch(() => {});
  const reduced = matchMedia('(prefers-reduced-motion: reduce)'), main = first.main === true || first.board === true;
  const rand31 = () => Math.floor(Math.random() * 0x7fffffff);

  // ---- state ----
  const history = C.History(first.drawing.scene.elements), images = new Map(), cache = new WeakMap(), widths = new Map();
  let elements = history.state, synced = elements, updatedAt = first.drawing.updatedAt, selected = new Set(), tool = 'select';
  let paper = first.drawing.scene.paper, grid = first.drawing.scene.grid === true, hand = first.drawing.scene.hand === true, cover = first.drawing.scene.cover || null;
  let toolLock = prefs.toolLock === true;
  // A board beside the chat frames the whole drawing and never moves the canvas's own saved view.
  let kept = first.drawing.scene.camera, cam = page && kept || null, W = 1, H = 1, home = !cam; // home: no view to return to, so the first layout frames the drawing
  let style = { stroke: 'ink', width: 2, rough: 1, fill: null, fillStyle: 'hachure', round: true, op: 1, font: null, align: null, dash: null, route: null, ha: null, hb: null, size: 16 };
  let styleClip = null, memClip = null;
  let drag = null, draft = null, poly = null, marquee = null, guideLines = [], guideGaps = [], aim = null, aimPin = null, dropFrame = null, hover = null, editing = null, space = false, anim = null, glide = null, present = null;
  let erasing = new Set(), eraseTrail = [], laserPts = [];
  let contextKey = '', inspKey = '', dirty = false, viewDirty = false, saving = null, timer = null, frame = 0, pal, bodySans = 'sans-serif', hits = [], hitAt = 0;
  cam = cam || { x: 0, y: 0, z: 1 };
  if (first.title === undefined) title.hidden = true; else title.value = first.title;
  if (page) document.title = first.board ? 'Boards' : main ? 'Canvas' : first.title || 'Drawing';

  // ---- colours & fonts: the drawing's own paper decides them, not the tab around it ----
  const look = () => { const s = getComputedStyle(document.documentElement), v = (n, d) => s.getPropertyValue(n).trim() || d; return { fg: v('--fg', '#ecebe6'), muted: v('--muted', '#8b8982'), accent: v('--accent', '#ff6a2b'), bg: v('--bg', '#09090a') }; };
  const fontStack = f => C.fontOf(f, hand, bodySans);
  const col = c => C.resolveColour(pal, c);
  function repaper() { if (root.querySelector('.draw-library:not([hidden])')) queueMicrotask(paintLibrary); pal = C.palette(paper, look()); root.dataset.paper = paper; contextKey = ''; inspKey = ''; bodySans = getComputedStyle(document.body).fontFamily || 'sans-serif'; widths.clear(); root.classList.toggle('draw-hand', hand); for (const e of elements || []) cache.delete(e); if (editing) { renderBlocks(editing, editorSelection(editing)); syncEditorStyle(); } }
  repaper();
  const measure = (text, size, fam = fontStack(), weight = 400, italic = false) => {
    const key = weight + String(italic) + fam + '\0' + text;
    let w = widths.get(key);
    if (w === undefined) { ctx.save(); ctx.setTransform(1, 0, 0, 1, 0, 0); ctx.font = `${italic ? "italic " : ""}${weight} 100px ${fam}`; w = ctx.measureText(text).width; ctx.restore(); if (widths.size > 6000) widths.clear(); widths.set(key, w); }
    return w * size / 100;
  };
  const measFor = f => (text, size, font, wt, it) => measure(text, size, fontStack(font || f), wt, it);
  const primsOf = (e, n, list) => { if (C.connector(e)) return C.paint(e, measFor(e.font), n, list); let c = cache.get(e); if (!c || c.n !== n) { c = { n, prims: C.paint(e, measFor(e.font), n) }; cache.set(e, c); } return c.prims; };
  function image(ref) {
    if (!images.has(ref)) { const img = new Image(); images.set(ref, img); api.imageRead(ref).then(r => { if (r?.ok && /^data:image\/(?:png|jpeg|gif|webp);base64,/.test(r.url)) { img.onload = draw; img.src = r.url; } }).catch(() => {}); }
    return images.get(ref);
  }

  // ---- drawing: one routine for the window, the note's picture and exports ----
  const sizeNow = () => { W = canvas.clientWidth || 1; H = canvas.clientHeight || 1; };
  const sx = x => (x - cam.x) * cam.z + W / 2, sy = y => (y - cam.y) * cam.z + H / 2;
  const wx = px => (px - W / 2) / cam.z + cam.x, wy = py => (py - H / 2) / cam.z + cam.y;
  function trace(c, pts, ox, oy, s, loop, smooth) {
    const n = pts.length / 2; c.beginPath(); c.moveTo(ox + pts[0] * s, oy + pts[1] * s);
    if (smooth && n > 2) { for (let i = 1; i < n - 1; i++) c.quadraticCurveTo(ox + pts[i * 2] * s, oy + pts[i * 2 + 1] * s, ox + (pts[i * 2] + pts[i * 2 + 2]) / 2 * s, oy + (pts[i * 2 + 1] + pts[i * 2 + 3]) / 2 * s); c.lineTo(ox + pts[n * 2 - 2] * s, oy + pts[n * 2 - 1] * s); }
    else for (let i = 1; i < n; i++) c.lineTo(ox + pts[i * 2] * s, oy + pts[i * 2 + 1] * s);
    if (loop) c.closePath();
  }
  /** Draw a small HUD pill badge (live W×H, rotation angle, or spacing gap). */
  function badge(c, x, y, text) {
    c.save(); c.font = `500 11px ${bodySans}`; c.textAlign = 'center'; c.textBaseline = 'middle';
    const w = Math.ceil(c.measureText(text).width) + 12, h = 20, r = 5, bx = Math.max(6, Math.min(W - w - 6, x - w / 2)), by = Math.max(6, Math.min(H - h - 6, y - h / 2));
    c.fillStyle = pal.ink; c.globalAlpha = .88; c.beginPath(); c.roundRect(bx, by, w, h, r); c.fill();
    c.globalAlpha = 1; c.fillStyle = pal.paper; c.fillText(text, bx + w / 2, by + h / 2 + .5); c.restore();
  }
  /** v: { x, y, z, w, h } a camera and its window. marks: collects where elements too small to draw are, for the dotted hint. */
  function paintScene(c, v, list, colours, marks, routing=list) {
    const box = [-64, -64, v.w + 64, v.h + 64];
    const hasClip = list.some(x => x.type === 'frame' && x.clip === true);
    for (let li = 0; li < list.length; li++) {
      const e = list[li];
      const s = v.z * C.K(e), ox = (e.x - v.x) * v.z + v.w / 2, oy = (e.y - v.y) * v.z + v.h / 2, ew = e.w * v.z, eh = e.h * v.z, margin = (e.width * 2 + 24) * s;
      const bb = C.connector(e) ? C.fromPoints(C.route(e,routing).pts) : e.r ? C.bounds(e) : e, bx = (bb.x - v.x) * v.z + v.w / 2, by = (bb.y - v.y) * v.z + v.h / 2;
      if (bx + bb.w * v.z < -margin || by + bb.h * v.z < -margin || bx > v.w + margin || by > v.h + margin) continue;
      const big = Math.max(ew, eh);
      if (big < .75) { if (marks) marks.push(ox, oy); continue; } // too small to see: skipped, and marked
      const clipFr = hasClip ? C.clipFrameOf(list, li) : null;
      if (clipFr) {
        c.save();
        const fk = C.K(clipFr), fs = v.z * fk, fox = (clipFr.x - v.x) * v.z + v.w / 2, foy = (clipFr.y - v.y) * v.z + v.h / 2;
        const fb = C.shapeForm(clipFr, clipFr.w / fk, clipFr.h / fk);
        trace(c, fb.pts, fox, foy, fs, true, fb.smooth); c.clip();
      }
      let fade = (big < 1.5 ? (big - .75) / .75 : 1) * (e.op ?? 1);
      if (marks && erasing.has(e.id)) fade *= .22; // dim elements queued for deletion during eraser drag
      c.globalAlpha = fade; c.lineCap = c.lineJoin = 'round';
      if (big < 5) { c.fillStyle = C.resolveColour(colours, e.stroke); c.fillRect(ox, oy, Math.max(1, ew), Math.max(1, eh)); if (clipFr) c.restore(); continue; }
      const huge = big > 20000 && !e.r;
      if (e.r) { c.save(); c.translate(ox + ew / 2, oy + eh / 2); c.rotate(e.r); c.translate(-ox - ew / 2, -oy - eh / 2); }
      for (const p of primsOf(e, big < 700 ? 48 : big < 8000 ? 192 : 768, routing)) {
        const colour = C.resolveColour(colours, p.colour);
        if (p.t === 'image') {
          const img = image(p.ref), ix = ox + (p.x || 0) * s, iy = oy + (p.y || 0) * s, iw = p.w * s, ih = p.h * s;
          if (img.complete && img.naturalWidth) {
            if (p.flipX || p.flipY) { c.save(); c.translate(ix + iw / 2, iy + ih / 2); c.scale(p.flipX ? -1 : 1, p.flipY ? -1 : 1); c.drawImage(img, -iw / 2, -ih / 2, iw, ih); c.restore(); }
            else c.drawImage(img, ix, iy, iw, ih);
          } else { c.save(); c.globalAlpha = fade * .3; c.strokeStyle = colours.muted; c.strokeRect(ix, iy, iw, ih); c.restore(); }
        } else if (p.t === 'text') {
          const px = p.size * s; if (px < 2.5 || px > 4000) continue;
          c.globalAlpha = fade * Math.min(1, (px - 2.5) / 2.5); c.fillStyle = colour; c.font = `${p.it ? "italic " : ""}${p.wt || 400} ${px}px ${fontStack(p.font)}`; c.textBaseline = 'alphabetic'; c.textAlign = p.align;
          p.lines.forEach((line, i) => c.fillText(line, ox + p.x * s, oy + (p.y + i * p.lh) * s)); c.globalAlpha = fade;
        } else if (p.t === 'fill') {
          c.globalAlpha = fade * p.alpha; c.fillStyle = colour;
          if (huge) { const cut = C.clipPolygon(p.pts.map((val, i) => (i % 2 ? oy : ox) + val * s), box); if (cut.length >= 6) { trace(c, cut, 0, 0, 1, true, false); c.fill(); } }
          else { trace(c, p.pts, ox, oy, s, true, p.smooth); c.fill(); }
          c.globalAlpha = fade;
        } else {
          if (p.alpha !== undefined && p.alpha < 1) c.globalAlpha = fade * p.alpha;
          c.strokeStyle = colour; c.lineWidth = Math.max(.75, p.width * s); c.setLineDash(p.dash ? p.dash.map(d => d * s) : []);
          if (huge) {
            const n = p.pts.length / 2; c.beginPath();
            for (let i = 0; i < n - (p.closed ? 0 : 1); i++) { const j = (i + 1) % n, q = C.clipSegment(ox + p.pts[i * 2] * s, oy + p.pts[i * 2 + 1] * s, ox + p.pts[j * 2] * s, oy + p.pts[j * 2 + 1] * s, box); if (q) { c.moveTo(q[0], q[1]); c.lineTo(q[2], q[3]); } }
          } else trace(c, p.pts, ox, oy, s, p.closed, p.smooth);
          c.stroke(); c.setLineDash([]);
          if (p.alpha !== undefined && p.alpha < 1) c.globalAlpha = fade;
        }
      }
      if (e.r) c.restore();
      if (clipFr) c.restore();
    }
    c.globalAlpha = 1;
  }
  const chosen = () => elements.filter(e => selected.has(e.id));
  const shown = () => {
    const hidden = editing?.target?.id;
    const list = hidden ? elements.map(e => {
      if (e.id !== hidden) return e;
      if (!editing.label) return null;
      const previewText = C.plainText(editing.blocks);
      const live = previewText && C.closed(e) && e.type !== 'frame' ? grown({ ...e, text: previewText, rich: editing.blocks, lh: editing.lh, size: editing.size, font: editing.font }) : e;
      return { ...live, text: undefined };
    }).filter(Boolean) : elements;
    return draft ? [...list, ...[].concat(draft)] : list;
  };
  const screenBox = b => ({ x: sx(b.x), y: sy(b.y), w: b.w * cam.z, h: b.h * cam.z });
  const corners = b => [[b.x, b.y], [b.x + b.w, b.y], [b.x + b.w, b.y + b.h], [b.x, b.y + b.h]];
  /** All control-point vertices of a connector in screen px, and midpoint bend handles between adjacent vertices (§310). */
  const connectorPts = e => {
    const p = C.absolute(e), out = [];
    if(p.length===4) {
      const q=C.route(e,elements).pts;
      p[0]=q[0]; p[1]=q[1]; p[2]=q.at(-2); p[3]=q.at(-1);
    } for (let i = 0; i < p.length; i += 2) out.push([sx(p[i]), sy(p[i + 1])]); return out; };
  const connectorMids = e => {
    if (e.route === 'elbow') return [];
    if(e.points.length===4){const mid=C.midpoint(C.route(e,elements).pts);return [[sx(mid.x),sy(mid.y)]];}
    const pts = connectorPts(e), out = [];
    for (let i = 0; i + 1 < pts.length; i++) out.push([(pts[i][0] + pts[i + 1][0]) / 2, (pts[i][1] + pts[i + 1][1]) / 2]);
    return out;
  };
  const ends = e => { const pts = connectorPts(e); return [pts[0],pts.at(-1)]; };
  const single = () => selected.size === 1 ? chosen()[0] : null;
  // §309: single rotated element gets all 8 handles in its own rotated local frame; multi-select with rotated keeps corners
  const singleHandlesWorld = (e, pad = 5 / cam.z) => {
    const x0 = e.x - pad, y0 = e.y - pad, x1 = e.x + e.w + pad, y1 = e.y + e.h + pad, mx = e.x + e.w / 2, my = e.y + e.h / 2;
    return [[x0, y0], [x1, y0], [x1, y1], [x0, y1], [mx, y0], [x1, my], [mx, y1], [x0, my]].map(([x, y]) => { const q = C.turn(e, x, y); return [q.x, q.y]; });
  };
  const singleLocalAnchors = e => {
    const x0 = e.x, y0 = e.y, x1 = e.x + e.w, y1 = e.y + e.h, mx = e.x + e.w / 2, my = e.y + e.h / 2;
    return [[x0, y0], [x1, y0], [x1, y1], [x0, y1], [mx, y0], [x1, my], [mx, y1], [x0, my]];
  };
  const turnedMulti = () => selected.size > 1 && chosen().some(x => x.r);
  const handlesScreen = () => {
    const list = chosen(), one = list.length === 1 ? list[0] : null;
    if (!list.length || one && C.connector(one)) return [];
    if (one && one.r) return singleHandlesWorld(one).map(([x, y]) => [sx(x), sy(y)]);
    const s = screenBox(C.union(list)), b = { x: s.x - 5, y: s.y - 5, w: s.w + 10, h: s.h + 10 };
    return turnedMulti() ? corners(b) : [...corners(b), [b.x + b.w / 2, b.y], [b.x + b.w, b.y + b.h / 2], [b.x + b.w / 2, b.y + b.h], [b.x, b.y + b.h / 2]];
  };
  const resizeCursor = (i, rad = 0) => {
    const base = [135, 45, 135, 45, 0, 90, 0, 90][i] || 0;
    const deg = ((base + rad * 180 / Math.PI) % 180 + 180) % 180;
    return deg < 22.5 || deg >= 157.5 ? 'ns-resize' : deg < 67.5 ? 'nesw-resize' : deg < 112.5 ? 'ew-resize' : 'nwse-resize';
  };
  /** The turn handle 36 px below the selection's bottom (§215/§224/§309: single or multi-select), in screen pixels, or null. */
  const turnAt = () => {
    const list = chosen(); if (!list.length || list.some(e => e.lock)) return null;
    if (list.length === 1) { if (!C.turnable(list[0])) return null; const s = screenBox(C.bounds(list[0])); return [s.x + s.w / 2, s.y + s.h + 36]; }
    if (!list.some(e => C.turnable(e) || C.linear(e.type))) return null;
    const s = screenBox(C.union(list)); return [s.x + s.w / 2, s.y + s.h + 36];
  };
  const traceTurned = (e, pad = 0) => {
    const b = { x: e.x - pad, y: e.y - pad, w: e.w + pad * 2, h: e.h + pad * 2 };
    ctx.beginPath(); corners(b).forEach(([x, y], i) => { const q = C.turn(e, x, y); ctx[i ? 'lineTo' : 'moveTo'](sx(q.x), sy(q.y)); }); ctx.closePath(); ctx.stroke();
  };
  const connectable = () => { const e = tool === 'select' && !drag && !editing && single(); return e && C.closed(e) && e.type !== 'frame' && Math.min(e.w, e.h) * cam.z >= 28 ? e : null; };
  const dots = e => C.sides(e, 16 / cam.z).map(p => [sx(p.x), sy(p.y)]);

  function render(now) {
    const r = devicePixelRatio || 1;
    W = canvas.clientWidth || 1; H = canvas.clientHeight || 1;
    if (canvas.width !== Math.round(W * r) || canvas.height !== Math.round(H * r)) { canvas.width = Math.round(W * r); canvas.height = Math.round(H * r); }
    if (anim) { const t = Math.min(1, (now - anim.t0) / anim.ms); cam = C.between(anim.from, anim.to, 1 - Math.pow(1 - t, 3)); if (t >= 1) anim = null; else draw(); showZoom(); }
    if (glide) { const dt = Math.min(40, now - glide.at); glide.at = now; cam = { ...cam, x: cam.x - glide.vx * dt / cam.z, y: cam.y - glide.vy * dt / cam.z }; glide.vx *= Math.pow(.994, dt); glide.vy *= Math.pow(.994, dt); if (Math.hypot(glide.vx, glide.vy) < .02) glide = null; else draw(); }
    ctx.setTransform(r, 0, 0, r, 0, 0); ctx.fillStyle = pal.paper; ctx.fillRect(0, 0, W, H);
    if (grid) {
      const g = C.gridLevel(cam.z), level = (step, alpha) => {
        const sp = step * cam.z; if (alpha <= .02 || sp < 6) return;
        ctx.globalAlpha = alpha * .5; ctx.fillStyle = pal.muted; ctx.beginPath();
        for (let x = Math.ceil(wx(0) / step) * step, i = 0; i < 400 && sx(x) < W; x += step, i++) for (let y = Math.ceil(wy(0) / step) * step, j = 0; j < 400 && sy(y) < H; y += step, j++) ctx.rect(sx(x) - .75, sy(y) - .75, 1.5, 1.5);
        ctx.fill(); ctx.globalAlpha = 1;
      };
      level(g.step / 2, g.fine); level(g.step, 1);
    }
    const marks = [];
    paintScene(ctx, { ...cam, w: W, h: H }, shown(), pal, marks);
    if (marks.length) { // contents too small to see leave one faint dot per patch of screen
      const seen = new Set(); ctx.fillStyle = pal.muted; ctx.globalAlpha = .55;
      for (let i = 0; i < marks.length && seen.size < 600; i += 2) { const key = Math.round(marks[i] / 7) + ':' + Math.round(marks[i + 1] / 7); if (seen.has(key)) continue; seen.add(key); ctx.beginPath(); ctx.arc(Math.round(marks[i] / 7) * 7, Math.round(marks[i + 1] / 7) * 7, 1, 0, 6.2832); ctx.fill(); }
      ctx.globalAlpha = 1;
    }
    ctx.fillStyle = pal.accent;
    for (const e of elements) if (e.link) {
      const b = linkBox(e);
      ctx.save();
      ctx.translate(b.x + 2, b.y + 2);
      ctx.scale(.7, .7);
      ctx.strokeStyle = pal.accent;
      ctx.lineWidth = 1.6;
      ctx.lineCap = ctx.lineJoin = 'round';
      ctx.stroke(linkIcon);
      ctx.restore();
    }
    // what is selected, and the handles it offers
    ctx.strokeStyle = ctx.fillStyle = pal.accent; ctx.lineWidth = 1;
    const list = chosen(), one = list.length === 1 ? list[0] : null;
    if (hover && !drag) { const h = elements.find(x => x.id === hover); if (h) { const s = screenBox(h); ctx.globalAlpha = .45; if (h.r) traceTurned(h, 2 / cam.z); else ctx.strokeRect(s.x - 2, s.y - 2, s.w + 4, s.h + 4); ctx.globalAlpha = 1; } }
    if (aim) { const s = screenBox(aim); ctx.globalAlpha = .9; ctx.lineWidth = 2; if (aim.r) traceTurned(aim, 3 / cam.z); else ctx.strokeRect(s.x - 3, s.y - 3, s.w + 6, s.h + 6); ctx.lineWidth = 1; ctx.globalAlpha = 1; }
    if (aim) for (const f of C.ANCHORS) { const q = C.pinned(aim, f), on = aimPin === f; ctx.beginPath(); ctx.arc(sx(q.x), sy(q.y), on ? 5 : 3, 0, Math.PI * 2); ctx.globalAlpha = on ? 1 : .55; ctx.fill(); ctx.globalAlpha = 1; }
    if (dropFrame) {
      const s = screenBox(dropFrame); ctx.save(); ctx.strokeStyle = pal.accent; ctx.lineWidth = 2; ctx.setLineDash([6, 4]); ctx.globalAlpha = .8;
      ctx.strokeRect(s.x - 2, s.y - 2, s.w + 4, s.h + 4); ctx.restore();
    }
    if (list.length && !editing && !present) {
      if (one && C.connector(one)) {
        for (const [x, y] of connectorMids(one)) { ctx.save(); ctx.globalAlpha = .65; ctx.beginPath(); ctx.arc(x, y, 3.2, 0, 6.2832); ctx.fillStyle = pal.paper; ctx.fill(); ctx.stroke(); ctx.restore(); }
        for (const [x, y] of connectorPts(one)) { ctx.beginPath(); ctx.arc(x, y, 4.5, 0, 6.2832); ctx.fillStyle = pal.paper; ctx.fill(); ctx.stroke(); }
        ctx.fillStyle = pal.accent;
      }
      else {
        if (list.length > 1 && list.length <= 60) { ctx.globalAlpha = .45; for (const e of list) { const s = screenBox(e); if (e.r) traceTurned(e); else ctx.strokeRect(s.x, s.y, s.w, s.h); } ctx.globalAlpha = 1; }
        const s = screenBox(C.union(list)), b = { x: s.x - 5, y: s.y - 5, w: s.w + 10, h: s.h + 10 };
        if (one && one.r) traceTurned(one, 5 / cam.z); else ctx.strokeRect(b.x, b.y, b.w, b.h);
        if (tool === 'select' && (!drag || drag.kind === 'resize')) {
          const hs = handlesScreen();
          for (const [x, y] of hs) {
            ctx.save(); ctx.translate(x, y); if (one?.r) ctx.rotate(one.r);
            ctx.fillStyle = pal.paper; ctx.fillRect(-4, -4, 8, 8); ctx.strokeRect(-4, -4, 8, 8); ctx.restore();
          }
        }
        const t = tool === 'select' && (!drag || drag.kind === 'turn') ? turnAt() : null;
        if (t) {
          ctx.beginPath(); ctx.moveTo(t[0], t[1] - 5); ctx.lineTo(t[0], b.y + b.h); ctx.stroke();
          ctx.beginPath(); ctx.arc(t[0], t[1], 5, 0, 6.2832); ctx.fillStyle = pal.paper; ctx.fill(); ctx.stroke();
        }
        ctx.fillStyle = pal.accent;
      }
      const link = connectable(); if (link) for (const [x, y] of dots(link)) { ctx.globalAlpha = .55; ctx.beginPath(); ctx.arc(x, y, 4, 0, 6.2832); ctx.fill(); ctx.globalAlpha = 1; }
    }
    // smart guides + equal-spacing pills
    for (const g of guideLines) { ctx.beginPath(); ctx.moveTo(sx(g[0]), sy(g[1])); ctx.lineTo(sx(g[2]), sy(g[3])); ctx.stroke(); }
    for (const g of guideGaps) badge(ctx, sx(g.x), sy(g.y) - 14, String(Math.round(g.gap / (one ? C.K(one) : 1))));
    // marquee selection or textbox drag box
    if (marquee) {
      const s = screenBox(marquee);
      ctx.save(); ctx.fillStyle = pal.accent; ctx.globalAlpha = .08; ctx.fillRect(s.x, s.y, s.w, s.h); ctx.restore();
      ctx.setLineDash([4, 4]); ctx.strokeRect(s.x, s.y, s.w, s.h); ctx.setLineDash([]);
    }
    if (drag?.kind === 'textbox' && drag.box) {
      const s = screenBox(drag.box);
      ctx.save(); ctx.strokeStyle = pal.accent; ctx.setLineDash([4, 4]); ctx.strokeRect(s.x, s.y, s.w, s.h); ctx.setLineDash([]); ctx.restore();
      if (s.w > 24) badge(ctx, s.x + s.w / 2, s.y + s.h + 16, `${Math.round(drag.box.w / kNow())} × ${Math.round(drag.box.h / kNow())}`);
    }
    // live dimension / angle HUD badges
    if (drag?.kind === 'shape' && draft) {
      const s = screenBox(draft); if (s.w > 12 || s.h > 12) badge(ctx, s.x + s.w / 2, s.y + s.h + 18, `${Math.round(draft.w / C.K(draft))} × ${Math.round(draft.h / C.K(draft))}`);
    } else if (drag?.kind === 'resize' && drag.moved && list.length) {
      const box = one || C.union(list), s = screenBox(C.union(list)), u = one ? C.K(one) : 1;
      badge(ctx, s.x + s.w / 2, s.y + s.h + 20, `${Math.round(box.w / u)} × ${Math.round(box.h / u)}`);
    } else if (drag?.kind === 'turn' && drag.moved && drag.angle !== undefined) {
      const t = turnAt(); if (t) badge(ctx, t[0] + 34, t[1], `${Math.round(drag.angle * 180 / Math.PI)}°`);
    }
    // eraser drag trail ribbon
    if (eraseTrail.length > 1) {
      const tNow = now || performance.now();
      eraseTrail = eraseTrail.filter(pt => tNow - pt.t < 240);
      if (eraseTrail.length > 1) {
        ctx.save(); ctx.lineCap = 'round'; ctx.lineJoin = 'round';
        for (let i = 1; i < eraseTrail.length; i++) {
          const a = eraseTrail[i - 1], b = eraseTrail[i], life = Math.max(0, 1 - (tNow - b.t) / 240);
          ctx.strokeStyle = pal.muted; ctx.globalAlpha = life * .45; ctx.lineWidth = 2 + life * 10;
          ctx.beginPath(); ctx.moveTo(sx(a.x), sy(a.y)); ctx.lineTo(sx(b.x), sy(b.y)); ctx.stroke();
        }
        ctx.restore(); draw();
      }
    }
    // §309: fading presentation laser pointer trail
    if (laserPts.length) {
      const tNow = now || performance.now(), LIFE = 850;
      laserPts = laserPts.filter(pt => tNow - pt.t < LIFE);
      if (laserPts.length > 1) {
        ctx.save(); ctx.lineCap = 'round'; ctx.lineJoin = 'round';
        for (let i = 1; i < laserPts.length; i++) {
          const a = laserPts[i - 1], b = laserPts[i]; if (a.cut) continue;
          const life = Math.max(0, 1 - (tNow - b.t) / LIFE);
          ctx.strokeStyle = '#ff3b30'; ctx.globalAlpha = life * .32; ctx.lineWidth = 3 + life * 10;
          ctx.beginPath(); ctx.moveTo(sx(a.x), sy(a.y)); ctx.lineTo(sx(b.x), sy(b.y)); ctx.stroke();
          ctx.strokeStyle = '#ff5a52'; ctx.globalAlpha = life * .95; ctx.lineWidth = 1.5 + life * 3;
          ctx.beginPath(); ctx.moveTo(sx(a.x), sy(a.y)); ctx.lineTo(sx(b.x), sy(b.y)); ctx.stroke();
        }
        const tip = laserPts[laserPts.length - 1], tipLife = Math.max(0, 1 - (tNow - tip.t) / LIFE);
        ctx.fillStyle = '#ff3b30'; ctx.globalAlpha = tipLife; ctx.beginPath(); ctx.arc(sx(tip.x), sy(tip.y), 4 * tipLife + 1.5, 0, Math.PI * 2); ctx.fill();
        ctx.restore(); draw();
      }
    }
    if (editing) placeEditor();
    placeContext(); paintTrail(); drawMini();
  }
  function draw() { if (!frame) frame = requestAnimationFrame(now => { frame = 0; render(now); }); }
  /** The elements as a PNG data URL on the drawing's paper (or none), fitted to `box`; null when there is nothing. */
  function picture(list, maxSide, box, clear = false, colours = pal, scale = 2, routing = list) {
    if (box === undefined) box = C.drawingBounds(list,routing);
    if (!box || !list.length) return null;
    const pad = Math.max(box.w, box.h) * .04 + 1e-9, w = box.w + pad * 2, h = box.h + pad * 2, z = Math.min(maxSide / Math.max(w, h), scale / Math.min(...list.map(C.K))), out = el('canvas'), c = out.getContext('2d');
    out.width = Math.max(1, Math.round(w * z)); out.height = Math.max(1, Math.round(h * z));
    if (!clear) { c.fillStyle = colours.paper; c.fillRect(0, 0, out.width, out.height); }
    paintScene(c, { x: box.x + box.w / 2, y: box.y + box.h / 2, z, w: out.width, h: out.height }, list, colours, undefined, routing); return out.toDataURL('image/png');
  }

  // ---- the camera ----
  let landing = 0;
  function showZoom() { zoomLabel.textContent = C.zoomText(cam.z); }
  function moved() { home = false; viewDirty = page; showZoom(); draw(); }
  function fly(to, ms) {
    sizeNow(); to = { x: to.x, y: to.y, z: C.clampZoom(to.z) }; glide = null;
    if (reduced.matches || ms === 0) { cam = to; anim = null; } else anim = { from: cam, to, t0: performance.now(), ms: ms || Math.min(900, 260 + 70 * Math.abs(Math.log2(to.z / cam.z))) };
    clearTimeout(landing); if (anim) { const flight = anim; landing = setTimeout(() => { if (anim === flight) { cam = flight.to; anim = null; showZoom(); draw(); } }, flight.ms + 120); }
    moved();
  }
  function zoomAt(px, py, factor, smooth) {
    sizeNow(); if (px === undefined) { px = W / 2; py = H / 2; }
    const z = C.clampZoom((anim ? anim.to.z : cam.z) * factor), base = anim ? anim.to : cam, x = (px - W / 2) / base.z + base.x, y = (py - H / 2) / base.z + base.y, to = { x: x - (px - W / 2) / z, y: y - (py - H / 2) / z, z };
    if (smooth) fly(to, 180); else { anim = null; cam = to; moved(); }
  }
  const fitTo = (box, fill, max) => { sizeNow(); if (box) fly(C.fit({ x: box.x, y: box.y, w: Math.max(box.w, 1e-9), h: Math.max(box.h, 1e-9) }, W, H, fill, max)); };
  const fitAll = () => elements.length ? fitTo(C.union(elements), .8, 2 / Math.min(...elements.map(C.K))) : fly({ x: 0, y: 0, z: 1 });
  /** Fly inside a shape: to what it holds when that is much smaller than it, else to the shape itself. */
  function dive(e) { const inner = C.contents(elements, e), b = inner.length && C.union(inner); select([]); fitTo(b && b.w < e.w * .25 && b.h < e.h * .25 ? b : e, b && b.w < e.w * .25 ? .6 : .9); }
  const crumbs = () => C.crumbs(elements, anim ? anim.to : cam, W, H);
  function climb() { const path = crumbs(); if (!path.length) return false; path.length > 1 ? fitTo(path[path.length - 2], .9) : fitAll(); return true; }
  let trailKey = '';
  function paintTrail() {
    const path = drag || anim ? null : crumbs(), key = path ? path.map(e => e.id + C.nameOf(e)).join('/') : trailKey;
    if (key === trailKey) return; trailKey = key; trail.replaceChildren(); trail.hidden = !path.length;
    const crumb = (text, fn, here) => { const b = el('button', 'draw-crumb', text); b.type = 'button'; if (here) b.setAttribute('aria-current', 'true'); b.onclick = () => { fn(); canvas.focus(); }; trail.append(b); };
    crumb(first.title || 'Canvas', fitAll); path.forEach((e, i) => { trail.append(el('span', 'draw-crumb-gap', '›')); crumb(C.nameOf(e), () => fitTo(e, .9), i === path.length - 1); });
  }

  // ---- saving: 600 ms after a change, with the note's picture; the view alone is saved on leaving ----
  const scene = () => ({ v: 2, elements, paper, ...(grid ? { grid: true } : {}), ...(hand ? { hand: true } : {}), ...(cover ? { cover } : {}), ...(page ? { camera: { x: cam.x, y: cam.y, z: cam.z } } : kept ? { camera: kept } : {}) });
  function changed() { dirty = true; clearTimeout(timer); timer = setTimeout(flush, 600); paintBar(); paintContext(); paintInspector(); draw(); }
  function settle(list) { const ids = new Set(list.map(e => e.id)); return C.rebind(list.map(e => C.connector(e) && (e.a && !ids.has(e.a) || e.b && !ids.has(e.b)) ? { ...e, a: ids.has(e.a) ? e.a : undefined, b: ids.has(e.b) ? e.b : undefined } : e)); }
  function commit(next, group) { history.record(settle(next), group); elements = history.state; changed(); }
  async function flush() {
    clearTimeout(timer);
    if (saving) { const ok = await saving; return ok && (dirty || viewDirty) ? flush() : ok; }
    if (!dirty && !viewDirty) return true;
    const sent = elements, body = scene(), preview = main || !dirty ? undefined : picture(sent, 1200, cover || undefined);
    saving = (async () => {
      let r = await api.save(id, body, updatedAt, preview);
      let kept = sent;
      if (!r.ok && r.error === 'conflict') {
        const now = await api.get(id); if (!now.ok) return false;
        kept = settle(C.merge(synced, elements, now.drawing.scene.elements)); history.record(kept); elements = history.state; updatedAt = now.drawing.updatedAt; showDraft(now.draft);
        r = await api.save(id, { ...body, elements: kept }, updatedAt, main ? undefined : picture(kept, 1200, cover || undefined));
      }
      if (!r.ok) { status.textContent = r.message || 'Drawing could not be saved'; return false; }
      updatedAt = r.updatedAt; synced = kept; status.textContent = '';
      if (elements === kept) { dirty = false; viewDirty = false; }
      return true;
    })().catch(() => { status.textContent = 'Drawing could not be saved'; return false; });
    const ok = await saving; saving = null; draw(); return ok;
  }
  const leave = async () => { commitEditor(); return flush(); };
  const betweenEdits = () => !editing && !drag && !draft && !poly && !erasing.size;
  const backup = async () => betweenEdits() && await flush() && betweenEdits() && !dirty && !saving && !viewDirty;
  boards.set(id, { flush: leave, backup, picture: sc => picture(sc?.elements || [], 1200) });
  if (page) { window.EpochDocs = { leave, backup, resume() {} }; listen(window, 'beforeunload', e => { if (dirty || saving) { e.preventDefault(); e.returnValue = ''; } }); }
  listen(window, 'blur', () => { space = false; canvas.dataset.pan = 'false'; flush(); });
  function showDraft(on) { draftBar.hidden = !on; }
  async function reload(focus) {
    const r = await api.get(id); if (!r.ok) return;
    showDraft(r.draft);
    if (r.drawing.updatedAt === updatedAt || dirty || saving || drag || editing) return;
    updatedAt = r.drawing.updatedAt; synced = r.drawing.scene.elements; history.record(synced); elements = history.state; kept = r.drawing.scene.camera;
    cover = r.drawing.scene.cover || null; if (r.drawing.scene.paper !== paper) { paper = r.drawing.scene.paper; repaper(); } if ((r.drawing.scene.hand === true) !== hand) { hand = !hand; repaper(); }
    select([...selected].filter(i => elements.some(e => e.id === i))); paintBar(); draw();
    if (!page) fitAll();
    else if (focus && [focus.x, focus.y, focus.z].every(Number.isFinite)) { cam.x = focus.x; cam.y = focus.y; cam.z = Math.min(1e5, Math.max(1e-3, focus.z)); draw(); }
  }
  off.push(api.onChange(p => { if (p?.id === id) reload(p.focus); }));
  if (api.onZoom) off.push(api.onZoom(dir => dir === 'reset' ? zoomAt(undefined, undefined, 1 / cam.z, true) : zoomAt(undefined, undefined, dir === 'in' ? 1.5 : 1 / 1.5, true)));
  title.onchange = async () => { const name = title.value.trim() || 'Untitled'; title.value = name; const r = await api.rename(id, name); if (r.ok) { if (page) document.title = name; } else status.textContent = r.message || 'Drawing could not be saved'; };
  title.onkeydown = e => { e.stopPropagation(); if (e.key === 'Enter' || e.key === 'Escape') { e.preventDefault(); canvas.focus(); } };
  {
    const act = (text, what) => { const b = el('button', 'doc-button', text); b.type = 'button'; b.onclick = async () => { commitEditor(); await flush(); const r = await api.draft(id, what); if (r?.ok) { showDraft(false); await reload(); } else status.textContent = r?.message || 'Drawing could not be saved'; canvas.focus(); }; draftBar.append(b); };
    act('Undo', 'undo'); act('Keep', 'keep'); showDraft(first.draft);
  }

  // ---- the tool row, the zoom readout and the menus ----
  const controlPaths = {
    'select': 'M5 3l14 10-7 1-3 7z',
    'hand': 'M6 13V8a1.5 1.5 0 013 0v4-7a1.5 1.5 0 013 0v7-8a1.5 1.5 0 013 0v8-6a1.5 1.5 0 013 0v9q0 7-6 7-3 0-5-3l-4-6q0-3 3 0z',
    'pen': 'M4 20l1-5L16 4l4 4L9 19zM14 6l4 4',
    'rect': 'M4 5h16v14H4z',
    'arrow': 'M4 19L19 4m-9 0h9v9',
    'text': 'M4 6V4h16v2m-8-2v16m-4 0h8',
    'lock-on': 'M5 10h14v11H5zM8 10V7a4 4 0 018 0v3',
    'lock-off': 'M5 10h14v11H5zM8 10V7a4 4 0 017.5-2',
    'shapes': 'M3 3h10v10H3zM15 10l7 11H9z',
    'eraser': 'M3 14L15 2l7 7-12 12H9zM8 9l7 7',
    'laser': 'M3 20l9-9 2 2-9 9zM16 8l4-4m-6 2V2m4 8h4',
    'undo': 'M8 4L3 9l5 5M3 9h11a6 6 0 010 12',
    'redo': 'M16 4l5 5-5 5m5-5H10a6 6 0 000 12',
    'more': 'M4 12h1m6 0h1m6 0h1',
    'minus': 'M4 12h16',
    'plus': 'M4 12h16m-8-8v16',
    'ellipse': 'M21 12a9 7 0 11-18 0 9 7 0 1118 0z',
    'diamond': 'M12 2l10 10-10 10L2 12z',
    'line': 'M3 20L21 4',
    'sticky': 'M4 3h16v12l-6 6H4zM14 21v-6h6',
    'frame': 'M3 6h18M3 18h18M6 3v18M18 3v18',
    'pill': 'M9 5h6a7 7 0 010 14H9A7 7 0 019 5z',
    'para': 'M7 5h15l-5 14H2z',
    'document': 'M4 3h16v16q-4-3-8 0t-8 0z',
    'cylinder': 'M4 6a8 3 0 1016 0 8 3 0 10-16 0v12a8 3 0 0016 0V6',
    'triangle': 'M12 3l10 17H2z',
    'hexagon': 'M7 4h10l5 8-5 8H7l-5-8z',
    'star': 'M12 2l3 7 7 1-5 5 1 7-6-4-6 4 1-7-5-5 7-1z',
    'cloud': 'M6 19a5 5 0 01-1-10 7 7 0 0113-1 6 6 0 010 11z',
    'library': 'M3 4h4v16H3zM10 4v16m4-15 4-1 4 15-4 1z',
    'prev': 'M15 4l-8 8 8 8',
    'next': 'M9 4l8 8-8 8',
    'close': 'M5 5l14 14m0-14L5 19',
    'fill-hachure': 'M3 16L16 3M7 21L21 7',
    'fill-cross': 'M3 16L16 3M7 21L21 7M3 7l14 14M8 3l13 13',
    'fill-1': 'M12 3l9 12-9 6-9-6zM5 15h14',
    'fill-2': 'M12 3l9 12-9 6-9-6zM7 14h10m-9 3h8m-6-6h4',
    'dash-0': 'M3 12h18',
    'dash-1': 'M2 12h5m3 0h5m3 0h4',
    'dash-2': 'M3 12h1m4 0h1m4 0h1m4 0h1',
    'rough-0': 'M3 15L21 8',
    'rough-1': 'M3 15q4-6 8-4t10-4',
    'rough-2': 'M2 16l5-7 1 5 6-8 1 5 7-4',
    'round-0': 'M4 20V4h16',
    'round-1': 'M4 20V9q0-5 5-5h11',
    'clip': 'M5 2v17h17M2 5h17v17',
    'present': 'M3 3h18v13H3zM12 16v4m-5 2 5-3 5 3',
    'route-0': 'M3 18L21 5',
    'route-1': 'M3 18h9V5h9',
    'route-2': 'M3 18C17 18 7 5 21 5',
    'ta-left': 'M3 5h18M3 12h12M3 19h16',
    'ta-center': 'M3 5h18M6 12h12M4 19h16',
    'ta-right': 'M3 5h18M9 12h12M5 19h16',
    'align': 'M3 3v18M6 5h15v5H6zM6 14h9v5H6z',
    'al-left': 'M3 3v18M6 7h14M6 16h8',
    'al-centre': 'M12 2v20M3 7h18M7 16h10',
    'al-right': 'M21 3v18M4 7h14M10 16h8',
    'al-top': 'M2 3h20M7 6v14m9-14v8',
    'al-middle': 'M2 12h20M7 3v18m9-14v10',
    'al-bottom': 'M2 21h20M7 4v14m9-8v8',
    'al-across': 'M3 4v16m18-16v16M6 12h12m-9-3-3 3 3 3m6-6 3 3-3 3',
    'al-down': 'M4 3h16M4 21h16M12 6v12m-3-9 3-3 3 3m-6 6 3 3 3-3',
    'layer-back': 'M3 20h18M12 3v12m-5-5 5 5 5-5',
    'layer-down': 'M12 4v16m-6-6 6 6 6-6',
    'layer-up': 'M12 20V4m-6 6 6-6 6 6',
    'layer-front': 'M3 4h18M12 21V9m-5 5 5-5 5 5',
    'dup': 'M8 8h13v13H8zM4 16H3V3h13v1',
    'flip-h': 'M12 2v20M2 17l7-10v10zm20 0L15 7v10z',
    'flip-v': 'M2 12h20M7 2l10 7H7zm0 20 10-7H7z',
    'copy-style': 'M5 3h14v6H5zM19 6h2v6h-9v8',
    'group': 'M2 7V2h5m10 0h5v5m0 10v5h-5M7 22H2v-5M6 6h8v8H6zm8 4h4v8h-8v-4',
    'trash': 'M3 6h18M8 6V3h8v3M5 6l1 15h12l1-15M10 10v7m4-7v7',
    'head-none': 'M2 12h19',
    'head-arrow': 'M2 12h19m-6-6 6 6-6 6',
    'head-bar': 'M2 12h16m0-7v14',
    'head-triangle': 'M2 12h10V6l10 6-10 6v-6',
    'head-circle': 'M2 12h9a5 5 0 1010 0 5 5 0 10-10 0',
    'head-diamond': 'M2 12h7l6-6 7 6-7 6-6-6',
    'head-crowfoot-one': 'M2 12h20m-6-5v10',
    'head-crowfoot-many': 'M2 12h20m-7 0 7-6m-7 6 7 6',
    'head-crowfoot-one-or-many': 'M2 12h20m-7 0 7-6m-7 6 7 6M10 7v10',
    'head-crowfoot-zero-or-many': 'M2 12h20m-7 0 7-6m-7 6 7 6M9 9a3 3 0 100 6 3 3 0 100-6',
    'head-crowfoot-zero-or-one': 'M2 12h20m-4-5v10M9 9a3 3 0 100 6 3 3 0 100-6',
    'head-triangle-outline': 'M2 12h10V6l10 6-10 6v-6',
    'head-circle-outline': 'M2 12h9a5 5 0 1010 0 5 5 0 10-10 0',
    'head-diamond-outline': 'M2 12h7l6-6 7 6-7 6-6-6',
    'head-dot': 'M2 12h9a5 5 0 1010 0 5 5 0 10-10 0',
    'link': 'M10 13l4-4m-5 2-3 3a3 3 0 004 5l4-4m1-2 3-3a3 3 0 00-4-5l-4 4',
    'mark-hl': 'M15 4l5 5-9 9H6v-5zM4 20h16',
    'list-bullet': 'M4 6h.01M9 6h11M4 12h.01M9 12h11M4 18h.01M9 18h11',
    'list-number': 'M4 5h1v4M4 9h2M4 15h2l-2 3h2M10 6h10M10 12h10M10 18h10',
    'list-check': 'M4 7l1.5 1.5L8 5.5M4 17l1.5 1.5L8 15.5M11 7h9M11 17h9',
    'outdent': 'M3 5h18M11 10h10M11 14h10M3 19h18M7 9l-3 3 3 3',
    'indent': 'M3 5h18M11 10h10M11 14h10M3 19h18M4 9l3 3-3 3',
  };
  const glyph = (button, name) => {
    const key = name.slice(5);
    const width = { 'width-1': 1, 'width-2': 2, 'width-4': 4 }[key];
    const headFill = ['head-dot', 'head-circle', 'head-triangle', 'head-diamond'].includes(key);
    button.innerHTML = `<svg aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="${width || 1.6}" stroke-linecap="round" stroke-linejoin="round"><path fill="${headFill ? 'currentColor' : 'none'}" d="${width ? 'M3 12h18' : controlPaths[key]}"/></svg>`;
  };
  const button = (parent, name, label, fn, key) => { const b = el('button', 'draw-tool'); b.type = 'button'; b.setAttribute('aria-label', label); b.title = key ? `${label} (${key.toUpperCase()})` : label; if (key) b.setAttribute('aria-keyshortcuts', key.toUpperCase()); if (name) glyph(b, name); b.onclick = e => { fn(e); if (!e.defaultPrevented && !editing) canvas.focus(); }; parent.append(b); return b; };
  const TOOLS = [['hand', 'h', 'Hand'], ['select', 'v', 'Select'], ['pen', 'p', 'Pen'], ['rect', 'r', 'Rectangle'], ['arrow', 'a', 'Arrow'], ['text', 't', 'Text']];
  const MORE = [['ellipse', 'o'], ['diamond', 'd'], ['line', 'l'], ['sticky', 'n'], ['frame', 'f'], ['pill'], ['para'], ['document'], ['cylinder'], ['triangle'], ['hexagon'], ['star'], ['cloud']];
  const DRAWING_TOOLS = new Set(['pen', 'rect', 'arrow', 'text', ...MORE.map(m => m[0])]);
  const KEYS = new Map([...TOOLS.map(([name, key]) => [key, name]), ...MORE.filter(m => m[1]).map(([name, key]) => [key, name]), ['e', 'eraser'], ['k', 'laser'], ['1', 'select'], ['2', 'rect'], ['3', 'diamond'], ['4', 'ellipse'], ['5', 'arrow'], ['6', 'line'], ['7', 'pen'], ['8', 'text'], ['0', 'eraser']]);
  const tools = new Map();
  const lockBtn = button(bar, toolLock ? 'draw-lock-on' : 'draw-lock-off', 'Keep tool active', () => toggleLock(), 'q');
  for (const [name, key, label] of TOOLS) tools.set(name, button(bar, 'draw-' + name, label, () => setTool(name), key));
  const shapes = button(bar, 'draw-shapes', 'Shapes', e => { e.preventDefault(); openShapes(); }); shapes.setAttribute('aria-haspopup', 'menu');
  tools.set('eraser', button(bar, 'draw-eraser', 'Eraser', () => setTool('eraser'), 'e'));
  tools.set('laser', button(bar, 'draw-laser', 'Laser pointer', () => setTool('laser'), 'k'));
  bar.append(el('span', 'draw-gap'));
  const undo = button(bar, 'draw-undo', 'Undo', () => step(false)), redo = button(bar, 'draw-redo', 'Redo', () => step(true));
  const more = button(bar, 'draw-more', 'More', e => { e.preventDefault(); openMore(); }); more.setAttribute('aria-haspopup', 'menu');
  button(zoomBox, 'draw-minus', 'Zoom out', () => zoomAt(undefined, undefined, 1 / 1.5, true));
  const zoomLabel = el('button', 'draw-zoom-value'); zoomLabel.type = 'button'; zoomLabel.setAttribute('aria-label', 'Reset zoom'); zoomLabel.onclick = () => { zoomAt(undefined, undefined, 1 / cam.z, true); canvas.focus(); }; zoomBox.append(zoomLabel);
  button(zoomBox, 'draw-plus', 'Zoom in', () => zoomAt(undefined, undefined, 1.5, true));
  function toggleLock() {
    toolLock = !toolLock;
    savePref({ toolLock });
    paintBar();
  }
  /** A popover of rows or glyphs above (or below) its anchor or at a screen coordinate {x, y}. */
  function popup(anchor, cls, fill) {
    const menu = el('div', cls); menu.setAttribute('popover', 'auto'); menu.setAttribute('role', 'menu'); root.append(menu); fill(menu);
    menu.addEventListener('toggle', e => { if (e.newState === 'closed') menu.remove(); });
    menu.onkeydown = e => { e.stopPropagation(); const rows = [...menu.querySelectorAll('button')], at = rows.indexOf(document.activeElement); if (rows.length && e.target.tagName !== 'INPUT' && ['ArrowDown', 'ArrowRight', 'ArrowUp', 'ArrowLeft'].includes(e.key)) { e.preventDefault(); rows[(at + (e.key === 'ArrowUp' || e.key === 'ArrowLeft' ? -1 : 1) + rows.length) % rows.length].focus(); } if (e.key === 'Escape') { menu.hidePopover(); canvas.focus(); } };
    if (!menu.children.length) { menu.remove(); return; }
    menu.showPopover();
    if (anchor instanceof Element) {
      const box = anchor.getBoundingClientRect(), above = box.top - menu.offsetHeight - 8;
      menu.style.left = Math.max(8, Math.min(box.left + box.width / 2 - menu.offsetWidth / 2, innerWidth - menu.offsetWidth - 8)) + 'px';
      menu.style.top = (above >= 8 ? above : Math.min(innerHeight - menu.offsetHeight - 8, box.bottom + 8)) + 'px';
    } else {
      menu.style.left = Math.max(8, Math.min(anchor.x, innerWidth - menu.offsetWidth - 8)) + 'px';
      menu.style.top = Math.max(8, Math.min(anchor.y, innerHeight - menu.offsetHeight - 8)) + 'px';
    }
    menu.querySelector('button')?.focus(); return menu;
  }
  const rows = (anchor, list) => popup(anchor, 'notes-menu', menu => {
    for (const item of list.filter(Boolean)) {
      if (item === '-') { menu.append(el('div', 'draw-menu-sep')); continue; }
      const [text, fn, checked] = item;
      const b = el('button', 'doc-button', text); b.type = 'button'; b.setAttribute('role', checked === undefined ? 'menuitem' : 'menuitemcheckbox'); if (checked !== undefined) b.setAttribute('aria-checked', String(checked));
      b.onclick = async () => { menu.hidePopover(); const r = await fn(); if (r && r.ok === false) status.textContent = r.message || 'Export unavailable'; if (!editing) canvas.focus(); };
      menu.append(b);
    }
  });
  let recent = Array.isArray(prefs.recentShapes) ? prefs.recentShapes.filter(n => MORE.some(m => m[0] === n)) : [];
  function openShapes() {
    const order = [...recent, ...MORE.map(m => m[0]).filter(n => !recent.includes(n))];
    popup(shapes, 'draw-shapes', menu => { for (const name of order) button(menu, 'draw-' + name, C.NAMES[name], () => { menu.hidePopover(); setTool(name); }, MORE.find(m => m[0] === name)[1]).setAttribute('role', 'menuitem'); });
  }

  // ---- library: pieces to reuse, one click from the canvas (§169, §310) ----
  let library = null, remote = null, fetched = !api.library;
  const libraryReady = fetched ? Promise.resolve() : api.library().then(r => { if (r?.ok) remote = r.library; }, () => {}).finally(() => { fetched = true; });
  function loadLibrary() {
    if (library) return library;
    const saved = remote;
    library = Array.isArray(saved) ? saved.flatMap(it => { try { const list = C.scene({ v: 2, elements: it.elements }).elements; return list.length ? [{ name: String(it.name || 'Piece').slice(0, 60), elements: list }] : []; } catch { return []; } }).slice(0, 60)
      : [];
    return library;
  }
  const saveLibrary = () => Promise.resolve(api.saveLibrary(library)).catch(() => {});
  const shelf = el('aside', 'draw-library'); shelf.hidden = true; shelf.setAttribute('aria-label', 'Library'); root.append(shelf);
  const libraryBtn = button(bar, 'draw-library', 'Library', () => { shelf.hidden = !shelf.hidden; libraryBtn.setAttribute('aria-pressed', String(!shelf.hidden)); savePref({ libraryOpen: !shelf.hidden }); if (!shelf.hidden) paintLibrary(); });
  bar.insertBefore(libraryBtn, shapes.nextSibling);
  if (api.cardSources) {
    const addBtn = button(bar, 'draw-plus', 'Add', async e => {
      e.preventDefault(); const src = await api.cardSources(); if (!src?.ok) return;
      const pick = (list, kind) => list.length ? () => rows(addBtn, list.map(it => [it.title || 'Untitled', () => addCard(kind, it.ref)])) : null;
      rows(addBtn, [['Tab', pick(src.tabs, 'tab')], ['Note', pick(src.notes, 'note')], ['Drawing', pick(src.drawings, 'draw')]].filter(r => r[1]));
    });
    addBtn.setAttribute('aria-haspopup', 'menu'); bar.insertBefore(addBtn, libraryBtn);
  }
  async function makeDashboard(list) {
    status.textContent = 'Making a dashboard…';
    const r = await api.sketchDashboard(C.sketchLayout(list)).catch(() => null);
    status.textContent = r?.ok ? '' : r?.message || 'Could not make a dashboard';
  }
  async function addCard(kind, ref) {
    const r = await api.cardAdd(kind, ref);
    if (!r?.ok) { status.textContent = r?.message || 'Could not add that'; return; }
    const k = kNow(), c = middle(), w = 240 * k, h = (r.card.shot ? 210 : 110) * k;
    place([{ id: C.id(), type: 'card', x: c.x - w / 2, y: c.y - h / 2, w, h, stroke: 'ink', width: 1, rough: 0, seed: rand31(), ...(k !== 1 ? { k } : {}), card: r.card }]);
  }
  function pieceNow(it, c = cam) {
    const f = kNow() / C.K(it.elements[0]), b = C.union(it.elements), to = { x: c.x - b.w * f / 2, y: c.y - b.h * f / 2, w: b.w * f, h: b.h * f };
    return copied(it.elements, 0).map(x => { const y = C.scale(x, b, to), k = +(C.K(x) * f).toPrecision(6); return { ...y, k: Math.abs(k - 1) < 1e-9 ? undefined : k, ...(x.size && x.type !== 'text' ? { size: x.size * f } : {}) }; });
  }
  const sections = ['Yours','Stickers','Labels','Sticky notes','People','Explain','Data structures','Architecture','Diagrams','Planning','Wireframes'];
  const librarySearch = el('input','draw-lib-search');
  librarySearch.type = 'search'; librarySearch.placeholder = 'Search library'; librarySearch.setAttribute('aria-label', librarySearch.placeholder);
  const content = el('div','draw-lib-content'); const header = el('div','draw-lib-header'), fold = el('button','draw-lib-fold','›'), handle = el('button','draw-lib-handle','‹');
  fold.type = 'button'; handle.type = 'button';
  fold.setAttribute('aria-label','Collapse library'); handle.setAttribute('aria-label','Expand library');
  header.append(librarySearch,fold); shelf.append(header,content,handle);
  const expanded = { Stickers: true, ...(prefs.librarySections && typeof prefs.librarySections === 'object' ? prefs.librarySections : {}) };
  let savedScroll = 0;
  if (prefs.libraryFolded === true) shelf.classList.add('folded');
  function setFolded(folded) {
    if (folded) savedScroll = shelf.scrollTop;
    shelf.classList.toggle('folded',folded);
    if (!folded) shelf.scrollTop = savedScroll;
    (folded ? handle : fold).focus({preventScroll:true});
    savePref({ libraryFolded: folded });
  }
  fold.onclick=()=>setFolded(true); handle.onclick=()=>setFolded(false);
  librarySearch.oninput = () => { shelf.scrollTop = 0; paintLibrary(); };
  const previews = new WeakMap(), pending = new WeakMap();
  const observer = new IntersectionObserver(entries => {
    for (const {target,isIntersecting} of entries) {
      if (!isIntersecting || !content.contains(target)) continue;
      const item = pending.get(target), key = JSON.stringify([paper,pal,hand,document.fonts?.status]);
      let variants = previews.get(item);
      if (!variants) { variants = new Map(); previews.set(item,variants); }
      if (!variants.has(key)) variants.set(key,picture(item.elements,target.classList.contains('draw-lib-wide') ? 440 : 220,undefined,true,pal,1.5));
      const src = variants.get(key);
      if (src) target.firstChild.srcset = src + ' 2x';
      observer.unobserve(target);
    }
  },{root:shelf});
  let draggedPiece;
  function placePiece(item, at) {
    let copies;
    try { copies = C.scene({v:2,elements:pieceNow(item,at)}).elements; } catch { return; }
    place(copies);
    canvas.focus();
  }
  function paintLibrary() {
    if (!fetched) { libraryReady.then(paintLibrary); return; }
    loadLibrary(); observer.disconnect(); content.replaceChildren();
    const query = librarySearch.value.trim().toLowerCase();
    const add = el('button', 'draw-lib-add', 'Add selection'); add.type = 'button'; add.disabled = !chosen().length;
    add.onclick = () => { const list = chosen(); if (!list.length) return; const b = C.union(list); library = [{ name: (list.find(x => x.text)?.text || 'Piece').split('\n')[0].slice(0, 60), elements: copied(list, 0).map(x => C.translate(x, -b.x, -b.y)) }, ...library].slice(0, 60); saveLibrary(); paintLibrary(); };
    for (const section of sections) {
      const yours = section === 'Yours';
      const items = (yours ? library : (window.EpochDrawKits || []).filter(it=>it.section===section)).filter(it=>[section,it.name,...(it.tags || [])].some(label=>label.toLowerCase().includes(query)));
      if (query && !items.length) continue;
      const heading = el('button','draw-lib-heading',section), grid = el('div','draw-lib-grid');
      heading.type = 'button'; heading.dataset.section = section;
      const open = !!query || (expanded[section] ?? yours);
      heading.setAttribute('aria-expanded',String(open));
      heading.onclick = () => {
        if (query) return;
        expanded[section] = !open;
        savePref({ librarySections: expanded });
        paintLibrary(); content.querySelector('.draw-lib-heading[data-section="'+section+'"]')?.focus({preventScroll:true});
      };
      content.append(heading);
      if (!open) continue;
      grid.dataset.section = section; content.append(grid);
      if (yours) grid.append(add);
      for (const item of items) {
        const box = section === 'Stickers' ? null : C.union(item.elements);
        const wide = !!box && box.w >= 240 && box.w >= box.h * 2; // a small label or button reads fine in a square tile
        const b = el('button', wide ? 'draw-lib-item draw-lib-wide' : 'draw-lib-item'), img = el('img');
        b.type='button'; b.title=item.name; b.setAttribute('aria-label',item.name);
        img.alt=''; img.draggable=false; b.draggable=true; b.append(img); grid.append(b);
        if (!['Stickers','Labels','Sticky notes'].includes(section)) b.append(el('span','draw-lib-name',item.name));
        pending.set(b,item); observer.observe(b);
        b.onclick=()=>placePiece(item);
        b.ondragstart=e=>{
          draggedPiece=item; e.dataTransfer.effectAllowed='copy';
          e.dataTransfer.setData('application/x-epoch-library','piece');
          if (img.complete && img.naturalWidth) e.dataTransfer.setDragImage(img,img.clientWidth/2,img.clientHeight/2);
        };
        b.ondragend=()=>{draggedPiece=null;};
        if (yours) {
          const remove=e=>{
            e.preventDefault(); e.stopPropagation();
            library=library.filter(it=>it!==item); saveLibrary(); paintLibrary();
            (content.querySelector('.draw-lib-add') || librarySearch).focus();
          };
          b.oncontextmenu=remove; b.onkeydown=e=>{if(e.key==='Delete'||e.key==='Backspace') remove(e);};
        }
      }
    }
  }
  listen(canvas,'dragover',e=>{if(draggedPiece){e.preventDefault();e.dataTransfer.dropEffect='copy';}});
  listen(canvas,'drop',e=>{
    if (!draggedPiece) return;
    e.preventDefault(); e.stopPropagation(); sizeNow();
    const box=canvas.getBoundingClientRect();
    placePiece(draggedPiece,{x:wx(e.clientX-box.left),y:wy(e.clientY-box.top)});
    draggedPiece=null;
  });
  if (prefs.libraryOpen === true && page) { shelf.hidden = false; libraryBtn.setAttribute('aria-pressed', 'true'); queueMicrotask(paintLibrary); }
  if (page) off.push(epoch.on('paper:request', async nonce => {
    commitEditor();
    const data = elements.length ? picture(elements,4096) : null;
    const result = await epoch.invoke('paper:preview', { id, data, nonce });
    if (!result.ok) status.textContent = result.message || 'Choose a drawing first';
  }));
  const exporting = list => [['Export…', () => openExport(list !== elements)]];
  function openExport(selection = false) {
    if (!elements.length) return;
    commitEditor();
    const modal = el('dialog','draw-modal draw-export'), preview = el('img');
    modal.setAttribute('aria-label','Export drawing'); preview.alt = 'Export preview';
    const body=el('div','export-body'), options=el('div','export-options'), actions=el('footer');
    body.append(preview,options);modal.append(el('h3','','Export drawing'),body,actions);
    function field(name, values, initial) {
      const label = el('label','',name), input = el('select');
      input.setAttribute('aria-label',name);
      for (const value of values) input.add(new Option(name==='Scale'?value+'×':value,value));
      input.value = initial; label.append(input); options.append(label); return input;
    }
    const format = field('Format',['PNG','PDF','SVG','.excalidraw','Mermaid'],'PNG');
    const scope = field('Scope',selected.size ? ['Whole drawing','Selection'] : ['Whole drawing'],selection && selected.size ? 'Selection':'Whole drawing');
    const scale = field('Scale',['1','2','3'],'1'), background = field('Background',['On','Off'],'On');
    const tone = field('Paper',['White','Dark'],paper === 'white' ? 'White':'Dark');
    const list = () => scope.value === 'Selection' ? chosen() : elements;
    const raster = max => picture(list(),max,undefined,background.value === 'Off',C.palette(tone.value.toLowerCase()),Number(scale.value),elements);
    const source = el('pre'); body.insertBefore(source, options);
    const refresh = () => { const mermaid = format.value === 'Mermaid'; source.hidden=!mermaid; preview.hidden=mermaid;
      for (const btn of actions.children) if(btn.textContent.startsWith('Copy')) btn.hidden=(btn.textContent==='Copy Mermaid')!==mermaid;
      background.parentElement.hidden=tone.parentElement.hidden=mermaid;
      if(mermaid) source.textContent=C.toMermaid(list());
      preview.classList.toggle('transparent',background.value==='Off'); if(!mermaid) preview.src=raster(800); scale.parentElement.hidden=!['PNG','PDF'].includes(format.value); };
    modal.onchange=refresh;
    const action = (name,run) => {const button=el('button','doc-button',name); button.onclick=run; actions.append(button);};
    async function output(type,copy=false) {
      if (!await flush()) return;
      const opts={clear:background.value==='Off',paper:tone.value.toLowerCase(),scale:Number(scale.value),copy};
      if(scope.value==='Selection') opts.ids=list().map(e=>e.id);
      const palette = C.palette(opts.paper);
      if (type === 'png' || type === 'pdf') opts.data = raster(4096);
      if (type === 'mermaid') opts.data = C.toMermaid(list());
      if (type === 'excalidraw') {
        if (opts.clear) palette.paper = 'transparent';
        opts.data = JSON.stringify(C.toExcalidraw({ grid, elements: list() }, palette, elements));
      }
      if (type === 'svg') {
        const refs = C.assets({ elements: list() });
        const urls = await Promise.all(refs.map(async ref => [ref, (await api.imageRead(ref)).url]));
        opts.data = C.toSVG(list(), palette, Object.fromEntries(urls), fontStack(), opts.clear, 24, elements, measFor());
      }
      const result=type === 'pdf' ? await epoch.invoke('paper:preview', {id,data:opts.data}) : await api.export(id,type,opts);
      if(result?.ok) modal.close(); else status.textContent=result?.message || 'Export failed';
    }
    const save=()=>output(format.value.toLowerCase().replace('.',''));
    action('Close',()=>modal.close());
    action('Copy Mermaid',()=>output('mermaid',true)); action('Copy PNG',()=>api.copy(raster(4096))); action('Copy SVG',()=>output('svg',true)); if(!first.private) { action('Save',save); actions.lastChild.dataset.primary=''; }
    modal.onkeydown=e=>{e.stopPropagation();if(e.key==='Enter' && !first.private && e.target.tagName!=='BUTTON'){e.preventDefault();save();} else if(e.key==='Escape'){e.preventDefault();modal.close();}}; modal.onclose=()=>{modal.remove();canvas.focus();};
    root.append(modal); refresh(); modal.showModal();
  }

  // ---- §310: Excalidraw import, Mermaid modal, and Frame Presentation Mode ----
  function importExcalidraw(raw, dropAt) {
    let parsed; try { parsed = C.fromExcalidraw(raw); } catch { status.textContent = 'Not a valid .excalidraw file'; return false; }
    if (!parsed.elements.length) return false;
    const wasEmpty = !elements.length, b = C.union(parsed.elements), k = kNow(), c = dropAt || middle();
    const scaled = k === 1 ? parsed.elements : parsed.elements.map(e => {
      const to = { x: b.x, y: b.y, w: b.w * k, h: b.h * k };
      const y = C.scale(e, b, to);
      return { ...y, k: +(C.K(e) * k).toPrecision(6), ...(e.size && e.type !== 'text' ? { size: e.size * k } : {}) };
    });
    const nb = C.union(scaled);
    place(scaled.map(e => C.translate(e, c.x - nb.x - nb.w / 2, c.y - nb.y - nb.h / 2)));
    if (wasEmpty) fitAll();
    status.textContent = ''; return true;
  }
  fileIn.onchange = async () => {
    const f = fileIn.files?.[0]; fileIn.value = ''; if (!f) return;
    try { importExcalidraw(await f.text()); } catch { status.textContent = 'Could not read file'; }
  };
  function openMermaidModal() {
    const modal = el('div', 'draw-modal'); modal.setAttribute('popover', 'manual'); modal.setAttribute('role', 'dialog'); modal.setAttribute('aria-label', 'Insert Mermaid diagram');
    const hd = el('div', 'draw-modal-hd', 'Insert Mermaid diagram');
    const area = el('textarea', 'draw-modal-code'); area.spellcheck = false; area.setAttribute('aria-label', 'Mermaid source');
    area.value = 'flowchart LR\n  subgraph Service\n    A([Client]) -->|request| B{Auth?}\n  end\n  B -->|ok| C[(Database)]\n  B -. deny .-> D([Login])';
    const foot = el('div', 'draw-modal-foot'), count = el('span', 'draw-modal-sub'), btns = el('div', 'draw-modal-btns');
    const cancel = el('button', 'doc-button', 'Cancel'); cancel.type = 'button';
    const insert = el('button', 'doc-button', 'Insert'); insert.type = 'button';
    const close = () => { modal.hidePopover(); modal.remove(); canvas.focus(); };
    const update = () => { const m = C.mermaid(area.value); count.textContent = m ? `${m.nodes.length} nodes · ${m.edges.length} edges${m.groups.length ? ` · ${m.groups.length} frames` : ''}` : 'Only flowchart, sequence and ER diagrams'; insert.disabled = !m; };
    area.oninput = update;
    area.onkeydown = e => { e.stopPropagation(); if (e.key === 'Escape') { e.preventDefault(); close(); } if (e.key === 'Enter' && (e.metaKey || e.ctrlKey) && !insert.disabled) { e.preventDefault(); insert.click(); } };
    cancel.onclick = close;
    insert.onclick = () => {
      const m = C.mermaid(area.value); if (!m) return;
      const list = C.mermaidElements(m, style, kNow(), { x: 0, y: 0 }, measure), b = C.union(list), c = middle();
      close(); place(list.map(x => C.translate(x, c.x - b.x - b.w / 2, c.y - b.y - b.h / 2)));
    };
    btns.append(cancel, insert); foot.append(count, btns); modal.append(hd, area, foot);
    root.append(modal); modal.showPopover(); update(); area.focus(); area.select();
  }
  const framesOrdered = () => elements.filter(e => e.type === 'frame').sort((a, b) => Math.round(a.y / 60) - Math.round(b.y / 60) || a.x - b.x);
  function paintPresenter() {
    if (!present) { presenter.hidden = true; return; }
    presenter.replaceChildren(); presenter.hidden = false;
    const f = present.frames[present.at];
    button(presenter, 'draw-prev', 'Previous slide', () => presentStep(-1)).disabled = present.at <= 0;
    presenter.append(el('span', 'draw-presenter-label', `${present.at + 1} / ${present.frames.length} · ${f.text || 'Frame'}`));
    button(presenter, 'draw-next', 'Next slide', () => presentStep(1)).disabled = present.at >= present.frames.length - 1;
    const lb = button(presenter, 'draw-laser', 'Laser pointer', () => { tool = tool === 'laser' ? 'select' : 'laser'; canvas.dataset.tool = tool === 'laser' ? 'draw' : 'select'; paintPresenter(); });
    lb.setAttribute('aria-pressed', String(tool === 'laser'));
    button(presenter, 'draw-close', 'Exit presentation', stopPresent);
  }
  function startPresent(startId) {
    const frames = framesOrdered(); if (!frames.length) return;
    commitEditor(); select([]);
    const idx = startId ? Math.max(0, frames.findIndex(f => f.id === startId)) : 0;
    present = { frames, at: idx, prevCam: { ...cam }, prevTool: tool };
    tool = 'laser'; canvas.dataset.tool = 'draw';
    root.classList.add('draw-presenting');
    paintPresenter(); fitTo(frames[idx], .92); canvas.focus();
  }
  function presentStep(delta) {
    if (!present) return;
    const next = Math.max(0, Math.min(present.frames.length - 1, present.at + delta));
    if (next === present.at) return;
    present.at = next; paintPresenter(); fitTo(present.frames[next], .92);
  }
  function stopPresent() {
    if (!present) return;
    const prev = present; present = null;
    root.classList.remove('draw-presenting'); presenter.hidden = true;
    tool = prev.prevTool; canvas.dataset.tool = ['select', 'eraser', 'hand', 'text'].includes(tool) ? tool : 'draw';
    fly(prev.prevCam, 260); paintBar(); paintInspector(); draw(); canvas.focus();
  }

  async function switcher() {
    const result=await api.boardList(); if (!result.ok) return;
    const modal=el('dialog','draw-modal draw-switcher'), input=el('input'), list=el('div');
    modal.setAttribute('aria-label','Open drawing'); input.type='search';input.setAttribute('aria-label','Search drawings');
    modal.append(el('h3','','Open drawing'),input,list);
    let index=0;
    function highlight(next,scroll=false) {
      index=Math.max(0,Math.min(list.children.length-1,next));
      Array.from(list.children).forEach((row,i)=>row.classList.toggle('highlight',i===index));
      if(scroll) list.children[index]?.scrollIntoView({block:'nearest'});
    }
    function populate() {
      list.replaceChildren();
      for(const item of result.drawings.filter(d=>d.id!==id && d.title.toLowerCase().includes(input.value.toLowerCase()))) {
        const row=el('button','doc-button'), slot=el('span','thumbnail');
        glyph(slot, 'draw-frame');
        row.dataset.drawing=item.id;row.append(slot,el('span','drawing-title',item.title));
        if(item.preview) {
          slot.style.background=item.paper==='white'?'#fff':'var(--bg)';
          const img=el('img');img.alt='';img.onload=()=>slot.replaceChildren(img);
          if(item.preview.startsWith('epoch-asset:') || item.preview.startsWith('dot-asset:')) api.imageRead(item.preview).then(r=>{if(r.ok) img.src=r.url;}); else img.src=item.preview;
        }
        const at=list.children.length;
        row.onpointerenter=row.onfocus=()=>highlight(at);
        row.onclick=async()=>{if(await leave()) await api.switchBoard(item.id);};list.append(row);
      }
      highlight(0);
    }
    input.oninput=populate; modal.onkeydown=e=>{
      e.stopPropagation();
      if(e.key==='ArrowDown'||e.key==='ArrowUp'){e.preventDefault();highlight(index+(e.key==='ArrowDown'?1:-1),true);}
      if(e.key==='Enter'){e.preventDefault();list.children[index]?.click();}
      if(e.key==='Escape'){e.preventDefault();modal.close();}
    };
    modal.onclose=()=>{modal.remove();canvas.focus();};root.append(modal);populate();modal.showModal();input.focus();
  }
  const mini=el('canvas','draw-minimap');mini.width=180;mini.height=116;mini.setAttribute('aria-label','Drawing minimap');root.append(mini);
  let miniOn = prefs.minimap === true, mapView, draggingMap=false;

  function drawMini() {
    mini.hidden=!miniOn || !!present || !elements.length || (!page && W<640);
    if(mini.hidden) return;
    const viewport={x:cam.x-W/(2*cam.z),y:cam.y-H/(2*cam.z),w:W/cam.z,h:H/cam.z};
    const near=elements.filter(e=>Math.max(e.w,e.h)*cam.z>=3 && Math.abs(e.x-cam.x)*cam.z<W*6 && Math.abs(e.y-cam.y)*cam.z<H*6);
    if(!draggingMap){const b=C.union([viewport,...near]);mapView={x:b.x+b.w/2,y:b.y+b.h/2,z:Math.min(170/b.w,106/b.h)};}
    const c=mini.getContext('2d'),v=mapView;c.fillStyle=pal.paper;c.fillRect(0,0,180,116);
    function box(r){return [90+(r.x-v.x)*v.z,58+(r.y-v.y)*v.z,Math.max(1,r.w*v.z),Math.max(1,r.h*v.z)];}
    c.fillStyle=pal.muted;for(const e of near) if(Math.max(e.w,e.h)*v.z>=1)c.fillRect(...box(e));
    c.strokeStyle=pal.accent;c.strokeRect(...box(viewport));
  }
  function panMap(e){const r=mini.getBoundingClientRect();fly({x:mapView.x+((e.clientX-r.left)*180/r.width-90)/mapView.z,y:mapView.y+((e.clientY-r.top)*116/r.height-58)/mapView.z,z:cam.z},0);}
  mini.onpointerdown=e=>{draggingMap=true;mini.setPointerCapture(e.pointerId);panMap(e);};
  mini.onpointermove=e=>{if(draggingMap)panMap(e);};mini.onlostpointercapture=()=>{draggingMap=false;draw();};
  function openMore() {
    const frames = framesOrdered();
    rows(more, [page && ['Open drawing…',switcher], ['Minimap',()=>{miniOn=!miniOn; savePref({ minimap: miniOn }); draw();},miniOn], ['Find', openFind], ['Grid', () => { grid = !grid; viewDirty = true; draw(); }, grid], ['Hand-drawn font', () => { hand = !hand; repaper(); changed(); }, hand], ['White paper', () => { paper = paper === 'white' ? 'look' : 'white'; repaper(); changed(); }, paper === 'white'],
      '-',
      ['Insert Mermaid…', openMermaidModal],
      ['Import .excalidraw…', () => fileIn.click()],
      frames.length && ['Present frames', () => startPresent()],
      elements.length && ['Fit all', fitAll], elements.some(e => e.lock) && ['Unlock all', () => commit(elements.map(e => e.lock ? { ...e, lock: undefined } : e))], cover && ['Clear cover', () => { cover = null; changed(); }],
      ...(elements.length ? ['-', ...exporting(elements)] : [])]);
  }
  function paintBar() {
    for (const [name, b] of tools) b.setAttribute('aria-pressed', String(tool === name));
    shapes.setAttribute('aria-pressed', String(MORE.some(m => m[0] === tool)));
    glyph(lockBtn, toolLock ? 'draw-lock-on' : 'draw-lock-off');
    lockBtn.setAttribute('aria-pressed', String(toolLock));
    lockBtn.title = 'Keep tool active (Q)';
    undo.disabled = !history.canUndo; redo.disabled = !history.canRedo;
  }
  function setTool(name) {
    commitEditor(); poly = null; draft = null; tool = name;
    canvas.dataset.tool = ['select', 'eraser', 'hand', 'text'].includes(name) ? name : 'draw';
    if (MORE.some(m => m[0] === name)) { recent = [name, ...recent.filter(n => n !== name)].slice(0, 5); savePref({ recentShapes: recent }); }
    if (name !== 'select') select([]);
    paintBar(); paintInspector(); draw();
  }
  function step(forward) { commitEditor(); const state = forward ? history.redo() : history.undo(); if (!state) return; elements = state; select([...selected].filter(i => elements.some(e => e.id === i))); changed(); }
  function select(ids) { selected = C.expand(elements, new Set(ids)); paintContext(); paintInspector(); draw(); const add = root.querySelector('.draw-lib-add'); if (add) add.disabled = !selected.size; }

  // ---- styling, z-order, flip, copy/paste style ----
  const patch = (applies, change) => commit(elements.map(e => selected.has(e.id) && applies(e) ? change(e) : e));
  const sized = (e, size) => {
    const m = measFor(e.font);
    if (e.type === 'text') { const b = C.textBox(e.text, size, e.wrap ? e.w : 0, !!e.wrap, m, e); return { ...e, size, w: b.w, h: b.h }; }
    return grown({ ...e, size });
  };
  function grown(e) { if (!C.closed(e) || !e.text) return e; const need = C.labelHeight(e, measFor(e.font)); return need > e.h ? { ...e, y: e.y - (need - e.h) / 2, h: need } : e; }
  function zOrder(dir) {
    const now = chosen(); if (!now.length) return;
    if (dir === 'front') { commit([...elements.filter(x => !selected.has(x.id)), ...now]); return; }
    if (dir === 'back') { commit([...now, ...elements.filter(x => !selected.has(x.id))]); return; }
    const list = elements.slice();
    if (dir === 'up') { for (let i = list.length - 2; i >= 0; i--) if (selected.has(list[i].id) && !selected.has(list[i + 1].id)) [list[i], list[i + 1]] = [list[i + 1], list[i]]; }
    else { for (let i = 1; i < list.length; i++) if (selected.has(list[i].id) && !selected.has(list[i - 1].id)) [list[i], list[i - 1]] = [list[i - 1], list[i]]; }
    commit(list);
  }
  function flipSelected(axis) {
    const list = chosen(); if (!list.length) return;
    if (list.length === 1) { commit(elements.map(x => x.id === list[0].id ? C.flip(x, axis) : x)); return; }
    const b = C.union(list), cx = b.x + b.w / 2, cy = b.y + b.h / 2;
    commit(elements.map(x => {
      if (!selected.has(x.id)) return x;
      const f = C.flip(x, axis), ec = C.centre(f);
      return C.translate(f, axis === 'x' ? 2 * (cx - ec.x) : 0, axis === 'y' ? 2 * (cy - ec.y) : 0);
    }));
  }
  function copyStyle() {
    const s = chosen()[0]; if (!s) return;
    styleClip = { stroke: s.stroke, fill: s.fill ?? null, fillStyle: s.fill ? C.fillStyleOf(s) : null, width: s.width, dash: s.dash ?? null, rough: s.rough, round: !!s.round, op: s.op ?? 1, lh: s.lh, font: s.font ?? null, align: s.align ?? null, size: s.size ? s.size / C.K(s) : null, route: s.route ?? null, ha: s.ha ?? null, hb: s.hb ?? null };
  }
  function pasteStyle() {
    if (!styleClip || !selected.size) return;
    const st = styleClip;
    patch(() => true, e => {
      let next = { ...e, stroke: st.stroke, width: st.width, rough: st.rough, ...(st.op < 1 ? { op: st.op } : { op: undefined }) };
      if (C.closed(e) && !['frame', 'sticky', 'card'].includes(e.type)) {
        next.fill = st.fill || undefined; next.fillStyle = st.fill && st.fillStyle && st.fillStyle !== 'tint' ? st.fillStyle : undefined; next.solid = st.fill && st.fillStyle === 'solid' ? true : undefined;
        next.dash = st.dash || undefined; next.round = st.round || undefined;
      } else if (C.connector(e)) {
        next.dash = st.dash || undefined; if (st.route !== null) next.route = st.route || undefined; if (st.ha !== null) next.ha = st.ha || undefined; if (st.hb !== null) next.hb = st.hb || undefined;
      }
      if (e.type === 'text' || e.text) {
        next.lh = st.lh; next.font = st.font || undefined; next.align = st.align || undefined;
        if (st.size) next = sized(next, st.size * C.K(next));
      }
      return next;
    });
  }

  // ---- §309: Excalidraw-grade collapsible left Style Inspector ----
  // Prevent clicking inspector buttons from blurring an active text editor!
  inspector.onpointerdown = e => { if (editing && !e.target.closest('input,select')) e.preventDefault(); };
  function paintInspector() {
    const list = chosen(), show = !!editing || list.length > 0 || DRAWING_TOOLS.has(tool);
    if (!show) { inspector.hidden = true; inspKey = ''; return; }
    const s0 = list[0];
    const mode = editing ? (editing.label ? 'edit-label' : 'edit-text') : list.length ? 'sel' : 'tool:' + tool;
    const key = [mode, paper, hand, list.map(e => e.id).join(),
      editing ? [editing.stroke, editing.font, editing.align, editing.size, editing.op].join() :
      s0 ? [JSON.stringify(s0.rich), s0.lh, s0.type, s0.stroke, s0.fill, s0.fillStyle, s0.solid, s0.width, s0.dash, s0.rough, s0.round, s0.clip, s0.op, s0.font, s0.align, s0.size, s0.route, s0.ha, s0.hb, s0.g, list.length].join() :
      [style.stroke, style.fill, style.fillStyle, style.width, style.dash, style.rough, style.round, style.op, style.font, style.align, style.size, style.route, style.ha, style.hb].join()
    ].join('|');
    if (key === inspKey && !inspector.hidden) return;
    inspKey = key; inspector.replaceChildren(); inspector.hidden = false;

    const sec = (title, val) => {
      const box = el('div', 'draw-sec'), hd = el('div', 'draw-sec-hd');
      hd.append(el('span', '', title)); if (val !== undefined) hd.append(el('span', 'draw-sec-val', val));
      box.append(hd); inspector.append(box); return box;
    };
    const isSel = !editing && list.length > 0;
    const isBox = e => C.closed(e) && !['frame', 'sticky', 'card'].includes(e.type);
    const isFillable = e => isBox(e) || e.type === 'sticky' || e.type === 'frame';
    const isDashable = e => isBox(e) || C.connector(e);
    const isWord = e => e.type === 'text' || !!e.text || C.closed(e) && e.type !== 'frame';
    const boxes = isSel ? list.filter(isBox) : [];
    const stickies = isSel ? list.filter(e => e.type === 'sticky') : [];
    const frames = isSel ? list.filter(e => e.type === 'frame') : [];
    const lines = isSel ? list.filter(C.connector) : [];
    const hasText = editing ? true : isSel ? list.some(isWord) : (tool === 'text' || C.SHAPES.includes(tool) && tool !== 'frame');
    const canStroke = editing ? !editing.label : isSel ? list.some(e => !['image', 'card', 'frame'].includes(e.type)) : tool !== 'frame';
    const canFill = !editing && (isSel ? (boxes.length > 0 || stickies.length > 0 || frames.length > 0) : (C.SHAPES.includes(tool) && tool !== 'frame'));
    const canLine = !editing && (isSel ? list.some(e => !['text', 'image', 'sticky', 'frame', 'card'].includes(e.type)) : (!['text', 'frame', 'sticky'].includes(tool)));
    const canDashRough = !editing && (isSel ? (boxes.length > 0 || lines.length > 0) : (tool !== 'pen' && tool !== 'text' && tool !== 'frame' && tool !== 'sticky'));
    const canRound = !editing && (isSel ? (boxes.some(e => ['rect', 'diamond', 'triangle', 'hexagon', 'para'].includes(e.type)) || frames.length > 0) : ['rect', 'diamond', 'triangle', 'hexagon', 'para', 'frame'].includes(tool));
    const canConnect = !editing && (isSel ? lines.length > 0 : (tool === 'line' || tool === 'arrow'));

    const cur = (field, fallback) => editing ? (editing[field] ?? fallback) : isSel ? (s0?.[field] ?? fallback) : (style[field] ?? fallback);
    const applyLiveEdit = fn => { fn(editing); syncEditorStyle(); paintInspector(); draw(); };
    const swatch = (row, group, colour, pressed, action) => {
      const b = el('button', colour ? 'draw-swatch' : 'draw-swatch draw-swatch-none');
      b.type = 'button'; b.title = colour || 'None';
      b.setAttribute('aria-label', group + ': ' + b.title);
      b.setAttribute('aria-pressed', String(pressed));
      if (colour) b.style.background = pal[colour];
      b.onclick = action; row.append(b);
    };

    // 1. Stroke colour
    if (canStroke) {
      const s = sec('Stroke'), gridSw = el('div', 'draw-swatches'), curStroke = cur('stroke', 'ink');
      for (const c of C.COLOURS) {
        swatch(gridSw, 'Stroke', c, curStroke === c, () => {
          style.stroke = c;
          if (editing) applyLiveEdit(ed => { ed.stroke = c; });
          else if (isSel) patch(() => true, e => ({ ...e, stroke: c }));
          else paintInspector();
          if (!editing) canvas.focus();
        });
      }
      const hex = el('input', 'draw-hex'); hex.type = 'color'; hex.setAttribute('aria-label', 'Custom stroke colour'); hex.title = 'Custom colour';
      hex.value = /^#[0-9a-f]{6}$/i.test(col(curStroke)) ? col(curStroke) : '#1b1b1d';
      hex.oninput = () => {
        const c = hex.value.toLowerCase(); style.stroke = c;
        if (editing) applyLiveEdit(ed => { ed.stroke = c; });
        else if (isSel) patch(() => true, e => ({ ...e, stroke: c }));
        else paintInspector();
      };
      hex.onchange = () => { if (editing) editing.node.focus(); };
      gridSw.append(hex); s.append(gridSw);
    }

    // 2. Background fill colour + Fill style
    if (canFill) {
      const targetFill = isSel ? (boxes[0]?.fill ?? stickies[0]?.fill ?? null) : style.fill;
      const s = sec('Background'), gridSw = el('div', 'draw-swatches');
      const none = el('button', 'draw-swatch draw-swatch-none'); none.type = 'button'; none.title = 'Transparent'; none.setAttribute('aria-label', 'Background: none');
      none.setAttribute('aria-pressed', String(!targetFill));
      none.onclick = () => {
        style.fill = null;
        if (isSel) patch(isFillable, e => ({ ...e, fill: undefined, fillStyle: undefined, solid: undefined }));
        else paintInspector();
        canvas.focus();
      };
      gridSw.append(none);
      for (const c of C.COLOURS) {
        const b = el('button', 'draw-swatch'); b.type = 'button'; b.title = c; b.setAttribute('aria-label', 'Background: ' + c);
        b.style.background = pal[c]; b.setAttribute('aria-pressed', String(targetFill === c));
        b.onclick = () => {
          style.fill = c;
          const fs = style.fillStyle || 'hachure';
          if (isSel) patch(isFillable, e => ({ ...e, fill: c, ...(e.type === 'sticky' ? {} : fs === 'solid' ? { fillStyle: 'solid', solid: true } : fs === 'tint' ? { fillStyle: undefined, solid: undefined } : { fillStyle: fs, solid: undefined }) }));
          else paintInspector();
          canvas.focus();
        };
        gridSw.append(b);
      }
      const hex = el('input', 'draw-hex'); hex.type = 'color'; hex.setAttribute('aria-label', 'Custom background colour'); hex.title = 'Custom background';
      hex.value = targetFill && /^#[0-9a-f]{6}$/i.test(col(targetFill)) ? col(targetFill) : '#2f6fde';
      hex.oninput = () => {
        const c = hex.value.toLowerCase(); style.fill = c; const fs = style.fillStyle || 'hachure';
        if (isSel) patch(isFillable, e => ({ ...e, fill: c, ...(e.type === 'sticky' ? {} : fs === 'solid' ? { fillStyle: 'solid', solid: true } : fs === 'tint' ? { fillStyle: undefined, solid: undefined } : { fillStyle: fs, solid: undefined }) }));
        else paintInspector();
      };
      gridSw.append(hex); s.append(gridSw);

      if (!isSel || boxes.length) {
        const fsSec = sec('Fill'), row = el('div', 'draw-row');
        const curFs = isSel ? (boxes[0]?.fill ? C.fillStyleOf(boxes[0]) : null) : (style.fill ? style.fillStyle : null);
        for (const [val, icon, lbl] of [['hachure', 'draw-fill-hachure', 'Hachure'], ['cross', 'draw-fill-cross', 'Cross-hatch'], ['tint', 'draw-fill-1', 'Tint'], ['solid', 'draw-fill-2', 'Solid']]) {
          const b = button(row, icon, 'Fill: ' + lbl, () => {
            style.fillStyle = val;
            if (!style.fill) style.fill = style.stroke;
            if (isSel) patch(isBox, e => ({ ...e, fill: e.fill || e.stroke, ...(val === 'solid' ? { fillStyle: 'solid', solid: true } : val === 'tint' ? { fillStyle: undefined, solid: undefined } : { fillStyle: val, solid: undefined }) }));
            else paintInspector();
          });
          b.setAttribute('aria-pressed', String(curFs === val));
        }
        fsSec.append(row);
      }
    }

    // 3. Stroke width
    if (canLine) {
      const curW = isSel ? (list.find(e => !['text', 'image', 'sticky', 'frame', 'card'].includes(e.type))?.width ?? 2) : style.width;
      const s = sec('Stroke width'), row = el('div', 'draw-row');
      for (const [w, lbl] of [[1, 'Thin'], [2, 'Medium'], [4, 'Bold']]) {
        const b = button(row, 'draw-width-' + w, lbl, () => {
          style.width = w;
          if (isSel) patch(e => !['text', 'image', 'sticky', 'frame', 'card'].includes(e.type), e => ({ ...e, width: w }));
          else paintInspector();
        });
        b.setAttribute('aria-pressed', String(curW === w));
      }
      s.append(row);
    }

    // 4. Stroke style + Sloppiness + Edges
    if (canDashRough) {
      const set = [...boxes, ...lines];
      const curDash = isSel ? (set[0]?.dash || null) : style.dash;
      const ds = sec('Stroke style'), drow = el('div', 'draw-row');
      for (const [d, icon, lbl] of [[null, 'draw-dash-0', 'Solid'], ['dashed', 'draw-dash-1', 'Dashed'], ['dotted', 'draw-dash-2', 'Dotted']]) {
        const b = button(drow, icon, 'Line: ' + lbl, () => {
          style.dash = d;
          if (isSel) patch(isDashable, e => ({ ...e, dash: d || undefined }));
          else paintInspector();
        });
        b.setAttribute('aria-pressed', String(curDash === d));
      }
      ds.append(drow);

      const curRough = isSel ? (set[0]?.rough ?? 1) : style.rough;
      const rs = sec('Sloppiness'), rrow = el('div', 'draw-row');
      for (const [rv, lbl] of [[0, 'Clean'], [1, 'Soft'], [2, 'Sketchy']]) {
        const b = button(rrow, 'draw-rough-' + rv, 'Roughness: ' + lbl, () => {
          style.rough = rv;
          if (isSel) patch(isDashable, e => ({ ...e, rough: rv }));
          else paintInspector();
        });
        b.setAttribute('aria-pressed', String(curRough === rv));
      }
      rs.append(rrow);
    }

    if (canRound) {
      const curRound = isSel ? !!(boxes[0]?.round || frames[0]?.round) : !!style.round;
      const es = sec('Edges'), erow = el('div', 'draw-row');
      for (const [rv, icon, lbl] of [[false, 'draw-round-0', 'Sharp'], [true, 'draw-round-1', 'Round']]) {
        const b = button(erow, icon, 'Edges: ' + lbl, () => {
          style.round = rv;
          if (isSel) patch(e => isBox(e) || e.type === 'frame', e => ({ ...e, round: rv || undefined }));
          else paintInspector();
        });
        b.setAttribute('aria-pressed', String(curRound === rv));
      }
      es.append(erow);
    }
    if (isSel && frames.length) {
      const frSec = sec('Frame'), frRow = el('div', 'draw-row');
      const clipOn = !!frames[0].clip;
      const cb = button(frRow, 'draw-clip', 'Clip contents', () => patch(e => e.type === 'frame', e => ({ ...e, clip: !clipOn || undefined })));
      cb.setAttribute('aria-pressed', String(clipOn));
      button(frRow, 'draw-present', 'Present from frame', () => startPresent(frames[0].id));
      frSec.append(frRow);
    }

    // 5. Connector routing & arrowheads
    if (canConnect) {
      const curRoute = isSel ? (lines[0]?.route || null) : style.route;
      const cs = sec('Connector'), crow = el('div', 'draw-row');
      for (const [rv, icon, lbl] of [[null, 'draw-route-0', 'Straight'], ['elbow', 'draw-route-1', 'Elbow'], ['curve', 'draw-route-2', 'Curve']]) {
        const b = button(crow, icon, 'Path: ' + lbl, () => {
          style.route = rv;
          if (isSel) patch(C.connector, e => ({ ...e, route: rv || undefined }));
          else paintInspector();
        });
        b.setAttribute('aria-pressed', String(curRoute === rv));
      }
      cs.append(crow);
      if (isSel) {
        const hrow = el('div', 'draw-row');
        for (const [end, lbl] of [['ha', 'Start'], ['hb', 'End']]) {
          const curH = C.heads(lines[0])[end];
          const b = button(hrow, 'draw-head-' + curH.replaceAll('_','-'), lbl + ': ' + curH, () => {
            popup(b, 'draw-shapes', menu => { for (const head of C.HEADS) button(menu, 'draw-head-'+head.replaceAll('_','-'), head.replaceAll('_',' '), () => {menu.hidePopover(); patch(C.connector,e=>({...e,[end]:head}));}); });
          });
          b.dataset.end = end;
        }
        button(hrow,'draw-head-arrow','Swap ends',()=>patch(C.connector,e=>({...e,ha:C.heads(e).hb,hb:C.heads(e).ha})));
        cs.append(hrow);
      }
    }

    // 6. Typography: Font family, Size, Text alignment
    if (hasText) {
      const words = isSel ? list.filter(isWord) : [];
      const activeBlocks=editing ? editing.blocks : words.flatMap(e=>e.rich || C.plainBlocks(e.text || ''));
      const selection=editing && editorSelection(editing);
      const blocks=selection ? activeBlocks.slice(selection[0][0],selection[1][0]+1) : activeBlocks;
      let runs=blocks.flatMap((b,i)=>selection ? sliceRuns(b,i===0?selection[0][1]:0,i===blocks.length-1?selection[1][1]:Infinity) : b.runs);
      if(editing && !runs.length)runs=[atMarks(editing,...selection[0])];
      const toggle=(row,label,icon,letter,active,fn)=>{
        const b=button(row,icon,label,fn);b.classList.add('draw-chip');if(letter)b.textContent=letter;
        b.setAttribute('aria-pressed',String(!!active));b.onmousedown=e=>e.preventDefault();
      };
      if ((editing || words.some(e=>e.text)) && editing?.target?.type!=='frame') {
        const field=el('select','draw-field');field.setAttribute('aria-label','Text style');
        const mixed=!blocks.every(b=>b.style===blocks[0]?.style);
        if(mixed){const label=new Option('Mixed','');label.disabled=true;field.add(label);}
        for(const name of ['title','heading','subheading','body','caption'])field.add(new Option(name[0].toUpperCase()+name.slice(1),name));
        field.value=mixed?'':blocks[0]?.style||'body';
        field.onchange=()=>richAction('style',field.value==='body'?undefined:field.value);sec('Text style').append(field);
        const row=el('div','draw-row');sec('Format').append(row);
        for(const [key,label,letter] of [['b','Bold','B'],['i','Italic','I'],['u','Underline','U'],['strike','Strikethrough','S'],['hl','Highlight','']])
          toggle(row,label,key==='hl'?'draw-mark-hl':null,letter,runs.length&&runs.every(r=>r[key]),()=>richAction(key));
        toggle(row,'Link','draw-link',null,runs.length&&runs.every(r=>r.link),ev=>{ev.preventDefault();editTextLink(runs);});
        if(runs.some(r=>r.hl)){
          const sw=el('div','draw-swatches');sec('Highlight').append(sw);
          for(const colour of ['yellow','green','blue','pink','purple',null]){
            swatch(sw,'Highlight',colour,runs.every(r=>(r.hl || null)===colour),()=>richAction('hl',colour));
          }
        }
        const lists=el('div','draw-row');sec('List').append(lists);
        for(const [name,label] of [['bullet','Bullets'],['number','Numbers'],['check','Tick boxes']])
          toggle(lists,label,'draw-list-'+name,null,blocks.every(b=>b.list===name),()=>richAction('list',name));
        if(blocks.length && blocks.every(b=>b.list))for(const [label,step] of [['Outdent',-1],['Indent',1]]){
          const btn=button(lists,'draw-'+label.toLowerCase(),label,()=>richAction('indent',step));
          btn.onmousedown=e=>e.preventDefault();btn.disabled=blocks.every(b=>step<0?!b.indent:b.indent===4);
        }
      }
      const curFont = editing ? (runs[0]?.font || editing.font || (hand ? 'hand' : 'sans')) : isSel ? (words[0]?.font || (hand ? 'hand' : 'sans')) : (style.font || (hand ? 'hand' : 'sans'));
      const fs = sec('Font'), frow = el('div', 'draw-row');
      for (const [fn, lbl] of [['hand', 'Hand'], ['sans', 'Sans'], ['mono', 'Mono'], ['serif', 'Serif'], ['dots','Dots'], ['round','Rounded']]) {
        const b = el('button', 'draw-chip', lbl); b.type = 'button'; b.dataset.font = fn; b.style.fontFamily=fontStack(fn); b.setAttribute('aria-label', 'Font: ' + lbl);
        b.setAttribute('aria-pressed', String(curFont === fn));
        b.onclick = () => {
          style.font = fn;
          if (editing) richAction('font',fn);
          else if (isSel) patch(isWord, e => {
            const n = { ...e, font: fn };
            if (e.rich) {
              const blocks = e.rich.map(block => ({ ...block, runs: block.runs.map(({ font, ...run }) => run) }));
              n.rich = C.normalizeRich(blocks, e.text);
            }
            return n.text ? sized(n, n.size) : n;
          });
          else paintInspector();
          if (!editing) canvas.focus();
        };
        frow.append(b);
      }
      fs.append(frow);

      const sizedWord = words.find(e => e.size);
      const curSz = editing ? editing.size / (editing.target ? C.K(editing.target) : kNow()) : isSel ? (sizedWord ? sizedWord.size / C.K(sizedWord) : style.size) : style.size;
      const szSec = sec('Font size'), szRow = el('div', 'draw-row');
      const field=el('input','draw-size');field.type='number';field.min='1';field.max='999';field.setAttribute('aria-label','Font size');
      const current=Math.round(curSz*(editing ? (runs[0]?.scale || 1)*C.TEXT_STYLES[blocks[0]?.style || 'body'].scale : 1));
      field.value=current;
      const changeSize=sz=>{
        if(!Number.isFinite(sz))return;
        sz=Math.min(999,Math.max(1,Math.round(sz)));
        if(editing){const saved=editorSelection(editing);editing.node.focus();restoreSelection(editing,saved);richAction('scale',block=>Math.min(8,Math.max(.25,sz/(curSz*C.TEXT_STYLES[block.style||'body'].scale))));}
        else {style.size=sz;if(isSel)patch(e=>isWord(e)&&!!e.text,e=>sized(e,sz*C.K(e)));else paintInspector();}
      };
      field.onchange=()=>changeSize(field.valueAsNumber);
      const steps=[8,9,10,11,12,13,14,16,18,20,22,24,28,32,36,40,48,56,64,72,96,128,160,200,256];
      for(const up of [false,true]){
        const b=el('button','draw-step',up?'+':'−');b.type='button';b.setAttribute('aria-label',up?'Larger':'Smaller');
        b.onclick=()=>changeSize(up?(steps.find(v=>v>current)||current*1.25):(current>256?Math.max(256,current/1.25):steps.findLast(v=>v<current)||current-1));
        szRow.append(b);if(!up)szRow.append(field);
      }
      szSec.append(szRow);
      const spacing=el('div','draw-row');sec('Line spacing').append(spacing);
      for(const v of C.LINE_SPACINGS)toggle(spacing,'Line spacing '+v,null,String(v),v===(editing?.lh||words[0]?.lh||1.25),()=>{
        const lh=v===1.25?undefined:v;
        if(editing){editing.lh=lh;renderBlocks(editing,selection);inspKey='';paintInspector();}
        else patch(e=>!!e.text,e=>sized({...e,lh},e.size));
      });

      const curAlign = editing ? (editing.align || (editing.label ? 'center' : 'left')) : isSel ? (words[0]?.align || (words[0]?.type === 'text' ? 'left' : 'center')) : (style.align || (tool === 'text' ? 'left' : 'center'));
      const alSec = sec('Text align'), alRow = el('div', 'draw-row');
      for (const [al, icon, lbl] of [['left', 'draw-ta-left', 'Left'], ['center', 'draw-ta-center', 'Center'], ['right', 'draw-ta-right', 'Right']]) {
        const b = button(alRow, icon, 'Align text: ' + lbl, () => {
          style.align = al;
          if (editing) applyLiveEdit(ed => { ed.align = al; });
          else if (isSel) patch(isWord, e => ({ ...e, align: al }));
          else paintInspector();
        });
        b.setAttribute('aria-pressed', String(curAlign === al));
      }
      alSec.append(alRow);
    }

    // 7. Opacity slider
    {
      const curOp = Math.round((cur('op', 1) ?? 1) * 100);
      const os = sec('Opacity', curOp + '%'), slider = el('input', 'draw-slider');
      slider.type = 'range'; slider.min = '10'; slider.max = '100'; slider.step = '5'; slider.value = String(curOp);
      slider.setAttribute('aria-label', 'Opacity');
      slider.oninput = () => {
        const v = Number(slider.value) / 100; style.op = v;
        os.querySelector('.draw-sec-val').textContent = slider.value + '%';
        if (editing) { editing.op = v; syncEditorStyle(); draw(); }
        else if (isSel) commit(elements.map(e => selected.has(e.id) ? { ...e, op: v < 1 ? v : undefined } : e), 'opacity');
      };
      slider.onchange = () => { if (editing) editing.node.focus(); else canvas.focus(); };
      slider.onkeydown = e => { if (e.key === 'Escape') { e.preventDefault(); (editing ? editing.node : canvas).focus(); } };
      os.append(slider);
    }

    // 8. Align (multi-select), Layers & Actions (when selected)
    if (isSel) {
      if (list.length > 1) {
        const alSec = sec('Align'), alRow = el('div', 'draw-row');
        for (const [mode, lbl] of [['left', 'Align left'], ['centre', 'Align centre'], ['right', 'Align right'], ['across', 'Space across'], ['top', 'Align top'], ['middle', 'Align middle'], ['bottom', 'Align bottom'], ['down', 'Space down']]) {
          button(alRow, 'draw-al-' + mode, lbl, () => {
            const by = C.align(chosen().filter(x => !C.connector(x) || !x.a && !x.b), mode);
            commit(elements.map(x => by.has(x.id) ? C.translate(x, ...by.get(x.id)) : x));
          });
        }
        alSec.append(alRow);
      }
      const ls = sec('Layers'), lrow = el('div', 'draw-row');
      button(lrow, 'draw-layer-back', 'Send to back', () => zOrder('back'));
      button(lrow, 'draw-layer-down', 'Send backward', () => zOrder('down'));
      button(lrow, 'draw-layer-up', 'Bring forward', () => zOrder('up'));
      button(lrow, 'draw-layer-front', 'Bring to front', () => zOrder('front'));
      ls.append(lrow);

      const as = sec('Actions'), arow = el('div', 'draw-row');
      button(arow, 'draw-dup', 'Duplicate', duplicate);
      button(arow, 'draw-flip-h', 'Flip horizontal', () => flipSelected('x'));
      button(arow, 'draw-flip-v', 'Flip vertical', () => flipSelected('y'));
      button(arow, 'draw-copy-style', 'Copy style', copyStyle);
      if (list.length > 1 || list.some(x => x.g)) {
        const grouped = list.some(x => x.g);
        const gb = button(arow, 'draw-group', grouped ? 'Ungroup' : 'Group', () => {
          if (grouped) patch(() => true, x => ({ ...x, g: undefined }));
          else { const g = C.id(); patch(() => true, x => ({ ...x, g })); }
        });
        gb.setAttribute('aria-pressed', String(grouped));
      }
      button(arow, 'draw-trash', 'Delete', remove);
      as.append(arow);
    }
  }

  // ---- compact floating selection bar (quick actions + Align + Selection menu) ----
  function paintContext() {
    const list = chosen();
    const key = list.map(e => e.id).join() + '|' + (list[0] ? [list[0].g, list[0].type, list.length].join() : '');
    if (key === contextKey) return; contextKey = key; context.replaceChildren();
    if (!list.length) { context.hidden = true; return; }
    if (list.length > 1) button(context, 'draw-align', 'Align', e => { e.preventDefault(); popup(e.currentTarget, 'draw-shapes draw-four', menu => { for (const [mode, text] of [['left', 'Align left'], ['centre', 'Align centre'], ['right', 'Align right'], ['top', 'Align top'], ['middle', 'Align middle'], ['bottom', 'Align bottom'], ['across', 'Space across'], ['down', 'Space down']]) button(menu, 'draw-al-' + mode, text, () => { menu.hidePopover(); const by = C.align(chosen().filter(x => !C.connector(x) || !x.a && !x.b), mode); commit(elements.map(x => by.has(x.id) ? C.translate(x, ...by.get(x.id)) : x)); }).setAttribute('role', 'menuitem'); }); }).setAttribute('aria-haspopup', 'menu');
    button(context, 'draw-dup', 'Duplicate', duplicate);
    button(context, 'draw-copy-style', 'Copy style', copyStyle);
    button(context, 'draw-trash', 'Delete', remove);
    button(context, 'draw-more', 'Selection', e => { e.preventDefault(); openSelectionMenu(e.currentTarget); }).setAttribute('aria-haspopup', 'menu');
    context.hidden = false;
  }
  function editTextLink(runs=[]) {
    const b=editing;
    let range=b && editorSelection(b);
    let link=runs[0]?.link || '';
    const rect=getSelection().rangeCount && getSelection().getRangeAt(0).getBoundingClientRect();
    if(b){
      const [[i,a],[j,z]]=range;
      link=atMarks(b,i,a).link || '';
      if(i===j && a===z){
        let start=0;
        for(const run of b.blocks[i].runs){
          const end=start+run.text.length;
          if(run.link && start<=a && a<=end){range=[[i,start],[i,end]];link=run.link;break;}
          start=end;
        }
      }else link=sliceRuns(b.blocks[i],a,i===j?z:Infinity)[0]?.link || '';
    }
    const anchor=b && rect ? {x:rect.left,y:rect.bottom}:inspector.querySelector('[aria-label="Link"]');
    const restore=()=>{if(b && editing===b){b.node.focus();restoreSelection(b,range);}};
    linkMenu(anchor,link,value=>{restore();richAction('link',value);},restore);
  }
  function editLink(target) {
    const box = screenBox(C.bounds(target)), origin = canvas.getBoundingClientRect();
    linkMenu({x:origin.left+box.x+box.w,y:origin.top+box.y},target.link,value=>{
      commit(elements.map(e=>e.id===target.id?{...e,link:value || undefined}:e));canvas.focus();
    });
  }
  function linkMenu(anchor,link,apply,cancel) {
    const input = document.createElement('input');
    input.value = link || '';
    input.setAttribute('aria-label', 'Link');
    const menu = popup(anchor, 'notes-menu draw-link-editor', node => {
      node.append(input);
      if (link) { const remove = el('button', 'doc-button', 'Remove link'); remove.onclick = () => save(''); node.append(remove); }
    });
    function save(value) {
      if (value && !C.validLink(value)) { input.setCustomValidity('Invalid link'); input.reportValidity(); return; }
      saved=true; menu.hidePopover(); apply(value);
    }
    let saved=false;
    menu.addEventListener('toggle',e=>{if(e.newState==='closed'&&!saved)cancel?.();});
    input.oninput = () => input.setCustomValidity('');
    input.onkeydown = e => { if (e.key === 'Enter') { e.preventDefault(); save(input.value.trim()); } };
    input.focus(); input.select();
  }
  function follow(link) {
    link = link.replace(/^dot:\/\//, 'epoch://');
    if (!link.startsWith('epoch://draw/' + id + '#')) { api.cardOpen?.(link); return; }
    const target = elements.find(e => e.id === link.split('#')[1]);
    if (target) goTo(target); else status.textContent = 'Element not found';
  }
  function linkBox(e) {
    const b = screenBox(C.bounds(e));
    return { x: b.x + b.w, y: b.y - 20 };
  }
  function glyphAt(event) {
    return elements.findLast(e => {
      if (!e.link) return false;
      const b = linkBox(e);
      return event.offsetX >= b.x && event.offsetX <= b.x + 20 && event.offsetY >= b.y && event.offsetY <= b.y + 20;
    });
  }
  function aiRows() {
    if (!page || first.private || !elements.length || document.documentElement.dataset.epochAi === 'off') return [];
    return [['Clean up sketch','clean'],['Expand','expand'],['Critique','critique'],['Write as HTML','html']].map(([label,action]) => [label,async () => {
      const ids=[...selected];
      if (await flush()) { const r=await api.aiAction(action,ids); if(!r?.ok) status.textContent=r?.message || 'Action unavailable'; }
    }]);
  }
  async function copyMermaid() {
    if (await flush()) await api.export(id,'mermaid',{copy:true,data:C.toMermaid(selected.size ? chosen() : elements)});
  }
  function openSelectionMenu(anchor) {
    const now = chosen(), one = now.length === 1 ? now[0] : null, grouped = now.some(x => x.g);
    rows(anchor, [
      one && [one.link ? 'Edit link…' : 'Add link…', () => editLink(one)],
      one && ['Copy link to element', () => api.copy('epoch://draw/' + id + '#' + one.id)],
      one && (one.type === 'text' || C.closed(one) || C.connector(one)) && ['Edit text', () => one.type === 'text' ? openText(one, one) : openLabel(one)],
      one && C.closed(one) && ['Dive in', () => dive(one)],
      one && one.type === 'frame' && ['Present from frame', () => startPresent(one.id)],
      !main && ['Use as cover', () => { cover = C.union(now); changed(); }],
      document.documentElement.dataset.epochAi !== 'off' && !first.private && api.sketchDashboard && C.sketchLayout(now).length && ['Make dashboard', () => makeDashboard(now)],
      '-',
      ...aiRows(),
      ['Copy as Mermaid', copyMermaid],
      now.filter(C.tidyable).length >= 2 && ['Tidy up', () => commit(C.tidy(elements, selected))],
      ['Duplicate', duplicate],
      ['Copy style', copyStyle],
      styleClip && ['Paste style', pasteStyle],
      ['Flip horizontal', () => flipSelected('x')],
      ['Flip vertical', () => flipSelected('y')],
      '-',
      now.length > 1 && !grouped && ['Group', () => { const g = C.id(); patch(() => true, x => ({ ...x, g })); }],
      grouped && ['Ungroup', () => patch(() => true, x => ({ ...x, g: undefined }))],
      ['Bring forward', () => zOrder('up')],
      ['Send backward', () => zOrder('down')],
      ['Bring to front', () => zOrder('front')],
      ['Send to back', () => zOrder('back')],
      ['Lock', () => { patch(() => true, x => ({ ...x, lock: true })); select([]); }],
      '-',
      ...exporting(now),
      '-',
      ['Delete', remove]
    ]);
  }
  function placeContext() {
    const list = chosen(); if (!list.length || drag || editing || anim) { context.dataset.away = 'true'; return; }
    const s = screenBox(C.union(list)), w = context.offsetWidth, h = context.offsetHeight, above = s.y - h - 22;
    context.dataset.away = String(s.x > W || s.y > H || s.x + s.w < 0 || s.y + s.h < 0);
    context.style.left = Math.max(8, Math.min(W - w - 8, s.x + s.w / 2 - w / 2)) + 'px'; context.style.top = Math.max(8, Math.min(H - h - 64, above >= 8 ? above : s.y + s.h + (turnAt() ? 54 : 22))) + 'px';
  }

  // ---- right-click canvas context menu (§309) ----
  canvas.oncontextmenu = e => {
    e.preventDefault(); if (present) return; sizeNow(); commitEditor();
    const p = world(e), under = C.pick(elements, p.x, p.y, 6 / cam.z);
    if (under && !selected.has(under.id)) select([under.id]);
    const at = { x: e.clientX, y: e.clientY };
    if (chosen().length) { openSelectionMenu(at); return; }
    rows(at, [
      memClip && ['Paste', () => pasteElements(memClip, p)],
      elements.length && ['Select all', () => { tool = 'select'; canvas.dataset.tool = 'select'; select(elements.filter(x => !x.lock).map(x => x.id)); paintBar(); }],
      elements.length && ['Fit all', fitAll],
      ['Reset zoom', () => zoomAt(undefined, undefined, 1 / cam.z, true)],
      '-',
      ...aiRows(),
      ['Copy as Mermaid', copyMermaid],
      ['Insert Mermaid…', openMermaidModal],
      framesOrdered().length && ['Present frames', () => startPresent()],
      '-',
      ['Grid', () => { grid = !grid; viewDirty = true; draw(); }, grid],
      ['Hand-drawn font', () => { hand = !hand; repaper(); changed(); }, hand],
      ['White paper', () => { paper = paper === 'white' ? 'look' : 'white'; repaper(); changed(); }, paper === 'white'],
      elements.some(x => x.lock) && ['Unlock all', () => commit(elements.map(x => x.lock ? { ...x, lock: undefined } : x))]
    ]);
  };

  // ---- pointer ----
  const world = e => ({ x: wx(e.offsetX), y: wy(e.offsetY) });
  const stepNow = () => grid ? C.gridLevel(cam.z).step : 0;
  const snapped = p => { const s = stepNow(); return s ? { x: C.snap(p.x, s), y: C.snap(p.y, s) } : p; };
  const kNow = () => { const k = +(1 / cam.z).toPrecision(3); return Math.abs(k - 1) < .02 ? 1 : k; };
  const fresh = (type, k = kNow()) => {
    const fillable = C.closed({ type }) && !['frame', 'sticky', 'card'].includes(type);
    const roundable = ['rect', 'diamond', 'triangle', 'hexagon', 'para'].includes(type);
    const fs = style.fillStyle || 'hachure';
    return {
      id: C.id(), type,
      stroke: type === 'frame' ? 'muted' : type === 'sticky' && ['ink', 'muted'].includes(style.stroke) ? 'accent' : style.stroke,
      width: style.width, rough: type === 'frame' ? 0 : style.rough, seed: rand31(),
      ...(k !== 1 ? { k } : {}),
      ...(style.op < 1 ? { op: style.op } : {}),
      ...(style.round && roundable ? { round: true } : {}),
      ...(style.font ? { font: style.font } : {}),
      ...(style.align ? { align: style.align } : {}),
      ...(style.dash && (fillable || C.connector({ type })) ? { dash: style.dash } : {}),
      ...(style.route && C.connector({ type }) ? { route: style.route } : {}),
      ...(style.fill && fillable ? { fill: style.fill, ...(fs === 'solid' ? { fillStyle: 'solid', solid: true } : fs === 'tint' ? {} : { fillStyle: fs }) } : {}),
      ...(style.fill && type === 'sticky' ? { fill: style.fill } : {})
    };
  };
  const rect = (a, b) => ({ x: Math.min(a.x, b.x), y: Math.min(a.y, b.y), w: Math.abs(b.x - a.x), h: Math.abs(b.y - a.y) });
  const near = (e, x, y, r = 8) => Math.abs(e.offsetX - x) <= r && Math.abs(e.offsetY - y) <= r;
  const bindable = (p, e) => e?.metaKey || e?.ctrlKey ? null : C.attachAt(elements, p.x, p.y, Math.max(W, H) * 1.2 / cam.z, 12 / cam.z);
  const onLabel = (shape, p) => { const b = C.labelBox(shape, measFor(shape.font)); if (!b) return false; const q = C.turn(shape, p.x, p.y, -1); return q.x >= b.x && q.y >= b.y && q.x <= b.x + b.w && q.y <= b.y + b.h; };
  const handleAt = e => handlesScreen().findIndex(([x, y]) => near(e, x, y));
  function shaped(d, to, square) {
    let w = Math.abs(to.x - d.from.x), h = Math.abs(to.y - d.from.y); if (square) w = h = Math.max(w, h);
    return { ...d.base, x: to.x < d.from.x ? d.from.x - w : d.from.x, y: to.y < d.from.y ? d.from.y - h : d.from.y, w, h };
  }
  const pin = (shape, p) => shape && shape.type !== 'text' ? C.anchorAt(shape, p.x, p.y, Math.min(14, Math.min(shape.w, shape.h) * cam.z * .2) / cam.z) || undefined : undefined;
  function linkedPoly(base, a, b, pts, pa, pb) { const e = { ...base, a: a?.id, b: b?.id, pa: a ? pa : undefined, pb: b ? pb : undefined, ...C.fromPoints(pts) }; return C.rebind([...elements.filter(x => x.id !== e.id), e]).find(x => x.id === e.id); }
  function linked(base, a, b, from, to, pa, pb) { return linkedPoly(base, a, b, [from.x, from.y, to.x, to.y], pa, pb); }
  const startOf = (a, x, y) => a && C.closed(a) && C.inside(a, x, y) ? null : a;
  function finishPoly(b, pb) {
    if (!poly) return;
    const p = poly; poly = null; draft = null; aim = null; aimPin = null;
    if (p.pts.length >= 4) {
      const a = startOf(p.a, p.pts[2], p.pts[3]), made = linkedPoly(p.base, a, b, p.pts, a ? p.pa : undefined, pb);
      if (made && Math.hypot(made.w, made.h) * cam.z >= 4) { commit([...elements, made]); maybeReturnToSelect(); select([made.id]); }
    }
    paintBar(); paintInspector(); draw();
  }
  const markErase = p => {
    eraseTrail.push({ x: p.x, y: p.y, t: performance.now() });
    for (const e of elements) if (!e.lock && !erasing.has(e.id) && C.hit(e, p.x, p.y, 8 / cam.z,elements)) erasing.add(e.id);
    draw();
  };
  const mates = moving => elements.filter(e => !moving.has(e.id) && !C.connector(e) && e.type !== 'pen' && e.x + e.w >= wx(0) && e.x <= wx(W) && e.y + e.h >= wy(0) && e.y <= wy(H) && Math.max(e.w, e.h) * cam.z > 8).slice(0, 300);

  function textMarkerAt(p) {
    for (let i = elements.length - 1; i >= 0; i--) {
      const hit = elements[i], inside = C.hit(hit, p.x, p.y, 0, elements);
      if (hit.rich && (inside || C.connector(hit))) {
        const k = C.K(hit), q = C.turn(hit, p.x, p.y, -1), markers = [];
        C.paint(hit, measFor(hit.font), 48, elements, markers);
        const x = (q.x - hit.x) / k, y = (q.y - hit.y) / k;
        const marker = markers.find(m => x >= m.x && x <= m.x + (m.w ?? m.size) && y >= m.y && y <= m.y + (m.h ?? m.size));
        if (marker) return { ...marker, hit };
      }
      if (inside && !hit.lock) return;
    }
  }
  canvas.onpointerdown = e => {
    if (e.button === 0 || e.button === 1) e.preventDefault(); // §309: stop mousedown focus theft from blurring freshly opened text editors
    hover = null; canvas.style.cursor = '';
    sizeNow(); commitEditor(); anim = glide = null;
    const p = world(e);
    const marker = tool === 'select' && !present && e.button === 0 && textMarkerAt(p);
    if (marker && !marker.link && !marker.hit.lock) {
      commit(elements.map(v => v === marker.hit ? { ...v, rich: v.rich.map((b, i) => i === marker.index ? { ...b, done: !b.done } : b) } : v));
      return;
    }
    if (marker?.link && (epoch.hasCommandMod(e) || marker.hit.lock)) { follow(marker.link); return; }
    const linked = e.button === 0 && (glyphAt(e) || epoch.hasCommandMod(e) && C.pick(elements, p.x, p.y, 6 / cam.z));
    if (linked?.link) { follow(linked.link); return; }
    if (e.button === 1 || e.button === 0 && (space || tool === 'hand')) {
      canvas.focus(); try { canvas.setPointerCapture(e.pointerId); } catch {}
      canvas.dataset.pan = 'grabbing';
      drag = { kind: 'pan', sx: e.clientX, sy: e.clientY, cam, at: performance.now(), vx: 0, vy: 0, lx: e.clientX, ly: e.clientY };
      return;
    }
    if (e.button !== 0) return;
    if (present) {
      if (tool === 'laser') { canvas.focus(); try { canvas.setPointerCapture(e.pointerId); } catch {} if (laserPts.length) laserPts[laserPts.length - 1].cut = true; laserPts.push({ x: p.x, y: p.y, t: performance.now() }); drag = { kind: 'laser' }; draw(); }
      return;
    }
    if (poly && (tool === 'line' || tool === 'arrow')) {
      canvas.focus();
      const b = bindable(p, e), targetB = b && b !== poly.a ? b : null, pb = pin(targetB, p);
      const end = targetB ? C.centre(targetB) : snapped(p), n = poly.pts.length;
      const sameLast = Math.hypot(sx(end.x) - sx(poly.pts[n - 2]), sy(end.y) - sy(poly.pts[n - 1])) < 10;
      if (e.detail >= 2 || sameLast) { finishPoly(targetB, pb); return; }
      poly.pts.push(end.x, end.y);
      if (targetB || poly.pts.length >= 200) { finishPoly(targetB, pb); return; }
      const a = startOf(poly.a, poly.pts[2], poly.pts[3]);
      draft = linkedPoly(poly.base, a, null, poly.pts, a ? poly.pa : undefined, undefined);
      draw(); return;
    }
    if (tool === 'text') {
      // §309/§328: click a text box, a connector, a sticky note, a frame's name or a shape's own label to edit it;
      // anywhere else, inside shapes too, click or drag for a new auto-width or wrapping text box
      const under = C.pick(elements, p.x, p.y, 6 / cam.z) || C.shapeAt(elements, p.x, p.y, Math.max(W, H) * 1.2 / cam.z);
      if (under && under.type === 'text') { select([under.id]); openText(under, under); return; }
      if (under && (C.connector(under) || ['sticky', 'frame'].includes(under.type) || C.closed(under) && under.type !== 'card' && onLabel(under, p))) { select([under.id]); openLabel(under); return; }
      select([]);
      try { canvas.setPointerCapture(e.pointerId); } catch {}
      drag = { kind: 'textbox', from: snapped(p), sx: e.offsetX, sy: e.offsetY, box: null };
      return;
    }
    canvas.focus(); try { canvas.setPointerCapture(e.pointerId); } catch {}
    if (tool === 'select') {
      const one = single(), link = connectable();
      const verts = one && C.connector(one) ? connectorPts(one) : [], vIdx = verts.findIndex(([x, y]) => near(e, x, y, 9));
      const mIdx = one && C.connector(one) && vIdx < 0 ? connectorMids(one).findIndex(([x, y]) => near(e, x, y, 9)) : -1;
      const onConn = vIdx >= 0 || mIdx >= 0;
      const dot = !onConn && link ? dots(link).findIndex(([x, y]) => near(e, x, y, 9)) : -1, handle = !onConn && dot < 0 ? handleAt(e) : -1;
      const turnHandle = !onConn && dot < 0 && handle < 0 && turnAt(), turning = turnHandle && near(e, turnHandle[0], turnHandle[1], 9);
      const under = !onConn && dot < 0 && handle < 0 && !turning && (marker?.hit || C.pick(elements, p.x, p.y, 6 / cam.z));
      if (turning) {
        const list = chosen(), c = list.length === 1 ? C.centre(list[0]) : (() => { const u = C.union(list); return { x: u.x + u.w / 2, y: u.y + u.h / 2 }; })();
        drag = { kind: 'turn', list, one: list.length === 1 ? list[0] : null, c, from: Math.atan2(p.y - c.y, p.x - c.x), start: list.length === 1 ? (list[0].r || 0) : 0, angle: list.length === 1 ? (list[0].r || 0) : 0, base: elements };
      } else if (vIdx >= 0) {
        if (vIdx === 0 || vIdx === verts.length - 1) drag = { kind: 'end', which: vIdx === 0 ? 0 : 1, base: elements, target: one };
        else drag = { kind: 'bend', idx: vIdx, base: elements, target: one };
      } else if (mIdx >= 0 && one.points.length + 2 <= 200) {
        const abs = C.absolute(one), q = snapped(p);
        abs.splice((mIdx + 1) * 2, 0, q.x, q.y);
        const autoCurve = !one.route && one.points.length === 4 && !e.shiftKey;
        const target = { ...one, ...(autoCurve ? { route: 'curve' } : {}), ...C.fromPoints(abs) };
        drag = { kind: 'bend', idx: mIdx + 1, base: elements, target, from: p };
      } else if (dot >= 0) drag = { kind: 'link', base: { ...fresh('arrow', C.K(link)), route: 'elbow' }, a: link, from: C.centre(link), quick: true };
      else if (handle >= 0) {
        const list = chosen(), o = handle < 4 ? (handle + 2) % 4 : 4 + (handle - 2) % 4;
        if (one) {
          const anchors = singleLocalAnchors(one);
          drag = { kind: 'resize', single: one, anchor: { x: anchors[o][0], y: anchors[o][1] }, axis: handle < 4 ? '' : handle % 2 ? 'x' : 'y', even: one.type === 'text' && handle < 4, base: elements };
        } else {
          const box = C.union(list), hs = [...corners(box), [box.x + box.w / 2, box.y], [box.x + box.w, box.y + box.h / 2], [box.x + box.w / 2, box.y + box.h], [box.x, box.y + box.h / 2]];
          drag = { kind: 'resize', box, anchor: { x: hs[o][0], y: hs[o][1] }, axis: handle < 4 ? '' : handle % 2 ? 'x' : 'y', even: turnedMulti(), base: elements };
        }
      } else if (under) {
        if (e.shiftKey) selected.has(under.id) ? select([...selected].filter(i => i !== under.id)) : select([...selected, under.id]);
        else if (!selected.has(under.id)) select([under.id]);
        drag = { kind: 'move', link: marker?.link, from: p, base: elements, set: C.carried(elements, selected), clone: e.altKey };
      } else { if (!e.shiftKey) select([]); drag = { kind: 'marquee', from: p, keep: new Set(selected) }; }
      draw(); return;
    }
    select([]);
    if (tool === 'eraser') { erasing.clear(); eraseTrail = []; drag = { kind: 'erase', base: elements }; markErase(p); return; }
    if (tool === 'laser') { if (laserPts.length) laserPts[laserPts.length - 1].cut = true; laserPts.push({ x: p.x, y: p.y, t: performance.now() }); drag = { kind: 'laser' }; draw(); return; }
    if (tool === 'pen') { drag = { kind: 'pen', base: fresh('pen'), pts: [p.x, p.y], pr: [e.pointerType === 'pen' && e.pressure ? e.pressure : .5], at: e.timeStamp || performance.now(), last: [e.offsetX, e.offsetY] }; return; }
    if (tool === 'line' || tool === 'arrow') { const a = bindable(p, e); drag = { kind: 'link', base: fresh(tool), a, pa: pin(a, p), from: snapped(p), sx: e.offsetX, sy: e.offsetY, travel: 0 }; return; }
    drag = { kind: 'shape', base: fresh(tool), from: snapped(p), sx: e.offsetX, sy: e.offsetY };
  };
  function hovering(e) {
    if (present) { canvas.style.cursor = ''; return; }
    const p = world(e); let cursor = '', over = null, pins = null;
    if (poly && (tool === 'line' || tool === 'arrow')) {
      const b = bindable(p, e); aim = b && b !== poly.a ? b : null; aimPin = pin(aim, p) || null;
      const end = aim ? C.centre(aim) : snapped(p), pts = [...poly.pts, end.x, end.y], a = startOf(poly.a, pts[2], pts[3]);
      draft = linkedPoly(poly.base, a, aim, pts, a ? poly.pa : undefined, aimPin || undefined);
      draw(); return;
    }
    if (space || tool === 'hand') cursor = '';
    else if (tool === 'select') {
      const one = single(), link = connectable();
      if (one && C.connector(one) && (connectorPts(one).some(([x, y]) => near(e, x, y, 9)) || connectorMids(one).some(([x, y]) => near(e, x, y, 9))) || link && dots(link).some(([x, y]) => near(e, x, y, 9))) cursor = 'crosshair';
      else {
        const h = handleAt(e), t = h < 0 && turnAt();
        if (h >= 0) cursor = resizeCursor(h, one?.r || 0);
        else if (t && near(e, t[0], t[1], 9)) cursor = 'grab';
        else { over = C.pick(elements, p.x, p.y, 6 / cam.z) || null; if (over) cursor = over.lock ? '' : 'move'; }
      }
    } else if (tool === 'line' || tool === 'arrow') pins = bindable(p, e) || null;
    canvas.style.cursor = cursor;
    const id = over && !selected.has(over.id) ? over.id : null, pinNow = pins ? pin(pins, p) || null : null;
    if (id !== hover || pins !== aim || pinNow !== aimPin) { hover = id; aim = pins; aimPin = pinNow; draw(); }
  }
  canvas.onpointerleave = () => { if (!drag && (hover || aim)) { hover = null; aim = null; aimPin = null; draw(); } };
  canvas.onpointermove = e => {
    if (!drag) { const linked = glyphAt(e) || tool === 'select' && !editing && textMarkerAt(world(e)); if (linked?.link) { status.textContent = linked.link; canvas.style.cursor = 'pointer'; return; } if (C.validLink(status.textContent)) status.textContent = ''; hovering(e); return; }
    const p = world(e), d = drag;
    if (d.kind === 'pan') { const now = performance.now(), dt = Math.max(1, now - d.at); d.vx = d.vx * .6 + (e.clientX - d.lx) / dt * .4; d.vy = d.vy * .6 + (e.clientY - d.ly) / dt * .4; d.at = now; d.lx = e.clientX; d.ly = e.clientY; cam = { ...d.cam, x: d.cam.x - (e.clientX - d.sx) / cam.z, y: d.cam.y - (e.clientY - d.sy) / cam.z }; moved(); return; }
    if (d.kind === 'laser') { laserPts.push({ x: p.x, y: p.y, t: performance.now() }); draw(); return; }
    if (d.kind === 'textbox') { if (Math.hypot(e.offsetX - d.sx, e.offsetY - d.sy) >= 8) d.box = rect(d.from, snapped(p)); draw(); return; }
    if (d.kind === 'move') {
      let dx = p.x - d.from.x, dy = p.y - d.from.y; const s = stepNow(); guideLines = []; guideGaps = []; dropFrame = null;
      if (d.link && !d.moved && Math.hypot(dx, dy) * cam.z <= 2) return;
      if (s) { dx = C.snap(dx, s); dy = C.snap(dy, s); }
      else if (!e.metaKey && !e.ctrlKey) { const box = C.union(d.base.filter(x => d.set.has(x.id) && !C.connector(x))); if (box) { const g = C.guides({ ...box, x: box.x + dx, y: box.y + dy }, mates(d.set), 6 / cam.z); dx += g.dx; dy += g.dy; guideLines = g.lines; guideGaps = g.gaps || []; } }
      d.moved = d.moved || Math.hypot(dx, dy) * cam.z > 2;
      if (d.moved) {
        elements = C.rebind(d.base.map(x => d.set.has(x.id) ? C.translate(x, dx, dy) : x));
        const movedBoxes = elements.filter(x => d.set.has(x.id) && x.type !== 'frame' && !C.connector(x));
        const mb = movedBoxes.length ? C.union(movedBoxes) : null;
        if (mb) {
          const cx = mb.x + mb.w / 2, cy = mb.y + mb.h / 2;
          for (let i = elements.length - 1; i >= 0; i--) {
            const f = elements[i];
            if (f.type === 'frame' && !d.set.has(f.id) && cx >= f.x && cx <= f.x + f.w && cy >= f.y && cy <= f.y + f.h) { dropFrame = f; break; }
          }
        }
      }
    }
    else if (d.kind === 'resize') {
      const q = snapped(p); d.moved = true;
      if (d.single) {
        const baseOne = d.single, even = e.shiftKey || d.even, minS = baseOne.type === 'text' && d.axis === 'x' ? baseOne.size * 1.5 : 1 / cam.z;
        let next = C.localScale(baseOne, d.anchor, q, d.axis, even, minS);
        if (baseOne.type === 'text') {
          const m = measFor(baseOne.font);
          if (d.axis === 'x') {
            const b = C.textBox(baseOne.text, baseOne.size, next.w, true, m, baseOne);
            next = { ...next, w: b.w, h: b.h, wrap: true };
          } else {
            const f = d.axis === 'y' ? (baseOne.h ? next.h / baseOne.h : 1) : (baseOne.w ? next.w / baseOne.w : 1);
            const sz = Math.max(C.LIMITS.size[0], Math.min(C.LIMITS.size[1], baseOne.size * f));
            const b = C.textBox(baseOne.text, sz, baseOne.wrap ? baseOne.w * f : 0, !!baseOne.wrap, m, baseOne);
            next = { ...next, size: sz, w: b.w, h: b.h };
          }
        } else next = grown(next);
        elements = C.rebind(d.base.map(x => x.id === baseOne.id ? next : x));
      } else {
        let w = Math.max(1 / cam.z, Math.abs(q.x - d.anchor.x)), h = Math.max(1 / cam.z, Math.abs(q.y - d.anchor.y));
        if (d.axis === 'x') h = d.box.h; else if (d.axis === 'y') w = d.box.w;
        else if ((e.shiftKey || d.even) && d.box.w && d.box.h) { const k = Math.max(w / d.box.w, h / d.box.h); w = d.box.w * k; h = d.box.h * k; }
        const to = { x: d.axis === 'y' ? d.box.x : q.x < d.anchor.x ? d.anchor.x - w : d.anchor.x, y: d.axis === 'x' ? d.box.y : q.y < d.anchor.y ? d.anchor.y - h : d.anchor.y, w, h };
        elements = C.rebind(d.base.map(x => selected.has(x.id) ? grown(C.scale(x, d.box, to)) : x));
      }
    }
    else if (d.kind === 'turn') {
      let raw = Math.atan2(p.y - d.c.y, p.x - d.c.x) - d.from;
      const step = Math.PI / 12, quarter = Math.PI / 2;
      if (d.one) {
        let a = d.start + raw;
        a = e.shiftKey ? Math.round(a / step) * step : Math.abs(a - Math.round(a / quarter) * quarter) < .06 ? Math.round(a / quarter) * quarter : a;
        a = ((a + Math.PI) % (2 * Math.PI) + 2 * Math.PI) % (2 * Math.PI) - Math.PI; if (Math.abs(a) < 1e-6) a = 0;
        d.angle = a; d.moved = true;
        elements = C.rebind(d.base.map(x => { if (x.id !== d.one.id) return x; const { r, ...rest } = x; return a ? { ...rest, r: a } : rest; }));
      } else {
        let delta = e.shiftKey ? Math.round(raw / step) * step : Math.abs(raw - Math.round(raw / quarter) * quarter) < .06 ? Math.round(raw / quarter) * quarter : raw;
        d.angle = delta; d.moved = true;
        const rotated = new Map(C.rotateGroup(d.list, d.c.x, d.c.y, delta).map(x => [x.id, x]));
        elements = C.rebind(d.base.map(x => rotated.get(x.id) || x));
      }
    }
    else if (d.kind === 'marquee') { marquee = rect(d.from, p); selected = C.expand(elements, new Set([...d.keep, ...elements.filter(x => !x.lock && C.intersects(x, marquee,elements)).map(x => x.id)])); }
    else if (d.kind === 'erase') markErase(p);
    else if (d.kind === 'link') {
      const b = bindable(p, e); aim = b && b !== d.a ? b : null; aimPin = pin(aim, p) || null; d.travel = Math.max(d.travel || 0, Math.hypot(e.offsetX - d.sx, e.offsetY - d.sy));
      const a = d.quick ? d.a : startOf(d.a, p.x, p.y);
      draft = linked(d.base, a, aim, d.from, aim ? C.centre(aim) : snapped(p), a ? d.pa : undefined, aimPin || undefined); d.to = snapped(p);
    }
    else if (d.kind === 'end') {
      const b = bindable(p, e), other = d.target[d.which ? 'a' : 'b']; aim = b && b.id !== other ? b : null; const pts = C.absolute(d.target), at = aim ? C.centre(aim) : snapped(p);
      aimPin = pin(aim, p) || null;
      const nextPts = pts.slice();
      if (d.which) { nextPts[nextPts.length - 2] = at.x; nextPts[nextPts.length - 1] = at.y; }
      else { nextPts[0] = at.x; nextPts[1] = at.y; }
      const next = { ...d.target, [d.which ? 'b' : 'a']: aim?.id, [d.which ? 'pb' : 'pa']: aimPin || undefined, ...C.fromPoints(nextPts) };
      d.moved = true; elements = C.rebind(d.base.map(x => x.id === next.id ? next : x));
    }
    else if (d.kind === 'bend') {
      if (!d.moved && d.from && Math.hypot(p.x - d.from.x, p.y - d.from.y) * cam.z < 2) return;
      const q = snapped(p), pts = C.absolute(d.target);
      pts[d.idx * 2] = q.x; pts[d.idx * 2 + 1] = q.y;
      const next = { ...d.target, ...C.fromPoints(pts) };
      d.moved = true; elements = C.rebind(d.base.map(x => x.id === next.id ? next : x));
    }
    else if (d.kind === 'pen') {
      for (const ev of e.getCoalescedEvents?.().length ? e.getCoalescedEvents() : [e]) {
        const n = d.pts.length, lx = d.pts[n - 2], ly = d.pts[n - 1], gap = Math.hypot(ev.offsetX - d.last[0], ev.offsetY - d.last[1]);
        if (gap < 1.5 || n >= C.LIMITS.points * 2) continue;
        const q = world(ev), now = ev.timeStamp || performance.now(), speed = gap / Math.max(1, now - d.at), was = d.pr[d.pr.length - 1], press = ev.pointerType === 'pen' && ev.pressure ? ev.pressure : Math.max(.12, Math.min(1, 1.05 - speed * .45));
        d.pts.push(lx + (q.x - lx) * .65, ly + (q.y - ly) * .65); d.pr.push(Math.round((was * .7 + press * .3) * 100) / 100); d.at = now; d.last = [ev.offsetX, ev.offsetY];
        clearTimeout(d.hold); d.tidy = null; d.hold = setTimeout(() => tidy(d), 520);
      }
      draft = d.tidy || { ...d.base, ...C.fromPoints(d.pts), pr: d.pr };
    }
    else if (d.kind === 'shape') draft = shaped(d, snapped(p), e.shiftKey);
    draw();
  };
  function tidy(d) {
    if (drag !== d) return; const found = C.recognise(d.pts); if (!found) return;
    d.tidy = found.points ? { ...fresh(found.type, C.K(d.base)), ...C.fromPoints(found.points) } : { ...fresh(found.type, C.K(d.base)), x: found.x, y: found.y, w: found.w, h: found.h };
    draft = d.tidy; draw();
  }
  const maybeReturnToSelect = () => { if (!toolLock && tool !== 'select') { tool = 'select'; canvas.dataset.tool = 'select'; } };
  const release = e => {
    const d = drag; drag = null; guideLines = []; guideGaps = []; aim = null; aimPin = null; dropFrame = null; if (!d) return;
    if (d.kind === 'pan') { canvas.dataset.pan = space ? 'true' : 'false'; if (!reduced.matches && Math.hypot(d.vx, d.vy) > .15 && performance.now() - d.at < 60) { glide = { vx: d.vx, vy: d.vy, at: performance.now() }; } draw(); return; }
    if (d.kind === 'laser') { draw(); return; }
    if (d.kind === 'textbox') {
      if (d.box && d.box.w >= 24 / cam.z) openText({ x: d.box.x, y: d.box.y }, null, d.box.w);
      else openText(d.from);
      return;
    }
    if (d.kind === 'move') { if (!d.moved && d.link && e.type === 'pointerup') follow(d.link); if (d.moved) { const next = elements; elements = d.base; if (d.clone) { const copies = copied(next.filter(x => d.set.has(x.id)), 0); commit([...d.base, ...copies]); select(copies.map(c => c.id)); } else commit(next); } }
    else if (d.kind === 'resize' || d.kind === 'end' || d.kind === 'bend' || d.kind === 'turn') { if (d.moved) { const next = elements; elements = d.base; commit(next); } }
    else if (d.kind === 'erase') {
      const drop = new Set(erasing); erasing.clear();
      if (drop.size) commit(elements.filter(x => !drop.has(x.id)));
      else draw();
      return;
    }
    else if (d.kind === 'marquee') { marquee = null; paintContext(); paintInspector(); }
    else if (d.kind === 'pen') {
      clearTimeout(d.hold); const raw = { ...d.base, ...C.fromPoints(d.pts), pr: d.pr }; draft = null;
      commit([...elements, raw]);
      if (d.tidy) { commit(elements.map(x => x.id === raw.id ? d.tidy : x)); select([d.tidy.id]); }
    }
    else if (d.kind === 'shape') {
      let made = draft; draft = null;
      if (!made || (made.w < 4 / cam.z && made.h < 4 / cam.z)) { const k = C.K(d.base), w = (d.base.type === 'sticky' ? 150 : d.base.type === 'frame' ? 420 : 140) * k, h = (d.base.type === 'sticky' ? 150 : d.base.type === 'frame' ? 280 : d.base.type === 'diamond' ? 100 : 76) * k; made = { ...d.base, x: d.from.x - w / 2, y: d.from.y - h / 2, w, h }; }
      commit([...elements, made]); maybeReturnToSelect(); select([made.id]);
    }
    else if (d.kind === 'link') {
      const made = draft; draft = null;
      if (!d.quick && (d.travel || 0) < 5) {
        poly = { base: d.base, a: d.a, pa: d.pa, pts: [d.from.x, d.from.y] };
        draw(); return;
      }
      if (!made || !d.to) { draw(); return; }
      if (d.quick && !made.b) {
        const copy = { ...d.a, id: C.id(), seed: rand31(), text: undefined, size: undefined, x: d.to.x - d.a.w / 2, y: d.to.y - d.a.h / 2 };
        commit([...elements, copy, { ...made, b: copy.id }]); select([copy.id]); openLabel(elements.find(x => x.id === copy.id));
      } else if (Math.hypot(made.w, made.h) * cam.z >= 6) { commit([...elements, made]); maybeReturnToSelect(); select([made.id]); }
    }
    paintBar(); paintInspector(); draw();
  };
  canvas.onpointerup = release; canvas.onpointercancel = release;
  const hides = e => C.contents(elements, e).some(x => Math.max(x.w, x.h) * cam.z < 5);
  canvas.ondblclick = e => {
    if (present || tool !== 'select') return;
    e.preventDefault(); sizeNow();
    const one = single();
    if (one && C.connector(one) && one.points.length > 4) {
      const verts = connectorPts(one), vIdx = verts.findIndex(([x, y]) => near(e, x, y, 9));
      if (vIdx > 0 && vIdx < verts.length - 1) {
        const pts = C.absolute(one); pts.splice(vIdx * 2, 2);
        commit(elements.map(x => x.id === one.id ? { ...x, ...C.fromPoints(pts) } : x));
        return;
      }
    }
    const p = world(e), under = C.pick(elements, p.x, p.y, 6 / cam.z) || C.shapeAt(elements, p.x, p.y, Math.max(W, H) * 1.2 / cam.z, true);
    if (!under) { openText(snapped(p)); return; }
    if (under.type === 'card') { api.cardOpen?.(under.card); return; }
    if (under.type === 'text') openText(under, under);
    else if (under.type === 'frame') p.y < under.y ? openLabel(under) : dive(under);
    else if (C.closed(under) && hides(under)) dive(under);
    else if (C.closed(under) && under.type !== 'sticky' && under.text && !onLabel(under, p)) { select([]); openText(snapped(p)); }
    else if (C.closed(under) || C.connector(under)) { select([under.id]); openLabel(under); }
  };
  canvas.addEventListener('wheel', e => { e.preventDefault(); sizeNow(); glide = null; if (e.ctrlKey || e.metaKey) zoomAt(e.offsetX, e.offsetY, Math.exp(-e.deltaY * .01)); else { anim = null; cam = { ...cam, x: cam.x + e.deltaX / cam.z, y: cam.y + e.deltaY / cam.z }; moved(); } }, { passive: false });

  // ---- text: rich contenteditable overlay while typing, part of the element afterwards (§309) ----
  function syncEditorStyle() {
    if (!editing) return;
    const b = editing, t = b.node;
    t.style.fontFamily = fontStack(b.font);
    t.style.textAlign = b.align || (b.label ? (b.target?.type === 'frame' ? 'left' : 'center') : 'left');
    t.style.color = col(b.colour || b.stroke || 'ink');
    t.style.opacity = String(b.op ?? 1);
    placeEditor();
  }
  function placeEditor() {
    const b = editing, t = b.node, px = Math.max(4, Math.min(400, b.size * cam.z)); t.style.fontSize = px + 'px';
    if (b.label) {
      const raw = elements.find(x => x.id === b.target.id) || b.target;
      const previewText = C.plainText(b.blocks);
      const e = previewText && C.closed(raw) && raw.type !== 'frame' ? grown({ ...raw, text: previewText, rich: b.blocks, lh: b.lh, size: b.size, font: b.font }) : raw;
      const mid = C.connector(e) ? C.midpoint(C.route(e, elements).pts) : C.centre(e);
      const room = C.connector(e) ? 220 * C.K(e) : e.type === 'frame' ? 180 * C.K(e) : Math.max(b.size, e.w * (C.ROOM[e.type] || 1) - 20 * C.K(e));
      const w = Math.max(40, room * cam.z); t.style.width = w + 'px'; t.style.height = 'auto'; t.style.height = Math.max(Math.ceil(px * 1.25), t.scrollHeight) + 'px';
      t.style.left = sx(e.type === 'frame' ? e.x : mid.x) - (e.type === 'frame' ? 0 : w / 2) + 'px';
      const cy = e.type === 'cylinder' ? e.y + e.h / 2 + Math.min(e.h * .16, e.w * .3) / 2 : e.type === 'triangle' ? e.y + e.h * (e.flipY ? .38 : .62) : mid.y;
      t.style.top = (e.type === 'frame' ? sy(e.y) - px * 1.6 : sy(cy) - t.offsetHeight / 2) + 'px';
    } else if (b.wrap) {
      const w = Math.max(px * 1.5, b.w * cam.z);
      t.style.left = sx(b.x) + 'px'; t.style.top = sy(b.y) + 'px'; t.style.width = Math.ceil(w) + 'px';
      t.style.height = 'auto'; t.style.height = Math.max(Math.ceil(px * 1.25), t.scrollHeight) + 'px';
    } else {
      const layout = C.richLayout({ ...b, rich: b.blocks, size: px }, null, measFor(b.font));
      const w = Math.ceil(layout.w + px * .7);
      t.style.left = sx(b.x) + 'px'; t.style.top = sy(b.y) + 'px'; t.style.width = w + 'px';
      t.style.height = Math.ceil(layout.h) + 'px';
    }
    const e = b.target && (elements.find(x => x.id === b.target.id) || b.target), c = e?.r && C.centre(e);
    t.style.transformOrigin = c ? `${sx(c.x) - parseFloat(t.style.left)}px ${sy(c.y) - parseFloat(t.style.top)}px` : ''; t.style.transform = c ? `rotate(${e.r}rad)` : '';
  }
  const blockLength = b => b.runs.reduce((n, r) => n + r.text.length, 0);
  function sliceRuns(block, from, to) {
    let pos = 0;
    return block.runs.flatMap(r => {
      const text = r.text.slice(Math.max(0, from - pos), Math.max(0, to - pos));
      pos += r.text.length;
      return text ? [{ ...r, text }] : [];
    });
  }
  function editorSelection(b) {
    const sel = getSelection();
    if (!sel.rangeCount || !b.node.contains(sel.anchorNode) || !b.node.contains(sel.focusNode)) return b.selection || [[0, 0], [0, 0]];
    const point = (node, offset) => {
      if (node === b.node) {
        const i = Math.min(offset, b.blocks.length - 1);
        return [i, offset === b.blocks.length ? blockLength(b.blocks[i]) : 0];
      }
      let line = node;
      while (line.parentNode !== b.node) line = line.parentNode;
      const r = document.createRange(); r.selectNodeContents(line); r.setEnd(node, offset);
      return [[...b.node.childNodes].indexOf(line), r.toString().length];
    };
    const r = sel.getRangeAt(0);
    return b.selection = [point(r.startContainer, r.startOffset), point(r.endContainer, r.endOffset)];
  }
  function restoreSelection(b, range) {
    const point = ([i, off]) => {
      const line = b.node.children[Math.min(i, b.node.children.length - 1)];
      for (const span of line.querySelectorAll('span[data-run]')) {
        if (off <= span.textContent.length) return [span.firstChild || span, span.firstChild ? off : 0];
        off -= span.textContent.length;
      }
      const end = line.lastChild?.nodeName === 'BR' ? Math.max(0, line.childNodes.length - 1) : line.childNodes.length;
      return [line, end];
    };
    const r = document.createRange(); r.setStart(...point(range[0])); r.setEnd(...point(range[1]));
    const sel = getSelection(); sel.removeAllRanges(); sel.addRange(r); b.selection = range;
  }
  function renderBlocks(b, range) {
    const text = C.plainText(b.blocks);
    b.blocks = C.normalizeRich(b.blocks, text) || C.plainBlocks(text);
    const frag = document.createDocumentFragment();
    const labels = C.listMarkers(b.blocks);
    for (const [index, block] of b.blocks.entries()) {
      const line = el('div', ''), style = C.TEXT_STYLES[block.style || 'body'];
      for (const key of ['list', 'style', 'done', 'indent']) if (block[key]) line.dataset[key] = block[key];
      const basePx = b.size * cam.z * style.scale, big = block.runs.length ? Math.max(...block.runs.map(r => r.scale || 1)) : 1, lh = b.lh || 1.25;
      line.style.fontSize = basePx * (block.list ? Math.max(1, big) : big) + 'px';
      line.style.lineHeight = String(lh); line.style.setProperty('--base', basePx + 'px');
      if (block.list) line.style.paddingInlineStart = ((block.indent || 0) + 1) * 1.3 * basePx + 'px';
      line.style.setProperty('--marker-left', (block.indent || 0) * 1.3 * basePx + 'px');
      if (block.list === 'check') {
        const check = el('span', 'draw-edit-check'); check.contentEditable = 'false';
        Object.assign(check.style, { width: .62 * basePx + 'px', height: .62 * basePx + 'px', top: basePx * (.34 + (lh - 1.25) / 2) + 'px' });
        check.onmousedown = e => e.preventDefault();
        check.onclick = () => { const r = editorSelection(b); remember(b); block.done = !block.done; renderBlocks(b, r); };
        line.append(check);
      } else if (block.list) line.dataset.marker = labels[index];
      for (const run of block.runs) {
        const span = el('span', '', run.text); span.dataset.run = '';
        for (const [k, v] of Object.entries(run)) if (k !== 'text') span.dataset[k] = v;
        Object.assign(span.style, {
          fontSize: b.size * cam.z * style.scale * (run.scale || 1) + 'px', lineHeight: '0', fontFamily: fontStack(run.font || b.font),
          fontWeight: String(Math.max(run.b ? 700 : 400, style.weight)), fontStyle: run.i ? 'italic' : 'normal',
          textDecoration: [(run.u || run.link) && 'underline', run.strike && 'line-through'].filter(Boolean).join(' '),
          color: run.link ? col(run.colour || 'accent') : block.done ? col('muted') : run.colour ? col(run.colour) : block.style === 'caption' ? col('muted') : '',
          backgroundColor: run.hl ? 'color-mix(in srgb, ' + col(run.hl) + ' 32%, transparent)' : ''
        });
        if (run.link) span.onclick = e => { if (epoch.hasCommandMod(e)) follow(run.link); };
        line.append(span);
      }
      if (!block.runs.length) line.append(document.createElement('br'));
      frag.append(line);
    }
    b.rendering = true;
    try {
      b.node.replaceChildren(frag);
      if (range) {
        restoreSelection(b, range);
        if (document.activeElement !== b.node) b.node.focus();
      }
    } finally {
      b.rendering = false;
    }
    placeEditor();
  }
  function remember(b) {
    b.undo.push({ blocks: structuredClone(b.blocks), selection: editorSelection(b) }); b.redo = [];
    if (b.undo.length > 100) b.undo.shift();
  }
  function atMarks(b, i, pos) {
    const run = sliceRuns(b.blocks[i], Math.max(0, pos - 1), Math.max(1, pos))[0] || {};
    const { text, ...marks } = run;
    return { ...marks, ...b.pending };
  }
  function adjustIndent(block, step) {
    const level = Math.max(0, Math.min(4, (block.indent || 0) + step));
    if (level) block.indent = level; else delete block.indent;
  }
  function exitList(block) {
    if (block.indent) adjustIndent(block, -1); else { delete block.list; delete block.done; }
  }
  function replaceRange(b, text, backspace = false, link) {
    let [[i, a], [j, z]] = editorSelection(b);
    if (C.plainText(b.blocks).length + text.length - getSelection().toString().length > C.LIMITS.text) return;
    remember(b);
    const first = b.blocks[i];
    if (backspace && i === j && a === z) {
      if (a) a -= Array.from(C.plainText([first]).slice(0, a)).at(-1).length;
      else if (first.list) { exitList(first); renderBlocks(b, [[i, 0], [i, 0]]); return; }
      else if (i) { i--; a = blockLength(b.blocks[i]); } else return;
    }
    const block = b.blocks[i], before = sliceRuns(block, 0, a), after = sliceRuns(b.blocks[j], z, Infinity);
    if (text === '\n' && block.list && !blockLength(block)) { exitList(block); renderBlocks(b, [[i, 0], [i, 0]]); return; }
    const marks = atMarks(b, i, a), parts = text.replace(/\r\n?/g, '\n').split('\n');
    if (link) marks.link = link;
    if ((text === ' ' || text === '\n') && i === j && a === z && b.target?.type !== 'frame') {
      const token = /\S+$/.exec(C.plainText([{ runs: before }]))?.[0];
      if (/^https?:/i.test(token) && C.validLink(token)) {
        before.splice(0, before.length, ...sliceRuns(block, 0, a - token.length), ...sliceRuns(block, a - token.length, a).map(run => ({ ...run, link: token })));
        delete marks.link;
      }
    }
    const inserted = parts.map((part, n) => ({ ...(!n ? block : block.list ? { list: block.list, ...(block.indent ? { indent: block.indent } : {}) } : {}), runs: [...(!n ? before : []), ...(part ? [{ ...marks, text: part }] : [])] }));
    let offset = blockLength(inserted.at(-1)); inserted.at(-1).runs.push(...after);
    if (text === ' ' && i === j && a === z && b.target?.type !== 'frame') {
      const prefix = C.plainText([{ runs: before }]);
      const style = /^#{1,3}$/.test(prefix) ? ['title', 'heading', 'subheading'][prefix.length - 1] : undefined;
      const list = /^[-*]$/.test(prefix) ? 'bullet' : /^\d+\.$/.test(prefix) ? 'number' : /^\[(?: |x)?\]$/.test(prefix) ? 'check' : null;
      if (typeof style === 'string' || list) {
        const literal = structuredClone(b.blocks); literal[i] = structuredClone(inserted[0]);
        b.undo.push({ blocks: literal, selection: [[i, offset], [i, offset]] });
        inserted[0] = { runs: after, ...(style ? { style } : { list }), ...(prefix === '[x]' ? { done: true } : {}) }; offset = 0;
      }
    }
    if (b.blocks.length - (j - i + 1) + inserted.length > 5000) return;
    b.blocks.splice(i, j - i + 1, ...inserted);
    const end = [i + parts.length - 1, offset]; renderBlocks(b, [end, end]);
  }
  function richAction(key, value) {
    const apply = (blocks, range, b) => {
      const [[i, a], [j, z]] = range, blockKey = key === 'style' || key === 'list' || key === 'indent';
      const picked = [];
      for (let n = i; n <= j; n++) picked.push(...sliceRuns(blocks[n], n === i ? a : 0, n === j ? z : Infinity));
      const collapsed = i === j && a === z, at = collapsed && b ? atMarks(b, i, a) : {};
      const toggle = ['b', 'i', 'u', 'strike', 'hl'].includes(key) && value === undefined;
      const next = toggle ? (collapsed ? !at[key] : !picked.every(r => r[key])) && (key === 'hl' ? 'yellow' : true) : value;
      if (!blockKey && collapsed && b) { b.pending = { ...at, [key]: (typeof next === 'function' ? next(blocks[i]) : next) || undefined }; return; }
      const unsetList = key === 'list' && blocks.slice(i, j + 1).every(block => block.list === value);
      for (let n = i; n <= j; n++) {
        const block = blocks[n];
        if (key === 'indent') { if (block.list) adjustIndent(block, value); continue; }
        if (blockKey) { if (value && !unsetList) block[key] = value; else delete block[key]; if (!block.list) delete block.indent; if (block.list !== 'check') delete block.done; continue; }
        const from = n === i ? a : 0, to = n === j ? z : Infinity;
        const middle = sliceRuns(block, from, to);
        for (const r of middle) { if (next) r[key] = typeof next === 'function' ? next(block) : next; else delete r[key]; }
        block.runs = [...sliceRuns(block, 0, from), ...middle, ...sliceRuns(block, to, Infinity)];
      }
    };
    inspKey = '';
    if (editing) {
      if (editing.target?.type === 'frame') return;
      const r = editorSelection(editing); remember(editing); apply(editing.blocks, r, editing); renderBlocks(editing, r); editing.node.focus(); restoreSelection(editing, r); paintInspector();
    } else patch(e => e.text && !['card', 'frame'].includes(e.type), e => {
      const blocks = structuredClone(e.rich || C.plainBlocks(e.text)); apply(blocks, [[0, 0], [blocks.length - 1, blockLength(blocks.at(-1))]]);
      return sized({ ...e, rich: C.normalizeRich(blocks, e.text) }, e.size);
    });
  }
  function markKey(e) {
    if (!(e.metaKey || e.ctrlKey) || e.altKey) return;
    return (e.shiftKey ? { x: 'strike', h: 'hl' } : { b: 'b', i: 'i', u: 'u' })[e.key.toLowerCase()];
  }
  function editor(colour, label, wrapOn) {
    const cls = label ? 'draw-text draw-label' : wrapOn ? 'draw-text draw-wrap' : 'draw-text';
    const t = el('div', cls);
    t.contentEditable = 'true'; t.spellcheck = true; t.setAttribute('role', 'textbox'); t.setAttribute('aria-multiline', 'true'); t.setAttribute('aria-label', 'Text'); t.style.color = col(colour);
    root.append(t);
    t.ondragover = e => { e.preventDefault(); e.stopPropagation(); };
    t.ondragenter = e => { e.preventDefault(); e.stopPropagation(); };
    const paste = (e, data) => {
      e.preventDefault(); e.stopPropagation();
      const text = data?.getData('text/plain'); if (!text) return;
      if (e.type === 'paste' && editing.target?.type !== 'frame' && /^https?:/i.test(text) && C.validLink(text)) {
        if (getSelection().isCollapsed) replaceRange(editing, text, false, text); else richAction('link', text);
      } else replaceRange(editing, text.replaceAll('\0', ''));
    };
    t.onpaste = e => paste(e, e.clipboardData); t.ondrop = e => paste(e, e.dataTransfer);
    t.onbeforeinput = e => {
      if (e.isComposing || !editing || editing.node !== t) return;
      if (['insertText', 'insertParagraph', 'insertLineBreak', 'deleteContentBackward'].includes(e.inputType)) {
        e.preventDefault(); replaceRange(editing, e.inputType === 'insertText' ? e.data || '' : e.inputType === 'deleteContentBackward' ? '' : '\n', e.inputType === 'deleteContentBackward');
      } else if (e.inputType.startsWith('format') || e.inputType === 'insertFromDrop' || e.inputType === 'insertFromPaste') e.preventDefault();
    };
    function reconcile() {
      const b = editing;
      if (!b || b.node !== t) return;
      const selection = getSelection(), range = selection.rangeCount && selection.getRangeAt(0);
      const points = [], blocks = [];
      let block, offset = 0, afterLine = false;
      const start = line => {
        block = { runs: [] }; blocks.push(block); offset = 0;
        if (line?.dataset?.style) block.style = line.dataset.style;
        if (line?.dataset?.list) block.list = line.dataset.list;
        if (block.list && line.dataset.indent) block.indent = Number(line.dataset.indent);
        if (block.list === 'check' && line.dataset.done === 'true') block.done = true;
      };
      const save = (node, index, extra = 0) => {
        if (!range) return;
        if (range.startContainer === node && range.startOffset === index) points[0] = [Math.max(0, blocks.length - 1), offset + extra];
        if (range.endContainer === node && range.endOffset === index) points[1] = [Math.max(0, blocks.length - 1), offset + extra];
      };
      function read(node, marks) {
        if (node.contentEditable === 'false') return;
        if (node.nodeType === 3) {
          if (!block || afterLine) start(); afterLine = false;
          if (range?.startContainer === node) save(node, range.startOffset, range.startOffset);
          if (range?.endContainer === node) save(node, range.endOffset, range.endOffset);
          for (const [i, text] of node.data.split('\n').entries()) {
            if (i) start();
            if (text) { block.runs.push({ ...marks, text }); offset += text.length; }
          }
          return;
        }
        const line = node.matches?.('div,p') && node !== t;
        if (line) { start(node); afterLine = false; }
        if (node.nodeName === 'BR') {
          if (node.nextSibling) { if (!block) start(); start(); }
          return;
        }
        if (node.matches?.('span[data-run]')) {
          marks = {};
          for (const key of ['b', 'i', 'u', 'strike']) if (node.dataset[key] === 'true') marks[key] = true;
          for (const key of ['hl', 'colour']) if (C.validColour(node.dataset[key])) marks[key] = node.dataset[key];
          if (C.validLink(node.dataset.link)) marks.link = node.dataset.link;
          if (C.FONTS.includes(node.dataset.font)) marks.font = node.dataset.font;
          const scale = Number(node.dataset.scale); if (scale >= .25 && scale <= 8) marks.scale = scale;
        }
        let index = 0;
        for (const child of node.childNodes) { save(node, index++); read(child, marks); }
        save(node, index);
        if (line) afterLine = true;
      }
      read(t, {});
      const previous = b.blocks, oldRange = b.selection || [[0, 0], [0, 0]];
      try {
        b.blocks = blocks.length ? blocks : C.plainBlocks('');
        if (C.plainText(b.blocks).length > C.LIMITS.text) throw Error('Text limit');
        renderBlocks(b, points.length === 2 ? points : oldRange);
      } catch { b.blocks = previous; renderBlocks(b, oldRange); }
    }
    t.oninput = e => { if (!e.isComposing) reconcile(); };
    t.oncompositionend = reconcile;
    t.addEventListener('keydown', e => {
      const b = editing, cmd = e.metaKey || e.ctrlKey;
      if (e.isComposing || !b || b.node !== t) return;
      if (cmd && e.key.toLowerCase() === 'k' && b.target?.type !== 'frame') { e.preventDefault(); editTextLink(); return; }
      if ((cmd && ['[', ']'].includes(e.key) || e.key === 'Tab') && b.blocks[editorSelection(b)[0][0]].list) {
        e.preventDefault(); e.stopImmediatePropagation(); richAction('indent', e.key === '[' || e.shiftKey ? -1 : 1); return;
      }
      if (e.key === 'Enter' && !cmd && (!label || e.shiftKey || b.blocks[editorSelection(b)[0][0]].list)) {
        e.preventDefault(); e.stopImmediatePropagation(); replaceRange(b, '\n'); return;
      }
      if (e.key === 'Backspace' && !cmd && !e.altKey) {
        e.preventDefault(); replaceRange(b, '', true); return;
      }
      const mark = markKey(e);
      if (mark) { e.preventDefault(); richAction(mark); return; }
      if (cmd && e.altKey && /^Digit[0123]$/.test(e.code)) { e.preventDefault(); richAction('style', [undefined, 'title', 'heading', 'subheading'][+e.code.at(-1)]); return; }
      if (cmd && e.shiftKey && /^Digit[789]$/.test(e.code)) { e.preventDefault(); richAction('list', ['number', 'bullet', 'check'][+e.code.at(-1) - 7]); return; }
      if (cmd && e.key.toLowerCase() === 'z') {
        e.preventDefault(); const source = e.shiftKey ? b.redo : b.undo, dest = e.shiftKey ? b.undo : b.redo, snap = source.pop();
        if (snap) { dest.push({ blocks: b.blocks, selection: editorSelection(b) }); b.blocks = structuredClone(snap.blocks); renderBlocks(b, snap.selection); }
      }
    });
    t.onblur = ev => { if (editing?.rendering || document.activeElement === t) return; if (ev.relatedTarget && (inspector.contains(ev.relatedTarget) || ev.relatedTarget.closest?.('.draw-link-editor'))) return; commitEditor(); };
    return t;
  }
  listen(document, 'selectionchange', () => {
    if (editing && editing.node.contains(getSelection().anchorNode)) {
      const prev = JSON.stringify(editing.selection), next = editorSelection(editing);
      if (JSON.stringify(next) !== prev) { editing.pending = {}; inspKey = ''; paintInspector(); }
    }
  });
  function initBlocks(b) {
    b.initialFont = b.font;
    b.blocks = structuredClone(b.target?.rich || C.plainBlocks(b.target?.text || '')); b.lh = b.target?.lh; b.undo = []; b.redo = [];
    renderBlocks(b); b.node.focus();
    const end = [b.blocks.length - 1, blockLength(b.blocks.at(-1))];
    restoreSelection(b, [b.label ? [0, 0] : end, end]);
  }
  function openText(at, existing, wrapW) {
    const size = existing?.size ?? style.size * kNow();
    const wrapOn = existing ? !!existing.wrap : !!wrapW;
    const w = existing ? existing.w : (wrapW || 0);
    const stroke = existing?.stroke || style.stroke;
    const font = existing ? existing.font : style.font;
    const align = existing ? (existing.align || 'left') : (style.align || 'left');
    const op = existing ? (existing.op ?? 1) : style.op;
    editing = { node: editor(stroke, false, wrapOn), x: at.x, y: at.y, w, wrap: wrapOn, size, stroke, font, align, op, target: existing, label: false };
    editing.node.onkeydown = e => { e.stopPropagation(); if (e.key === 'Escape' || e.key === 'Enter' && (e.metaKey || e.ctrlKey)) { e.preventDefault(); commitEditor(); canvas.focus(); } };
    initBlocks(editing); syncEditorStyle();
    paintContext(); paintInspector(); draw();
  }
  function openLabel(target) {
    if (!target) return;
    const size = target.size ?? (target.type === 'frame' ? 12 : style.size) * C.K(target);
    const colour = target.type === 'frame' ? 'muted' : target.type === 'sticky' ? 'ink' : target.fill && C.fillStyleOf(target) === 'solid' ? 'paper' : target.stroke;
    editing = { node: editor(colour, true, true), size, colour, font: target.font ?? style.font, align: target.align || (target.type === 'frame' ? 'left' : 'center'), op: target.op ?? 1, target, label: true };
    if (target.type === 'frame') editing.node.classList.add('draw-name');
    editing.node.onkeydown = e => { e.stopPropagation(); if (e.key === 'Escape' || e.key === 'Enter' && !e.shiftKey || e.key === 'Tab') { e.preventDefault(); commitEditor(); canvas.focus(); if (e.key === 'Tab' && C.closed(target)) sibling(); } };
    initBlocks(editing); syncEditorStyle(); paintContext(); paintInspector(); draw();
  }
  function commitEditor() {
    const b = editing; if (!b) return; editing = null; b.node.onblur = null; b.node.remove();
    const text = C.plainText(b.blocks);
    const formatted = b.blocks.some(v => v.style || v.list || v.runs.some(r => Object.keys(r).some(k => k !== 'text' && r[k])));
    const rich = text && (formatted || b.target?.rich) && b.target?.type !== 'frame' ? C.normalizeRich(b.blocks, text) : undefined;
    const changedRich = JSON.stringify(rich) !== JSON.stringify(b.target?.rich) || b.lh !== b.target?.lh;
    if (b.label) {
      const same = !changedRich && text === (b.target.text || '') && (!text || b.size === b.target.size) && b.font === b.initialFont && b.align === (b.target.align || (b.target.type === 'frame' ? 'left' : 'center'));
      if (!same) commit(elements.map(e => e.id === b.target.id ? grown({ ...e, rich, lh: text ? b.lh : undefined, text: text || undefined, size: text ? b.size : undefined, font: b.font || undefined, align: b.align && b.align !== (e.type === 'frame' ? 'left' : 'center') ? b.align : undefined }) : e));
    } else {
      const box = C.textBox(text, b.size, b.wrap ? b.w : 0, b.wrap, measFor(b.font), { rich, lh: b.lh, font: b.font });
      if (b.target) {
        const changedFields = changedRich || text !== b.target.text || b.stroke !== b.target.stroke || b.size !== b.target.size || b.font !== b.target.font || b.align !== (b.target.align || 'left') || b.op !== (b.target.op ?? 1);
        if (changedFields) commit(text ? elements.map(e => e.id === b.target.id ? { ...e, rich, lh: b.lh, text, stroke: b.stroke, size: b.size, w: box.w, h: box.h, wrap: b.wrap || undefined, font: b.font || undefined, align: b.align && b.align !== 'left' ? b.align : undefined, op: b.op < 1 ? b.op : undefined } : e) : elements.filter(e => e.id !== b.target.id));
      } else if (text) {
        const e = { ...fresh('text'), rich, lh: b.lh, stroke: b.stroke, x: b.x, y: b.y, w: box.w, h: box.h, text, size: b.size, ...(b.wrap ? { wrap: true } : {}), ...(b.font ? { font: b.font } : {}), ...(b.align && b.align !== 'left' ? { align: b.align } : {}), ...(b.op < 1 ? { op: b.op } : {}) };
        commit([...elements, e]); maybeReturnToSelect(); select([e.id]);
      }
    }
    paintBar(); paintContext(); paintInspector(); draw();
  }

  // ---- keys ----
  const remove = () => { if (selected.size) { commit(elements.filter(e => !selected.has(e.id))); select([]); } };
  function copied(list, shift) {
    const ids = new Map(list.map(e => [e.id, C.id()])), groups = new Map();
    return list.map(e => ({ ...C.translate(e, shift, shift), id: ids.get(e.id), seed: rand31(), ...(C.connector(e) ? { a: ids.get(e.a), b: ids.get(e.b) } : {}), ...(e.g ? { g: groups.get(e.g) || groups.set(e.g, C.id()).get(e.g) } : {}) }));
  }
  function place(copies) { if (!copies.length || elements.length + copies.length > C.LIMITS.elements) return; commit([...elements, ...copies]); maybeReturnToSelect(); select(copies.map(e => e.id)); paintBar(); }
  function pasteElements(list, targetCenter) {
    let valid; try { valid = C.scene({ v: 2, elements: list }).elements; } catch { return; }
    const b = C.union(valid), c = targetCenter || middle(), inView = !targetCenter && b.x + b.w > wx(0) && b.x < wx(W) && b.y + b.h > wy(0) && b.y < wy(H), shift = 16 / cam.z;
    place(copied(valid, 0).map(x => inView ? C.translate(x, shift, shift) : C.translate(x, c.x - b.x - b.w / 2, c.y - b.y - b.h / 2)));
  }
  const duplicate = () => place(copied(chosen(), 16 / cam.z));
  function sibling() {
    const from = single(); if (!from || !C.closed(from) || from.type === 'frame') return;
    const k = C.K(from), into = elements.find(e => C.connector(e) && e.b === from.id && e.a), source = into && elements.find(e => e.id === into.a), sc = source && C.centre(source), fc = C.centre(from);
    const down = sc ? Math.abs(fc.y - sc.y) > Math.abs(fc.x - sc.x) : false, sign = sc ? Math.sign(down ? fc.y - sc.y : fc.x - sc.x) || 1 : 1;
    let next = { ...from, id: C.id(), seed: rand31(), text: undefined, size: undefined, x: from.x + (down ? 0 : sign * (from.w + 72 * k)), y: from.y + (down ? sign * (from.h + 56 * k) : 0) };
    for (let i = 0; i < 12 && elements.some(e => C.closed(e) && e.type !== 'frame' && e.x < next.x + next.w && e.x + e.w > next.x && e.y < next.y + next.h && e.y + e.h > next.y); i++) next = down ? { ...next, x: next.x + next.w + 40 * k } : { ...next, y: next.y + next.h + 32 * k };
    const arrow = { ...fresh('arrow', k), route: 'elbow', a: from.id, b: next.id, ...C.fromPoints([fc.x, fc.y, next.x, next.y]) };
    commit([...elements, next, arrow]); select([next.id]);
    const b = C.union([from, next]); if (sx(next.x + next.w) > W - 40 || sy(next.y + next.h) > H - 90 || sx(next.x) < 40 || sy(next.y) < 40) fly({ ...cam, x: b.x + b.w / 2, y: b.y + b.h / 2 }, 240);
    openLabel(elements.find(e => e.id === next.id));
  }
  listen(window, 'keydown', e => {
    if (!here(e) || e.target.closest?.('input,textarea,[contenteditable],[popover],.draw-library button') || e.isComposing) return;
    sizeNow(); const key = e.key.toLowerCase(), command = e.metaKey || e.ctrlKey, one = single();
    if (present) {
      if (key === 'arrowright' || key === ' ' || key === 'pagedown') { e.preventDefault(); presentStep(1); }
      else if (key === 'arrowleft' || key === 'pageup') { e.preventDefault(); presentStep(-1); }
      else if (key === 'k') { e.preventDefault(); tool = tool === 'laser' ? 'select' : 'laser'; canvas.dataset.tool = tool === 'laser' ? 'draw' : 'select'; paintPresenter(); }
      else if (key === 'escape') { e.preventDefault(); stopPresent(); }
      return;
    }
    if (key === ' ') { space = true; canvas.dataset.pan = 'true'; if (e.target === canvas) e.preventDefault(); return; }
    if (command) {
      if (markKey(e) && chosen().some(e => e.text)) { e.preventDefault(); richAction(markKey(e)); return; }
      if (!e.shiftKey && !e.altKey && key === 'k' && one) { e.preventDefault(); editLink(one); return; }
      if (page && e.altKey && e.code === 'KeyO') {e.preventDefault();switcher();return;}
      if (e.shiftKey && key === 'e') { e.preventDefault(); openExport(); return; }
      if (e.altKey && (key === 'c' || e.code === 'KeyC')) { e.preventDefault(); copyStyle(); return; }
      if (e.altKey && (key === 'v' || e.code === 'KeyV')) { e.preventDefault(); pasteStyle(); return; }
      if (e.altKey && (key === 'p' || e.code === 'KeyP') && framesOrdered().length) { e.preventDefault(); startPresent(); return; }
      if (key === 'z') { e.preventDefault(); step(e.shiftKey); }
      else if (key === 'd') { e.preventDefault(); duplicate(); }
      else if (key === 'a') { e.preventDefault(); tool = 'select'; canvas.dataset.tool = 'select'; select(elements.filter(x => !x.lock).map(x => x.id)); paintBar(); }
      else if (key === 'g') { e.preventDefault(); if (e.shiftKey) patch(() => true, x => ({ ...x, g: undefined })); else if (selected.size > 1) { const g = C.id(); patch(() => true, x => ({ ...x, g })); } }
      else if (key === 'f') { e.preventDefault(); openFind(); }
      else if (key === 'enter' && one && C.closed(one)) { e.preventDefault(); dive(one); }
      else if (key === '0') { e.preventDefault(); zoomAt(undefined, undefined, 1 / cam.z, true); }
      else if (key === '=' || key === '+') { e.preventDefault(); zoomAt(undefined, undefined, 1.5, true); }
      else if (key === '-') { e.preventDefault(); zoomAt(undefined, undefined, 1 / 1.5, true); }
      else if (key === ']' || key === '[') { e.preventDefault(); zOrder(e.shiftKey || e.altKey ? (key === ']' ? 'front' : 'back') : (key === ']' ? 'up' : 'down')); }
      return;
    }
    if (e.altKey && !key.startsWith('arrow')) return;
    if (e.shiftKey && (e.code === 'Digit1' || e.code === 'Digit2')) { e.preventDefault(); e.code === 'Digit1' || !selected.size ? fitAll() : fitTo(C.union(chosen()), .7); return; }
    if (e.shiftKey && key === 'h' && selected.size) { e.preventDefault(); flipSelected('x'); return; }
    if (e.shiftKey && key === 'v' && selected.size) { e.preventDefault(); flipSelected('y'); return; }
    if (key === 'q' && !e.shiftKey) { e.preventDefault(); toggleLock(); return; }
    if (poly && (key === 'enter' || key === 'escape')) { e.preventDefault(); if (poly.pts.length >= 4) finishPoly(null, undefined); else { poly = null; draft = null; aim = null; aimPin = null; draw(); } return; }
    if (KEYS.has(key) && !e.shiftKey) { e.preventDefault(); setTool(KEYS.get(key)); }
    else if (key === 'g') { grid = !grid; viewDirty = true; draw(); }
    else if (key === 'backspace' || key === 'delete') { e.preventDefault(); remove(); }
    else if (key === 'escape') {
      if (drag || draft || erasing.size) { clearTimeout(drag?.hold); if (drag?.base && Array.isArray(drag.base)) elements = drag.base; drag = null; draft = null; poly = null; dropFrame = null; marquee = null; aim = null; guideLines = []; guideGaps = []; erasing.clear(); eraseTrail = []; draw(); }
      else if (tool !== 'select') setTool('select');
      else if (selected.size) select([]);
      else if (!finder.hidden) closeFind();
      else climb();
    }
    else if (key === 'enter' && one) { e.preventDefault(); one.type === 'text' ? openText(one, one) : openLabel(one); }
    else if (key === 'tab' && e.target === canvas) { e.preventDefault(); if (one && C.closed(one) && one.type !== 'frame' && !e.shiftKey) sibling(); else if (elements.length) { const at = elements.findIndex(x => selected.has(x.id)), n = elements.length; tool = 'select'; canvas.dataset.tool = 'select'; select([elements[(at + (e.shiftKey ? -1 : 1) + n) % n].id]); paintBar(); } }
    else if (key.startsWith('arrow') && selected.size) {
      e.preventDefault(); const dx = key === 'arrowleft' ? -1 : key === 'arrowright' ? 1 : 0, dy = key === 'arrowup' ? -1 : key === 'arrowdown' ? 1 : 0;
      // §309: plain arrows ALWAYS nudge (Shift = 10px); Option+Arrow walks along bound connectors
      const to = one && e.altKey && !e.shiftKey && C.walk(elements, one.id, dx, dy);
      if (to) { select([to.id]); if (sx(to.x) < 0 || sy(to.y) < 0 || sx(to.x + to.w) > W || sy(to.y + to.h) > H) fly({ ...cam, ...C.centre(to) }, 220); }
      else { const by = (e.shiftKey ? 10 : stepNow() ? stepNow() * cam.z : 1) / cam.z, set = C.carried(elements, selected); commit(elements.map(x => set.has(x.id) ? C.translate(x, dx * by, dy * by) : x), 'nudge'); }
    }
  });
  listen(window, 'keyup', e => { if (e.key === ' ') { space = false; canvas.dataset.pan = 'false'; } });

  // ---- clipboard: elements travel as their own data, so they paste into any drawing; text can become a diagram ----
  const typing = e => !here(e) || !!e.target.closest?.('input,textarea,[contenteditable]');
  listen(document, 'copy', e => { const list = chosen(); if (typing(e) || !list.length) return; e.preventDefault(); memClip = list; e.clipboardData.setData('application/x-epoch-draw', JSON.stringify(list)); e.clipboardData.setData('text/plain', list.map(x => x.text).filter(Boolean).join('\n')); });
  listen(document, 'cut', e => { const list = chosen(); if (typing(e) || !list.length) return; e.preventDefault(); memClip = list; e.clipboardData.setData('application/x-epoch-draw', JSON.stringify(list)); e.clipboardData.setData('text/plain', list.map(x => x.text).filter(Boolean).join('\n')); remove(); });
  const middle = () => ({ x: cam.x, y: cam.y });
  async function addImageFile(file, at) {
    const r = await api.imageAdd(id, new Uint8Array(await file.arrayBuffer())).catch(() => null);
    if (!r?.ok) { status.textContent = r?.message || 'Image could not be added'; return; }
    const img = image(r.reference), put = () => { const k = kNow(), s = Math.min(1, 480 / Math.max(img.naturalWidth, img.naturalHeight)) * k, w = img.naturalWidth * s, h = img.naturalHeight * s, c = at || middle(); place([{ ...fresh('image'), x: c.x - w / 2, y: c.y - h / 2, w, h, ref: r.reference }]); };
    if (img.complete && img.naturalWidth) put(); else img.addEventListener('load', put, { once: true });
  }
  listen(document, 'paste', async e => {
    if (typing(e)) return;
    const data = e.clipboardData, file = [...data?.files || []].find(f => /^image\//.test(f.type)), own = data?.getData('application/x-epoch-draw') || data?.getData('application/x-dot-draw'), text = data?.getData('text/plain');
    if (!file && !own && !text) return; e.preventDefault();
    if (file) { await addImageFile(file); return; }
    if (own) { try { pasteElements(JSON.parse(own)); } catch {} return; }
    const trimmed = text.trim();
    if (trimmed.startsWith('{') && /"type"\s*:\s*"excalidraw/.test(trimmed)) { if (importExcalidraw(trimmed)) return; }
    const k = kNow(), c = middle();
    const mm = C.mermaid(text);
    if (mm) { const list = C.mermaidElements(mm, style, k, { x: 0, y: 0 }, measure), b = C.union(list); place(list.map(x => C.translate(x, c.x - b.x - b.w / 2, c.y - b.y - b.h / 2))); return; }
    if (/^\s*(?:```mermaid\s|(?:classDiagram|stateDiagram|gantt|pie|journey|gitGraph|mindmap|timeline|quadrantChart|requirementDiagram)\b)/i.test(text)) { status.textContent='Only flowchart, sequence and ER diagrams';return; }
    const graph = C.flow(text);
    if (graph) { const list = C.flowElements(graph, style, k, { x: 0, y: 0 }, measure), b = C.union(list); place(list.map(x => C.translate(x, c.x - b.w / 2, c.y - b.h / 2))); }
    else { const body = text.slice(0, C.LIMITS.text).replace(/\s+$/, ''); if (!body) return; const size = style.size * k, box = C.textBox(body, size, 0, false, measFor(style.font)); place([{ ...fresh('text'), x: c.x - box.w / 2, y: c.y - box.h / 2, w: box.w, h: box.h, text: body, size }]); }
  });
  // §310: drag-and-drop .excalidraw / .json or image files onto the canvas
  function placeCards(cards, at) {
    const k = kNow();
    place(cards.map((card, i) => C.element({ ...fresh('card'), x: at.x + i * 256 * k, y: at.y, w: 240 * k, h: (card.shot ? 210 : 110) * k, card })));
  }
  if (page && api.onCardDrop) off.push(api.onCardDrop(msg => {
    root.classList.toggle('draw-drop', !!msg.hover);
    if (msg.id === id && msg.cards) {
      const box = canvas.getBoundingClientRect();
      placeCards(msg.cards, { x: wx(msg.x - box.left), y: wy(msg.y - box.top) });
    }
  }));
  const droppable = data => ['Files', 'text/uri-list', 'text/plain'].some(type => data?.types.includes(type));
  let dropDepth = 0;
  listen(root, 'dragenter', e => { if (!droppable(e.dataTransfer)) return; e.preventDefault(); dropDepth++; root.classList.add('draw-drop'); });
  listen(root, 'dragover', e => { if (!droppable(e.dataTransfer)) return; e.preventDefault(); e.dataTransfer.dropEffect = 'copy'; });
  listen(root, 'dragleave', () => { dropDepth = Math.max(0, dropDepth - 1); if (!dropDepth) root.classList.remove('draw-drop'); });
  listen(root, 'drop', async e => {
    dropDepth = 0; root.classList.remove('draw-drop');
    const files = [...e.dataTransfer?.files || []]; if (!droppable(e.dataTransfer)) return;
    e.preventDefault(); sizeNow();
    const box = canvas.getBoundingClientRect(), at = { x: wx(e.clientX - box.left), y: wy(e.clientY - box.top) };
    if (!files.length) {
      const data = e.dataTransfer, plain = data.getData('text/plain').trim();
      const uri = data.getData('text/uri-list') || (/^[a-z][a-z0-9+.-]*:/i.test(plain) ? plain : '');
      if (uri) {
        const urls = uri.split(/\r?\n/).map(s => s.trim()).filter(url => C.validLink(url) && /^http/i.test(url));
        const parsed = new DOMParser().parseFromString('<template></template>', 'text/html');
        parsed.querySelector('template').innerHTML = data.getData('text/html');
        const links = [...parsed.querySelector('template').content.querySelectorAll('a')];
        placeCards(urls.map(url => ({ kind: 'link', url, title: (links.find(a => a.getAttribute('href') === url)?.textContent.trim() || new URL(url).host).slice(0, 200) })), at);
      } else if (plain) {
        const text = plain.slice(0, C.LIMITS.text), size = style.size * kNow(), box = C.textBox(text, size, 0, false, measFor(style.font));
        place([{ ...fresh('text'), ...at, w: box.w, h: box.h, size, text }]);
      }
      return;
    }
    for (const f of files) {
      if (/^image\//.test(f.type)) await addImageFile(f, at);
      else if (/\.(excalidraw|json)$/i.test(f.name) || f.type === 'application/json') { try { importExcalidraw(await f.text(), at); } catch {} }
    }
  });

  // ---- find: every piece of text on the canvas, one Enter apart ----
  const findInput = el('input', 'draw-find-input'), findCount = el('span', 'draw-find-count'); findInput.setAttribute('aria-label', 'Find'); findInput.maxLength = 200; finder.append(findInput, findCount);
  function goTo(e) { sizeNow(); const size = (e.size || 16 * C.K(e)), b = { x: e.x - e.w * .5, y: e.y - e.h * .5, w: e.w * 2, h: e.h * 2 }; fly(C.fit(b, W, H, .8, 24 / size)); select([e.id]); }
  function search(next) {
    const q = findInput.value.trim().toLowerCase(); hits = q ? elements.filter(e => e.text && e.text.toLowerCase().includes(q)) : [];
    hitAt = hits.length ? (next ? (hitAt + next + hits.length) % hits.length : 0) : 0; findCount.textContent = q ? (hits.length ? hitAt + 1 + '/' + hits.length : '0') : '';
    if (hits.length) goTo(hits[hitAt]);
  }
  function openFind() { finder.hidden = false; findInput.focus(); findInput.select(); }
  function closeFind() { finder.hidden = true; findInput.value = ''; findCount.textContent = ''; hits = []; canvas.focus(); }
  findInput.oninput = () => search(0);
  findInput.onkeydown = e => { e.stopPropagation(); if (e.key === 'Enter') { e.preventDefault(); search(e.shiftKey ? -1 : 1); } else if (e.key === 'Escape') { e.preventDefault(); closeFind(); } };

  const sized2 = new ResizeObserver(() => { W = canvas.clientWidth || 1; H = canvas.clientHeight || 1; if (home && W > 200 && H > 240) { home = false; if (elements.length) { const b = C.union(elements); cam = C.fit(b, W, H, .8, 1 / Math.min(...elements.map(C.K))); } showZoom(); } draw(); }); sized2.observe(canvas);
  const themed = new MutationObserver(() => { repaper(); paintContext(); paintInspector(); draw(); }); themed.observe(document.documentElement, { attributes: true, attributeFilter: ['data-epoch-theme'] });
  document.fonts?.ready.then(() => { repaper(); for (const e of elements) cache.delete(e); draw(); });
  const state = () => (sizeNow(), { tool, toolLock, editing: !!editing, presenting: !!present, zoom: cam.z, camera: { ...cam }, paper, grid, cover, count: elements.length, selected: [...selected], crumbs: crumbs().map(C.nameOf), draft: !draftBar.hidden });
  async function dispose() { const ok = await leave(); if (!ok) return false; for (const fn of off.splice(0)) fn(); observer.disconnect(); sized2.disconnect(); themed.disconnect(); cancelAnimationFrame(frame); boards.delete(id); root.replaceChildren(); return true; }
  canvas.dataset.tool = 'select'; paintBar(); showZoom(); draw(); if (page) canvas.focus();
  if (page && location.hash) { home = false; follow('epoch://draw/' + id + location.hash); }
  return { flush: leave, dispose, state, focus: () => canvas.focus() };
}
window.EpochDrawBoard = { mount };
// epoch://draw itself: the whole page is one board.
const root = document.getElementById('drawPage');
if (root && window.epochDraw) {
  const id = new URLSearchParams(location.search).get('id') || 'ca11ab1e00000000';
  mount(root, window.epochDraw, id, { page: true }).then(board => { window.EpochDraw = board; window.__drawReady = true; });
}
})();
