/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Tunnel — a raymarched neon tunnel on a curving path. Cross-section is a
 * hexagon, circle, square or twisted prism. Travel speed is locked to bpm,
 * roll and twist follow the mids, rings flare as they pass on the beat, the
 * build accelerates with light streaks, the drop goes to warp with chromatic
 * zoom blur, and the break drifts through a sparse wireframe.
 */
(function () {
  'use strict';
  const { clamp } = EpochViz.util;

  const SCENE = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform vec2 uRes;
uniform float uTime;
uniform float uTravel;
uniform float uSides;      // 0 = circle
uniform float uTwist;
uniform float uRoll;
uniform float uBend;
uniform float uRing;       // ring spacing
uniform float uFlash[16];
uniform float uRail;       // snare rail flash
uniform float uWire;       // 0 panels .. 1 sparse wireframe
uniform float uStreak;
uniform float uFov;
uniform float uFog;
uniform float uGlow;
uniform float uHat;
uniform int uSteps;
uniform vec3 uAcc;
uniform vec3 uSec;
uniform vec3 uLite;
uniform vec3 uCon;
uniform vec3 uBg;

const float PI = 3.14159265;

vec2 path(float z) {
  return uBend * vec2(sin(z * 0.075) * 1.7 + sin(z * 0.031) * 2.3, cos(z * 0.06) * 1.2 + sin(z * 0.023) * 1.4);
}

float sides() { return uSides < 0.5 ? 8.0 : uSides; }

// projection onto the nearest edge normal; < 1 means inside the tunnel
float polyMetric(vec2 q, float z) {
  float r = length(q);
  if (uSides < 0.5) return r;
  float N = uSides;
  float a = atan(q.y, q.x) - uRoll - uTwist * z;
  float seg = 2.0 * PI / N;
  float m = mod(a + seg * 0.5, seg) - seg * 0.5;
  return r * cos(m) / cos(PI / N);
}

float hash(float n) { return fract(sin(n) * 43758.5453); }

void main() {
  vec2 uv = (gl_FragCoord.xy - 0.5 * uRes) / uRes.y;
  float z0 = uTravel;
  vec3 ro = vec3(path(z0), z0);
  vec3 ta = vec3(path(z0 + 2.5), z0 + 2.5);
  vec3 ww = normalize(ta - ro);
  vec3 uu = normalize(cross(vec3(0.0, 1.0, 0.0), ww));
  vec3 vv = cross(ww, uu);
  vec3 rd = normalize(uv.x * uu + uv.y * vv + uFov * ww);

  // march to the wall: d = distance-like gap to the polygon boundary
  float t = 0.05;
  vec3 p = ro;
  float hit = 0.0;
  for (int i = 0; i < 96; i++) {
    if (i >= uSteps) break;
    p = ro + rd * t;
    float m = polyMetric(p.xy - path(p.z), p.z);
    float d = 1.0 - m;
    if (d < 0.002) { hit = 1.0; break; }
    t += max(d, 0.003) * (0.7 - 0.25 * step(2.5, uSides) * step(uSides, 3.5)) / max(length(rd.xy) + 0.08, 0.12);
    if (t > 70.0) break;
  }
  // one refinement step toward the surface
  vec2 q = p.xy - path(p.z);
  float z = p.z;

  // surface coordinates
  float N = sides();
  float ang = atan(q.y, q.x) - uRoll - uTwist * z;
  float u = ang / (2.0 * PI) * N;            // corners at integers
  float v = z / uRing;                        // rings at integers
  float fu = fwidth(u), fv = fwidth(v);
  float du = abs(fract(u + 0.5) - 0.5);
  float dv = abs(fract(v + 0.5) - 0.5);
  float ringId = floor(v + 0.5);

  // panel shading: dark glass with faint grid and reflected glow
  vec3 col = uBg * 0.6;
  float panel = 1.0 - uWire;
  float grid = smoothstep(fv * 1.5, 0.0, abs(fract(v * 4.0 + 0.5) - 0.5) / 4.0) * 0.15 +
               smoothstep(fu * 1.5, 0.0, abs(fract(u * 3.0 + 0.5) - 0.5) / 3.0) * 0.12;
  col += uLite * grid * (0.06 * panel + 1.1 * uWire);
  // centre of each panel gently catches the accent
  col += uAcc * 0.008 * panel * (1.0 - du * 2.0);

  // rails: the polygon corners running along the tunnel
  float wR = 0.006 + 0.35 * fu;
  float rail = smoothstep(wR + fu, wR * 0.2, du);
  float railHalo = exp(-du / (0.025 + fu * 1.5)) * 0.22;
  float railLod = clamp(1.2 - fu * 2.5, 0.0, 1.0);
  vec3 railC = mix(mix(uAcc, uSec, uRail * 0.7) * (1.1 + 1.6 * uRail), uLite * 0.5, uWire * 0.7);
  col += railC * (rail + railHalo) * railLod * uGlow;

  // rings: every ring faint, every 4th in the accent, flashed rings in the secondary
  float fl = uFlash[int(mod(ringId, 16.0))];
  float ringEvery = uWire > 0.5 ? 2.0 : 1.0;
  float ringOn = step(mod(ringId, ringEvery), 0.5);
  float wV = 0.008 + 0.4 * fv;
  float ring = smoothstep(wV + fv, wV * 0.2, dv);
  float ringHalo = exp(-dv / (0.03 + fv * 1.5)) * 0.25;
  float ringLod = clamp(1.3 - fv * 2.2, 0.0, 1.0) * smoothstep(0.8, 3.0, t);
  bool major = mod(ringId, 4.0) < 0.5;
  vec3 ringC = major ? uAcc * 1.1 : uLite * 0.22;
  ringC = mix(ringC, mix(uSec, uLite, 0.3) * 1.5, clamp(fl, 0.0, 1.0));
  col += ringC * (ring + ringHalo * (0.4 + fl)) * ringLod * ringOn * uGlow;
  // flashed rings also wash the panels around them
  col += uSec * fl * exp(-dv * 6.0) * 0.07 * panel;

  // hat sparkles riding the rails
  float sp = hash(floor(u + 0.5) * 17.0 + floor(v * 2.0) * 3.1);
  col += uLite * uHat * step(0.86, sp) * exp(-du * 40.0) * exp(-abs(fract(v * 2.0) - 0.5) * 18.0) * 1.5;

  // build / warp streaks: fast light segments along the walls
  if (uStreak > 0.001) {
    float lane = floor(u * 6.0);
    float h = hash(lane * 7.13 + 1.7);
    float lu = abs(fract(u * 6.0) - 0.5);
    float seg = fract(v * 0.18 - uTime * (0.6 + h * 1.2) * (1.0 + uStreak * 3.0) + h * 9.0);
    float s = smoothstep(0.55, 1.0, seg) * smoothstep(0.06 + fu * 6.0, 0.0, lu) * step(0.45, h);
    col += mix(uLite, uCon, h) * s * uStreak * 1.6;
  }

  // fog with a glowing core at the vanishing point
  float fogK = 1.0 - exp(-t * uFog);
  vec3 fogC = uBg * 0.5 + uAcc * 0.025;
  col = mix(col, fogC, fogK);
  float core = exp(-dot(uv, uv) * 9.0);
  col += uAcc * core * (0.05 + 0.06 * uGlow) + uLite * exp(-dot(uv, uv) * 80.0) * 0.04;
  o = vec4(col, 1.0);
}`;

  const BRIGHT = `#version 300 es
precision highp float;
in vec2 v_uv; out vec4 o;
uniform sampler2D uTex;
uniform vec2 uTexel;
void main() {
  vec3 c = texture(uTex, v_uv + uTexel * vec2(-1.0, -1.0)).rgb + texture(uTex, v_uv + uTexel * vec2(1.0, -1.0)).rgb +
           texture(uTex, v_uv + uTexel * vec2(-1.0, 1.0)).rgb + texture(uTex, v_uv + uTexel * vec2(1.0, 1.0)).rgb;
  c *= 0.25;
  float l = max(c.r, max(c.g, c.b));
  o = vec4(c * smoothstep(0.45, 1.6, l), 1.0);
}`;

  const BLUR = `#version 300 es
precision highp float;
in vec2 v_uv; out vec4 o;
uniform sampler2D uTex;
uniform vec2 uDir;
void main() {
  vec3 c = texture(uTex, v_uv).rgb * 0.2270;
  c += texture(uTex, v_uv + uDir * 1.3846).rgb * 0.3162;
  c += texture(uTex, v_uv - uDir * 1.3846).rgb * 0.3162;
  c += texture(uTex, v_uv + uDir * 3.2308).rgb * 0.0703;
  c += texture(uTex, v_uv - uDir * 3.2308).rgb * 0.0703;
  o = vec4(c, 1.0);
}`;

  const POST = `#version 300 es
precision highp float;
in vec2 v_uv; out vec4 o;
uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform float uBloomAmt;
uniform float uZoom;       // radial zoom-blur length
uniform float uChroma;     // chromatic split
uniform int uTaps;
uniform float uExpo;
uniform float uTime;
uniform float uVig;
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
void main() {
  vec2 c = vec2(0.5);
  vec2 d = v_uv - c;
  vec3 col;
  if (uZoom > 0.001 || uChroma > 0.0005) {
    vec3 acc = vec3(0.0);
    float wsum = 0.0;
    for (int i = 0; i < 24; i++) {
      if (i >= uTaps) break;
      float f = float(i) / float(max(uTaps - 1, 1));
      float s = 1.0 - uZoom * f;
      float w = 1.0 - f * 0.6;
      vec2 b = c + d * s;
      acc.r += texture(uScene, c + (b - c) * (1.0 + uChroma)).r * w;
      acc.g += texture(uScene, b).g * w;
      acc.b += texture(uScene, c + (b - c) * (1.0 - uChroma)).b * w;
      wsum += w;
    }
    col = acc / wsum;
  } else {
    col = texture(uScene, v_uv).rgb;
  }
  col += texture(uBloom, v_uv).rgb * uBloomAmt;
  col = aces(col * uExpo);
  col *= 1.0 - uVig * dot(d, d) * 1.5;
  col = pow(col, vec3(1.0 / 2.2));
  float g = fract(sin(dot(gl_FragCoord.xy + uTime, vec2(12.9898, 78.233))) * 43758.5453);
  o = vec4(col + (g - 0.5) / 255.0, 1.0);
}`;

  function makeProgram(G, src) {
    const gl = G.gl;
    const p = G.createFullscreenProgram(src);
    const u = {};
    const n = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS);
    for (let i = 0; i < n; i++) {
      const info = gl.getActiveUniform(p, i);
      u[info.name.replace(/\[0\]$/, '')] = gl.getUniformLocation(p, info.name);
    }
    return { p, u };
  }
  function lin(rgb, out, k) {
    out[0] = Math.pow(rgb[0] / 255, 2.2) * k;
    out[1] = Math.pow(rgb[1] / 255, 2.2) * k;
    out[2] = Math.pow(rgb[2] / 255, 2.2) * k;
  }

  const BUDGET = { full: 3.2e6, home: 1.2e6, mini: 0.6e6, tile: 0.25e6 };
  const STEPS = { full: 72, home: 56, mini: 48, tile: 40 };
  const TAPS = { full: 16, home: 8, mini: 10, tile: 6 };
  const SHAPES = { hexagon: [6, 0.0], circle: [0, 0.0], square: [4, 0.0], 'twisted prism': [3, 0.16] };
  const EPOCH_LITE = [255, 236, 218];

  EpochViz.register({
    id: 'tunnel',
    name: 'Tunnel',
    description: 'A neon tunnel locked to the tempo: rings flare on the beat, the build streaks, the drop goes to warp.',
    kind: 'gl',
    accent: '255,106,26',
    settings: [
      { key: 'shape', label: 'Shape', type: 'select', options: ['hexagon', 'circle', 'square', 'twisted prism'], default: 'hexagon' },
      { key: 'speed', label: 'Speed', type: 'range', min: 0.5, max: 2, step: 0.1, default: 1 },
      { key: 'glow', label: 'Glow', type: 'range', min: 0.4, max: 1.6, step: 0.1, default: 1 },
      { key: 'bloom', label: 'Bloom', type: 'toggle', default: true },
    ],
    create(ctx) {
      const G = ctx.gl;
      const gl = G.gl;
      const scene = makeProgram(G, SCENE);
      const bright = makeProgram(G, BRIGHT);
      const blur = makeProgram(G, BLUR);
      const post = makeProgram(G, POST);
      const rt = G.createTarget(4, 4, { type: 'half' });
      const bA = G.createTarget(4, 4, { type: 'half' });
      const bB = G.createTarget(4, 4, { type: 'half' });
      let W = 0, H = 0, rw = 0, rh = 0, lastQ = '';

      function sizeTargets() {
        const q = ctx.quality;
        const sc = Math.min(1, Math.sqrt((BUDGET[q] || BUDGET.full) / Math.max(1, W * H)));
        rw = Math.max(2, Math.round(W * sc));
        rh = Math.max(2, Math.round(H * sc));
        rt.resize(rw, rh);
        bA.resize(Math.max(2, rw >> 2), Math.max(2, rh >> 2));
        bB.resize(Math.max(2, rw >> 2), Math.max(2, rh >> 2));
        lastQ = q;
      }

      const flash = new Float32Array(16);
      const acc = new Float32Array(3), sec = new Float32Array(3), lite = new Float32Array(3);
      const con = new Float32Array(3), bgc = new Float32Array(3);
      const SPACING = 1.0;

      let travel = 0, speed = 1, roll = 0, twist = 0;
      let secName = '', secAge = 0;
      let wBuild = 0, wDrop = 0, wBreak = 0, tension = 0, warp = 0, rail = 0, hatE = 0, kickE = 0;
      let lastPhase = 0;

      return {
        resize(w, h) {
          W = w; H = h;
          sizeTargets();
        },

        frame(audio, t, dt) {
          if (ctx.quality !== lastQ) sizeTargets();
          const S = ctx.settings;
          const K = ctx.intensity;
          const mode = ctx.mode;
          const q = ctx.quality;
          const home = mode === 'home';
          const calmK = home ? 0.5 : 1;
          const pal = ctx.palette;

          if (audio.section !== secName) { secName = audio.section; secAge = 0; }
          secAge += dt;
          const s = secName;
          const ease = 1 - Math.exp(-dt * 2);
          wBuild += ((s === 'build' ? 1 : 0) - wBuild) * ease;
          wDrop += ((s === 'drop' ? 1 : 0) - wDrop) * ease;
          wBreak += ((s === 'break' ? 1 : 0) - wBreak) * (1 - Math.exp(-dt * 1.2));
          const tgtT = s === 'build' ? clamp(Math.max(secAge / 14, (audio.air + audio.highMid) * 0.8 - 0.25)) : 0;
          tension += (tgtT - tension) * (1 - Math.exp(-dt * (s === 'build' ? 1.5 : 3)));
          if (audio.drop) warp = 1;
          warp *= Math.exp(-dt * 0.75);

          // speed locked to tempo + kicks & bass surge (slows naturally in quiet breaks)
          const bps = (audio.bpm || 120) / 60;
          const rpb = (0.35 + 0.65 * audio.level * K) * (1 - wBreak) + 0.12 * wBreak + 1.6 * tension * tension + 0.8 * wDrop;
          const tgtSpeed = (rpb + 1.15 * kickE * K + 0.45 * audio.bass * K) * bps * SPACING * (S.speed || 1) * calmK * (1 + 5.5 * warp * warp * (home ? 0.25 : 1));
          speed += (tgtSpeed - speed) * (1 - Math.exp(-dt * 12));
          travel += speed * dt;

          // roll and twist from mids & snares
          roll += dt * (0.04 + (audio.mid - 0.22) * 1.3 * K + rail * 0.85 * K) * calmK * (1 - 0.5 * wBreak);
          const shape = SHAPES[S.shape] || SHAPES.hexagon;
          twist += ((shape[1] + (audio.lowMid - 0.35) * 0.08 * K + 0.04 * kickE) - twist) * (1 - Math.exp(-dt * 5));

          // beat flashes: light both the near ring right at the camera AND the ahead ring for immediate punch + traveling wave
          if (audio.kick.hit || audio.beat || audio.beatPhase < lastPhase - 0.5) {
            const nearId = Math.round((travel + 1.1) / SPACING);
            const farId = Math.round((travel + 2.8) / SPACING);
            const fAmt = Math.min(1.5, 0.75 + 0.75 * Math.max(audio.kick.strength, audio.pulse * 0.7)) * (home ? 0.75 : 1);
            flash[((nearId % 16) + 16) % 16] = Math.max(flash[((nearId % 16) + 16) % 16], fAmt);
            flash[((farId % 16) + 16) % 16] = Math.max(flash[((farId % 16) + 16) % 16], fAmt * 0.85);
            kickE = Math.max(kickE, audio.kick.hit ? 0.65 + 0.55 * audio.kick.strength : 0.45);
          }
          lastPhase = audio.beatPhase;
          for (let i = 0; i < 16; i++) flash[i] *= Math.exp(-dt * 2.2);
          if (audio.snare.hit) rail = Math.max(rail, 0.75 + 0.75 * audio.snare.strength);
          rail *= Math.exp(-dt * 9);
          if (audio.hat.hit) hatE = Math.max(hatE, 0.55 + 0.65 * audio.hat.strength);
          hatE *= Math.exp(-dt * 12);
          kickE *= Math.exp(-dt * 8.5);

          lin(pal.rgb[0], acc, 1);
          lin(pal.rgb[1], sec, 1);
          lin(pal.id === 'epoch' ? EPOCH_LITE : pal.rgb[2], lite, 1);
          lin(pal.rgb[3], con, 1);
          lin(pal.bgRgb, bgc, 1);

          const glow = (S.glow || 1) * (home ? 0.75 : 1) * (0.82 + 0.55 * kickE * K + 0.35 * audio.bass * K);
          const streak = home ? 0 : clamp(tension * 1.1 + warp * 1.4 + 0.25 * wDrop + 0.28 * kickE);
          const wire = clamp(wBreak * 1.2);

          // ---- scene ----
          rt.bind();
          gl.useProgram(scene.p);
          const u = scene.u;
          gl.uniform2f(u.uRes, rw, rh);
          gl.uniform1f(u.uTime, t % 1000);
          gl.uniform1f(u.uTravel, travel);
          gl.uniform1f(u.uSides, shape[0]);
          gl.uniform1f(u.uTwist, twist);
          gl.uniform1f(u.uRoll, roll);
          gl.uniform1f(u.uBend, (0.55 + 0.25 * wBreak - 0.25 * warp) * (mode === 'mini' ? 0.6 : 1));
          gl.uniform1f(u.uRing, SPACING);
          gl.uniform1fv(u.uFlash, flash);
          gl.uniform1f(u.uRail, rail * calmK);
          gl.uniform1f(u.uWire, wire);
          gl.uniform1f(u.uStreak, streak);
          gl.uniform1f(u.uFov, (mode === 'mini' ? 0.95 : 1.05) - 0.35 * warp - 0.1 * tension - 0.08 * kickE * K);
          gl.uniform1f(u.uFog, 0.11 - 0.05 * wBreak + 0.03 * (home ? 1 : 0));
          gl.uniform1f(u.uGlow, glow);
          gl.uniform1f(u.uHat, hatE * calmK * (q === 'tile' ? 0.5 : 1));
          gl.uniform1i(u.uSteps, STEPS[q] || 56);
          gl.uniform3fv(u.uAcc, acc);
          gl.uniform3fv(u.uSec, sec);
          gl.uniform3fv(u.uLite, lite);
          gl.uniform3fv(u.uCon, con);
          gl.uniform3fv(u.uBg, bgc);
          G.drawFullscreen();

          // ---- bloom ----
          const bloomOn = S.bloom !== false && q !== 'tile';
          if (bloomOn) EpochVizBloom.blurBright(G, { bright, blur, rt, bA, bB, rw, rh, step: 1.5 });

          // ---- post: warp zoom blur + chroma, bloom, tonemap ----
          gl.bindFramebuffer(gl.FRAMEBUFFER, null);
          gl.viewport(0, 0, W, H);
          gl.useProgram(post.p);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, rt.texture);
          gl.uniform1i(post.u.uScene, 0);
          gl.activeTexture(gl.TEXTURE1);
          gl.bindTexture(gl.TEXTURE_2D, bA.texture);
          gl.uniform1i(post.u.uBloom, 1);
          gl.uniform1f(post.u.uBloomAmt, bloomOn ? 0.7 + 0.4 * wDrop : 0);
          const zoom = home ? 0 : 0.32 * warp + 0.06 * tension + 0.065 * kickE * K;
          gl.uniform1f(post.u.uZoom, zoom);
          gl.uniform1f(post.u.uChroma, home ? 0 : 0.05 * warp + 0.008 * tension + 0.01 * kickE * K);
          gl.uniform1i(post.u.uTaps, TAPS[q] || 8);
          // drop lift capped (+25%); kicks add crisp localized pulse
          gl.uniform1f(post.u.uExpo, (home ? 0.72 : 1.1) * (1 + 0.25 * warp * warp + 0.18 * kickE * K));
          gl.uniform1f(post.u.uTime, t % 100);
          gl.uniform1f(post.u.uVig, home ? 1.0 : 0.7);
          G.drawFullscreen();
        },

        dispose() {
          rt.dispose();
          bA.dispose();
          bB.dispose();
        },
      };
    },
  });
})();
