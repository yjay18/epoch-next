/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
(function () {
  'use strict';
  const { TAU, clamp } = EpochViz.util;

  // The whole turntable is ray-cast analytically in one fragment shader: plinth plane,
  // platter cylinder with strobe dots, record disc with anisotropic groove sheen, label,
  // and a capsule tonearm with soft shadows. Dust motes are a second additive point pass.
  const SCENE_FS = `#version 300 es
precision highp float;
out vec4 o;
uniform vec2 u_res;
uniform vec3 u_cp, u_cf, u_cr, u_cu;
uniform float u_th;
uniform float u_rot, u_strobe, u_time;
uniform vec3 u_L, u_lc;
uniform float u_amb, u_glow, u_kick, u_hat, u_flash, u_wob, u_shadowOn, u_grain, u_dim, u_beam, u_rs, u_lamp;
uniform vec3 u_ringR, u_ringA;
uniform vec3 u_c0, u_c1, u_c2, u_bg;
uniform vec3 u_a0, u_a1, u_a2, u_a3, u_a4, u_a5, u_a6;
uniform sampler2D u_spec, u_label;

#define TAU 6.28318530718
const float ZPL = -0.02;
const float ZTOP = 0.085;
const float ZREC = 0.097;
const float RREC = 1.0;
const float RPL = 1.045;
const float RLAB = 0.335;

float h11(float p) { p = fract(p * 0.1031); p *= p + 33.33; p *= p + p; return fract(p); }
float h21(vec2 p) { vec3 p3 = fract(vec3(p.xyx) * 0.1031); p3 += dot(p3, p3.yzx + 33.33); return fract((p3.x + p3.y) * p3.z); }
float vn1(float x) { float i = floor(x), f = fract(x); f = f * f * (3.0 - 2.0 * f); return mix(h11(i), h11(i + 1.0), f); }
float vn2(vec2 p) {
  vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
  return mix(mix(h21(i), h21(i + vec2(1, 0)), f.x), mix(h21(i + vec2(0, 1)), h21(i + vec2(1, 1)), f.x), f.y);
}

// closest approach between a ray and a segment: (distance, ray t, segment s)
vec3 segRay(vec3 ro, vec3 rd, vec3 a, vec3 b) {
  vec3 ba = b - a, w0 = ro - a;
  float bb = dot(rd, ba), c = dot(ba, ba), d = dot(rd, w0), e = dot(ba, w0);
  float den = max(c - bb * bb, 1e-6);
  float s = clamp((e - bb * d) / den, 0.0, 1.0);
  vec3 q = a + s * ba;
  float t = max(dot(q - ro, rd), 0.0);
  return vec3(length(ro + rd * t - q), t, s);
}

float shadowSeg(vec3 x, vec3 l, vec3 a, vec3 b, float r) {
  vec3 h = segRay(x, l, a, b);
  float pen = r * 0.6 + h.y * 0.06;
  return smoothstep(r * 0.5, r * 0.5 + pen, h.x);
}

float armShadow(vec3 x, vec3 l) {
  if (u_shadowOn < 0.5) return 1.0;
  float s = shadowSeg(x, l, u_a0, u_a1, 0.026);
  s *= shadowSeg(x, l, u_a1, u_a2, 0.04);
  s *= shadowSeg(x, l, u_a3, u_a4, 0.085);
  s *= shadowSeg(x, l, u_a5, u_a6, 0.1);
  return s;
}

vec3 ramp(float e) {
  vec3 c = mix(u_c0, mix(u_c0, u_c1, 0.6), smoothstep(0.45, 0.9, e));
  return mix(c, u_c2, smoothstep(0.9, 1.1, e) * 0.4);
}

float beamMask(vec2 uv) {
  vec2 o0 = vec2(-0.15, 1.2);
  vec2 dir = normalize(vec2(0.62, -0.78));
  vec2 d = uv - o0;
  float along = dot(d, dir);
  float perp = abs(d.x * dir.y - d.y * dir.x);
  float w = 0.05 + 0.22 * along;
  return exp(-perp * perp / (w * w)) * smoothstep(0.05, 0.5, along) * (1.0 - smoothstep(1.1, 1.7, along));
}

// shading for a point on a horizontal surface (plinth / platter / record)
vec3 shadeRecord(vec3 X, vec3 V, float fw, out float onRec) {
  vec2 q = X.xy;
  float r = length(q);
  float th = atan(q.y, q.x);
  float lth = th - u_rot;
  vec3 Lw = normalize(u_L - X);
  float sh = armShadow(X, Lw);
  onRec = 1.0;
  vec3 col;
  if (r < RLAB) {
    // label (paper), rotating
    vec2 lq = vec2(cos(-u_rot) * q.x - sin(-u_rot) * q.y, sin(-u_rot) * q.x + cos(-u_rot) * q.y);
    vec3 alb = texture(u_label, lq / (2.0 * RLAB) + 0.5).rgb;
    float dif = max(Lw.z, 0.0);
    vec3 H = normalize(Lw + V);
    float spec = pow(max(H.z, 0.0), 40.0) * 0.08;
    col = alb * (u_amb * 0.9 + u_lc * dif * 0.75 * sh) + u_lc * spec * sh;
    // spindle
    float sp = 1.0 - smoothstep(0.016, 0.016 + fw * 1.5, r);
    vec3 chrome = vec3(0.35) + u_lc * pow(max(1.0 - r / 0.016, 0.0), 2.0) * 0.9;
    col = mix(col, chrome, sp);
    // glossy rim where label meets vinyl
    col *= 1.0 - (1.0 - smoothstep(0.0, fw * 2.0 + 0.002, RLAB - r)) * 0.6;
    return col;
  }
  // grooves
  float grooveZone = smoothstep(0.372, 0.378, r) * (1.0 - smoothstep(0.962, 0.968, r));
  float gaps = 0.0;
  gaps += 1.0 - smoothstep(0.003, 0.003 + fw * 1.5, abs(r - 0.47));
  gaps += 1.0 - smoothstep(0.003, 0.003 + fw * 1.5, abs(r - 0.58));
  gaps += 1.0 - smoothstep(0.003, 0.003 + fw * 1.5, abs(r - 0.71));
  gaps += 1.0 - smoothstep(0.003, 0.003 + fw * 1.5, abs(r - 0.84));
  gaps = min(gaps, 1.0) * grooveZone;
  float fine = vn1(r * 520.0);
  float fineAmt = 1.0 - smoothstep(0.0006, 0.003, fw);
  float coarse = vn1(r * 90.0) * 0.6 + vn1(r * 23.0) * 0.4;
  float gtex = mix(0.5, fine, fineAmt) * 0.6 + coarse * 0.4;

  // anisotropic sheen: tangent is circumferential; highlight follows the light, not the disc
  vec3 T = vec3(-sin(th), cos(th), 0.0);
  vec3 H = normalize(Lw + V + vec3(cos(u_rot), sin(u_rot), 0.0) * u_wob);
  float TH = dot(T, H);
  float s = sqrt(max(1.0 - TH * TH, 0.0));
  float sheen = pow(s, 320.0) * 1.15 + pow(s, 48.0) * 0.1 + pow(s, 8.0) * 0.02;
  float zone = mix(0.6, 1.0, grooveZone) * (0.35 + 1.1 * gtex * gtex);
  col = vec3(0.010, 0.010, 0.011) + u_amb * 0.03;
  col += u_lc * sheen * zone * (1.0 - gaps * 0.5) * sh;
  col += u_lc * pow(s, 900.0) * gaps * 2.0 * sh;
  // hat glitter: dust specks catching the light inside the sheen
  float g = h21(floor(vec2(lth * 400.0, r * 300.0)));
  col += u_lc * step(0.996, g) * u_hat * sheen * 6.0 * grooveZone;

  // spectrum light along the grooves (outer = bass)
  float bin = clamp((0.955 - r) / (0.955 - 0.38), 0.0, 1.0);
  float e = texture(u_spec, vec2(bin * 0.99 + 0.005, 0.5)).r;
  float lane = floor(r * 64.0);
  float lr = fract(r * 64.0);
  float laneMask = smoothstep(0.0, 0.18, lr) * (1.0 - smoothstep(0.62, 0.82, lr));
  float arcs = 0.5 + 0.5 * sin(lth * (2.0 + mod(lane, 3.0)) + h11(lane) * TAU);
  arcs = smoothstep(0.75 - e * 0.95, 1.0, arcs);
  float em = pow(e, 1.35) * (0.15 + 0.85 * arcs) * mix(1.0, laneMask, fineAmt * 0.7);
  em *= grooveZone * (1.0 - gaps) * u_glow * (1.0 + u_kick * 0.95);
  col += ramp(e) * em * 1.25;

  // the groove under the stylus glows
  col += u_c1 * exp(-pow((r - u_rs) / 0.004, 2.0)) * 0.25 * u_glow;

  // drop: light rings sweeping outward
  for (int i = 0; i < 3; i++) {
    float rr = u_ringR[i];
    col += mix(u_c1, u_c2, 0.35) * exp(-pow((r - rr) / 0.012, 2.0)) * u_ringA[i] * 0.9;
  }
  // edge bevel
  col += u_lc * (1.0 - smoothstep(0.0, 0.006 + fw, RREC - r)) * 0.12 * max(dot(normalize(vec3(q, 0.0)), Lw), 0.0);
  return col;
}

vec3 shadePlatter(vec3 X, vec3 V, float fw) {
  vec2 q = X.xy;
  float r = length(q);
  float th = atan(q.y, q.x);
  vec3 Lw = normalize(u_L - X);
  float sh = armShadow(X, Lw);
  vec3 T = vec3(-sin(th), cos(th), 0.0);
  vec3 H = normalize(Lw + V);
  float TH = dot(T, H);
  float s = sqrt(max(1.0 - TH * TH, 0.0));
  vec3 col = vec3(0.05, 0.05, 0.055) * (0.4 + u_amb) + u_lc * (pow(s, 60.0) * 0.25 + 0.04 * max(Lw.z, 0.0)) * sh;
  // strobe dots ring on the top rim
  float a = (th - u_strobe) * 90.0 / TAU;
  float cell = fract(a) - 0.5;
  float rr = (r - (RREC + RPL) * 0.5) / 0.012;
  float dd = length(vec2(cell * 0.75, rr * 0.5));
  float dot_ = 1.0 - smoothstep(0.18, 0.18 + fw * 40.0, dd);
  col = mix(col, u_c0 * (0.25 + u_lamp * 0.9), dot_ * 0.9);
  return col;
}

vec3 shadeSide(vec3 X, vec3 V, float fw) {
  vec2 n2 = normalize(X.xy);
  vec3 N = vec3(n2, 0.0);
  vec3 Lw = normalize(u_L - X);
  float th = atan(X.y, X.x);
  float dif = max(dot(N, Lw), 0.0);
  vec3 H = normalize(Lw + V);
  float spec = pow(max(dot(N, H), 0.0), 30.0);
  vec3 col = vec3(0.07, 0.07, 0.075) * (0.3 + dif * 0.6) + u_lc * spec * 0.25 + u_amb * 0.02;
  // four rows of strobe dots, lit by the strobe lamp in front
  float zr = (X.z - ZPL) / (ZTOP - ZPL);
  float row = floor(zr * 4.0);
  float zc = fract(zr * 4.0) - 0.5;
  float a = (th - u_strobe * (1.0 + row * 0.02)) * (90.0 + row * 6.0) / TAU;
  float cell = fract(a) - 0.5;
  float dd = length(vec2(cell, zc * 0.9));
  float dot_ = 1.0 - smoothstep(0.2, 0.2 + fw * 30.0, dd);
  float lampFacing = max(dot(N, normalize(vec3(-0.75, -0.66, 0.0))), 0.0);
  col = mix(col, u_c0 * (0.15 + u_lamp * lampFacing * 1.2), dot_ * step(0.5, zr * 4.0) * step(zr * 4.0, 3.5));
  // chamfered top edge
  col += u_lc * (1.0 - smoothstep(0.0, 0.01, ZTOP - X.z)) * 0.3 * dif;
  return col;
}

vec3 shadePlinth(vec3 X, vec3 V, float fw, vec2 uv) {
  vec3 Lw = normalize(u_L - X);
  float d = length(X.xy - vec2(0.1, 0.0));
  float pool = 1.0 / (1.0 + d * d * 0.9);
  float brush = vn2(vec2(X.x * 2.0, X.y * 220.0)) * 0.5 + vn2(vec2(X.x * 7.0, X.y * 600.0)) * 0.5;
  brush = mix(0.5, brush, 1.0 - smoothstep(0.001, 0.004, fw));
  vec3 base = u_bg * 1.4 + vec3(0.016, 0.015, 0.016);
  vec3 col = base * (0.55 + 0.6 * pool) * (0.9 + brush * 0.2);
  vec3 H = normalize(Lw + V);
  col += u_lc * pow(max(H.z, 0.0), 22.0) * 0.05 * (0.6 + brush * 0.8);
  col *= armShadow(X, Lw) * 0.45 + 0.55;
  // contact shadow under the platter
  float r = length(X.xy);
  col *= 0.35 + 0.65 * smoothstep(RPL - 0.02, RPL + 0.22, r);
  // tonearm base plate
  float bp = length(X.xy - u_a6.xy);
  float plate = 1.0 - smoothstep(0.2, 0.2 + fw * 1.5, bp);
  col = mix(col, vec3(0.08) + u_lc * 0.05 * pow(max(H.z, 0.0), 8.0), plate);
  col += u_c0 * (1.0 - smoothstep(0.0, fw * 2.0, abs(bp - 0.2))) * 0.18;
  // strobe lamp
  float lp = length(X.xy - vec2(-0.86, -0.82));
  col += u_c0 * (exp(-lp * lp * 900.0) * 1.4 + exp(-lp * lp * 30.0) * 0.12) * u_lamp;
  // drop rings keep travelling across the plinth
  for (int i = 0; i < 3; i++) {
    col += mix(u_c1, u_c2, 0.35) * exp(-pow((r - u_ringR[i]) / 0.03, 2.0)) * u_ringA[i] * 0.22;
  }
  return col;
}

// capsule over-composite with analytic coverage
void capsule(inout vec3 col, vec3 ro, vec3 rd, vec3 a, vec3 b, float rad, vec3 tint, float metal, float pxk) {
  vec3 h = segRay(ro, rd, a, b);
  float px = h.y * pxk;
  float cov = clamp((rad - h.x) / px + 0.5, 0.0, 1.0);
  if (cov <= 0.0) return;
  vec3 q = a + h.z * (b - a);
  vec3 P = ro + rd * h.y;
  float dd = min(h.x, rad * 0.999);
  vec3 N = normalize((P - q) - rd * sqrt(rad * rad - dd * dd));
  vec3 X = q + N * rad;
  vec3 Lw = normalize(u_L - X);
  vec3 V = -rd;
  float dif = max(dot(N, Lw), 0.0);
  vec3 H = normalize(Lw + V);
  float spec = pow(max(dot(N, H), 0.0), mix(20.0, 90.0, metal));
  // fake studio environment: bright softbox above, dark room
  vec3 R = reflect(rd, N);
  float env = smoothstep(0.2, 0.9, R.z) * 0.5 + exp(-pow((R.x + 0.5) * 3.0, 2.0)) * smoothstep(0.0, 0.5, R.z) * 0.6;
  vec3 c = tint * (u_amb * 0.6 + dif * 0.65) * u_lc;
  c += u_lc * spec * mix(0.25, 1.4, metal) + env * metal * u_lc * 0.55;
  col = mix(col, c, cov);
}

void main() {
  vec2 uv = gl_FragCoord.xy / u_res;
  vec2 sp = (gl_FragCoord.xy - 0.5 * u_res) / (0.5 * u_res.y);
  vec3 rd = normalize(u_cf + (sp.x * u_cr + sp.y * u_cu) * u_th);
  vec3 ro = u_cp;
  float pxk = 2.0 * u_th / u_res.y;
  vec3 V = -rd;
  vec3 col = u_bg;
  float onRec = 0.0;

  // nearest horizontal surfaces
  float tPl = (ZPL - ro.z) / rd.z;
  float tTop = (ZTOP - ro.z) / rd.z;
  float tRec = (ZREC - ro.z) / rd.z;
  vec3 Xrec = ro + rd * tRec;
  vec3 Xtop = ro + rd * tTop;
  float rRec = length(Xrec.xy);
  float rTop = length(Xtop.xy);

  // platter side (cylinder) intersection
  float b = dot(ro.xy, rd.xy);
  float a2 = dot(rd.xy, rd.xy);
  float c = dot(ro.xy, ro.xy) - RPL * RPL;
  float disc = b * b - a2 * c;
  float tSide = -1.0;
  if (disc > 0.0) {
    float t1 = (-b - sqrt(disc)) / a2;
    float z1 = ro.z + rd.z * t1;
    if (t1 > 0.0 && z1 > ZPL && z1 < ZTOP) tSide = t1;
  }

  // background plinth
  vec3 Xpl = ro + rd * tPl;
  float fwPl = tPl * pxk;
  col = shadePlinth(Xpl, V, fwPl, uv);

  if (tSide > 0.0) {
    vec3 Xs = ro + rd * tSide;
    col = shadeSide(Xs, V, tSide * pxk);
  }
  // platter top (antialiased rim)
  float fwT = tTop * pxk;
  float covT = clamp((RPL - rTop) / fwT + 0.5, 0.0, 1.0);
  if (covT > 0.0) col = mix(col, shadePlatter(Xtop, V, fwT), covT);
  // record
  float fwR = tRec * pxk;
  float covR = clamp((RREC - rRec) / fwR + 0.5, 0.0, 1.0);
  if (covR > 0.0) col = mix(col, shadeRecord(Xrec, V, fwR, onRec), covR);

  // tonearm: base pillar, counterweight, tube, headshell
  capsule(col, ro, rd, u_a5, u_a6, 0.1, vec3(0.16), 0.8, pxk);
  capsule(col, ro, rd, u_a3, u_a4, 0.085, vec3(0.1), 0.6, pxk);
  capsule(col, ro, rd, u_a0, u_a1, 0.026, vec3(0.7), 1.0, pxk);
  capsule(col, ro, rd, u_a1, u_a2, 0.04, vec3(0.06), 0.35, pxk);
  // orange cartridge accent
  vec3 m = mix(u_a1, u_a2, 0.55);
  capsule(col, ro, rd, m, mix(u_a1, u_a2, 0.85), 0.03, u_c0 * 1.6, 0.2, pxk);

  // rewind flash, light beam haze
  col += mix(u_c1, u_c2, 0.5) * u_flash * 0.28 * (0.4 + 0.6 * covR);
  col += u_lc * beamMask(vec2(uv.x * u_res.x / u_res.y, uv.y)) * 0.06 * u_beam;

  // grade: filmic shoulder, vignette, grain
  col = 1.0 - exp(-col * 1.35);
  vec2 vq = (uv - 0.5) * vec2(u_res.x / u_res.y, 1.0);
  col *= 1.0 - 0.5 * smoothstep(0.4, 1.1, length(vq));
  col *= u_dim;
  col += (h21(gl_FragCoord.xy + fract(u_time * 7.0) * 100.0) - 0.5) * u_grain;
  o = vec4(max(col, 0.0), 1.0);
}`;

  const DUST_VS = `#version 300 es
precision highp float;
uniform vec2 u_res;
uniform float u_time, u_amt, u_scale;
out float v_a;
out float v_soft;
float h11(float p) { p = fract(p * 0.1031); p *= p + 33.33; p *= p + p; return fract(p); }
float beamMask(vec2 uv) {
  vec2 o0 = vec2(-0.15, 1.2);
  vec2 dir = normalize(vec2(0.62, -0.78));
  vec2 d = uv - o0;
  float along = dot(d, dir);
  float perp = abs(d.x * dir.y - d.y * dir.x);
  float w = 0.05 + 0.22 * along;
  return exp(-perp * perp / (w * w)) * smoothstep(0.05, 0.5, along) * (1.0 - smoothstep(1.1, 1.7, along));
}
void main() {
  float i = float(gl_VertexID);
  float asp = u_res.x / u_res.y;
  vec2 dir = normalize(vec2(0.62, -0.78));
  vec2 nrm = vec2(-dir.y, dir.x);
  float along = fract(h11(i * 1.7) + u_time * (0.004 + 0.01 * h11(i * 3.1)));
  float across = (h11(i * 5.3) - 0.5) * (0.1 + 0.4 * along);
  vec2 p = vec2(-0.15, 1.2) + dir * (0.15 + along * 1.45) + nrm * across;
  p += vec2(sin(u_time * 0.31 + i), cos(u_time * 0.23 + i * 1.3)) * 0.02;
  float m = beamMask(p);
  float big = step(0.9, h11(i * 9.1));
  float tw = 0.55 + 0.45 * sin(u_time * (0.8 + h11(i) * 2.0) + i);
  v_a = m * tw * u_amt * mix(1.6, 0.18, big);
  v_soft = big;
  gl_PointSize = mix(1.5 + 2.5 * h11(i * 7.7), 10.0 + 10.0 * h11(i * 2.9), big) * u_scale;
  gl_Position = vec4(p.x / asp * 2.0 - 1.0, p.y * 2.0 - 1.0, 0.0, 1.0);
}`;

  const DUST_FS = `#version 300 es
precision highp float;
in float v_a;
in float v_soft;
uniform vec3 u_col;
out vec4 o;
void main() {
  vec2 d = gl_PointCoord - 0.5;
  float r = length(d) * 2.0;
  float a = mix(exp(-r * r * 4.0), (1.0 - smoothstep(0.7, 1.0, r)) * 0.8 + exp(-r * r * 3.0) * 0.2, v_soft);
  o = vec4(u_col * a * v_a, 0.0);
}`;

  function locs(gl, prog, names) {
    const L = {};
    for (const n of names) L[n] = gl.getUniformLocation(prog, n);
    return L;
  }

  function drawLabel(cv, pal) {
    const S = cv.width;
    const x = cv.getContext('2d');
    const R = S / 2;
    x.clearRect(0, 0, S, S);
    x.save();
    x.translate(R, R);
    const base = pal.colors[0];
    const ink = pal.id === 'mono' ? '#111' : '#140b05';
    x.fillStyle = base;
    x.beginPath();
    x.arc(0, 0, R, 0, TAU);
    x.fill();
    // paper shading and grain
    const g = x.createRadialGradient(-R * 0.3, -R * 0.4, R * 0.1, 0, 0, R);
    g.addColorStop(0, 'rgba(255,255,255,0.10)');
    g.addColorStop(1, 'rgba(0,0,0,0.16)');
    x.fillStyle = g;
    x.fillRect(-R, -R, S, S);
    const rng = EpochViz.util.createRng('vinyl-label');
    for (let i = 0; i < 2600; i++) {
      const a = rng() * TAU, rr = Math.sqrt(rng()) * R;
      x.fillStyle = rng() > 0.5 ? 'rgba(255,255,255,0.05)' : 'rgba(0,0,0,0.06)';
      x.fillRect(Math.cos(a) * rr, Math.sin(a) * rr, 1.5, 1.5);
    }
    // rings
    x.strokeStyle = 'rgba(0,0,0,0.35)';
    x.lineWidth = S * 0.004;
    x.beginPath(); x.arc(0, 0, R * 0.94, 0, TAU); x.stroke();
    x.lineWidth = S * 0.002;
    x.beginPath(); x.arc(0, 0, R * 0.9, 0, TAU); x.stroke();
    // Aperture E, centered above the spindle.
    x.save();
    x.translate(0, -R * 0.41);
    x.scale(R / 260, R / 260);
    x.translate(-64, -64);
    x.fillStyle = '#ecebe6';
    x.beginPath(); x.roundRect(2, 2, 124, 124, 28); x.fill();
    x.strokeStyle = '#09090a';
    x.lineWidth = 11;
    x.lineCap = 'round';
    x.beginPath();
    x.arc(64, 64, 32, -43 * Math.PI / 180, 43 * Math.PI / 180, true);
    x.moveTo(33, 64); x.lineTo(72.5, 64); x.stroke();
    x.fillStyle = '#ff6a2b';
    x.beginPath(); x.arc(96, 64, 6.5, 0, TAU); x.fill();
    x.restore();
    x.fillStyle = ink;
    x.textBaseline = 'middle';
    x.textAlign = 'center';
    x.font = `600 ${Math.round(R * 0.072)}px ui-monospace, Menlo, monospace`;
    x.fillText('SIDE A', 0, R * 0.2);
    x.font = `500 ${Math.round(R * 0.062)}px ui-monospace, Menlo, monospace`;
    x.fillText('night drive mix', 0, R * 0.33);
    x.fillText('33⅓ rpm · stereo', 0, R * 0.44);
    // rim text
    const rim = 'EPOCH RECORDS · HIGH FIDELITY · ℗ 2026 · ALL RIGHTS RESERVED · ';
    x.font = `500 ${Math.round(R * 0.05)}px ui-monospace, Menlo, monospace`;
    const step = TAU / rim.length;
    for (let i = 0; i < rim.length; i++) {
      x.save();
      x.rotate(-Math.PI / 2 + i * step);
      x.translate(0, -R * 0.83);
      x.fillText(rim[i], 0, 0);
      x.restore();
    }
    // centre hole
    x.globalCompositeOperation = 'destination-out';
    x.beginPath(); x.arc(0, 0, R * 0.055, 0, TAU); x.fill();
    x.restore();
  }

  EpochViz.register({
    id: 'vinyl',
    name: 'Vinyl',
    description: 'A turntable under a warm key light; the grooves glow as a spectrum and the drop scratches back.',
    kind: 'gl',
    accent: '255,106,26',
    settings: [
      { key: 'camera', label: 'Camera', type: 'select', options: ['top', 'three-quarter'], default: 'top' },
      { key: 'glow', label: 'Groove glow', type: 'range', min: 0, max: 1.6, step: 0.1, default: 1 },
      { key: 'dust', label: 'Dust in the light', type: 'toggle', default: true },
      { key: 'speed', label: 'Speed', type: 'select', options: ['33', '45'], default: '33' },
    ],
    create(ctx) {
      const G = ctx.gl;
      const gl = G.gl;
      const prog = G.createFullscreenProgram(SCENE_FS);
      const dustProg = G.createProgram(DUST_VS, DUST_FS);
      const U = locs(gl, prog, ['u_res', 'u_cp', 'u_cf', 'u_cr', 'u_cu', 'u_th', 'u_rot', 'u_strobe', 'u_time', 'u_L', 'u_lc',
        'u_amb', 'u_glow', 'u_kick', 'u_hat', 'u_flash', 'u_wob', 'u_shadowOn', 'u_grain', 'u_dim', 'u_beam', 'u_rs', 'u_lamp',
        'u_ringR', 'u_ringA', 'u_c0', 'u_c1', 'u_c2', 'u_bg', 'u_a0', 'u_a1', 'u_a2', 'u_a3', 'u_a4', 'u_a5', 'u_a6',
        'u_spec', 'u_label']);
      const UD = locs(gl, dustProg, ['u_res', 'u_time', 'u_amt', 'u_scale', 'u_col']);
      const dustVao = G.createVertexArray();

      // spectrum texture (128 x 1, R16F)
      const specTex = G.createTexture();
      const specArr = new Float32Array(128);
      gl.bindTexture(gl.TEXTURE_2D, specTex);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.R16F, 128, 1, 0, gl.RED, gl.FLOAT, specArr);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      gl.bindTexture(gl.TEXTURE_2D, null);

      const labelCv = ctx.createCanvas(1024, 1024);
      let labelTex = null;
      let palId = '';
      const c0 = new Float32Array(3), c1 = new Float32Array(3), c2 = new Float32Array(3), cbg = new Float32Array(3);
      function setRgb(d, rgb) { d[0] = rgb[0] / 255; d[1] = rgb[1] / 255; d[2] = rgb[2] / 255; }
      function syncPalette() {
        const pal = ctx.palette;
        if (pal.id === palId) return;
        palId = pal.id;
        setRgb(c0, pal.rgb[0]);
        setRgb(c1, pal.rgb[1]);
        setRgb(c2, pal.id === 'dot' ? [255, 236, 214] : pal.rgb[2]);
        setRgb(cbg, pal.bgRgb);
        drawLabel(labelCv, pal);
        if (labelTex) labelTex.update(labelCv);
        else labelTex = G.createTextureFromCanvas(labelCv, { flipY: true });
      }

      // state
      let W = 0, H = 0, first = true;
      let rot = 0, omega = 0, strobe = 0, camT = 0;
      let sec = '', secAge = 0, tension = 0, glowLvl = 0.8, light = 1, warm = 0, kickE = 0, hatE = 0;
      let scratch = -1, flash = 0, wob = 0;
      const ringR = new Float32Array(3), ringA = new Float32Array(3);
      let ringT = -1;
      const cp = new Float32Array(3), cf = new Float32Array(3), cr = new Float32Array(3), cu = new Float32Array(3);
      const lc = new Float32Array(3);
      const arm = new Float32Array(21);
      let rs = 0.95;

      function camera(mode, three) {
        // framing per placement; elevation eases between top-down and three-quarter
        const mini = mode === 'mini' || ctx.quality === 'tile';
        const home = mode === 'home';
        const e = camT * camT * (3 - 2 * camT);
        const tx = (mini ? 0.12 : home ? 0.32 : 0.2) + 0.12 * e;
        const ty = mini ? 0.02 : home ? 0.05 : 0.04;
        const el = (Math.PI / 2) * (1 - e) + 0.62 * e;
        const az = -Math.PI / 2 - 0.2 * e;
        const d = 6 - 1.4 * e;
        const viewH = (mini ? 2.35 : home ? 2.85 : 2.55) * (1 - 0.06 * e);
        const ce = Math.cos(el), se = Math.sin(el);
        const fx = -ce * Math.cos(az), fy = -ce * Math.sin(az), fz = -se;
        cp[0] = tx - fx * d; cp[1] = ty - fy * d - 0.15 * e; cp[2] = 0.05 - fz * d;
        cf[0] = fx; cf[1] = fy; cf[2] = fz;
        cr[0] = -Math.sin(az); cr[1] = Math.cos(az); cr[2] = 0;
        // up = right x forward
        cu[0] = cr[1] * cf[2] - cr[2] * cf[1];
        cu[1] = cr[2] * cf[0] - cr[0] * cf[2];
        cu[2] = cr[0] * cf[1] - cr[1] * cf[0];
        return (viewH * 0.5) / d;
      }

      function setArm(stylusR, lift) {
        const P0x = 1.3, P0y = 0.8, L = 1.62, zArm = 0.25;
        const d0 = Math.hypot(P0x, P0y);
        const ca = clamp((d0 * d0 + L * L - stylusR * stylusR) / (2 * d0 * L), -1, 1);
        const phi = Math.atan2(-P0y, -P0x) + Math.acos(ca);
        const dx = Math.cos(phi), dy = Math.sin(phi);
        const Sx = P0x + dx * L, Sy = P0y + dy * L;
        const off = 0.42, Lh = 0.26;
        const Ex = Sx - Lh * Math.cos(phi + off), Ey = Sy - Lh * Math.sin(phi + off);
        const zS = 0.097 + 0.035 + lift;
        // a0 pivot top, a1 elbow, a2 stylus, a3/a4 counterweight, a5/a6 pillar (a6 at plinth)
        arm[0] = P0x; arm[1] = P0y; arm[2] = zArm;
        arm[3] = Ex; arm[4] = Ey; arm[5] = 0.165 + lift;
        arm[6] = Sx; arm[7] = Sy; arm[8] = zS;
        arm[9] = P0x - dx * 0.14; arm[10] = P0y - dy * 0.14; arm[11] = zArm;
        arm[12] = P0x - dx * 0.32; arm[13] = P0y - dy * 0.32; arm[14] = zArm;
        arm[15] = P0x; arm[16] = P0y; arm[17] = zArm - 0.02;
        arm[18] = P0x; arm[19] = P0y; arm[20] = -0.02;
      }

      return {
        resize(w, h) {
          W = w; H = h;
        },

        frame(audio, t, dt) {
          syncPalette();
          const K = ctx.intensity;
          const S = ctx.settings;
          const mode = ctx.mode;
          const q = ctx.quality;
          const home = mode === 'home';
          const small = q === 'mini' || q === 'tile';
          const sdt = first ? 100 : dt;

          const s = audio.section;
          if (s !== sec) { sec = s; secAge = 0; }
          secAge += dt;
          const tT = s === 'build' ? clamp(0.3 + secAge / 9 + (audio.air - 0.3)) : 0;
          tension += (tT - tension) * Math.min(1, sdt * 1.2);

          // spin: nominal speed, build speeds up slightly, drop scratches back
          const w0 = ((S.speed === '45' ? 45 : 33.333) / 60) * TAU;
          let wT = w0 * (1 + tension * 0.07);
          if (audio.drop) { scratch = 0; flash = 0; ringT = -1; }
          if (scratch >= 0) {
            scratch += dt;
            if (scratch < 0.28) wT = -w0 * 2.6;
            else if (scratch < 0.42) wT = w0 * 1.6;
            else scratch = -1;
            if (scratch > 0.26 && scratch < 0.3 && flash < 0.5 && ringT < 0) { flash = 1; ringT = 0; }
          }
          const acc = scratch >= 0 ? 30 : 4;
          omega += (wT - omega) * Math.min(1, (first ? 100 : dt) * acc);
          if (first) omega = wT;
          rot += omega * dt;
          // strobe dots appear still at the nominal speed and drift otherwise
          strobe += (omega - w0) * dt;
          flash = Math.max(0, flash - dt * 3.2);

          // drop rings
          if (ringT >= 0) {
            ringT += dt;
            for (let i = 0; i < 3; i++) {
              const lt = ringT - i * 0.22;
              ringR[i] = lt > 0 ? 0.34 + lt * (1.1 + i * 0.15) : -1;
              ringA[i] = lt > 0 ? Math.max(0, 1 - lt / 1.9) * (home ? 0.4 : 1) : 0;
            }
            if (ringT > 2.6) ringT = -1;
          } else {
            ringA[0] = ringA[1] = ringA[2] = 0;
          }

          // light: warm key, breathes crisply on the kick & snare, dims in the break
          const lightT = (s === 'break' ? 0.48 : s === 'drop' ? 1.12 : s === 'build' ? 0.92 + tension * 0.2 : 0.88) * (home ? 0.8 : 1);
          light += (lightT - light) * Math.min(1, sdt * 2.0);
          const warmT = s === 'break' ? 1 : 0;
          warm += (warmT - warm) * Math.min(1, sdt * 1.2);
          if (audio.kick.hit) kickE = Math.max(kickE, 0.55 + 0.55 * audio.kick.strength);
          kickE *= Math.exp(-dt * 8.5);
          if (audio.hat.hit) hatE = Math.max(hatE, 0.55 + 0.65 * audio.hat.strength);
          hatE *= Math.exp(-dt * 12);
          // Snare sends a crisp subtle pulse ring out from the stylus groove
          if (audio.snare.hit && ringT < 0) {
            ringR[2] = rs;
            ringA[2] = (0.45 + 0.35 * audio.snare.strength) * (home ? 0.45 : 1);
          }
          if (ringT < 0 && ringA[2] > 0.005) {
            ringR[2] += dt * 1.3;
            ringA[2] *= Math.exp(-dt * 4.5);
          }
          const glowSet = S.glow !== undefined ? +S.glow : 1;
          const glowT = (s === 'break' ? 0.45 : s === 'drop' ? 1.35 : s === 'build' ? 0.85 + tension * 0.55 : 0.88) * glowSet * K * (home ? 0.78 : 1);
          glowLvl += (glowT - glowLvl) * Math.min(1, sdt * 4);
          wob = (audio.bass * 0.06 + kickE * 0.045) * K * (home ? 0.6 : 1);

          const li = light * (1 + kickE * 0.24 + audio.bass * 0.12);
          lc[0] = li * (1.0);
          lc[1] = li * (0.93 - warm * 0.2);
          lc[2] = li * (0.84 - warm * 0.42);

          // snappy spectrum smoothing into the groove texture (fast attack, crisp rhythmic decay)
          const spec = audio.spectrum;
          for (let i = 0; i < 128; i++) {
            const v = spec[i];
            specArr[i] += (v - specArr[i]) * Math.min(1, sdt * (v > specArr[i] ? 36 : 11));
          }
          gl.bindTexture(gl.TEXTURE_2D, specTex);
          gl.texSubImage2D(gl.TEXTURE_2D, 0, 0, 0, 128, 1, gl.RED, gl.FLOAT, specArr);

          // tonearm follows progress through the track
          const progress = audio.progress !== undefined ? clamp(audio.progress) : ((t + 20) / 300) % 1;
          rs = 0.94 - progress * 0.52;
          setArm(rs, 0);

          const wantThree = S.camera === 'three-quarter' ? 1 : 0;
          camT += (wantThree - camT) * Math.min(1, sdt * 2.5);
          if (Math.abs(wantThree - camT) < 0.001) camT = wantThree;
          const th = camera(mode, wantThree);

          // light orbits slowly so the groove sheen turns
          const la = 2.35 + Math.sin(t * 0.07) * 0.5 + t * 0.02;

          gl.bindFramebuffer(gl.FRAMEBUFFER, null);
          gl.viewport(0, 0, W, H);
          gl.useProgram(prog);
          gl.uniform2f(U.u_res, W, H);
          gl.uniform3fv(U.u_cp, cp);
          gl.uniform3fv(U.u_cf, cf);
          gl.uniform3fv(U.u_cr, cr);
          gl.uniform3fv(U.u_cu, cu);
          gl.uniform1f(U.u_th, th);
          gl.uniform1f(U.u_rot, rot % TAU);
          gl.uniform1f(U.u_strobe, strobe % TAU);
          gl.uniform1f(U.u_time, t);
          gl.uniform3f(U.u_L, Math.cos(la) * 2.2, Math.sin(la) * 2.2, 2.6);
          gl.uniform3fv(U.u_lc, lc);
          gl.uniform1f(U.u_amb, 0.22 + 0.1 * (1 - warm));
          gl.uniform1f(U.u_glow, glowLvl);
          gl.uniform1f(U.u_kick, kickE * (home ? 0.4 : 1));
          gl.uniform1f(U.u_hat, hatE * (home ? 0.3 : 1));
          gl.uniform1f(U.u_flash, flash * flash * (home ? 0.3 : 1));
          gl.uniform1f(U.u_wob, wob);
          gl.uniform1f(U.u_shadowOn, small ? 0 : 1);
          gl.uniform1f(U.u_grain, q === 'full' ? 0.012 : 0);
          gl.uniform1f(U.u_dim, home ? 0.62 : 1);
          gl.uniform1f(U.u_beam, small ? 0 : (0.7 + warm * 0.8));
          gl.uniform1f(U.u_rs, rs);
          gl.uniform1f(U.u_lamp, 0.30 + 0.95 * Math.max(kickE, audio.pulse * 0.75));
          gl.uniform3fv(U.u_ringR, ringR);
          gl.uniform3fv(U.u_ringA, ringA);
          gl.uniform3fv(U.u_c0, c0);
          gl.uniform3fv(U.u_c1, c1);
          gl.uniform3fv(U.u_c2, c2);
          gl.uniform3fv(U.u_bg, cbg);
          gl.uniform3f(U.u_a0, arm[0], arm[1], arm[2]);
          gl.uniform3f(U.u_a1, arm[3], arm[4], arm[5]);
          gl.uniform3f(U.u_a2, arm[6], arm[7], arm[8]);
          gl.uniform3f(U.u_a3, arm[9], arm[10], arm[11]);
          gl.uniform3f(U.u_a4, arm[12], arm[13], arm[14]);
          gl.uniform3f(U.u_a5, arm[15], arm[16], arm[17]);
          gl.uniform3f(U.u_a6, arm[18], arm[19], arm[20]);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, specTex);
          gl.uniform1i(U.u_spec, 0);
          gl.activeTexture(gl.TEXTURE1);
          gl.bindTexture(gl.TEXTURE_2D, labelTex.texture);
          gl.uniform1i(U.u_label, 1);
          G.drawFullscreen();

          // dust motes drifting through the light beam
          const nDust = S.dust === false || q === 'mini' ? 0 : q === 'tile' ? 24 : home ? 60 : 110;
          if (nDust) {
            gl.enable(gl.BLEND);
            gl.blendFunc(gl.ONE, gl.ONE);
            gl.useProgram(dustProg);
            gl.uniform2f(UD.u_res, W, H);
            gl.uniform1f(UD.u_time, t * (home ? 0.6 : 1));
            gl.uniform1f(UD.u_amt, (0.55 + warm * 0.5) * light * (home ? 0.6 : 1));
            gl.uniform1f(UD.u_scale, H / 900);
            gl.uniform3f(UD.u_col, lc[0], lc[1] * 0.95, lc[2] * 0.85);
            gl.bindVertexArray(dustVao);
            gl.drawArrays(gl.POINTS, 0, nDust);
            gl.bindVertexArray(null);
            gl.disable(gl.BLEND);
          }
          first = false;
        },

        dispose() {
          if (labelTex) labelTex.dispose();
          labelTex = null;
        },
      };
    },
  });
})();
