/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Constellation — a deep 3D starfield (WebGL2) with depth of field (sharp near, bokeh far),
 * a domain-warped nebula, hat twinkle, beat-drawn constellation chains, snare meteors,
 * and an original figure that the stars snap into on the drop, hold for a bar, then release.
 */
(function () {
  'use strict';
  const { TAU, clamp, lerp } = EpochViz.util;

  // ---------- tiny mat4 helpers (column-major, write into preallocated arrays) ----------
  function persp(o, fovy, asp, n, f) {
    const t = 1 / Math.tan(fovy / 2);
    o.fill(0);
    o[0] = t / asp; o[5] = t; o[10] = (f + n) / (n - f); o[11] = -1; o[14] = (2 * f * n) / (n - f);
  }
  function lookAt(o, ex, ey, ez, tx, ty, tz) {
    let zx = ex - tx, zy = ey - ty, zz = ez - tz;
    let l = Math.hypot(zx, zy, zz) || 1; zx /= l; zy /= l; zz /= l;
    let xx = zz, xy = 0, xz = -zx; // up=(0,1,0) x z
    l = Math.hypot(xx, xy, xz) || 1; xx /= l; xy /= l; xz /= l;
    const yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
    o[0] = xx; o[1] = yx; o[2] = zx; o[3] = 0;
    o[4] = xy; o[5] = yy; o[6] = zy; o[7] = 0;
    o[8] = xz; o[9] = yz; o[10] = zz; o[11] = 0;
    o[12] = -(xx * ex + xy * ey + xz * ez); o[13] = -(yx * ex + yy * ey + yz * ez); o[14] = -(zx * ex + zy * ey + zz * ez); o[15] = 1;
  }
  function mul(o, a, b) {
    for (let c = 0; c < 4; c++) {
      const b0 = b[c * 4], b1 = b[c * 4 + 1], b2 = b[c * 4 + 2], b3 = b[c * 4 + 3];
      o[c * 4] = a[0] * b0 + a[4] * b1 + a[8] * b2 + a[12] * b3;
      o[c * 4 + 1] = a[1] * b0 + a[5] * b1 + a[9] * b2 + a[13] * b3;
      o[c * 4 + 2] = a[2] * b0 + a[6] * b1 + a[10] * b2 + a[14] * b3;
      o[c * 4 + 3] = a[3] * b0 + a[7] * b1 + a[11] * b2 + a[15] * b3;
    }
  }

  // ---------- post: HDR scene -> (trails) -> 2-level bloom -> ACES composite ----------
  const FS_COMP = `#version 300 es
${EpochVizBloom.HDR}uniform sampler2D u_scene, u_b1, u_b2; uniform float u_k1, u_k2, u_exp, u_time, u_asp; uniform vec3 u_bg;
vec3 aces(vec3 x){ return clamp((x*(2.51*x+0.03))/(x*(2.43*x+0.59)+0.14), 0.0, 1.0); }
void main(){
  vec3 c = texture(u_scene, v_uv).rgb + texture(u_b1, v_uv).rgb * u_k1 + texture(u_b2, v_uv).rgb * u_k2;
  c = pow(aces(c * u_exp), vec3(0.4545));
  vec2 q = (v_uv - 0.5) * vec2(u_asp, 1.0);
  c *= mix(0.55, 1.0, 1.0 - smoothstep(0.25, 1.05, length(q)));
  c = u_bg + c * (1.0 - u_bg);
  c += (fract(sin(dot(gl_FragCoord.xy + u_time*61.0, vec2(12.9898, 78.233))) * 43758.5453) - 0.5) / 255.0;
  o = vec4(c, 1.0);
}`;



  // ---------- shaders ----------
  const VS_STAR = `#version 300 es
precision highp float;
layout(location=0) in vec4 a0; // xyz, seed
layout(location=1) in vec4 a1; // size, csel, twinkle, brightness
uniform mat4 u_vp;
uniform float u_pxs, u_focus, u_coc, u_time, u_tw, u_hatN, u_hatE, u_hatD, u_bright, u_kick, u_minPx, u_camZ, u_wrap, u_sharp;
uniform vec3 u_c0, u_c1, u_c2, u_c4;
out vec3 v_col; out float v_soft;
float h1(float n){ return fract(sin(n * 12.9898) * 43758.5453); }
void main(){
  vec3 p = a0.xyz;
  float fade = 1.0;
  if (u_wrap > 0.0) {
    float rel = mod(p.z - u_camZ, u_wrap) + 1.0;
    p.z = u_camZ + rel;
    fade = (1.0 - smoothstep(u_wrap - 8.0, u_wrap + 1.0, rel)) * smoothstep(1.0, 2.5, rel);
  }
  vec4 cp = u_vp * vec4(p, 1.0);
  gl_Position = cp;
  float dz = max(cp.w, 0.1);
  float base = a1.x * u_pxs / dz;
  float a = 1.0;
  if (base < u_minPx) { a = base * base / (u_minPx * u_minPx); base = u_minPx; }
  float coc = u_coc * abs(1.0 / u_focus - 1.0 / dz) * u_focus * (1.0 - u_sharp);
  float ps = base + coc;
  a *= (base * base) / (ps * ps) * (1.0 + 2.2 * coc / ps);
  float sd = a0.w;
  float tw = 1.0 + u_tw * a1.z * sin(u_time * (1.5 + 3.0 * h1(sd)) + sd * 40.0);
  float sp = step(h1(sd * 1.71 + u_hatN * 7.31), u_hatD) * u_hatE;
  vec3 col = a1.y < 0.72 ? u_c2 : (a1.y < 0.88 ? u_c1 : (a1.y < 0.96 ? u_c0 : u_c4));
  float bri = a1.w * tw * (1.0 + sp * 4.5) * (1.0 + u_kick * 0.85);
  gl_PointSize = min(ps * (1.0 + sp * 0.65 + u_kick * 0.28), 80.0);
  v_soft = clamp(coc / ps * 1.4, 0.0, 1.0);
  v_col = col * bri * a * fade * u_bright;
}`;
  const FS_STAR = `#version 300 es
precision highp float;
in vec3 v_col; in float v_soft; out vec4 o;
void main(){
  float r = length(gl_PointCoord - 0.5) * 2.0;
  float sharp = exp(-r * r * 7.0) + 0.5 * exp(-r * r * 40.0);
  float bokeh = (1.0 - smoothstep(0.7, 1.0, r)) * (0.7 + 0.3 * smoothstep(0.4, 0.85, r));
  o = vec4(v_col * mix(sharp, bokeh * 0.32, v_soft), 1.0);
}`;
  const VS_LINE = `#version 300 es
precision highp float;
layout(location=0) in vec4 a_p0; // xyz, progress
layout(location=1) in vec4 a_p1; // xyz, alpha
layout(location=2) in vec4 a_c;  // rgb, width px (negative = meteor gradient)
uniform mat4 u_vp; uniform vec2 u_res;
out float v_t; out float v_side; flat out vec3 v_col; flat out float v_prog; flat out float v_cap; flat out float v_len; flat out float v_met;
const vec2 CORN[6] = vec2[6](vec2(0.0,-1.0), vec2(1.0,-1.0), vec2(1.0,1.0), vec2(0.0,-1.0), vec2(1.0,1.0), vec2(0.0,1.0));
void main(){
  vec2 cr = CORN[gl_VertexID];
  vec4 c0 = u_vp * vec4(a_p0.xyz, 1.0), c1 = u_vp * vec4(a_p1.xyz, 1.0);
  if (c0.w < 0.3 || c1.w < 0.3 || a_p1.w <= 0.0) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
  vec2 s0 = c0.xy / c0.w * 0.5 * u_res, s1 = c1.xy / c1.w * 0.5 * u_res;
  vec2 d = s1 - s0; float L = max(length(d), 1e-3); vec2 dir = d / L; vec2 nrm = vec2(-dir.y, dir.x);
  float w = abs(a_c.w);
  vec2 sp = mix(s0, s1, cr.x) + nrm * cr.y * w + dir * (cr.x * 2.0 - 1.0) * w;
  gl_Position = vec4(sp / (0.5 * u_res), 0.0, 1.0);
  v_t = (cr.x * L + (cr.x * 2.0 - 1.0) * w) / L;
  v_side = cr.y; v_col = a_c.rgb * a_p1.w; v_prog = a_p0.w; v_cap = w / L; v_len = L; v_met = a_c.w < 0.0 ? 1.0 : 0.0;
}`;
  const FS_LINE = `#version 300 es
precision highp float;
in float v_t; in float v_side; flat in vec3 v_col; flat in float v_prog; flat in float v_cap; flat in float v_len; flat in float v_met;
uniform float u_style, u_dpr; out vec4 o;
void main(){
  float s = abs(v_side);
  float prof = u_style < 0.5 ? 1.0 - smoothstep(0.25, 1.0, s) : (exp(-s * s * 5.0) * 0.8 + 0.6 * exp(-s * s * 40.0));
  float ends = smoothstep(-v_cap, 0.0, v_t) * (1.0 - smoothstep(1.0, 1.0 + v_cap, v_t));
  float drawn = 1.0 - smoothstep(v_prog - 0.004, v_prog + 0.004, v_t);
  float hd = (v_t - v_prog) * v_len / (6.0 * u_dpr);
  float head = v_prog < 0.999 ? exp(-hd * hd) * 2.0 : 0.0;
  float a = prof * ends * drawn + head * prof;
  if (u_style > 1.5) a *= 0.35 + 0.65 * step(0.45, fract(v_t * v_len / (7.0 * u_dpr)));
  if (v_met > 0.5) { float g = clamp(v_t, 0.0, 1.0); a *= g * g * 1.6; }
  o = vec4(v_col * a, 1.0);
}`;
  const FS_NEB = `#version 300 es
precision highp float;
in vec2 v_uv; out vec4 o;
uniform vec2 u_off; uniform float u_asp, u_time, u_amt, u_warm;
uniform vec3 u_c0, u_c1, u_c3, u_c4;
float hash(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vn(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(hash(i), hash(i+vec2(1,0)), f.x), mix(hash(i+vec2(0,1)), hash(i+vec2(1,1)), f.x), f.y); }
float fbm(vec2 p){ float s = 0.0, a = 0.5; for (int i = 0; i < 5; i++){ s += a * vn(p); p = mat2(1.6, 1.2, -1.2, 1.6) * p + 3.1; a *= 0.5; } return s; }
void main(){
  vec2 p = (v_uv - 0.5) * vec2(u_asp, 1.0) * 1.7 + u_off;
  float t = u_time * 0.012;
  vec2 q = vec2(fbm(p + vec2(t, 0.0)), fbm(p + vec2(5.2, 1.3) - t));
  float r = fbm(p + 2.6 * q + vec2(1.7, 9.2));
  float lanes = smoothstep(0.25, 0.65, fbm(p * 2.3 - q * 1.5 + 11.0));
  float dens = smoothstep(0.38, 0.95, r) * lanes;
  vec3 col = mix(u_c4, u_c3, smoothstep(0.3, 0.8, q.x)) * dens;
  col += mix(u_c1, u_c0, q.y) * pow(dens, 2.5) * (0.6 + 0.8 * u_warm);
  float glow = exp(-dot(v_uv - vec2(0.62, 0.42), v_uv - vec2(0.62, 0.42)) * 3.0);
  o = vec4(col * u_amt * (0.6 + 0.6 * glow), 1.0);
}`;
  const FS_BG = `#version 300 es
precision highp float;
in vec2 v_uv; out vec4 o;
uniform sampler2D u_neb; uniform float u_on;
void main(){ o = vec4(texture(u_neb, v_uv).rgb * u_on, 1.0); }`;

  // ---------- original abstract figures (normalized, y up) ----------
  function ring(n, r, a0, out) { for (let i = 0; i < n; i++) out.push([Math.cos(a0 + (i / n) * TAU) * r, Math.sin(a0 + (i / n) * TAU) * r]); }
  const FIGS = (function () {
    // Halo: outer ring of 12, an inner tilted square with a heart star, spokes to every third ring star
    const halo = { pts: [], edges: [] };
    ring(12, 1, Math.PI / 2, halo.pts);
    ring(4, 0.48, Math.PI / 2 + 0.3, halo.pts);
    halo.pts.push([0.06, -0.04]);
    for (let i = 0; i < 12; i++) halo.edges.push([i, (i + 1) % 12]);
    for (let i = 0; i < 4; i++) halo.edges.push([12 + i, 12 + ((i + 1) % 4)], [12 + i, i * 3 + 1], [12 + i, 16]);
    // Kite: a tall rhombus with crossbars and a trailing tail
    const kite = { pts: [[0, 1.05], [0.62, 0.2], [0, -0.55], [-0.62, 0.2], [0, 0.2], [0.31, 0.62], [-0.31, 0.62], [0.12, -0.8], [-0.1, -1.02], [0.16, -1.22]], edges: [] };
    kite.edges.push([0, 1], [1, 2], [2, 3], [3, 0], [0, 4], [1, 4], [2, 4], [3, 4], [5, 6], [5, 1], [6, 3], [2, 7], [7, 8], [8, 9]);
    // Spiral: a golden spiral arm with chords
    const spiral = { pts: [], edges: [] };
    for (let i = 0; i < 16; i++) { const a = i * 0.62 + 0.4, r = 0.08 + 0.065 * i; spiral.pts.push([Math.cos(a) * r * 1.1, Math.sin(a) * r * 1.1]); }
    for (let i = 0; i < 15; i++) spiral.edges.push([i, i + 1]);
    spiral.edges.push([0, 5], [5, 10], [10, 15], [3, 8], [8, 13]);
    return { halo, kite, spiral };
  })();
  const FIG_ORDER = ['halo', 'kite', 'spiral'];

  const QUAL = {
    full: { n: 16000, nb: 240, nebDiv: 3, minPx: 1.3, bloom2: true },
    home: { n: 9000, nb: 170, nebDiv: 3, minPx: 1.3, bloom2: true },
    mini: { n: 4200, nb: 110, nebDiv: 3, minPx: 1.4, bloom2: true },
    tile: { n: 2600, nb: 80, nebDiv: 4, minPx: 1.2, bloom2: false },
  };
  const FORM_T = 0.5;
  const MAXL = 420, MAXB = 240, WRAP = 44, BZ0 = 3, BZ1 = 27, MAXM = 4;

  EpochViz.register({
    id: 'constellation',
    name: 'Constellation',
    description: 'A deep starfield that links into constellations on the beat and draws one great figure on the drop.',
    kind: 'gl',
    accent: '255,200,160',
    settings: [
      { key: 'density', label: 'Star density', type: 'range', min: 0.4, max: 1.6, step: 0.1, default: 1 },
      { key: 'links', label: 'Link style', type: 'select', options: ['glow', 'thread', 'dotted'], default: 'glow' },
      { key: 'nebula', label: 'Nebula', type: 'toggle', default: true },
      { key: 'figure', label: 'Drop figure', type: 'select', options: ['cycle', 'halo', 'kite', 'spiral'], default: 'cycle' },
    ],
    create(ctx) {
      const G = ctx.gl;
      const gl = G.gl;
      const rand = ctx.rand;
      const post = EpochVizBloom.makePost(G, FS_COMP);
      const pStar = G.createProgram(VS_STAR, FS_STAR);
      const pLine = G.createProgram(VS_LINE, FS_LINE);
      const pNeb = G.createFullscreenProgram(FS_NEB);
      const pBg = G.createFullscreenProgram(FS_BG);
      const uni = (p, list) => { const o = {}; for (const n of list) o[n] = gl.getUniformLocation(p, n); return o; };
      const uS = uni(pStar, ['u_vp', 'u_pxs', 'u_focus', 'u_coc', 'u_time', 'u_tw', 'u_hatN', 'u_hatE', 'u_hatD', 'u_bright', 'u_kick', 'u_minPx',
        'u_camZ', 'u_wrap', 'u_sharp', 'u_c0', 'u_c1', 'u_c2', 'u_c4']);
      const uL = uni(pLine, ['u_vp', 'u_res', 'u_style', 'u_dpr']);
      const uN = uni(pNeb, ['u_off', 'u_asp', 'u_time', 'u_amt', 'u_warm', 'u_c0', 'u_c1', 'u_c3', 'u_c4']);
      const uBg = uni(pBg, ['u_neb', 'u_on']);
      let nebRT = null;

      function mkVao(buf, stride, attrs, divisor) {
        const v = G.createVertexArray();
        gl.bindVertexArray(v);
        gl.bindBuffer(gl.ARRAY_BUFFER, buf);
        attrs.forEach((n, i) => {
          gl.enableVertexAttribArray(i);
          gl.vertexAttribPointer(i, 4, gl.FLOAT, false, stride, i * 16);
          if (divisor) gl.vertexAttribDivisor(i, 1);
        });
        gl.bindVertexArray(null);
        gl.bindBuffer(gl.ARRAY_BUFFER, null);
        return v;
      }
      const fbo = G.createBuffer();
      const fvao = mkVao(fbo, 32, [0, 1]);
      const bData = new Float32Array(MAXB * 8);
      const bbo = G.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, bbo); gl.bufferData(gl.ARRAY_BUFFER, bData.byteLength, gl.DYNAMIC_DRAW);
      const bvao = mkVao(bbo, 32, [0, 1]);
      const lData = new Float32Array((MAXL + MAXM) * 12);
      const lbo = G.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, lbo); gl.bufferData(gl.ARRAY_BUFFER, lData.byteLength, gl.DYNAMIC_DRAW);
      const lvao = mkVao(lbo, 48, [0, 1, 2], true);

      // ----- field stars (static) -----
      let fieldN = 0, builtQ = '';
      function buildField(q) {
        const N = QUAL[q].n * 1.6 | 0; // allocate for max density
        const d = new Float32Array(N * 8);
        for (let i = 0; i < N; i++) {
          const o = i * 8;
          const z = 1 + rand() * WRAP;
          d[o] = (rand() * 2 - 1) * 30; d[o + 1] = (rand() * 2 - 1) * 17; d[o + 2] = z; d[o + 3] = rand() * 1000;
          const big = rand() < 0.04;
          d[o + 4] = (big ? 0.03 + 0.03 * rand() : 0.012 + 0.016 * rand() * rand()) * (q === 'mini' || q === 'tile' ? 1.3 : 1);
          d[o + 5] = rand(); d[o + 6] = rand() < 0.35 ? 0.6 * rand() : 0.12 * rand(); d[o + 7] = big ? 1.2 : 0.35 + 0.65 * rand();
        }
        gl.bindBuffer(gl.ARRAY_BUFFER, fbo);
        gl.bufferData(gl.ARRAY_BUFFER, d, gl.STATIC_DRAW);
        gl.bindBuffer(gl.ARRAY_BUFFER, null);
        fieldN = N;
      }

      // ----- bright stars (CPU) -----
      const hx = new Float32Array(MAXB), hy = new Float32Array(MAXB), hz = new Float32Array(MAXB);
      const px = new Float32Array(MAXB), py = new Float32Array(MAXB), pz = new Float32Array(MAXB);
      const tx = new Float32Array(MAXB), ty = new Float32Array(MAXB);
      const pin = new Float32Array(MAXB), pinOn = new Uint8Array(MAXB), bsz = new Float32Array(MAXB), bsd = new Float32Array(MAXB);
      const age = new Float32Array(MAXB), glow = new Float32Array(MAXB), visible = new Uint8Array(MAXB);
      const sx = new Float32Array(MAXB), sy = new Float32Array(MAXB);
      let NB = 0;
      function seedBright(i, camZ, z) {
        const zz = z !== undefined ? z : camZ + BZ0 + rand() * (BZ1 - BZ0);
        const rel = zz - camZ;
        const spread = 0.4 + rel * 0.6;
        hx[i] = (rand() * 2 - 1) * spread * 1.75; hy[i] = (rand() * 2 - 1) * spread * 1.0; hz[i] = zz;
        bsz[i] = 0.045 + 0.06 * rand() * rand(); bsd[i] = rand() * 1000; age[i] = z !== undefined ? 0 : 5;
      }

      // ----- links pool -----
      const la = new Int16Array(MAXL), lb = new Int16Array(MAXL), lt = new Float32Array(MAXL), lLife = new Float32Array(MAXL);
      const lKind = new Uint8Array(MAXL), lStr = new Float32Array(MAXL), lDraw = new Float32Array(MAXL);
      for (let i = 0; i < MAXL; i++) lt[i] = -1;
      let lCursor = 0;
      function addLink(a, b, delay, life, kind, str, draw) {
        let slot = -1;
        for (let k = 0; k < MAXL; k++) {
          const s = (lCursor + k) % MAXL;
          if (lt[s] === -1) { slot = s; break; }
        }
        if (slot < 0) { slot = lCursor; }
        lCursor = (slot + 1) % MAXL;
        la[slot] = a; lb[slot] = b; lt[slot] = -delay; lLife[slot] = life; lKind[slot] = kind; lStr[slot] = str; lDraw[slot] = draw;
      }
      function killLinksOf(i) { for (let k = 0; k < MAXL; k++) if (lt[k] !== -1 && lKind[k] === 0 && (la[k] === i || lb[k] === i)) lt[k] = -1; }
      const used = new Uint8Array(MAXB);
      function chain(len, reach, life, str, delay0) {
        // random walk to nearest unvisited neighbours -> constellation-like chains
        let tries = 0, i = -1;
        while (tries++ < 30) { const c = (rand() * NB) | 0; if (visible[c] && !pinOn[c] && pz[c] - camZ < 17) { i = c; break; } }
        if (i < 0) return;
        used.fill(0); used[i] = 1;
        const r2 = reach * reach;
        let delay = delay0;
        for (let s = 0; s < len; s++) {
          let best = -1, bd = r2;
          for (let j = 0; j < NB; j++) {
            if (used[j] || pinOn[j] || !visible[j] || pz[j] - camZ > 19) continue;
            const dx = px[j] - px[i], dy = py[j] - py[i], dz = (pz[j] - pz[i]) * 0.6;
            const d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < bd) { bd = d2; best = j; }
          }
          if (best < 0) break;
          addLink(i, best, delay, life, 0, str, 0.11 + 0.05 * rand());
          used[best] = 1; glow[best] = Math.max(glow[best], str);
          delay += 0.03 + 0.025 * rand();
          if (rand() < 0.22 && s < len - 1) continue; // branch from same star
          i = best;
        }
        glow[i] = Math.max(glow[i], str);
      }

      // ----- meteors -----
      const mT = new Float32Array(MAXM).fill(9), mX = new Float32Array(MAXM), mY = new Float32Array(MAXM), mZ = new Float32Array(MAXM);
      const mDX = new Float32Array(MAXM), mDY = new Float32Array(MAXM), mLife = new Float32Array(MAXM);
      let lastMeteor = -9;
      function meteor(camZ, t) {
        let k = 0;
        for (let i = 1; i < MAXM; i++) if (mT[i] > mT[k]) k = i;
        mT[k] = 0; mZ[k] = camZ + 12 + rand() * 8;
        const s = (mZ[k] - camZ) * 0.6;
        const fromLeft = rand() < 0.5;
        mX[k] = (fromLeft ? -1 : 1) * s * (0.4 + rand() * 0.9); mY[k] = s * (0.25 + rand() * 0.45);
        const a = (fromLeft ? -0.35 : Math.PI + 0.35) + (rand() - 0.5) * 0.4;
        const sp = s * (1.5 + rand() * 0.8);
        mDX[k] = Math.cos(a) * sp; mDY[k] = Math.sin(a) * sp * (fromLeft ? 1 : -1) - s * 0.35; mLife[k] = 0.8 + rand() * 0.4;
        lastMeteor = t;
      }

      // ----- figure -----
      let figT = 99, figName = 'halo', figPts = 0, dropCount = 0, barDur = 2;
      const figStar = new Int16Array(32);
      function startFigure(camZ, bpm, instant) {
        const S = ctx.settings;
        figName = S.figure && S.figure !== 'cycle' && FIGS[S.figure] ? S.figure : FIG_ORDER[dropCount % FIG_ORDER.length];
        dropCount++;
        const F = FIGS[figName];
        barDur = (60 / clamp(bpm || 120, 70, 180)) * 4;
        figT = instant ? FORM_T : 0; figPts = F.pts.length;
        for (let i = 0; i < NB; i++) { pinOn[i] = 0; }
        for (let k = 0; k < MAXL; k++) if (lKind[k] === 0) lt[k] = lt[k] >= 0 ? Math.max(lt[k], lLife[k] - 0.4) : -1;
        const D = 10, R = Math.tan(FOV / 2) * D * 0.7;
        for (let p = 0; p < figPts; p++) {
          const fx = F.pts[p][0] * R, fy = F.pts[p][1] * R;
          let best = -1, bd = 1e9;
          for (let i = 0; i < NB; i++) {
            if (pinOn[i]) continue;
            const rel = hz[i] - camZ;
            const dx = hx[i] - fx * rel / D, dy = hy[i] - fy * rel / D;
            const d2 = dx * dx + dy * dy + (rel - D) * (rel - D) * 0.02;
            if (d2 < bd) { bd = d2; best = i; }
          }
          if (best < 0) break;
          pinOn[best] = 1; figStar[p] = best; tx[best] = fx; ty[best] = fy; glow[best] = 1;
        }
        for (let k = 0; k < F.edges.length; k++) addLink(figStar[F.edges[k][0]], figStar[F.edges[k][1]], instant ? -1 : 0.12 + k * 0.022, 99, 1, 1, 0.24);
      }

      const P = new Float32Array(16), V = new Float32Array(16), VP = new Float32Array(16);
      const FOV = 1.0;
      let W = 1, H = 1, camZ = 0, prevSec = '', wBuild = 0, wDrop = 0, wBreak = 0, buildT = 0, hatN = 0, hatE = 0, kickE = 0, lastPal = '';
      const cols = new Float32Array(15);
      const CV = [0, 1, 2, 3, 4].map((i) => cols.subarray(i * 3, i * 3 + 3));
      const PO = { trails: 0, th: 0, k1: 0, k2: 0, exp: 1, time: 0, bg: null };
      function syncPal() {
        const pal = ctx.palette;
        if (pal.id === lastPal) return;
        lastPal = pal.id;
        for (let i = 0; i < 5; i++) {
          const c = pal.id === 'dot' && i === 2 ? [255, 240, 228] : pal.rgb[i];
          for (let j = 0; j < 3; j++) cols[i * 3 + j] = Math.pow(c[j] / 255, 2.2);
        }
      }
      for (let i = 0; i < MAXB; i++) seedBright(i, 0);

      return {
        resize(w, h) {
          W = w; H = h;
          post.resize(w, h);
          const q = QUAL[ctx.quality] ? ctx.quality : 'full';
          const nw = Math.max(2, (w / QUAL[q].nebDiv) | 0), nh = Math.max(2, (h / QUAL[q].nebDiv) | 0);
          if (!nebRT) nebRT = G.createTarget(nw, nh); else nebRT.resize(nw, nh);
        },

        frame(audio, t, dt) {
          const q = QUAL[ctx.quality] ? ctx.quality : 'full';
          if (q !== builtQ) { builtQ = q; buildField(q); NB = QUAL[q].nb; }
          syncPal();
          const S = ctx.settings;
          const home = ctx.mode === 'home';
          const K = ctx.intensity * (home ? 0.55 : 1);
          const ts = home ? 0.6 : 1;
          const sec = audio.section;
          const snap = prevSec === '';
          const k = snap ? 1 : Math.min(1, dt * 1.5);
          if (sec === 'build') buildT += dt; else buildT = 0;
          const tension = sec === 'build' ? clamp(Math.max(buildT / 14, (audio.air - 0.2) * 1.6)) : 0;
          wBuild += (tension - wBuild) * k;
          wDrop += ((sec === 'drop' ? 1 : 0) - wDrop) * k;
          wBreak += ((sec === 'break' ? 1 : 0) - wBreak) * (snap ? 1 : Math.min(1, dt * 0.6));

          // onsets (snappy attack, crisp rhythmic decay)
          if (audio.hat.hit) { hatN = (hatN + 1) % 997; hatE = (0.65 + 0.85 * audio.hat.strength) * K; }
          hatE *= Math.exp(-dt * 11);
          if (audio.kick.hit) kickE = Math.max(kickE, (0.55 + 0.65 * audio.kick.strength) * K);
          else if (audio.beat) kickE = Math.max(kickE, 0.45 * K);
          kickE *= Math.exp(-dt * 8.5);

          // camera dolly surges with bass and beats, drifts softly in quiet breaks
          camZ += dt * ts * (0.14 + 0.85 * audio.level * K + 1.15 * kickE + 1.6 * wBuild * wBuild + 0.6 * wDrop - 0.12 * wBreak);
          const cx = 0.7 * Math.sin(t * 0.031) + 0.25 * Math.sin(t * 0.083), cy = 0.4 * Math.sin(t * 0.023);
          const asp = W / H;
          persp(P, FOV, asp, 0.1, 80);
          lookAt(V, cx, cy, camZ, cx * 0.4 + 0.4 * Math.sin(t * 0.017), cy * 0.4, camZ + 10);
          mul(VP, P, V);
          const pxs = H / (2 * Math.tan(FOV / 2));

          // drop -> figure
          if ((audio.drop || (sec === 'drop' && prevSec !== 'drop')) && figT > 3) startFigure(camZ, audio.bpm, snap && !audio.drop);
          figT += dt;
          const formT = FORM_T, holdEnd = formT + barDur, relEnd = holdEnd + 1.8;
          let figW = 0;
          if (figT < formT) { const u = figT / formT; figW = 1 - Math.pow(1 - u, 3); }
          else if (figT < holdEnd) figW = 1;
          else if (figT < relEnd) { const u = (figT - holdEnd) / (relEnd - holdEnd); figW = 1 - u * u * (3 - 2 * u); }
          if (figT >= relEnd && figT < 90) {
            for (let i = 0; i < NB; i++) pinOn[i] = 0;
            for (let kk = 0; kk < MAXL; kk++) if (lKind[kk] === 1) lt[kk] = -1;
            figT = 99;
          }
          const figActive = figT < relEnd;
          const figPulse = 1 + 0.035 * kickE;
          const D = 10;

          // bright stars: wrap, drift, pin, project
          for (let i = 0; i < NB; i++) {
            let rel = hz[i] - camZ;
            if (!pinOn[i] && rel < BZ0 - 0.5) { seedBright(i, camZ, camZ + BZ1 - rand() * 2); killLinksOf(i); rel = hz[i] - camZ; }
            else if (!pinOn[i] && rel > BZ1 + 1) { seedBright(i, camZ, camZ + BZ0 + rand() * 2); killLinksOf(i); rel = hz[i] - camZ; }
            age[i] += dt;
            const dr = 0.06 * Math.sin(t * 0.21 + bsd[i]);
            let x = hx[i] + dr, y = hy[i] + 0.05 * Math.cos(t * 0.17 + bsd[i] * 1.3), z = hz[i];
            if (pinOn[i]) {
              const w = clamp(figW * 1.08 - (i % 7) * 0.012);
              x = lerp(x, cx + tx[i] * figPulse, w); y = lerp(y, cy + ty[i] * figPulse, w); z = lerp(z, camZ + D, w);
              pin[i] = w;
            } else pin[i] = 0;
            px[i] = x; py[i] = y; pz[i] = z;
            const cw = VP[3] * x + VP[7] * y + VP[11] * z + VP[15];
            const nx = (VP[0] * x + VP[4] * y + VP[8] * z + VP[12]) / cw, ny = (VP[1] * x + VP[5] * y + VP[9] * z + VP[13]) / cw;
            sx[i] = nx; sy[i] = ny;
            visible[i] = cw > 1 && Math.abs(nx) < 0.92 && Math.abs(ny) < 0.9 ? 1 : 0;
            glow[i] *= Math.exp(-dt * 0.45);
          }

          // seed links on first frame so the section reads immediately
          if (snap) {
            const n = sec === 'build' ? 10 : sec === 'drop' ? 0 : sec === 'break' ? 1 : 3;
            for (let j = 0; j < n; j++) chain(3 + ((rand() * 3) | 0), 4.2 + 2 * wBuild, 2.6 + rand(), 0.7 + 0.3 * wBuild, -rand() * 1.2);
          }
          // links on beats; build makes them denser and brighter
          const reach = 3.6 + 2.8 * wBuild + 1.2 * wDrop - 0.8 * wBreak;
          const lstr = (0.55 + 0.5 * wBuild + 0.25 * wDrop) * (home ? 0.6 : 1);
          if (audio.beat && !figActive) {
            const n = Math.round((1 + 3.5 * wBuild + 1.8 * wDrop - 0.5 * wBreak) * (home ? 0.7 : 1) * clamp(ctx.intensity, 0.5, 1.5));
            for (let j = 0; j < Math.max(sec === 'break' ? 0 : 1, n); j++) chain(2 + ((rand() * (3 + 3 * wBuild)) | 0), reach, 2.2 + rand() * 1.1 - 0.8 * wBuild, lstr, j * 0.02);
          }
          if (audio.snare.hit && !figActive) {
            chain(2 + (wBuild > 0.3 ? 1 : 0), reach, 1.4, lstr * 0.9, 0);
            if (t - lastMeteor > (sec === 'drop' ? 0.25 : 0.55) && rand() < (home ? 0.55 : 0.85)) meteor(camZ, t);
          }

          // ----- nebula -----
          const nebOn = S.nebula !== false;
          if (nebOn) {
            nebRT.bind();
            gl.disable(gl.BLEND);
            gl.useProgram(pNeb);
            gl.uniform2f(uN.u_off, cx * 0.04 + camZ * 0.006, cy * 0.04);
            gl.uniform1f(uN.u_asp, asp);
            gl.uniform1f(uN.u_time, t);
            const breathe = 1 + 0.25 * wBreak * Math.sin(t * 0.8);
            gl.uniform1f(uN.u_amt, (0.08 + 0.14 * audio.bass * K + 0.08 * kickE + 0.07 * wBuild + 0.05 * wDrop + 0.06 * wBreak + 0.06 * audio.lowMid * K) * breathe * (home ? 0.8 : 1));
            gl.uniform1f(uN.u_warm, wBuild + 0.5 * wDrop + 0.6 * kickE);
            gl.uniform3fv(uN.u_c0, CV[0]); gl.uniform3fv(uN.u_c1, CV[1]);
            gl.uniform3fv(uN.u_c3, CV[3]); gl.uniform3fv(uN.u_c4, CV[4]);
            G.drawFullscreen();
          }

          // ----- scene -----
          post.scene.bind();
          gl.disable(gl.BLEND);
          gl.useProgram(pBg);
          gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, nebRT.texture);
          gl.uniform1i(uBg.u_neb, 0); gl.uniform1f(uBg.u_on, nebOn ? 1 : 0);
          G.drawFullscreen();

          gl.enable(gl.BLEND);
          gl.blendFunc(gl.ONE, gl.ONE);
          gl.useProgram(pStar);
          gl.uniformMatrix4fv(uS.u_vp, false, VP);
          gl.uniform1f(uS.u_pxs, pxs);
          gl.uniform1f(uS.u_focus, 9);
          gl.uniform1f(uS.u_coc, H * 0.0042);
          gl.uniform1f(uS.u_time, t);
          gl.uniform1f(uS.u_tw, 0.35 + 0.6 * audio.high * K);
          gl.uniform1f(uS.u_hatN, hatN);
          gl.uniform1f(uS.u_hatE, hatE);
          gl.uniform1f(uS.u_hatD, 0.025 + 0.03 * wBuild);
          gl.uniform1f(uS.u_kick, kickE);
          gl.uniform1f(uS.u_minPx, QUAL[q].minPx);
          gl.uniform3fv(uS.u_c0, CV[0]); gl.uniform3fv(uS.u_c1, CV[1]);
          gl.uniform3fv(uS.u_c2, CV[2]); gl.uniform3fv(uS.u_c4, CV[4]);
          // field
          gl.uniform1f(uS.u_camZ, camZ); gl.uniform1f(uS.u_wrap, WRAP); gl.uniform1f(uS.u_sharp, 0);
          gl.uniform1f(uS.u_bright, (0.9 + 0.35 * wBuild + 0.1 * wDrop) * (home ? 0.6 : 1));
          const dens = clamp(+S.density || 1, 0.4, 1.6);
          gl.bindVertexArray(fvao);
          gl.drawArrays(gl.POINTS, 0, Math.min(fieldN, (QUAL[q].n * dens) | 0));

          // bright stars
          let nb = 0;
          for (let i = 0; i < NB; i++) {
            const rel = pz[i] - camZ;
            const f = pin[i] > 0 ? 1 : clamp((BZ1 - rel) / 5) * clamp((rel - BZ0 + 0.5) / 1.2) * clamp(age[i] * 0.7);
            if (f <= 0.001) continue;
            const o = nb * 8;
            bData[o] = px[i]; bData[o + 1] = py[i]; bData[o + 2] = pz[i]; bData[o + 3] = bsd[i];
            bData[o + 4] = bsz[i] * (1 + 0.9 * glow[i] + 0.8 * pin[i]) * (1 + 0.25 * kickE * (glow[i] + pin[i])); bData[o + 5] = 0.3; bData[o + 6] = 0.3;
            bData[o + 7] = f * (1.2 + 3.5 * glow[i] + 3 * pin[i]);
            nb++;
          }
          gl.uniform1f(uS.u_wrap, 0); gl.uniform1f(uS.u_sharp, 0.75);
          gl.uniform1f(uS.u_bright, (1 + 0.3 * wBuild) * (home ? 0.6 : 1));
          gl.bindBuffer(gl.ARRAY_BUFFER, bbo);
          gl.bufferSubData(gl.ARRAY_BUFFER, 0, bData, 0, nb * 8);
          gl.bindVertexArray(bvao);
          gl.drawArrays(gl.POINTS, 0, nb);

          // links + meteors
          let nl = 0;
          const st = S.links === 'thread' ? 0 : S.links === 'dotted' ? 2 : 1;
          const dpr = Math.max(1, H / 900);
          const baseW = (st === 0 ? 0.9 : st === 2 ? 1.3 : 2.4) * dpr * (q === 'mini' ? 0.8 : 1);
          for (let kk = 0; kk < MAXL; kk++) {
            if (lt[kk] === -1) continue;
            lt[kk] += dt;
            if (lt[kk] < 0) continue;
            const kind = lKind[kk];
            const life = kind === 1 ? relEnd : lLife[kk];
            if (lt[kk] > life) { lt[kk] = -1; continue; }
            const a = la[kk], b = lb[kk];
            const prog = clamp(lt[kk] / lDraw[kk]);
            let alpha;
            if (kind === 1) alpha = figW * (1.6 + 0.6 * kickE);
            else alpha = lStr[kk] * clamp((life - lt[kk]) / (life * 0.6)) * (1 + 0.4 * kickE);
            if (alpha <= 0.002) continue;
            const o = nl * 12;
            lData[o] = px[a]; lData[o + 1] = py[a]; lData[o + 2] = pz[a]; lData[o + 3] = prog;
            lData[o + 4] = px[b]; lData[o + 5] = py[b]; lData[o + 6] = pz[b]; lData[o + 7] = alpha;
            const ci = kind === 1 ? 0 : (kk % 5 === 0 ? 1 : 0);
            const warm = kind === 1 ? 1.4 : 0.9;
            lData[o + 8] = cols[ci * 3] * warm; lData[o + 9] = cols[ci * 3 + 1] * warm; lData[o + 10] = cols[ci * 3 + 2] * warm;
            lData[o + 11] = baseW * (kind === 1 ? 1.25 : 1);
            nl++;
          }
          for (let m = 0; m < MAXM; m++) {
            if (mT[m] > mLife[m]) continue;
            mT[m] += dt;
            const u = mT[m] / mLife[m];
            if (u >= 1) continue;
            const hxp = mX[m] + mDX[m] * mT[m], hyp = mY[m] + mDY[m] * mT[m];
            const tl = 0.16 + 0.1 * Math.min(1, u * 4);
            const o = nl * 12;
            lData[o] = hxp - mDX[m] * tl; lData[o + 1] = hyp - mDY[m] * tl; lData[o + 2] = mZ[m]; lData[o + 3] = 1;
            lData[o + 4] = hxp; lData[o + 5] = hyp; lData[o + 6] = mZ[m]; lData[o + 7] = Math.sin(u * Math.PI) * 2.2 * (home ? 0.5 : 1);
            lData[o + 8] = cols[6]; lData[o + 9] = cols[7]; lData[o + 10] = cols[8]; lData[o + 11] = -2.0 * dpr;
            nl++;
          }
          if (nl) {
            gl.useProgram(pLine);
            gl.uniformMatrix4fv(uL.u_vp, false, VP);
            gl.uniform2f(uL.u_res, W, H);
            gl.uniform1f(uL.u_style, st);
            gl.uniform1f(uL.u_dpr, dpr);
            gl.bindBuffer(gl.ARRAY_BUFFER, lbo);
            gl.bufferSubData(gl.ARRAY_BUFFER, 0, lData, 0, nl * 12);
            gl.bindVertexArray(lvao);
            gl.drawArraysInstanced(gl.TRIANGLES, 0, 6, nl);
          }
          gl.bindVertexArray(null);
          prevSec = sec;

          PO.trails = 0;
          PO.th = 0.1;
          PO.k1 = home ? 0.55 : 0.85;
          PO.k2 = QUAL[q].bloom2 ? (home ? 0.4 : 0.7) : 0;
          PO.exp = home ? 0.65 : 1.0;
          PO.time = t;
          PO.bg = ctx.palette.bgRgb;
          post.finish(PO);
        },

        dispose() {
          pinOn.fill(0);
          lt.fill(-1);
        },
      };
    },
  });
})();
