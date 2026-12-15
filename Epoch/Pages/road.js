/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
document.body.innerHTML = "<canvas id=\"art\" aria-hidden=\"true\"></canvas>\n<canvas id=\"glow\" aria-hidden=\"true\"></canvas>\n<canvas id=\"bloom\" aria-hidden=\"true\"></canvas>\n<div class=\"chrome\">\n  <header class=\"topbar\">\n    <div class=\"lights\" aria-hidden=\"true\"><i></i><i></i><i></i></div>\n    <div class=\"nav\"><button id=\"back\" aria-label=\"Back to road\">\u2039</button><button id=\"forward\" aria-label=\"Visit last dashboard\">\u203a</button></div>\n    <label class=\"url\"><span class=\"led\" aria-hidden=\"true\"></span><input id=\"url\" value=\"epoch://home\" aria-label=\"Address\" spellcheck=\"false\" autocomplete=\"off\"></label>\n    <div class=\"spacer\"></div>\n  </header>\n  <div class=\"term\">\n    <span class=\"prompt\" aria-hidden=\"true\">\u203a</span>\n    <input id=\"cmd\" placeholder=\"type / for commands\" aria-label=\"Command\" autocomplete=\"off\" spellcheck=\"false\"\n           role=\"combobox\" aria-autocomplete=\"list\" aria-controls=\"menu\" aria-expanded=\"false\">\n    <kbd aria-hidden=\"true\">/</kbd>\n    <ul id=\"menu\" role=\"listbox\" aria-label=\"Commands\" hidden></ul>\n  </div>\n  <div id=\"echo\" class=\"echo\" aria-live=\"polite\"></div>\n</div>\n<main id=\"dash\" class=\"dash\" aria-labelledby=\"dashName\" hidden inert>\n  <section>\n    <div class=\"clock\" id=\"clock\" aria-label=\"Current time\"></div>\n    <div class=\"meta\"><b id=\"dashName\"></b><span id=\"date\"></span><span>your space, at your pace</span></div>\n  </section>\n  <div></div>\n  <section class=\"widgets\" id=\"widgets\" aria-label=\"Dashboard shortcuts\"></section>\n</main>\n<footer class=\"hud\">\n  <div><div id=\"location\" class=\"location\">/home</div><div id=\"hint\" class=\"hint\">cruising \u00b7 / to navigate \u00b7 /tweak to tune</div></div>\n  <div class=\"preview\" aria-label=\"Scene preview controls\">\n    <label for=\"time\">time<select id=\"time\"><option value=\"auto\">auto</option><option>day</option><option>dusk</option><option>night</option></select></label>\n    <label for=\"weather\">weather<select id=\"weather\"><option>clear</option><option>rain</option><option>fog</option><option>snow</option></select></label>\n  </div>\n</footer>\n<aside id=\"tweak\" hidden aria-label=\"Road controls\">\n  <h2>road controls <button id=\"closeTweak\" aria-label=\"Close road controls\">\u2715</button></h2>\n  <div class=\"row\"><label for=\"speed\">animation speed <span id=\"speedV\">1\u00d7</span></label><input id=\"speed\" type=\"range\" min=\"0.5\" max=\"2\" step=\"0.1\" value=\"1\"></div>\n  <label class=\"check\"><input id=\"force\" type=\"checkbox\">force full version on repeat</label>\n  <button id=\"replay\" class=\"action\">\u21bb replay last \u00b7 /work</button>\n  <div class=\"row\"><label for=\"depth\">parallax depth <span id=\"depthV\">1.0\u00d7</span></label><input id=\"depth\" type=\"range\" min=\"0\" max=\"1.5\" step=\"0.1\" value=\"1\"></div>\n  <div class=\"row\"><label for=\"spacing\">dot size <span id=\"spacingV\">1.0\u00d7</span></label><input id=\"spacing\" type=\"range\" min=\"0.6\" max=\"1.6\" step=\"0.1\" value=\"1\"></div>\n  <div class=\"row\"><span class=\"hint\">accent</span><div class=\"swatches\" id=\"swatches\" role=\"group\" aria-label=\"Accent colour\"></div></div>\n  <div class=\"hint\" id=\"motionNote\">any click or key skips a transition</div>\n</aside>\n";
const $ = s => document.querySelector(s);
const TAU = Math.PI * 2;
const DASHBOARDS = [{ name: 'work', type: 'tower' }, { name: 'personal', type: 'house' }, { name: 'studio', type: 'studio' }];
const ACCENTS = ['#ff6a2b', '#6dff8b', '#7cc8ff', '#f2efe8'];
const S = { dot: 1, depth: 1, accent: ACCENTS[0], speed: 1, force: false, time: 'auto', weather: 'clear', car: 'retro', pull: 'wave' };
const R = { mode: 'home', phase: 0, pace: 1, zb: 32, door: 0, sign: 1, rise: 1, vanish: 0, brake: 0, flash: 0, dash: 0, scene: 1 };
const motion = matchMedia('(prefers-reduced-motion: reduce)');
const still = new URLSearchParams(location.search).get('motion') === 'still';
let reduce = still || motion.matches, W = 0, H = 0, DK = 1, dpr = 1, palette = [], P;
let anim = null, active = null, last = 'work', prev = performance.now(), T = 0, dirty = true, todFade = 0;
let frameId = 0, delay = 0, ticker = 0, away = false;
const cur = { x: 0, y: 0, k: 0, tx: 0, ty: 0, tk: 0, moved: 0, left: -1e9 }; // eased cursor: position, how strongly it pulls, when it last moved / left
const par = { x: 0, y: 0 }, pv = { x: 0, y: 0 }; // eased parallax, -1..1, from the cursor or a slow idle drift, and its velocity
const visited = new Set();
const art = $('#art'), glow = $('#glow'), ctx = art.getContext('2d'), gctx = glow.getContext('2d'), bloom = $('#bloom'), bctx = bloom.getContext('2d');

const clamp = (n, a = 0, b = 1) => Math.max(a, Math.min(b, n));
const smooth = n => { n = clamp(n); return n * n * (3 - 2 * n); };
const lerp = (a, b, t) => a + (b - a) * t;
const hash = n => { n = Math.sin(n * 127.1) * 43758.5453; return n - Math.floor(n); };
const mod = (n, d) => ((n % d) + d) % d;
function noise1(x) { const i = Math.floor(x), f = x - i, u = f * f * (3 - 2 * f); return hash(i) * (1 - u) + hash(i + 1) * u; }
const echo = text => $('#echo').textContent = text;

// ---------- dots ----------
const dots = Array.from({ length: 32 }, () => []); // 8 brightness levels × 4 tints: deep, accent, warm, white-hot
function put(x, y, r, v, tint = 1) {
  if (tint === true) tint = 3; else if (!(tint >= 0)) tint = 1;
  if (r < .45 || v < .05 || x < -8 || y < -8 || x > W + 8 || y > H + 8) return;
  const vx = x / W - .5, vy = y / H - .45, vig = 1 - clamp((vx * vx * 1.2 + vy * vy * 1.6) * 1.15, 0, .6); // vignette draws the eye to the sun
  dots[Math.min(7, (Math.min(1, v * vig) * 8) | 0) * 4 + clamp(Math.round(tint), 0, 3)].push(x, y, r * S.dot * (.8 + .2 * vig));
}
const half = t => Math.sqrt(clamp(t)); // halftone: tone sets the dot's area

// ---------- flat layers: an id map says which layer owns each spot, each layer fills its own spots with its own dot pattern ----------
const LY = { sky: 0, sun: 1, far: 2, near: 3, ground: 4, road: 5, bld: 6, car: 7, butte: 8, cloud: 9, prop: 10, fg: 11 }, CELL = 3, IDK = 20;
console.assert(Math.max(...Object.values(LY)) * IDK <= 255, 'layer ids must fit one colour channel');
const RANK = [0, 1, 3, 5, 6, 6, 7, 8, 4, 2, 7, 9]; // paper order of each layer id, far to near
const CUT = [0, 0, 1, 1, 0, 0, 0, 0, 1, 1, 0, 0]; // the sheets that leave a thin black cut in whatever lies behind them
const idc = document.createElement('canvas'), ig = idc.getContext('2d', { willReadFrequently: true });
let ids = new Uint8ClampedArray(4), iw = 1, ih = 1;
function idAt(x, y) { const cx = (x / CELL) | 0, cy = (y / CELL) | 0; return cx < 0 || cy < 0 || cx >= iw || cy >= ih ? -1 : Math.round(ids[(cy * iw + cx) * 4] / IDK); }
const cuts = (me, o) => CUT[o] === 1 && RANK[o] > RANK[me];
const behind = (o, me) => o >= 0 && o !== LY.cloud && RANK[o] < RANK[me]; // an anti-aliased prop/butte edge decodes as cloud, so cloud never counts as an edge
const gap = (me, x, y, k) => cuts(me, idAt(x, y + k)) || cuts(me, idAt(x - k, y)) || cuts(me, idAt(x + k, y)); // cut-paper: dots stop short of a nearer sheet

let HZ = 0, VX = 0, GH = 0, ROAD = 0, U = 0; // horizon, vanishing x, ground height, road half-width (world), unit
const PAL = { // mesa [rim, body] · butte [body, cliff, cap] · ridge [body, crest] · edge: road edges · prop: rim of props · fg [body, rim]
  day:   { top: .02, hz: .5, glow: .5, ground: .13, road: .05, sheen: .4, warm: .45, mesa: [.45, .36], butte: [.24, .5, .4], ridge: [.12, .35], edge: .4, prop: .35, fg: [0, .25] },
  dusk:  { top: .01, hz: .48, glow: .85, ground: .15, road: .05, sheen: .6, warm: 1.3, mesa: [.45, .3], butte: [.15, .6, .45], ridge: [.06, .4], edge: .4, prop: .4, fg: [0, .25] },
  night: { top: 0, hz: .08, glow: .12, ground: .045, road: .02, sheen: .1, warm: .2, mesa: [.12, 0], butte: [0, .15, 0], ridge: [0, .1], edge: .18, prop: 0, fg: [0, 0] },
};
const night = () => tod === 'night';
function sun() { // the moon rides above the first pole's crossarm and the day sun above the right butte's cap, so nothing ever crosses either disc
  const dusk = tod === 'dusk', m = Math.min(W, H * 1.6), bar = document.body.classList.contains('embed') ? 0 : 114 / DK; // bar: just under the command box
  return night() ? { x: W * .17, y: Math.min(H * .29, HZ - GH / POLES[0][0] - m * .045 - 18), r: m * .045 }
    : dusk ? { x: VX, y: HZ - m * .025, r: m * .11 } : { x: W * .74, y: Math.max(bar + m * .055, Math.min(H * .32, HZ - H * .23 - m * .055 - 12)), r: m * .055 };
}
const ridge = x => { // the near ridge: low in the middle, so the sun sits in the pass
  const u = x / W, valley = .12 + .88 * Math.min(1, Math.abs(u - .5) * 2.3) ** 1.4;
  return HZ - H * (.005 + .1 * valley * (.6 * noise1(u * 8 + 11) + .4 * noise1(u * 21 + 3)));
};
const MESA = [[0, .075], [.05, .075], [.065, .05], [.17, .05], [.185, .085], [.33, .085], [.345, .045], [.43, .045], [.445, .025], [.555, .025], [.57, .04], [.64, .04],
  [.655, .095], [.79, .095], [.805, .06], [.9, .06], [.915, .08], [1, .08]]; // far mesa skyline [x/W, height/H]; the .025 step crops the sun's base
const BUTTES = [[[.12, 0], [.165, .085], [.18, .19], [.31, .19], [.32, .085], [.36, 0]], [[.64, 0], [.665, .1], [.675, .23], [.715, .23], [.725, .1], [.76, 0]]];
// ground is a flat plane: depth z maps to a row on screen, nearer rows spread apart
const rowY = z => HZ + GH / z, rowX = (X, z) => VX + X * GH / z;
let KX = 56, KY = 12; // parallax travel at depth 1 in px, set each frame from the width and the /tweak depth
const shift = d => [-par.x * KX * d, -par.y * KY * d]; // a window anchored at infinity: nearer layers slide further
const gDepth = y => .3 + .7 * clamp((y - HZ) / GH); // the horizon row moves with the near ridge, so its foot never slips
const planeShift = y => -par.x * KX * gDepth(y); // the ground skews: near rows slide more, and no row moves vertically
function sunAt() { const s = sun(), [ox, oy] = shift(.02); return { x: s.x + ox, y: s.y + oy, r: s.r }; }
CARS.classic = { // each car style: a silhouette path and a tone for every grid dot inside it
  label: 'Classic', width: .165, aspect: .72, lights: [[-.44, .47], [.44, .47]],
  path(g, X, Y) {
    g.beginPath();
    g.moveTo(X(-.49), Y(.12)); g.lineTo(X(.49), Y(.12));
    g.quadraticCurveTo(X(.555), Y(.14), X(.555), Y(.27)); g.lineTo(X(.555), Y(.42));
    g.quadraticCurveTo(X(.555), Y(.5), X(.47), Y(.535)); g.lineTo(X(.37), Y(.565));
    g.quadraticCurveTo(X(.335), Y(.76), X(.27), Y(.9)); g.quadraticCurveTo(X(0), Y(.955), X(-.27), Y(.9));
    g.quadraticCurveTo(X(-.335), Y(.76), X(-.37), Y(.565)); g.lineTo(X(-.47), Y(.535));
    g.quadraticCurveTo(X(-.555), Y(.5), X(-.555), Y(.42)); g.lineTo(X(-.555), Y(.27));
    g.quadraticCurveTo(X(-.555), Y(.14), X(-.49), Y(.12)); g.closePath();
    g.rect(X(-.5), Y(.13), X(-.34) - X(-.5), Y(0) - Y(.13)); g.rect(X(.34), Y(.13), X(.5) - X(.34), Y(0) - Y(.13)); // tyres
  },
  tone(fx, fy, edge, { night: n, brake }) {
    if (fy > .41 && fy < .53 && Math.abs(fx) > .34) return [1, true]; // tail lights
    if (fy > .43 && fy < .5) return [.28 + brake * .7, brake > .5]; // light bar
    if (fy > .27 && fy < .34 && Math.abs(fx) < .1) return [.36];
    if (fy > .6 && fy < .88 && Math.abs(fx + (fy - .6) * .5 - .02) < .05) return [n ? .2 : .55]; // glare across the rear glass
    if (edge) return [n ? .3 : .62]; // rim light traces the silhouette
    if (fy > .84) return [n ? .04 : .15]; // roof catching the sky
    return [.02];
  },
};
const Q = new URLSearchParams(location.search);
if (Q.has('car')) S.car = Q.get('car'); if (Q.has('pull')) S.pull = Q.get('pull');
if (Object.hasOwn(PAL, Q.get('time')) || Q.get('time') === 'auto') S.time = Q.get('time'); // an unknown time would leave the palette undefined
document.body.classList.add('embed'); // Epoch Next: the browser's own frame replaces the prototype's mock bar and prompt
const carStyle = () => Object.hasOwn(CARS, S.car) ? CARS[S.car] : CARS.classic;
function car() { const st = carStyle(), w = Math.min(W * st.width, H * st.width * 2.3, .6 * GH / st.aspect), h = w * st.aspect, y = H - GH * .12; return { x: VX + w * .3 + planeShift(y), y, w, h }; }
function carPath(g, c) { carStyle().path(g, f => c.x + f * c.w, f => c.y - f * c.h); }
const BT = { tower: { w: 6, h: 8, cols: 4, rows: 5 }, house: { w: 7, h: 3.6, roof: 2.2, cols: 2, rows: 1 }, studio: { w: 9, h: 4.2, saw: 1, cols: 5, rows: 2 } };
function bldGeo() { // the destination stands where the road meets the sky, growing as we near it
  if (!active) return null;
  const t = BT[active.type], k = GH / R.zb * .32, y = rowY(R.zb), x = VX + planeShift(y);
  return { t, x, y, k, w: t.w * k, h: t.h * k * R.rise };
}
function bldPath(g, b) {
  g.beginPath(); g.rect(b.x - b.w / 2, b.y - b.h, b.w, b.h);
  if (b.t.roof) { g.moveTo(b.x - b.w / 2 - b.k * .4, b.y - b.h); g.lineTo(b.x, b.y - b.h - b.t.roof * b.k * R.rise); g.lineTo(b.x + b.w / 2 + b.k * .4, b.y - b.h); g.closePath(); }
  if (b.t.saw) for (let i = 0; i < 3; i++) { const x0 = b.x - b.w / 2 + i * b.w / 3; g.moveTo(x0, b.y - b.h); g.lineTo(x0 + b.w / 3, b.y - b.h - b.t.saw * b.k * R.rise); g.lineTo(x0 + b.w / 3, b.y - b.h); g.closePath(); }
}
function paintIds() {
  ig.setTransform(1, 0, 0, 1, 0, 0); ig.fillStyle = '#000'; ig.fillRect(0, 0, iw, ih); ig.setTransform(1 / CELL, 0, 0, 1 / CELL, 0, 0);
  ig.lineCap = ig.lineJoin = 'round';
  const id = n => ig.fillStyle = ig.strokeStyle = `rgb(${n * IDK},0,0)`, s = sunAt();
  id(LY.sun); ig.beginPath(); ig.arc(s.x, s.y, s.r, 0, TAU); ig.fill();
  id(LY.cloud); for (const c of clouds()) { ig.beginPath(); ig.ellipse(c.x, c.y, c.w / 2, c.h / 2, 0, 0, TAU); ig.fill(); } // lens-shaped, so the strips taper instead of ending square
  let [ox, oy] = shift(.07); id(LY.far); ig.beginPath(); ig.moveTo(-9, HZ + 30); ig.lineTo(-9, HZ - MESA[0][1] * H + oy);
  for (const [u, h] of MESA) ig.lineTo(u * W + ox, HZ - h * H + oy);
  ig.lineTo(W + 9, HZ - MESA.at(-1)[1] * H + oy); ig.lineTo(W + 9, HZ + 30); ig.fill();
  [ox, oy] = shift(.16); id(LY.butte); ig.beginPath();
  for (const b of BUTTES) { ig.moveTo(b[0][0] * W + ox, HZ + 30); for (const [u, h] of b) ig.lineTo(u * W + ox, HZ - h * H + oy); ig.lineTo(b.at(-1)[0] * W + ox, HZ + 30); }
  ig.fill();
  [ox, oy] = shift(.3); id(LY.near); ig.beginPath(); ig.moveTo(-9, HZ + 30);
  for (let x = -6; x <= W + 6; x += 6) ig.lineTo(x, ridge(x - ox) + oy);
  ig.lineTo(W + 9, HZ + 30); ig.fill();
  id(LY.ground); ig.fillRect(0, HZ, W, H - HZ);
  id(LY.road); ig.beginPath(); ig.moveTo(VX + planeShift(HZ) - 2, HZ); ig.lineTo(VX + planeShift(HZ) + 2, HZ);
  ig.lineTo(rowX(ROAD, 1) + planeShift(H), H); ig.lineTo(rowX(-ROAD, 1) + planeShift(H), H); ig.closePath(); ig.fill();
  pass = 'ids'; id(LY.prop); birds(); groundProps();
  const b = bldGeo(); if (b && R.vanish < 1) { id(LY.bld); bldPath(ig, b); ig.fill(); }
  id(LY.car); carPath(ig, car()); ig.fill();
  id(LY.fg); fgProps();
  ids = ig.getImageData(0, 0, iw, ih).data;
}
function lattice(g, ox, oy, y0, y1, fn, x0 = 0, x1 = W) { // a hex grid of dots that moves with its layer, inside a box
  for (let j = Math.floor((y0 - oy) / g); ; j++) {
    const y = j * g + oy; if (y > y1) break;
    const rowOx = ox + mod(j, 2) * g / 2;
    for (let x = x0 + mod(rowOx - x0, g) - g; x < x1 + g; x += g) fn(x, y, j);
  }
}

// ---------- props: laid out once per frame, drawn twice: as knockouts in the id map, then as their own dots ----------
let pass = 'ids';
function ko(pts, w, closed = false) { // a black gutter 6px wider than the stroke, so a thin prop reads against anything
  if (pass !== 'ids') return;
  ig.lineWidth = w + 6; ig.beginPath(); pts.forEach(([x, y], i) => i ? ig.lineTo(x, y) : ig.moveTo(x, y));
  if (closed) { ig.closePath(); ig.fill(); } ig.stroke();
}
function run(x0, y0, x1, y1, g, r, t, tint = 1, fade = 0) { // dots every ~g px along a segment, both ends included
  if (pass !== 'dots' || t <= 0) return;
  const n = Math.max(1, Math.round(Math.hypot(x1 - x0, y1 - y0) / g));
  for (let i = 0; i <= n; i++) put(lerp(x0, x1, i / n), lerp(y0, y1, i / n), r, (.55 + .45 * t) * (1 - fade * i / n), tint);
}
function rim(x0, y0, x1, y1, w, g, r, t) { // the one lit edge of a stroke: the side facing the sun (or moon)
  const L = Math.hypot(x1 - x0, y1 - y0) || 1, sx = sunAt().x; let nx = (y0 - y1) / L, ny = (x1 - x0) / L;
  if (nx * (sx - x0) < 0) { nx = -nx; ny = -ny; }
  run(x0 + nx * w / 2, y0 + ny * w / 2, x1 + nx * w / 2, y1 + ny * w / 2, g, r, t);
}
function wire(x0, y0, x1, y1, s, t) { // a span sagging s px: a 6px knockout holding one fine dotted line
  const cx = (x0 + x1) / 2, cy = (y0 + y1) / 2 + 2 * s;
  if (pass === 'ids') { ig.lineWidth = 6; ig.beginPath(); ig.moveTo(x0, y0); ig.quadraticCurveTo(cx, cy, x1, y1); ig.stroke(); return; }
  if (t <= 0) return;
  const n = Math.round(Math.hypot(x1 - x0, y1 - y0) / 5);
  for (let i = 0; i < n; i++) { const f = i / n, a = (1 - f) ** 2, b = 2 * f * (1 - f), c = f * f; put(a * x0 + b * cx + c * x1, a * y0 + b * cy + c * y1, 1, .55 + .45 * t, 1); }
}
const JT = [[[0, 0], [0, .55]], [[0, .55], [-.1, .72], [-.13, .95]], [[0, .55], [-.01, .8], [-.02, 1]], [[0, .55], [.1, .7], [.12, .91]]]; // trunk and three arms, [x, y] × height
function joshua(x, y, h, t) { // a dark Joshua tree: forked trunk, sun-side rim, a fan of leaf spikes at each tip
  JT.forEach((path, i) => {
    const w = (i ? .025 : .045) * h, pts = path.map(([a, b]) => [x + a * h, y - b * h]);
    ko(pts, w); for (let k = 1; k < pts.length; k++) rim(...pts[k - 1], ...pts[k], w, 6, 1.8, t);
    if (!i) return;
    const [ex, ey] = pts.at(-1), [px, py] = pts.at(-2), a0 = Math.atan2(ey - py, ex - px);
    for (let s = 0; s < 6; s++) { // six spikes over 60°, staggered in length so the tips stay ragged
      const a = a0 + (s / 5 - .5) * Math.PI / 3, L = .065 * h * [.7, 1, .55, .9, .65, .85][(s + i) % 6], dx = Math.cos(a), dy = Math.sin(a);
      ko([[ex, ey], [ex + dx * L, ey + dy * L]], 2);
      if (pass === 'dots' && t > 0) for (let d = L; d > L / 3; d -= 6) put(ex + dx * d, ey + dy * d, 1.8, .55 + .45 * t, 1);
    }
  });
}
const POLES = [[1.5, 1], [2.65, 1], [3.5, .85], [4.5, 1], [5.5, 1]]; // telephone poles at X -3, 2 units tall: [z, crossarm scale]
function groundProps() { // rigid props standing on the plane, each moved by its base row
  const t = P.prop, rest = sun(), s = sunAt(), ends = [];
  for (const [z, a] of POLES) {
    const u = GH / z, y = rowY(z), top = y - 2 * u, w = Math.max(3, .07 * u), r = .8 + 1.6 / z;
    const arm = Math.max(0, Math.min(.25 * u * a, Math.hypot(rowX(-3, z) - rest.x, top - rest.y) - rest.r - 32)); // the line stops 32px short of the sun
    let x = rowX(-3, z) + planeShift(y); if (tod === 'dusk') x = Math.min(x, s.x - s.r - Math.max(arm, w / 2) - 8); // at full parallax on wide screens a far pole lags its row a few px rather than step into the setting sun
    ko([[x, y], [x, top]], w); rim(x, y, x, top, w, 5, r, t);
    if (arm > 2) { ko([[x - arm, top], [x + arm, top]], w * .6); run(x - arm, top - w * .3, x + arm, top - w * .3, 5, r, t); }
    ends.push([x - arm, x + arm, top]);
  }
  const sag = .07 * (1 + (reduce ? 0 : .04 * Math.sin(T * .94)));
  for (let i = 1; i < ends.length; i++) for (const e of [0, 1]) wire(ends[i - 1][e], ends[i - 1][2], ends[i][e], ends[i][2], Math.hypot(ends[i][e] - ends[i - 1][e], ends[i][2] - ends[i - 1][2]) * sag, t);
  for (const e of [0, 1]) { // past the last pole the wires fade toward the vanishing point
    const x = ends.at(-1)[e], y = ends.at(-1)[2], d = Math.hypot(VX - x, HZ - y), len = clamp(Math.hypot(x - rest.x, y - rest.y) - rest.r - 32, 0, 24);
    if (len > 3) { const x1 = x + (VX - x) / d * len, y1 = y + (HZ - y) / d * len; ko([[x, y], [x1, y1]], 0); run(x, y, x1, y1, 5, 1, t, 1, 1); }
  }
  const ty = rowY(4); joshua(rowX(-7, 4) + planeShift(ty), ty, 1.8 * GH / 4, t); // tall enough that its crown crosses the far skyline instead of resting on it
  const bz = 3.6, bu = GH / bz, by = rowY(bz), du = .04 * bu, ft = frontTree(), top = by - 1.5 * bu, cy = top - 4.5 * du; // billboard
  const bX = Math.min(5.3 * bu, ft.x - .17 * ft.h - .63 * KX - 17.5 * du - 4 - VX), bx = VX + bX + planeShift(by); // clear of the front tree's arm at any parallax
  bbBox = bX > 3.5 * bu ? [bx - 17.5 * du, cy - 4.5 * du, bx + 17.5 * du, cy + 4.5 * du] : null; if (!bbBox) return; // narrow windows have no room for it beside the road
  for (const lx of [-.5, .5]) { ko([[bx + lx * bu, by], [bx + lx * bu, top]], 5); rim(bx + lx * bu, by, bx + lx * bu, top, 5, 5, 1.3, t); }
  ko([[bx - 17.5 * du, cy - 4.5 * du], [bx + 17.5 * du, cy - 4.5 * du], [bx + 17.5 * du, cy + 4.5 * du], [bx - 17.5 * du, cy + 4.5 * du]], 0, true);
  if (pass === 'dots' && !active) for (let j = -1; j <= 7; j++) for (let i = -3; i <= 31; i++) { // "EPOCH" in 5×7 letters inside a one-dot border; dark during arrivals so it never reads with the destination's name
    const ch = 'EPOCH'[Math.floor(i / 6)], lit = !!ch && i % 6 < 5 && j >= 0 && j < 7 && FONT[ch][j * 5 + i % 6] === '1', edge = i === -3 || i === 31 || j === -1 || j === 7;
    const x = bx + (i - 14) * du, y = cy + (j - 3) * du;
    if (tod === 'day') { if (!lit) put(x, y, .43 * du * Math.sqrt(.3), .36, 2); } // a light panel with the letters knocked out
    else if (lit) put(x, y, .43 * du * Math.sqrt(night() ? .5 : .4), night() ? .8 : .72, night() ? 2 : 1); // warm at night, under the tail lights; at dusk it waits to be found
    else if (edge && t > 0 && (i + j) % 2) put(x, y, .43 * du * Math.sqrt(t), .55 + .45 * t, 1); // a sparse border, so the panel stays secondary
  }
}
const BUMPS = [[1090, 50, 642], [1185, 45, 652], [1290, 62, 638]]; // the right bank's rounded tops: [centre x, half width, crest y]
// foreground banks' top edges, px at 1280×760, anchored to a bottom corner; their tops stay above the HUD text and panel even at full parallax
const BANKS = [[0, [[-80, 650], [60, 646], [170, 655], [250, 667], [380, 700], [440, 780]]],
  [1, [[920, 780], ...Array.from({ length: 46 }, (_, i) => { const x = 1000 + i * 8, b = BUMPS.find(([c, hw]) => Math.abs(x - c) < hw); // 6px up, so its rim clears the time/weather panel at full parallax
    return [x, (b ? 664 - (664 - b[2]) * Math.sqrt(1 - ((x - b[0]) / b[1]) ** 2) : 664) - 6]; })]]];
const fgK = () => [clamp(Math.max(Math.min(W / 920, 1), W / 1280), .8, 1.5), Math.max(H / 760, document.body.classList.contains('embed') ? 0 : 1)]; // banks keep their reach down to ~920px wide (clear of the HUD text), then narrow so they never meet over the car; they rise with the height, but never sink below the fixed-size HUD text
function frontTree() { const [kx, ky] = fgK(); return { x: Math.min(W - 45 * kx, W - 12 - 1.12 * KX), y: H - 112 * ky, h: 258 * Math.min(ky, 1.2 * kx) }; } // trunk base at rest: on the right bank, never slid out of frame
function fgProps() { // the nearest sheet: dark banks framing the HUD and a tall Joshua tree, sliding the most
  const [kx, ky] = fgK(), [ox, oy] = shift(1.12), [body, rimT] = P.fg;
  for (const [right, top] of BANKS) {
    const edge = top.map(([x, y]) => [(right ? W + (x - 1280) * kx : x * kx) + ox, H + (y - 760) * ky + oy]);
    right ? edge.push([Math.max(W, edge.at(-1)[0]) + 12, edge.at(-1)[1]]) : edge.unshift([Math.min(0, edge[0][0]) - 12, edge[0][1]]); // past the frame edge at any parallax
    ko([...edge, [edge.at(-1)[0], H + 40], [edge[0][0], H + 40]], 0, true);
    if (pass !== 'dots') continue;
    if (rimT > 0) for (let i = 1, s = 0; i < edge.length; i++) { // a dotted rim along the top edge, every 12px
      const [x0, y0] = edge[i - 1], [x1, y1] = edge[i], L = Math.hypot(x1 - x0, y1 - y0);
      for (; s < L; s += 12) put(lerp(x0, x1, s / L), lerp(y0, y1, s / L) + 3, .43 * 12 * Math.sqrt(rimT), .55 + .45 * rimT, 1);
      s -= L;
    }
    if (body > 0) { const xs = edge.map(p => p[0]), ys = edge.map(p => p[1]);
      lattice(12, ox, oy, Math.min(...ys) + 9, H, (x, y) => { if (idAt(x, y) === LY.fg && idAt(x, y - 9) === LY.fg) put(x, y, .43 * 12 * Math.sqrt(body), .55 + .45 * body, 0); }, Math.max(0, Math.min(...xs)), Math.min(W, Math.max(...xs))); }
  }
  const ft = frontTree(); joshua(ft.x + ox, ft.y + oy, ft.h, P.prop); // planted on the right bank, so its trunk never crosses the HUD panel
}
const FLOCK = [[0, 0], [19, -8], [19, 8], [38, -16], [38, 16]]; // a V of five, leader first, flying right to left
function birds() { // a rare dusk crossing, every 6 minutes, skimming just above the sun
  if (reduce || tod !== 'dusk') return;
  const lead = W + 40 - 18 * mod(T + 100, 360); if (lead < -80) return;
  const [ox, oy] = shift(.2), f = 1.5 * Math.sin(T * TAU * .6), s = sun();
  for (const [bx, by] of FLOCK) {
    const x = lead + bx + ox, y = s.y - s.r - 30 + H * .025 * (.5 - clamp(x / W)) + by + oy;
    for (const [dx, dy] of [[-4, f - 2], [0, 0], [4, f - 2]]) {
      if (pass === 'ids') { ig.beginPath(); ig.arc(x + dx, y + dy, 4.6, 0, TAU); ig.fill(); } else put(x + dx, y + dy, 1.6, .775, 0);
    }
  }
}
function clouds() { // one thin strip high above the sun, drifting on a 7 minute cycle; none at night
  if (night()) return [];
  const K = clamp(W / 1280, .75, 1.5), [ox, oy] = shift(.04), s = sun(), day = tod === 'day'; // dusk: just above the birds' lane, so it stays inside the sun's dotted glow even in tall windows
  return [{ x: W * (day ? .3 : .62) + 80 * K * Math.sin(T * TAU / 420) + ox, y: (day ? H * .27 : s.y - s.r - 80) + oy, w: 520 * K, h: 8, t: .45, tint: 1 }];
}
const TOWN = [[.692, 0, 1.4], [.697, 1, 1.2], [.703, 0, 1.8], [.708, 0, 1.3], [.712, 1, 1.5], [.718, 0, 1.2], [.722, 1, 1.8], [.727, 0, 1.4], [.731, 1, 1.2], [.735, 0, 1.6], [.739, 1, 1.3]]; // [x/W, row, radius]

// ---------- each layer's dot pattern ----------
const fogged = (y, t, tint) => { const f = S.weather === 'fog' ? .75 * Math.exp(-(((y - HZ) / (H * .08)) ** 2)) : 0; return [lerp(t, .16, f), lerp(tint, 1, f)]; }; // fog flattens the tones near the horizon
function skyDots() { // the sky is the back sheet: its lattice never moves
  const n = night(), sn = sunAt();
  lattice(9, 0, 0, 0, HZ + 4, (x, y) => {
    if (idAt(x, y) !== LY.sky || behindSign(x, y)) return;
    if (n && y > H * .17 && y < HZ - H * .14 && hash(Math.round(x / 4.5) * .13 + Math.round(y / 9) * 7.1) > .994) { // pinpoint stars, breathing slowly
      if (!gap(LY.sky, x, y, 5)) put(x, y, 1.3, .5 + .25 * Math.sin(T * (.15 + .25 * hash(x)) + x) ** 2, 3); return;
    }
    const d = Math.hypot(x - sn.x, (y - sn.y) * 1.25) / sn.r, near = Math.exp(-(d - 1) / 1.1) * (d > 1);
    const yh = clamp(y / HZ); // rows just above the frame would give NaN powers
    let t = lerp(P.top, P.hz, yh ** (tod === 'day' ? 2 : 3.2)) + P.glow * .5 * near, tint = .1 + 1.5 * yh ** 1.8 + P.warm * near; // day: the halftone climbs higher, so it reads brighter than dusk
    const g = n ? smooth((y - HZ + H * .3) / (H * .18)) : 0; // night: a crimson afterglow up to the butte caps, so every sheet still cuts out
    if (g) { t += .16 * g; tint = lerp(tint, 0, g); }
    [t, tint] = fogged(y, t, tint);
    let r = 3.9 * half(t ** 1.25);
    if (g && r < 1.3) r = 1.3 * g; // the afterglow shrinks to nothing at its top instead of stopping at a hard edge
    else if (r < 1) return; // the top of the sky falls away to black
    if (gap(LY.sky, x, y, 5)) return;
    put(x, y, r, .55 + .45 * Math.min(1, t), n ? Math.min(tint, 1.4) : tint);
  });
}
function sunDots() { // a plain disc of concentric rings
  const s = sunAt(), n = night(), dusk = tod === 'dusk';
  for (let rr = 0; rr <= s.r; rr += 6.5) {
    const k = Math.max(1, Math.round(TAU * rr / 6.5));
    for (let a = 0; a < k; a++) {
      const x = s.x + Math.cos(a / k * TAU + rr) * rr, y = s.y + Math.sin(a / k * TAU + rr) * rr;
      if (idAt(x, y) !== LY.sun || behindSign(x, y) || gap(LY.sun, x, y, 5)) continue;
      const q = (y - s.y) / s.r; if (dusk && q > .1 && mod(q * 6 + T * .05, 1) < .32) continue; // slices drifting through the lower half of a setting sun
      const mare = n && (Math.hypot(x - s.x + .25 * s.r, y - s.y + .2 * s.r) < .3 * s.r || Math.hypot(x - s.x - .3 * s.r, y - s.y - .25 * s.r) < .2 * s.r); // two round seas
      put(x, y, 2.6, mare ? .45 : 1, n ? (mare ? 1 : 2.4) : rr < s.r * .72 ? 3 : 2); // white-hot core, warm rim
    }
  }
}
function mountainDots() { // three paper sheets, each one ink and pitch, finer and darker the nearer they are; only the sun-facing edge is lit
  const sn = sunAt(), dusk = tod === 'dusk', n = night(), [mr, mb] = P.mesa, [bb, bc, bcap] = P.butte, [rb, rc] = P.ridge;
  const sheet = (me, d, g, y0, x0, x1, tone) => {
    const [ox, oy] = shift(d);
    lattice(g, ox, oy, y0 + oy, HZ, (x, y) => {
      if (idAt(x, y) !== me || behindSign(x, y) || gap(me, x, y, 6)) return;
      const [t, tint, v = .55 + .45 * t] = tone(x, y, behind(idAt(x, y - g * .8), me));
      if (t > .01) put(x, y, .43 * g * Math.sqrt(t), v, tint);
    }, Math.min(x0, x0 + ox), Math.max(x1, x1 + ox)); // the box covers the frame edge too, so no empty strip opens as the sheet slides
  };
  sheet(LY.far, .07, 6, HZ - H * .1, 0, W, (x, y, top) => [top ? lerp(mb, mr, smooth(1 - Math.abs(x - sn.x) / (W * .3))) : mb, 1]);
  for (const b of BUTTES) {
    const side = Math.sign(sn.x - (b[0][0] + b.at(-1)[0]) / 2 * W) || 1;
    sheet(LY.butte, .16, 7, HZ - H * .24, b[0][0] * W, b.at(-1)[0] * W, (x, y, top) => top ? [bcap, 1]
      : behind(idAt(x + side * 5.6, y), LY.butte) ? [bc, dusk ? 2 : 1, dusk ? .36 : undefined] : [bb, 0]); // warm cliff, kept out of the bloom
  }
  sheet(LY.near, .3, 8, HZ - H * .11, 0, W, (x, y, top) => {
    if (!top) return [rb, 0];
    const w = dusk ? smooth(1 - Math.abs(x - sn.x) / (W * .15)) : 0;
    return [lerp(rc, .6, w), n ? 0 : 1 + w, w > .5 ? .36 : undefined];
  });
}
function cloudDots() { // a dark strip with only its underside lit
  const day = tod === 'day';
  for (const c of clouds()) for (let y = day ? c.y - c.h / 2 + 3 : c.y + c.h / 2 - 2; y < c.y + c.h / 2; y += 6)
    for (let x = c.x - c.w / 2 + 5; x <= c.x + c.w / 2 - 5; x += 7) {
      if (idAt(x, c.y) !== LY.cloud || behindSign(x, y)) continue; // test the strip's centre row: its anti-aliased edge cells decode as other layers
      const f = 1 - ((x - c.x) * 2 / c.w) ** 2; // the lit edge thins toward both tips
      if (day) put(x, y, .43 * 7 * Math.sqrt(.35 * f), .36, 2);
      else put(x, y, .43 * 7 * Math.sqrt(c.t * f), c.tint > 1 ? .36 : .55 + .45 * c.t, c.tint);
    }
}
function propDots() {
  pass = 'dots'; birds(); groundProps(); fgProps();
  if (tod === 'day') return;
  const n = night(), [ox, oy] = shift(.3);
  TOWN.forEach(([u, row, r], i) => { // a far town on the near ridge; two of its lights breathe over 8 s
    const t = (n ? .9 : .5) * (i % 5 === 2 && !reduce ? 1 + .1 * Math.sin(T * TAU / 8 + i) : 1);
    put(u * W + ox, ridge(u * W) + oy + (row ? 7 : 3), r, .55 + .45 * t, n ? 3 : 1);
  });
}
function planeDots() { // ground and road: rows fixed in height, each row slid by the skew; heat haze wobbles the far rows
  const n = night(), c = car(), g = 9, sn = sunAt();
  const lights = (carStyle().lights || []).map(([lx, ly]) => ({ x: c.x + lx * c.w, y: c.y - ly * c.h }));
  for (let j = Math.floor(HZ / g); ; j++) {
    const y = 4 + j * g; if (y > H + g) break; if (y < HZ) continue;
    const dy = y - HZ, z = GH / Math.max(dy, .5), hzk = Math.exp(-dy / (GH * .3)), px = GH / z;
    const ps = planeShift(y) + (reduce ? 0 : Math.sin(y * .35 + T * 2.2) * 1.8 * Math.exp(-dy / 18)); // heat haze near the horizon
    for (let x = mod(ps + mod(j, 2) * g / 2, g) - g; x < W + g; x += g) {
      const who = idAt(x, y); if ((who !== LY.ground && who !== LY.road) || behindSign(x, y)) continue;
      const X = (x - ps - VX) * z / GH; let t, tint;
      if (who === LY.ground) { // desert floor, brightest where it meets the glow
        t = P.ground * (.85 + 2.1 * hzk) + P.glow * .25 * Math.exp(-dy / (GH * .045));
        if (dy / GH < .45 && mod(z + R.phase, 1.7) < .4) t += .05 * (1 - hzk); // furrows drifting toward us, only out in the distance
        t *= .92 + .16 * hash(Math.round((x - ps) / 4.5) * 3.1 + j * 1.7);
        tint = .2 + 1.2 * hzk + P.warm * .4 * Math.exp(-Math.abs(x - sn.x) / (W * .3)) * hzk;
      } else { // dark asphalt: thin lit edges, quiet dashes, and the sun's reflection as one soft column
        const sheen = P.sheen * Math.exp(-((X / (ROAD * .14)) ** 2)) * hzk ** .45 * (.75 + .25 * Math.sin(y * .23 + T * 1.4));
        t = P.road * (1 + hzk) + sheen + P.edge * clamp((10 - z) / 2) * Math.exp(-((((ROAD - Math.abs(X)) * px) / 3.5) ** 2)); // edges fade out before they converge
        if (Math.abs(X) * px < 3.5 && mod(z + R.phase, 3) < 1.2) t += .3 * (1 - hzk * .5);
        tint = 1 + sheen * 2.2;
        if (n && y < c.y - c.h * .9) { const a = c.y - c.h * .9 - y; t += .22 * Math.exp(-(((x - c.x) / (c.w * .28)) ** 2)) * clamp(a / (GH * .08)) * Math.exp(-a / (GH * .1)); } // headlights ahead: a low pool, gone well before the road narrows
        if (active && R.door > 0) { const dd = R.zb - z; if (dd > 0 && dd < 16 * R.door) { const l = R.door * .85 * Math.exp(-((X / (ROAD * .3)) ** 2)) * (1 - dd / (16 * R.door)); t += l; tint = Math.max(tint, 1 + l * 2.4); } } // door light down the road
      }
      [t, tint] = fogged(y, t, tint);
      for (const L of lights) t += (S.weather === 'rain' ? .4 : .15) * (1 + R.brake * 1.6) * Math.exp(-Math.hypot(x - L.x, (y - L.y) * 1.6) / (c.w * .08)); // tail-light spill
      const sh = Math.hypot((x - c.x) / (c.w * .6), (y - c.y) / (c.h * .1)); if (sh < 1.3) t *= smooth(sh - .3); // contact shadow
      const r = 3.9 * half(t ** 1.25); if (r < 1) continue;
      put(x, y, r, .55 + .45 * Math.min(1, t), n ? Math.min(tint, 1.2) : tint);
    }
  }
}
function carDots() {
  const c = car(), n = night(), g = 9;
  lattice(g, c.x - VX, 0, c.y - c.h - g, c.y + g, (x, y) => {
    if (idAt(x, y) !== LY.car) return;
    const edge = [[-g, 0], [g, 0], [0, -g], [0, g]].some(([a, b]) => idAt(x + a, y + b) !== LY.car);
    const [t, hot] = carStyle().tone((x - c.x) / c.w, (c.y - y) / c.h, edge, { night: n, brake: R.brake, T });
    const r = 3.9 * half(t ** 1.25); if (r < 1) return;
    put(x, y, r, .55 + .45 * Math.min(1, t), hot ? 3 : t > .45 ? 1.7 : 1);
  }, c.x - c.w * .7, c.x + c.w * .7);
}
function bldDots() {
  const b = bldGeo(); if (!b || R.vanish >= 1) return;
  const n = night(), dusk = tod === 'dusk', g = 9;
  lattice(g, b.x - VX, 0, b.y - b.h - (b.t.roof || b.t.saw || 0) * b.k - g, b.y + g, (x, y) => {
    if (idAt(x, y) !== LY.bld || behindSign(x, y) || hash(x * .7 + y * 1.3) > R.rise * (1 - R.vanish)) return; // forms and dissolves dot by dot
    const u = (x - (b.x - b.w / 2)) / b.w, v = (b.y - y) / b.h, edge = [[-g, 0], [g, 0], [0, -g]].some(([a, bb]) => idAt(x + a, y + bb) !== LY.bld);
    const door = Math.abs(x - b.x) < Math.max(g * .7, b.w * .09) && v < .3, fu = mod(u * b.t.cols, 1), fv = mod(v * (b.t.rows + 1), 1);
    const win = !door && u > .06 && u < .94 && v > .32 && v < .95 && fu > .25 && fu < .75 && fv > .3 && fv < .8;
    let t, tint = 1;
    if (door) { t = lerp(n ? .5 : .2, 1, R.door); tint = R.door > .35 || n ? 3 : 1; }
    else if (win && (n || dusk) && hash(Math.floor(u * b.t.cols) * 7 + Math.floor(v * (b.t.rows + 1)) * 13) > .35) { t = .95; tint = 3; }
    else if (edge) { t = .62; tint = 1.5; }
    else t = win ? .02 : .07;
    const r = 3.9 * half(t ** 1.25); if (r < 1) return;
    put(x, y, r, .55 + .45 * Math.min(1, t), tint);
  }, b.x - b.w, b.x + b.w); // only around the building: anti-aliased prop edges elsewhere decode as its id
}
function lightDots() { // a short lens streak along the setting sun's base, only where it crosses sky or sun; on the high day sun it would read as a stripe
  if (tod !== 'dusk') return;
  const s = sunAt(), n = Math.floor(W * .12 / 7);
  for (let i = -n; i <= n; i++) {
    const x = s.x + i * 7, f = Math.exp(-Math.abs(i * 7) / (W * .26)), who = idAt(x, s.y);
    if ((who === LY.sky || who === LY.sun) && !behindSign(x, s.y)) put(x, s.y, 2.3 * f, .4 + .6 * f, f > .5 ? 3 : 2);
  }
}
function signGeo() {
  const b = bldGeo(); if (!b || R.vanish >= 1 || b.k * .45 < 2.6) return null;
  const str = active.name.toUpperCase(), cols = str.length * 6 - 1, du = Math.min(b.k * .45, W * .62 / (cols + 3)), x0 = b.x - (cols - 1) * du / 2, y0 = b.y - b.h - (b.t.roof || b.t.saw || 0) * b.k * R.rise - du * 9;
  return { du, str, cols, x0, y0, box: [x0 - du * 1.5, y0 - du * 1.5, x0 + (cols - 1) * du + du * 1.5, y0 + 7.5 * du] };
}
let signBox = null, bbBox = null; // a black band behind the name so it reads even against the sun · the billboard panel
const inBox = (b, x, y) => !!b && x > b[0] && x < b[2] && y > b[1] && y < b[3];
const behindSign = (x, y) => inBox(signBox, x, y);
function signDots() { // the destination's name in 5×7 dot letters
  const sg = signGeo(); if (!sg) return;
  const { du, str, cols, x0, y0 } = sg;
  [...str].forEach((ch, li) => { const gl = FONT[ch] || ''; for (let j = 0; j < 7; j++) for (let i = 0; i < 5; i++) if (gl[j * 5 + i] === '1') {
    const col = li * 6 + i; if (col / cols > R.sign || hash(col * 3.3 + j) > R.rise * (1 - R.vanish)) continue;
    put(x0 + col * du, y0 + j * du, du * .36, 1, true);
  } });
}
const FONT = { A: '01110100011000111111100011000110001', B: '11110100011000111110100011000111110', C: '01110100011000010000100001000101110', D: '11110100011000110001100011000111110',
  E: '11111100001000011110100001000011111', F: '11111100001000011110100001000010000', G: '01110100011000010111100011000101111', H: '10001100011000111111100011000110001',
  I: '01110001000010000100001000010001110', J: '00111000100001000010000101001001100', K: '10001100101010011000101001001010001', L: '10000100001000010000100001000011111',
  M: '10001110111010110101100011000110001', N: '10001100011100110101100111000110001', O: '01110100011000110001100011000101110', P: '11110100011000111110100001000010000',
  Q: '01110100011000110001101011001001101', R: '11110100011000111110101001001010001', S: '01111100001000001110000010000111110', T: '11111001000010000100001000010000100',
  U: '10001100011000110001100011000101110', V: '10001100011000110001100010101000100', W: '10001100011000110101101011010101010', X: '10001100010101000100010101000110001',
  Y: '10001100010101000100001000010000100', Z: '11111000010001000100010001000011111' };
function weatherDots() {
  if (S.weather === 'rain') for (let i = 0; i < 110; i++) { const x = hash(i + 500) * W, y = mod(hash(i + 900) * H + T * 110, H); for (let s = 0; s < 3; s++) put(x - 1.5 * s, y - 7 * s, 1.3 - .15 * s, .55 - .15 * s); } // slanted three-dot streaks
  if (S.weather === 'snow') for (let i = 0; i < 60; i++) put(mod(hash(i + 500) * W + Math.sin(T * .4 + i) * 22, W), mod(hash(i + 900) * H + T * 16, H), 2, .7);
  if (R.flash > 0) for (let y = 8; y < H; y += 16) for (let x = 8 + (y % 32 ? 8 : 0); x < W; x += 16) put(x, y, 4.5 * R.flash, R.flash, true); // the doorway's light fills the frame
}

const PULLS = { // how dots answer the cursor: each takes a dot and its offset to the cursor, returns where and how big to draw it
  none: null,
  attract(x, y, r, dx, dy, k) { const f = Math.exp(-(dx * dx + dy * dy) / 12800) * k; return [x + dx * f * .12, y + dy * f * .12, r * (1 + .2 * f)]; },
  repel(x, y, r, dx, dy, k) { const f = Math.exp(-(dx * dx + dy * dy) / 9000) * k; return [x - dx * f * .22, y - dy * f * .22, r * (1 - .3 * f)]; },
  swirl(x, y, r, dx, dy, k) { const f = Math.exp(-(dx * dx + dy * dy) / 14000) * k, a = .55 * f, c = Math.cos(a), s = Math.sin(a); return [x + dx - (c * dx - s * dy), y + dy - (s * dx + c * dy), r]; },
  ripple(x, y, r, dx, dy, k) { const d = Math.hypot(dx, dy) || 1, w = Math.sin(d * .07 - T * 3.5) * Math.exp(-d / 150) * k; return [x - dx / d * w * 4, y - dy / d * w * 4, r * (1 + .18 * w)]; },
  spotlight(x, y, r, dx, dy, k) { const f = Math.exp(-(dx * dx + dy * dy) / 16000) * k; return [x, y, r * (1 + .7 * f)]; },
  wave(x, y, r, dx, dy, k) { const f = Math.exp(-(dx * dx + dy * dy) / 20000) * k; return [x, y + Math.sin(x * .06 + T * 3) * 5 * f, r]; },
};
function render() {
  P = PAL[tod]; HZ = H * .6; VX = W / 2; GH = H - HZ; ROAD = W * .32 / GH;
  const K = clamp(W / 1280, .75, 1.5); KX = 56 * K * S.depth; KY = 12 * K * S.depth;
  paintIds();
  for (const b of dots) b.length = 0;
  const sg = signGeo(); signBox = sg && R.sign > .02 ? sg.box : null;
  carDots(); bldDots(); planeDots(); skyDots(); sunDots(); cloudDots(); mountainDots(); propDots(); signDots(); lightDots(); weatherDots();
  ctx.clearRect(0, 0, W, H); bctx.clearRect(0, 0, bloom.width, bloom.height);
  const pull = Object.hasOwn(PULLS, S.pull) ? PULLS[S.pull] : PULLS.wave, on = cur.k > .002 && !!pull;
  for (let k = 0; k < 32; k++) {
    const b = dots[k]; if (!b.length) continue;
    const lv = (k >> 2) + 1, tint = k & 3, blooms = tint >= 2 && lv >= 4;
    ctx.fillStyle = palette[tint]; ctx.globalAlpha = R.scene * (.25 + .75 * lv / 8); ctx.beginPath();
    if (blooms) { bctx.fillStyle = palette[tint]; bctx.globalAlpha = R.scene * lv / 8; bctx.beginPath(); }
    for (let i = 0; i < b.length; i += 3) {
      let x = b[i], y = b[i + 1], r = b[i + 2];
      if (on && !inBox(signBox, x, y) && !inBox(bbBox, x, y)) [x, y, r] = pull(x, y, r, cur.x - x, cur.y - y, cur.k); // lettering stays rigid, so it stays legible
      ctx.moveTo(x + r, y); ctx.arc(x, y, r, 0, TAU);
      if (blooms) { bctx.moveTo((x + r) / 2, y / 2); bctx.arc(x / 2, y / 2, r / 2, 0, TAU); }
    }
    ctx.fill(); if (blooms) bctx.fill();
  }
  ctx.globalAlpha = 1; bctx.globalAlpha = 1; gctx.clearRect(0, 0, glow.width, glow.height); gctx.drawImage(art, 0, 0, glow.width, glow.height);
}
function mixHex(a, b, t) { const p = h => [16, 8, 0].map(s => (parseInt(h.slice(1), 16) >> s) & 255), A = p(a), B = p(b); return `rgb(${A.map((v, i) => Math.round(lerp(v, B[i], t))).join(',')})`; }
const setPalette = a => { palette = [mixHex(a, '#5a0f3c', .55), a, mixHex(a, '#ffffff', .3), mixHex(a, '#ffffff', .7)]; }; // deep, accent, warm, white-hot
function mixWhite(hex, t) { const n = parseInt(hex.slice(1), 16), ch = s => Math.round(lerp((n >> s) & 255, 255, t)); return `rgb(${ch(16)},${ch(8)},${ch(0)})`; }
function timeOfDay() {
  if (S.time !== 'auto') return S.time;
  const h = new Date().getHours();
  return h >= 7 && h < 17 ? 'day' : h >= 17 && h < 20 || h >= 5 && h < 7 ? 'dusk' : 'night';
}
let tod = timeOfDay();
function resize() {
  invalidate(); dpr = Math.min(devicePixelRatio || 1, 2);
  DK = clamp(Math.min(innerWidth / 1440, innerHeight / 900), 1, 1.6); W = innerWidth / DK; H = innerHeight / DK; // big screens draw a capped logical size scaled up: bold poster dots, flat dot count
  art.width = Math.round(innerWidth * dpr); art.height = Math.round(innerHeight * dpr); ctx.setTransform(dpr * DK, 0, 0, dpr * DK, 0, 0);
  glow.width = bloom.width = Math.ceil(W / 2); glow.height = bloom.height = Math.ceil(H / 2);
  iw = Math.ceil(W / CELL); ih = Math.ceil(H / CELL); idc.width = iw; idc.height = ih;
}

// ---------- dashboards & transitions ----------
// Home has no profile bridge. Only the destination page reads that library.
const SHORTCUTS = {
  work: [['Spaces', 'Reopen a set of tabs', 'spaces'], ['Notes', 'Pick up where you left off', 'notes']],
  personal: [['Reading list', 'Read saved articles offline', 'reading-list'], ['Notes', 'Capture a thought', 'notes']],
  studio: [['Canvas', 'Sketch a new idea', 'draw'], ['Spaces', 'Open your references', 'spaces']]
};
function prepareDash(name) {
  $('#dashName').textContent = '/' + name;
  const items = [['Open dashboard', 'Tasks, links and focus timer', 'dashboard?id=' + name], ...SHORTCUTS[name]];
  $('#widgets').replaceChildren(...items.map(([title, description, page]) => {
    const link = document.createElement('a');
    link.className = 'w';
    link.href = 'about:' + page;
    const label = document.createElement('h3');
    label.textContent = title;
    link.append(label, description);
    return link;
  }));
}
function syncOverlay() {
  invalidate();
  const dash = $('#dash'); dash.hidden = R.dash <= 0; dash.style.opacity = R.dash; dash.inert = R.mode !== 'dash' || !!anim;
  document.documentElement.style.setProperty('--glow', .7 + R.door * .3 + R.flash * .3);
}
const cruise = .6, ZFAR = 30, ZSTOP = 4.2;
function startEnter(name) {
  const d = DASHBOARDS.find(d => d.name === name); if (!d) return;
  if (R.mode === 'dash') { startExit(() => startEnter(name)); return; }
  const short = visited.has(name) && !S.force;
  active = { ...d }; R.zb = short ? ZSTOP * 1.8 : ZFAR; R.vanish = 0;
  last = name; R.mode = 'enter'; prepareDash(name);
  anim = { type: 'enter', start: performance.now(), duration: reduce ? 200 : (short ? 1000 : 2000) / S.speed, from: R.zb, short, reduced: reduce };
  wake();
  $('#replay').textContent = '↻ replay last · /' + name;
  $('#location').textContent = '/' + name; $('#hint').textContent = reduce ? 'entering · crossfade' : 'arriving · any key skips';
  echo('→ arriving at /' + name);
}
function startExit(after = null) {
  if (R.mode !== 'dash') { if (after) after(); else echo('✓ /home · already cruising'); return; }
  R.mode = 'exit'; anim = { type: 'exit', start: performance.now(), duration: reduce ? 200 : 1000 / S.speed, reduced: reduce, after };
  wake();
  $('#hint').textContent = 'leaving · any key skips'; echo('→ back to the road');
}
function finishAnimation() {
  if (!anim) return;
  const a = anim; anim = null;
  if (a.type === 'enter') {
    R.zb = ZSTOP; R.pace = 0; R.door = 1; R.sign = 1; R.rise = 1; R.brake = 1; R.flash = .5; R.dash = 1; R.scene = 1;
    R.mode = 'dash'; visited.add(active.name); $('#url').value = 'epoch://' + active.name;
    $('#hint').textContent = 'parked · /home or Esc to leave'; echo('✓ /' + active.name);
  } else {
    active = null; R.pace = 1; R.door = 0; R.vanish = 0; R.brake = 0; R.flash = 0; R.dash = 0; R.scene = 1; R.mode = 'home';
    $('#url').value = 'epoch://home'; $('#location').textContent = '/home'; $('#hint').textContent = 'cruising · / to navigate · /tweak to tune'; echo('✓ /home');
  }
  syncOverlay(); tickClock(); if (a.after) a.after();
}
function animate(now) {
  const a = anim, p = clamp((now - a.start) / a.duration);
  if (a.reduced) {
    R.scene = a.type === 'enter' ? 1 - p : p; R.dash = a.type === 'enter' ? p : 1 - p; R.flash = 0;
  } else if (a.type === 'enter') { // it rises at the vanishing point, grows as we roll up, doors glow, light fills the frame
    const u = clamp(p / .7);
    R.rise = a.short ? 1 : smooth(p / .3); R.sign = clamp((p - .15) / .35);
    R.zb = 1 / lerp(1 / a.from, 1 / ZSTOP, smooth(u)); // its size (1/z) grows on one smooth step, so the approach never rushes
    R.pace = (1 - u) * (1 + 2.5 * Math.sin(u * Math.PI));
    R.brake = smooth((p - .42) / .2); R.door = smooth((p - .62) / .18);
    R.flash = smooth((p - .76) / .2) * .5; R.dash = smooth((p - .84) / .16);
  } else {
    R.dash = 1 - smooth(p / .3); R.flash = .5 * (1 - smooth(p / .3)); R.door = 1 - smooth((p - .2) / .25);
    R.vanish = smooth((p - .35) / .45); R.brake = 1 - smooth((p - .5) / .2); R.pace = smooth((p - .5) / .5);
  }
  syncOverlay(); if (p >= 1) finishAnimation();
}
function wake() {
  if (!frameId && !delay && !away && !document.hidden) frameId = requestAnimationFrame(frame);
}
function invalidate() { dirty = true; wake(); }
function schedule(ms) {
  delay = setTimeout(() => { delay = 0; wake(); }, Math.max(0, ms));
}
function frame(now) {
  frameId = 0;
  if (away || document.hidden) return;
  if (!W || !H) { if (innerWidth && innerHeight) resize(); return; }
  if (now - prev < 30) { schedule(30 - (now - prev)); return; }
  if (anim || todFade || (!reduce && R.mode !== 'dash')) schedule(25);
  const dt = Math.min(.05, (now - prev) / 1000); prev = now;
  if (anim) animate(now);
  if (!reduce) { T += dt; R.phase += cruise * R.pace * dt; }
  const e = 1 - Math.exp(-dt * 7); cur.x += (cur.tx - cur.x) * e; cur.y += (cur.ty - cur.y) * e;
  cur.k += ((reduce || now - cur.moved > 3000 ? 0 : cur.tk) - cur.k) * e * .6; // the wave settles once the pointer rests
  if (reduce) par.x = par.y = pv.x = pv.y = 0;
  else { // a heavy camera on a slider: a critically damped spring (eases in and out, no overshoot), the nearest sheet never past 60 px/s
    const w = cur.tk ? 0 : smooth((T - cur.left) / 10), cap = 60 / (KX * 1.12); // once the pointer leaves, drift back to the slow idle Lissajous over 10 s
    const px = lerp((cur.tx / W - .5) * 2, .45 * Math.sin(T * .045), w), py = lerp((cur.ty / H - .5) * 2, .2 * Math.sin(T * .065 + 1), w);
    pv.x = clamp(pv.x + (4.84 * (px - par.x) - 4.4 * pv.x) * dt, -cap, cap); pv.y = clamp(pv.y + (4.84 * (py - par.y) - 4.4 * pv.y) * dt, -cap, cap);
    par.x += pv.x * dt; par.y += pv.y * dt;
  }
  if (todFade) { const p = (now - todFade) / 2400; if (p >= .5) tod = timeOfDay(); R.scene = p < .5 ? 1 - smooth(p * 2) : smooth(p * 2 - 1); if (p >= 1) todFade = 0; dirty = true; } // the clock's scene change dips through black
  if (dirty || anim || (!reduce && R.mode !== 'dash')) { render(); dirty = false; } // parked on a dashboard, the hidden scene rests
}
function tickClock() {
  clearTimeout(ticker);
  if (away || document.hidden) return;
  const step = !reduce && R.mode === 'dash' ? 1000 : 60000;
  ticker = setTimeout(tickClock, step - Date.now() % step + 4);
  const d = new Date(), pad = n => String(n).padStart(2, '0'), next = timeOfDay();
  if (next !== tod && !todFade) { if (reduce || anim || R.mode === 'dash') { tod = next; invalidate(); } else { todFade = performance.now(); wake(); } }
  $('#clock').innerHTML = `${pad(d.getHours())}<span style="opacity:${reduce || d.getSeconds() % 2 ? 1 : .25}">:</span>${pad(d.getMinutes())}`;
  $('#clock').setAttribute('aria-label', d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' }));
  $('#date').textContent = d.toLocaleDateString(undefined, { weekday: 'long', day: 'numeric', month: 'short' });
  $('#time').title = 'Current scene: ' + tod;
}

// ---------- commands & controls ----------
function setTime(v) { invalidate(); S.time = v; $('#time').value = v; tod = timeOfDay(); echo('✓ /time ' + v + (v === 'auto' ? ' · ' + tod : '')); }
function setWeather(v) { invalidate(); S.weather = v; $('#weather').value = v; echo('✓ /weather ' + v); }
function openTweak() { $('#tweak').hidden = false; echo('✓ /tweak'); }
const CMDS = [
  ...DASHBOARDS.map(d => ({ c: '/' + d.name, d: 'drive to your ' + d.name + ' space', run: () => startEnter(d.name) })),
  { c: '/home', d: 'back to the road', run: () => startExit() },
  ...['day', 'dusk', 'night', 'auto'].map(v => ({ c: '/time ' + v, d: 'preview ' + (v === 'auto' ? 'the real clock' : v), run: () => setTime(v) })),
  ...['clear', 'rain', 'fog', 'snow'].map(v => ({ c: '/weather ' + v, d: 'preview ' + v, run: () => setWeather(v) })),
  ...Object.keys(CARS).map(n => ({ c: '/car ' + n, d: 'car style: ' + CARS[n].label, run: () => { S.car = n; invalidate(); echo('✓ /car ' + n); } })),
  ...Object.keys(PULLS).map(n => ({ c: '/pull ' + n, d: 'cursor effect: ' + n, run: () => { S.pull = n; echo('✓ /pull ' + n); } })),
  { c: '/tweak', d: 'speed, depth, replay, dot size & accent', run: openTweak }
];
const cmd = $('#cmd'), menu = $('#menu'); let matches = [], sel = 0;
function renderMenu() {
  const q = cmd.value.trim().toLowerCase();
  matches = q.startsWith('/') ? CMDS.filter(x => x.c.startsWith(q)) : [];
  sel = Math.min(sel, Math.max(0, matches.length - 1)); menu.hidden = !matches.length;
  cmd.setAttribute('aria-expanded', String(!menu.hidden));
  menu.innerHTML = matches.map((x, i) => `<li role="option" id="opt${i}" aria-selected="${i === sel}" data-i="${i}"><span>${x.c}</span><span>${x.d}</span></li>`).join('');
  if (matches.length) cmd.setAttribute('aria-activedescendant', 'opt' + sel); else cmd.removeAttribute('aria-activedescendant');
}
function runCommand(text, choose = false) {
  const q = text.trim(), exact = CMDS.find(x => x.c === q.toLowerCase());
  const match = exact || (choose ? matches[sel] : null);
  if (match) match.run();
  else if (q.startsWith('/')) echo('unknown command · type / to see the menu');
  else if (q) { echo('Use /ask in the address bar to chat'); cmd.select(); return; }
  cmd.value = ''; renderMenu();
}
cmd.addEventListener('input', () => { sel = 0; renderMenu(); });
cmd.addEventListener('keydown', e => {
  if ((e.key === 'ArrowDown' || e.key === 'ArrowUp') && matches.length) {
    e.preventDefault(); sel = mod(sel + (e.key === 'ArrowDown' ? 1 : -1), matches.length); renderMenu();
    $('#opt' + sel).scrollIntoView({ block: 'nearest' });
  } else if (e.key === 'Enter' && !e.isComposing) { e.preventDefault(); runCommand(cmd.value, true); }
});
menu.addEventListener('click', e => { const li = e.target.closest('[data-i]'); if (li) runCommand(matches[+li.dataset.i].c); });
addEventListener('keydown', e => {
  if (anim) { e.preventDefault(); e.stopImmediatePropagation(); finishAnimation(); return; }
  if (e.key === 'Escape') {
    e.preventDefault(); cmd.value = ''; renderMenu();
    if (!$('#tweak').hidden) { $('#tweak').hidden = true; cmd.focus(); }
    if (R.mode === 'dash') startExit(); else cmd.blur();
  } else if (e.key === '/' && !e.metaKey && !e.ctrlKey && !e.altKey && !e.target.matches('input, select, textarea, [contenteditable]')) {
    e.preventDefault(); cmd.focus(); cmd.value = '/'; sel = 0; renderMenu();
  }
}, true);
addEventListener('click', e => {
  if (anim) { e.preventDefault(); e.stopImmediatePropagation(); finishAnimation(); }
  else if (!e.target.closest('.term')) { menu.hidden = true; cmd.setAttribute('aria-expanded', 'false'); cmd.removeAttribute('aria-activedescendant'); matches = []; }
}, true);
$('#url').addEventListener('keydown', e => { if (e.key === 'Enter') runCommand(e.target.value.trim().replace(/^(?:epoch|dot):\/\//, '/')); });
$('#back').onclick = () => startExit(); $('#forward').onclick = () => startEnter(last);
$('#time').onchange = e => setTime(e.target.value); $('#weather').onchange = e => setWeather(e.target.value);
$('#speed').oninput = e => { S.speed = +e.target.value; $('#speedV').textContent = S.speed + '×'; };
$('#depth').oninput = e => { S.depth = +e.target.value; $('#depthV').textContent = S.depth.toFixed(1) + '×'; invalidate(); };
$('#spacing').oninput = e => { S.dot = +e.target.value; $('#spacingV').textContent = S.dot.toFixed(1) + '×'; invalidate(); };
$('#force').onchange = e => S.force = e.target.checked;
$('#closeTweak').onclick = () => { $('#tweak').hidden = true; cmd.focus(); };
$('#replay').onclick = () => startEnter(last);
$('#swatches').innerHTML = ACCENTS.map((c, i) => `<button data-c="${c}" style="background:${c}" aria-label="${['Orange', 'Green', 'Blue', 'White'][i]} accent" aria-pressed="${c === S.accent}"></button>`).join('');
$('#swatches').onclick = e => {
  const c = e.target.dataset.c; if (!c) return; invalidate(); S.accent = c; setPalette(c); document.documentElement.style.setProperty('--accent', c);
  document.querySelectorAll('#swatches button').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.c === c)));
};
motion.addEventListener('change', e => { if (anim) finishAnimation(); reduce = still || e.matches; invalidate(); tickClock(); motionNote(); });
function motionNote() { $('#motionNote').textContent = reduce ? 'reduced motion · still scene & 200ms crossfades' : 'any click or key skips a transition'; }
window.epochRun = text => runCommand(text); // bridge for the desktop shell: run any slash command
window.epochState = () => ({ mode: R.mode, dashboard: active && active.name, time: tod, commands: CMDS.map(c => ({ c: c.c, d: c.d })) });
addEventListener('resize', resize);
addEventListener('pointermove', e => { cur.tx = e.clientX / DK; cur.ty = e.clientY / DK; cur.moved = performance.now(); if (!cur.tk) { cur.x = cur.tx; cur.y = cur.ty; } cur.tk = 1; });
document.addEventListener('pointerleave', () => { cur.tk = 0; cur.left = T; });
setPalette(S.accent);
function suspend() {
  cancelAnimationFrame(frameId);
  clearTimeout(delay);
  clearTimeout(ticker);
  frameId = delay = ticker = 0;
}
function resume() {
  prev = performance.now() - 32;
  tickClock();
  invalidate();
}
document.addEventListener('visibilitychange', () => document.hidden ? suspend() : resume());
addEventListener('pagehide', () => { away = true; suspend(); });
addEventListener('pageshow', event => { if (event.persisted) { away = false; resume(); } });
resize(); tickClock(); motionNote();
})();
