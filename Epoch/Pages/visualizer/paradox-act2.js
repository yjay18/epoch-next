/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Paradox II — the second act: where part one is built from matte blocks in daylight, this act has no
 * objects at all. Everything is one distance field made of light, raymarched in a single pass, and the
 * journey is that field transforming:
 *
 *   knot   a trefoil rope of braided light strands that unbraids on every kick;
 *   vault  an endless minimal-surface cathedral of glass, refracting with dispersion, veins of light inside;
 *   fold   an inversion fractal city whose folds open on the downbeat and tighten through a build;
 *   well   a black lens that bends every ray: accretion ring, gyroscope rings and the stars curl around it;
 *   tide   a luminous sea that curls up over the camera into a ring, water running up the walls;
 *   drift  weightless glass lanterns linked by glowing constellation threads whose cores answer the hats.
 *
 * Worlds never cut: behind a front that travels through space the old field thins away while the new one
 * grows through it, and every transition has its own geometric mechanism: the rope opens into the vault's
 * ribs and is flown through; the glass vault cracks along the fractal's planes and crystallizes into fold;
 * the fractal is eaten from the black lens outwards; the rings fall flat into the rising sea; the ring sea
 * unrolls away from under the lanterns; the lanterns swirl into the braided rope and stretch into strands.
 * Every world has its own build tension and drop burst, and a drop launches the next morph from that momentum.
 *
 * Sharpness stack: analytic pixel-cone anti-aliasing for thin glowing strands/rings/threads and fractal
 * seams, Halton sub-pixel ray jitter resolved through a 1920x1080 reprojected temporal super-resolution
 * pass (Catmull-Rom history + YCoCg variance clipping in reversible HDR space), two bloom levels, and an
 * edge-aware RCAS composite with tone mapping.
 *
 * `pose()` on the instance is a screenshot hook (hidden shots harness only).
 */
(function () {
  'use strict';
  const { clamp, lerp } = EpochViz.util;
  const TAU = Math.PI * 2;
  const ease = (x) => { x = clamp(x); return x * x * (3 - 2 * x); };
  const sstep = (a, b, x) => ease((x - a) / (b - a));

  const HEAD = '#version 300 es\nprecision highp float;\nin vec2 v_uv;\nout vec4 o;\n';

  // Halton(2, 3) 8-point sub-pixel jitter sequence (deterministic, centred on 0).
  const HALTON = [
    [0.0, 0.0], [-0.25, -0.166667], [0.25, 0.166667], [-0.375, -0.388889],
    [0.125, -0.055556], [-0.125, 0.277778], [0.375, -0.277778], [-0.4375, 0.055556],
  ];

  const SCENE = HEAD + `
uniform vec2 uRes, uJit;
uniform float uTime, uFov, uFar, uBubble, uSeed, uDispBoost;
uniform vec3 uRo;
uniform mat3 uCam;
uniform int uA, uB, uSteps, uHits, uIter, uUnion, uExit;
uniform float uK, uBulge, uWarp, uHaze, uMinStep;
uniform vec4 uFront;      // xyz centre, w radius (negative: the far field changes first)
uniform vec3 uPal[5];
uniform vec3 uBg;
uniform vec4 uAud;        // kick, snare, hat, bass
uniform vec4 uMood;       // energy, tension, shock radius, shock strength
uniform vec4 uSun;        // xyz direction, w strength
uniform mat3 uSilkR;
uniform vec3 uSilkP;
uniform vec4 uSilk;       // flow, spread, filament radius, pulse phase
uniform vec4 uSilk2;      // thickness, glow, ring radius, beadMix (1=lantern beads, 0=continuous rope)
uniform vec4 uVault;      // gyroid mix, shell thickness, vein phase, vein glow
uniform vec4 uFold;       // inversion strength, seam glow, seam phase, drop boost
uniform vec3 uFoldO;
uniform vec4 uHole;       // xyz centre, w radius
uniform vec4 uWell;       // lens strength, disc brightness, disc phase, ring scale
uniform vec3 uDiscN, uDiscU, uRingC;
uniform mat3 uRingR[3];
uniform vec4 uTide;       // level, curvature, wave height, glow
uniform vec4 uRip[4];     // s, z, age, strength
uniform vec4 uDrift;      // rise, pulse phase, radius scale, glow
uniform vec4 uDrift2;     // thread phase, hat phase, drop burst, knot pull

const float TAU = 6.28318530718;
mat2 rot(float a) { float c = cos(a), s = sin(a); return mat2(c, -s, s, c); }
float hash1(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
vec3 hash3(vec3 p) { return vec3(hash1(p), hash1(p + 7.31), hash1(p + 19.17)); }
float smin(float a, float b, float k) { float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0); return mix(b, a, h) - k * h * (1.0 - h); }

// A closed loop through the four accent colours (slot 2 is the light).
vec3 palc(float x) {
  x = fract(x) * 4.0;
  int i = int(x);
  vec3 a = i == 0 ? uPal[0] : i == 1 ? uPal[1] : i == 2 ? uPal[3] : uPal[4];
  vec3 b = i == 0 ? uPal[1] : i == 1 ? uPal[3] : i == 2 ? uPal[4] : uPal[0];
  float f = fract(x);
  return mix(a, b, f * f * (3.0 - 2.0 * f));
}

float gK, gPix;
vec3 gRd;
bool gShade;

// ---------------------------------------------------------------- the six fields
// Each returns a distance, a volumetric glow density (e) and a surface colour with one spare value (m).
float wSilk(vec3 p, out vec3 e, out vec4 m) {
  vec3 q = uSilkR * (p - uSilkP);
  float bead = uSilk2.w;
  float ringR = uSilk2.z + 1.4 * bead * bead;
  float spr = uSilk.y + 1.35 * bead * bead;
  vec2 cs = vec2(length(q.xy) - ringR, q.z);
  e = vec3(0.0); m = vec4(0.0);
  float maxR = spr + uSilk.z + mix(uSilk2.x, 0.2, bead);
  float bound = length(cs) - maxR;
  if (bound > 0.55) return bound * 0.85;
  float a = atan(q.y, q.x);
  cs = rot(a * (2.0 / 3.0) + uSilk.x) * cs;
  float sec = TAU / 3.0;
  float an = atan(cs.y, cs.x);
  float id1 = floor(an / sec + 0.5);
  an -= id1 * sec;
  vec2 pt = length(cs) * vec2(cos(an), sin(an)) - vec2(spr, 0.0);
  pt = rot(a * 5.0 - uSilk.x * 2.0) * pt;
  float sec2 = TAU / 4.0;
  float an2 = atan(pt.y, pt.x);
  float id2 = floor(an2 / sec2 + 0.5);
  an2 -= id2 * sec2;
  vec2 pf = length(pt) * vec2(cos(an2), sin(an2)) - vec2(uSilk.z, 0.0);
  float pfLen = length(pf);
  float d = pfLen - uSilk2.x;
  float beadCore = 0.0;
  if (bead > 0.001) {
    // Lanterns threaded along the trefoil braid: spherical beads that elongate and fuse into silk strands.
    float bPh = fract((a / TAU) * 7.0 - uSilk.x * 0.35 + id2 * 0.25 + id1 * 0.333) - 0.5;
    float bArc = abs(bPh) * (TAU * ringR / 7.0);
    float stretch = mix(0.22, 1.0, bead * bead);
    float bRad = mix(uSilk2.x * 1.1, 0.17, bead * bead);
    float dBead = length(vec2(pfLen, bArc * stretch)) - bRad;
    float dThread = pfLen - mix(uSilk2.x, 0.011, bead);
    d = smin(dThread, dBead, 0.045 * (1.0 - 0.5 * bead));
    beadCore = smoothstep(bRad * 1.15, 0.0, length(vec2(pfLen, bArc * stretch))) * bead;
  }
  if (gShade && d < 0.38) {
    float u = a / TAU;
    float pulse = pow(0.5 + 0.5 * cos(TAU * (u * 3.0 - uSilk.w)), 14.0);
    vec3 c = palc(u + id2 * 0.25 + uTime * 0.02);
    c = mix(c, uPal[2], 0.25 + 0.6 * max(pulse, beadCore * 0.85));
    float rEff = max(0.032, gPix * 1.05);
    float g = uSilk2.y * (0.55 + 4.0 * pulse + 1.8 * beadCore);
    e = c * g / (1.0 + (d * d) / (rEff * rEff));
    m = vec4(c * (1.05 + 3.0 * pulse + 1.6 * beadCore), 0.0);
  }
  return d * 0.62;
}

float wVault(vec3 p, out vec3 e, out vec4 m) {
  const vec3 S = vec3(1.3, 0.9, 1.3);
  vec3 q = p * S, sn = sin(q), cs = cos(q);
  float f = mix(cs.x + cs.y + cs.z, dot(sn, cs.yzx), uVault.x) - 0.32;
  vec3 g = mix(-sn, cs * cs.yzx - sn.zxy * sn, uVault.x) * S;
  float d = min((abs(f) - uVault.y) / max(length(g), 0.45) * 0.82, 0.95);
  e = vec3(0.0); m = vec4(0.0);
  if (gShade && d < 0.035) {
    float vein = pow(0.5 + 0.5 * cos(q.z * 0.8 + q.y * 0.55 * sin(q.x) - uVault.z * 2.0), 22.0);
    vec3 c = palc(q.y * 0.11 + q.z * 0.05 + uTime * 0.015);
    e = c * vein * uVault.w * smoothstep(0.025, -0.02, d);
    float ribW = max(0.04, gPix * 18.0);
    float rib = pow(0.5 + 0.5 * cos(q.y * 15.0 + f * 9.0), mix(36.0, 12.0, clamp(ribW, 0.0, 1.0)));
    m = vec4(c * 0.035 + mix(c, uPal[2], 0.5) * (vein * 0.35 + rib * (0.18 + vein * 1.5) * uVault.w), 0.0);
  }
  return d;
}

float wFold(vec3 p, out vec3 e, out vec4 m) {
  vec3 q = p * 0.5 + uFoldO;
  float sc = 1.0, trap = 10.0, trapX = 10.0, trapZ = 10.0;
  for (int i = 0; i < uIter; i++) {
    q = -1.0 + 2.0 * fract(0.5 * q + 0.5);
    float r2 = dot(q, q);
    trap = min(trap, r2);
    trapX = min(trapX, abs(q.x));
    trapZ = min(trapZ, abs(q.z));
    float k = uFold.x / max(r2, 0.08);
    q *= k; sc *= k;
  }
  float d = 0.5 * abs(q.y) / sc;
  e = vec3(0.0); m = vec4(0.0);
  if (gShade && d < 0.26) {
    // Crisp, scale-filtered architectural veins along the fold meridians (no noisy speckle, no bullseye rings).
    float fw = max(0.016, gPix * sc * 0.75);
    float fade = smoothstep(0.35, 0.03, fw);
    float sx = smoothstep(fw * 1.35, fw * 0.18, trapX) * fade;
    float sz = smoothstep(fw * 1.25, fw * 0.18, trapZ) * fade;
    float wave = 0.38 + 0.62 * pow(0.5 + 0.5 * cos(trap * 6.5 - uFold.z * 1.5), 3.0);
    vec3 cMain = mix(uPal[0], uPal[2], 0.3 + 0.55 * wave);
    vec3 cCross = mix(uPal[3], uPal[1], clamp(trap * 0.85, 0.0, 1.0));
    vec3 glow = cMain * sx * wave + cCross * sz * 0.62 * (0.4 + 0.6 * wave + 0.6 * uAud.y + 0.7 * uFold.w);
    float rEff = max(0.032, gPix * 1.25);
    e = glow * uFold.y * 0.42 / (1.0 + (d * d) / (rEff * rEff));
    // Store raw trap in m.a for subtle surface toning and ceiling/floor diamond coffers.
    m = vec4(glow * uFold.y * (1.2 + 0.5 * uFold.w), clamp(trap, 0.0, 1.5));
  }
  return d;
}

float wWell(vec3 p, out vec3 e, out vec4 m) {
  vec3 q = p - uRingC;
  e = vec3(0.0); m = vec4(0.0);
  float maxRing = (2.7 + 2.5) * uWell.w + 0.15;
  float bnd = length(q) - maxRing;
  if (bnd > 0.5) return bnd * 0.9;
  float d = 10.0;
  float rEff = max(0.03, gPix * 1.15);
  float gBright = clamp(uWell.y * 0.95, 0.45, 1.8);
  for (int i = 0; i < 3; i++) {
    vec3 r = uRingR[i] * q;
    float R = (2.7 + 1.25 * float(i)) * uWell.w;
    float di = length(vec2(length(r.xz) - R, r.y)) - 0.026;
    if (di < 0.42) {
      float a = atan(r.z, r.x) / TAU;
      float pulse = pow(0.5 + 0.5 * cos(TAU * (a * 2.0 + uSilk.w * 0.5 + float(i) * 0.33)), 10.0);
      vec3 c = mix(palc(float(i) * 0.27 + a * 0.5), uPal[2], 0.32 + 0.58 * pulse);
      e += c * gBright * (0.48 + 2.8 * pulse) / (1.0 + (di * di) / (rEff * rEff));
      if (di < d) m = vec4(c * gBright * (1.05 + 2.8 * pulse), 0.0);
    }
    d = min(d, di);
  }
  return d * 0.85;
}

float wTide(vec3 p, out vec3 e, out vec4 m) {
  float yy = p.y - uTide.x, k = uTide.y, x = p.x;
  float h = (2.0 * yy - k * (x * x + yy * yy)) / (1.0 + sqrt(k * k * x * x + (1.0 - k * yy) * (1.0 - k * yy)));
  float th = atan(k * x, 1.0 - k * yy);
  float s = k > 1e-4 ? th / k : x;
  vec2 w = vec2(s, p.z);
  float t = uTime;
  float w1 = sin(w.x * 0.55 + w.y * 0.38 + t * 1.1);
  float w2 = sin(-w.x * 0.83 + w.y * 0.71 + t * 1.5 + w1 * 0.9);
  float crest = 1.0 - abs(sin(w.x * 0.9 - w.y * 1.25 + t * 1.3 + w2 * 0.7));
  float fine = 0.5 * (sin(w.x * 3.1 + w.y * 2.3 - t * 2.4 + w2 * 2.0) + sin(-w.x * 1.7 + w.y * 4.1 + t * 1.9 + w1 * 1.6));
  float wave = w1 * 0.42 + w2 * 0.3 + crest * crest * 0.5 + fine * 0.07;
  float rg = 0.0;
  if (h - wave * uTide.z < 1.2) for (int i = 0; i < 4; i++) {
    float r = length(w - uRip[i].xy), age = uRip[i].z;
    float ring = exp(-pow((r - age * 5.0) * 3.2, 2.0)) * uRip[i].w * exp(-age * 1.25);
    rg += ring;
  }
  wave += rg * 0.32;
  float zen = 1.0 - smoothstep(2.2, 2.95, abs(th));
  wave *= uTide.z * zen;
  float d = (h - wave) * 0.58;
  e = vec3(0.0); m = vec4(0.0);
  if (d > 0.6) return d;
  float lum = pow(crest, 8.0) * (0.1 + 0.5 * smoothstep(0.0, 0.6, w2)) + rg * 1.2 + max(fine, 0.0) * crest * uAud.z * 1.3;
  lum *= zen;
  vec3 c = mix(uPal[1], uPal[4], 0.5 + 0.5 * sin(w.x * 0.3 + w.y * 0.17)) * lum * uTide.w + uPal[2] * rg * rg * 0.35 * uTide.w;
  e = c * 0.13 / (1.0 + d * d * 55.0);
  m = vec4(c + uPal[3] * 0.012, 0.0);
  return d;
}

// Helper for Drift: returns (local offset inside cell, active radius; <=0 means empty cell).
vec4 driftCell(vec3 cell, out vec3 h) {
  h = fract(hash1(cell) * vec3(1.0, 57.0, 113.0));
  if (length(cell.xy) < 0.85) return vec4(0.0);
  // Subtle arch bias: denser around the surrounding celestial nave.
  float nave = abs(length(cell.xy) - 2.2);
  float thresh = mix(0.32, 0.48, smoothstep(0.0, 3.0, nave));
  if (h.x < thresh) return vec4(0.0);
  vec3 off = (h - 0.5) * 1.45 + 0.24 * sin(uDrift.x * (0.45 + h.yzx) + h * TAU);
  float beat = pow(0.5 + 0.5 * cos(TAU * (uDrift.y - length(cell) * 0.13)), 6.0);
  float r = mix(0.28, 0.88, h.z * h.z) * uDrift.z * (1.0 + 0.12 * beat);
  return vec4(off, r);
}

float wDrift(vec3 p, out vec3 e, out vec4 m) {
  e = vec3(0.0); m = vec4(0.0);
  if (uDrift.z < 0.01) return 10.0;
  vec3 q = p;
  float pull = uDrift2.w;
  if (pull > 0.001) {
    vec3 rel = q - uSilkP;
    float rxy = length(rel.xy);
    rel.xy = rot(pull * pull * (2.6 / (1.0 + 0.16 * rxy))) * rel.xy;
    rel.xy *= 1.0 + 0.28 * pull * smoothstep(2.0, 9.0, rxy);
    q = uSilkP + rel;
  }
  const float C = 5.4;
  vec3 cell = floor(q / C + 0.5);
  vec3 f = q - cell * C;
  float edge = (0.5 * C - max(abs(f.x), max(abs(f.y), abs(f.z)))) + 0.2;

  vec3 h;
  vec4 node = driftCell(cell, h);
  if (node.w <= 0.0) return edge;
  vec3 off = node.xyz;
  float r = node.w;
  vec3 dv = f - off;
  float l = length(dv);
  float dOrb = l - r;
  if (!gShade) return min(dOrb, edge);

  if (dOrb < 0.14) {
    vec3 c = palc(h.y + cell.z * 0.07);
    float beat = pow(0.5 + 0.5 * cos(TAU * (uDrift.y - length(cell) * 0.13)), 6.0);
    float hatSlot = fract(h.x * 11.7 + h.y * 5.3);
    float hatSpark = pow(max(0.0, cos(TAU * (hatSlot - uDrift2.y))), 8.0) * uAud.z * 6.5 + uDrift2.z * 4.0;
    float core = l / max(r * 0.25, 0.05);
    vec3 ax = normalize(h - 0.5 + vec3(0.02, 0.35, -0.02));
    float eq = abs(dot(dv, ax)) / max(r, 0.05);
    float haloRing = exp(-eq * eq * 55.0) * smoothstep(0.62, 0.98, l / max(r, 0.05)) * smoothstep(1.12, 0.98, l / max(r, 0.05));
    vec3 coreCol = mix(c, uPal[2], 0.42 + 0.52 * clamp(hatSpark * 0.25, 0.0, 1.0));
    e += coreCol * uDrift.w * (1.1 + 4.2 * beat + hatSpark) / (1.0 + core * core * core * core) / max(r, 0.2);
    e += mix(c, uPal[2], 0.5) * haloRing * uDrift.w * (1.2 + hatSpark * 0.45);
    m = vec4(c * 0.06 + mix(c, uPal[2], 0.65) * haloRing * (0.65 + hatSpark * 0.25), 0.0);
  }
  // Analytic ray-to-segment gossamer light thread to dominant-axis neighbor (pure crisp starlight, zero smoky sheath).
  float d = min(dOrb, edge);
  float threadFade = (1.0 - smoothstep(0.28, 0.68, pull)) * smoothstep(0.28, 0.85, uDrift.z);
  if (dOrb > 0.02 && threadFade > 0.01) {
    vec3 af = abs(f);
    vec3 stepV = af.x >= af.y && af.x >= af.z ? vec3(f.x >= 0.0 ? 1.0 : -1.0, 0.0, 0.0)
               : af.y >= af.z                 ? vec3(0.0, f.y >= 0.0 ? 1.0 : -1.0, 0.0)
                                              : vec3(0.0, 0.0, f.z >= 0.0 ? 1.0 : -1.0);
    vec3 nc = cell + stepV, nh;
    vec4 nb = driftCell(nc, nh);
    if (nb.w > 0.0) {
      float lh = hash1(min(cell, nc) * 1.37 + max(cell, nc) * 2.91);
      float form = clamp(smoothstep(0.18, 0.85, 0.5 + 0.5 * sin(lh * TAU + uDrift.x * 0.32)) + uDrift2.z * 0.85 + pull * 0.4, 0.0, 1.0) * threadFade;
      if (lh > 0.22 && form > 0.05) {
        vec3 ab = (nb.xyz + stepV * C) - off;
        float ab2 = dot(ab, ab), ra = dot(gRd, ab);
        float tSeg = clamp((dot(dv, ab) - dot(dv, gRd) * ra) / max(ab2 - ra * ra, 1e-3), 0.0, 1.0);
        vec3 sp = off + ab * tSeg;
        float sRay = dot(sp - f, gRd);
        if (sRay > 0.0 && sRay <= d) {
          float dRay = length((f + gRd * sRay) - sp);
          float rEff = max(0.016, gPix * 0.92);
          float endFade = smoothstep(0.0, 0.14, tSeg) * smoothstep(1.0, 0.86, tSeg);
          float core = exp(-(dRay * dRay) / (rEff * rEff * 1.35)) * endFade;
          if (core > 0.005) {
            float travel = pow(0.5 + 0.5 * cos(TAU * (tSeg - uDrift2.x * 0.45 + lh)), 10.0);
            float hatPulse = pow(max(0.0, cos(TAU * (lh - uDrift2.y))), 6.0) * uAud.z;
            vec3 tc = mix(palc(lh + 0.15), uPal[2], 0.45 + 0.5 * max(travel, hatPulse));
            float br = form * uDrift.w * (1.2 + 3.6 * travel * (0.45 + uAud.z * 1.8) + 4.2 * hatPulse + 3.5 * uDrift2.z + 1.8 * pull);
            e += tc * br * core / max(d, 0.16);
          }
        }
      }
    }
  }
  return d;
}

float mapW(int w, vec3 p, out vec3 e, out vec4 m) {
  if (w == 0) return wSilk(p, e, m);
  if (w == 1) return wVault(p, e, m);
  if (w == 2) return wFold(p, e, m);
  if (w == 3) return wWell(p, e, m);
  if (w == 4) return wTide(p, e, m);
  return wDrift(p, e, m);
}
// transparency, reflection, index of refraction, diffuse
vec4 matW(int w) {
  if (w == 1) return vec4(0.95, 0.72, 1.16, 0.0);
  if (w == 2) return vec4(0.0, 0.58, 1.0, 1.0);
  if (w == 4) return vec4(0.0, 1.0, 1.33, 0.0);
  if (w == 5) return vec4(0.88, 1.0, 1.32, 0.0);
  return vec4(0.0, 0.12, 1.0, 0.0);
}

float map(vec3 p, out vec3 e, out vec4 m) {
  gK = 0.0;
  if (uK <= 0.0) {
    float d = mapW(uA, p, e, m);
    return max(d, uBubble - length(p - uRo));
  }
  float d, kl;
  vec3 e2; vec4 m2;
  if (uUnion == 1) {
    d = mapW(uA, p, e, m);
    float d2 = mapW(uB, p, e2, m2);
    e += e2;
    if (d2 < d) { d = d2; m = m2; gK = 1.0; }
  } else if (uA == 1 && uB == 2) {
    // Vault -> Fold: smooth glass cracks along the fractal's exact planes and crystallizes into Fold.
    float ph = clamp(length(p - uRo) / abs(uFront.w), 0.0, 1.0);
    kl = clamp((uK * 1.45 - ph) / 0.45, 0.0, 1.0);
    kl = kl * kl * (3.0 - 2.0 * kl);
    vec3 fq = p * 0.5 + uFoldO;
    vec3 fc = -1.0 + 2.0 * fract(0.5 * fq + 0.5);
    float planeD = min(min(abs(fc.x), abs(fc.y)), abs(fc.z));
    float sphD = abs(length(fc) - sqrt(max(uFold.x, 0.2)));
    float crackD = min(planeD, sphD * 0.75);
    float facetAmt = smoothstep(0.0, 0.55, kl) * (1.0 - smoothstep(0.75, 1.0, kl));
    vec3 pV = p + 0.11 * facetAmt * sin(fc * 3.14159265);
    float dV = 4.0, dF = 4.0;
    e = vec3(0.0); e2 = vec3(0.0); m = vec4(0.0); m2 = vec4(0.0);
    if (kl < 0.88) {
      dV = wVault(pV, e, m);
      float crackLine = smoothstep(0.052 + 0.03 * kl, 0.003, crackD) * smoothstep(0.0, 0.22, kl) * (1.0 - smoothstep(0.68, 0.92, kl));
      vec3 cCol = mix(uPal[0], uPal[2], 0.48 + 0.42 * crackLine);
      if (abs(dV) < 0.22) {
        float onShell = smoothstep(0.22, 0.0, abs(dV));
        e += cCol * crackLine * onShell * 0.95;
        m.rgb += cCol * crackLine * (1.55 + 1.2 * uAud.x);
      }
      // Split the glass open along the fracture planes, then retract shards as the fractal takes over.
      float gap = smoothstep(0.18, 0.78, kl) * 0.42;
      dV = max(dV, gap - crackD) + 0.65 * smoothstep(0.62, 0.92, kl);
    }
    if (kl > 0.14) {
      dF = wFold(p, e2, m2);
      // Crystallize Fold directly out of the cracked glass ribs first, then expand to fill space.
      float grow = smoothstep(0.76, 0.16, kl);
      float nearGlass = kl < 0.85 ? smoothstep(0.0, 0.55, abs(dV)) : 0.0;
      dF += grow * (0.22 + 0.55 * nearGlass);
      float edgeCrys = smoothstep(0.08, 0.0, abs(dF)) * 4.0 * kl * (1.0 - kl);
      e2 += mix(uPal[1], uPal[2], 0.5) * edgeCrys * 0.9;
    }
    e = e * (1.0 - smoothstep(0.6, 0.95, kl)) + e2 * smoothstep(0.14, 0.45, kl);
    if (dF < dV) { d = dF; m = m2; gK = mix(0.65, 1.0, smoothstep(0.25, 0.75, kl)); }
    else { d = dV; gK = 0.0; }
    d *= 1.0 - 0.18 * 4.0 * kl * (1.0 - kl);
  } else {
    float ph = sqrt(clamp(length(p - uFront.xyz) / abs(uFront.w), 0.0, 1.0));
    if (uFront.w < 0.0) ph = 1.0 - ph;
    kl = clamp((uK * 1.4 - ph) / 0.4, 0.0, 1.0);
    kl = kl * kl * (3.0 - 2.0 * kl);
    float melt = 4.0 * kl * (1.0 - kl);
    vec3 pw = p + uWarp * melt * sin(p.yzx * 0.9 + uTime * 0.7 + sin(p.zxy * 0.6));
    float d1 = 4.0, d2 = 4.0;
    e = vec3(0.0); e2 = vec3(0.0); m = vec4(0.0);
    if (kl < 0.72) d1 = mapW(uA, pw, e, m);
    if (kl > 0.12) d2 = mapW(uB, pw, e2, m2);
    vec3 gc = mix(uPal[1], uPal[0], kl) * 0.85 + uPal[2] * 0.15;
    e = e * (1.0 - kl) + e2 * kl + gc * uBulge * melt * ((1.0 - kl) / (1.0 + d1 * d1 * 500.0) + kl / (1.0 + d2 * d2 * 500.0));
    d1 += 0.8 * smoothstep(0.3, 0.7, kl);
    d2 += 0.8 * smoothstep(0.7, 0.3, kl);
    if (d2 < d1) { d = d2; m = m2; gK = 1.0; } else d = d1;
    d *= 1.0 - 0.3 * melt;
  }
  return max(d, uBubble - length(p - uRo));
}

vec3 normalAt(vec3 p) {
  vec3 e; vec4 m;
  gShade = false;
  vec2 h = vec2(1.0, -1.0) * 0.0025;
  vec3 n = normalize(h.xyy * map(p + h.xyy, e, m) + h.yyx * map(p + h.yyx, e, m) + h.yxy * map(p + h.yxy, e, m) + h.xxx * map(p + h.xxx, e, m));
  gShade = true;
  return n;
}

vec3 sky(vec3 rd, float starK, float lightK) {
  vec3 c = uBg * 0.25;
  float n = sin(rd.x * 2.1 + 0.3) * sin(rd.y * 2.7 + 1.3 + uTime * 0.03) * sin(rd.z * 1.9 - 0.7);
  float n2 = sin(rd.x * 4.3 + 2.0 - uTime * 0.02) * sin(rd.y * 3.1 - 0.4) * sin(rd.z * 5.3 + 1.1);
  c += uPal[4] * 0.026 * smoothstep(-0.2, 1.0, n) + uPal[3] * 0.018 * smoothstep(0.0, 1.0, n2);
  vec3 l = uPal[0] * 2.0 * pow(max(dot(rd, vec3(0.27, 0.53, 0.8)), 0.0), 50.0);
  l += uPal[1] * 1.7 * pow(max(dot(rd, vec3(-0.78, 0.2, 0.59)), 0.0), 60.0);
  l += uPal[4] * 1.8 * pow(max(dot(rd, vec3(0.5, -0.62, -0.6)), 0.0), 36.0);
  l += uPal[3] * 1.4 * pow(max(dot(rd, vec3(-0.45, -0.5, 0.74)), 0.0), 50.0);
  l += uPal[2] * 3.2 * pow(max(dot(rd, vec3(-0.3, 0.8, -0.52)), 0.0), 110.0);
  l += uPal[4] * 0.42 * smoothstep(0.35, 1.0, rd.y) + uPal[3] * 0.32 * smoothstep(0.4, 1.0, -rd.y);
  l += uPal[1] * 0.35 * pow(max(rd.z, 0.0), 3.0) + uPal[4] * 0.38 * pow(max(-rd.z, 0.0), 2.0);
  l += uPal[2] * 0.48 * pow(1.0 - abs(rd.y), 12.0);
  c += l * lightK;
  float sd = max(dot(rd, uSun.xyz), 0.0);
  c += uSun.w * (uPal[2] * pow(sd, 260.0) * 1.6 + uPal[0] * pow(sd, 30.0) * 0.1);
  vec3 q = rd * 70.0, id = floor(q);
  float h = hash1(id);
  if (starK > 0.0 && h > 0.9) {
    float s = smoothstep(0.16, 0.0, length(fract(q) - 0.5 + (hash3(id + 3.0) - 0.5) * 0.6));
    c += s * s * mix(uPal[2], palc(h * 9.0), 0.35) * (h - 0.9) * 22.0 * starK;
  }
  return c;
}

void main() {
  vec2 jUv = v_uv + uJit / uRes;
  vec2 uv = (jUv * 2.0 - 1.0) * vec2(uRes.x / uRes.y, 1.0);
  vec3 rd = normalize(uCam * vec3(uv, uFov));
  gRd = rd;
  gShade = true;
  float pxCone = 2.0 / (uRes.y * uFov);
  float jit = hash1(vec3(gl_FragCoord.xy, uSeed));
  vec3 p = uRo + rd * jit * 0.09;
  vec3 col = vec3(0.0), thr = vec3(1.0), disp = vec3(0.0), halo = vec3(0.0);
  float tt = 0.0, side = 1.0, firstT = uFar;
  int hits = 0;
  bool open = true;
  // Cool-balanced atmospheric haze prevents Fold from turning muddy brown.
  vec3 hazeCol = (uA == 2 || (uK > 0.2 && uB == 2)) ? mix(uBg * 0.4 + uPal[4] * 0.65, uPal[1] * 0.35, 0.25) : (uPal[4] * 0.45 + uPal[3] * 0.35 + uPal[0] * 0.2);
  vec3 haze = hazeCol * uHaze * (0.45 + 0.55 * uMood.x);
  float stepK = uK > 0.0 && uUnion == 0 ? 0.78 : 0.92;

  for (int i = 0; i < uSteps; i++) {
    gPix = max(0.002, tt * pxCone);
    vec3 e; vec4 m;
    float d = map(p, e, m) * side;
    float kl = gK;
    vec4 mt = uK > 0.0 ? mix(matW(uA), matW(uB), kl) : matW(uA);
    bool isThin = side > 0.0 && mt.x < 0.05 && mt.w < 0.05 && mt.y < 0.2;
    float eps = max(0.0015, tt * pxCone * 0.45);

    // Analytic sub-pixel cone coverage for thin glowing strands & rings (Knot, Well): eliminates stair-stepping.
    if (isThin && d < gPix * 0.95) {
      float cov = smoothstep(gPix * 0.95, -gPix * 0.2, d);
      if (cov > 0.01) {
        if (cov > 0.22 && firstT >= uFar * 0.98) firstT = tt;
        float shock = exp(-pow((length(p - uRo) - uMood.z) * 0.6, 2.0)) * uMood.w;
        col += thr * m.rgb * (1.0 + shock * 2.5) * cov;
        thr *= (1.0 - cov * 0.94);
        if (max(thr.r, max(thr.g, thr.b)) < 0.025) { open = false; break; }
      }
      float adv = max(gPix * 0.75, 0.022);
      tt += adv;
      p += rd * adv;
      if (tt > uFar) break;
      continue;
    }

    if (d < eps) {
      p += rd * d;
      p += rd * map(p, e, m) * side;
      vec3 n = normalAt(p) * side;
      n = dot(n, rd) > 0.0 ? -n : n;
      if (side > 0.0) {
        if (firstT >= uFar * 0.98) firstT = tt;
        float cosv = max(dot(-rd, n), 0.0);
        float f0 = mt.z > 1.01 ? 0.05 : 0.04;
        float fr = (f0 + (1.0 - f0) * pow(1.0 - cosv, 5.0)) * mt.y;
        float shock = exp(-pow((length(p - uRo) - uMood.z) * 0.6, 2.0)) * uMood.w;
        vec3 surf = m.rgb * (1.0 + shock * 2.8);
        if (mt.x > 0.5) surf += palc(dot(p, vec3(0.05, 0.11, 0.07)) + uTime * 0.01) * pow(1.0 - cosv, 3.0) * 0.22;
        if (mt.w > 0.0) {
          vec3 pe; vec4 pm;
          gShade = false;
          float ao = clamp(map(p + n * 0.14, pe, pm) / 0.14, 0.0, 1.0);
          gShade = true;
          // Smooth sculpted jewel-obsidian architecture (no spotted trap rings; glowing diamond coffers on ceiling/floor).
          float elev = 0.5 + 0.5 * sin(p.y * 0.85 + p.z * 0.22);
          float tSub = clamp(m.a * 0.65, 0.0, 1.0);
          vec3 jewelA = mix(uPal[3], uPal[4], 0.52);
          vec3 jewelB = mix(uPal[4], uPal[1], 0.35);
          vec3 alb = uBg * 0.3 + mix(jewelA * 0.15, jewelB * 0.24, 0.55 * elev + 0.45 * tSub);
          vec3 L1 = normalize(vec3(0.35, 0.78, 0.52));
          vec3 L2 = normalize(vec3(-0.62, -0.45, -0.64));
          vec3 L3 = normalize(vec3(-0.76, 0.24, 0.60));
          vec3 lit = (0.30 + 0.16 * uFold.w) * cosv * mix(uPal[2], uPal[1], 0.35)
                   + mix(uPal[2], uPal[1], 0.32) * 1.55 * max(dot(n, L1), 0.0)
                   + uPal[3] * 1.35 * max(dot(n, L2), 0.0)
                   + uPal[4] * 1.25 * max(dot(n, L3), 0.0);
          float spec = pow(max(dot(n, normalize(L1 - rd)), 0.0), 48.0);
          float spec2 = pow(max(dot(n, normalize(L3 - rd)), 0.0), 28.0);
          // Crisp glowing diamond inlays exclusively on flat ceiling/floor vaults (abs(n.y) > 0.78).
          float isFloor = smoothstep(0.76, 0.92, abs(n.y));
          float diamond = isFloor * smoothstep(0.036, 0.0, abs(fract(m.a * 2.2) - 0.5) - 0.008);
          surf += mt.w * alb * lit * (0.24 + 0.76 * ao * ao) * (1.0 + shock * 1.8);
          surf += mt.w * (uPal[2] * spec * 0.78 + uPal[0] * spec2 * 0.48) * (0.35 + 0.65 * ao);
          surf += mt.w * mix(uPal[0], uPal[2], 0.45) * diamond * (0.85 + 0.65 * uFold.y) * (0.5 + 0.5 * ao);
          surf += mt.w * mix(uPal[0], uPal[1], 0.45) * 0.78 * pow(1.0 - cosv, 3.0) * (0.35 + 0.65 * ao);
          fr *= 0.36 + 0.54 * ao;
        }
        float refK = mt.z > 1.3 && mt.x < 0.5 ? 0.08 : mt.w > 0.5 ? 0.45 : mt.x > 0.5 ? 0.65 : 1.0;
        col += thr * (surf * (1.0 - mt.x * 0.5) + sky(reflect(rd, n), 0.3, refK) * fr);
        thr *= mt.x * (1.0 - fr);
        hits++;
        if (mt.x < 0.03) { open = false; break; }
        if (hits >= uHits) { thr *= 0.3; break; }
      } else if (uExit == 0) {
        side = 1.0;
        p += rd * 0.07;
        tt += 0.07;
        continue;
      }
      float ior = max(mt.z, 1.0001);
      vec3 r2 = refract(rd, n, side > 0.0 ? 1.0 / ior : ior);
      if (dot(r2, r2) < 0.5) {
        rd = reflect(rd, n);
        p += n * eps * 3.0;
      } else {
        disp += (r2 - rd) * side;
        rd = r2;
        p -= n * eps * 3.0;
        side = -side;
      }
      gRd = rd;
      continue;
    }

    float dt = max(d * stepK, (side < 0.0 ? 0.022 : 0.0045) + uMinStep * tt);
    if (side < 0.0) thr *= exp(-dt * 0.78 * (1.0 - palc(dot(p, vec3(0.05, 0.11, 0.07)) + uTime * 0.01)));
    if (uHole.w > 0.0) {
      vec3 hv = p - uHole.xyz;
      float hr = length(hv);
      if (hr < uHole.w) { firstT = min(firstT, tt); open = false; break; }
      dt = min(dt, 0.055 + 0.24 * (hr - uHole.w));
      float hgt = dot(hv, uDiscN);
      vec3 pr = hv - hgt * uDiscN;
      float r = length(pr) / uHole.w;
      if (uWell.y > 0.0 && r < 7.5 && abs(hgt) < 1.8 * uHole.w) {
        dt = min(dt, 0.042 * uHole.w + abs(hgt) * 0.52);
        float band = smoothstep(1.55, 2.3, r) * smoothstep(7.2, 3.2, r);
        float thick = 0.072 * uHole.w * (0.6 + 0.25 * r);
        float dens = band * exp(-hgt * hgt / (thick * thick));
        if (dens > 0.001) {
          if (dens > 0.08 && firstT >= uFar * 0.98) firstT = tt;
          vec3 dv = cross(uDiscN, uDiscU);
          float phi = atan(dot(pr, dv), dot(pr, uDiscU));
          float swirl = 0.5 + 0.5 * sin(phi * 3.0 + log(r) * 9.0 - uWell.z * 2.0);
          float streak = 0.55 + 0.45 * sin(r * 14.0 + sin(phi * 2.0 - uWell.z) * 3.0 + phi * 5.0 - uWell.z * 3.0);
          float wave = pow(0.5 + 0.5 * cos(TAU * (r * 0.22 - uSilk.w)), 8.0);
          vec3 dc = mix(uPal[2] * 2.5, uPal[0] * 1.5, smoothstep(1.6, 3.4, r));
          dc = mix(dc, uPal[3], smoothstep(3.0, 6.5, r));
          float dop = 1.0 + 0.55 * sin(phi + 0.6);
          col += thr * dc * dens * (0.3 + 0.7 * swirl * streak + 1.5 * wave * uAud.x) * dop * uWell.y * dt * 0.45 / uHole.w;
        }
      }
      float ph = abs(hr - 1.55 * uHole.w) / uHole.w;
      halo += thr * uPal[2] * uWell.y * 0.02 * dt / (0.01 + ph * ph * 6.0) / uHole.w;
      rd = normalize(rd - hv * (uWell.x * dt / (hr * hr * hr)));
      gRd = rd;
    }
    float shock = exp(-pow((length(p - uRo) - uMood.z) * 0.6, 2.0)) * uMood.w;
    col += thr * (e * (1.0 + shock * 2.8) + haze) * dt;
    thr *= exp(-0.028 * dt);
    if (max(thr.r, max(thr.g, thr.b)) < 0.02) { open = false; break; }
    tt += dt;
    p += rd * dt;
    if (tt > uFar) break;
  }
  if (open) {
    vec3 s;
    float dl = dot(disp, disp);
    if (dl > 1e-4) {
      vec3 dd = disp * (0.07 * uDispBoost);
      s = vec3(sky(normalize(rd - dd), 0.0, 0.7).r, sky(rd, 0.0, 0.7).g, sky(normalize(rd + dd), 0.0, 0.7).b);
    } else s = sky(rd, 1.0, 0.04);
    col += thr * s + halo;
  }
  o = vec4(clamp(col, vec3(0.0), vec3(48.0)), clamp(firstT, 0.05, uFar));
}`;

  // Temporal Super-Resolution resolve pass: reprojects history via exact 3D camera + depth,
  // samples history with 5-tap Catmull-Rom, and clips in reversible HDR YCoCg space to avoid ghosting.
  const TAA = HEAD + `
uniform sampler2D uCur, uHist;
uniform vec2 uRtTexel, uScale, uMaxUv, uJit, uRes, uHistTexel;
uniform vec3 uRo, uPrevRo;
uniform mat3 uCam, uPrevCam;
uniform float uFov, uPrevFov, uBlend;

vec3 toYCoCg(vec3 c) {
  return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}
vec3 fromYCoCg(vec3 c) {
  float t = c.x - c.z;
  return max(vec3(t + c.y, c.x + c.z, t - c.y), vec3(0.0));
}
vec3 compHDR(vec3 c) { return c / (1.0 + max(c.r, max(c.g, c.b))); }
vec3 invHDR(vec3 c) { return c / max(1.0 - max(c.r, max(c.g, c.b)), 0.02); }

vec3 sampleCatmullRom(sampler2D tex, vec2 uv, vec2 texel) {
  vec2 pos = uv / texel;
  vec2 center = floor(pos - 0.5) + 0.5;
  vec2 f = pos - center;
  vec2 f2 = f * f, f3 = f2 * f;
  vec2 w0 = f2 - 0.5 * (f3 + f);
  vec2 w1 = 1.5 * f3 - 2.5 * f2 + 1.0;
  vec2 w3 = 0.5 * (f3 - f2);
  vec2 w2 = 1.0 - w0 - w1 - w3;
  vec2 w12 = w1 + w2;
  vec2 tc0 = (center - 1.0) * texel;
  vec2 tc12 = (center + w2 / max(w12, vec2(1e-4))) * texel;
  vec2 tc3 = (center + 2.0) * texel;
  vec3 res = texture(tex, vec2(tc12.x, tc0.y)).rgb * (w12.x * w0.y)
           + texture(tex, vec2(tc0.x, tc12.y)).rgb * (w0.x * w12.y)
           + texture(tex, vec2(tc12.x, tc12.y)).rgb * (w12.x * w12.y)
           + texture(tex, vec2(tc3.x, tc12.y)).rgb * (w3.x * w12.y)
           + texture(tex, vec2(tc12.x, tc3.y)).rgb * (w12.x * w3.y);
  float wSum = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
  return max(res / max(wSum, 1e-4), vec3(0.0));
}

void main() {
  vec2 cUv = clamp((v_uv - uJit) * uScale, uRtTexel * 0.5, uMaxUv);
  vec4 c0 = texture(uCur, cUv);
  if (uBlend >= 0.99) {
    o = vec4(clamp(c0.rgb, vec3(0.0), vec3(48.0)), 1.0);
    return;
  }
  // 5-tap cross neighborhood stats in compressed HDR YCoCg space + closest foreground depth.
  vec3 y0 = toYCoCg(compHDR(max(c0.rgb, vec3(0.0))));
  vec4 sN = texture(uCur, clamp(cUv + vec2(0.0, -uRtTexel.y), uRtTexel * 0.5, uMaxUv));
  vec4 sS = texture(uCur, clamp(cUv + vec2(0.0,  uRtTexel.y), uRtTexel * 0.5, uMaxUv));
  vec4 sW = texture(uCur, clamp(cUv + vec2(-uRtTexel.x, 0.0), uRtTexel * 0.5, uMaxUv));
  vec4 sE = texture(uCur, clamp(cUv + vec2( uRtTexel.x, 0.0), uRtTexel * 0.5, uMaxUv));
  float minD = min(c0.a, min(min(sN.a, sS.a), min(sW.a, sE.a)));
  vec3 yN = toYCoCg(compHDR(max(sN.rgb, vec3(0.0))));
  vec3 yS = toYCoCg(compHDR(max(sS.rgb, vec3(0.0))));
  vec3 yW = toYCoCg(compHDR(max(sW.rgb, vec3(0.0))));
  vec3 yE = toYCoCg(compHDR(max(sE.rgb, vec3(0.0))));
  vec3 mu = (y0 + yN + yS + yW + yE) * 0.2;
  vec3 m2 = (y0 * y0 + yN * yN + yS * yS + yW * yW + yE * yE) * 0.2;
  vec3 sigma = sqrt(max(m2 - mu * mu, vec3(0.0)));
  vec3 boxMin = mu - 1.25 * sigma;
  vec3 boxMax = mu + 1.25 * sigma;

  // Reproject world point at closest depth into previous frame camera.
  float asp = uRes.x / uRes.y;
  vec2 sc = (v_uv * 2.0 - 1.0) * vec2(asp, 1.0);
  vec3 rd = normalize(uCam * vec3(sc, uFov));
  vec3 P = uRo + rd * minD;
  vec3 pq = transpose(uPrevCam) * (P - uPrevRo);
  vec2 prevUv = ((pq.xy / max(pq.z, 0.02)) * uPrevFov / vec2(asp, 1.0)) * 0.5 + 0.5;

  vec3 curC = compHDR(max(c0.rgb, vec3(0.0)));
  if (pq.z <= 0.02 || any(lessThan(prevUv, vec2(0.001))) || any(greaterThan(prevUv, vec2(0.999)))) {
    o = vec4(clamp(c0.rgb, vec3(0.0), vec3(48.0)), 1.0);
    return;
  }
  vec3 histRaw = sampleCatmullRom(uHist, prevUv, uHistTexel);
  vec3 histY = clamp(toYCoCg(compHDR(histRaw)), boxMin, boxMax);
  vec3 histC = fromYCoCg(histY);

  float vel = length(prevUv - v_uv);
  float alpha = clamp(uBlend + vel * 9.0, uBlend, 0.72);
  vec3 blended = invHDR(mix(histC, curC, alpha));
  o = vec4(clamp(blended, vec3(0.0), vec3(48.0)), 1.0);
}`;

  const BRIGHT = HEAD + `
uniform sampler2D uTex; uniform vec2 uTexel, uUv;
void main() {
  vec2 q = v_uv * uUv;
  vec3 c = texture(uTex, min(q + uTexel * vec2(-1.0, -1.0), uUv)).rgb + texture(uTex, min(q + uTexel * vec2(1.0, -1.0), uUv)).rgb
         + texture(uTex, min(q + uTexel * vec2(-1.0, 1.0), uUv)).rgb + texture(uTex, min(q + uTexel * vec2(1.0, 1.0), uUv)).rgb;
  c = min(c * 0.25, 12.0);
  float l = max(c.r, max(c.g, c.b));
  o = vec4(c * smoothstep(0.35, 1.4, l), 1.0);
}`;
  const BLUR = HEAD + `
uniform sampler2D uTex; uniform vec2 uDir;
void main() {
  vec3 c = texture(uTex, v_uv).rgb * 0.227027;
  c += (texture(uTex, v_uv + uDir * 1.384615).rgb + texture(uTex, v_uv - uDir * 1.384615).rgb) * 0.316216;
  c += (texture(uTex, v_uv + uDir * 3.230769).rgb + texture(uTex, v_uv - uDir * 3.230769).rgb) * 0.070270;
  o = vec4(c, 1.0);
}`;

  // Edge-aware sharpening and the colour finish work from the resolved image.
  const COMPOSITE = HEAD + `
uniform sampler2D uScene, uBloom, uWide;
uniform float uExpo, uCA, uVig, uTime, uBloomAmt, uSharp, uGrain;
uniform vec2 uTexel;
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
void main() {
  vec2 c = v_uv - 0.5;
  vec2 off = c * dot(c, c) * uCA;
  vec3 e = vec3(
    texture(uScene, clamp(v_uv + off, vec2(0.0), vec2(1.0))).r,
    texture(uScene, v_uv).g,
    texture(uScene, clamp(v_uv - off, vec2(0.0), vec2(1.0))).b
  );
  // Two diagonal taps constrain the sharpened image to the local HDR range.
  vec3 d1 = texture(uScene, v_uv + vec2( uTexel.x,  uTexel.y) * 0.75).rgb;
  vec3 d2 = texture(uScene, v_uv + vec2(-uTexel.x, -uTexel.y) * 0.75).rgb;
  vec3 avg = 0.5 * (d1 + d2);
  vec3 col = clamp(e + (e - avg) * uSharp, min(e, min(d1, d2)) * 0.94, max(e, max(d1, d2)) * 1.06);

  col += (texture(uBloom, v_uv).rgb * 0.55 + texture(uWide, v_uv).rgb * 0.75) * uBloomAmt;
  col *= uExpo;
  col = col * (2.51 * col + 0.03) / (col * (2.43 * col + 0.59) + 0.14);
  col *= 1.0 - uVig * dot(c, c) * 1.45;
  col = pow(clamp(col, 0.0, 1.0), vec3(1.0 / 2.2));
  col += (hash(gl_FragCoord.xy + uTime * 61.0) - 0.5) * uGrain;
  o = vec4(col, 1.0);
}`;

  const PRESENT = HEAD + `
uniform sampler2D uImage;
uniform float uTime;
void main() {
  vec3 colour = texture(uImage, v_uv).rgb;
  float noise = fract(sin(dot(gl_FragCoord.xy + uTime * 61.0, vec2(127.1, 311.7))) * 43758.5453) - 0.5;
  o = vec4(colour + noise * (1.4 / 255.0), 1.0);
}`;

  function makeProgram(G, src) {
    const gl = G.gl, p = G.createFullscreenProgram(src), u = {};
    const n = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS);
    for (let i = 0; i < n; i++) {
      const info = gl.getActiveUniform(p, i);
      u[info.name.replace(/\[0\]$/, '')] = gl.getUniformLocation(p, info.name);
    }
    return { p, u };
  }

  // Column-major 3x3 helpers (out = a * b).
  const rx = (a) => { const c = Math.cos(a), s = Math.sin(a); return [1, 0, 0, 0, c, s, 0, -s, c]; };
  const ry = (a) => { const c = Math.cos(a), s = Math.sin(a); return [c, 0, -s, 0, 1, 0, s, 0, c]; };
  const rz = (a) => { const c = Math.cos(a), s = Math.sin(a); return [c, s, 0, -s, c, 0, 0, 0, 1]; };
  function mul(a, b) {
    const o = new Array(9);
    for (let c = 0; c < 3; c++) for (let r = 0; r < 3; r++) o[c * 3 + r] = a[r] * b[c * 3] + a[3 + r] * b[c * 3 + 1] + a[6 + r] * b[c * 3 + 2];
    return o;
  }
  function spring(s, target, w, z, dt) {
    const n = Math.max(1, Math.ceil(dt / 0.006)), h = dt / n;
    for (let i = 0; i < n; i++) { s.v += (-w * w * (s.x - target) - 2 * z * w * s.v) * h; s.x += s.v * h; }
    return s.x;
  }

  const WORLDS = ['knot', 'vault', 'fold', 'well', 'tide', 'drift'];
  const WORLD_BEATS = [27, 24, 27, 30, 25, 28], MORPH = 8;
  // Morph front per outgoing world: radius (negative: far field first) and what it is centred on.
  const FRONT = [[-22, 'cam'], [22, 'cam'], [36, 'hole'], [0, 'cam'], [22, 'cam'], [0, 'knot']];
  const BUDGET = { full: 0.62e6, home: 0.48e6, mini: 0.30e6, tile: 0.12e6 };
  const TAA_BUDGET = { full: 1.56e6, home: 1.00e6, mini: 0.30e6, tile: 0.12e6 };
  const STEPS = { full: 64, home: 56, mini: 50, tile: 38 };

  EpochViz._paradoxActs = EpochViz._paradoxActs || {};
  EpochViz._paradoxActs.act2 = {
    create(ctx) {
      const G = ctx.gl, gl = G.gl;
      const scene = makeProgram(G, SCENE), taa = makeProgram(G, TAA);
      const bright = makeProgram(G, BRIGHT), blur = makeProgram(G, BLUR), comp = makeProgram(G, COMPOSITE);
      const present = makeProgram(G, PRESENT);
      let finished = null;
      const rt = G.createTarget(4, 4, { type: 'half' });
      const hist = G.createPingPong(4, 4, { type: 'half' });
      const bA = G.createTarget(4, 4, { type: 'half' }), bB = G.createTarget(4, 4, { type: 'half' });
      const wA = G.createTarget(4, 4, { type: 'half' }), wB = G.createTarget(4, 4, { type: 'half' });
      let W = 0, H = 0, rw = 0, rh = 0, tw = 0, th = 0, lastQ = '', resMul = 1, perfT = 0;
      let histValid = false, frameIdx = 0, lastPalId = '';
      let prevRo = [0, 0, 0], prevCam = [1, 0, 0, 0, 1, 0, 0, 0, 1], prevFov = 1.55;

      function sizeTargets() {
        const q = ctx.quality;
        const sc = Math.min(1, Math.sqrt((BUDGET[q] || BUDGET.full) / Math.max(1, W * H)));
        rw = Math.max(2, Math.round(W * sc)); rh = Math.max(2, Math.round(H * sc));
        const tsc = Math.min(1, Math.sqrt((TAA_BUDGET[q] || TAA_BUDGET.full) / Math.max(1, W * H)));
        tw = Math.max(rw, Math.round(W * tsc)); th = Math.max(rh, Math.round(H * tsc));
        rt.resize(rw, rh);
        hist.resize(tw, th);
        hist.clear(0, 0, 0, 1);
        bA.resize(Math.max(2, rw >> 2), Math.max(2, rh >> 2)); bB.resize(bA.width, bA.height);
        wA.resize(Math.max(2, rw >> 4), Math.max(2, rh >> 4)); wB.resize(wA.width, wA.height);
        lastQ = q;
        histValid = false;
      }

      // ---- journey state
      let cur = 0, K = 0, worldBeats = 0, morphing = false, morphDur = MORPH, held = false, heldBeats = 0, posed = null;
      let beats = 0, camZ = 0, speed = 1.2, tension = 0, flash = 0, shockR = 99, shockS = 0, energy = 0.45, bass = 0;
      let dropBurst = 0, hatPhase = 0, lastHomeRip = -1;
      let kEnv = 0, sEnv = 0, hEnv = 0, ripSlot = 0, driftRise = 0, discPhase = 0, flow = 0, pulsePhase = 0;
      const kickS = { x: 0, v: 0 }, snareS = { x: 0, v: 0 }, rollS = { x: 0, v: 0 }, dropS = { x: 0, v: 0 };
      const holeS = { x: 0, v: 0 }, ringS = { x: 0.16, v: 0 }, fovS = { x: 1.55, v: 0 }, bassS = { x: 0, v: 0 };
      const rip = new Float32Array(16), palLin = new Float32Array(15), ringM = new Float32Array(27);
      for (let i = 0; i < 4; i++) rip[i * 4 + 2] = 99;

      let entryIdx = 0;
      const morphLog = [];
      return {
        resize(w, h) { W = w; H = h; sizeTargets(); },
        isMorphing() { return morphing || K > 0.001; },
        trace() { return morphLog; },
        prepareHandoff(kind, role) {
          if (kind === '1to2' && role === 'in') {
            cur = (entryIdx++ % 2 === 0) ? 0 : 5; // knot or drift
            K = 0; worldBeats = 2; morphing = false; held = false; posed = null;
            histValid = false; frameIdx = 0;
            holeS.x = 0; holeS.v = 0;
          }
        },

        // Screenshot hook: { a: 'fold', k: 0.5, f: 0.4, fo: [...] } holds the journey on a world or mid-morph.
        pose(spec) {
          posed = spec ? { a: Math.max(0, WORLDS.indexOf(spec.a)), k: spec.k || 0, f: spec.f === undefined ? 0.4 : spec.f, fo: spec.fo } : null;
          histValid = false;
          frameIdx = 0;
        },
        get stats() { return { rw, rh, tw, th, resMul, world: WORLDS[cur], next: WORLDS[(cur + 1) % 6], K, morphing, held }; },

        frame(audio, t, dt, opts) {
          if (ctx.quality !== lastQ) sizeTargets();
          const outFbo = opts && opts.outFbo ? opts.outFbo : null;
          const outW = (opts && opts.outW) || W, outH = (opts && opts.outH) || H;
          const ho = opts && opts.handoff ? opts.handoff : null;
          const suppressMorph = !!(opts && opts.suppressMorph) || !!ho;
          const pal = ctx.palette;
          if (pal.id !== lastPalId) { lastPalId = pal.id; histValid = false; }
          if (!outFbo) {
            perfT += dt;
            if (perfT > 1.5) {
              perfT = 0;
              const ms = ctx.frameMs, low = ctx.quality === 'tile' || ctx.quality === 'home';
              const next = ms > (low ? 40 : 19.5) ? Math.max(0.55, resMul * 0.88) : ms < (low ? 35 : 17.2) ? Math.min(1, resMul * 1.05) : resMul;
              resMul = next;
            }
          }
          const q = ctx.quality, home = ctx.mode === 'home', calm = home ? 0.45 : 1, I = ctx.intensity * calm;
          const sec = audio.section, bpm = clamp(audio.bpm || 100, 60, 190), db = dt * bpm / 60;
          beats += db;

          // ---- audio: envelopes for light, springs for mass
          if (audio.kick.hit) {
            kEnv = Math.max(kEnv, 0.55 + 0.45 * audio.kick.strength);
            kickS.v += 9 * (0.5 + 0.5 * audio.kick.strength);
            rollS.v += (ctx.rand() - 0.5) * (sec === 'drop' ? 2.4 : 0.8);
          }
          if (audio.snare.hit) { sEnv = Math.max(sEnv, 0.5 + 0.5 * audio.snare.strength); snareS.v += 7; }
          if (audio.hat.hit) {
            hEnv = Math.max(hEnv, 0.45 + 0.55 * audio.hat.strength);
            hatPhase = (hatPhase + 0.37) % 1;
          } else if (home) {
            // Gentle ambient twinkle in calm home placement where hat hits may be suppressed.
            hatPhase = (hatPhase + dt * 0.14) % 1;
            hEnv = Math.max(hEnv, 0.22 * (0.5 + 0.5 * Math.sin(beats * TAU * 0.5)));
          }
          kEnv *= Math.exp(-dt * 5.5); sEnv *= Math.exp(-dt * 7); hEnv *= Math.exp(-dt * 11);
          spring(kickS, 0, 16, 0.3, dt); spring(snareS, 0, 22, 0.35, dt); spring(rollS, 0, 5, 0.5, dt);
          spring(dropS, 0, 9.5, 0.28, dt);
          bass += (audio.bass - bass) * (1 - Math.exp(-dt / (audio.bass > bass ? 0.02 : 0.16)));
          spring(bassS, bass, 14, 0.45, dt);

          const ant = Math.pow(sstep(0.72, 1, audio.beatPhase), 2) * (sec === 'break' ? 0.3 : 1);
          const punch = (kickS.x - 0.22 * ant) * I;
          tension = sec === 'build' ? Math.min(1, tension + db / 28) : tension * Math.exp(-dt * 6);
          const eTarget = home ? 0.42 : (sec === 'drop' ? 1 : sec === 'build' ? 0.55 + 0.25 * tension : sec === 'break' ? 0.32 : sec === 'intro' ? 0.4 : 0.5);
          energy += (eTarget - energy) * (1 - Math.exp(-dt * (eTarget > energy ? 9 : 1.2)));

          if (audio.drop && !home) {
            flash = 1; shockR = 0; shockS = 1;
            kickS.v += 15; dropBurst = 1; dropS.v += 17;
            // Tide drop: cascade all four bioluminescent rings immediately.
            if (cur === 4) {
              for (let i = 0; i < 4; i++) {
                rip[i * 4] = (i - 1.5) * 2.4;
                rip[i * 4 + 1] = camZ + 5 + i * 3.2;
                rip[i * 4 + 2] = i * 0.06;
                rip[i * 4 + 3] = 1.0;
              }
            }
          }
          flash *= Math.exp(-dt * 2.3);
          dropBurst *= Math.exp(-dt * 0.82);
          shockR += dt * 26; shockS *= Math.exp(-dt * 0.9);
          const db0 = dropBurst * (home ? 0.12 : 1), ds = Math.max(-0.3, dropS.x) * (home ? 0.12 : 1);

          // ---- journey: beats per world, a morph over the last two bars; a build holds it early,
          // and a drop fires the active world's drop response first, then launches the next morph from it.
          let nxt, Ke, f;
          if (posed) { cur = posed.a; K = posed.k; f = posed.f; } else {
            const userPace = (ctx.settings && ctx.settings.pace) || 1;
            const worldLength = WORLD_BEATS[cur];
            const pace = (sec === 'drop' ? 1.2 : cur === 5 ? 1.15 : 1.0) * userPace;
            worldBeats += db * pace;
            if (audio.drop && !home && !suppressMorph) {
              if (morphing && held) {
                held = false;
                morphDur = Math.min(morphDur, 2.8);
                // Frame-0 velocity impulse so the very first frame after drop shows decisive release.
                K = Math.min(0.95, K + 0.055);
              } else if (!morphing) {
                // Ride the active world's own drop spectacle for 4 beats, then launch the next morph from that momentum.
                worldBeats = Math.max(worldBeats, worldLength - MORPH - 4);
              }
            }
            if (!morphing && !suppressMorph && worldBeats >= worldLength - MORPH) {
              morphing = true;
              morphDur = MORPH;
              held = sec === 'build';
              heldBeats = 0;
              morphLog.push({ t: +t.toFixed(2), end: -1, kind: 'act2-morph', a: WORLDS[cur], b: WORLDS[(cur + 1) % 6], held, beats: MORPH });
            }
            if (morphing) {
              if (held) {
                heldBeats += db;
                if (sec !== 'build' || heldBeats >= 8) held = false;
              }
              const stepK = (db * pace) / morphDur;
              K = held ? Math.min(K + stepK, Math.max(K, 0.32)) : K + stepK;
              if (K >= 1) {
                if (morphLog.length) morphLog[morphLog.length - 1].end = +t.toFixed(2);
                cur = (cur + 1) % 6; K = 0; worldBeats = 0; morphing = false;
              }
            }
            f = Math.min(1, worldBeats / worldLength);
          }
          nxt = (cur + 1) % 6;
          Ke = ease(K);
          const wt = [0, 0, 0, 0, 0, 0];
          wt[cur] = 1 - Ke; wt[nxt] = Ke;

          // ---- camera: always moving forward; calm and unhurried in home placement
          const hoIn12 = ho && ho.kind === '1to2' && ho.role === 'in' ? clamp(ho.p) : -1;
          const hoOut23 = ho && ho.kind === '2to3' && ho.role === 'out' ? clamp(ho.p) : -1;
          const sTarget = home
            ? 0.68 + 0.18 * Math.sin(beats * 0.12)
            : (sec === 'drop' ? 3.4 : sec === 'build' ? 1.5 - 1.1 * tension : sec === 'break' ? 0.55 : 1.25);
          const hoSpd = hoIn12 >= 0 ? lerp(1.45, 1.0, ease(hoIn12)) : hoOut23 >= 0 ? lerp(1.0, 0.32, ease(hoOut23)) : 1.0;
          speed += (sTarget * hoSpd - speed) * (1 - Math.exp(-dt * (sTarget > speed ? 8 : 1.5)));
          camZ += (speed + Math.max(0, kickS.x) * 2.1 * energy * I * (hoOut23 >= 0 ? lerp(1, 0.35, ease(hoOut23)) : 1) + ds * 1.4) * dt;
          const bt = beats * TAU;
          const sway = calm * (0.6 + 0.4 * energy) * (hoOut23 >= 0 ? lerp(1, 0.25, ease(hoOut23)) : 1);
          const ro = [0.42 * Math.sin(bt / 40) * sway, 0.3 * Math.sin(bt / 28 + 1.3) * sway, camZ];
          const yaw = (0.2 * Math.sin(bt / 32) + 0.07 * Math.sin(bt / 12 + 2)) * sway;
          const pitch = (0.1 * Math.sin(bt / 24 + 0.7) + 0.03 * Math.sin(bt / 9)) * sway + 0.1 * wt[4];
          const roll = (0.16 * Math.sin(bt / 64) * sway + rollS.x * 0.1 * I + (sec === 'break' && !home ? 0.25 * Math.sin(bt / 48) : 0)) * (hoOut23 >= 0 ? lerp(1, 0.2, ease(hoOut23)) : 1);
          const cam = mul(mul(ry(yaw), rx(-pitch)), rz(roll));
          let fovTarget = home ? 1.56 : (1.55 + 0.55 * tension - 0.24 * flash - 0.1 * (sec === 'drop' ? 1 : 0));
          if (hoIn12 >= 0) fovTarget = lerp(1.26, fovTarget, ease(hoIn12));
          spring(fovS, fovTarget, 7, 0.42, dt);
          const fov = fovS.x - 0.05 * punch;

          // ---- per-world parameters (with signature build anticipation + drop burst in every world)
          const homeDim = home ? 0.72 : 1;
          flow += dt * (0.25 + 0.5 * energy + 0.85 * db0) + Math.max(0, kickS.x) * dt * 1.2;
          pulsePhase = Math.floor(beats) + Math.pow(beats - Math.floor(beats), 0.4);
          const out0 = cur === 0 ? Ke : 0, in0 = nxt === 0 ? Ke : cur === 0 ? 1 : 0;
          const fromDrift = cur === 5 && nxt === 0;
          // Knot: when arriving from Drift, forms right inside the lantern field (8.0 -> 5.4) from beaded lanterns.
          const knotDist = (fromDrift ? lerp(8.0, 5.4, ease(in0)) : lerp(34, 5.4, ease(in0))) - 1.5 * (cur === 0 ? f : 0) - 9.5 * out0 * out0 - 1.15 * db0 * wt[0];
          const knotP = [ro[0] * 0.3 + 0.35 * Math.sin(bt / 20), ro[1] * 0.3 + 0.2 * Math.sin(bt / 14), camZ + knotDist];
          const face = 1 - out0;
          const knotR = mul(mul(rx(0.55 * Math.sin(bt / 24 + 1) * face), ry((0.95 * Math.sin(bt / 32) + 0.25 * rollS.x + 0.65 * ds * wt[0]) * face)), rz(flow * 0.25));
          const spread = Math.max(0.24, 0.44 + 0.12 * bassS.x + 0.1 * punch + 1.2 * out0 * out0 - 0.14 * tension + 0.52 * ds * wt[0]);
          const filament = Math.max(0.012, 0.075 + 0.13 * Math.max(-0.4, punch) + 0.07 * snareS.x + 0.5 * out0 + 0.25 * ds * wt[0]);
          const knotThick = 0.02 + 0.012 * energy + 0.1 * out0 + 0.014 * db0 * wt[0];
          const knotRing = 2.2 + 2.2 * out0 * out0 - 0.25 * tension * wt[0] + 0.6 * ds * wt[0];
          const knotBead = fromDrift ? (1 - Ke) : 0;

          // Hole: seed during Fold->Well build, sprung open by drop, receding into a black sun over Tide.
          const inWell = nxt === 3 ? Ke : 0, toTide = cur === 3 ? Ke : 0, sunOut = cur === 4 ? Ke : 0;
          const holeOn = cur === 3 || cur === 4 ? 1 - sstep(0, 0.3, sunOut) : Math.sqrt(inWell);
          spring(holeS, holeOn, 9, 0.38, dt);
          const far = cur === 4 ? 1 : toTide;
          const holeR = Math.max(0, holeS.x) * lerp(0.78, 3.0, ease(far)) * (1 + 0.1 * punch + 0.22 * ds * wt[3]);
          const holeP = [ro[0] * 0.2 + lerp(0.9, 0, far), ro[1] * 0.2 + lerp(0.35, 2.6, far), camZ + lerp(7.2, 44, ease(far))];
          const lens = holeR * (1.15 + 0.35 * bassS.x + 0.35 * db0 * wt[3]);
          const discB = Math.max(0, holeS.x) * (0.75 + 0.5 * energy + 0.5 * kEnv + 1.15 * db0 * wt[3]) * lerp(1, 0.3, far) * (nxt === 3 ? 0.25 + 0.75 * inWell : 1) * homeDim;
          discPhase += dt * (1.2 + 2.2 * energy + 2.4 * db0 * wt[3]);
          const tilt = lerp(0.42 + 0.12 * Math.sin(bt / 36), 0.06, far), spin = 0.3 * Math.sin(bt / 44);
          const discN = [Math.sin(spin) * Math.sin(tilt), Math.cos(tilt), -Math.cos(spin) * Math.sin(tilt)];
          const dl = Math.hypot(discN[2], discN[0]) || 1, discU = [discN[1] > 0.999 ? 1 : discN[2] / dl, 0, discN[1] > 0.999 ? 0 : -discN[0] / dl];

          // Rings: gyroscope around the hole; into Tide they open, fall flat and sink.
          const seaLevel = ro[1] - 1.45 - (nxt === 4 ? 11 * (1 - Ke) * (1 - Ke) : cur === 4 ? 26 * Ke * Ke : 0);
          const ringC = [lerp(holeP[0], ro[0], toTide), lerp(holeP[1], seaLevel - 0.25, toTide * toTide), lerp(holeP[2], camZ + 9, toTide)];
          spring(ringS, cur === 3 ? 1 : 0.16 + 0.84 * inWell * inWell * inWell, 8, 0.33, dt);
          const ringScale = ringS.x * (1 + 0.07 * punch - 0.12 * tension * wt[3] + 0.34 * ds * wt[3]) * (1 + 1.6 * toTide);
          for (let i = 0; i < 3; i++) {
            const k = 1 - toTide;
            const m = mul(rx((0.5 + 0.9 * i) * Math.sin(bt / (30 + 9 * i) + i * 2) * k + 0.25 * i * k), rz((flow * (0.5 - 0.2 * i) + i) * k));
            ringM.set(m, i * 9);
          }

          // Tide: flat at first, then curls overhead; gentle ambient ripples in calm home mode.
          const curl = cur === 4 ? (0.19 + 0.045 * ds + (posed ? 0 : 0.055 * Math.sin(beats * 0.48))) * sstep(0.06, 0.42, f) * (1 - sstep(0, 0.7, Ke)) : 0;
          const waveH = (0.2 + 0.22 * bassS.x + 0.07 * punch + 0.28 * ds * wt[4]) * (0.6 + 0.4 * energy) * (1 + 0.8 * (cur === 4 ? Ke * Ke : 0));
          if (audio.kick.hit && wt[4] > 0.05) {
            const i = (ripSlot = (ripSlot + 1) % 4) * 4;
            rip[i] = ro[0] + (ctx.rand() - 0.5) * 9; rip[i + 1] = camZ + 4 + ctx.rand() * 11; rip[i + 2] = 0; rip[i + 3] = 0.6 + 0.4 * audio.kick.strength;
          } else if (home && wt[4] > 0.1) {
            const bar = Math.floor(beats / 4);
            if (bar !== lastHomeRip) {
              lastHomeRip = bar;
              const i = (ripSlot = (ripSlot + 1) % 4) * 4;
              rip[i] = ro[0] + (ctx.rand() - 0.5) * 7; rip[i + 1] = camZ + 6 + ctx.rand() * 10; rip[i + 2] = 0; rip[i + 3] = 0.55;
            }
          }
          for (let i = 0; i < 4; i++) rip[i * 4 + 2] += dt;

          // Drift: lanterns linked by threads; during Drift -> Knot they swirl inward before fading to the beaded rope.
          driftRise += dt * (0.22 + 0.3 * energy + 0.45 * db0 * wt[5]);
          const orbScale = (cur === 5 ? 1 - 0.88 * sstep(0.25, 0.96, Ke) : sstep(0.25, 0.95, Ke)) * (1 + 0.06 * punch + 0.2 * ds * wt[5]);

          // Vault and Fold (with dedicated drop bursts)
          const vaultMix = clamp(0.14 + 0.13 * Math.sin(bt / 40) + 0.34 * ds * wt[1], 0.02, 0.95);
          const shell = Math.max(0.024, 0.06 + 0.06 * bassS.x + 0.03 * punch + 0.045 * ds * wt[1] + 0.03 * tension * wt[1] - (cur === 1 ? 0.04 * Ke : 0));
          const barOpen = 0.5 + 0.5 * Math.cos(audio.barPhase * TAU);
          const inv = 1.22 + 0.09 * barOpen * (0.4 + 0.6 * energy) * calm + 0.05 * punch - 0.12 * tension + 0.24 * ds * wt[2] + (nxt === 2 ? 0.24 * (1 - Ke) : 0) + (cur === 2 ? 0.28 * Ke : 0);

          for (let i = 0; i < 5; i++) for (let c = 0; c < 3; c++) palLin[i * 3 + c] = Math.pow(pal.rgb[i][c] / 255, 2.2);
          const fr = FRONT[cur], fc = fr[1] === 'hole' ? holeP : fr[1] === 'knot' ? knotP : ro;

          // ---- scene pass into corner of rt with deterministic Halton sub-pixel jitter
          const isUnion = (cur === 3 || cur === 4 || cur === 5) ? 1 : 0;
          const morphCost = (cur === 3 || cur === 4 || cur === 5 ? 0.65 : 0.96) * 4 * Ke * (1 - Ke);
          const hoRes = outFbo ? 0.78 : 1.0;
          const upscale = q === 'full' && outW * outH > 2.2 * tw * th;
          // Let the temporal resolve reconstruct heavier distance fields at large
          // output sizes. Drift in particular traces every lantern's exit surface.
          const largeBudget = upscale ? 1 - 0.16 * wt[1] - 0.22 * wt[2] - 0.09 * wt[3] - 0.16 * wt[4] - 0.25 * wt[5] : 1;
          const dyn = resMul * hoRes * (1 - 0.42 * morphCost) * (1 - 0.12 * wt[1] - 0.14 * wt[5]) * largeBudget;
          const vw = Math.max(2, Math.round(rw * dyn)), vh = Math.max(2, Math.round(rh * dyn));
          const [jx, jy] = HALTON[frameIdx & 7];
          frameIdx++;

          rt.bind();
          gl.viewport(0, 0, vw, vh);
          gl.useProgram(scene.p);
          const u = scene.u;
          gl.uniform2f(u.uRes, vw, vh);
          gl.uniform2f(u.uJit, jx, jy);
          gl.uniform1f(u.uTime, t);
          gl.uniform1f(u.uSeed, frameIdx % 64);
          gl.uniform1f(u.uFov, fov);
          gl.uniform1f(u.uFar, 46);
          gl.uniform1f(u.uBubble, 0.34);
          gl.uniform1f(u.uDispBoost, 1 + 1.35 * db0 * wt[1]);
          gl.uniform3f(u.uRo, ro[0], ro[1], ro[2]);
          gl.uniformMatrix3fv(u.uCam, false, cam);
          gl.uniform1i(u.uA, cur);
          gl.uniform1i(u.uB, nxt);
          gl.uniform1i(u.uSteps, STEPS[q] || 70);
          gl.uniform1i(u.uHits, 2);
          gl.uniform1i(u.uExit, wt[5] > 0.5 ? 1 : 0);
          gl.uniform1i(u.uIter, 4);
          gl.uniform1i(u.uUnion, isUnion);
          gl.uniform1f(u.uK, Ke);
          gl.uniform1f(u.uBulge, 0.14);
          gl.uniform1f(u.uWarp, 0.52);
          gl.uniform1f(u.uMinStep, 0.0028 * wt[1] + 0.0042 * (wt[2] + wt[4] + wt[5]));
          gl.uniform1f(u.uHaze, 0.0004 + 0.0011 * wt[2] + 0.0007 * wt[1]);
          gl.uniform4f(u.uFront, fc[0], fc[1], fc[2], fr[0] || 1);
          gl.uniform3fv(u.uPal, palLin);
          gl.uniform3f(u.uBg, Math.pow(pal.bgRgb[0] / 255, 2.2), Math.pow(pal.bgRgb[1] / 255, 2.2), Math.pow(pal.bgRgb[2] / 255, 2.2));
          gl.uniform4f(u.uAud, kEnv * I, sEnv * I, hEnv * (home ? 0.55 : ctx.intensity), bassS.x);
          gl.uniform4f(u.uMood, energy, tension, shockR, shockS * I);
          const sl = Math.hypot(holeP[0] - ro[0], holeP[1] - ro[1], holeP[2] - ro[2]) || 1;
          gl.uniform4f(u.uSun, (holeP[0] - ro[0]) / sl, (holeP[1] - ro[1]) / sl, (holeP[2] - ro[2]) / sl, Math.max(0, holeS.x) * ease(far) * (0.6 + 0.4 * kEnv) * homeDim);
          gl.uniformMatrix3fv(u.uSilkR, false, knotR);
          gl.uniform3f(u.uSilkP, knotP[0], knotP[1], knotP[2]);
          gl.uniform4f(u.uSilk, flow, spread, filament, pulsePhase);
          gl.uniform4f(u.uSilk2, knotThick, (0.72 + 0.9 * energy + 1.2 * kEnv * I + 2.1 * db0 * wt[0]) * homeDim, knotRing, knotBead);
          gl.uniform4f(u.uVault, vaultMix, shell, beats * 0.5 + flow, (0.38 + 0.9 * kEnv * I + 0.3 * energy + 2.0 * db0 * wt[1]) * homeDim);
          gl.uniform4f(u.uFold, inv, (0.55 + 1.05 * kEnv * I + 0.42 * energy + 1.8 * db0 * wt[2]) * homeDim, beats * 0.5, db0 * wt[2]);
          {
            const fo = (posed && posed.fo) || [0.5 + 0.14 * ds * wt[2], 1.0, 0.0];
            gl.uniform3f(u.uFoldO, fo[0], fo[1], fo[2]);
          }
          gl.uniform4f(u.uHole, holeP[0], holeP[1], holeP[2], holeR);
          gl.uniform4f(u.uWell, lens, discB, discPhase, ringScale);
          gl.uniform3f(u.uDiscN, discN[0], discN[1], discN[2]);
          gl.uniform3f(u.uDiscU, discU[0], discU[1], discU[2]);
          gl.uniform3f(u.uRingC, ringC[0], ringC[1], ringC[2]);
          gl.uniformMatrix3fv(u.uRingR, false, ringM);
          gl.uniform4f(u.uTide, seaLevel, curl, waveH, (0.38 + 0.5 * energy + 0.65 * kEnv * I + 1.45 * db0 * wt[4]) * homeDim);
          gl.uniform4fv(u.uRip, rip);
          gl.uniform4f(u.uDrift, driftRise, beats * 0.5, orbScale, (0.9 + 0.65 * energy + 0.85 * sEnv * I) * homeDim);
          gl.uniform4f(u.uDrift2, beats * 0.5 + flow * 0.25, hatPhase, db0 * wt[5], fromDrift ? Ke : 0);
          G.drawFullscreen();

          // ---- temporal super-resolution resolve (rt -> hist.write at tw x th)
          const taaBlend = !histValid || dt > 0.09 ? 1.0 : clamp((0.18 + 0.12 * Math.max(flash, db0)) * Math.min(2.2, dt * 60), 0.16, 0.72);
          hist.write.bind();
          gl.useProgram(taa.p);
          const tu = taa.u;
          gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, rt.texture); gl.uniform1i(tu.uCur, 0);
          gl.activeTexture(gl.TEXTURE1); gl.bindTexture(gl.TEXTURE_2D, hist.read.texture); gl.uniform1i(tu.uHist, 1);
          gl.uniform2f(tu.uRtTexel, 1 / rw, 1 / rh);
          gl.uniform2f(tu.uScale, vw / rw, vh / rh);
          gl.uniform2f(tu.uMaxUv, (vw - 0.5) / rw, (vh - 0.5) / rh);
          gl.uniform2f(tu.uJit, jx / vw, jy / vh);
          gl.uniform2f(tu.uRes, tw, th);
          gl.uniform2f(tu.uHistTexel, 1 / tw, 1 / th);
          gl.uniform3f(tu.uRo, ro[0], ro[1], ro[2]);
          gl.uniform3f(tu.uPrevRo, prevRo[0], prevRo[1], prevRo[2]);
          gl.uniformMatrix3fv(tu.uCam, false, cam);
          gl.uniformMatrix3fv(tu.uPrevCam, false, prevCam);
          gl.uniform1f(tu.uFov, fov);
          gl.uniform1f(tu.uPrevFov, prevFov);
          gl.uniform1f(tu.uBlend, taaBlend);
          G.drawFullscreen();
          hist.swap();
          histValid = true;
          prevRo = ro; prevCam = cam; prevFov = fov;

          // ---- bloom from temporally resolved image
          const bloomOn = q !== 'tile';
          if (bloomOn) {
            gl.useProgram(bright.p);
            gl.uniform2f(bright.u.uUv, 1, 1);
            EpochVizBloom.blurBright(G, { bright, blur, rt: hist.read, bA, bB, rw: tw, rh: th, step: 1 });
            gl.useProgram(blur.p);
            wA.bind(); gl.bindTexture(gl.TEXTURE_2D, bA.texture); gl.uniform2f(blur.u.uDir, 1 / bA.width, 0); G.drawFullscreen();
            for (let i = 0; i < 2; i++) {
              wB.bind(); gl.bindTexture(gl.TEXTURE_2D, wA.texture); gl.uniform2f(blur.u.uDir, 1.5 / wA.width, 0); G.drawFullscreen();
              wA.bind(); gl.bindTexture(gl.TEXTURE_2D, wB.texture); gl.uniform2f(blur.u.uDir, 0, 1.5 / wA.height); G.drawFullscreen();
            }
          }

          // Above the resolved image's pixel budget, finish at its native
          // scale and expand the colour image with one sample per output pixel.
          if (upscale) {
            if (!finished) finished = G.createTarget(tw, th, { type: 'byte' });
            else if (finished.width !== tw || finished.height !== th) finished.resize(tw, th);
            finished.bind();
          } else {
            gl.bindFramebuffer(gl.FRAMEBUFFER, outFbo);
            gl.viewport(0, 0, outW, outH);
          }
          gl.useProgram(comp.p);
          gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, hist.read.texture); gl.uniform1i(comp.u.uScene, 0);
          gl.activeTexture(gl.TEXTURE1); gl.bindTexture(gl.TEXTURE_2D, bA.texture); gl.uniform1i(comp.u.uBloom, 1);
          gl.activeTexture(gl.TEXTURE2); gl.bindTexture(gl.TEXTURE_2D, wA.texture); gl.uniform1i(comp.u.uWide, 2);
          const hoStrandBoost = hoOut23 >= 0 ? 1 + 0.18 * Math.sin(Math.PI * hoOut23) : hoIn12 >= 0 ? 1 + 0.12 * (1 - ease(hoIn12)) : 1;
          gl.uniform1f(comp.u.uBloomAmt, bloomOn ? (home ? 0.22 : 0.28 + 0.14 * energy) * (hoOut23 >= 0 ? lerp(1, 0.55, ease(hoOut23)) : 1) : 0);
          gl.uniform1f(comp.u.uExpo, (home ? 0.82 : 1.0) * (0.96 + 0.22 * energy + 0.26 * flash * calm + 0.08 * kEnv * I - 0.12 * tension) * hoStrandBoost);
          // Subtle chromatic aberration (3x tighter than v1) so thin rings and seams stay razor sharp.
          gl.uniform1f(comp.u.uCA, (home ? 0.002 : (0.004 + 0.015 * tension + 0.022 * flash + 0.007 * kEnv) * calm) * (hoOut23 >= 0 ? (1 - ease(hoOut23)) : 1));
          gl.uniform1f(comp.u.uVig, home ? 0.62 : 0.52 + 0.26 * tension);
          gl.uniform1f(comp.u.uTime, t % 100);
          gl.uniform1f(comp.u.uGrain, upscale ? 0 : 1.4 / 255);
          gl.uniform1f(comp.u.uSharp, q === 'tile' ? 0.15 : (hoOut23 >= 0 ? lerp(0.42, 0.58, ease(hoOut23)) : 0.42));
          gl.uniform2f(comp.u.uTexel, 1 / tw, 1 / th);
          G.drawFullscreen();
          if (upscale) {
            gl.bindFramebuffer(gl.FRAMEBUFFER, outFbo);
            gl.viewport(0, 0, outW, outH);
            gl.useProgram(present.p);
            gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, finished.texture);
            gl.uniform1i(present.u.uImage, 0);
            gl.uniform1f(present.u.uTime, t % 100);
            G.drawFullscreen();
          }
        },

        dispose() { rt.dispose(); hist.dispose(); bA.dispose(); bB.dispose(); wA.dispose(); wB.dispose(); finished?.dispose(); },
      };
    },
  };
})();
