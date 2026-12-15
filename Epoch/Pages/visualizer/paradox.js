/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Paradox — one continuous shot through impossible architecture. Flat tiles fold into stairs that loop back
 * on themselves, cubes line up into a triangle that cannot exist, towers grow storey by storey on the kick,
 * paper cut-outs extrude with the bass, a cube turns inside out, islands float over water that reflects
 * other buildings, an op-art pillar field plays the spectrum, an endless lattice flies past, arches spiral
 * into themselves, and three nocturne worlds stand under a total eclipse.
 *
 * There are no cuts and no screen-space transitions: one camera travels through one world. Every chapter
 * change is a morph played by one engine. Both chapters emit their pieces into scratch buffers, the pieces
 * are paired once (by size class, then by angle around the centre and height, so travel is short and paths do
 * not cross), and ONE set of pieces is drawn, each interpolated from its old pose to its new one: position
 * along a path, rotation by slerp, scale, material, emissive and shape (a shared morphable mesh blends box,
 * prism, cylinder, arch and ball in the vertex shader). Surplus pieces split out of, or fuse into, a sibling.
 * Twelve choreographies run on that engine (flatten to a 2D drawing and back, impossible alignment, fold,
 * fly-through, scale dive, ribbon, gravity turn, quarter-turn build, growth, ripple, lathe, sliding tiles).
 * Sky, sun, eclipse, fog and water change by interpolating their uniforms inside the world.
 *
 * Time is musical: morphs start on a bar line, last whole bars and land pieces on 8th and 16th notes; a
 * build holds the next morph in a tense in-between state that slams home when the drop fires. Kicks send a
 * wave through the pieces, snares snap a few of them a quarter turn, hats flick the small ones, and the
 * camera never stops travelling.
 *
 * Rendering: instanced pieces in one WebGL2 pass with a sun shadow map, 4x MSAA, fog, rim glow and soft
 * contact shading over a painted sky. Works completely standalone without lyrics; when lyrics are enabled,
 * painted letters extrude into 3D type as each word is sung and the chorus hook word rises as a monument.
 *
 * `pose()` and `trace()` on the instance are hooks for the hidden shots and recording harnesses only.
 */
(function () {
  'use strict';
  const { clamp, lerp, createRng } = EpochViz.util;
  const PI = Math.PI, TAU = PI * 2, ISO = Math.atan(1 / Math.SQRT2);
  const ease = (x) => { x = clamp(x); return x * x * (3 - 2 * x); };
  const ease5 = (x) => { x = clamp(x); return x * x * x * (x * (x * 6 - 15) + 10); };
  const hash = (n) => { const s = Math.sin(n * 127.1 + 311.7) * 43758.5453; return s - Math.floor(s); };
  const bump = (x) => { const s = Math.sin(PI * clamp(x)); return s * s; };
  const glerp = (a, b, t) => a * Math.pow(b / a, t);
  const wrapPi = (d) => { d %= TAU; if (d > PI) d -= TAU; if (d < -PI) d += TAU; return d; };
  const mixA = (a, b, t) => a + wrapPi(b - a) * t;
  // A flight with weight: a small wind-up, arrival at x = 0.75, then a small overshoot that settles.
  const fly = (x) => { x = clamp(x); if (x < 0.5) return 2 * x * x * (4 * x - 1); const y = 2 * x - 2; return (y * y * (2 * y + 1) + 2) / 2; };
  // A crisp snap for quarter turns: wind-up, turn, overshoot, settle.
  const snap = (x) => { x = clamp(x); const k = 2.4; if (x < 0.5) return 2 * x * x * ((k + 1) * 2 * x - k); const y = 2 * x - 2; return (y * y * ((k + 1) * y + k) + 2) / 2; };

  // ---------------------------------------------------------------- meshes (unit size, centred)
  function pv(o, p, n) { o.push(p[0], p[1], p[2], n[0], n[1], n[2]); }
  function tri(o, a, b, c, n) { pv(o, a, n); pv(o, b, n); pv(o, c, n); }
  function quad(o, a, b, c, d, n) { tri(o, a, b, c, n); tri(o, a, c, d, n); }
  function boxMesh() {
    const o = [], s = 0.5;
    quad(o, [s, -s, -s], [s, s, -s], [s, s, s], [s, -s, s], [1, 0, 0]);
    quad(o, [-s, -s, s], [-s, s, s], [-s, s, -s], [-s, -s, -s], [-1, 0, 0]);
    quad(o, [-s, s, -s], [-s, s, s], [s, s, s], [s, s, -s], [0, 1, 0]);
    quad(o, [-s, -s, s], [-s, -s, -s], [s, -s, -s], [s, -s, s], [0, -1, 0]);
    quad(o, [-s, -s, s], [s, -s, s], [s, s, s], [-s, s, s], [0, 0, 1]);
    quad(o, [s, -s, -s], [-s, -s, -s], [-s, s, -s], [s, s, -s], [0, 0, -1]);
    return o;
  }
  // One morphable mesh. Every vertex carries its position and normal for five target shapes (box,
  // triangular prism, cylinder, arch, ball), so a piece changes shape in the vertex shader. The topology is a
  // row of columns between a lower curve and an upper curve, swept through slices along z: that describes a
  // square, a triangle, a disc and an arch as outlines, and a ball when the slices shrink to rings.
  function uniMesh() {
    const K = 36, Z = 8, R = 0.25, S5 = Math.sqrt(5), o = [], st = [], zs = [], rs = [];
    for (let i = 0; i <= K; i++) {
      const x = -0.5 * Math.cos((PI * i) / K), sn = Math.sin((PI * i) / K);
      // The arch has a wall at each side of its opening, so those two columns exist twice.
      if (i === K / 3) st.push({ x, sn, i, inn: 0 }, { x, sn, i, inn: 1 });
      else if (i === (2 * K) / 3) st.push({ x, sn, i, inn: 1 }, { x, sn, i, inn: 0 });
      else st.push({ x, sn, i, inn: Math.abs(x) < R ? 1 : 0 });
    }
    for (let k = 0; k <= Z; k++) { zs.push(-0.5 * Math.cos((PI * k) / Z)); rs.push(0.5 * Math.sin((PI * k) / Z)); }
    const P = (sh, s, k, top) => {
      const z = zs[k];
      if (sh === 0) return [s.x, top ? 0.5 : -0.5, z];
      if (sh === 1) return [s.x, top ? 0.5 - 2 * Math.abs(s.x) : -0.5, z];
      if (sh === 2) return [s.x, (top ? 0.5 : -0.5) * s.sn, z];
      if (sh === 3) return [s.x, top ? 0.5 : s.inn ? Math.sqrt(Math.max(0, R * R - s.x * s.x)) : -0.5, z];
      return [2 * rs[k] * s.x, (top ? 1 : -1) * rs[k] * s.sn, z];
    };
    const N = (sh, s, s2, k, top, p) => {
      if (sh === 4) { const l = Math.hypot(p[0], p[1], p[2]); return l > 1e-6 ? [p[0] / l, p[1] / l, p[2] / l] : [0, 0, zs[k] < 0 ? -1 : 1]; }
      if (sh === 2) return [2 * p[0], 2 * p[1], 0];
      if (!top) {
        if (sh === 3) {
          if (s.i === s2.i) return [s.x < 0 ? 1 : -1, 0, 0];
          if (s.inn && s2.inn) return [-p[0] / R, -p[1] / R, 0];
        }
        return [0, -1, 0];
      }
      if (sh === 1) return [(s.x + s2.x < 0 ? -2 : 2) / S5, 1 / S5, 0];
      return [0, 1, 0];
    };
    const V = (fp, fn) => { for (let sh = 0; sh < 5; sh++) { const p = fp(sh), n = fn(sh, p); o.push(p[0], p[1], p[2], n[0], n[1], n[2]); } };
    const Q = (a, b, c, d) => { a(); b(); c(); a(); c(); d(); };
    for (let j = 0; j + 1 < st.length; j++) {
      const s = st[j], s2 = st[j + 1];
      for (const top of [1, 0]) {
        const v = (a, b, k) => () => V((sh) => P(sh, a, k, top), (sh, p) => N(sh, a, b, k, top, p));
        for (let k = 0; k < Z; k++) Q(v(s, s2, k), v(s2, s, k), v(s2, s, k + 1), v(s, s2, k + 1));
      }
      for (const k of [0, Z]) {
        const c = (a, top) => () => V((sh) => P(sh, a, k, top), () => [0, 0, k ? 1 : -1]);
        Q(c(s, 0), c(s2, 0), c(s2, 1), c(s, 1));
      }
    }
    for (const j of [0, st.length - 1]) {
      const c = (k, top) => () => V((sh) => P(sh, st[j], k, top), () => [j ? 1 : -1, 0, 0]);
      for (let k = 0; k < Z; k++) Q(c(k, 0), c(k + 1, 0), c(k + 1, 1), c(k, 1));
    }
    return o;
  }
  const BOX = 0, PRISM = 1, CYL = 2, ARCH = 3, BALL = 4;

  // ---------------------------------------------------------------- shaders
  // Instance: iA position + material A, iB scale + emissive, iQ rotation, iC visibility, tint, flatten, depth
  // bias, iD material B, material mix, shape pair (A + 8 B), shape mix.
  const vsSrc = (uni) => `#version 300 es
${uni ? `layout(location=0) in vec3 aP0; layout(location=1) in vec3 aN0;
layout(location=2) in vec3 aP1; layout(location=3) in vec3 aN1;
layout(location=4) in vec3 aP2; layout(location=5) in vec3 aN2;
layout(location=6) in vec3 aP3; layout(location=7) in vec3 aN3;
layout(location=8) in vec3 aP4; layout(location=9) in vec3 aN4;
layout(location=10) in vec4 iA; layout(location=11) in vec4 iB; layout(location=12) in vec4 iQ;
layout(location=13) in vec4 iC; layout(location=14) in vec4 iD;` : `layout(location=0) in vec3 aP; layout(location=1) in vec3 aN;
layout(location=2) in vec4 iA; layout(location=3) in vec4 iB; layout(location=4) in vec4 iQ;
layout(location=5) in vec4 iC; layout(location=6) in vec4 iD;`}
uniform mat4 uVP;
uniform mat4 uLVP;
uniform float uTwist, uRefl, uMirror, uTime;
uniform vec3 uCen, uFlatN, uFlatO;
uniform vec4 uFrame;
out vec3 vW; out vec3 vN; out vec3 vL; out vec3 vS; out vec3 vLN; out vec4 vLS;
flat out vec4 vM; flat out vec4 vX;
vec3 qrot(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
void main() {
${uni ? `  int code = int(iD.z + 0.5), sa = code & 7, sb = code >> 3;
  vec3 pa = sa == 0 ? aP0 : sa == 1 ? aP1 : sa == 2 ? aP2 : sa == 3 ? aP3 : aP4;
  vec3 na = sa == 0 ? aN0 : sa == 1 ? aN1 : sa == 2 ? aN2 : sa == 3 ? aN3 : aN4;
  vec3 pb = sb == 0 ? aP0 : sb == 1 ? aP1 : sb == 2 ? aP2 : sb == 3 ? aP3 : aP4;
  vec3 nb = sb == 0 ? aN0 : sb == 1 ? aN1 : sb == 2 ? aN2 : sb == 3 ? aN3 : aN4;
  vec3 aP = mix(pa, pb, iD.w), aN = mix(na, nb, iD.w);
  float edge = (sa == 0 ? 1.0 - iD.w : 0.0) + (sb == 0 ? iD.w : 0.0);` : `  float edge = 1.0;`}
  vec3 w = iA.xyz + qrot(iQ, aP * iB.xyz);
  vec3 n = qrot(iQ, aN / max(iB.xyz, vec3(1e-6)));
  // Flatten: squash the piece onto the drawing plane, keeping a sliver of depth so the stacking order holds.
  float fl = iC.z;
  if (fl > 0.0) {
    w -= uFlatN * dot(w - uFlatO, uFlatN) * fl * 0.97;
    n = mix(n, uFlatN * (dot(n, uFlatN) < 0.0 ? -1.0 : 1.0) * length(n), fl * 0.9);
  }
  if (uTwist != 0.0) {
    float a = uTwist * (w.y - uCen.y);
    float c = cos(a), s = sin(a);
    vec3 d = w - uCen;
    w = uCen + vec3(c * d.x - s * d.z, d.y, s * d.x + c * d.z);
    n = vec3(c * n.x - s * n.z, n.y, s * n.x + c * n.z);
  }
  if (uRefl > 0.5) {
    w.y = 2.0 * uMirror - w.y;
    n.y = -n.y;
    w.x += sin((w.y - uFrame.y) / uFrame.w * 2.3 + uTime * 1.6) * 0.07 * uFrame.w;
  }
  vW = w; vN = n; vL = aP; vS = iB.xyz; vLN = aN;
  vM = vec4(iA.w, iB.w, iC.x, iC.y);
  vX = vec4(iD.x, iD.y, edge, fl);
  vLS = uLVP * vec4(w, 1.0);
  gl_Position = uVP * vec4(w, 1.0);
  gl_Position.z += iC.w * gl_Position.w;
}`;

  const DITHER = `
float bayer(vec2 p) {
  ivec2 i = ivec2(mod(p, 4.0));
  int k = i.x + i.y * 4;
  float m[16] = float[16](0., 8., 2., 10., 12., 4., 14., 6., 3., 11., 1., 9., 15., 7., 13., 5.);
  return (m[k] + 0.5) / 16.0;
}`;

  const SHADOW_FS = `#version 300 es
precision highp float;
flat in vec4 vM;
out vec4 o;
${DITHER}
void main() {
  if (vM.z < 0.999 && vM.z < bayer(gl_FragCoord.xy)) discard;
  o = vec4(1.0);
}`;

  const SCENE_FS = `#version 300 es
precision highp float;
precision highp sampler2DShadow;
in vec3 vW; in vec3 vN; in vec3 vL; in vec3 vS; in vec3 vLN; in vec4 vLS;
flat in vec4 vM; flat in vec4 vX;
out vec4 o;
uniform sampler2DShadow uShadow;
uniform vec2 uShTexel;
uniform int uPcf;
uniform vec3 uMat[16];
uniform vec3 uSun, uSunCol, uSkyCol, uGndCol, uFogCol, uGlowCol;
uniform vec3 uTarget, uFwd, uRip;
uniform vec4 uFrame;
uniform float uFogNear, uFogFar, uHFog, uRefl, uWater, uTime, uExpo, uRipple, uRipAmp, uDark, uWaterAmt;
${DITHER}
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
void main() {
  if (vM.z < 0.999 && vM.z < bayer(gl_FragCoord.xy)) discard;
  vec3 base = mix(uMat[int(vM.x + 0.5)], uMat[int(vX.x + 0.5)], vX.y);
  vec3 n = normalize(vN);
  float un = uFrame.w, fl = vX.w;
  float sh = 1.0;
  vec3 sc = vLS.xyz / vLS.w * 0.5 + 0.5;
  if (uRefl < 0.5 && sc.x > 0.0 && sc.x < 1.0 && sc.y > 0.0 && sc.y < 1.0 && sc.z < 1.0) {
    sc.z -= 0.0012 + 0.0025 * (1.0 - max(dot(n, uSun), 0.0));
    if (uPcf > 1) {
      sh = 0.0;
      for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++) sh += texture(uShadow, vec3(sc.xy + vec2(x, y) * uShTexel * 1.6, sc.z));
      sh /= 9.0;
    } else sh = texture(uShadow, sc);
  }
  float ndl = max(dot(n, uSun), 0.0);
  vec3 amb = mix(uGndCol, uSkyCol, 0.5 + 0.5 * n.y);
  float hb = (vL.y + 0.5) * vS.y / un;
  float ao = 1.0 - 0.42 * exp(-hb * 1.8) * (1.0 - abs(n.y));
  // A flat drawing is lit evenly, like paint on paper.
  ndl = mix(ndl, 0.5, fl); sh = mix(sh, 1.0, fl); ao = mix(ao, 1.0, fl);
  vec3 an = abs(vLN);
  vec3 e3 = (0.5 - abs(vL)) * vS / un;
  float ed = 9.0;
  if (an.x < 0.5) ed = min(ed, e3.x);
  if (an.y < 0.5) ed = min(ed, e3.y);
  if (an.z < 0.5) ed = min(ed, e3.z);
  float line = (1.0 - smoothstep(0.0, 0.04, ed)) * vX.z;
  vec3 col = base * (amb * ao * 0.8 + uSunCol * ndl * sh * 1.05);
  col += mix(base * 0.25, base * 0.65 + uGlowCol * 0.16, uDark) * line;
  if (uDark > 0.01) {
    float rim = pow(1.0 - max(dot(n, -uFwd), 0.0), 2.6) * uDark * (1.0 - fl);
    col += (uSkyCol * 0.9 + uGlowCol * 0.24) * rim * (0.45 + 0.55 * sh);
  }
  col += base * vM.y * (2.4 + 0.95 * uDark) + uGlowCol * vM.w;
  // A ring of light runs outward over the ground from each kick; the drop sends a big one.
  float dr = length(vW.xz - uRip.xy) / uRip.z;
  float ring = exp(-abs(dr - uRipple * 1.7) * 9.0) * clamp(1.15 - uRipple, 0.0, 1.0);
  col += uGlowCol * ring * uRipAmp * max(n.y, 0.0) * 0.4;
  float alpha = 1.0;
  if (uWater > 0.5) {
    float d = dr * uRip.z / un;
    float rip = sin(d * 4.0 - uTime * 1.8) * 0.5 + 0.5;
    float wr = exp(-abs(d - uRipple * 9.0) * 3.0) * (1.0 - clamp(uRipple, 0.0, 1.0));
    vec3 wCol = mix(uFogCol * 0.42 + uSunCol * (rip * 0.015 + wr * 0.25) + base * 0.1,
                    uFogCol * 0.22 + uGlowCol * (rip * 0.014 + wr * 0.62) + base * 0.08, uDark);
    col = wCol;
    alpha = mix(0.5, 0.34, uDark) * uWaterAmt;
  }
  float fz = dot(vW - uTarget, uFwd);
  float fog = smoothstep(uFogNear, uFogFar, fz);
  float hf = uRefl > 0.5 ? 0.0 : smoothstep(uHFog, uHFog - 5.0 * un, vW.y);
  col = mix(col, uFogCol, clamp(max(fog, hf), 0.0, 1.0) * 0.94);
  if (uRefl > 0.5) col = mix(col, uFogCol * mix(0.55, 0.3, uDark), mix(0.35, 0.22, uDark));
  col = aces(col * uExpo);
  o = vec4(pow(col, vec3(1.0 / 2.2)), alpha);
}`;

  // One sky whose every feature has a continuous amount, so a chapter change is an interpolation inside the
  // world: the sun travels, the moon slides across it into totality, stars come out, hills rise.
  const SKY_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform vec2 uRes;
uniform float uRoll, uTime, uBass, uBeat, uPan, uSunR, uNight, uEcl, uReturn;
uniform vec3 uTop, uHor, uLow, uSunC, uSky; // uSky: sun x, sun y, horizon
uniform vec4 uStyle;                        // rings, moire, dots, hills
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
void main() {
  vec2 q = (gl_FragCoord.xy - 0.5 * uRes) / uRes.y;
  float cr = cos(uRoll), sr0 = sin(uRoll);
  q = vec2(cr * q.x + sr0 * q.y, -sr0 * q.x + cr * q.y);
  // The backdrop is a panorama: it slides sideways as the camera turns.
  vec2 qp = vec2(q.x + uPan, q.y);
  const float per = 3.77;
  float y = q.y - uSky.z;
  vec3 c = mix(uHor, uTop, smoothstep(0.0, 0.8, y));
  c = mix(c, uLow, smoothstep(0.0, -0.7, y));
  float goldBand = exp(-dot(q - vec2(-0.26, -0.07), q - vec2(-0.26, -0.07)) * 1.65);
  vec3 dusk = mix(vec3(0.050, 0.023, 0.094), vec3(0.65, 0.275, 0.068), goldBand);
  c = mix(c, dusk, uReturn * 0.92);
  vec3 c0 = c;
  float sr = uSunR;
  vec2 ds = vec2(mod(qp.x - uSky.x + per * 0.5, per) - per * 0.5, q.y - uSky.y);
  float d = length(ds);
  vec2 dir = ds / max(d, 1e-4);
  float tot = smoothstep(0.72, 1.0, uEcl);
  float disc = smoothstep(sr + 0.0025, sr - 0.0025, d);
  float moon = smoothstep(sr + 0.004, sr - 0.003, length(ds - vec2(0.62, 0.78) * (1.0 - uEcl) * sr * 2.5));
  // A paper sun: a soft halo, a disc lighter at the top and a thin ring that breathes with the beat.
  c += uSunC * exp(-d * 3.4) * 0.2 * (1.0 - 0.6 * uEcl);
  c = mix(c, uSunC * (1.0 + 0.3 * ds.y / sr), disc);
  c += uSunC * 0.22 * smoothstep(0.004, 0.0, abs(d - sr * (1.22 + 0.06 * uBeat))) * (1.0 - tot);
  // Totality: blazing corona, diamond ring and a second thin ring.
  float diam = pow(max(0.0, dot(dir, normalize(vec2(0.62, 0.78)))), 5.0);
  c += tot * uSunC * (exp(-max(0.0, d - sr) * 15.0) * (0.85 + 0.45 * uBeat) + exp(-d * 3.6) * 0.28
    + (1.2 + 1.4 * diam) * smoothstep(0.011, 0.0, abs(d - sr * 1.02))
    + 0.22 * smoothstep(0.0035, 0.0, abs(d - sr * (1.42 + 0.08 * uBeat))));
  // The moon is only seen where it covers the sun.
  c = mix(c, mix(c0, uTop * 0.14, max(uEcl, tot)), moon * max(disc, tot));
  if (uStyle.y > 0.001) {
    float m = sin(length(qp - vec2(-0.35, 0.12)) * 56.0 + uTime * 0.7) * sin(length(qp - vec2(0.38, -0.06)) * 56.0 - uTime * 0.5);
    c = mix(c, c * 0.74, smoothstep(-0.05, 0.05, m) * (0.3 + 0.3 * uBass) * uStyle.y);
  }
  if (uStyle.z > 0.001) {
    vec2 g = fract(qp * 20.0) - 0.5;
    c += uHor * smoothstep(0.11, 0.04, length(g)) * (0.18 + 0.3 * uBass) * uStyle.z;
  }
  if (uStyle.w > 0.001) {
    for (int i = 0; i < 4; i++) {
      float fi = float(i);
      float h = uSky.z - 0.12 - fi * 0.1 + 0.05 * sin(qp.x * (2.2 + fi) + fi * 1.7 + uTime * 0.04 * (fi + 1.0)) - (1.0 - uStyle.w) * 0.6;
      c = mix(c, mix(uHor, uLow, 0.3 + fi * 0.2), (1.0 - smoothstep(h - 0.002, h + 0.002, q.y)) * 0.85 * smoothstep(0.0, 0.3, uStyle.w));
    }
  }
  if (uStyle.x > 0.001) {
    for (int i = 0; i < 4; i++) {
      float fi = float(i);
      vec2 cen = vec2(sin(uTime * 0.025 + fi * 2.1) * 0.7, uSky.z + 0.22 + 0.12 * cos(uTime * 0.03 + fi * 1.3));
      float r = 0.06 + fi * 0.045 + uBeat * 0.008;
      float dd = abs(length(vec2(mod(qp.x - cen.x + per * 0.5, per) - per * 0.5, q.y - cen.y)) - r);
      c += uHor * 0.35 * smoothstep(0.003, 0.0, dd) * uStyle.x;
    }
  }
  if (uNight > 0.001) {
    // Starfield, a vertical aurora veil and two faint rings around the eclipse.
    vec2 sc = qp * 34.0;
    vec2 id = floor(sc);
    vec2 gv = fract(sc) - 0.5;
    float h1 = fract(sin(dot(id, vec2(127.1, 311.7))) * 43758.5453);
    float h2 = fract(sin(dot(id, vec2(269.5, 183.3))) * 43758.5453);
    if (h1 > 0.84) {
      vec2 off = (vec2(h1, h2) - 0.5) * 0.62;
      float tw = 0.55 + 0.45 * sin(uTime * (1.8 + h2 * 3.5) + h1 * 40.0);
      float stVis = smoothstep(-0.05, 0.35, y) * smoothstep(sr * 1.08, sr * 1.35, d);
      c += uSunC * smoothstep(0.085, 0.015, length(gv - off)) * tw * stVis * (0.38 + 0.35 * uBeat) * uNight;
    }
    float veil = sin(qp.x * 6.5 + uTime * 0.14) * sin(qp.x * 11.0 - uTime * 0.09);
    c += uHor * max(0.0, veil) * exp(-abs(y - 0.18) * 5.0) * (0.28 + 0.35 * uBass) * uNight;
    for (int i = 0; i < 2; i++) {
      float r = 0.24 + float(i) * 0.17 + uBeat * 0.012;
      c += uSunC * 0.12 * smoothstep(0.0025, 0.0, abs(d - r)) * uNight;
    }
  }
  o = vec4(pow(aces(c), vec3(1.0 / 2.2)), 0.0);
}`;

  // Post: the resolved scene with a vignette, the capped drop lift and a little grain. Nothing else.
  const POST_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform sampler2D uA;
uniform vec2 uUvScale;
uniform float uTime, uVig, uLift, uMatte;
float hash(vec2 p) { return fract(sin(dot(p, vec2(41.3, 289.1))) * 43758.5453); }
void main() {
  vec4 source = texture(uA, v_uv * uUvScale);
  vec3 col = source.rgb;
  vec2 d = v_uv - 0.5;
  col *= 1.0 - uVig * dot(d, d) * 1.6;
  col += uLift;
  float g = hash(gl_FragCoord.xy + fract(uTime) * 91.0);
  o = vec4(col + (g - 0.5) / 160.0, mix(1.0, source.a, uMatte));
}`;

  const QUAD_VS = `#version 300 es
uniform vec4 uQuad;
out vec2 v_uv;
void main() {
  int id = gl_VertexID;
  vec2 c = vec2((id == 1 || id == 2 || id == 4) ? 1.0 : 0.0, (id == 2 || id == 4 || id == 5) ? 1.0 : 0.0);
  v_uv = c;
  gl_Position = vec4(mix(uQuad.xy, uQuad.zw, c), 0.0, 1.0);
}`;

  const TYPE_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform sampler2D uT;
uniform vec2 uDir;
uniform vec2 uShOff;
uniform int uN, uSteps;
uniform vec4 uRect[16];
uniform float uDepth[16], uFold[16], uGlow[16], uAlpha[16];
uniform vec3 uPaint, uLit, uSide, uSideFar;
float cov(int i, vec2 uv) {
  vec4 r = uRect[i];
  float f = max(uFold[i], 0.02);
  vec2 q = vec2(uv.x, r.y + (uv.y - r.y) / f);
  if (q.x < r.x || q.x > r.z || q.y < r.y || q.y > r.w) return 0.0;
  return texture(uT, q).a;
}
void main() {
  vec4 acc = vec4(0.0);
  for (int i = 0; i < 16; i++) {
    if (i >= uN) break;
    float a = uAlpha[i];
    if (a < 0.003) continue;
    vec4 r = uRect[i];
    vec2 ext = uDir * uDepth[i];
    if (v_uv.x < r.x - 0.01 || v_uv.x > r.z + ext.x + uShOff.x + 0.01 || v_uv.y > r.w + 0.01 || v_uv.y < r.y + ext.y + uShOff.y - 0.01) continue;
    float front = cov(i, v_uv);
    float body = 0.0, bt = 0.0;
    if (uDepth[i] > 0.002) {
      float st = 1.0 / float(uSteps);
      for (int k = 1; k <= 64; k++) {
        if (k > uSteps) break;
        float s = float(k) * st;
        float cv = cov(i, v_uv - ext * s);
        if (cv > 0.35) {
          // Refine where the extrusion starts so its sides shade smoothly instead of in bands.
          float lo = s - st, hi = s;
          for (int j = 0; j < 3; j++) { float m = 0.5 * (lo + hi); if (cov(i, v_uv - ext * m) > 0.35) hi = m; else lo = m; }
          body = cv; bt = hi; break;
        }
      }
    }
    float shd = cov(i, v_uv - ext - uShOff) * 0.55;
    vec3 fc = mix(uPaint, uLit, uGlow[i]);
    vec3 bc = mix(uSide, uSideFar, bt) * (0.85 + uGlow[i] * 0.3);
    vec4 layer = vec4(0.0, 0.0, 0.0, shd);
    layer = vec4(bc * body, body) + layer * (1.0 - body);
    layer = vec4(fc * front, front) + layer * (1.0 - front);
    acc += layer * a * (1.0 - acc.a);
  }
  o = acc;
}`;

  // ---------------------------------------------------------------- small mat4 helpers (column-major)
  function mul(o, a, b) {
    for (let c = 0; c < 4; c++) {
      for (let r = 0; r < 4; r++) {
        o[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
      }
    }
    return o;
  }
  function lookAt(o, ex, ey, ez, tx, ty, tz, ux, uy, uz) {
    let fx = tx - ex, fy = ty - ey, fz = tz - ez;
    let l = Math.hypot(fx, fy, fz) || 1; fx /= l; fy /= l; fz /= l;
    let sx = fy * uz - fz * uy, sy = fz * ux - fx * uz, sz = fx * uy - fy * ux;
    l = Math.hypot(sx, sy, sz) || 1; sx /= l; sy /= l; sz /= l;
    const vx = sy * fz - sz * fy, vy = sz * fx - sx * fz, vz = sx * fy - sy * fx;
    o[0] = sx; o[1] = vx; o[2] = -fx; o[3] = 0;
    o[4] = sy; o[5] = vy; o[6] = -fy; o[7] = 0;
    o[8] = sz; o[9] = vz; o[10] = -fz; o[11] = 0;
    o[12] = -(sx * ex + sy * ey + sz * ez); o[13] = -(vx * ex + vy * ey + vz * ez); o[14] = fx * ex + fy * ey + fz * ez; o[15] = 1;
    return o;
  }
  function perspective(o, fovy, asp, n, f) {
    const t = 1 / Math.tan(fovy / 2);
    o.fill(0);
    o[0] = t / asp; o[5] = t; o[10] = (f + n) / (n - f); o[11] = -1; o[14] = (2 * f * n) / (n - f);
    return o;
  }
  function ortho(o, r, t, n, f) {
    o.fill(0);
    o[0] = 1 / r; o[5] = 1 / t; o[10] = -2 / (f - n); o[14] = -(f + n) / (f - n); o[15] = 1;
    return o;
  }

  // ---------------------------------------------------------------- journey vocabulary
  const CHAPTERS = ['stairs', 'triangle', 'towers', 'cutouts', 'cube', 'islands', 'moire', 'lattice', 'spiral', 'eclipse', 'abyss', 'cathedral'];
  // Morph choreographies. L: length in beats. dep: when pieces leave, as a share of the morph. F: flight, as a
  // share of the morph. Every one is played by the same engine (see `resolveMorph`).
  const MORPH = {
    flatten: { L: 16, dep: [0.27, 0.5], F: 0.24 },
    align: { L: 32, dep: [0.06, 0.2], F: 0.65 },
    fold: { L: 16, dep: [0.28, 0.5], F: 0.24 },
    flythrough: { L: 16, dep: [0.05, 0.5], F: 0.42 },
    dive: { L: 16, dep: [0.05, 0.5], F: 0.42 },
    ribbon: { L: 16, dep: [0.05, 0.45], F: 0.5 },
    gravity: { L: 8, dep: [0.1, 0.5], F: 0.42 },
    quarter: { L: 16, dep: [0, 1], F: 0.16 },
    growth: { L: 16, dep: [0, 1], F: 0.18 },
    ripple: { L: 12, dep: [0.08, 0.56], F: 0.34 },
    lathe: { L: 16, dep: [0.08, 0.5], F: 0.45 },
    tiles: { L: 16, dep: [0.06, 0.55], F: 0.38 },
  };
  // A build holds one of these in a tense in-between state until the drop.
  const HOLDS = ['flatten', 'lathe', 'ribbon', 'gravity'];
  // Calmer choreographies for lattice/spiral pairs so pieces never whip past the lens.
  const CALM_BUSY = ['flatten', 'lathe', 'align', 'tiles', 'fold'];
  const SPIRAL_MORPH = ['flatten', 'lathe', 'align', 'tiles'];
  const POOL = {
    calm: ['tiles', 'fold', 'flatten', 'lathe', 'growth', 'dive', 'ripple', 'flythrough', 'ribbon'],
    drop: ['quarter', 'ripple', 'gravity', 'flythrough', 'growth', 'dive', 'tiles', 'ribbon'],
    break: ['align', 'dive', 'lathe', 'fold', 'ribbon'],
    home: ['ripple', 'tiles', 'fold', 'flatten', 'lathe', 'align'],
  };
  const IN = (list) => (id) => list.includes(id);
  const OPEN = IN(['spiral', 'cathedral', 'abyss', 'towers', 'islands', 'lattice', 'eclipse']);
  const ROUND = IN(['eclipse', 'moire', 'spiral', 'cube', 'abyss', 'islands', 'triangle']);
  const TALL = IN(['towers', 'stairs', 'eclipse', 'cathedral', 'abyss', 'islands']);
  const BOXY = IN(['stairs', 'triangle', 'cube', 'towers', 'moire', 'lattice', 'abyss']);
  const GROUNDED = IN(['stairs', 'towers', 'cutouts', 'islands', 'moire', 'eclipse', 'abyss', 'cathedral']);
  // Which chapter pairs a choreography suits.
  const SUITS = {
    flythrough: (a) => OPEN(a),
    lathe: (a, b) => ROUND(a) || ROUND(b),
    growth: (a, b) => TALL(b),
    quarter: (a, b) => BOXY(a) && BOXY(b),
    fold: (a, b) => GROUNDED(a) && GROUNDED(b),
    tiles: (a, b) => BOXY(a) || BOXY(b),
  };
  // Per chapter: t0, the local beat it is first seen at (already rich, still building); free, how far the
  // travelling camera may orbit; ill, the chapter is an impossible figure that needs its one angle; view, flatten onto an
  // elevation (the chapter faces the camera) instead of a plan.
  const CHX = {
    stairs: { t0: 2.5, free: 0.55, ill: 1 }, triangle: { t0: 16, free: 0.55, ill: 1 }, towers: { t0: 3, free: 1 }, cutouts: { t0: 16, free: 0.6, view: 1 },
    cube: { t0: 16, free: 0.7 }, islands: { t0: 16, free: 1 }, moire: { t0: 16, free: 1 }, lattice: { t0: 16, free: 0.32 },
    spiral: { t0: 16, free: 0.16, view: 1 }, eclipse: { t0: 16, free: 1 }, abyss: { t0: 16, free: 0.5 }, cathedral: { t0: 16, free: 1, view: 1 },
  };
  const EPOCH_LITE = [255, 236, 218];

  EpochViz._paradoxActs = EpochViz._paradoxActs || {};
  EpochViz._paradoxActs.act1 = {
    create(ctx) {
      const G = ctx.gl, gl = G.gl;
      const rand = createRng(Math.floor(ctx.rand() * 4294967295));

      // ---- programs
      const uniformsOf = (p) => {
        const u = {}, n = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS);
        for (let i = 0; i < n; i++) {
          const info = gl.getActiveUniform(p, i);
          u[info.name.replace(/\[0\]$/, '')] = gl.getUniformLocation(p, info.name);
        }
        return u;
      };
      const prog = (vs, fs) => { const p = G.createProgram(vs, fs); return { p, u: uniformsOf(p) }; };
      // Plain boxes use a 36-vertex mesh; every other shape, and any piece changing shape, uses the morphable one.
      const SCENE = [prog(vsSrc(false), SCENE_FS), prog(vsSrc(true), SCENE_FS)];
      const SHADOW = [prog(vsSrc(false), SHADOW_FS), prog(vsSrc(true), SHADOW_FS)];
      const sky = prog(G.FULLSCREEN_VERT, SKY_FS);
      const post = prog(G.FULLSCREEN_VERT, POST_FS);
      const typeP = prog(QUAD_VS, TYPE_FS);
      const emptyVao = G.createVertexArray();

      // ---- meshes and instance lists
      const mkVbo = (arr) => {
        const vbo = G.createBuffer();
        gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
        gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(arr), gl.STATIC_DRAW);
        return vbo;
      };
      const boxV = boxMesh(), uniV = uniMesh();
      const VBO = [mkVbo(boxV), mkVbo(uniV)], VERTS = [boxV.length / 6, uniV.length / 30];
      const IST = 20;
      function makeList(uni, cap) {
        const data = new Float32Array(cap * IST), buf = G.createBuffer(), vao = G.createVertexArray();
        const nv = uni ? 10 : 2;
        gl.bindVertexArray(vao);
        gl.bindBuffer(gl.ARRAY_BUFFER, VBO[uni]);
        for (let k = 0; k < nv; k++) { gl.enableVertexAttribArray(k); gl.vertexAttribPointer(k, 3, gl.FLOAT, false, nv * 12, k * 12); }
        gl.bindBuffer(gl.ARRAY_BUFFER, buf);
        gl.bufferData(gl.ARRAY_BUFFER, data.byteLength, gl.DYNAMIC_DRAW);
        for (let k = 0; k < 5; k++) {
          gl.enableVertexAttribArray(nv + k);
          gl.vertexAttribPointer(nv + k, 4, gl.FLOAT, false, IST * 4, k * 16);
          gl.vertexAttribDivisor(nv + k, 1);
        }
        gl.bindVertexArray(null);
        return { uni, cap, data, buf, vao, n: 0 };
      }
      // Families: 0 the world, 1 its reflection under water, 2 the water sheet.
      const LB = [makeList(0, 3000), makeList(0, 1500), makeList(0, 4)];
      const LU = [makeList(1, 900), makeList(1, 500)];
      const ALL = [...LB, ...LU];

      // ---- render targets: MSAA scene, its resolve, shadow map
      const maxSamples = gl.getParameter(gl.MAX_SAMPLES) || 0;
      const msaaFbo = G.createFramebuffer(), msaaColor = G.createRenderbuffer(), msaaDepth = G.createRenderbuffer();
      const tA = G.createTarget(4, 4, { type: 'byte' });
      const shadowTex = G.createTexture(), shadowFbo = G.createFramebuffer();
      let shadowSize = 0;
      function sizeShadow(n) {
        if (n === shadowSize) return;
        shadowSize = n;
        gl.bindTexture(gl.TEXTURE_2D, shadowTex);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.DEPTH_COMPONENT24, n, n, 0, gl.DEPTH_COMPONENT, gl.UNSIGNED_INT, null);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_MODE, gl.COMPARE_REF_TO_TEXTURE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_FUNC, gl.LEQUAL);
        gl.bindFramebuffer(gl.FRAMEBUFFER, shadowFbo);
        gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.TEXTURE_2D, shadowTex, 0);
        gl.drawBuffers([gl.NONE]);
        gl.readBuffer(gl.NONE);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        gl.bindTexture(gl.TEXTURE_2D, null);
      }

      const BUDGET = { full: 3.0e6, home: 1.1e6, mini: 0.35e6, tile: 0.2e6 };
      let W = 0, H = 0, rw = 0, rh = 0, lastQ = '', dyn = 1, dynAt = 0, samples = 0;
      function sizeTargets() {
        const q = ctx.quality;
        const sc = Math.min(1, Math.sqrt((BUDGET[q] || BUDGET.full) / Math.max(1, W * H))) * dyn;
        rw = Math.max(2, Math.round(W * sc));
        rh = Math.max(2, Math.round(H * sc));
        samples = Math.min(q === 'full' || q === 'home' ? 4 : 2, maxSamples);
        gl.bindRenderbuffer(gl.RENDERBUFFER, msaaColor);
        gl.renderbufferStorageMultisample(gl.RENDERBUFFER, samples, gl.RGBA8, rw, rh);
        gl.bindRenderbuffer(gl.RENDERBUFFER, msaaDepth);
        gl.renderbufferStorageMultisample(gl.RENDERBUFFER, samples, gl.DEPTH_COMPONENT24, rw, rh);
        gl.bindRenderbuffer(gl.RENDERBUFFER, null);
        gl.bindFramebuffer(gl.FRAMEBUFFER, msaaFbo);
        gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.RENDERBUFFER, msaaColor);
        gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, msaaDepth);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        tA.resize(rw, rh);
        sizeShadow(q === 'full' ? 2048 : q === 'home' ? 1024 : 512);
        lastQ = q;
      }

      // ---- palette (linear) and per-chapter materials
      const pal = { slot: [[0, 0, 0], [0, 0, 0], [0, 0, 0], [0, 0, 0], [0, 0, 0]], bg: [0, 0, 0], lite: [0, 0, 0], id: '' };
      const toLin = (rgb, out) => { for (let i = 0; i < 3; i++) out[i] = Math.pow(rgb[i] / 255, 2.2); return out; };
      function syncPalette() {
        const p = ctx.palette;
        if (p.id === pal.id) return;
        pal.id = p.id;
        for (let i = 0; i < 5; i++) toLin(p.rgb[i], pal.slot[i]);
        toLin(p.bgRgb, pal.bg);
        toLin(p.id === 'epoch' ? EPOCH_LITE : p.rgb[2], pal.lite);
      }
      const mix3 = (o, k, a, b, t, s = 1) => { for (let i = 0; i < 3; i++) o[k + i] = (a[i] + (b[i] - a[i]) * t) * s; };
      // mats: 0 stone, 1-3,5 pastel (or obsidian in dark chapters) accents, 4 deep, 6 glow, 7 water
      function chapterLook(c) {
        const s = c.slots.map((i) => pal.slot[i]);
        const m = c.mats, L = pal.lite, k = c.sky;
        if (c.def.dark) {
          mix3(m, 0, pal.bg, s[3], 0.14, 0.44);
          for (let i = 0; i < 3; i++) m[i] += 0.01;
          mix3(m, 3, pal.bg, s[0], 0.30, 0.56);
          mix3(m, 6, pal.bg, s[1], 0.28, 0.54);
          mix3(m, 9, pal.bg, s[2], 0.22, 0.48);
          mix3(m, 12, pal.bg, s[3], 0.06, 0.24);
          for (let i = 12; i < 15; i++) m[i] += 0.004;
          mix3(m, 15, pal.bg, s[3], 0.32, 0.64);
          mix3(m, 18, s[0], L, 0.56, 1.25);
          mix3(m, 21, pal.bg, s[1], 0.12, 0.30);
          mix3(k.top, 0, pal.bg, s[3], 0.03, 0.14);
          mix3(k.hor, 0, pal.bg, s[1], 0.16, 0.34);
          mix3(k.low, 0, pal.bg, s[0], 0.04, 0.15);
          mix3(k.sun, 0, L, s[0], 0.46, 1.65);
          mix3(k.fog, 0, k.hor, k.top, 0.55, 0.88);
          mix3(k.amb, 0, k.hor, L, 0.14, 0.38);
          mix3(k.gnd, 0, pal.bg, s[0], 0.10, 0.26);
          for (let i = 0; i < 3; i++) k.gnd[i] += 0.008;
          return;
        }
        mix3(m, 0, L, s[0], 0.06, 0.92);
        mix3(m, 3, s[0], L, 0.38);
        mix3(m, 6, s[1], L, 0.3);
        mix3(m, 9, s[2], L, 0.22);
        mix3(m, 12, pal.bg, s[3], 0.3);
        for (let i = 12; i < 15; i++) m[i] += 0.015;
        mix3(m, 15, s[3], L, 0.25);
        mix3(m, 18, s[0], L, 0.1);
        mix3(m, 21, pal.bg, s[1], 0.45);
        mix3(k.top, 0, pal.bg, s[3], 0.07);
        mix3(k.hor, 0, pal.bg, s[1], 0.4);
        mix3(k.low, 0, pal.bg, s[0], 0.14);
        mix3(k.sun, 0, L, s[1], 0.45, 1.35);
        mix3(k.fog, 0, k.hor, k.low, 0.08, 0.95);
        mix3(k.amb, 0, k.hor, L, 0.12, 0.6);
        mix3(k.gnd, 0, pal.bg, s[0], 0.3, 0.9);
        for (let i = 0; i < 3; i++) k.gnd[i] += 0.02;
      }

      // ---- emit: a chapter writes its pieces into a scratch set; the engine draws them (or a morph of two sets)
      // piece: 0-2 position, 3-5 scale, 6-9 rotation, 10 shape, 11 material, 12 emissive, 13 visibility, 14 tint, 15 bias
      const STR = 16;
      const mkSet = (cap) => ({ d: new Float32Array(cap * STR), n: 0, cap });
      const SA = [mkSet(3000), mkSet(1500), mkSet(4)], SB = [mkSet(3000), mkSet(1500), mkSet(4)];
      let SINK = SA, FAM = 0;
      let QX = 0, QY = 0, QZ = 0, QW = 1, TINT = 0, VIS = 1, BIAS = 0, ESC = 1;
      let CX = 0, CY = 0, CZ = 0, CR = 1, GY = 0;
      function rot(ax, ay, az, a) {
        const s = Math.sin(a / 2) / (Math.hypot(ax, ay, az) || 1);
        QX = ax * s; QY = ay * s; QZ = az * s; QW = Math.cos(a / 2);
      }
      // Pre-multiply the pending rotation by another axis-angle (applied after it).
      function rotThen(ax, ay, az, a) {
        const s = Math.sin(a / 2) / (Math.hypot(ax, ay, az) || 1), bx = ax * s, by = ay * s, bz = az * s, bw = Math.cos(a / 2);
        const x = bw * QX + bx * QW + by * QZ - bz * QY, y = bw * QY - bx * QZ + by * QW + bz * QX;
        const z = bw * QZ + bx * QY - by * QX + bz * QW, w = bw * QW - bx * QX - by * QY - bz * QZ;
        QX = x; QY = y; QZ = z; QW = w;
      }
      let PVON = false, PAX = 0, PAY = 0, PAZ = 0, PANG = 0, PPX = 0, PPY = 0, PPZ = 0;
      // Turn the next piece about a pivot (world space).
      function pivotNext(ax, ay, az, a, px, py, pz) { PVON = true; PAX = ax; PAY = ay; PAZ = az; PANG = a; PPX = px; PPY = py; PPZ = pz; }
      function center(x, y, z, r, ground) { CX = x; CY = y; CZ = z; CR = Math.max(1, r); GY = ground === undefined ? y : ground; }
      function E(m, x, y, z, sx, sy, sz, mat, em) {
        let qx = QX, qy = QY, qz = QZ, qw = QW;
        const tint = TINT, bias = BIAS, vis = VIS;
        QX = QY = QZ = 0; QW = 1; TINT = 0; VIS = 1; BIAS = 0;
        if (PVON) {
          PVON = false;
          const s = Math.sin(PANG / 2), bx = PAX * s, by = PAY * s, bz = PAZ * s, bw = Math.cos(PANG / 2);
          const vx = x - PPX, vy = y - PPY, vz = z - PPZ;
          const cx = by * vz - bz * vy + bw * vx, cy = bz * vx - bx * vz + bw * vy, cz = bx * vy - by * vx + bw * vz;
          x = PPX + vx + 2 * (by * cz - bz * cy); y = PPY + vy + 2 * (bz * cx - bx * cz); z = PPZ + vz + 2 * (bx * cy - by * cx);
          const ax = bw * qx + bx * qw + by * qz - bz * qy, ay = bw * qy - bx * qz + by * qw + bz * qx;
          const az = bw * qz + bx * qy - by * qx + bz * qw, aw = bw * qw - bx * qx - by * qy - bz * qz;
          qx = ax; qy = ay; qz = az; qw = aw;
        }
        const S = SINK[FAM];
        if (S.n >= S.cap) return;
        const d = S.d, o = S.n++ * STR;
        // sizes stay positive so they can be blended geometrically
        d[o] = x; d[o + 1] = y; d[o + 2] = z;
        d[o + 3] = Math.max(1e-4, Math.abs(sx) * ESC); d[o + 4] = Math.max(1e-4, Math.abs(sy) * ESC); d[o + 5] = Math.max(1e-4, Math.abs(sz) * ESC);
        d[o + 6] = qx; d[o + 7] = qy; d[o + 8] = qz; d[o + 9] = qw;
        d[o + 10] = m; d[o + 11] = mat; d[o + 12] = em || 0; d[o + 13] = vis; d[o + 14] = tint; d[o + 15] = bias;
      }

      // ---------------------------------------------------------------- chapters
      // Smooth beat-locked window glow (0..1): eases between beat states with a warm filament flicker on beats.
      function winGlow(lb, hat, seed, stepBeats, thresh) {
        const b = lb / stepBeats, b0 = Math.floor(b), f = b - b0;
        const v0 = hash(seed + b0 * 1.37) > thresh ? 1 : 0;
        const v1 = hash(seed + (b0 + 1) * 1.37) > thresh ? 1 : 0;
        let g = lerp(v0, v1, ease(clamp(f / 0.42)));
        if (v1 > v0 && f < 0.34) g *= 0.7 + 0.3 * Math.abs(Math.sin(f * 34 + seed));
        return clamp(g + hat * 0.24 * (hash(seed + b0 * 7.1) > 0.45 ? 1 : 0));
      }
      // Quantised bar progress: steps up by 1 on every bar downbeat with a crisp 0.38-bar ease.
      const barCont = (lb) => { const b = Math.floor(lb / 4); return b + ease(clamp(((lb / 4) - b) / 0.38)); };
      // Each: init(r) -> params; build(e, P) emits instances; cam(e, P, c) fills the camera; style: sky.
      const CH = {
        stairs: {
          style: 0,
          // Penrose stairs: an open spiral whose end lines up with its start along the view axis, so the
          // orthographic camera sees a loop that climbs forever. The rise per step follows the elevation.
          init(r) {
            const a = 4 + ((r() * 2) | 0), c = 2, el = 0.74 + r() * 0.08;
            const path = [];
            let x = 0, z = 0;
            for (const [ux, uz, len] of [[1, 0, a], [0, 1, a], [-1, 0, c], [0, -1, c]]) for (let i = 0; i < len; i++) { path.push([x, z, ux, uz]); x += ux; z += uz; }
            const n = path.length;
            let mx = 0, mz = 0;
            for (const s of path) { mx += s[0]; mz += s[1]; }
            const fl = [];
            for (let i = 0; i < 16; i++) fl.push([r() * 2 - 1, r() * 2 - 1, r() * 2 - 1, r(), (r() * 3) | 0]);
            const win = [];
            for (let i = 0; i < n; i++) win.push(r());
            return { a, c, n, path, el, rise: ((a - c) * Math.SQRT2 * Math.tan(el)) / n, mx: mx / n, mz: mz / n, fl, win };
          },
          build(e, P) {
            const n = P.n, rise = P.rise, yb = -2.6, A = P.a;
            center(P.mx, 1, P.mz, P.a + 1, -4);
            // A stepped plinth under the tower, a dark course and a cornice ring it like a building.
            E(BOX, A / 2, yb - 0.2, A / 2, A + 1.9, 0.4, A + 1.9, 4, 0);
            E(BOX, A / 2, yb - 0.75, A / 2, A + 3.1, 0.7, A + 3.1, 0, 0);
            E(BOX, A / 2, yb - 1.4, A / 2, A + 1.2, 0.6, A + 1.2, 5, 0);
            // Bar-by-bar extension: stepped perimeter piers and folded outer treads extend one flank per bar.
            const bc = barCont(e.lb), bCycle = (bc % 8), extPhase = bCycle < 4 ? bCycle : 8 - bCycle;
            const ballF = e.lb, bi = Math.floor(ballF) % n, bf = ballF - Math.floor(ballF);
            for (let i = 0; i < n; i++) {
              const [x, z, ux, uz] = P.path[i];
              // The flat plan folds up storey by storey, then the treads breathe with the bass.
              const k = ease(clamp(e.lb * 1.4 - i * 0.3 + 0.6));
              const wave = e.bass * 0.16 * e.K * Math.sin((i / n) * TAU * 2 - e.lb * PI);
              const top = (i * rise + wave) * k + yb * 0.04 * (1 - k);
              const side = i < P.a ? 1 : i < 2 * P.a ? 2 : i < 2 * P.a + P.c ? 3 : 5;
              const flank = i < P.a ? 0 : i < 2 * P.a ? 1 : i < 2 * P.a + P.c ? 2 : 3;
              const ext = clamp(extPhase - flank * 0.85);
              const body = top - 0.55 - yb;
              E(BOX, x, yb + body / 2, z, 1, body, 1, 0, 0);
              E(BOX, x, yb + 0.9, z, 1.03, 0.22, 1.03, 4, 0);
              E(BOX, x, top - 0.3, z, 1, 0.5, 1, side, 0);
              // Outer architectural cornice/balustrade step extending on each bar.
              const ox = uz, oz = -ux;
              if (ox > 0 || oz > 0) {
                const bh = 0.08 + 0.58 * ext;
                E(BOX, x + ox * (0.52 + 0.12 * ext), yb + 0.3 + bh * 0.5, z + oz * (0.52 + 0.12 * ext), ox ? 0.26 : 0.92, bh, oz ? 0.26 : 0.92, side, 0);
              }
              // A window or a door on the walls the camera sees (eased beat-locked glow).
              const wv = P.win[i];
              if (wv > 0.45 && k > 0.9) {
                if (ox > 0 || oz > 0) {
                  const wy = yb + 1.7 + (top - yb - 2.6) * wv;
                  const glw = winGlow(e.lb, e.hat, i * 5.1, 2, 0.58 - e.drop * 0.2);
                  if (wv > 0.85) {
                    E(BOX, x + ox * 0.5, wy - 0.25, z + oz * 0.5, ox ? 0.06 : 0.42, 0.6, oz ? 0.06 : 0.42, 4, 0);
                    if (ox) rot(0, 1, 0, PI / 2);
                    E(CYL, x + ox * 0.5, wy + 0.05, z + oz * 0.5, 0.42, 0.42, 0.06, 4, 0);
                  } else {
                    TINT = glw * 1.1;
                    E(BOX, x + ox * 0.5, wy, z + oz * 0.5, ox ? 0.06 : 0.3, 0.42, oz ? 0.06 : 0.3, 4, glw * 0.6);
                  }
                }
              }
              // The tread folds over onto its column like a turned page.
              TINT = i === bi ? e.kick * 0.5 : 0;
              if (k < 0.999) pivotNext(-uz, 0, ux, (1 - k) * PI, x - ux * 0.5, top, z - uz * 0.5);
              E(BOX, x, top + 0.04, z, 1.04, 0.1, 1.04, 0, 0);
            }
            // A glowing ball hops one step per beat around the loop, forever climbing.
            const p0 = P.path[bi], p1 = bi + 1 < n ? P.path[bi + 1] : [P.path[0][0] + P.a - P.c, P.path[0][1] + P.a - P.c];
            const y0 = bi * rise, y1 = (bi + 1) * rise;
            const f = ease(bf);
            E(BALL, lerp(p0[0], p1[0], f), lerp(y0, y1, f) + 0.36 + Math.sin(PI * bf) * 0.7, lerp(p0[1], p1[1], f), 0.42, 0.42, 0.42, 6, 0.55 + 0.6 * e.kick);
            // Floating paper tiles: flat squares and discs that flip on the snare and thicken into blocks with the bass.
            for (let i = 0; i < P.fl.length; i++) {
              const [fx, fy, fz, fr, kind] = P.fl[i];
              const R = P.a * 1.9;
              const x = P.mx + fx * R, y = 1.5 + fy * 3.6 + Math.sin(e.lt * 0.5 + fr * 9) * 0.3, z = P.mz + fz * R;
              if (Math.hypot(x - P.mx, z - P.mz) < P.a * 0.9) continue;
              const thick = 0.04 + e.bass * e.K * 0.7 * fr + e.drop * 0.3;
              rot(0, 1, 0, e.lt * 0.3 * (fr - 0.5) + fr * 6);
              rotThen(1, 0, 0, PI * ((e.snares + i) % 2) * ease(e.snPh) + (kind === 2 ? PI / 2 : 0));
              const s = 0.3 + fr * 0.35;
              if (kind === 2) E(CYL, x, y, z, s, s, thick, 1 + (i % 3), 0);
              else E(BOX, x, y, z, s, thick, s, 1 + (i % 3), e.hat * (fr > 0.7 ? 0.4 : 0));
            }
          },
          cam(e, P, c) {
            c.tx = P.a / 2; c.ty = P.n * P.rise * 0.3 - 1.2; c.tz = P.a / 2;
            c.yaw = PI / 4; c.elev = P.el; c.size = P.a * 0.95 + 2.2; c.persp = 0;
            c.sunAz = -0.45; c.sunEl = 0.62; c.lr = P.a * 2 + 5; c.fogN = 3; c.fogF = 16;
          },
        },

        triangle: {
          style: 0,
          init(r) {
            const L = 5 + ((r() * 3) | 0);
            const cubes = [];
            for (let i = 0; i < L; i++) cubes.push([i, 0, 0, 1]);
            for (let j = 0; j < L; j++) cubes.push([L, j, 0, 2]);
            for (let k = 0; k < L; k++) cubes.push([L, L, k, 3]);
            let cx = 0, cy = 0, cz = 0;
            for (const q of cubes) { cx += q[0]; cy += q[1]; cz += q[2]; }
            const n = cubes.length;
            const tri = [];
            for (let i = 0; i < 12; i++) tri.push([r() * 2 - 1, r() * 2 - 1, r(), r()]);
            return { L, cubes, cx: cx / n, cy: cy / n, cz: cz / n, dir: r() < 0.5 ? 1 : -1, tri };
          },
          build(e, P) {
            center(P.cx, P.cy, P.cz, P.L, P.cy - P.L);
            const n = P.cubes.length;
            // Rests aligned on the impossible joint across the phrase downbeat, turns once mid-phrase and clicks back.
            const f = ((e.lb / 16) % 1 + 1) % 1;
            const spin = ease5(clamp((f - 0.42) / 0.44)) * TAU * P.dir;
            const sm = Math.abs(spin % TAU), aligned = 1 - clamp(Math.min(sm, TAU - sm) * 3);
            // Bar-by-bar development: stepped collar ribs extend sequentially along the 3 arms each bar.
            const bc = barCont(e.lb), armStep = bc % 6, armExt = armStep < 3 ? armStep : 6 - armStep;
            const wave = (e.lb * 2) % n;
            const cs = Math.cos(spin), sn = Math.sin(spin);
            for (let i = 0; i < n; i++) {
              const [x, y, z, m] = P.cubes[i];
              const dx = x - P.cx, dz = z - P.cz;
              const rx = P.cx + cs * dx + sn * dz, rz = P.cz - sn * dx + cs * dz;
              let d = Math.abs(i - wave); d = Math.min(d, n - d);
              const arm = m - 1, rib = clamp(armExt - arm) * 0.12;
              const s = 0.88 + rib + 0.16 * Math.exp(-d * d * 0.4) * (0.4 + e.bass + e.kick) * e.K;
              rot(0, 1, 0, spin);
              if (i >= n - 2) BIAS = 0.02 * aligned;
              TINT = (i === 0 || i === n - 1) ? 0.35 * aligned * e.kick : 0;
              E(BOX, rx, y, rz, s, s, s, m, 0);
            }
            // Small impossible triangles spin in the screen plane behind it: turning about the view axis keeps them impossible.
            const v = 1 / Math.sqrt(3), ra = [1 / Math.SQRT2, 0, -1 / Math.SQRT2], up = [-1 / Math.sqrt(6), 2 / Math.sqrt(6), -1 / Math.sqrt(6)];
            for (let g = 0; g < 3; g++) {
              const gx = (g - 1) * P.L * 1.25, gy = (g === 1 ? 1 : -0.6) * P.L * 0.55;
              const sc = 0.32 + 0.1 * g + 0.05 * clamp(armExt - g), ang = e.lt * (0.25 + g * 0.1) * (g % 2 ? -1 : 1) + g + bc * 0.35 * (g % 2 ? 1 : -1);
              const ox = P.cx + ra[0] * gx + up[0] * gy - v * 14, oy = P.cy + up[1] * gy - v * 14, oz = P.cz + ra[2] * gx + up[2] * gy - v * 14;
              for (let i = 0; i < n; i++) {
                const [x, y, z, m] = P.cubes[i];
                const thick = sc * (0.7 + 0.5 * e.bass * e.K);
                const px = ox + (x - P.cx) * sc, py = oy + (y - P.cy) * sc, pz = oz + (z - P.cz) * sc;
                rot(v, v, v, ang);
                // position rotated about the view axis through the ghost centre
                const qx = px - ox, qy = py - oy, qz = pz - oz;
                const c = Math.cos(ang), s = Math.sin(ang), dot = (qx + qy + qz) * v;
                const cx = v * qz - v * qy, cy = v * qx - v * qz, cz = v * qy - v * qx;
                const wx = qx * c + cx * s + v * dot * (1 - c), wy = qy * c + cy * s + v * dot * (1 - c), wz = qz * c + cz * s + v * dot * (1 - c);
                if (i >= n - 2) BIAS = 0.02;
                E(BOX, ox + wx, oy + wy, oz + wz, thick, thick, thick, m === 1 ? 5 : m, 0);
              }
            }
            // Paper triangles drift and thicken into prisms with the bass.
            for (let i = 0; i < P.tri.length; i++) {
              const [tx, ty, tr, ts] = P.tri[i];
              const x = P.cx + tx * P.L * 1.6 + 2, y = P.cy + ty * P.L * 0.9, z = P.cz - tx * P.L * 1.2 - 2;
              rot(0, 1, 0, PI / 4 + e.lt * 0.4 * (tr - 0.5));
              rotThen(0, 0, 1, e.lt * 0.2 + tr * 6);
              const s = 0.5 + ts * 0.7;
              E(PRISM, x, y + Math.sin(e.lt * 0.6 + tr * 7) * 0.4, z, s, s, 0.04 + e.bass * e.K * 0.6 * ts, 1 + (i % 4), e.hat * 0.3 * tr);
            }
          },
          cam(e, P, c) {
            c.tx = P.cx; c.ty = P.cy; c.tz = P.cz;
            c.yaw = PI / 4; c.elev = ISO; c.size = P.L * 1.05 + 1.2; c.persp = 0;
            c.sunAz = 0.3; c.sunEl = 0.75; c.lr = P.L * 2 + 3; c.fogN = 10; c.fogF = 30;
          },
        },

        towers: {
          style: 3,
          init(r) {
            const G2 = 4 + ((r() * 2) | 0), list = [];
            for (let i = 0; i < G2; i++) {
              for (let j = 0; j < G2; j++) {
                if (r() < 0.18) continue;
                list.push({ x: (i - (G2 - 1) / 2) * 2.3, z: (j - (G2 - 1) / 2) * 2.3, H: 2 + ((r() * 6) | 0), off: r() * 5, roof: (r() * 3) | 0, mat: 1 + ((r() * 3) | 0), i, j });
              }
            }
            const bridges = [];
            for (const a of list) for (const b of list) if ((b.i === a.i + 1 && b.j === a.j) || (b.j === a.j + 1 && b.i === a.i)) if (r() < 0.45) bridges.push([a, b]);
            return { G: G2, list, bridges };
          },
          build(e, P) {
            center(0, 0, 0, P.G * 1.4, 0);
            E(BOX, 0, -0.2, 0, P.G * 2.3 + 0.8, 0.4, P.G * 2.3 + 0.8, 4, 0);
            // Storeys visibly build on every bar downbeat, cycling up and down so the skyline never resets or stalls.
            const g0 = (barCont(e.lb) * 1.15) % 18, grow = 3.8 + (g0 < 9 ? g0 : 18 - g0);
            const SH = 0.8;
            const top = new Map();
            for (const t of P.list) {
              const raw = clamp(grow - t.off, 0.8, t.H);
              const full = Math.floor(raw), part = raw - full;
              for (let s = 0; s < t.H; s++) {
                const k = s < full ? 1 : s === full ? ease(clamp(part * 1.8)) : 0;
                const pop = s === full && part > 0.01 ? 1 + 0.2 * Math.sin(PI * clamp(part * 1.8)) : 1;
                const hEff = Math.max(0.002, SH * k);
                const y = Math.min(s, raw) * SH + hEff * 0.5;
                VIS = k > 0.01 ? 1 : 0;
                E(BOX, t.x, y, t.z, 1.3 * pop, hEff, 1.3 * pop, s % 2 ? 0 : t.mat, 0);
                VIS = k > 0.01 ? 1 : 0;
                E(BOX, t.x, Math.min(s, raw) * SH + 0.04, t.z, 1.46, Math.max(0.002, 0.08 * k), 1.46, 0, 0);
                const glw = winGlow(e.lb, e.hat, t.x * 3.1 + t.z * 7.7 + s * 1.3, 1, 0.56 - e.drop * 0.25);
                VIS = k > 0.15 ? 1 : 0; TINT = glw * 1.2;
                E(BOX, t.x + 0.66, y + 0.04, t.z, 0.06, Math.max(0.002, 0.36 * k), 0.32, 4, glw * 0.65);
                VIS = k > 0.15 ? 1 : 0; TINT = glw * 1.2;
                E(BOX, t.x, y + 0.04, t.z + 0.66, 0.32, Math.max(0.002, 0.36 * k), 0.06, 4, glw * 0.65);
              }
              const h = raw * SH, rk = ease(clamp((raw - (t.H - 0.85)) / 0.85));
              top.set(t, raw >= t.H - 0.5 ? h : -1);
              VIS = rk > 0.02 ? 1 : 0;
              if (t.roof === 0) E(PRISM, t.x, h + 0.35 * rk, t.z, 1.4, Math.max(0.002, 0.7 * rk), 1.4, 5, 0);
              else if (t.roof === 1) E(BALL, t.x, h + 0.2 * rk, t.z, Math.max(0.002, 1.05 * rk), Math.max(0.002, 1.05 * rk), Math.max(0.002, 1.05 * rk), 3, e.kick * 0.25 * rk);
              else {
                E(BOX, t.x, h + 0.08 * rk, t.z, 1.0, Math.max(0.002, 0.16 * rk), 1.0, 0, 0);
                VIS = rk > 0.02 ? 1 : 0;
                E(CYL, t.x, h + (0.5 + e.bass * 0.4) * rk, t.z, Math.max(0.002, 0.5 * rk), Math.max(0.002, 0.5 * rk), Math.max(0.002, 0.5 * rk), 6, (0.4 + e.kick * 0.8) * rk);
              }
            }
            for (const [a, b] of P.bridges) {
              const ha = top.get(a), hb = top.get(b);
              const bk = ha > 0 && hb > 0 ? 1 : 0;
              const h = ha > 0 && hb > 0 ? Math.min(ha, hb) : 1.5;
              const alongX = b.i !== a.i;
              if (!alongX) rot(0, 1, 0, PI / 2);
              VIS = bk;
              E(ARCH, (a.x + b.x) / 2, h - 0.5, (a.z + b.z) / 2, 1.1, Math.max(0.002, 1.0 * bk), 0.9, 0, 0);
            }
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 2.4; c.tz = 0;
            c.yaw = PI / 4 + Math.sin(e.lt * 0.05) * 0.35; c.elev = 0.55; c.size = P.G * 1.45 + 1.6; c.persp = 0.12;
            c.twist = 0.075 * e.drop * (0.5 + e.bass + 0.5 * e.kick) * e.K;
            c.sunAz = -0.6; c.sunEl = 0.55; c.lr = P.G * 2 + 6; c.fogN = 8; c.fogF = 26;
          },
        },

        cutouts: {
          style: 3,
          // A pop-up paper theatre: rows of flat cut-outs facing the camera (hills, a sun, mountains, towers,
          // arches, trees) that extrude toward you as the bass rises and flatten back to paper in breaks.
          init(r) {
            const ROWS = [[-7, 3, [4, 4, 0]], [-3.6, 4, [2, 3, 2, 1]], [-0.6, 5, [1, 5, 3, 5, 2]], [2.6, 4, [5, 0, 5, 1]]];
            const SIZE = [[4.5, 7], [2.6, 4.2], [1.6, 2.6], [0.9, 1.5]];
            const MATS = [1, 2, 3, 5], list = [];
            ROWS.forEach(([v, n, kinds], row) => {
              for (let k = 0; k < n; k++) {
                const u = ((k + 0.5) / n * 2 - 1) * (9 - row) + (r() - 0.5) * 2.2;
                const [s0, s1] = SIZE[row];
                list.push({ type: kinds[(k + ((r() * 2) | 0)) % kinds.length], u, v: v + (r() - 0.5) * 0.8, s: s0 + r() * (s1 - s0), mat: MATS[(row + k + ((r() * 2) | 0)) % 4], band: 4 + ((r() * 80) | 0), ph: r(), row });
              }
            });
            const conf = [];
            for (let i = 0; i < 18; i++) conf.push([r() * 2 - 1, r(), r() * 2 - 1, r()]);
            return { list, conf };
          },
          build(e, P) {
            center(0, 1.5, 0, 9, 0);
            E(BOX, 0, -0.15, 0, 90, 0.3, 90, 0, 0);
            // Bar-by-bar theatre staging: rows rise sequentially from back to front across bars.
            const bc = barCont(e.lb), stage = bc % 8, rowWave = stage < 4 ? stage : 8 - stage;
            const flip = e.snares % P.list.length, Y = PI / 4, rx = Math.cos(Y), rz = -Math.sin(Y), tx = Math.sin(Y), tz = Math.cos(Y);
            for (let i = 0; i < P.list.length; i++) {
              const s = P.list[i];
              const band = e.spec ? e.spec[s.band] : e.bass;
              const rowBuild = 0.72 + 0.38 * clamp(rowWave - s.row * 0.75);
              const depth = (0.04 + (band * 1.5 * e.K + e.drop * 0.45) * (0.5 + s.row * 0.2)) * (1 - e.brk * 0.85);
              const hop = Math.max(0, Math.sin(PI * clamp((e.bp - s.ph * 0.2) * 3))) * 0.25 * e.kick * (s.row > 1 ? 1 : 0);
              const x = rx * s.u + tx * s.v, z = rz * s.u + tz * s.v, m = s.mat, sz = s.s * rowBuild;
              const turn = Y + Math.sin(e.lt * 0.3 + s.ph * 6) * 0.06 + (i === flip ? ease(e.snPh) * TAU : 0);
              rot(0, 1, 0, turn);
              if (s.type === 0) E(CYL, x, sz * 0.5 + 0.6 + hop, z, sz, sz, depth, m, s.row ? 0 : 0.25);
              else if (s.type === 1) E(ARCH, x, sz * 0.6 + hop, z, sz, sz * 1.2, depth, m, 0);
              else if (s.type === 2) E(PRISM, x, sz * 0.5 + hop, z, sz * 1.2, sz, depth, m, 0);
              else if (s.type === 3) {
                E(BOX, x, sz * 0.75 + hop, z, sz * 0.55, sz * 1.5, depth, m, 0);
                rot(0, 1, 0, turn);
                E(PRISM, x, sz * 1.5 + sz * 0.2 + hop, z, sz * 0.7, sz * 0.4, depth, 0, 0);
              } else if (s.type === 4) E(CYL, x, 0, z, sz * 2, sz * 2, depth * 0.7, m, 0);
              else {
                E(BOX, x, sz * 0.25 + hop, z, sz * 0.14, sz * 0.5, depth, 4, 0);
                rot(0, 1, 0, turn);
                E(PRISM, x, sz * 0.95 + hop, z, sz * 0.8, sz * 1.1, depth, m, 0);
              }
            }
            for (let i = 0; i < P.conf.length; i++) {
              const [cx, cy, cz, cr] = P.conf[i];
              const y = 8 - ((e.lt * (0.5 + cr * 0.6) + cy * 8) % 8);
              rot(cr, 1, 0.3, e.lt * (1 + cr * 2));
              E(BOX, cx * 8, y, cz * 8, 0.3, 0.02 + e.hat * 0.2, 0.3, 1 + (i % 3), e.hat * 0.5);
            }
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 2.2; c.tz = 0;
            c.yaw = PI / 4 + Math.sin(e.lt * 0.1) * 0.1; c.elev = 0.3; c.size = 7.4; c.persp = 0.35;
            c.sunAz = -0.7; c.sunEl = 0.5; c.lr = 17; c.fogN = 8; c.fogF = 30;
          },
        },

        cube: {
          style: 1,
          init(r) { return { n: 3 + ((r() * 2) | 0), spin: r() < 0.5 ? 1 : -1, ax: (r() * 3) | 0 }; },
          build(e, P) {
            center(0, 0, 0, P.n * 1.2, -P.n);
            const n = P.n, half = (n - 1) / 2, rmin = n % 2 ? 0 : 0.5;
            const sp = 1.06 + 0.14 * e.kick * e.K + 0.25 * e.bass * e.K + e.drop * 0.1;
            // Every bar, one slice of cells slides outward and turns 90 deg; every 2 bars, shells invert.
            const bar = Math.floor(e.lb / 4), bf = (e.lb / 4) - bar;
            const slP = ease5(clamp(bf / 0.45)), slOut = Math.sin(PI * clamp(bf / 0.55));
            const slAx = (bar + P.ax) % 3, slLayer = (bar % n) - half;
            const invBar = Math.floor(e.lb / 8), invF = (e.lb / 8) - invBar, p = ease5(clamp((invF - 0.5) / 0.45)), par = invBar & 1;
            const yaw = e.lt * 0.18 * P.spin;
            const cy = Math.cos(yaw), sy = Math.sin(yaw);
            const axes = [[1, 0, 0], [0, 1, 0], [0, 0, 1]], A = axes[(invBar + P.ax) % 3], SA0 = axes[slAx];
            let idx = 0;
            for (let i = 0; i < n; i++) for (let j = 0; j < n; j++) for (let k = 0; k < n; k++) {
              const x = i - half, y = j - half, z = k - half;
              const r = Math.max(Math.abs(x), Math.abs(y), Math.abs(z));
              const r2 = half + rmin - r;
              const ratio = r > 0 ? r2 / r : 1;
              const s = lerp(par ? ratio : 1, par ? 1 : ratio, p) * sp;
              let px = x * s, py = y * s, pz = z * s;
              const inSlice = (slAx === 0 ? x : slAx === 1 ? y : z) === slLayer;
              if (inSlice) {
                const ang = slP * PI * 0.5 * P.spin, cs = Math.cos(ang), sn = Math.sin(ang);
                if (slAx === 0) { const ny = cs * py - sn * pz, nz = sn * py + cs * pz; py = ny; pz = nz; px += (x >= 0 ? 1 : -1) * 0.48 * slOut; }
                else if (slAx === 1) { const nx = cs * px + sn * pz, nz = -sn * px + cs * pz; px = nx; pz = nz; py += (y >= 0 ? 1 : -1) * 0.48 * slOut; }
                else { const nx = cs * px - sn * py, ny = sn * px + cs * py; px = nx; py = ny; pz += (z >= 0 ? 1 : -1) * 0.48 * slOut; }
              }
              rot(A[0], A[1], A[2], p * PI * 0.5);
              if (inSlice) rotThen(SA0[0], SA0[1], SA0[2], slP * PI * 0.5 * P.spin);
              rotThen(0, 1, 0, yaw);
              const m = r >= half ? 1 : r >= half - 1 ? 2 : 3;
              TINT = (inSlice ? slOut * 0.28 : 0) + (winGlow(e.lb, e.hat, idx * 3.3, 1, 0.92) * e.hat * 0.5);
              E(BOX, cy * px + sy * pz, py, -sy * px + cy * pz, 0.96, 0.96, 0.96, m, 0);
              idx++;
            }
            // An impossible frame turns the other way: one beam sits behind where it should be in front.
            const R = (n * 0.5 + 0.9) * sp, fy = -yaw * 0.7, c2 = Math.cos(fy), s2 = Math.sin(fy), th = 0.16;
            for (let b = 0; b < 12; b++) {
              const ax = b >> 2, u = b & 1 ? 1 : -1, v = b & 2 ? 1 : -1;
              const pt = ax === 0 ? [0, u * R, v * R] : ax === 1 ? [u * R, 0, v * R] : [u * R, v * R, 0];
              const sz = ax === 0 ? [2 * R + th, th, th] : ax === 1 ? [th, 2 * R + th, th] : [th, th, 2 * R + th];
              rot(0, 1, 0, fy);
              if (b === 5) BIAS = 0.03;
              E(BOX, c2 * pt[0] + s2 * pt[2], pt[1], -s2 * pt[0] + c2 * pt[2], sz[0], sz[1], sz[2], 0, e.kick * 0.15);
            }
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 0; c.tz = 0;
            c.yaw = PI / 4; c.elev = ISO; c.size = P.n * 1.35 + 1.4; c.persp = 0.05;
            c.sunAz = 0.2; c.sunEl = 0.8; c.lr = P.n * 2 + 3; c.fogN = 8; c.fogF = 24;
          },
        },

        islands: {
          style: 0,
          init(r) {
            const K = 4, list = [];
            for (let i = 0; i < K; i++) {
              const a = (i / K) * TAU + r() * 0.6;
              list.push({ x: Math.cos(a) * 4.6, z: Math.sin(a) * 4.6, y: -0.8 + r() * 3, w: 2.2 + r(), type: i % 4, ph: r() * 6, fall: r() < 0.5 });
            }
            return { list };
          },
          build(e, P) {
            center(0, 0, 0, 7, -4);
            const WY = -4;
            // Islands raise their bridges one span per bar (and lower/re-raise in an 8-bar architectural cycle).
            const bc = barCont(e.lb), cyc = bc % 8, brWave = cyc < 4 ? cyc : 8 - cyc;
            const isl = (t, type, glow, rise) => {
              const y = t.y + Math.sin(e.lt * 0.6 + t.ph) * 0.25 + e.bass * 0.25 * e.K + rise * 0.45;
              E(BOX, t.x, y, t.z, t.w, 0.5, t.w, 2, 0);
              E(BOX, t.x, y - 0.55, t.z, t.w * 0.8, 0.6, t.w * 0.8, 4, 0);
              E(BOX, t.x, y - 1.15, t.z, t.w * 0.55, 0.6, t.w * 0.55, 4, 0);
              E(BOX, t.x, y - 1.75, t.z, t.w * 0.28, 0.6, t.w * 0.28, 4, 0);
              const b = y + 0.25, hK = 0.8 + 0.35 * rise;
              if (type === 0) {
                for (let s = 0; s < 3; s++) E(BOX, t.x, b + (0.35 + s * 0.7) * hK, t.z, 0.9 - s * 0.12, 0.7 * hK, 0.9 - s * 0.12, s % 2 ? 0 : 1, 0);
                E(PRISM, t.x, b + 2.4 * hK, t.z, 0.9, 0.6, 0.9, 5, 0);
              } else if (type === 1) {
                E(ARCH, t.x, b + 0.7 * hK, t.z, 1.4, 1.4 * hK, 0.45, 0, 0);
                E(BALL, t.x, b + 1.75 * hK, t.z, 0.7, 0.7, 0.7, 6, glow);
              } else if (type === 2) {
                for (let s = 0; s < 3; s++) E(BOX, t.x, b + (0.2 + s * 0.4) * hK, t.z, 1.6 - s * 0.5, 0.4 * hK, 1.6 - s * 0.5, s === 2 ? 3 : 0, 0);
              } else {
                for (let s = 0; s < 4; s++) {
                  rot(1, 0, 0, PI / 2);
                  E(CYL, t.x + (s & 1 ? 0.5 : -0.5), b + 0.6 * hK, t.z + (s & 2 ? 0.5 : -0.5), 0.22, 0.22, 1.2 * hK, 0, 0);
                }
                rot(1, 0, 0, PI / 2);
                E(CYL, t.x, b + 1.28 * hK, t.z, 1.5, 1.5, 0.16, 1, 0);
              }
              return y;
            };
            const tops = [];
            for (let i = 0; i < P.list.length; i++) tops.push(isl(P.list[i], P.list[i].type, 0.4 + e.kick * 0.8, clamp(brWave - i * 0.7)) + 0.25);
            // Stair bridges raise step-by-step on the bar between islands; one step lights smoothly per beat.
            for (let i = 0; i < P.list.length; i++) {
              const a = P.list[i], b = P.list[(i + 1) % P.list.length];
              const ya = tops[i], yb = tops[(i + 1) % P.list.length];
              const dx = b.x - a.x, dz = b.z - a.z, len = Math.hypot(dx, dz);
              const steps = 9, yaw = Math.atan2(dx, dz);
              const brSpan = clamp(brWave - i);
              for (let s = 1; s < steps; s++) {
                const f = s / steps;
                if (f * len < a.w * 0.45 || (1 - f) * len < b.w * 0.45) continue;
                const rise = ease(clamp(brSpan * 1.4 - f * 0.5));
                rot(0, 1, 0, yaw);
                const beatW = Math.exp(-Math.pow((((e.lb * 2) % steps) - s + steps) % steps - 0.5, 2) * 1.5);
                TINT = beatW * 0.4 * e.kick * rise;
                const sy = lerp(WY - 0.2, lerp(ya, yb, f) - 0.06, rise);
                E(BOX, a.x + dx * f, sy, a.z + dz * f, 0.7 * (0.4 + 0.6 * rise), 0.12, (len / steps) * 0.8 * (0.4 + 0.6 * rise), 0, 0);
              }
              if (a.fall) {
                // A thin sheet of light falls from the island into the water.
                const x = a.x + a.w * 0.5 + 0.03, top = ya - 0.3, len = top - WY;
                E(BOX, x, (top + WY) / 2, a.z, 0.04, len, 0.42, 2, 0.15);
                for (let s = 0; s < 3; s++) E(BOX, x + 0.02, top - ((e.lt * 2.2 + (s * len) / 3) % len), a.z, 0.04, 0.5, 0.44, 6, 0.5 + e.hat * 0.5);
              }
            }
            // The water reflects other buildings than the ones above it.
            FAM = 1;
            for (let i = 0; i < P.list.length; i++) isl(P.list[i], (P.list[i].type + 2) % 4, 0.6, clamp(brWave - i * 0.7));
            FAM = 0;
            FAM = 2;
            E(0, 0, WY, 0, 60, 0.04, 60, 7, 0);
            FAM = 0;
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 0; c.tz = 0;
            c.yaw = PI / 4 + e.lt * 0.03; c.elev = 0.5; c.size = 8.6; c.persp = 0.18;
            c.sunAz = -0.3; c.sunEl = 0.5; c.lr = 13; c.fogN = 7; c.fogF = 26; c.water = -4;
          },
        },

        moire: {
          style: 1,
          init(r) { return { N: 13, sp: 0.72, tw: 0.2 + r() * 0.3 }; },
          build(e, P) {
            center(0, 0, 0, P.N * 0.5, 0);
            const N = P.N, half = (N - 1) / 2, maxR = half * P.sp * 1.42;
            E(BOX, 0, -0.1, 0, N * P.sp + 1.5, 0.2, N * P.sp + 1.5, 4, 0);
            // Bar-by-bar terrace wave: concentric stepped plinths rise outward one ring per bar.
            const bc = barCont(e.lb), terr = (bc % 6) / 6 * maxR;
            const ring = (e.lb % 1) * maxR * 1.3;
            for (let i = 0; i < N; i++) for (let j = 0; j < N; j++) {
              const x = (i - half) * P.sp, z = (j - half) * P.sp, r = Math.hypot(x, z);
              const bin = Math.min(127, 4 + ((r / maxR) * 80) | 0);
              const sp = e.spec ? e.spec[bin] : e.bass;
              const terrace = 0.65 * Math.exp(-Math.pow((r - terr) * 0.85, 2));
              const h = 0.15 + terrace + sp * 2.6 * e.K * (0.55 + e.bass) + 0.35 * Math.sin(r * 1.4 - e.lb * PI * 0.5) * (0.35 + e.mid) + 0.35;
              rot(0, 1, 0, r * P.tw + e.lt * 0.25 + bc * 0.22);
              const em = Math.exp(-Math.abs(r - ring) * 2.2) * (0.3 + e.kick) * 0.8;
              E(BOX, x, h / 2, z, 0.5, Math.max(0.05, h), 0.5, (i + j) % 2 ? 0 : 4, em);
            }
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 0.6; c.tz = 0;
            c.yaw = PI / 4 + e.lt * 0.06; c.elev = 0.86; c.size = 6.4; c.persp = 0.22;
            c.sunAz = -0.9; c.sunEl = 0.5; c.lr = 11; c.fogN = 6; c.fogF = 20;
          },
        },

        lattice: {
          style: 2,
          init(r) {
            const boxes = [];
            for (let i = 0; i < 8; i++) boxes.push([(r() * 5) | 0, (r() * 5) | 0, (r() * 5) | 0, r()]);
            return { S: 2.4, N: 5, boxes };
          },
          build(e, P) {
            const S = P.S, N = P.N, span = N * S, h = (N - 1) / 2 * S;
            center(0, 0, 0, span * 0.62, -h);
            const sh = (e.lb * 0.11) % S;
            // Bar-by-bar re-threading: each bar shuttles one axis family through the trellis and shifts interior cells.
            const bar = Math.floor(e.lb / 4), bf = (e.lb / 4) - bar, reAx = bar % 3;
            const shut = Math.sin(PI * clamp(bf / 0.52)) * S * 0.42, bc = barCont(e.lb);
            // the outermost planes thin to nothing, so the endless scroll has no seam
            const tp = (u) => clamp((h + S / 2 - Math.abs(u + S / 2)) / S);
            for (let a = 0; a < N; a++) for (let b = 0; b < N; b++) {
              const u = a * S - h - sh, v = b * S - h - sh, th = 0.14 * Math.min(tp(u), tp(v));
              const par = (a + b) & 1 ? 1 : -1;
              E(BOX, reAx === 0 ? shut * par : 0, u, v, span * (reAx === 0 ? 0.85 + 0.15 * Math.cos(PI * clamp(bf / 0.52)) : 1), th, th, 0, 0);
              E(BOX, u, reAx === 1 ? shut * par : 0, v, th, span * (reAx === 1 ? 0.85 + 0.15 * Math.cos(PI * clamp(bf / 0.52)) : 1), th, 1, 0);
              E(BOX, u, v, reAx === 2 ? shut * par : 0, th, th, span * (reAx === 2 ? 0.85 + 0.15 * Math.cos(PI * clamp(bf / 0.52)) : 1), 2, 0);
            }
            for (let i = 0; i < N; i++) for (let j = 0; j < N; j++) for (let k = 0; k < N; k++) {
              const s = (0.34 + 0.14 * e.kick * e.K) * Math.min(tp(i * S - h - sh), tp(j * S - h - sh), tp(k * S - h - sh));
              const glw = winGlow(e.lb, e.hat, i * 7 + j * 13 + k * 29, 2, 0.82);
              TINT = glw * 1.1;
              E(BOX, i * S - h - sh, j * S - h - sh, k * S - h - sh, s, s, s, 3, glw * (0.45 + 0.45 * e.hat));
            }
            for (let bi = 0; bi < P.boxes.length; bi++) {
              const [i, j, k, r] = P.boxes[bi];
              const t = 0.06 + e.bass * e.K * 0.9 * r;
              const slide = ((bi % 3 === reAx) ? shut * 0.8 : 0);
              rot(0.3, 1, 0.2, e.lt * (0.35 + r * 0.5) + bc * 0.4);
              E(BOX, i * S - h - sh + S / 2 + (reAx === 0 ? slide : 0), j * S - h - sh + S / 2 + (reAx === 1 ? slide : 0), k * S - h - sh + S / 2 + (reAx === 2 ? slide : 0), 0.95, t, 0.95, 5, e.kick * 0.3);
            }
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 0; c.tz = 0;
            c.yaw = PI / 4 + e.lt * 0.04; c.elev = 0.46 + Math.sin(e.lt * 0.08) * 0.14; c.size = 7.4; c.persp = 0.36;
            c.roll = 0;
            c.sunAz = -0.5; c.sunEl = 0.7; c.lr = 14; c.fogN = 6; c.fogF = 26;
          },
        },

        spiral: {
          style: 3,
          init(r) { return { n: 22, k: 0.885, th: 0.24 + r() * 0.12, dir: r() < 0.5 ? 1 : -1 }; },
          build(e, P) {
            center(0, 0, -9, 6.5, -4);
            const step = e.lb * 0.14, ph = step % 1, base = Math.floor(step);
            // Bar-by-bar twist ratchet and alternating rib breath along the tunnel.
            const bc = barCont(e.lb), bar = Math.floor(e.lb / 4), bf = (e.lb / 4) - bar;
            const ribPulse = Math.sin(PI * clamp(bf / 0.42));
            for (let i = 0; i < P.n; i++) {
              const f = i - ph;
              const fadeIn = clamp((f + 1.0) / 1.4), fadeOut = clamp((P.n - 2 - f) / 3);
              const s = 5.4 * Math.pow(P.k, f) * fadeIn * fadeOut;
              const z = -1.2 - f * 1.25;
              const a = f * P.th * P.dir + e.lt * 0.045 * P.dir + bc * 0.22 * P.dir;
              const gi = i + base + 400;
              const cs = Math.cos(a), sn = Math.sin(a);
              // Shift arch slightly along its local up vector so the hollow opening sits dead-center on the tunnel axis.
              const ox = -sn * 0.08 * s, oy = cs * 0.08 * s;
              const barScale = (gi % 4 === (bar % 4)) ? 1 + 0.09 * ribPulse : 1;
              rot(0, 0, 1, a);
              const pulse = (gi % 4 === 0) ? 0.2 + e.kick * 0.55 : 0;
              E(ARCH, ox, oy, z, s * barScale, s * 1.15 * barScale, 0.2 * s * (1 + e.bass * 0.45 * e.K), 1 + (gi % 4), pulse);
              // Inner luminous keystone orb gliding along the spiral wall
              if (gi % 2 === 0 && f > 0.2) {
                const rr = 0.21 * s, ba = a + PI * 0.5;
                E(BALL, Math.cos(ba) * rr, Math.sin(ba) * rr, z, 0.06 * s, 0.06 * s, 0.06 * s, 6, 0.5 + e.hat * 0.6 + e.kick * 0.45);
              }
            }
            // Distant vanishing beacon at the heart of the spiral
            const beaconS = 0.55 + 0.3 * e.bass * e.K + 0.25 * e.kick;
            E(BALL, 0, 0, -24, beaconS, beaconS, beaconS, 6, 1.0 + e.drop * 0.6);
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 0; c.tz = -4.2;
            c.yaw = Math.sin(e.lt * 0.12) * 0.04; c.elev = 0.02; c.size = 3.5; c.persp = 0.46;
            c.roll = 0;
            c.sunAz = 0.55; c.sunEl = 0.55; c.lr = 16; c.fogN = 5; c.fogF = 30;
          },
        },

        eclipse: {
          style: 4,
          dark: true,
          // Obsidian monolith sanctuary split down the center, ringed by impossible tilted stone orbits under a total eclipse.
          init(r) {
            const pillars = [];
            for (let i = 0; i < 10; i++) {
              const a = (i / 10) * TAU + r() * 0.18, rad = 5.4 + r() * 2.2;
              pillars.push({ x: Math.cos(a) * rad, z: Math.sin(a) * rad, h: 1.6 + r() * 3.6, w: 0.42 + r() * 0.35, ph: r() * 6, band: 6 + ((r() * 64) | 0) });
            }
            const shards = [];
            for (let i = 0; i < 16; i++) shards.push([r() * TAU, 3.0 + r() * 3.8, -1.2 + r() * 5.8, 0.28 + r() * 0.4, r()]);
            return { pillars, shards, dir: r() < 0.5 ? 1 : -1 };
          },
          build(e, P) {
            center(0, 1.8, 0, 7.5, -2.6);
            const yb = -2.6;
            const bc = barCont(e.lb), crownWave = (bc % 10);
            // Stepped obsidian altar plinth with glowing inlaid channel rings
            E(BOX, 0, yb - 0.25, 0, 8.6, 0.5, 8.6, 4, 0);
            E(BOX, 0, yb + 0.12, 0, 6.2, 0.28, 6.2, 0, 0);
            E(BOX, 0, yb + 0.28, 0, 5.4, 0.05, 5.4, 6, 0.32 + e.kick * 0.55);
            E(BOX, 0, yb + 0.42, 0, 4.9, 0.24, 4.9, 4, 0);

            // Split brutalist monolith halves breathing open on kicks and widening dramatically on drops
            const split = 0.82 + 0.52 * e.drop + 0.18 * e.kick * e.K + 0.14 * e.bass * e.K;
            const mh = 6.2 + 0.65 * e.bass * e.K;
            for (const sgn of [-1, 1]) {
              E(BOX, sgn * split, yb + 0.54 + mh * 0.5, 0, 1.35, mh, 2.0, 0, 0);
              // Crown bevel & recessed obsidian collar bands
              E(BOX, sgn * split, yb + 0.54 + mh + 0.18, 0, 1.5, 0.32, 2.15, 5, 0);
              for (let k = 0; k < 3; k++) {
                const cy = yb + 1.6 + k * 1.7;
                E(BOX, sgn * split, cy, 0, 1.42, 0.14, 2.08, 4, 0);
              }
              // Vertical glowing spectrum light-slits carved into each monolith face
              for (let k = 0; k < 5; k++) {
                const b = e.spec ? e.spec[8 + k * 12] : e.bass;
                const sh = 0.55 + b * 1.15 * e.K;
                const sy = yb + 1.4 + k * 1.08;
                const em = 0.4 + b * 0.9 + e.kick * 0.5;
                E(BOX, sgn * (split - 0.69), sy, 0, 0.08, sh, 0.42, 6, em);
                E(BOX, sgn * split, sy, 1.02, 0.14, sh * 0.85, 0.06, 6, em * 0.9);
              }
            }
            // Twin obsidian lintel bridge suspended impossibly above the split
            E(ARCH, 0, yb + 0.54 + mh + 0.9, 0, split * 2 + 1.7, 1.5, 1.4, 1, 0);

            // Radiant eclipse core hovering inside the split: dark obsidian orb ringed by glowing segmented arcs
            const coreY = yb + 3.45 + Math.sin(e.lt * 1.1) * 0.22;
            const coreR = 0.68 + 0.16 * e.kick * e.K + 0.12 * e.bass * e.K;
            E(BALL, 0, coreY, 0, coreR, coreR, coreR, 4, 0);
            for (let k = 0; k < 12; k++) {
              const a = (k / 12) * TAU + e.lt * 0.8 * P.dir;
              const rR = coreR * 1.12;
              rot(0, 1, 0, -a);
              E(BOX, Math.cos(a) * rR, coreY + Math.sin(a * 2) * 0.08, Math.sin(a) * rR, 0.07, 0.07, 0.34, 6, 0.95 + e.kick * 0.9);
            }

            // Three concentric impossible stone orbital rings tilted on intersecting planes, stepping inclination on bars
            for (let ring = 0; ring < 3; ring++) {
              const segs = 16 + ring * 4, rad = 2.85 + ring * 1.05;
              const tiltX = (ring === 0 ? 0.42 : ring === 1 ? -0.55 : 0.18) + Math.sin(e.lt * 0.22 + ring + bc * 0.28) * 0.18;
              const tiltZ = (ring === 0 ? -0.32 : ring === 1 ? 0.48 : -0.62) + Math.cos(bc * 0.22 + ring * 1.4) * 0.1;
              const spin = e.lt * (0.28 - ring * 0.06) * (ring % 2 ? -1 : 1) * P.dir;
              const cx0 = Math.cos(tiltX), sx0 = Math.sin(tiltX), cz0 = Math.cos(tiltZ), sz0 = Math.sin(tiltZ);
              const beatPos = (e.lb * 2 + ring * 5) % segs;
              for (let i = 0; i < segs; i++) {
                const a = (i / segs) * TAU + spin;
                let px = Math.cos(a) * rad, py = 0, pz = Math.sin(a) * rad;
                // Tilt about X then Z
                const y1 = py * cx0 - pz * sx0, z1 = py * sx0 + pz * cx0;
                const x2 = px * cz0 - y1 * sz0, y2 = px * sz0 + y1 * cz0;
                let dSeg = Math.abs(i - beatPos); dSeg = Math.min(dSeg, segs - dSeg);
                const glw = Math.max(Math.exp(-dSeg * dSeg * 0.9), (ring === 0 && i % 4 === 0) ? 0.75 : 0);
                rot(0, 1, 0, -a);
                rotThen(1, 0, 0, tiltX);
                rotThen(0, 0, 1, tiltZ);
                const w = (TAU * rad / segs) * 0.68;
                const th = (ring === 0 ? 0.24 : 0.18) + glw * 0.07 * e.kick;
                TINT = glw * 0.95;
                E(BOX, x2, coreY + y2, z1, th, th, w, ring === 1 ? 2 : 0, glw * (0.6 + e.kick * 0.75));
              }
            }

            // Outer ring of slender basalt obelisks responding to the spectrum and stepping taller on bars
            for (let pi = 0; pi < P.pillars.length; pi++) {
              const p = P.pillars[pi];
              const b = e.spec ? e.spec[p.band] : e.bass;
              const crown = clamp((crownWave < 5 ? crownWave : 10 - crownWave) - (pi % 5) * 0.85);
              const h = p.h * (0.72 + 0.48 * crown) + b * 2.1 * e.K;
              E(BOX, p.x, yb + h * 0.5, p.z, p.w, h, p.w, 4, 0);
              E(BOX, p.x, yb + h + 0.09, p.z, p.w * 0.85, 0.14, p.w * 0.85, 6, 0.35 + b * 0.8 + e.hat * 0.5);
            }
            // Drifting obsidian steps & ember motes
            for (let i = 0; i < P.shards.length; i++) {
              const [ang, rad, y0, sc, fr] = P.shards[i];
              const a = ang + e.lt * 0.08 * P.dir;
              const y = y0 + Math.sin(e.lt * 0.7 + fr * 8) * 0.35;
              rot(fr, 1, 0.2, e.lt * 0.5 + fr * 6);
              const spark = fr > 0.72;
              E(BOX, Math.cos(a) * rad, y, Math.sin(a) * rad, sc, spark ? sc * 0.25 : sc * 0.45, sc, spark ? 6 : 3, spark ? 0.5 + e.hat * 0.9 : 0);
            }
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 1.1; c.tz = 0;
            c.yaw = PI / 4 + Math.sin(e.lt * 0.07) * 0.28; c.elev = 0.26; c.size = 6.6; c.persp = 0.42;
            c.sunAz = -0.35; c.sunEl = 0.42; c.lr = 16; c.fogN = 8; c.fogF = 28;
          },
        },

        abyss: {
          style: 4,
          dark: true,
          // Open cutaway sunken Escher stairwell plunging into a glowing dark abyss, bridged by cantilevered obsidian spans.
          init(r) {
            const towers = [];
            for (let i = 0; i < 4; i++) towers.push({ h: 2.2 + r() * 2.2, ph: r() * 6 });
            return { tiers: 7, span: 6.2, towers, dir: r() < 0.5 ? 1 : -1 };
          },
          build(e, P) {
            center(0, -3.2, 0, 8.5, -14);
            const T = P.tiers, stepH = 2.1, span = P.span;
            const scroll = (e.lb * 0.16) % 1;
            const totalS = 16;
            const walkerF = e.lb % totalS, walker = Math.floor(walkerF), wf = walkerF - walker;
            // Bar-by-bar bridge extension across the chasm + rim tower steps.
            const bc = barCont(e.lb), brWave = bc % 6, brExt = brWave < 3 ? brWave : 6 - brWave;

            // Outer stepped cutaway rim parapet framing the abyss opening on the far sides (-X, -Z)
            const topHalf = span * 0.5;
            E(BOX, -0.4, 3.85, -topHalf - 1.15, span + 2.4, 0.55, 1.5, 0, 0);
            E(BOX, -topHalf - 1.15, 3.85, 0.35, 1.5, 0.55, span + 1.0, 1, 0);
            for (let k = 0; k < 4; k++) {
              const px = k < 2 ? -topHalf - 1.2 : topHalf + 0.2;
              const pz = k % 2 ? -topHalf - 1.2 : topHalf + 0.2;
              if (px > 0 && pz > 0) continue; // Keep camera corner wide open!
              const th = P.towers[k].h * (0.78 + 0.35 * clamp(brExt - (k % 3) * 0.7));
              E(BOX, px, 4.1 + th * 0.5, pz, 0.9, th, 0.9, 4, 0);
              E(BOX, px, 4.1 + th + 0.12, pz, 0.72, 0.18, 0.72, 6, 0.55 + e.kick * 0.8);
            }

            for (let ti = 0; ti < T; ti++) {
              const fy = ti - scroll;
              const y = 2.6 - fy * stepH;
              // the tier leaving at the rim and the one arriving in the depths thin out, so the endless descent has no seam
              ESC = Math.min(clamp(1 + fy), clamp(T - 1 - fy));
              const breathe = 1 + 0.06 * e.drop + 0.03 * e.bass * e.K * Math.sin(fy * 1.2 - e.lb);
              const half = span * 0.5 * breathe;
              const wallTh = 0.62;
              const wave = Math.exp(-Math.abs(fy - (e.lb * 0.65 % T)) * 1.35) * (0.4 + e.kick * 0.8);

              // Two far obsidian shaft walls (-Z and -X): cutaway on +X and +Z lets the camera gaze straight into the chasm!
              E(BOX, 0, y, -half - wallTh * 0.5, half * 2 + wallTh * 2, stepH * 0.92, wallTh, 0, 0);
              E(BOX, -half - wallTh * 0.5, y, 0, wallTh, stepH * 0.92, half * 2, 1, 0);
              // Low cutaway side sills on the near walls so the 3D shaft volume reads unmistakably without blocking the interior
              E(BOX, half + wallTh * 0.5, y - stepH * 0.32, -half * 0.35, wallTh, 0.35, half * 1.3, 4, 0);
              E(BOX, -half * 0.35, y - stepH * 0.32, half + wallTh * 0.5, half * 1.3, 0.35, wallTh, 4, 0);

              // Luminous architectural ledge rails ringing the inside of every tier
              const em = 0.25 + wave * 0.9 + (ti === 0 ? 0.2 : 0);
              E(BOX, 0, y + stepH * 0.44, -half + 0.05, half * 2, 0.08, 0.09, 6, em);
              E(BOX, -half + 0.05, y + stepH * 0.44, 0, 0.09, 0.08, half * 2, 6, em);

              // Continuous descending Escher staircases lining both inner canyon walls (smooth beat glide)
              const stairsPerWall = 5;
              for (let s = 0; s < stairsPerWall; s++) {
                const u = -half + 0.6 + (s / stairsPerWall) * (half * 2 - 1.1);
                const sy = y + stepH * 0.36 - (s / stairsPerWall) * (stepH * 0.48);
                let d1 = Math.abs(((ti * 5 + s) % totalS) - walkerF); d1 = Math.min(d1, totalS - d1);
                const g1 = Math.exp(-d1 * d1 * 1.4);
                TINT = g1 * 1.1;
                E(BOX, u, sy, -half + 0.48, 0.96, 0.16, 0.84, 5, g1 * (0.85 + e.kick * 0.7));
                const sy2 = y - stepH * 0.12 - (s / stairsPerWall) * (stepH * 0.48);
                let d2 = Math.abs(((ti * 5 + s + 2) % totalS) - walkerF); d2 = Math.min(d2, totalS - d2);
                const g2 = Math.exp(-d2 * d2 * 1.4);
                TINT = g2 * 1.1;
                E(BOX, -half + 0.48, sy2, u, 0.84, 0.16, 0.96, 3, g2 * (0.85 + e.kick * 0.7));
              }

              // Warm recessed lantern windows & arched alcoves carved into the dark canyon walls (beat-eased glow)
              for (let a = 0; a < 3; a++) {
                const off = (a - 1) * half * 0.56;
                const glw = winGlow(e.lb, e.hat, ti * 9.3 + a * 3.1, 2, 0.42 - e.drop * 0.15);
                TINT = glw * 1.15;
                E(BOX, off, y + 0.08, -half + 0.04, 0.42, 0.72, 0.08, 4, glw * (0.7 + e.hat * 0.45));
                TINT = glw * 1.15;
                E(BOX, -half + 0.04, y + 0.08, off, 0.08, 0.72, 0.42, 4, glw * (0.7 + e.hat * 0.45));
              }

              // Impossible cantilevered obsidian arch bridges extending across the void on the bar
              if (ti % 2 === 1) {
                const bi = (ti - 1) >> 1;
                const ext = 0.45 + 0.55 * clamp(brExt - bi * 0.75);
                const rotB = (ti % 4 === 1 ? 0 : PI / 2) + e.drop * 0.14 * Math.sin(e.lt + ti);
                rot(0, 1, 0, rotB);
                E(BOX, 0, y + 0.12, 0, half * 2.02 * ext, 0.24, 0.78, 0, 0);
                rot(0, 1, 0, rotB);
                E(ARCH, 0, y - 0.55, 0, half * 1.2 * ext, 1.15, 0.56, 2, 0);
                E(BOX, 0, y + 0.3, 0, 0.52 * ext, 0.14, 0.52, 6, (0.75 + e.kick * 0.9) * ext);
              }
            }

            ESC = 1;
            // Glowing beacon sphere hopping step-by-step down the top tier stairs
            const hopT = ease(wf);
            const hopX = lerp(-span * 0.38, span * 0.38, ((walker % 5) + hopT) / 5);
            E(BALL, hopX, 3.05 + Math.sin(PI * wf) * 0.55, -span * 0.5 + 0.48, 0.44, 0.44, 0.44, 6, 1.0 + e.kick * 0.8);

            // Blazing abyss core mandala glowing far below at the bottom of the well
            const coreY = 2.6 - T * stepH + 1.4;
            const cs = 1.9 + 0.55 * e.bass * e.K + 0.45 * e.kick;
            E(BALL, 0, coreY + 0.4, 0, cs * 0.58, cs * 0.58, cs * 0.58, 6, 1.2 + e.drop * 0.6);
            for (let k = 0; k < 2; k++) {
              const r = cs * (1.05 + k * 0.42);
              for (let s = 0; s < 4; s++) {
                const ang = e.lt * (0.45 - k * 0.75) + (s * PI) / 2 + k * PI * 0.25;
                rot(0, 1, 0, ang);
                E(BOX, Math.cos(ang) * r, coreY + 0.35 + k * 0.35, Math.sin(ang) * r, 0.14, 0.12, r * 1.4, 6, 0.75 + e.kick * 0.8);
              }
            }
          },
          cam(e, P, c) {
            c.tx = 0.3; c.ty = -2.2; c.tz = 0.3;
            c.yaw = PI / 4 + Math.sin(e.lt * 0.08) * 0.12; c.elev = 0.62; c.size = 6.2; c.persp = 0.46;
            c.sunAz = -0.5; c.sunEl = 0.75; c.lr = 16; c.fogN = 6; c.fogF = 27;
          },
        },

        cathedral: {
          style: 4,
          dark: true,
          // Midnight colonnade of tall slender obsidian arches over black mirror water reflecting an inverted ghost-cathedral.
          init(r) {
            const bays = [];
            for (let i = -2; i <= 2; i++) {
              for (let j = -1; j <= 1; j++) {
                if (i === 0 && j === 0) continue;
                bays.push({ x: i * 2.55, z: j * 3.1, h: 3.4 + r() * 2.0, ph: r() * 6, band: 8 + ((r() * 72) | 0), side: j === 0 ? 1 : 0, col: i + 2 });
              }
            }
            const motes = [];
            for (let i = 0; i < 20; i++) motes.push([(r() - 0.5) * 12, -1.2 + r() * 6.5, (r() - 0.5) * 8, r()]);
            return { bays, motes };
          },
          build(e, P) {
            center(0, 1.2, 0, 8.5, -2.2);
            const WY = -2.2;
            // Bar-by-bar bay construction: colonnade bays step taller along the nave and overhead tie-beams extend on bars.
            const bc = barCont(e.lb), bayWave = bc % 10, bayRise = bayWave < 5 ? bayWave : 10 - bayWave;
            const drawHall = (ghost) => {
              // Central dark sanctuary altar with glowing floating prism
              const ay = WY + 0.45;
              E(BOX, 0, ay, 0, 2.4, 0.5, 2.4, 0, 0);
              E(BOX, 0, ay + 0.3, 0, 1.8, 0.12, 1.8, 6, 0.45 + e.kick * 0.75);
              if (ghost) {
                // Ghost reflection shows a tall glowing inverted spire under the altar!
                E(BOX, 0, ay + 2.6, 0, 0.7, 4.4, 0.7, 1, 0);
                E(PRISM, 0, ay + 5.2, 0, 1.2, 1.3, 1.2, 6, 0.95 + e.kick * 0.6);
              } else {
                const py = ay + 1.85 + Math.sin(e.lt * 1.3) * 0.28 + e.bass * 0.4 * e.K;
                rot(0, 1, 0, e.lt * 0.55);
                E(PRISM, 0, py, 0, 1.15, 1.45, 1.15, 6, 0.75 + e.kick * 0.9);
                E(ARCH, 0, ay + 2.4, 0, 2.5, 4.2, 0.42, 5, 0);
              }
              // Slender nocturnal arches and luminous suspended lanterns
              for (const b of P.bays) {
                const sp = e.spec ? e.spec[b.band] : e.bass;
                const bayK = 0.76 + 0.34 * clamp(bayRise - b.col * 0.8);
                const h = (ghost ? b.h * 1.18 : b.h) * bayK + sp * 1.05 * e.K;
                // Stepped plinth rising out of the black water
                E(BOX, b.x, WY + 0.25, b.z, 1.45, 0.5, 1.15, 4, 0);
                if (b.side) rot(0, 1, 0, PI / 2);
                E(ARCH, b.x, WY + 0.5 + h * 0.5, b.z, 1.35, h, 0.45, ghost ? 2 : 0, 0);
                // Crown cornice
                E(BOX, b.x, WY + 0.5 + h + 0.1, b.z, 1.5, 0.16, 0.62, 5, 0);
                // Floating glowing lantern orb suspended inside every arch
                const ly = WY + 1.35 + h * 0.42 + Math.sin(e.lt * 0.9 + b.ph) * 0.22;
                const ls = 0.28 + 0.14 * sp * e.K + 0.1 * e.kick;
                E(BALL, b.x, ly, b.z, ls, ls, ls, 6, (ghost ? 0.85 : 0.65) + sp * 0.6 + e.kick * 0.6);
              }
              // Overhead luminous architectural tie-beams spanning the colonnade as bays complete
              const beamSpan = 4.2 + 7.0 * clamp(bayRise / 4.2);
              for (const z of [-3.1, 3.1]) {
                E(BOX, 0, WY + 4.9, z, beamSpan, 0.12, 0.16, 1, 0);
                E(BOX, 0, WY + 5.04, z, Math.max(0.5, beamSpan - 0.2), 0.05, 0.08, 6, 0.28 + e.mid * 0.6 + e.kick * 0.45);
              }
            };
            drawHall(false);
            // Firefly ember motes drifting among the arches on hi-hats
            for (let i = 0; i < P.motes.length; i++) {
              const [mx, my, mz, fr] = P.motes[i];
              const y = my + Math.sin(e.lt * (0.7 + fr) + fr * 9) * 0.4;
              const s = 0.07 + 0.08 * e.hat * fr;
              E(BALL, mx, y, mz, s, s, s, 6, 0.55 + e.hat * 1.1);
            }
            // Inverted ghost-cathedral reflected in the black mirror water
            FAM = 1;
            drawHall(true);
            FAM = 0;
            FAM = 2;
            E(0, 0, WY, 0, 240, 0.04, 240, 7, 0);
            FAM = 0;
          },
          cam(e, P, c) {
            c.tx = 0; c.ty = 0.7; c.tz = 0;
            c.yaw = PI / 4 + Math.sin(e.lt * 0.055) * 0.22; c.elev = 0.22; c.size = 7.4; c.persp = 0.34;
            c.sunAz = -0.4; c.sunEl = 0.38; c.lr = 16; c.fogN = 7; c.fogF = 24; c.water = -2.2;
          },
        },
      };

      Object.keys(CHX).forEach((id) => Object.assign(CH[id], CHX[id]));

      // ---------------------------------------------------------------- journey state
      const SLOT_ORDERS = [[0, 1, 3, 4], [1, 0, 4, 3], [3, 1, 0, 4], [4, 0, 1, 3], [0, 4, 3, 1], [1, 3, 0, 4]];
      function makeChapter(id, seedRand, at) {
        const r = seedRand || createRng(Math.floor(rand() * 4294967295));
        const def = CH[id], dark = def.dark ? 1 : 0, t0 = at == null ? def.t0 : at, st = def.style;
        return {
          id, def, P: def.init(r), lt: t0 / 2, lb: t0, kicks: Math.floor(t0), snares: Math.floor(t0 / 2), snAt: -9,
          rate: 1, bars: 0, age: 0, slots: SLOT_ORDERS[(r() * SLOT_ORDERS.length) | 0],
          mats: new Float32Array(24), C: [0, 0, 0, 1, 0],
          sky: {
            top: [0, 0, 0], hor: [0, 0, 0], low: [0, 0, 0], sun: [0, 0, 0], fog: [0, 0, 0], amb: [0, 0, 0], gnd: [0, 0, 0],
            sx: dark ? (r() - 0.5) * 0.52 : (r() - 0.5) * 1.1,
            sy: dark ? 0.08 + r() * 0.07 : 0.12 + r() * 0.2,
            sr: dark ? 0.082 + r() * 0.022 : 0.06 + r() * 0.07,
            dark, st: [st === 0 ? 1 : 0, st === 1 ? 1 : 0, st === 2 ? 1 : 0, st === 3 ? 1 : 0],
          },
          look: '',
        };
      }
      const J = { a: null, b: null, tr: null, hold: false, recent: [], pairs: new Set(), used: {}, usedHeld: {}, lastM: '', lastHeld: '', spin: 0, log: [] };
      J.a = makeChapter(CHAPTERS[(rand() * CHAPTERS.length) | 0]);

      function pickNext(held) {
        let pool = CHAPTERS.filter((id) => id !== J.a.id && !J.recent.includes(id) && !J.pairs.has(J.a.id + '>' + id));
        if (!pool.length) { J.pairs.clear(); pool = CHAPTERS.filter((id) => id !== J.a.id && !J.recent.includes(id)); }
        // Held drop morphs avoid landing in tunnel/grid worlds whose scale jumps wildly on a fast drop release.
        if (held) {
          const safe = pool.filter((id) => id !== 'spiral' && id !== 'lattice');
          if (safe.length) pool = safe;
        }
        // Encourage a day <-> night rhythm so the dark worlds contrast regularly with the bright ones.
        const darkNow = !!J.a.def.dark;
        const darkPool = pool.filter((id) => !!CH[id].dark);
        const lightPool = pool.filter((id) => !CH[id].dark);
        if (!darkNow && darkPool.length && rand() < 0.42) pool = darkPool;
        else if (darkNow && lightPool.length && rand() < 0.72) pool = lightPool;
        const id = pool[(rand() * pool.length) | 0];
        J.pairs.add(J.a.id + '>' + id);
        J.recent.push(J.a.id);
        if (J.recent.length > 3) J.recent.shift();
        return id;
      }
      // The least used choreography that suits the pair; never the one that just played.
      function pickMorph(pool, aId, bId, held, sec) {
        const isSpiral = aId === 'spiral' || bId === 'spiral';
        const isBusy = isSpiral || aId === 'lattice' || bId === 'lattice';
        const allow = isSpiral ? SPIRAL_MORPH : isBusy ? CALM_BUSY : null;
        let c = pool.filter((k) => k !== J.lastM && (!allow || allow.includes(k)));
        if (!c.length && allow) c = allow.filter((k) => k !== J.lastM);
        if (!c.length) c = pool.filter((k) => k !== J.lastM);
        if (!c.length) c = pool.slice();
        // On a break, feature impossible alignment if it has not been seen as often yet.
        if (sec === 'break' && c.includes('align') && (J.used.align || 0) <= Math.min(...c.map((k) => J.used[k] || 0))) {
          J.used.align = (J.used.align || 0) + 1;
          J.lastM = 'align';
          return 'align';
        }
        const counts = held ? J.usedHeld : J.used;
        let best = Infinity;
        for (const k of c) best = Math.min(best, counts[k] || 0);
        c = c.filter((k) => (counts[k] || 0) === best);
        // For held builds, showcase flatten and lathe first before cycling ribbon/gravity.
        if (held) {
          const pri = c.filter((k) => k === 'flatten' || k === 'lathe');
          if (pri.length) c = pri;
        }
        const fit = c.filter((k) => !SUITS[k] || SUITS[k](aId, bId));
        if (fit.length) c = fit;
        const k = c[(rand() * c.length) | 0];
        counts[k] = (counts[k] || 0) + 1;
        if (!held) J.used[k] = counts[k];
        J.lastM = k;
        return k;
      }
      function newMorph(kind, held, slow) {
        const M = MORPH[kind];
        return {
          kind, M, L: M.L * (slow && M.L < 24 ? 2 : 1), mb: 0, held, rel: -1, relMb: 0, relDur: 0.46, tail: 0.9, relSlow: false,
          pg0: 0, wl0: 0, relSpin: 0, P: 0, Pc: 0, wl: 0, dir: rand() < 0.5 ? 1 : -1, r1: rand(), spin: 0, ten: 0,
          N: [0, 0], nA: -1, nB: -1, fo: [0, 0, 0], fs: 1, steps: [], seed: 0, anchor: -1,
          n: [0, 1, 0], plan: 1, v: [0, 0, 1], p0: [0, 0, 0], dv: [0, 0, -1], tube: 1, yawN: 0, th0: 0, rho: 0, skyRoll: 0, yaw0: 0,
        };
      }
      function startMorph(sec, home, t) {
        const held = sec === 'build';
        const nextId = pickNext(held);
        const kind = pickMorph(held ? HOLDS.filter((k) => k !== J.lastHeld) : home ? POOL.home : POOL[sec] || POOL.calm, J.a.id, nextId, held, sec);
        if (held) J.lastHeld = kind;
        J.b = makeChapter(nextId);
        J.b.rate = 0;
        const tr = J.tr = newMorph(kind, held, sec === 'break' || home);
        if ((J.a.id === 'lattice' || nextId === 'lattice' || J.a.id === 'spiral' || nextId === 'spiral') && tr.L < 16) tr.L = 16;
        const pace = ctx.settings.pace || 1;
        if (pace >= 1.5 && tr.L > 8) tr.L /= 2;
        else if (pace <= 0.7 && tr.L < 32) tr.L *= 2;
        J.log.push({ t, kind, a: J.a.id, b: nextId, held, beats: tr.L, end: -1 });
      }

      // ---------------------------------------------------------------- audio envelopes
      const e = { lt: 0, lb: 0, kicks: 0, snares: 0, snPh: 1, bp: 0, K: 1, bass: 0, mid: 0, high: 0, kick: 0, hat: 0, drop: 0, brk: 0, bld: 0, spec: null };
      let kickE = 0, hatE = 0, wDrop = 0, wBreak = 0, wBuild = 0, warp = 0, secName = '', secAge = 0, rippleAge = 9, rippleAmp = 0;
      let MB = 0, TRAV = 0, NOW = 0, lvlS = 0.8, bassS = 0, midS = 0, nKick = 0, nSnare = 0, nHat = 0, lastSnare = -9;
      const specS = new Float32Array(128);
      // Recent onsets, for the per-piece impulse responses: [time, strength, count].
      const EV = { k: [], s: [], h: [] };
      const onset = (list, t, a, n, max) => { list.push([t, a, n]); if (list.length > max) list.shift(); };
      // Springs: the kick pulse pieces follow, the camera dolly and the drop hit. Each follows a target, so
      // position and velocity stay continuous.
      const kickS = { x: 0, v: 0 }, dolly = { x: 0, v: 0 }, hitS = { x: 0, v: 0 };
      let dollyT = 0, hitT = 0;
      function spring(s, target, w, z, dt) {
        let n = Math.max(1, Math.ceil(dt * 240));
        const h = dt / n;
        while (n--) { s.v += (w * w * (target - s.x) - 2 * z * w * s.v) * h; s.x += s.v * h; }
      }
      function env(c, t) {
        e.lt = c.lt; e.lb = c.lb; e.kicks = c.kicks; e.snares = c.snares; e.snPh = clamp((t - c.snAt) * 2);
      }
      function emitChapter(c, sink, t) {
        env(c, t);
        SINK = sink; FAM = 0; ESC = 1;
        for (const S of sink) S.n = 0;
        c.def.build(e, c.P);
        c.C[0] = CX; c.C[1] = CY; c.C[2] = CZ; c.C[3] = CR; c.C[4] = GY;
      }

      // ---------------------------------------------------------------- camera
      // One camera for the whole journey: target, yaw, elevation, size, the ortho <-> perspective blend, plus
      // the light, fog and water that travel with it. A chapter proposes a camera; a morph blends two of them;
      // the travel layer and the springs ride on top. Every term is continuous in value and in velocity.
      const camA = {}, camB = {}, cam = {};
      const VP = new Float32Array(16), LVP = new Float32Array(16), Vm = new Float32Array(16), Pm = new Float32Array(16);
      const fwd = new Float32Array(3), tgt = new Float32Array(3), sunV = new Float32Array(3);
      function camOf(c, out) {
        out.roll = 0; out.water = null; out.twist = 0;
        c.def.cam(e, c.P, out);
        out.roll = 0;
        out.free = c.def.free; out.ill = c.def.ill || 0; out.unit = 1;
        out.sunW = out.sunAz + out.yaw;
        out.wat = out.water != null ? 1 : 0;
        out.wy = out.water != null ? out.water : 0;
        out.hf = (out.water != null ? out.water : c.C[4]) - 1.5;
        out.cx = c.C[0]; out.cy = c.C[1]; out.cz = c.C[2]; out.cr = c.C[3]; out.gy = c.C[4];
      }
      // Put chapter B's camera into the world: B may stand somewhere else, at another scale.
      function frameCam(c, tr) {
        const s = tr.fs, o = tr.fo;
        c.tx = o[0] + s * c.tx; c.ty = o[1] + s * c.ty; c.tz = o[2] + s * c.tz;
        c.cx = o[0] + s * c.cx; c.cy = o[1] + s * c.cy; c.cz = o[2] + s * c.cz; c.gy = o[1] + s * c.gy;
        c.wy = o[1] + s * c.wy; c.hf = o[1] + s * c.hf;
        c.size *= s; c.lr *= s; c.fogN *= s; c.fogF *= s; c.cr *= s; c.unit = s;
      }
      const CAM_LIN = ['tx', 'ty', 'tz', 'elev', 'persp', 'twist', 'sunEl', 'hf', 'free', 'ill', 'cx', 'cy', 'cz', 'gy'];
      const CAM_GEO = ['size', 'lr', 'fogN', 'fogF', 'unit', 'cr'];
      function mixCam(a, b, w, out) {
        for (const k of CAM_LIN) out[k] = lerp(a[k], b[k], w);
        for (const k of CAM_GEO) out[k] = glerp(a[k], b[k], w);
        out.yaw = mixA(a.yaw, b.yaw, w);
        out.sunW = mixA(a.sunW, b.sunW, w);
        out.roll = 0;
        // Water drains into the fog below, or rises out of it.
        if (a.wat && b.wat) { out.wy = lerp(a.wy, b.wy, w); out.wat = 1; }
        else if (a.wat) { out.wy = a.wy - 9 * a.unit * w * w; out.wat = 1 - w; }
        else if (b.wat) { out.wy = b.wy - 9 * b.unit * (1 - w) * (1 - w); out.wat = w; }
        else { out.wy = 0; out.wat = 0; }
      }
      // The travel layer: a four-bar orbit (yaw and elevation in quadrature, so it never stops), an eight-bar
      // dolly breath, and a pan where a chapter needs its one impossible angle.
      function travel(c, K) {
        const th = TRAV, amp = lvlS * (0.68 + 0.65 * wDrop) * (1 - 0.62 * wBreak) * Math.min(1.2, K), fr = c.free;
        c.yawPre = c.yaw;
        // Slow architectural light sweep across the world, most noticeable in grand calm arcs.
        c.sunW += Math.sin(th * 0.5) * 0.28;
        // An impossible figure only exists from one angle: rest dead-on that angle across 50% of every
        // 4-bar phrase centered on the downbeat, and swing smoothly away only mid-phrase (C2-continuous).
        const illP = ((MB % 16) + 16) % 16 / 16;
        const illS = Math.sin(PI * clamp((illP - 0.32) / 0.52));
        const illW = illS * illS * illS * (Math.floor(MB / 16) % 2 ? -1 : 1);
        const sn = Math.sin(2 * th), cs = Math.cos(2 * th), ill = c.ill;
        c.yaw += fr * 0.58 * amp * lerp(sn, illW * 0.85, ill);
        c.elev = clamp(c.elev + fr * 0.16 * amp * lerp(cs, illW * 0.45, ill), 0.015, 1.52);
        const pan = (1 - fr + ill) * 0.065 * amp * c.size;
        c.tx += Math.cos(c.yaw) * pan * cs;
        c.tz -= Math.sin(c.yaw) * pan * cs;
        c.ty += pan * 0.5 * Math.sin(th) - hitS.x * c.size * 0.035;
        // a break is wide and slow; every kick pushes in, clearly harder on a drop
        c.size *= (1 + 0.09 * amp * Math.sin(th + 1)) * (1 + 0.12 * wBreak) * (1 - (0.018 + 0.034 * wDrop) * (1 - 0.8 * wBreak) * dolly.x * Math.min(1.3, K));
        // where the lens is, so that nothing passes through it (see `clearLens`)
        const fov = lerp(0.012, 1.0, clamp(c.persp)), D = (c.size * Math.max(1, 1.6 / (rw / rh))) / Math.tan(fov / 2);
        const el = clamp(c.elev, -1.5, 1.52), dx = Math.cos(el) * Math.sin(c.yaw), dy = Math.sin(el), dz = Math.cos(el) * Math.cos(c.yaw);
        EYE[0] = c.tx + dx * D; EYE[1] = c.ty + dy * D; EYE[2] = c.tz + dz * D; EYE[3] = -dx; EYE[4] = -dy; EYE[5] = -dz; EYE[6] = D;
        EYE[7] = c.persp > 0.25 ? 1 : 0;
      }
      const EYE = new Float32Array(8), E3 = [0, 0, 0];
      // Pieces part around the lens: one that would come too close is slid sideways, off the view axis, by
      // exactly the shortfall, so the camera can fly through a structure without anything filling the frame.
      // eye (in a box's frame) to the nearest point of a box centred at (cx, cy, 0): the gap in V1, its length returned
      function boxGap(cx, cy, hx, hy, hz) {
        V1[0] = E3[0] - cx - clamp(E3[0] - cx, -hx, hx); V1[1] = E3[1] - cy - clamp(E3[1] - cy, -hy, hy); V1[2] = E3[2] - clamp(E3[2], -hz, hz);
        return Math.hypot(V1[0], V1[1], V1[2]);
      }
      function clearLens() {
        if (!EYE[7]) return;
        const D = EYE[6], q = o.q, hx = o.sx / 2, hy = o.sy / 2, hz = o.sz / 2;
        E3[0] = EYE[0] - o.x; E3[1] = EYE[1] - o.y; E3[2] = EYE[2] - o.z;
        Q3[0] = -q[0]; Q3[1] = -q[1]; Q3[2] = -q[2]; Q3[3] = q[3];
        qVec(Q3, E3);
        const big = Math.max(o.sx, o.sy, o.sz);
        // a wide face needs more room than a thin beam; the ground only has to stay under the lens
        let dist, clear = 0.16 * D + (big > 1.3 * WR ? 0 : 1.2 * Math.min(o.sx + o.sy + o.sz - big - Math.min(o.sx, o.sy, o.sz), D * 0.5));
        dist = boxGap(0, 0, hx, hy, hz);
        const wA = (o.sa === ARCH ? 1 - o.sf : 0) + (o.sb === ARCH ? o.sf : 0);
        if (wA > 0) {
          // An arch is a gateway: a lens inside its opening passes straight through, and only its legs and
          // lintel count. A piece turning into (or out of) an arch is that much of a gateway.
          const gx = V1[0], gy = V1[1], gz = V1[2], gd = dist;
          let bx = 0, by = 0, bz = 0, bd = 1e9;
          for (let i = 0; i < 3; i++) {
            const d = i < 2 ? boxGap((i ? 0.75 : -0.75) * hx, 0, 0.25 * hx, hy, hz) : boxGap(0, 0.75 * hy, 0.5 * hx, 0.25 * hy, hz);
            if (d < bd) { bd = d; bx = V1[0]; by = V1[1]; bz = V1[2]; }
          }
          V1[0] = lerp(gx, bx, wA); V1[1] = lerp(gy, by, wA); V1[2] = lerp(gz, bz, wA);
          dist = lerp(gd, bd, wA);
          clear *= 1 - wA * clamp(Math.min(0.5 * hx - Math.abs(E3[0]), 0.4 * hy - E3[1]) / (0.3 * hx));
        }
        if (dist >= clear) return;
        qVec(q, V1);                                   // box -> eye, in the world
        const fx = EYE[3], fy = EYE[4], fz = EYE[5], al = V1[0] * fx + V1[1] * fy + V1[2] * fz;
        // sideways; a piece coming straight at the lens goes over it
        const lx = fx * al - V1[0], ly = fy * al - V1[1] + 0.06 * clear, lz = fz * al - V1[2];
        const m = (clear - dist) / (Math.hypot(lx, ly, lz) || 1);
        o.x += lx * m; o.y += ly * m; o.z += lz * m;
      }
      function matrices(c, vrw, vrh) {
        const asp = (vrw || rw) / Math.max(1, vrh || rh), un = c.unit;
        const size = c.size * Math.max(1, 1.6 / asp);
        const fov = lerp(0.012, 1.0, clamp(c.persp));
        const D = size / Math.tan(fov / 2);
        const el = clamp(c.elev, -1.5, 1.52);
        const dx = Math.cos(el) * Math.sin(c.yaw), dy = Math.sin(el), dz = Math.cos(el) * Math.cos(c.yaw);
        const ex = c.tx + dx * D, ey = c.ty + dy * D, ez = c.tz + dz * D;
        fwd[0] = -dx; fwd[1] = -dy; fwd[2] = -dz;
        tgt[0] = c.tx; tgt[1] = c.ty; tgt[2] = c.tz;
        lookAt(Vm, ex, ey, ez, c.tx, c.ty, c.tz, -dy * Math.sin(c.yaw), Math.cos(el), -dy * Math.cos(c.yaw));
        const reach = 40 * un + size * 4;
        perspective(Pm, fov, asp, Math.max(0.05 * un, D - reach), D + reach);
        mul(VP, Pm, Vm);
        // The sun stands still in the world while the camera travels.
        sunV[0] = Math.cos(c.sunEl) * Math.sin(c.sunW); sunV[1] = Math.sin(c.sunEl); sunV[2] = Math.cos(c.sunEl) * Math.cos(c.sunW);
        lookAt(Vm, c.tx + sunV[0] * 60 * un, c.ty + sunV[1] * 60 * un, c.tz + sunV[2] * 60 * un, c.tx, c.ty, c.tz, 0, 1, 0.001);
        ortho(Pm, c.lr, c.lr, un, 140 * un);
        mul(LVP, Pm, Vm);
      }

      // ---------------------------------------------------------------- the morph engine
      // Small quaternion kit (x, y, z, w).
      const Q1 = new Float32Array(4), Q2 = new Float32Array(4), Q3 = new Float32Array(4), V1 = [0, 0, 0], a3 = [0, 0, 0], b3 = [0, 0, 0];
      function qAxis(o, ax, ay, az, a) { const s = Math.sin(a / 2); o[0] = ax * s; o[1] = ay * s; o[2] = az * s; o[3] = Math.cos(a / 2); return o; }
      function qMul(o, a, b) {
        const ax = a[0], ay = a[1], az = a[2], aw = a[3], bx = b[0], by = b[1], bz = b[2], bw = b[3];
        o[0] = aw * bx + ax * bw + ay * bz - az * by; o[1] = aw * by - ax * bz + ay * bw + az * bx;
        o[2] = aw * bz + ax * by - ay * bx + az * bw; o[3] = aw * bw - ax * bx - ay * by - az * bz;
        return o;
      }
      function qVec(q, v) {
        const x = v[0], y = v[1], z = v[2], qx = q[0], qy = q[1], qz = q[2], qw = q[3];
        const cx = qy * z - qz * y + qw * x, cy = qz * x - qx * z + qw * y, cz = qx * y - qy * x + qw * z;
        v[0] = x + 2 * (qy * cz - qz * cy); v[1] = y + 2 * (qz * cx - qx * cz); v[2] = z + 2 * (qx * cy - qy * cx);
      }
      function qSlerp(o, a, b, t) {
        let bx = b[0], by = b[1], bz = b[2], bw = b[3], c = a[0] * bx + a[1] * by + a[2] * bz + a[3] * bw;
        if (c < 0) { c = -c; bx = -bx; by = -by; bz = -bz; bw = -bw; }
        let k0 = 1 - t, k1 = t;
        if (c < 0.9995) { const th = Math.acos(c), s = Math.sin(th); k0 = Math.sin((1 - t) * th) / s; k1 = Math.sin(t * th) / s; }
        const x = a[0] * k0 + bx * k1, y = a[1] * k0 + by * k1, z = a[2] * k0 + bz * k1, w = a[3] * k0 + bw * k1, l = Math.hypot(x, y, z, w) || 1;
        o[0] = x / l; o[1] = y / l; o[2] = z / l; o[3] = w / l;
      }
      // Turn a point and its rotation about an axis through a pivot.
      function turnAbout(p, q, ax, ay, az, ang, px, py, pz) {
        qAxis(Q3, ax, ay, az, ang);
        V1[0] = p[0] - px; V1[1] = p[1] - py; V1[2] = p[2] - pz;
        qVec(Q3, V1);
        p[0] = px + V1[0]; p[1] = py + V1[1]; p[2] = pz + V1[2];
        qMul(q, Q3, q);
      }
      // Lay a piece flat outward from the centre axis, as a wall of a net hinges down about its base.
      function hinge(p, q, cx, cz, gy, ang, fx, fz) {
        if (ang < 1e-4) return;
        let rx = p[0] - cx, rz = p[2] - cz;
        const r = Math.hypot(rx, rz);
        if (r < 1e-3) { rx = fx; rz = fz; } else { rx /= r; rz /= r; }
        turnAbout(p, q, rz, 0, -rx, ang, p[0], gy, p[2]);
      }

      const pa = { x: 0, y: 0, z: 0, sx: 1, sy: 1, sz: 1, sh: 0, mat: 0, em: 0, vis: 1, tint: 0, bias: 0 }, pb = Object.assign({}, pa);
      const o = { x: 0, y: 0, z: 0, sx: 1, sy: 1, sz: 1, q: new Float32Array(4), sa: 0, sb: 0, sf: 0, ma: 0, mb: 0, mf: 0, em: 0, vis: 1, tint: 0, bias: 0, flat: 0 };
      function load(S, i, p, q) {
        const d = S.d, k = i * STR;
        p.x = d[k]; p.y = d[k + 1]; p.z = d[k + 2]; p.sx = d[k + 3]; p.sy = d[k + 4]; p.sz = d[k + 5];
        q[0] = d[k + 6]; q[1] = d[k + 7]; q[2] = d[k + 8]; q[3] = d[k + 9];
        p.sh = d[k + 10]; p.mat = d[k + 11]; p.em = d[k + 12]; p.vis = d[k + 13]; p.tint = d[k + 14]; p.bias = d[k + 15];
      }
      function push(f) {
        const L = f < 2 && (o.sa !== 0 || o.sb !== 0) ? LU[f] : LB[f];
        if (L.n >= L.cap || o.vis < 0.01) return;
        const d = L.data, k = L.n++ * IST;
        d[k] = o.x; d[k + 1] = o.y; d[k + 2] = o.z; d[k + 3] = o.ma;
        d[k + 4] = o.sx; d[k + 5] = o.sy; d[k + 6] = o.sz; d[k + 7] = o.em;
        d[k + 8] = o.q[0]; d[k + 9] = o.q[1]; d[k + 10] = o.q[2]; d[k + 11] = o.q[3];
        d[k + 12] = Math.min(1, o.vis); d[k + 13] = o.tint; d[k + 14] = o.flat; d[k + 15] = o.bias;
        d[k + 16] = o.mb; d[k + 17] = o.mf; d[k + 18] = o.sa + 8 * o.sb; d[k + 19] = o.sf;
      }

      // The play layer: what the drums do to every piece, whichever chapter or morph it belongs to. Each
      // onset is answered with a spring's impulse response, so pieces have weight: a kick is a wave that runs
      // outward from the centre (columns jump together, squash and settle; big pieces move most), a snare
      // snaps a few pieces a quarter turn or slides them out and back, a hat flicks the small ones and lights.
      let WCX = 0, WCZ = 0, WGY = 0, WR = 1, PLAYK = 1;
      function play(idx, flying) {
        const R = WR, big = Math.max(o.sx, o.sy, o.sz) / R;
        if (big > 1.3) return;
        const vol = Math.cbrt(o.sx * o.sy * o.sz) / R, mass = clamp(vol * 6), K = PLAYK;
        const dn = Math.hypot(o.x - WCX, o.z - WCZ) / R;
        if (wBreak > 0.01) {
          // a break: weightless, the pieces drift a little apart
          const w = wBreak * (1 - mass * 0.5);
          o.x += (o.x - WCX) * 0.07 * w; o.z += (o.z - WCZ) * 0.07 * w;
          o.y += R * 0.03 * w * (1 + Math.sin(NOW * 0.7 + idx * 1.7));
        }
        let jump = 0;
        for (const ev of EV.k) {
          const tau = NOW - ev[0] - Math.min(1.6, dn) * 0.06;
          if (tau > 0 && tau < 0.8) jump += ev[1] * Math.exp(-tau * 7) * Math.sin(tau * 19);
        }
        if (jump) {
          const amp = (K * (0.3 + 0.7 * mass) * (1 - 0.55 * clamp((big - 0.4) / 0.5))) / (1 + dn * 0.5);     // the very largest pieces only nod
          if (jump > 0) o.y += jump * amp * 0.075 * R;
          const st = clamp(jump * amp * 0.22, -0.2, 0.2);
          o.sy *= 1 + st; o.sx *= 1 - st * 0.4; o.sz *= 1 - st * 0.4;
        }
        if (!flying && mass > 0.12) {
          for (const ev of EV.s) {
            const tau = NOW - ev[0];
            if (tau <= 0 || tau > 0.42) continue;
            const hh = hash(idx * 0.731 + ev[2] * 3.17);
            if (hh > 0.17 * Math.min(1.4, K)) continue;
            if (hh < 0.11 * Math.min(1.4, K)) {
              // a quarter turn (a half turn where the footprint is not square): it lands looking the same
              const sq = Math.abs(o.sx - o.sz) < 0.06 * Math.max(o.sx, o.sz) && o.sa === 0 && o.sb === 0;
              qAxis(Q3, 0, 1, 0, (sq ? PI / 2 : PI) * snap(tau / 0.4) * (hh < 0.055 ? 1 : -1));
              qMul(o.q, o.q, Q3);
            } else {
              // a storey slides out along its own axis and springs back
              V1[0] = 1; V1[1] = 0; V1[2] = 0; qVec(o.q, V1);
              const k = 0.42 * o.sx * ev[1] * Math.exp(-tau * 8) * Math.sin(tau * 15);
              o.x += V1[0] * k; o.y += V1[1] * k; o.z += V1[2] * k;
            }
          }
        }
        if (mass < 0.3 || o.em > 0.3) {
          for (const ev of EV.h) {
            const tau = NOW - ev[0];
            if (tau <= 0 || tau > 0.22 || hash(idx * 1.37 + ev[2] * 5.3) > 0.45) continue;
            const k = 1 + 0.32 * K * ev[1] * Math.exp(-tau * 16) * Math.sin(tau * 38);
            o.sx *= k; o.sy *= k; o.sz *= k;
            if (o.em > 0.05) o.em += 0.25 * Math.exp(-tau * 12);
          }
        }
      }
      function resolvePlain(flatAmt) {
        WCX = cam.cx; WCZ = cam.cz; WGY = cam.gy; WR = cam.cr;
        const fl = flatAmt || 0;
        for (let f = 0; f < 3; f++) {
          const S = SA[f];
          for (let i = 0; i < S.n; i++) {
            load(S, i, pa, o.q);
            o.x = pa.x; o.y = pa.y; o.z = pa.z; o.sx = pa.sx; o.sy = pa.sy; o.sz = pa.sz;
            o.sa = o.sb = pa.sh; o.sf = 0; o.ma = o.mb = pa.mat; o.mf = 0; o.em = pa.em; o.vis = pa.vis; o.tint = pa.tint; o.bias = pa.bias; o.flat = fl;
            if (f === 2) o.y = cam.wy; else { play(i + f * 4000, false); if (!f) clearLens(); }
            push(f);
          }
        }
      }

      // Pairing: once per morph. Pieces are grouped into six size/role classes (giant ground, large structure,
      // medium structure, small detail, large lights, small lights) and matched by greedy nearest neighbour in
      // camera-aligned 3D space plus log-size similarity, so pieces keep similar sizes and travel short paths.
      // Surplus pieces split out of, or fuse into, their nearest similarly sized sibling.
      const MAXP = 4600;
      const PIA = new Int32Array(MAXP), PJB = new Int32Array(MAXP), PQ = new Uint8Array(MAXP);
      const PD = new Float32Array(MAXP), PH = new Float32Array(MAXP), PDN = new Float32Array(MAXP), dk = new Float32Array(MAXP);
      const clsA = new Uint8Array(3000), clsB = new Uint8Array(3000);
      const nxA = new Float32Array(3000), nyA = new Float32Array(3000), nzA = new Float32Array(3000), lszA = new Float32Array(3000);
      const nxB = new Float32Array(3000), nyB = new Float32Array(3000), nzB = new Float32Array(3000), lszB = new Float32Array(3000);
      const usedFlag = new Uint8Array(3000), useCnt = new Uint16Array(3000);
      const ordA = [], ordB = [], dord = [];
      const CLS_NEAR = [[1, 2, 4, 3, 5], [2, 4, 0, 3, 5], [1, 3, 4, 5, 0], [2, 5, 1, 4, 0], [1, 2, 5, 3, 0], [3, 4, 2, 1, 0]];
      function classify(S, C, cls, nx, ny, nz, lsz, yaw) {
        const d = S.d, cx = C[0], cz = C[2], cr = C[3], gy = C[4];
        const cy = Math.cos(-yaw), sy = Math.sin(-yaw);
        for (let i = 0; i < S.n; i++) {
          const k = i * STR, sx = d[k + 3], sy0 = d[k + 4], sz = d[k + 5];
          const maxD = Math.max(sx, sy0, sz) / cr, vol = Math.cbrt(sx * sy0 * sz) / cr;
          const dx = (d[k] - cx) / cr, dz = (d[k + 2] - cz) / cr;
          nx[i] = cy * dx - sy * dz; ny[i] = (d[k + 1] - gy) / cr; nz[i] = sy * dx + cy * dz;
          lsz[i] = Math.log(Math.max(1e-3, vol));
          const lit = d[k + 12] > 0.25 || d[k + 11] === 6;
          cls[i] = maxD > 1.3 ? 0 : lit ? (vol > 0.09 ? 4 : 5) : vol > 0.22 ? 1 : vol > 0.1 ? 2 : 3;
        }
      }
      function pairSets(tr, f, base) {
        const A = SA[f], B = SB[f], nA = A.n, nB = B.n;
        if (!nA || !nB) return 0;
        classify(A, J.a.C, clsA, nxA, nyA, nzA, lszA, camA.yaw);
        classify(B, J.b.C, clsB, nxB, nyB, nzB, lszB, tr.yawB);
        const cA = [0, 0, 0, 0, 0, 0], cB = [0, 0, 0, 0, 0, 0];
        for (let i = 0; i < nA; i++) cA[clsA[i]]++;
        for (let i = 0; i < nB; i++) cB[clsB[i]]++;
        // Any class present on only one side merges into the closest-sized populated class on the other.
        for (let c = 0; c < 6; c++) {
          if (cA[c] && !cB[c]) {
            const dst = CLS_NEAR[c].find((u) => cB[u] > 0);
            if (dst != null) { for (let i = 0; i < nA; i++) if (clsA[i] === c) clsA[i] = dst; cA[dst] += cA[c]; cA[c] = 0; }
          } else if (cB[c] && !cA[c]) {
            const dst = CLS_NEAR[c].find((u) => cA[u] > 0);
            if (dst != null) { for (let i = 0; i < nB; i++) if (clsB[i] === c) clsB[i] = dst; cB[dst] += cB[c]; cB[c] = 0; }
          }
        }
        const dA = A.d, dB = B.d;
        let k = base;
        for (let c = 0; c < 6; c++) {
          ordA.length = 0; ordB.length = 0;
          for (let i = 0; i < nA; i++) if (clsA[i] === c) ordA.push(i);
          for (let i = 0; i < nB; i++) if (clsB[i] === c) ordB.push(i);
          if (!ordA.length || !ordB.length) continue;
          const smallA = ordA.length <= ordB.length;
          const S1 = smallA ? ordA : ordB, S2 = smallA ? ordB : ordA;
          const x1 = smallA ? nxA : nxB, y1 = smallA ? nyA : nyB, z1 = smallA ? nzA : nzB, l1 = smallA ? lszA : lszB, dd1 = smallA ? dA : dB;
          const x2 = smallA ? nxB : nxA, y2 = smallA ? nyB : nyA, z2 = smallA ? nzB : nzA, l2 = smallA ? lszB : lszA, dd2 = smallA ? dB : dA;
          const m1 = S1.length, m2 = S2.length;
          // Largest pieces pick first so they get their closest-sized neighbour.
          S1.sort((p, q) => l1[q] - l1[p] || p - q);
          usedFlag.fill(0, 0, m2);
          useCnt.fill(0, 0, m1);
          for (let p = 0; p < m1 && k < MAXP; p++) {
            const i1 = S1[p], px = x1[i1], py = y1[i1], pz = z1[i1], pl = l1[i1], psh = dd1[i1 * STR + 10];
            let bestQ = -1, bestC = 1e9;
            for (let q = 0; q < m2; q++) {
              if (usedFlag[q]) continue;
              const i2 = S2[q], dx = px - x2[i2], dy = py - y2[i2], dz = pz - z2[i2], dl = pl - l2[i2];
              const cost = dx * dx + dy * dy + dz * dz + 2.2 * dl * dl + (psh === dd2[i2 * STR + 10] ? 0 : 0.08);
              if (cost < bestC) { bestC = cost; bestQ = q; }
            }
            if (bestQ < 0) continue;
            usedFlag[bestQ] = 1; useCnt[p] = 1;
            const i2 = S2[bestQ];
            PIA[k] = smallA ? i1 : i2; PJB[k] = smallA ? i2 : i1; PQ[k] = c; k++;
          }
          for (let q = 0; q < m2 && k < MAXP; q++) {
            if (usedFlag[q]) continue;
            const i2 = S2[q], qx = x2[i2], qy = y2[i2], qz = z2[i2], ql = l2[i2], qsh = dd2[i2 * STR + 10];
            let bestP = 0, bestC = 1e9;
            for (let p = 0; p < m1; p++) {
              const i1 = S1[p], dx = qx - x1[i1], dy = qy - y1[i1], dz = qz - z1[i1], dl = ql - l1[i1];
              const cost = dx * dx + dy * dy + dz * dz + 2.2 * dl * dl + (qsh === dd1[i1 * STR + 10] ? 0 : 0.08) + 0.14 * useCnt[p];
              if (cost < bestC) { bestC = cost; bestP = p; }
            }
            useCnt[bestP]++;
            const i1 = S1[bestP];
            PIA[k] = smallA ? i1 : i2; PJB[k] = smallA ? i2 : i1; PQ[k] = c; k++;
          }
        }
        return k - base;
      }
      // Choose what a morph needs from the two worlds, pair them, and order the departures.
      function prepare(tr) {
        const A = SA[0], B = SB[0], ca = J.a.C, cb = J.b.C, kind = tr.kind;
        tr.nA = A.n; tr.nB = B.n; tr.yawB = camB.yaw; tr.yaw0 = camA.yaw;
        tr.N[0] = pairSets(tr, 0, 0);
        tr.N[1] = pairSets(tr, 1, tr.N[0]);
        const n = tr.N[0] + tr.N[1], sy = Math.sin(camA.yaw), cy = Math.cos(camA.yaw);
        tr.fo[0] = tr.fo[1] = tr.fo[2] = 0; tr.fs = 1;
        if (kind === 'flatten') {
          tr.plan = J.a.def.view || J.b.def.view ? 0 : 1;
          tr.n[0] = tr.plan ? 0 : sy; tr.n[1] = tr.plan ? 1 : 0; tr.n[2] = tr.plan ? 0 : cy;
        } else if (kind === 'align') {
          const ya = mixA(camA.yaw, camB.yaw, 0.5) + 0.55 * tr.dir;
          tr.yawN = ya;
          tr.v[0] = Math.cos(ISO) * Math.sin(ya); tr.v[1] = Math.sin(ISO); tr.v[2] = Math.cos(ISO) * Math.cos(ya);
        } else if (kind === 'flythrough') {
          // The next world stands ahead, beyond this one; the camera flies there through the structure.
          const dist = (ca[3] + cb[3]) * 1.5 + 4;
          tr.dv[0] = -sy; tr.dv[1] = 0; tr.dv[2] = -cy;
          tr.p0[0] = camA.tx; tr.p0[1] = camA.ty; tr.p0[2] = camA.tz;
          tr.fo[0] = camA.tx - sy * dist - cb[0]; tr.fo[2] = camA.tz - cy * dist - cb[2];
          tr.tube = Math.min(camA.size, camB.size) * 0.55;
        } else if (kind === 'dive' || kind === 'growth') {
          // dive: a small lit piece becomes the ground of the next world. growth: the next world sprouts from the top.
          let best = -1e9;
          tr.seed = 0; tr.anchor = -1;
          for (let i = 0; i < A.n; i++) {
            const k = i * STR, d = A.d, big = Math.max(d[k + 3], d[k + 4], d[k + 5]) / ca[3];
            if (big > 0.6) continue;
            const r = Math.hypot(d[k] - ca[0], d[k + 2] - ca[2]) / ca[3];
            const sc = kind === 'dive'
              ? (d[k + 12] > 0.25 || d[k + 11] === 6 ? 2 : 0) - Math.abs(big - 0.12) * 4 - Math.abs(r - 0.35)
              : (d[k + 1] - ca[4]) / ca[3] - r * 2 + big;
            if (sc > best) { best = sc; tr.seed = i; }
          }
          if (kind === 'dive') {
            let gb = 0;
            for (let i = 0; i < B.n; i++) {
              const k = i * STR, d = B.d, big = Math.max(d[k + 3], d[k + 4], d[k + 5]);
              if (big / cb[3] > 1.3 && big > gb) { gb = big; tr.anchor = i; }
            }
            // The seed becomes that ground.
            if (tr.anchor >= 0) {
              let k1 = -1, k2 = -1;
              for (let k = 0; k < tr.N[0]; k++) { if (k1 < 0 && PIA[k] === tr.seed) k1 = k; if (k2 < 0 && PJB[k] === tr.anchor) k2 = k; }
              if (k1 >= 0 && k2 >= 0) { const s = PJB[k1]; PJB[k1] = PJB[k2]; PJB[k2] = s; const c = PQ[k1]; PQ[k1] = PQ[k2]; PQ[k2] = c; }
            }
          }
        } else if (kind === 'gravity') tr.rho = tr.dir * PI / 2;
        else if (kind === 'lathe') tr.th0 = -camA.yaw;
        frameOf(tr);
        // The order pieces leave in, as a rank from 0 to 1.
        const fs = tr.fs, fo = tr.fo, bcx = fo[0] + fs * cb[0], bcz = fo[2] + fs * cb[2], bgy = fo[1] + fs * cb[4];
        const fx = ca[0] + sy * ca[3] * 0.8, fz = ca[2] + cy * ca[3] * 0.8;
        let sx0 = 0, sy0 = 0, sz0 = 0;
        if (kind === 'dive') { const k = tr.seed * STR; sx0 = A.d[k]; sy0 = A.d[k + 1]; sz0 = A.d[k + 2]; }
        for (let k = 0; k < n; k++) {
          const f = k < tr.N[0] ? 0 : 1, da = SA[f].d, db = SB[f].d, i = PIA[k] * STR, j = PJB[k] * STR;
          const ax = da[i], ay = da[i + 1], az = da[i + 2];
          const bx = fo[0] + fs * db[j], by = fo[1] + fs * db[j + 1], bz = fo[2] + fs * db[j + 2];
          PH[k] = hash(k * 1.37 + tr.r1 * 9.1);
          PDN[k] = Math.hypot(ax - ca[0], az - ca[2]) / ca[3];
          let v = k + 40 * PH[k];
          if (kind === 'ripple') v = Math.hypot(ax - fx, az - fz);
          else if (kind === 'fold' || kind === 'flatten') v = PDN[k] + 0.25 * PH[k];
          else if (kind === 'flythrough') v = (ax - camA.tx) * tr.dv[0] + (az - camA.tz) * tr.dv[2] - Math.hypot(ax - camA.tx, az - camA.tz) * 0.3;
          else if (kind === 'dive') v = Math.hypot(ax - sx0, ay - sy0, az - sz0);
          else if (kind === 'gravity') v = -ay + ca[3] * 0.5 * PH[k];
          else if (kind === 'quarter') v = (((Math.atan2(ax - ca[0], az - ca[2]) - camA.yaw) * tr.dir) % TAU + TAU) % TAU;
          else if (kind === 'growth') v = (by - bgy) / Math.max(1, fs * cb[3]) - PDN[k] * 0.35;
          else if (kind === 'ribbon') v = (((Math.atan2(ax - ca[0], az - ca[2]) - camA.yaw) % TAU) + TAU) % TAU + (ay - ca[4]) / ca[3];
          else if (kind === 'lathe') v = ((Math.atan2(bz - bcz, bx - bcx) - tr.th0) * tr.dir % TAU + TAU) % TAU;
          dk[k] = v;
        }
        dord.length = 0;
        for (let k = 0; k < n; k++) dord.push(k);
        dord.sort((p, q) => dk[p] - dk[q] || p - q);
        for (let r = 0; r < n; r++) PD[dord[r]] = r / n;
      }
      // Where chapter B stands in the world this frame.
      function frameOf(tr) {
        const A = SA[0], cb = J.b.C, k = Math.min(tr.seed, Math.max(0, A.n - 1)) * STR, d = A.d;
        if (tr.kind === 'dive') {
          const big = Math.max(d[k + 3], d[k + 4], d[k + 5]);
          if (tr.anchor >= 0 && tr.anchor < SB[0].n) {
            const j = tr.anchor * STR, db = SB[0].d;
            tr.fs = big / Math.max(db[j + 3], db[j + 4], db[j + 5]);
            tr.fo[0] = d[k] - tr.fs * db[j]; tr.fo[1] = d[k + 1] - tr.fs * db[j + 1]; tr.fo[2] = d[k + 2] - tr.fs * db[j + 2];
          } else {
            tr.fs = big / (2.2 * cb[3]);
            tr.fo[0] = d[k] - tr.fs * cb[0]; tr.fo[1] = d[k + 1] - tr.fs * cb[1]; tr.fo[2] = d[k + 2] - tr.fs * cb[2];
          }
        } else if (tr.kind === 'growth') {
          const w = 1 - ease5(tr.P);
          tr.fs = lerp(1, 0.3, w);
          tr.fo[0] = (d[k] - tr.fs * cb[0]) * w; tr.fo[1] = (d[k + 1] + d[k + 4] * 0.5 - tr.fs * cb[4]) * w; tr.fo[2] = (d[k + 2] - tr.fs * cb[2]) * w;
        }
      }
      // How far along its flight piece k is. Unheld: pieces leave on 16th notes in their order and fly for a
      // fixed share of the morph. Held (a build): they join on bar lines, rise to a waiting point, and on the
      // drop every one of them moves decisively on frame 0, inner pieces settling slightly first.
      function sOf(tr, k, giant) {
        const d = PD[k], L = tr.L, M = tr.M;
        if (tr.kind === 'quarter') {
          if (giant) return ease(clamp((tr.P - 0.08) / 0.84));
          const st = tr.steps[Math.min(3, Math.floor(d * 4))];
          return st == null ? 0 : clamp((tr.mb - st) / 2);
        }
        if (tr.kind === 'growth') return clamp((tr.mb - (0.5 + Math.floor(d * (L - 3)))) / 2);   // a storey lands on every beat
        if (!tr.held) {
          if (giant) return ease(clamp((tr.P - 0.08) / 0.84));
          const D = Math.round((M.dep[0] + d * (M.dep[1] - M.dep[0])) * L * 4) / 4;
          return clamp((tr.mb - D) / (M.F * L));
        }
        const sH = giant ? 0.5 : 0.5 + (tr.kind === 'ribbon' ? 0.24 : 0.14) * (PH[k] - 0.5);
        const mb = tr.rel < 0 ? tr.mb : tr.relMb;
        const s0 = sH * ease(clamp((mb - (giant ? 0 : Math.floor(d * 6) * 4)) / (giant ? 10 : 3)));
        if (tr.rel < 0) return s0;
        if (tr.relSlow) {
          const x = clamp(((NOW - tr.rel) / tr.relDur - 0.25 * Math.min(1, PDN[k])) / 0.75);
          return s0 + (1 - s0) * ease(x);
        }
        // Velocity impulse on drop: every piece is already moving on the drop frame, inner pieces snap home slightly first.
        const rate = 1.18 - 0.34 * Math.min(1, PDN[k]);
        const x = clamp(((NOW - tr.rel) / tr.relDur) * rate);
        return s0 + (1 - s0) * (1 - Math.pow(1 - x, 2.5));
      }
      // The camera of a morph: a blend of the two chapter cameras, shaped by the choreography.
      function morphCam(tr, a, b, out) {
        const P = tr.Pc, bp = bump(P), dir = tr.dir, kind = tr.kind;
        let w = ease5(P), m = 0;
        if (kind === 'fold') w = ease5((P - 0.2) / 0.6);
        else if (kind === 'flatten') w = ease5((P - (tr.held ? 0.25 : 0.3)) / (tr.held ? 0.65 : 0.4));
        else if (kind === 'align') w = ease5((P - 0.4) / 0.6);
        else if (kind === 'lathe') w = ease5((P - 0.25) / 0.6);
        mixCam(a, b, w, out);
        tr.skyRoll = 0;
        switch (kind) {
          case 'ripple': out.size *= 1 + 0.06 * bp; out.yaw += 0.22 * bp * dir; break;
          case 'tiles': out.persp *= 1 - 0.7 * bp; out.elev = lerp(out.elev, ISO, bp * 0.6); break;
          case 'fold': out.elev = lerp(out.elev, 0.95, bp * 0.7); out.size *= 1 + 0.4 * bp; out.persp *= 1 - 0.4 * bp; break;
          case 'flatten': {
            // glide square-on to the drawing in orthographic, hold, then tip back (immediately on drop when held)
            const fEnd = tr.held ? 0.5 : 0.72;
            m = ease5(P / 0.25) * (1 - ease5((P - fEnd) / (1 - fEnd)));
            out.elev = lerp(out.elev, tr.plan ? 1.5 : 0.03, m);
            out.persp *= 1 - m;
            out.yaw = mixA(out.yaw, tr.yaw0, m);
            out.size *= 1 + 0.12 * m;
            break;
          }
          case 'align':
            // glide to the one orthographic alignment angle, hold while pieces slide in depth, then sweep 95 deg into B
            m = ease5(P / 0.22) * (1 - ease5((P - 0.46) / 0.54));
            out.persp *= 1 - m;
            out.elev = lerp(out.elev, ISO, m);
            out.yaw = mixA(out.yaw, tr.yawN, m);
            out.size *= 1 - 0.12 * ease(P / 0.46) * (1 - ease5((P - 0.46) / 0.54));     // a slow push while nothing seems to move
            break;
          case 'flythrough':
            out.persp = lerp(out.persp, 0.9, bp);
            out.size *= 1 - 0.55 * bp;
            out.elev = lerp(out.elev, 0.12, bp * 0.8);
            out.yaw = mixA(out.yaw, tr.yaw0, bp);
            break;
          case 'dive': {
            // zoom about the seed: the target closes in as fast as the frame shrinks
            const wt = Math.abs(a.size - b.size) > 1e-6 ? (a.size - out.size) / (a.size - b.size) : w;
            out.tx = lerp(a.tx, b.tx, wt); out.ty = lerp(a.ty, b.ty, wt); out.tz = lerp(a.tz, b.tz, wt);
            out.persp = Math.min(1, out.persp + 0.25 * bp);
            break;
          }
          case 'ribbon': out.yaw += 0.5 * bp * dir; out.size *= 1 + 0.16 * bp; out.elev += 0.1 * bp; break;
          case 'gravity': out.size *= 1 + 0.12 * bp; tr.skyRoll = tr.rho * 0.42 * bump(P / 0.92); break;
          case 'quarter': out.yaw += 0.35 * bp * dir; out.size *= 1 + 0.08 * bp; break;
          case 'growth': out.elev -= 0.08 * bp; out.size *= 1 + 0.1 * bp; break;
          case 'lathe':
            m = ease5(P / 0.3) * (1 - ease5((P - 0.5) / 0.45));
            out.persp *= 1 - 0.8 * m;
            out.elev = lerp(out.elev, 0.14, m);
            out.yaw = mixA(out.yaw, tr.yaw0, m);
            break;
        }
        // A build pushes in; the drop lets go decisively.
        if (tr.held) out.size *= 1 - 0.2 * tr.ten * (tr.rel < 0 ? 1 : 1 - (tr.relSlow ? ease(clamp((NOW - tr.rel) / tr.tail)) : 1 - Math.pow(1 - clamp((NOW - tr.rel) / tr.tail), 2.2)));
      }
      // Draw one set of pieces, each interpolated from its place in A to its place in B.
      function resolveMorph(tr) {
        const kind = tr.kind, Pg = tr.P, dir = tr.dir, fs = tr.fs, fo = tr.fo, ca = J.a.C, cb = J.b.C;
        const bcx = fo[0] + fs * cb[0], bcz = fo[2] + fs * cb[2], bcr = fs * cb[3], bgy = fo[1] + fs * cb[4];
        const sy = Math.sin(tr.yaw0), cy = Math.cos(tr.yaw0);
        const el = clamp(cam.elev, -1.5, 1.52), vx = Math.cos(el) * Math.sin(cam.yaw), vy = Math.sin(el), vz = Math.cos(el) * Math.cos(cam.yaw);
        const relW = tr.held ? (tr.rel < 0 ? 1 : 1 - ease(clamp((NOW - tr.rel) / tr.relDur))) : 0, T = tr.ten * relW;
        const calmBusy = J.a.id === 'lattice' || J.b.id === 'lattice' || J.a.id === 'spiral' || J.b.id === 'spiral';
        const liftK = calmBusy ? 0.45 : 1;
        WCX = cam.cx; WCZ = cam.cz; WGY = cam.gy; WR = cam.cr;
        const wcy = cam.cy;
        let k = 0;
        for (let f = 0; f < 2; f++) {
          const n = tr.N[f];
          if (!n) {
            // Only one world has reflections: they drain away, or rise, with its water.
            for (let side = 0; side < 2; side++) {
              const S = side ? SB[f] : SA[f];
              if (f === 0 && !side === !(tr.P < 0.5)) continue;       // (an empty world never happens; draw one side as a guard)
              for (let i = 0; i < S.n; i++) {
                load(S, i, pa, o.q);
                const u = side ? fs : 1;
                o.x = (side ? fo[0] : 0) + u * pa.x; o.y = (side ? fo[1] : 0) + u * pa.y; o.z = (side ? fo[2] : 0) + u * pa.z;
                o.sx = pa.sx * u; o.sy = pa.sy * u; o.sz = pa.sz * u;
                o.sa = o.sb = pa.sh; o.sf = 0; o.ma = o.mb = pa.mat + side * 8; o.mf = 0; o.em = pa.em; o.vis = pa.vis * (f ? cam.wat : 1); o.tint = pa.tint; o.bias = pa.bias; o.flat = 0;
                push(f);
              }
            }
            continue;
          }
          for (let j = 0; j < n; j++, k++) {
            load(SA[f], PIA[k], pa, Q1);
            load(SB[f], PJB[k], pb, Q2);
            const giant = PQ[k] === 0, h = PH[k], dn = PDN[k], s = sOf(tr, k, giant);
            a3[0] = pa.x; a3[1] = pa.y; a3[2] = pa.z;
            b3[0] = fo[0] + fs * pb.x; b3[1] = fo[1] + fs * pb.y; b3[2] = fo[2] + fs * pb.z;
            pb.sx *= fs; pb.sy *= fs; pb.sz *= fs;
            let e = tr.held && tr.rel >= 0 && !tr.relSlow ? s : fly(s);
            let er = -9, sc = -9, lift = 0, px = 0, py = 0, pz = 0, done = false, tum = 0, tx = 0, ty = 1, tz = 0;
            o.flat = 0;
            switch (kind) {
              case 'ripple': {
                // a wave crosses from the near edge; pieces hop across as the crest passes
                if (!giant) lift = liftK * ((0.07 * WR + 0.2 * Math.hypot(b3[0] - a3[0], b3[1] - a3[1], b3[2] - a3[2])) * 4 * s * (1 - s)
                  + 0.06 * WR * Math.exp(-(((PD[k] - (Pg * 1.5 - 0.25)) / 0.13) ** 2)) * bump(Pg));
                break;
              }
              case 'tiles': {
                // a sliding puzzle: one axis at a time, each slide a beat long
                if (giant) break;
                const pm = Math.floor(h * 6) % 6, ox = pm >> 1, oy = [1, 2, 0, 2, 0, 1][pm], oz = 3 - ox - oy;
                px = lerp(a3[0], b3[0], fly(s * 3 - ox)); py = lerp(a3[1], b3[1], fly(s * 3 - oy)); pz = lerp(a3[2], b3[2], fly(s * 3 - oz));
                e = ease(s); er = fly(s * 3 - 2); done = true;
                break;
              }
              case 'fold': {
                // the world opens flat like the net of a solid, the net rearranges, and closes as the next solid
                if (giant) break;
                hinge(a3, Q1, ca[0], ca[2], ca[4], (PI / 2) * ease((Pg / 0.3) * 1.5 - (1 - Math.min(1, dn)) * 0.5), sy, cy);
                const dnB = Math.min(1, Math.hypot(b3[0] - bcx, b3[2] - bcz) / bcr);
                hinge(b3, Q2, bcx, bcz, bgy, (PI / 2) * (1 - ease(((Pg - 0.7) / 0.3) * 1.5 - dnB * 0.5)), sy, cy);
                lift = 0.04 * liftK * WR * 4 * s * (1 - s);
                break;
              }
              case 'flatten': {
                // 3D -> 2D -> 3D: squash onto a plane, rearrange as a flat drawing, extrude into the next world
                const dnB = Math.min(1, Math.hypot(b3[0] - bcx, b3[2] - bcz) / bcr);
                const fEnd = tr.held ? 0.5 : 0.72;
                const fA = ease((Pg / 0.25) * 1.3 - Math.min(1, dn) * 0.3), fB = 1 - ease(((Pg - fEnd) / (1 - fEnd)) * 1.3 - dnB * 0.3);
                o.flat = lerp(fA, fB, clamp(e));
                const sp = tr.rel < 0 ? tr.spin : tr.relSpin;
                if (!giant && sp) { tum = sp * ease(s / 0.3) * relW; tx = tr.n[0]; ty = tr.n[1]; tz = tr.n[2]; }
                break;
              }
              case 'align': {
                // first along the view axis, where an orthographic camera cannot see it; then across, once it orbits
                const v = tr.v, dp = (b3[0] - a3[0]) * v[0] + (b3[1] - a3[1]) * v[1] + (b3[2] - a3[2]) * v[2];
                const e1 = ease(s / 0.42);
                e = fly((s - 0.5) / 0.5);
                px = a3[0] + v[0] * dp * e1 + (b3[0] - a3[0] - v[0] * dp) * e;
                py = a3[1] + v[1] * dp * e1 + (b3[1] - a3[1] - v[1] * dp) * e;
                pz = a3[2] + v[2] * dp * e1 + (b3[2] - a3[2] - v[2] * dp) * e;
                done = true;
                break;
              }
              case 'flythrough': {
                // pieces peel off as the camera reaches them, overtake it around the lens and assemble ahead
                e = ease5(s);
                if (giant) break;
                const d = tr.dv, p0 = tr.p0;
                let rx = a3[0] - p0[0], ry = a3[1] - p0[1], rz = a3[2] - p0[2];
                const al = rx * d[0] + rz * d[2];
                rx -= d[0] * al; rz -= d[2] * al;
                let rl = Math.hypot(rx, ry, rz);
                if (rl < 0.15 * ca[3]) { const an = h * TAU; rx = Math.cos(an) * d[2]; ry = Math.sin(an); rz = -Math.cos(an) * d[0]; rl = 1; }
                const out = tr.tube * (0.6 + 0.8 * h) * bump(s);
                px = lerp(a3[0], b3[0], e) + (rx / rl) * out; py = lerp(a3[1], b3[1], e) + (ry / rl) * out; pz = lerp(a3[2], b3[2], e) + (rz / rl) * out;
                tum = TAU * e * (h < 0.5 ? 1 : -1); tx = d[0]; ty = 0; tz = d[2];
                done = true;
                break;
              }
              case 'dive': {
                // the whole world spirals down into one small piece, shrinking as the camera dives after it
                e = ease5(s);
                if (giant) break;
                const an = dir * 2.2 * e * (1 - e), c = Math.cos(an), sn = Math.sin(an);
                const qx = lerp(a3[0], b3[0], e) - b3[0], qz = lerp(a3[2], b3[2], e) - b3[2];
                px = b3[0] + c * qx - sn * qz; pz = b3[2] + sn * qx + c * qz; py = lerp(a3[1], b3[1], e);
                done = true;
                break;
              }
              case 'ribbon': {
                // pieces queue into one stream that winds up and around the centre, then re-stack smoothly
                if (giant) break;
                const w1 = ease(s / 0.28), w2 = ease((s - (tr.held ? 0.48 : 0.68)) / (tr.held ? 0.52 : 0.32));
                const ph = tr.r1 * TAU + dir * TAU * 1.25 * s + tr.spin;
                const rho = WR * (0.95 - 0.25 * Math.sin(PI * s));
                px = lerp(lerp(a3[0], WCX + rho * Math.cos(ph), w1), b3[0], w2);
                py = lerp(lerp(a3[1], WGY + WR * (0.25 + 1.1 * Math.sin(PI * s)), w1), b3[1], w2);
                pz = lerp(lerp(a3[2], WCZ + rho * Math.sin(ph), w1), b3[2], w2);
                // in the stream pieces narrow gently toward ribbon scale without crushing large pieces into tiny beads
                const bd = 0.11 * WR, ma = bd / Math.cbrt(pa.sx * pa.sy * pa.sz), mb = bd / Math.cbrt(pb.sx * pb.sy * pb.sz);
                const lo = 0.45 * bd, hi = 2.8 * bd, bw = 0.65 * w1;
                o.sx = glerp(glerp(pa.sx, glerp(clamp(pa.sx * ma, lo, hi), clamp(pb.sx * mb, lo, hi), s), bw), pb.sx, w2);
                o.sy = glerp(glerp(pa.sy, glerp(clamp(pa.sy * ma, lo, hi), clamp(pb.sy * mb, lo, hi), s), bw), pb.sy, w2);
                o.sz = glerp(glerp(pa.sz, glerp(clamp(pa.sz * ma, lo, hi), clamp(pb.sz * mb, lo, hi), s), bw), pb.sz, w2);
                qAxis(Q3, 0, 1, 0, -ph);
                qSlerp(o.q, Q1, Q3, w1);
                qSlerp(o.q, o.q, Q2, w2);
                e = ease(s); er = sc = 9; done = true;
                break;
              }
              case 'gravity': {
                // the world turns about the view axis; pieces lift off, tumble and fall along the new down
                turnAbout(a3, Q1, vx, vy, vz, tr.rho * ease5(Pg / 0.85), cam.tx, cam.ty, cam.tz);
                if (giant) break;
                px = lerp(a3[0], b3[0], s); pz = lerp(a3[2], b3[2], s);
                py = lerp(a3[1], b3[1], s) + (0.28 * liftK * WR + 0.22 * Math.abs(b3[1] - a3[1])) * 4 * s * (1 - s);
                e = ease(s);
                const sp = tr.rel < 0 ? tr.spin : tr.relSpin;
                tum = TAU * s * (h < 0.5 ? 1 : -1) + sp * ease(s / 0.3) * relW; tx = vx; ty = vy; tz = vz;
                done = true;
                break;
              }
              case 'quarter': {
                // a quarter of the world at a time, on the snare, swings a quarter turn about the axis and clicks home
                if (giant) break;
                turnAbout(b3, Q2, 0, 1, 0, -(1 - e) * (PI / 2) * dir, bcx, 0, bcz);
                break;
              }
              case 'growth': if (!giant) lift = 0.28 * liftK * WR * 4 * s * (1 - s); break;
              case 'lathe': {
                // every piece swings into one profile plane, the flat profile rearranges, and as the plane
                // revolves it leaves each piece at its place around the axis
                if (giant) break;
                const w1 = ease(s / 0.3), wm = ease((s - 0.25) / 0.45), w2 = ease((s - (tr.held ? 0.48 : 0.65)) / (tr.held ? 0.52 : 0.35));
                const TH = tr.th0 + dir * TAU * ease((Pg - 0.35) / 0.6) + tr.spin;
                const tA = Math.atan2(a3[2] - WCZ, a3[0] - WCX), tB = Math.atan2(b3[2] - WCZ, b3[0] - WCX);
                const th = mixA(mixA(tA, TH, w1), tB, w2);
                const r = lerp(Math.hypot(a3[0] - WCX, a3[2] - WCZ), Math.hypot(b3[0] - WCX, b3[2] - WCZ), wm);
                px = WCX + r * Math.cos(th); pz = WCZ + r * Math.sin(th); py = lerp(a3[1], b3[1], wm);
                qAxis(Q3, 0, 1, 0, tA - th); qMul(Q1, Q3, Q1);
                qAxis(Q3, 0, 1, 0, tB - th); qMul(Q2, Q3, Q2);
                e = wm; done = true;
                break;
              }
            }
            if (er < -1) er = e;
            if (sc < -1) sc = e;
            if (!done) { px = lerp(a3[0], b3[0], e); py = lerp(a3[1], b3[1], e) + lift; pz = lerp(a3[2], b3[2], e); }
            if (er < 5) qSlerp(o.q, Q1, Q2, er);
            if (sc < 5) { o.sx = glerp(pa.sx, pb.sx, sc); o.sy = glerp(pa.sy, pb.sy, sc); o.sz = glerp(pa.sz, pb.sz, sc); }
            if (tum) {
              qAxis(Q3, tx, ty, tz, tum); qMul(o.q, Q3, o.q);
              if (kind === 'flatten') { V1[0] = px - WCX; V1[1] = py - wcy; V1[2] = pz - WCZ; qVec(Q3, V1); px = WCX + V1[0]; py = wcy + V1[1]; pz = WCZ + V1[2]; }
            }
            const m = clamp(e);
            // An arch may stand around the lens: it stays a gateway until it has left, or becomes one before it arrives.
            o.sa = pa.sh; o.sb = pb.sh;
            o.sf = pa.sh === pb.sh ? 0 : pa.sh === ARCH ? ease((m - 0.4) / 0.6) : pb.sh === ARCH ? ease(m / 0.6) : ease(m);
            o.ma = pa.mat; o.mb = pb.mat + 8; o.mf = m;
            o.em = lerp(pa.em, pb.em, m); o.vis = lerp(pa.vis, pb.vis, m); o.tint = lerp(pa.tint, pb.tint, m); o.bias = lerp(pa.bias, pb.bias, m);
            if (T > 0 && !giant) {
              // tension: pieces stretch, lift and hover while the build holds them
              const st = T * (1 - 0.6 * s), hov = T * 4 * s * (1 - s);
              o.sy *= 1 + 0.2 * st; o.sx *= 1 - 0.07 * st; o.sz *= 1 - 0.07 * st;
              py += WR * (0.035 * st + hov * 0.035 * Math.sin(NOW * 2.3 + h * 40));
            }
            o.x = px; o.y = py; o.z = pz;
            if (f === 1 && !(cam.wat > 0.999)) o.vis *= cam.wat;
            play((s < 0.5 ? PIA[k] : PJB[k]) + f * 4000, s > 0.02 && s < 0.98);       // a piece keeps the identity it had, then takes its new one
            if (!f) clearLens();
            push(f);
          }
        }
        // The water sheet follows the water level.
        const S = SA[2].n ? SA[2] : SB[2];
        if (S.n) {
          load(S, 0, pa, o.q);
          const u = SA[2].n ? 1 : fs;
          o.x = cam.cx; o.y = cam.wy; o.z = cam.cz; o.sx = pa.sx * u; o.sy = pa.sy * u; o.sz = pa.sz * u;
          o.sa = o.sb = 0; o.sf = 0; o.ma = pa.mat; o.mb = pa.mat + 8; o.mf = SA[2].n && SB[2].n ? clamp(tr.wl) : SA[2].n ? 0 : 1;
          o.em = 0; o.vis = 1; o.tint = 0; o.bias = 0; o.flat = 0;
          push(2);
        }
      }

      // ---------------------------------------------------------------- scene rendering
      function upload() {
        for (const L of ALL) {
          if (!L.n) continue;
          gl.bindBuffer(gl.ARRAY_BUFFER, L.buf);
          gl.bufferSubData(gl.ARRAY_BUFFER, 0, L.data, 0, L.n * IST);
        }
      }
      function drawList(L) {
        if (!L.n) return;
        gl.bindVertexArray(L.vao);
        gl.drawArraysInstanced(gl.TRIANGLES, 0, VERTS[L.uni], L.n);
      }
      // The look of the moment: one chapter's, or two blended.
      const LK = { top: [0, 0, 0], hor: [0, 0, 0], low: [0, 0, 0], sun: [0, 0, 0], fog: [0, 0, 0], amb: [0, 0, 0], gnd: [0, 0, 0], sx: 0, sy: 0, sr: 0.1, dark: 0, st: [0, 0, 0, 0] };
      const MATS = new Float32Array(48);
      function lookMix(a, b, w) {
        for (const k of ['top', 'hor', 'low', 'sun', 'fog', 'amb', 'gnd']) for (let i = 0; i < 3; i++) LK[k][i] = lerp(a[k][i], b[k][i], w);
        for (let i = 0; i < 4; i++) LK.st[i] = lerp(a.st[i], b.st[i], w);
        LK.sx = lerp(a.sx, b.sx, w); LK.sy = lerp(a.sy, b.sy, w); LK.sr = lerp(a.sr, b.sr, w); LK.dark = lerp(a.dark, b.dark, w);
      }
      function look(c) {
        const key = pal.id;
        if (c.look !== key) { chapterLook(c); c.look = key; }
      }
      function renderWorld(c, t, q, skyRoll, flatN, vrw, vrh, expoBoost, eclipse) {
        const vw = vrw || rw, vh = vrh || rh;
        matrices(c, vw, vh);
        upload();
        const shadows = ctx.settings.shadows !== false && q !== 'tile', dark = LK.dark, un = c.unit;
        const common = (u) => {
          gl.uniform3f(u.uFlatN, flatN[0], flatN[1], flatN[2]);
          gl.uniform3f(u.uFlatO, c.cx, c.cy, c.cz);
          gl.uniform1f(u.uTwist, c.twist / un);
          gl.uniform3f(u.uCen, c.cx, c.cy, c.cz);
          gl.uniform4f(u.uFrame, c.cx, c.gy, c.cz, un);
          gl.uniform1f(u.uTime, t % 1000);
        };
        gl.bindFramebuffer(gl.FRAMEBUFFER, shadowFbo);
        gl.viewport(0, 0, shadowSize, shadowSize);
        gl.clear(gl.DEPTH_BUFFER_BIT);
        if (shadows) {
          gl.enable(gl.DEPTH_TEST);
          for (let v = 0; v < 2; v++) {
            const u = SHADOW[v].u;
            gl.useProgram(SHADOW[v].p);
            gl.uniformMatrix4fv(u.uVP, false, LVP);
            gl.uniformMatrix4fv(u.uLVP, false, LVP);
            gl.uniform1f(u.uRefl, 0);
            common(u);
            drawList(v ? LU[0] : LB[0]);
          }
        }
        gl.bindFramebuffer(gl.FRAMEBUFFER, msaaFbo);
        gl.viewport(0, 0, vw, vh);
        gl.clearColor(0, 0, 0, 1);
        gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
        // sky
        gl.disable(gl.DEPTH_TEST);
        gl.useProgram(sky.p);
        const s = sky.u, horizon = 0.12 - (c.elev - 0.5) * 0.45;
        gl.uniform2f(s.uRes, vw, vh);
        gl.uniform1f(s.uRoll, skyRoll);
        gl.uniform1f(s.uTime, t % 1000);
        gl.uniform1f(s.uBass, e.bass);
        gl.uniform1f(s.uBeat, kickE);
        gl.uniform1f(s.uPan, (c.yaw + J.spin) * 0.6);
        gl.uniform3fv(s.uTop, LK.top);
        gl.uniform3fv(s.uHor, LK.hor);
        gl.uniform3fv(s.uLow, LK.low);
        gl.uniform3fv(s.uSunC, LK.sun);
        gl.uniform3f(s.uSky, LK.sx, horizon + LK.sy, horizon);
        gl.uniform1f(s.uSunR, LK.sr);
        gl.uniform1f(s.uNight, dark);
        gl.uniform1f(s.uEcl, Math.max(dark, eclipse));
        gl.uniform1f(s.uReturn, eclipse);
        gl.uniform4f(s.uStyle, LK.st[0], LK.st[1], LK.st[2], LK.st[3]);
        G.drawFullscreen();
        // world
        gl.enable(gl.DEPTH_TEST);
        gl.depthFunc(gl.LEQUAL);
        const lite = pal.lite;
        for (let v = 0; v < 2; v++) {
          const u = SCENE[v].u;
          gl.useProgram(SCENE[v].p);
          gl.uniformMatrix4fv(u.uVP, false, VP);
          gl.uniformMatrix4fv(u.uLVP, false, LVP);
          common(u);
          gl.uniform3fv(u.uMat, MATS);
          gl.uniform3fv(u.uSun, sunV);
          gl.uniform3f(u.uSunCol, lite[0] * lerp(1.05, 0.84, dark), lite[1] * lerp(1.0, 0.9, dark), lite[2] * lerp(0.95, 1.12, dark));
          gl.uniform3fv(u.uSkyCol, LK.amb);
          gl.uniform3fv(u.uGndCol, LK.gnd);
          gl.uniform3fv(u.uFogCol, LK.fog);
          gl.uniform3f(u.uGlowCol, lite[0], lite[1], lite[2]);
          gl.uniform3fv(u.uTarget, tgt);
          gl.uniform3fv(u.uFwd, fwd);
          gl.uniform3f(u.uRip, c.cx, c.cz, c.cr);
          gl.uniform1f(u.uFogNear, c.fogN * (1 - 0.3 * e.brk));
          gl.uniform1f(u.uFogFar, c.fogF * (1 - 0.3 * e.brk));
          gl.uniform1f(u.uHFog, c.hf);
          gl.uniform1f(u.uExpo, (ctx.mode === 'home' ? 0.8 : 1) * (1 + 0.12 * warp * e.K + 0.06 * kickE * e.K) * (expoBoost || 1));
          gl.uniform1f(u.uRipple, rippleAge);
          gl.uniform1f(u.uRipAmp, rippleAmp);
          gl.uniform1f(u.uDark, dark);
          gl.uniform1f(u.uWaterAmt, c.wat);
          gl.uniform2f(u.uShTexel, 1 / shadowSize, 1 / shadowSize);
          gl.uniform1i(u.uPcf, q === 'full' || q === 'home' ? 9 : 1);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, shadowTex);
          gl.uniform1i(u.uShadow, 0);
          gl.uniform1f(u.uWater, 0);
          gl.uniform1f(u.uMirror, c.wy);
          if (c.wat > 0) { gl.uniform1f(u.uRefl, 1); drawList(v ? LU[1] : LB[1]); }
          gl.uniform1f(u.uRefl, 0);
          drawList(v ? LU[0] : LB[0]);
        }
        if (LB[2].n) {
          const u = SCENE[0].u;
          gl.useProgram(SCENE[0].p);
          gl.enable(gl.BLEND);
          gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
          gl.depthMask(false);
          gl.uniform1f(u.uWater, 1);
          drawList(LB[2]);
          gl.depthMask(true);
          gl.disable(gl.BLEND);
        }
        gl.bindVertexArray(null);
        gl.disable(gl.DEPTH_TEST);
        gl.bindFramebuffer(gl.READ_FRAMEBUFFER, msaaFbo);
        gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER, tA.fbo);
        gl.blitFramebuffer(0, 0, vw, vh, 0, 0, vw, vh, gl.COLOR_BUFFER_BIT, gl.NEAREST);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
      }

      // ---------------------------------------------------------------- lyrics: painted letters that extrude as they are sung
      const timer = globalThis.EpochVizLyricTimer ? globalThis.EpochVizLyricTimer.createTimer({ onsets: false }) : null;
      const FONT = '-apple-system, "SF Pro Display", system-ui, "Segoe UI", sans-serif';
      function mkSlot(w, h) {
        return { cv: null, g: null, w, h, tex: null, n: 0, rect: new Float32Array(64), lit: new Float32Array(16), born: -9, died: -9, live: false, chorus: false };
      }
      const slots = [mkSlot(2048, 640), mkSlot(2048, 640)];
      const mono = mkSlot(1024, 320);
      let cs = 0, lineId = null, chorusDone = false, hook = null, monAt = -9, monKind = '', monX = 0.5, monY = 0.6, lastWordAt = -9, wordK = 0;
      const U = { depth: new Float32Array(16), fold: new Float32Array(16), glow: new Float32Array(16), alpha: new Float32Array(16) };
      function ensureCanvas(s) {
        if (!s.cv) { s.cv = ctx.createCanvas(s.w, s.h); s.g = s.cv.getContext('2d'); }
      }
      function upTex(s) {
        if (!s.tex) s.tex = G.createTextureFromCanvas(s.cv, { flipY: true });
        else s.tex.update(s.cv);
      }
      function layoutLine(s, words) {
        ensureCanvas(s);
        const g = s.g, Wc = s.w, Hc = s.h, pad = 70;
        g.clearRect(0, 0, Wc, Hc);
        let f = 150, rows = [];
        for (let tries = 0; tries < 8; tries++) {
          rows = [];
          let row = [], x = 0;
          const gap = f * 0.3;
          for (let i = 0; i < Math.min(16, words.length); i++) {
            const sz = words[i].content ? f * 1.1 : f;
            g.font = `800 ${sz}px ${FONT}`;
            const text = words[i].text.toUpperCase();
            const w = g.measureText(text).width;
            if (row.length && x + w > Wc - 2 * pad) { rows.push({ items: row, w: x - gap }); row = []; x = 0; }
            row.push({ i, sz, w, x, text });
            x += w + gap;
          }
          if (row.length) rows.push({ items: row, w: x - gap });
          if (rows.length * f * 1.2 <= Hc - pad * 1.4 && rows.every((r) => r.w <= Wc - 2 * pad)) break;
          f *= 0.86;
        }
        const rowH = f * 1.2, top = (Hc - rows.length * rowH) / 2;
        g.fillStyle = '#fff';
        g.textBaseline = 'alphabetic';
        s.n = 0;
        rows.forEach((r, ri) => {
          const x0 = (Wc - r.w) / 2, base = top + ri * rowH + f * 0.95;
          for (const it of r.items) {
            g.font = `800 ${it.sz}px ${FONT}`;
            g.fillText(it.text, x0 + it.x, base);
            const o = it.i * 4;
            s.rect[o] = (x0 + it.x - 6) / Wc;
            s.rect[o + 1] = 1 - (base + f * 0.08) / Hc;
            s.rect[o + 2] = (x0 + it.x + it.w + 6) / Wc;
            s.rect[o + 3] = 1 - (base - it.sz * 0.8) / Hc;
            s.n = Math.max(s.n, it.i + 1);
          }
        });
        upTex(s);
      }
      function layoutWord(s, text) {
        ensureCanvas(s);
        const g = s.g, Wc = s.w, Hc = s.h, pad = 100;
        g.clearRect(0, 0, Wc, Hc);
        text = text.toUpperCase();
        let f = 220;
        g.font = `900 ${f}px ${FONT}`;
        const w0 = g.measureText(text).width;
        if (w0 > Wc - 2 * pad) f *= (Wc - 2 * pad) / w0;
        g.font = `900 ${f}px ${FONT}`;
        const w = g.measureText(text).width, x = (Wc - w) / 2 - 30, base = Hc / 2 + f * 0.36 - 20;
        g.fillStyle = '#fff';
        g.fillText(text, x, base);
        s.rect[0] = (x - 6) / Wc; s.rect[1] = 1 - (base + f * 0.06) / Hc; s.rect[2] = (x + w + 6) / Wc; s.rect[3] = 1 - (base - f * 0.78) / Hc;
        s.n = 1;
        upTex(s);
      }
      const bare = (w) => w.replace(/'/g, '');
      function lyricsUpdate(t, audio, on) {
        const L = ctx.lyrics;
        if (!on) {
          if (lineId !== null || slots[0].live || slots[1].live || monAt > -9) {
            lineId = null; slots[0].live = slots[1].live = false; monAt = -9; hook = null;
            if (timer) timer.step(null, audio);
          }
          return;
        }
        const line = L.mode === 'synced' ? L.line : null;
        const words = line && line.words && line.words.length ? line : null;
        const id = words ? words.id : null;
        if (id !== lineId) {
          if (slots[cs].live) slots[cs].died = t;
          lineId = id;
          hook = null;
          if (words) {
            cs ^= 1;
            const s = slots[cs];
            layoutLine(s, line.words);
            s.live = true; s.born = t; s.died = -1; s.chorus = !!line.chorus; s.lit.fill(-1);
            if (!line.chorus) chorusDone = false;
            else if (!chorusDone) {
              let k = -1;
              for (const h of L.hook || []) { k = line.words.findIndex((w) => bare(w.text) === bare(h)); if (k >= 0) break; }
              if (k >= 0) { hook = { i: k, at: line.words[k].at, text: bare(line.words[k].text) }; chorusDone = true; }
            }
          }
        }
        if (timer) {
          const res = timer.step(words, audio);
          if (words) {
            const s = slots[cs];
            for (let i = 0; i < s.n; i++) {
              if (s.lit[i] < 0 && Number.isFinite(res.litAt[i])) s.lit[i] = res.fired.includes(i) ? t : t - 1;
            }
          }
        }
        // The hook word rises as a monument so it lands as it is sung.
        if (hook && words && hook.at - line.at <= 0.5) {
          layoutWord(mono, hook.text);
          monAt = t + Math.max(0, hook.at - line.at); monKind = 'hook'; monX = 0.5; monY = 0.62;
          hook = null;
        }
        // Untimed lyrics: a ranked word now and then on a strong beat, as a small monument.
        if (L.mode !== 'synced' && L.words && L.words.length && audio.kick.hit && audio.kick.strength > 0.55 && t - lastWordAt > 3) {
          lastWordAt = t;
          const pool = L.words.slice(0, 6);
          layoutWord(mono, String(pool[wordK++ % pool.length]));
          monAt = t; monKind = 'word';
          monX = 0.3 + hash(t) * 0.4; monY = 0.45 + hash(t + 3) * 0.25;
        }
      }
      function drawType(s, quad, dirPx, steps, shOffPx, colors) {
        gl.useProgram(typeP.p);
        const u = typeP.u;
        const qw = ((quad[2] - quad[0]) / 2) * W, qh = ((quad[3] - quad[1]) / 2) * H;
        gl.uniform4f(u.uQuad, quad[0], quad[1], quad[2], quad[3]);
        gl.uniform2f(u.uDir, (dirPx * 0.62) / qw, (-dirPx * 0.78) / qh);
        gl.uniform2f(u.uShOff, shOffPx / qw, -shOffPx * 1.2 / qh);
        gl.uniform1i(u.uN, s.n);
        gl.uniform1i(u.uSteps, steps);
        gl.uniform4fv(u.uRect, s.rect);
        gl.uniform1fv(u.uDepth, U.depth);
        gl.uniform1fv(u.uFold, U.fold);
        gl.uniform1fv(u.uGlow, U.glow);
        gl.uniform1fv(u.uAlpha, U.alpha);
        gl.uniform3fv(u.uPaint, colors[0]);
        gl.uniform3fv(u.uLit, colors[1]);
        gl.uniform3fv(u.uSide, colors[2]);
        gl.uniform3fv(u.uSideFar, colors[3]);
        gl.activeTexture(gl.TEXTURE0);
        gl.bindTexture(gl.TEXTURE_2D, s.tex.texture);
        gl.uniform1i(u.uT, 0);
        gl.bindVertexArray(emptyVao);
        gl.drawArrays(gl.TRIANGLES, 0, 6);
        gl.bindVertexArray(null);
      }
      const C = { paint: [0, 0, 0], lit: [0, 0, 0], side: [0, 0, 0], far: [0, 0, 0], hl: [0, 0, 0], hs: [0, 0, 0], hf: [0, 0, 0] };
      function srgb(rgb, k, out, mixTo, t) {
        for (let i = 0; i < 3; i++) out[i] = ((rgb[i] + ((mixTo ? mixTo[i] : rgb[i]) - rgb[i]) * (t || 0)) / 255) * k;
        return out;
      }
      function lyricsDraw(t) {
        const p = ctx.palette, lite = p.id === 'epoch' ? EPOCH_LITE : p.rgb[2];
        srgb(lite, 0.94, C.paint);
        srgb(lite, 1, C.lit, [255, 255, 255], 0.3);
        srgb(p.rgb[0], 0.9, C.side);
        srgb(p.bgRgb, 1, C.far, p.rgb[0], 0.3);
        gl.enable(gl.BLEND);
        gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
        // Hook monument first so the line stays on top of it.
        if (monAt > -9) {
          const age = t - monAt + 0.5;
          const life = monKind === 'hook' ? 3.4 : 2.0;
          if (age > life) monAt = -9;
          else if (mono.tex) {
            const rise = ease(age / 0.5), out = ease((age - life + 0.6) / 0.6);
            U.fold[0] = rise * (1 - out) + 0.0001 + (age > 0.5 ? 0.06 * Math.sin(clamp((age - 0.5) * 3) * PI) : 0);
            U.depth[0] = ease(age / 0.6) * (1 + 0.25 * kickE * e.K);
            U.glow[0] = age > 0.5 ? 0.35 + 0.65 * Math.exp(-(age - 0.5) * 2) : 0.15;
            U.alpha[0] = 1 - out;
            const big = monKind === 'hook';
            let qhPx = H * (big ? 0.42 : 0.22), qwPx = qhPx * (mono.w / mono.h);
            if (qwPx > W * 0.95) { qhPx *= (W * 0.95) / qwPx; qwPx = W * 0.95; }
            const qwN = (qwPx / W) * 2, qhN2 = (qhPx / H) * 2;
            const cx = monX * 2 - 1, cy = monY * 2 - 1;
            const quad = [cx - qwN / 2, cy - qhN2 / 2, cx + qwN / 2, cy + qhN2 / 2];
            srgb(p.rgb[0], 1, C.hl, lite, 0.35);
            srgb(p.rgb[3], 0.85, C.hs);
            srgb(p.bgRgb, 1, C.hf, p.rgb[3], 0.35);
            const dp = H * (big ? 0.065 : 0.035);
            drawType(mono, quad, dp, Math.min(64, Math.max(10, Math.ceil(dp * (1 + 0.25 * e.K) / 1.6))), H * 0.01, [C.paint, C.hl, C.hs, C.hf]);
          }
        }
        for (const s of slots) {
          if (!s.live || !s.tex) continue;
          if (s.died > 0 && t - s.died > 0.9) { s.live = false; continue; }
          for (let i = 0; i < 16; i++) {
            if (i >= s.n) { U.alpha[i] = 0; continue; }
            const arrive = ease((t - s.born - i * 0.04) / 0.3);
            const leave = s.died > 0 ? ease((t - s.died - i * 0.03) / 0.35) : 0;
            const lit = s.lit[i];
            const age = lit >= 0 ? t - lit : -1;
            const spring = age >= 0 ? 1 - Math.exp(-age * 7) * Math.cos(age * 15) : 0;
            U.depth[i] = age >= 0 ? spring * (1 + 0.3 * kickE * e.K) : 0;
            U.glow[i] = age >= 0 ? 0.55 + 0.45 * Math.exp(-age * 2.2) : 0;
            U.fold[i] = Math.max(0.0001, arrive * (1 - leave));
            U.alpha[i] = (1 - leave) * (0.55 + 0.45 * arrive);
          }
          const scale = s.chorus ? 1.15 : 1;
          let qw = (s.w * (0.072 * H * scale / 150)) / W * 2;
          if (qw > 1.88) qw = 1.88;
          const qh = ((qw / 2) * W * (s.h / s.w) / H) * 2;
          const cy = -0.5;
          const colors = s.chorus ? [C.paint, srgb(p.rgb[1], 1, C.hl, lite, 0.45), C.side, C.far] : [C.paint, C.lit, C.side, C.far];
          const dp = H * 0.02 * scale;
          drawType(s, [-qw / 2, cy - qh / 2, qw / 2, cy + qh / 2], dp, Math.min(48, Math.max(8, Math.ceil(dp * 1.3 / 1.6))), H * 0.004, colors);
        }
        gl.disable(gl.BLEND);
      }

      // ---------------------------------------------------------------- frame
      let lastPhase = 0;
      const UP = [0, 1, 0];
      function finish(t) {
        // The pieces are all in their new places: chapter B simply carries on as the world.
        J.spin += Math.round((cam.yawPre - camB.yaw) / TAU) * TAU;      // keeps the sky panorama continuous
        J.a = J.b; J.b = null; J.tr = null;
        J.a.bars = 0; J.a.age = 0; J.a.up = 0; J.a.ramp = true;
        if (J.log.length) J.log[J.log.length - 1].end = t;
      }
      function release(tr, t, slow, bps) {
        tr.rel = t - (slow ? 0 : 0.034); tr.relMb = tr.mb; tr.pg0 = tr.P; tr.wl0 = tr.wl; tr.relSlow = slow;
        tr.relSpin = wrapPi(tr.spin);
        tr.relDur = slow ? 4 / bps : 0.46;
        tr.tail = slow ? 4 / bps : 0.9;
      }
      let landingBeat = null;
      function shadowLanding(chapter) {
        chapter.sky.sx = -.166;
        chapter.sky.sy = .231;
        chapter.sky.sr = .068;
        chapter.shadowLanding = true;
      }
      return {
        resize(w, h) { W = w; H = h; sizeTargets(); },
        isMorphing() { return !!J.tr; },
        prepareHandoff(kind, role) {
          if (kind === '6to1' && role === 'in') {
            J.a = makeChapter('stairs', createRng('paradox:stairs:1'), 14);
            shadowLanding(J.a);
            J.spin = 0;
            landingBeat = J.a.lb;
            J.b = null; J.tr = null; J.hold = false; J.a.bars = 0; J.a.age = 0;
          }
        },

        // Screenshot hook: hold the journey on chapter `a` (local beat `at`), optionally part-way through morph
        // `tr` to chapter `b` at progress `p` (`held`: p is how far through a build the held morph is).
        pose(spec) {
          if (!spec) { J.hold = false; return; }
          const rng = (id) => createRng('paradox:' + id + ':' + (spec.seed || 1));
          J.a = makeChapter(spec.a, rng(spec.a), spec.at);
          landingBeat = null;
          if (spec.a === 'stairs' && spec.shadow) {
            shadowLanding(J.a);
            landingBeat = J.a.lb;
          }
          J.b = null; J.tr = null; J.hold = true; J.spin = 0;
          if (spec.b) {
            J.b = makeChapter(spec.b, rng(spec.b), spec.bAt);
            const tr = J.tr = newMorph(spec.tr, !!spec.held, false);
            tr.dir = 1; tr.r1 = 0.37;
            tr.poseP = spec.p == null ? 0.5 : spec.p;
          }
        },
        // Recording hook: the morphs played so far ({ t, end, kind, a, b, held, beats }).
        trace() { return J.log; },

        frame(audio, t, dt, opts) {
          if (ctx.quality !== lastQ) sizeTargets();
          syncPalette();
          const outFbo = opts && opts.outFbo ? opts.outFbo : null;
          const outW = (opts && opts.outW) || W, outH = (opts && opts.outH) || H;
          const ho = opts && opts.handoff ? opts.handoff : null;
          const arriving = ho?.kind === '6to1' && ho.role === 'in';
          const posedLanding = J.hold && landingBeat != null && arriving;
          const eclipse = arriving ? 1 : J.a.shadowLanding && !J.tr ? 1 - ease(clamp((J.a.lb - 14) / 16)) : 0;
          const suppressMorph = !!(opts && opts.suppressMorph) || !!ho;
          const mode = ctx.mode, q = ctx.quality, home = mode === 'home';
          const K = ctx.intensity * (home ? 0.5 : 1);
          NOW = t;

          // adaptive resolution
          if (posedLanding && dyn !== 1) {
            dyn = 1;
            sizeTargets();
          }
          if (!outFbo && t - dynAt > 1.2) {
            dynAt = t;
            const ms = ctx.frameMs;
            const nd = ms > 21 ? Math.max(0.55, dyn * 0.9) : ms < 15 && dyn < 1 ? Math.min(1, dyn * 1.05) : dyn;
            if (nd !== dyn) { dyn = nd; sizeTargets(); }
          }

          // ---- envelopes: sections, onsets, low-passed bands. Nothing geometric reads a raw band value.
          if (audio.section !== secName) { secName = audio.section; secAge = 0; }
          secAge += dt;
          const ez = 1 - Math.exp(-dt * (secName === 'break' ? 4 : 2));
          wDrop += ((secName === 'drop' ? 1 : 0) - wDrop) * ez;
          wBreak += ((secName === 'break' ? 1 : 0) - wBreak) * ez;
          wBuild += ((secName === 'build' ? 1 : 0) - wBuild) * ez;
          const hard = 0.48 + 0.78 * wDrop;                  // the drums hit clearly harder in a drop
          if (audio.kick.hit || audio.drop) {
            const a = audio.drop ? 1 : 0.6 + 0.4 * audio.kick.strength;
            kickE = Math.max(kickE, a);
            rippleAge = 0; rippleAmp = audio.drop ? 1 : 0.16 * hard;
            onset(EV.k, t, a * (audio.drop ? 1.8 : hard), nKick++, 5);
            dollyT = Math.max(dollyT, a * (audio.drop ? 1.8 : hard));
          }
          if (audio.drop) { warp = 1; hitT = 1; }
          if (audio.snare.hit && t - lastSnare > 0.2) { lastSnare = t; onset(EV.s, t, 0.6 + 0.4 * audio.snare.strength, nSnare++, 3); }
          if (audio.hat.hit) { hatE = Math.max(hatE, 0.5 + 0.5 * audio.hat.strength); onset(EV.h, t, 0.5 + 0.5 * audio.hat.strength, nHat++, 4); }
          warp *= Math.exp(-dt * 1.2);
          kickE *= Math.exp(-dt * 7); hatE *= Math.exp(-dt * 12);
          dollyT *= Math.exp(-dt * 9); hitT *= Math.exp(-dt * 5);
          spring(kickS, kickE, 30, 0.8, dt);
          spring(dolly, dollyT, 30, 0.55, dt);
          spring(hitS, hitT, 14, 0.5, dt);
          rippleAge += dt * 1.1;
          bassS += (audio.bass - bassS) * (1 - Math.exp(-dt * (audio.bass > bassS ? 14 : 5)));
          midS += (audio.mid - midS) * (1 - Math.exp(-dt * (audio.mid > midS ? 14 : 5)));
          if (audio.spectrum) {
            for (let i = 0; i < 128; i++) { const v = audio.spectrum[i]; specS[i] += (v - specS[i]) * (1 - Math.exp(-dt * (v > specS[i] ? 12 : 4))); }
          }
          lvlS += (0.45 + 1.3 * audio.level - lvlS) * (1 - Math.exp(-dt * 0.8));
          if (posedLanding) {
            // The staged tower is sampled at the pose clock even when the
            // renderer had a different number of warmup or redraw frames.
            wDrop = Number(secName === 'drop');
            wBreak = Number(secName === 'break');
            wBuild = Number(secName === 'build');
            bassS = audio.bass;
            midS = audio.mid;
            lvlS = 0.45 + 1.3 * audio.level;
            kickE = kickS.x = audio.kick.strength * 0.45;
            hatE = audio.hat.strength * 0.35;
            dolly.x = hitS.x = warp = rippleAmp = 0;
            if (audio.spectrum) specS.set(audio.spectrum);
            EV.k.length = EV.s.length = EV.h.length = 0;
          }
          e.K = K * (0.85 + 0.48 * wDrop) * (1 - 0.72 * wBreak);
          e.bass = bassS; e.mid = midS; e.high = audio.high; e.kick = kickS.x; e.hat = hatE;
          e.drop = wDrop; e.brk = wBreak; e.bld = wBuild; e.bp = audio.beatPhase; e.spec = audio.spectrum ? specS : null;
          PLAYK = Math.min(1.5, K) * (0.62 + 1.05 * wDrop) * (1 - 0.9 * wBreak);

          // ---- the musical clock
          const bps = (audio.bpm > 0 ? audio.bpm : 100) / 60;
          MB += dt * bps;
          TRAV += ((dt * bps) / 32) * TAU * (0.85 + 0.8 * wDrop - 0.72 * wBreak);    // grand slow arcs in calm, lively in drop, quietest in break
          if (posedLanding) {
            MB = t * bps;
            TRAV = MB * TAU / 32;
            J.a.rate = 0;
            J.a.lt = landingBeat / 2 + t * 0.75;
            J.a.lb = landingBeat + MB;
            J.a.kicks = Math.floor(J.a.lb);
            J.a.snares = Math.floor(J.a.lb / 2);
            J.a.snAt = t - audio.beatPhase / bps;
          }
          const barEdge = audio.bpm > 0 ? audio.barPhase < lastPhase - 0.5 : Math.floor(MB / 4) !== Math.floor((MB - dt * bps) / 4);
          lastPhase = audio.barPhase;

          // ---- journey: a morph starts on a bar line, lasts whole bars and lands on a downbeat; a build
          // holds one in tension until the drop.
          let tr = J.tr;
          if (J.hold) {
            if (tr) {
              const p = tr.poseP;
              if (tr.held) {
                tr.mb = p * 32; tr.ten = 1 - Math.exp(-tr.mb / 14); tr.spin = p * 6 * tr.dir;
                tr.P = tr.Pc = 0.5 * (1 - Math.exp(-tr.mb / 8)); tr.wl = 0.9 * (1 - Math.exp(-tr.mb / 10));
              } else {
                tr.mb = p * tr.L; tr.P = tr.Pc = p; tr.wl = ease((p - 0.15) / 0.7);
                if (tr.kind === 'quarter') tr.steps = [1, 5, 9, 13].map((x) => (x * tr.L) / 16);
              }
              J.a.rate = J.b.rate = 0;
            }
          } else {
            if (tr) {
              tr.mb += dt * bps;
              if (tr.kind === 'quarter' && tr.steps.length < 4) {
                // a quarter of the world turns on a snare, once a bar (or on the off-beat if the snare does not come)
                const i = tr.steps.length, due = ((1 + 4 * i) * tr.L) / 16;
                if ((audio.snare.hit && tr.mb > due - 0.6 && (!i || tr.mb - tr.steps[i - 1] > 1.4)) || tr.mb >= due + 0.2) tr.steps.push(tr.mb);
              }
              if (tr.held) {
                tr.ten = 1 - Math.exp(-tr.mb / 14);
                if (tr.rel < 0) {
                  tr.spin += dt * (0.25 + 2.4 * tr.ten * tr.ten) * tr.dir;    // rotation accelerates through the build
                  tr.P = tr.Pc = 0.5 * (1 - Math.exp(-tr.mb / 8));
                  tr.wl = 0.9 * (1 - Math.exp(-tr.mb / 10));
                  if (audio.drop || secName === 'drop') release(tr, t, false, bps);         // slam home immediately on the drop frame
                  else if (secName !== 'build' || tr.mb >= 14) release(tr, t, true, bps);    // let the next chapter breathe during a long build
                }
                if (tr.rel >= 0) {
                  const rr = clamp((t - tr.rel) / tr.relDur), rc = clamp((t - tr.rel) / tr.tail);
                  tr.P = lerp(tr.pg0, 1, tr.relSlow ? ease(rr) : 1 - Math.pow(1 - rr, 2.5));
                  tr.Pc = lerp(tr.pg0, 1, tr.relSlow ? ease5(rc) : 1 - Math.pow(1 - rc, 2.2));
                  tr.wl = lerp(tr.wl0, 1, ease(rc));
                  if (rc >= 1) { finish(t); tr = null; }
                }
              } else {
                tr.P = tr.Pc = clamp(tr.mb / tr.L);
                tr.wl = ease((tr.P - 0.15) / 0.7);
                if (tr.mb >= tr.L) { finish(t); tr = null; }
              }
            }
            if (tr) { J.a.rate = 1 - ease(tr.mb / 0.5); J.b.rate = 0; }
            else {
              const a = J.a, pace = ctx.settings.pace || 1;
              if (a.ramp) { a.up += dt * bps; a.rate = ease(a.up / 2); if (a.up >= 2) a.ramp = false; }
              if (barEdge && !ho) a.bars++;
              if (!ho) a.age += dt;
              if (!suppressMorph) {
                const need = Math.max(1, Math.round(((secName === 'drop' ? 2 : secName === 'break' ? 2 : 3) * (home ? 2 : 1)) / pace));
                if (audio.drop && !home && a.age > 2) startMorph('drop', home, t);
                else if (secName === 'build' && !home) { if (barEdge && a.age > 1.2) startMorph('build', home, t); }
                else if (barEdge && a.bars >= need) startMorph(secName, home, t);
              }
              tr = J.tr;
              if (tr) J.b.rate = 0;
            }
          }
          for (const c of [J.a, J.b]) {
            if (!c) continue;
            c.lt += dt * c.rate * (0.75 + 0.55 * wDrop) * (1 - 0.62 * wBreak); c.lb += dt * bps * c.rate;
            if (audio.kick.hit && c.rate > 0.5) c.kicks++;
            if (audio.snare.hit && c.rate > 0.5 && t - c.snAt > 0.5) { c.snares++; c.snAt = t; }
          }

          // ---- one world, one camera
          const vrw = outFbo ? Math.min(rw, outW) : rw;
          const vrh = outFbo ? Math.min(rh, outH) : rh;
          for (const L of ALL) L.n = 0;
          look(J.a);
          MATS.set(J.a.mats, 0);
          let flatN = UP, skyRoll = 0, flatAmt = 0, expoBoost = 1;
          if (!tr) {
            emitChapter(J.a, SA, t);
            camOf(J.a, cam);
            const base = arriving ? { ...cam } : null;
            travel(cam, K);
            if (ho && ho.kind === '1to2' && ho.role === 'out') {
              // Dive into a glowing architectural lantern at centre while golden rim light intensifies.
              const hp = clamp(ho.p), dive = lerp(ease(hp), ease5(hp), 0.5), lensOpen = ease(clamp(hp / 0.30));
              cam.size *= lerp(1, 0.24, dive);
              cam.persp = lerp(cam.persp, 0.90, ease(hp));
              cam.elev = lerp(cam.elev, 0.12, ease(hp * 0.85));
              expoBoost = 1 + 0.30 * Math.sin(PI * hp);
              const fov = lerp(0.012, 1.0, clamp(cam.persp)), D = (cam.size * Math.max(1, 1.6 / (vrw / vrh))) / Math.tan(fov / 2);
              const el = clamp(cam.elev, -1.5, 1.52), dx = Math.cos(el) * Math.sin(cam.yaw), dy = Math.sin(el), dz = Math.cos(el) * Math.cos(cam.yaw);
              EYE[0] = cam.tx + dx * D; EYE[1] = cam.ty + dy * D; EYE[2] = cam.tz + dz * D; EYE[3] = -dx; EYE[4] = -dy; EYE[5] = -dz; EYE[6] = D; EYE[7] = 1;
              // Emit a glowing central lantern orb & luminous frame right at the dive target.
              if (lensOpen > 0.01) {
                SINK = SA; FAM = 0; ESC = 1;
                const lr = cam.size * 0.12 * lensOpen * (1 + 0.35 * ease(hp));
                E(BALL, cam.tx, cam.ty, cam.tz, lr, lr, lr, 6, (1.2 + 1.8 * hp) * lensOpen);
                rot(0, 1, 0, t * 0.65);
                E(ARCH, cam.tx, cam.ty, cam.tz, lr * 2.4, lr * 2.4, lr * 0.28, 6, (0.65 + 0.8 * hp) * lensOpen);
              }
            } else if (arriving) {
              const hp = clamp(ho.p);
              const settle = ease5(clamp((hp - 0.81) / 0.19));
              // The ink print and solid use this same camera. Bring back the orbit
              // after the pigment has reached the outer tower edges.
              for (const key of ['tx', 'ty', 'tz', 'yaw', 'elev', 'size', 'persp']) {
                cam[key] = lerp(base[key], cam[key], settle);
              }
            }
            lookMix(J.a.sky, J.a.sky, 0);
            resolvePlain(flatAmt);
          } else {
            look(J.b);
            MATS.set(J.b.mats, 24);
            emitChapter(J.a, SA, t);
            camOf(J.a, camA);
            emitChapter(J.b, SB, t);
            camOf(J.b, camB);
            if (tr.nA < 0 || (J.a.rate > 0 && (SA[0].n !== tr.nA || SB[0].n !== tr.nB))) prepare(tr);
            else frameOf(tr);
            frameCam(camB, tr);
            morphCam(tr, camA, camB, cam);
            travel(cam, K);
            lookMix(J.a.sky, J.b.sky, tr.wl);
            flatN = tr.n; skyRoll = tr.skyRoll;
            resolveMorph(tr);
          }
          renderWorld(cam, t, q, skyRoll, flatN, vrw, vrh, expoBoost, eclipse);

          // ---- post to output framebuffer (screen or offscreen handover FBO)
          gl.bindFramebuffer(gl.FRAMEBUFFER, outFbo);
          gl.viewport(0, 0, outW, outH);
          gl.useProgram(post.p);
          const u = post.u;
          gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, tA.texture); gl.uniform1i(u.uA, 0);
          gl.uniform2f(u.uUvScale, vrw / rw, vrh / rh);
          gl.uniform1f(u.uTime, t % 100);
          gl.uniform1f(u.uVig, home ? 1.1 : 0.75);
          gl.uniform1f(u.uLift, home ? 0 : Math.min(0.035, 0.035 * warp * warp * K));
          gl.uniform1f(u.uMatte, arriving ? 1 : 0);
          G.drawFullscreen();

          // ---- lyrics (full screen only, outside offscreen handover)
          if (!outFbo) {
            const L = ctx.lyrics;
            const lyricOn = !!(L && L.enabled && (mode === 'full' || mode === 'alone'));
            lyricsUpdate(t, audio, lyricOn);
            if (lyricOn) lyricsDraw(t);
          }
          if (arriving) {
            const aspect = vrw / vrh, horizon = .12 - (cam.elev - .5) * .45;
            const sunX = LK.sx - (cam.yaw + J.spin) * .6;
            return [.5 + sunX / aspect, .5 + horizon + LK.sy, LK.sr];
          }
        },

        dispose() {},
      };
    },
  };
})();
