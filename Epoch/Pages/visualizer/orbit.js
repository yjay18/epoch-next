/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Orbit — a 3D Keplerian particle galaxy (WebGL2).
 * Rings orbit at differential (Kepler) speeds under a slowly orbiting tilted camera.
 * Bass breathes the rings, kicks send a ripple and launch comets, snares glint a ring,
 * hats sparkle random stars. Build tightens and speeds the disc; the drop is a supernova
 * (shockwave ring, scatter, re-settle); the break loosens it into a drifting nebula.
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
  const VS_STARS = `#version 300 es
precision highp float;
layout(location=0) in vec4 a0; // R, phase, yoff, seed
layout(location=1) in vec4 a1; // t01, kind, size, csel
uniform mat4 u_vp;
uniform float u_orbT, u_time, u_breath, u_tight, u_novaT, u_novaA, u_neb, u_hatN, u_hatE, u_hatD;
uniform float u_jet;
uniform float u_snRing, u_snE, u_kickR, u_kickA, u_pxs, u_bright, u_shockR, u_shockA, u_nr, u_beat, u_minPx;
uniform vec3 u_c0, u_c1, u_c2, u_c3, u_c4;
out vec3 v_col;
float h1(float n){ return fract(sin(n * 12.9898) * 43758.5453); }
void main(){
  float R = a0.x, ph = a0.y, yo = a0.z, sd = a0.w;
  float t01 = a1.x, kind = a1.y, sz = a1.z, cs = a1.w;
  vec3 p; vec3 col; float bri;
  if (kind > 2.5) {
    // supernova shockwave ring (in the disc plane, slightly puffed)
    float r = u_shockR * (cs < 0.3 ? 1.12 : 1.0) * (1.0 + (sd - 0.5) * (cs < 0.3 ? 0.12 : 0.03) * (0.4 + u_shockR));
    p = vec3(cos(ph) * r, yo * (0.25 + 0.5 * u_shockR), sin(ph) * r);
    col = mix(u_c2, u_c0, smoothstep(0.2, 1.0, cs)) * (1.0 + 1.5 * step(0.93, cs));
    bri = u_shockA * (cs < 0.3 ? 0.8 : 2.6) * (0.6 + 0.8 * h1(sd * 77.0));
    sz *= (cs < 0.3 ? 1.0 : 0.7) * (1.0 + 0.4 * u_shockR);
  } else {
    float Rb = R * (1.0 + u_breath * (0.28 + 0.72 * (1.0 - t01)));
    Rb *= 1.0 - u_tight * (0.12 + 0.26 * t01);
    float rip = R - u_kickR;
    Rb += u_kickA * 0.13 * exp(-rip * rip * 42.0);
    float om = 0.36 * pow(max(R, 0.08), -1.5);
    if (kind > 0.5 && kind < 1.5) om *= 0.93;
    float ang = ph + om * u_orbT;
    float thick = (1.0 - 0.85 * u_tight) * (1.0 + 3.0 * u_neb);
    p = vec3(cos(ang) * Rb, yo * thick, sin(ang) * Rb);
    if (u_neb > 0.001) {
      float tt = u_time * 0.12;
      p += u_neb * 0.13 * vec3(
        sin(p.z * 3.1 + tt * 1.7 + sd * 6.28) + 0.5 * sin(p.y * 7.0 + tt),
        0.7 * sin(p.x * 2.7 + tt * 1.3 + sd * 3.1),
        sin(p.x * 2.3 - p.y * 4.0 + tt * 1.5) + 0.5 * sin(p.z * 5.0 - tt));
    }
    if (u_novaA > 0.001) {
      vec3 rd = normalize(vec3(cos(ang), (h1(sd * 91.7) - 0.5) * 1.3, sin(ang))
                + 0.45 * vec3(h1(sd * 13.1) - 0.5, h1(sd * 7.3) - 0.5, h1(sd * 3.9) - 0.5));
      float f = smoothstep(0.0, 0.4, u_shockR - R) * exp(-u_novaT * 0.38);
      p += rd * u_novaA * f * (0.18 + 0.95 * h1(sd * 57.3) * h1(sd * 21.1)) * (0.45 + R);
    }
    if (kind < 0.5) {
      float tc = t01 + (cs - 0.5) * 0.35;
      col = mix(mix(u_c2, u_c1, smoothstep(-0.1, 0.3, tc)), u_c0, smoothstep(0.15, 0.55, tc));
      col = mix(col, u_c3, smoothstep(0.75, 1.15, tc) * 0.55);
      if (cs > 0.92) col = mix(col, u_c2, 0.7);
      col = mix(col, u_c2, u_tight * 0.12);
      bri = 0.55 + 0.45 * h1(sd * 5.1);
      if (abs(t01 * (u_nr - 1.0) - u_snRing) < 0.5) bri *= 1.0 + u_snE * 2.8;
    } else if (kind < 1.5) {
      col = cs < 0.55 ? u_c0 * 0.8 : (cs < 0.78 ? u_c3 : u_c4);
      bri = 0.28 + 0.25 * u_neb;
    } else {
      col = mix(u_c1, u_c2, cs);
      bri = 0.9;
      if (cs < 0.45 && u_jet > 0.001) {
        // polar jets: build tension
        float s = fract(sd * 0.0137 + u_time * (0.35 + 0.5 * u_jet));
        float side = cs < 0.225 ? 1.0 : -1.0;
        float jr = 0.012 + 0.07 * s * s + 0.01 * h1(sd);
        float ja = ph + u_time * 5.0;
        vec3 jp = vec3(cos(ja) * jr, side * (0.03 + s * (0.5 + 0.9 * u_jet)), sin(ja) * jr);
        p = mix(p, jp, u_jet);
        col = mix(col, mix(u_c2, u_c0, s), u_jet);
        bri = mix(bri, 1.6 * (1.0 - s) * (1.0 - s), u_jet);
      }
    }
    float sp = step(h1(sd * 311.7 + u_hatN * 17.13), u_hatD) * u_hatE;
    bri += sp * 3.0; col = mix(col, u_c2, min(sp, 1.0) * 0.6); sz *= 1.0 + sp * 0.8;
    float fr = (R - u_shockR) * 7.0;
    float heat = u_novaA * exp(-fr * fr) * exp(-u_novaT * 0.3);
    col = mix(col, u_c2, clamp(heat, 0.0, 0.7));
    bri *= 1.0 + 2.5 * heat;
    bri *= 1.0 + 0.62 * u_beat * (0.35 + 0.65 * (1.0 - t01));
    sz *= 1.0 + 0.24 * u_beat * (0.4 + 0.6 * (1.0 - t01));
  }
  vec4 cp = u_vp * vec4(p, 1.0);
  gl_Position = cp;
  float ps = sz * u_pxs / max(cp.w, 0.05);
  float a = 1.0;
  if (ps < u_minPx) { a = (ps * ps) / (u_minPx * u_minPx); ps = u_minPx; }
  gl_PointSize = min(ps, 96.0);
  bri *= clamp(3.0 / cp.w, 0.55, 1.5);
  v_col = col * bri * a * u_bright;
}`;
  const FS_STARS = `#version 300 es
precision highp float;
in vec3 v_col; out vec4 o;
void main(){
  vec2 d = gl_PointCoord - 0.5;
  float r2 = dot(d, d) * 4.0;
  float a = exp(-r2 * 5.0) + 0.6 * exp(-r2 * 26.0);
  o = vec4(v_col * a, 1.0);
}`;
  const VS_COMET = `#version 300 es
precision highp float;
layout(location=0) in vec4 a_p; // xyz, size
layout(location=1) in vec4 a_c; // rgb (premult), unused
uniform mat4 u_vp; uniform float u_pxs, u_minPx;
out vec3 v_col;
void main(){
  vec4 cp = u_vp * vec4(a_p.xyz, 1.0);
  gl_Position = cp;
  float ps = a_p.w * u_pxs / max(cp.w, 0.05);
  float a = 1.0;
  if (ps < u_minPx) { a = ps * ps / (u_minPx * u_minPx); ps = u_minPx; }
  gl_PointSize = min(ps, 128.0);
  v_col = a_c.rgb * a;
}`;
  const FS_BG = `#version 300 es
precision highp float;
in vec2 v_uv; out vec4 o;
uniform vec2 u_core; uniform float u_res; uniform float u_asp, u_coreI, u_coreR, u_neb, u_time;
uniform vec3 u_c0, u_c1, u_c3, u_c4;
float hash(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vn(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);
  return mix(mix(hash(i), hash(i+vec2(1,0)), f.x), mix(hash(i+vec2(0,1)), hash(i+vec2(1,1)), f.x), f.y); }
float fbm(vec2 p){ float s = 0.0, a = 0.5; for (int i = 0; i < 4; i++){ s += a * vn(p); p = p * 2.03 + 7.1; a *= 0.5; } return s; }
void main(){
  vec2 q = (v_uv - 0.5) * vec2(u_asp, 1.0);
  vec2 c = (u_core - 0.5) * vec2(u_asp, 1.0);
  float t = u_time * 0.015;
  float n1 = fbm(q * 2.2 + vec2(t, -t * 0.6));
  float n2 = fbm(q * 3.7 - vec2(t * 0.8, t) + n1);
  float cloud = smoothstep(0.42, 0.95, n2) * (0.35 + 0.65 * n1);
  vec3 col = mix(u_c4, u_c3, n1) * cloud * (0.004 + 0.05 * u_neb) + u_c0 * smoothstep(0.55, 1.0, n2) * 0.008 * (0.3 + u_neb);
  float d = length(q - c);
  float r = u_coreR;
  col += u_coreI * (u_c1 * 1.4 * exp(-d * d / (r * r * 0.03)) + u_c0 * 0.45 * exp(-d * d / (r * r * 0.25)) + u_c0 * 0.035 * r / (d + r * 0.3));
  vec2 gp = v_uv * vec2(u_asp, 1.0) * 90.0;
  vec2 g = floor(gp);
  float s = hash(g);
  vec2 off = vec2(hash(g + 3.1), hash(g + 7.7)) * 0.8 + 0.1;
  float sd = length(fract(gp) - off) * u_res;
  col += vec3(0.5, 0.48, 0.45) * step(0.965, s) * exp(-sd * sd * 1.2) * (0.55 + 0.45 * sin(u_time * (0.6 + s * 2.0) + s * 50.0));
  o = vec4(col, 1.0);
}`;

  const QUAL = {
    full: { n: 64000, bloom2: true, minPx: 1.4 },
    home: { n: 34000, bloom2: true, minPx: 1.4 },
    mini: { n: 14000, bloom2: true, minPx: 1.3 },
    tile: { n: 6500, bloom2: false, minPx: 1.2 },
  };
  const MAXC = 18, CS = 44; // comets, samples per comet

  EpochViz.register({
    id: 'orbit',
    name: 'Orbit',
    description: 'A 3D particle galaxy: bass breathes the rings, kicks launch comets, and the drop goes supernova.',
    kind: 'gl',
    accent: '255,106,26',
    settings: [
      { key: 'rings', label: 'Rings', type: 'range', min: 3, max: 9, step: 1, default: 6 },
      { key: 'tilt', label: 'Tilt', type: 'range', min: 10, max: 85, step: 1, default: 64 },
      { key: 'trails', label: 'Trails', type: 'range', min: 0, max: 1, step: 0.05, default: 0.5 },
    ],
    create(ctx) {
      const G = ctx.gl;
      const gl = G.gl;
      const rand = ctx.rand;
      const post = EpochVizBloom.makePost(G, FS_COMP);

      const pStars = G.createProgram(VS_STARS, FS_STARS);
      const pComet = G.createProgram(VS_COMET, FS_STARS);
      const pBg = G.createFullscreenProgram(FS_BG);
      const uni = (p, list) => { const o = {}; for (const n of list) o[n] = gl.getUniformLocation(p, n); return o; };
      const uS = uni(pStars, ['u_vp', 'u_orbT', 'u_time', 'u_breath', 'u_tight', 'u_novaT', 'u_novaA', 'u_neb', 'u_hatN', 'u_hatE', 'u_hatD',
        'u_snRing', 'u_snE', 'u_kickR', 'u_kickA', 'u_pxs', 'u_bright', 'u_shockR', 'u_shockA', 'u_nr', 'u_beat', 'u_minPx',
        'u_c0', 'u_c1', 'u_c2', 'u_c3', 'u_c4', 'u_jet']);
      const uC = uni(pComet, ['u_vp', 'u_pxs', 'u_minPx']);
      const uB = uni(pBg, ['u_res', 'u_core', 'u_asp', 'u_coreI', 'u_coreR', 'u_neb', 'u_time', 'u_c0', 'u_c1', 'u_c3', 'u_c4']);

      const vbo = G.createBuffer();
      const vao = G.createVertexArray();
      gl.bindVertexArray(vao);
      gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
      gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0, 4, gl.FLOAT, false, 32, 0);
      gl.enableVertexAttribArray(1); gl.vertexAttribPointer(1, 4, gl.FLOAT, false, 32, 16);
      const cData = new Float32Array(MAXC * CS * 8);
      const cbo = G.createBuffer();
      const cvao = G.createVertexArray();
      gl.bindVertexArray(cvao);
      gl.bindBuffer(gl.ARRAY_BUFFER, cbo);
      gl.bufferData(gl.ARRAY_BUFFER, cData.byteLength, gl.DYNAMIC_DRAW);
      gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0, 4, gl.FLOAT, false, 32, 0);
      gl.enableVertexAttribArray(1); gl.vertexAttribPointer(1, 4, gl.FLOAT, false, 32, 16);
      gl.bindVertexArray(null);
      gl.bindBuffer(gl.ARRAY_BUFFER, null);

      let nMain = 0, nShock = 0, builtQ = '', builtNR = 0;
      function gauss() { return (rand() + rand() + rand() - 1.5) * 1.15; }
      function build(q, NR) {
        const N = QUAL[q].n;
        const shock = Math.round(N * 0.07);
        const main = N - shock;
        const d = new Float32Array(N * 8);
        let k = 0;
        const push = (R, ph, yo, t01, kind, sz, cs) => {
          d[k++] = R; d[k++] = ph; d[k++] = yo; d[k++] = rand() * 1000; d[k++] = t01; d[k++] = kind; d[k++] = sz; d[k++] = cs;
        };
        const ringR = (i) => (NR > 1 ? 0.3 + (i / (NR - 1)) * 0.72 : 0.6);
        let circ = 0;
        for (let i = 0; i < NR; i++) circ += ringR(i);
        const nRing = Math.round(main * 0.7), nDust = Math.round(main * 0.22), nBulge = main - nRing - nDust;
        const sizeK = q === 'mini' || q === 'tile' ? 1.35 : 1;
        for (let j = 0; j < nRing; j++) {
          let u = rand() * circ, i = 0;
          while (i < NR - 1 && u > ringR(i)) { u -= ringR(i); i++; }
          const wdt = 0.010 + 0.006 * i + (rand() < 0.2 ? 0.02 : 0);
          const R = ringR(i) + gauss() * wdt;
          push(R, rand() * TAU, gauss() * 0.012, NR > 1 ? i / (NR - 1) : 0.5, 0, (0.0055 + 0.006 * rand() * rand()) * sizeK, rand());
        }
        for (let j = 0; j < nDust; j++) {
          const R = 0.16 + Math.sqrt(rand()) * 1.15;
          push(R, rand() * TAU, gauss() * 0.03, clamp((R - 0.3) / 0.72), 1, (0.006 + 0.01 * rand()) * sizeK, rand());
        }
        for (let j = 0; j < nBulge; j++) {
          const R = 0.02 + Math.abs(gauss()) * 0.11;
          push(R, rand() * TAU, gauss() * 0.05 * (1.2 - R * 4), 0, 2, (0.006 + 0.006 * rand()) * sizeK, rand());
        }
        for (let j = 0; j < shock; j++) push(1, rand() * TAU, gauss() * 0.05, 1, 3, (0.006 + 0.008 * rand()) * sizeK, rand());
        gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
        gl.bufferData(gl.ARRAY_BUFFER, d, gl.STATIC_DRAW);
        gl.bindBuffer(gl.ARRAY_BUFFER, null);
        nMain = main; nShock = shock;
      }

      // comets
      const comets = [];
      for (let i = 0; i < MAXC; i++) comets.push({ age: 9, a0: 0, sp: 1, y: 0, hue: 0, life: 2.6, big: 1 });
      let cometRot = 0;
      function launch(strength, big) {
        let c = comets[0];
        for (const k of comets) if (k.age > c.age) c = k;
        c.age = 0; c.a0 = rand() * TAU; c.sp = (0.9 + rand() * 0.5) * (rand() < 0.5 ? 1 : -1);
        c.y = (rand() - 0.5) * 0.5; c.hue = rand(); c.life = 2.2 + rand() * 1.2; c.big = big * (0.7 + 0.5 * strength);
      }
      function cometPos(c, age, out, o) {
        const r = 0.1 + 1.05 * Math.pow(age, 0.75);
        const a = c.a0 + c.sp * (2.4 * age - 0.35 * age * age);
        out[o] = Math.cos(a) * r; out[o + 1] = c.y * age * 0.35 + Math.sin(age * 3 + c.a0) * 0.02; out[o + 2] = Math.sin(a) * r;
      }

      // state
      const P = new Float32Array(16), V = new Float32Array(16), VP = new Float32Array(16);
      let W = 1, H = 1, orbT = 0, breath = 0, tight = 0, neb = 0, novaT = 99, novaA = 0, shockA = 0;
      let hatN = 0, hatE = 0, snE = 0, snRing = 0, kickR = 9, kickA = 0, buildT = 0, prevSec = '', camAz = 0, coreI = 0.6;
      let wBuild = 0, wDrop = 0, wBreak = 0, react = 1, dropCount = 0, lastPal = '';
      const cols = new Float32Array(15);
      const CV = [0, 1, 2, 3, 4].map((i) => cols.subarray(i * 3, i * 3 + 3));
      const PO = { trails: 0, th: 0, k1: 0, k2: 0, exp: 1, time: 0, bg: null };

      function syncPal() {
        const pal = ctx.palette;
        if (pal.id === lastPal) return;
        lastPal = pal.id;
        for (let i = 0; i < 5; i++) {
          const c = pal.id === 'dot' && i === 2 ? [255, 236, 220] : pal.rgb[i];
          // sRGB -> approx linear so additive mixing behaves
          for (let j = 0; j < 3; j++) cols[i * 3 + j] = Math.pow(c[j] / 255, 2.2);
        }
      }

      return {
        resize(w, h) {
          W = w; H = h;
          post.resize(w, h);
        },

        frame(audio, t, dt) {
          const q = QUAL[ctx.quality] ? ctx.quality : 'full';
          const S = ctx.settings;
          const NR = clamp(Math.round(+S.rings || 6), 3, 9);
          if (q !== builtQ || NR !== builtNR) { builtQ = q; builtNR = NR; build(q, NR); }
          syncPal();
          const mode = ctx.mode;
          const home = mode === 'home';
          const K = ctx.intensity * (home ? 0.5 : 1);
          const ts = home ? 0.55 : 1;
          const sec = audio.section;

          // section weights (smoothed)
          const k = Math.min(1, dt * 1.6);
          if (sec === 'build') buildT += dt; else buildT = Math.max(0, buildT - dt * 4);
          const tension = sec === 'build' ? clamp(Math.max(buildT / 14, (audio.air - 0.2) * 1.6)) : 0;
          const snap = prevSec === '';
          wBuild += (tension - wBuild) * (snap ? 1 : k);
          wDrop += ((sec === 'drop' ? 1 : 0) - wDrop) * (snap ? 1 : k * 0.6);
          wBreak += ((sec === 'break' ? 1 : 0) - wBreak) * (snap ? 1 : Math.min(1, dt * 0.5));

          if ((audio.drop || (sec === 'drop' && prevSec !== 'drop')) && novaT > 1) {
            novaT = 0; dropCount++;
            post.resetTrails();
            for (let i = 0; i < (home ? 2 : 6); i++) launch(1, 1.3);
          }
          prevSec = sec;
          novaT += dt * ts;
          const novaOn = novaT < 9;
          novaA = novaOn ? (home ? 0.45 : 1) * clamp(1 - (novaT - 6) / 3) : 0;
          shockA = novaT < 6 ? Math.exp(-novaT * 0.5) * clamp((6 - novaT) / 2) * (home ? 0.5 : 1.3) * clamp(novaT * 12) : 0;
          const shockR = 0.1 + 1.25 * (1 - Math.exp(-novaT * 1.7)) + novaT * 0.32;

          // audio-driven envelopes (snappy attack, crisp decay so every kick/snare/hat pops visibly)
          const breathTgt = (audio.bass * 0.34 + audio.sub * 0.14 + audio.kick.strength * 0.16) * K;
          breath += (breathTgt - breath) * Math.min(1, dt * (breathTgt > breath ? 26 : 10));
          tight = wBuild;
          neb = wBreak;
          if (audio.kick.hit) {
            kickR = 0.08; kickA = (0.75 + 0.85 * audio.kick.strength) * K;
            const n = sec === 'drop' ? 2 : 1;
            if (!(home && rand() < 0.5)) for (let i = 0; i < n; i++) launch(audio.kick.strength, sec === 'drop' ? 1.25 : 1.05);
          }
          kickR += dt * 2.3; kickA *= Math.exp(-dt * 4.2);
          if (audio.hat.hit) { hatN = (hatN + 1) % 997; hatE = (0.75 + 0.9 * audio.hat.strength) * K; }
          hatE *= Math.exp(-dt * 11);
          if (audio.snare.hit) { snRing = (rand() * NR) | 0; snE = (0.75 + 0.95 * audio.snare.strength) * K; }
          snE *= Math.exp(-dt * 7.5);

          const beatPop = clamp(Math.max(audio.kick.strength * 1.15, audio.pulse * 0.85) * K, 0, 1.4);
          const spd = (0.16 + 0.85 * audio.level * K + 0.55 * audio.mid * K + 0.95 * beatPop + 2.4 * wBuild * wBuild + 0.7 * wDrop - 0.25 * wBreak) * ts;
          orbT += dt * spd;
          const coreTgt = (0.28 + 0.72 * audio.bass * K + 0.65 * beatPop + 0.2 * wDrop + 0.5 * wBuild + 1.2 * novaA * Math.exp(-novaT * 2.2)) * (home ? 0.78 : 1);
          coreI += (coreTgt - coreI) * Math.min(1, dt * (coreTgt > coreI ? 28 : 11));

          // camera: slow mouse-free orbit
          camAz += dt * (0.045 + 0.05 * wBuild) * ts;
          const tilt = (clamp(+S.tilt || 64, 10, 85) * Math.PI) / 180;
          const el = Math.PI / 2 - tilt + 0.06 * Math.sin(t * 0.07);
          const asp = W / H;
          let dist = (2.75 - 0.45 * wBuild + 0.35 * wBreak + 0.5 * novaA * Math.exp(-novaT * 0.35) * clamp(novaT * 3)) / Math.min(1, asp * 0.85 + 0.15);
          if (mode === 'mini' || q === 'tile') dist *= 0.86;
          const az = camAz + 0.25 * Math.sin(t * 0.031);
          const ex = Math.cos(az) * Math.cos(el) * dist, ez = Math.sin(az) * Math.cos(el) * dist, ey = Math.sin(el) * dist;
          const fov = 0.78;
          persp(P, fov, asp, 0.05, 30);
          lookAt(V, ex, ey, ez, 0.03 * Math.sin(t * 0.05), -0.04, 0);
          mul(VP, P, V);
          const pxs = H / (2 * Math.tan(fov / 2));
          // core screen position
          const cw = VP[15] || 1;
          const cx = 0.5 + 0.5 * (VP[12] / cw), cy = 0.5 + 0.5 * (VP[13] / cw);

          // ----- scene -----
          post.scene.bind();
          gl.disable(gl.BLEND);
          gl.useProgram(pBg);
          gl.uniform2f(uB.u_core, cx, cy);
          gl.uniform1f(uB.u_asp, asp);
          gl.uniform1f(uB.u_res, H / 90);
          gl.uniform1f(uB.u_coreI, coreI);
          gl.uniform1f(uB.u_coreR, 0.22 * (2.75 / dist));
          gl.uniform1f(uB.u_neb, 0.35 + neb + 0.3 * wDrop);
          gl.uniform1f(uB.u_time, t);
          gl.uniform3fv(uB.u_c0, CV[0]); gl.uniform3fv(uB.u_c1, CV[1]);
          gl.uniform3fv(uB.u_c3, CV[3]); gl.uniform3fv(uB.u_c4, CV[4]);
          G.drawFullscreen();

          gl.enable(gl.BLEND);
          gl.blendFunc(gl.ONE, gl.ONE);
          gl.useProgram(pStars);
          gl.uniformMatrix4fv(uS.u_vp, false, VP);
          gl.uniform1f(uS.u_orbT, orbT);
          gl.uniform1f(uS.u_time, t);
          gl.uniform1f(uS.u_breath, breath);
          gl.uniform1f(uS.u_tight, tight);
          gl.uniform1f(uS.u_jet, clamp(wBuild * 1.3));
          gl.uniform1f(uS.u_novaT, novaT);
          gl.uniform1f(uS.u_novaA, novaA);
          gl.uniform1f(uS.u_neb, neb);
          gl.uniform1f(uS.u_hatN, hatN);
          gl.uniform1f(uS.u_hatE, hatE);
          gl.uniform1f(uS.u_hatD, 0.012 + 0.02 * wBuild + 0.008 * wDrop);
          gl.uniform1f(uS.u_snRing, snRing);
          gl.uniform1f(uS.u_snE, snE);
          gl.uniform1f(uS.u_kickR, kickR);
          gl.uniform1f(uS.u_kickA, kickA);
          gl.uniform1f(uS.u_pxs, pxs);
          const nScale = 64000 / QUAL[q].n;
          gl.uniform1f(uS.u_bright, (0.2 + 0.06 * wBuild + 0.05 * wDrop - 0.1 * wBreak) * Math.sqrt(nScale) * (home ? 0.75 : 1));
          gl.uniform1f(uS.u_shockR, shockR);
          gl.uniform1f(uS.u_shockA, shockA * nScale * 0.6);
          gl.uniform1f(uS.u_nr, NR);
          gl.uniform1f(uS.u_beat, beatPop * (sec === 'break' ? 0.45 : 1));
          gl.uniform1f(uS.u_minPx, QUAL[q].minPx);
          gl.uniform3fv(uS.u_c0, CV[0]); gl.uniform3fv(uS.u_c1, CV[1]);
          gl.uniform3fv(uS.u_c2, CV[2]); gl.uniform3fv(uS.u_c3, CV[3]);
          gl.uniform3fv(uS.u_c4, CV[4]);
          gl.bindVertexArray(vao);
          gl.drawArrays(gl.POINTS, 0, nMain);
          if (shockA > 0.002) gl.drawArrays(gl.POINTS, nMain, nShock);

          // comets
          let nc = 0;
          for (const c of comets) {
            c.age += dt * ts;
            if (c.age >= c.life) continue;
            const fade = clamp((c.life - c.age) / 0.8) * clamp(c.age * 8);
            const ci = c.hue < 0.6 ? 0 : c.hue < 0.85 ? 1 : 3;
            for (let s = 0; s < CS; s++) {
              const age = c.age - s * 0.014;
              if (age < 0) break;
              const o = nc * 8;
              cometPos(c, age, cData, o);
              const f = 1 - s / CS;
              const hot = s < 2 ? 1 : 0;
              const b = fade * f * f * (hot ? 1.6 : 0.6) * c.big * (home ? 0.5 : 1);
              cData[o + 3] = (hot ? 0.016 : 0.012 * (0.4 + 0.6 * f)) * c.big;
              const src = hot ? 6 : ci * 3;
              cData[o + 4] = cols[src] * b; cData[o + 5] = cols[src + 1] * b; cData[o + 6] = cols[src + 2] * b; cData[o + 7] = 0;
              nc++;
            }
          }
          if (nc) {
            gl.useProgram(pComet);
            gl.uniformMatrix4fv(uC.u_vp, false, VP);
            gl.uniform1f(uC.u_pxs, pxs);
            gl.uniform1f(uC.u_minPx, QUAL[q].minPx);
            gl.bindBuffer(gl.ARRAY_BUFFER, cbo);
            gl.bufferSubData(gl.ARRAY_BUFFER, 0, cData, 0, nc * 8);
            gl.bindVertexArray(cvao);
            gl.drawArrays(gl.POINTS, 0, nc);
          }
          gl.bindVertexArray(null);

          // ----- post -----
          const tr = clamp(+S.trails, 0, 1);
          const useTrails = q !== 'tile' && tr > 0.01;
          const decay = useTrails ? Math.pow(Math.min(0.975, 0.55 + 0.4 * tr + 0.3 * wBuild), dt * 60) : 0;
          PO.trails = decay;
          PO.th = 0.12;
          PO.k1 = home ? 0.6 : 0.9;
          PO.k2 = QUAL[q].bloom2 ? (home ? 0.5 : 0.85) : 0;
          PO.exp = home ? 0.62 : 1.0;
          PO.time = t;
          PO.bg = ctx.palette.bgRgb;
          post.finish(PO);
        },

        dispose() {
          // all GL objects were created through the scope; the host disposes it
          comets.length = 0;
        },
      };
    },
  });
})();
