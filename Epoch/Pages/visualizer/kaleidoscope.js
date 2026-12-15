/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
(function () {
  'use strict';
  const { TAU, clamp } = EpochViz.util;

  // Shards live in log-polar space inside one mirrored wedge, so they shrink toward the
  // centre forever (crisp at every depth). A feedback buffer, zoomed and twisted each
  // frame, adds glowing echo trails behind them.
  const FEEDBACK_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform sampler2D u_prev;
uniform vec2 u_res;
uniform float u_t, u_N, u_rot, u_zoom, u_twist, u_decay, u_C, u_flow, u_density, u_style;
uniform float u_lead, u_glint, u_gseed, u_dropR, u_dropA, u_bass, u_bright, u_fb, u_kick;
uniform vec2 u_off;
uniform vec3 u_pal[5];
uniform vec3 u_L;
#define TAU 6.28318530718

float h1(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
vec2 h2(vec2 p) { float n = h1(p); return vec2(n, h1(p + n + 17.1)); }
mat2 rot(float a) { float c = cos(a), s = sin(a); return mat2(c, -s, s, c); }

vec3 jewel(float h) {
  return h < 0.4 ? u_pal[0] : h < 0.6 ? u_pal[1] : h < 0.76 ? u_pal[3] : h < 0.9 ? u_pal[4] : u_pal[2];
}

// Mirror-fold into the fundamental wedge; returns (r, a) with a in [0, seg/2]
vec2 fold(vec2 p) {
  float seg = TAU / u_N;
  float a = mod(atan(p.y, p.x) - u_rot, seg);
  return vec2(length(p), abs(a - seg * 0.5));
}

// Shard / crystal facet: returns colour (rgb) + coverage (a)
vec4 facet(vec2 cid, vec2 toC, float edge, float fw, float sides) {
  float vis = step(h1(cid + 7.31), u_density);
  vec3 base = jewel(h1(cid + 1.73));
  // cut-gem: split the cell into pyramid facets around its centre
  float fa = atan(toC.y, toC.x);
  float k = TAU / sides;
  float fi = floor(fa / k);
  float fc = (fi + 0.5) * k + h1(cid + 9.1) * 0.6;
  vec3 n = normalize(vec3(-cos(fc), -sin(fc), 1.25 + h1(cid) * 0.8));
  float diff = 0.1 + 0.9 * max(dot(n, u_L), 0.0);
  float spec = pow(max(reflect(-u_L, n).z, 0.0), 36.0);
  float mf = mod(fa, k);
  float seam = min(mf, k - mf) * length(toC);
  float seamL = 1.0 - smoothstep(0.0, fw * 1.2, seam);
  vec3 deep = base * base * 1.25;
  float fres = smoothstep(0.0, 0.55, length(toC));
  vec3 col = mix(deep * 0.55, base, diff) * (0.75 + 0.45 * fres) * diff * 1.25 + spec * mix(base, vec3(1.0), 0.6) * 1.1;
  col *= 1.0 - seamL * 0.35;
  // light catching the bevelled rim, or dark lead in stained-glass mode
  float rim = 1.0 - smoothstep(0.0, 0.05 + fw, edge);
  vec2 ed = normalize(-toC + 1e-5);
  float rl = 0.25 + 1.6 * pow(max(dot(ed, normalize(u_L.xy + 1e-4)), 0.0), 3.0);
  col += rim * rl * mix(base, vec3(1.0), 0.55) * 0.6 * (1.0 - u_lead);
  float leadW = 0.07 * u_lead;
  float lead = 1.0 - smoothstep(leadW, leadW + fw * 1.5, edge);
  vec3 glass = base * (0.55 + 0.45 * diff) * (0.85 + 0.3 * h1(cid + 4.0));
  col = mix(col, glass, u_lead * 0.7);
  col *= 1.0 - lead * 0.92;
  // hat glints: a few cells flash a tiny star on their apex
  float gh = h1(cid + u_gseed);
  float gd = length(toC);
  float star = exp(-gd * gd * 90.0) + 0.5 * exp(-abs(toC.x) * 60.0 - abs(toC.y) * 6.0) + 0.5 * exp(-abs(toC.y) * 60.0 - abs(toC.x) * 6.0);
  col += step(0.86, gh) * u_glint * star * mix(base, vec3(1.0), 0.7) * 1.1;
  float gap = 0.025 * (1.0 - u_lead);
  float cov = max(vis, u_lead) * smoothstep(gap, gap + fw, edge);
  return vec4(col, cov);
}

vec4 shards(vec2 x, float fw) {
  vec2 n = floor(x), f = fract(x);
  vec2 mg, mr; float md = 8.0;
  for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
    vec2 g = vec2(i, j);
    vec2 oo = h2(n + g);
    oo = 0.5 + 0.38 * sin(u_t * 0.35 + TAU * oo);
    vec2 r = g + oo - f;
    float d = dot(r, r);
    if (d < md) { md = d; mr = r; mg = g; }
  }
  md = 8.0;
  for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
    vec2 g = mg + vec2(i, j);
    vec2 oo = h2(n + g);
    oo = 0.5 + 0.38 * sin(u_t * 0.35 + TAU * oo);
    vec2 r = g + oo - f;
    if (dot(mr - r, mr - r) > 1e-5) md = min(md, dot(0.5 * (mr + r), normalize(r - mr)));
  }
  vec2 cid = n + mg;
  return facet(cid, mr, md, fw, 4.0 + floor(h1(cid + 2.2) * 3.0));
}

vec4 crystal(vec2 x, float fw) {
  // equilateral triangle lattice
  vec2 s = vec2(x.x + x.y * 0.57735, x.y * 1.1547);
  vec2 c = floor(s), f = fract(s);
  float up = step(1.0, f.x + f.y);
  vec2 cid = c * 2.0 + up;
  float e = up > 0.5 ? min(min(1.0 - f.x, 1.0 - f.y), f.x + f.y - 1.0) : min(min(f.x, f.y), 1.0 - f.x - f.y);
  vec2 ctr = up > 0.5 ? vec2(2.0 / 3.0) : vec2(1.0 / 3.0);
  vec2 d = ctr - f;
  vec2 toC = vec2(d.x + d.y * 0.5, d.y * 0.866);
  return facet(cid, toC, e * 0.866, fw, 3.0);
}

vec4 petals(vec2 x, float fw) {
  // rings of petals: x.x is log-radius, x.y is the wedge angle
  float ring = floor(x.x);
  float fu = fract(x.x);
  float cnt = 1.0 + floor(h1(vec2(ring, 3.0)) * 2.0);
  float ay = x.y * cnt;
  float pi = floor(ay);
  float fy = fract(ay) - 0.5;
  vec2 cid = vec2(ring, pi);
  float wdt = pow(sin(3.14159 * fu), 0.65) * 0.46;
  float edge = (wdt - abs(fy)) / cnt;
  vec3 base = jewel(h1(cid + 1.73));
  float vis = step(h1(cid + 7.31), u_density + 0.15);
  float vein = 1.0 - smoothstep(0.0, fw * 1.5, abs(fy) / cnt - 0.004);
  float shade = 0.45 + 0.55 * (1.0 - abs(fy) / max(wdt, 0.01)) * smoothstep(0.0, 0.6, fu);
  vec3 col = base * shade * 1.2 + vein * mix(base, vec3(1.0), 0.6) * 0.35;
  col += (1.0 - smoothstep(0.0, 0.03 + fw, edge)) * mix(base, vec3(1.0), 0.5) * 0.5 * (1.0 - u_lead);
  float leadW = 0.05 * u_lead;
  col *= 1.0 - (1.0 - smoothstep(leadW, leadW + fw * 1.5, edge)) * 0.9;
  float gh = h1(cid + u_gseed);
  vec2 tip = vec2((fu - 0.85) * 3.0, fy);
  col += step(0.82, gh) * u_glint * exp(-dot(tip, tip) * 40.0) * mix(base, vec3(1.0), 0.7);
  return vec4(col, vis * smoothstep(0.0, fw, edge));
}

void main() {
  vec2 p = (gl_FragCoord.xy - 0.5 * u_res) / u_res.y;
  vec2 ra = fold(p);
  float r = ra.x;

  // feedback: sample the previous (symmetric) frame closer to the centre and twisted
  vec2 q = rot(u_twist) * p * u_zoom;
  vec3 prev = texture(u_prev, q * vec2(u_res.y / u_res.x, 1.0) + 0.5).rgb;
  vec3 col = prev * u_decay * u_fb;

  // log-polar shard space
  vec2 x = vec2(log(max(r, 1e-4)) - u_flow, ra.y) * u_C + u_off;
  float fw = max(fwidth(x.x), fwidth(x.y));
  vec4 s = u_style < 0.5 ? shards(x, fw) : u_style < 1.5 ? petals(x, fw) : crystal(x, fw);
  float depth = smoothstep(0.015, 0.2, r);
  s.a *= depth;
  s.rgb *= u_bright * (0.55 + 0.45 * smoothstep(0.0, 0.5, r));
  col = mix(col, s.rgb, s.a);

  // central jewel and drop shock ring (fed back into the tunnel)
  float core = exp(-r * r * (640.0 - 340.0 * u_bass - 160.0 * u_kick)) * (0.14 + 0.65 * u_bass + 0.62 * u_kick);
  col += core * mix(u_pal[0], u_pal[1], 0.45) * u_bright;
  float ringD = abs(r - u_dropR);
  col += u_dropA * u_dropA * exp(-ringD * ringD * 2500.0) * mix(u_pal[1], u_pal[2], 0.35) * 0.55;
  o = vec4(min(col, vec3(4.0)), 1.0);
}`;

  const DOWN_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform sampler2D u_src;
uniform vec2 u_px;
void main() {
  vec3 c = texture(u_src, v_uv + u_px * vec2(-1.0, -1.0)).rgb + texture(u_src, v_uv + u_px * vec2(1.0, -1.0)).rgb
         + texture(u_src, v_uv + u_px * vec2(-1.0, 1.0)).rgb + texture(u_src, v_uv + u_px * vec2(1.0, 1.0)).rgb;
  c *= 0.25;
  o = vec4(max(c - 0.55, 0.0), 1.0);
}`;

  const DISPLAY_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform sampler2D u_src;
uniform sampler2D u_glow;
uniform vec2 u_gpx;
uniform vec2 u_res;
uniform vec3 u_bg;
uniform float u_glowAmt, u_expo;
void main() {
  vec3 c = texture(u_src, v_uv).rgb;
  vec3 g = vec3(0.0);
  if (u_glowAmt > 0.0) {
    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) {
      float w = (i == 0 && j == 0) ? 0.25 : (i == 0 || j == 0) ? 0.125 : 0.0625;
      g += texture(u_glow, v_uv + vec2(i, j) * u_gpx * 2.5).rgb * w;
    }
  }
  c += g * u_glowAmt;
  c = 1.0 - exp(-c * u_expo);
  vec2 p = (v_uv - 0.5) * vec2(u_res.x / u_res.y, 1.0);
  float vig = 1.0 - smoothstep(0.45, 1.05, length(p));
  c *= 0.35 + 0.65 * vig;
  o = vec4(u_bg + c * (1.0 - u_bg), 1.0);
}`;

  function locs(gl, prog, names) {
    const L = {};
    for (const n of names) L[n] = gl.getUniformLocation(prog, n);
    return L;
  }

  EpochViz.register({
    id: 'kaleidoscope',
    name: 'Kaleidoscope',
    description: 'Infinite mirrored shards that spin on the kick, re-tile on the snare and burst on the drop.',
    kind: 'gl',
    accent: '255,106,26',
    settings: [
      { key: 'style', label: 'Style', type: 'select', options: ['shards', 'petals', 'crystal'], default: 'shards' },
      { key: 'segments', label: 'Segments', type: 'select', options: ['auto', '6', '8', '12'], default: 'auto' },
      { key: 'feedback', label: 'Feedback', type: 'range', min: 0, max: 1, step: 0.05, default: 0.7 },
    ],
    create(ctx) {
      const G = ctx.gl;
      const gl = G.gl;
      const fbProg = G.createFullscreenProgram(FEEDBACK_FS);
      const downProg = G.createFullscreenProgram(DOWN_FS);
      const dispProg = G.createFullscreenProgram(DISPLAY_FS);
      const UF = locs(gl, fbProg, ['u_prev', 'u_res', 'u_t', 'u_N', 'u_rot', 'u_zoom', 'u_twist', 'u_decay', 'u_C', 'u_flow',
        'u_density', 'u_style', 'u_lead', 'u_glint', 'u_gseed', 'u_dropR', 'u_dropA', 'u_bass', 'u_bright', 'u_fb', 'u_kick',
        'u_off', 'u_pal', 'u_L']);
      const UD = locs(gl, downProg, ['u_src', 'u_px']);
      const UP = locs(gl, dispProg, ['u_src', 'u_glow', 'u_gpx', 'u_res', 'u_bg', 'u_glowAmt', 'u_expo']);

      let pp = null, small = null;
      let W = 0, H = 0, bw = 0, bh = 0, fresh = true;
      const palArr = new Float32Array(15);
      const bgArr = new Float32Array(3);
      let palId = '';

      // motion state
      let N = 6, rot = 0, rotT = 0, flow = 0, twist = 0;
      let offX = 0, offY = 0, offTX = 0, offTY = 0, lastRetile = -1;
      let glint = 0, gseed = 0, dropA = 0, dropR = 0, burst = 0, lead = 0, bright = 0.8, density = 0.5;
      let tension = 0, secAge = 0, sec = '', kickE = 0;
      let lx = 0.4, ly = 0.5;

      function syncPalette() {
        const pal = ctx.palette;
        if (pal.id === palId) return;
        palId = pal.id;
        for (let i = 0; i < 5; i++) {
          let c = pal.rgb[i];
          // Epoch Next: swap the cream slot for a deep teal so the jewel set has a cool counterpoint
          if (pal.id === 'dot' && i === 2) c = [40, 190, 176];
          palArr[i * 3] = c[0] / 255;
          palArr[i * 3 + 1] = c[1] / 255;
          palArr[i * 3 + 2] = c[2] / 255;
        }
        bgArr[0] = pal.bgRgb[0] / 255;
        bgArr[1] = pal.bgRgb[1] / 255;
        bgArr[2] = pal.bgRgb[2] / 255;
      }

      function bufScale() {
        const q = ctx.quality;
        const px = W * H;
        if (q === 'full') return Math.min(1, Math.sqrt(3.2e6 / px));
        if (q === 'home') return Math.min(0.8, Math.sqrt(2e6 / px));
        return 1;
      }

      let first = true;
      return {
        resize(w, h) {
          W = w; H = h;
          const s = bufScale();
          bw = Math.max(2, Math.round(W * s));
          bh = Math.max(2, Math.round(H * s));
          if (!pp) {
            pp = G.createPingPong(bw, bh, { type: 'half' });
            small = G.createTarget(Math.max(2, bw >> 2), Math.max(2, bh >> 2), { type: 'half' });
          } else {
            pp.resize(bw, bh);
            small.resize(Math.max(2, bw >> 2), Math.max(2, bh >> 2));
          }
          fresh = true;
        },

        frame(audio, t, dt) {
          if (!pp) return;
          syncPalette();
          const K = ctx.intensity;
          const mode = ctx.mode;
          const sdt = first ? 100 : dt; // first frame snaps smoothed values to their targets
          const q = ctx.quality;
          const home = mode === 'home';
          const small_ = q === 'mini' || q === 'tile';
          const calmK = home ? 0.5 : 1;
          const S = ctx.settings;

          // section tracking
          const s = audio.section;
          if (s !== sec) { sec = s; secAge = 0; }
          secAge += dt;
          const tgtTension = s === 'build' ? clamp(0.35 + secAge / 10 + (audio.air - 0.3) * 1.2) : s === 'drop' ? 1 : 0;
          tension += (tgtTension - tension) * Math.min(1, sdt * (s === 'build' ? 1.5 : 0.8));

          // segments
          const seg = S.segments || 'auto';
          let nT = seg === 'auto' ? (s === 'drop' ? 12 : s === 'build' ? 8 : 6) : +seg;
          if (small_ && nT > 8 && q === 'tile') nT = 8;
          if (nT !== N) {
            N = nT;
            offTX += 0.5; // re-seat the shards as the symmetry changes
          }

          // kick: crisp rotational snap + radial pulse (beat-locked feel)
          const seg2 = TAU / N;
          if (audio.kick.hit) {
            rotT += seg2 * (0.18 + 0.24 * audio.kick.strength) * K * calmK * (s === 'break' ? 0.35 : 1);
            kickE = Math.max(kickE, 0.55 + 0.45 * audio.kick.strength);
          }
          kickE *= Math.exp(-dt * 8.5);
          rotT += dt * (0.02 + 0.08 * audio.level) * calmK;
          rot += (rotT - rot) * Math.min(1, sdt * 18);

          // snare: crisp lattice re-tile + flash
          if (audio.snare.hit && t - lastRetile > 0.14) {
            lastRetile = t;
            const r1 = ctx.rand(), r2 = ctx.rand();
            offTX += (0.45 + r1 * 0.55) * (r1 > 0.5 ? 1 : -1) * calmK;
            offTY += (0.28 + r2 * 0.45) * calmK;
            glint = Math.max(glint, 0.75 * audio.snare.strength);
            gseed = Math.floor(ctx.rand() * 997);
          }
          offX += (offTX - offX) * Math.min(1, sdt * 16);
          offY += (offTY - offY) * Math.min(1, sdt * 16);

          // hat: glint a fresh random set of shards
          if (audio.hat.hit) {
            glint = Math.max(glint, Math.min(1.2, 0.65 + 0.7 * audio.hat.strength));
            gseed = Math.floor(ctx.rand() * 997);
          }
          glint *= Math.exp(-dt * 10);

          // drop: zoom burst + shock ring
          if (audio.drop) {
            burst = 1;
            dropA = 1;
            dropR = 0.02;
          }
          burst = Math.max(0, burst - dt * 0.7);
          dropA = Math.max(0, dropA - dt * 0.55);
          dropR += dt * (0.5 + burst * 0.9);

          // flow (fly-in speed) and twist driven dynamically by bass, kicks, and mids
          const base = s === 'break' ? 0.03 : s === 'calm' || s === 'intro' ? 0.08 : s === 'build' ? 0.14 + tension * 0.38 : 0.34;
          const speed = (base + audio.bass * 0.48 * K + kickE * 0.65 * K + burst * burst * 2.6) * calmK;
          flow += dt * speed;
          twist = dt * (0.02 + audio.mid * 0.24 * K + kickE * 0.16 * K + tension * 0.12) * calmK * (s === 'break' ? 0.3 : 1);

          const leadT = s === 'break' ? 1 : 0;
          lead += (leadT - lead) * Math.min(1, sdt * 1.2);
          const brightT = (s === 'drop' ? 0.96 : s === 'build' ? 0.72 + tension * 0.24 : s === 'break' ? 0.60 : 0.64) * (home ? 0.75 : 1);
          bright += (brightT - bright) * Math.min(1, sdt * 3);
          const densT = s === 'drop' ? 0.56 : s === 'build' ? 0.42 + tension * 0.25 : 0.34;
          density += (densT + 0.22 * audio.level - density) * Math.min(1, sdt * 5);

          const fbAmt = S.feedback !== undefined ? +S.feedback : 0.7;
          const decayBase = 0.86 + 0.12 * fbAmt; // per 60 Hz frame
          const decay = Math.pow(decayBase, dt * 60) * (s === 'break' ? 0.97 : 1);
          const zoom = Math.exp(-speed * dt * (1.05 + fbAmt * 0.30)) * (1 - 0.018 * kickE * calmK);
          const style = S.style === 'petals' ? 1 : S.style === 'crystal' ? 2 : 0;
          const C = (small_ ? 3.2 : 4.2) + N * 0.18;

          lx = Math.cos(t * 0.21) * 0.55;
          ly = Math.sin(t * 0.17) * 0.55;
          const lz = 0.75, ll = Math.hypot(lx, ly, lz);

          // pass 1: feedback
          if (fresh) {
            pp.clear(0, 0, 0, 1);
            fresh = false;
          }
          pp.write.bind();
          gl.useProgram(fbProg);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, pp.read.texture);
          gl.uniform1i(UF.u_prev, 0);
          gl.uniform2f(UF.u_res, bw, bh);
          gl.uniform1f(UF.u_t, t * calmK);
          gl.uniform1f(UF.u_N, N);
          gl.uniform1f(UF.u_rot, rot);
          gl.uniform1f(UF.u_zoom, zoom);
          gl.uniform1f(UF.u_twist, twist);
          gl.uniform1f(UF.u_decay, decay);
          gl.uniform1f(UF.u_C, C);
          gl.uniform1f(UF.u_flow, flow);
          gl.uniform1f(UF.u_density, density);
          gl.uniform1f(UF.u_style, style);
          gl.uniform1f(UF.u_lead, lead);
          gl.uniform1f(UF.u_glint, glint * (home ? 0.4 : 1) * Math.min(1.3, K));
          gl.uniform1f(UF.u_gseed, gseed);
          gl.uniform1f(UF.u_dropR, dropR);
          gl.uniform1f(UF.u_dropA, dropA * (home ? 0.4 : 1));
          gl.uniform1f(UF.u_bass, clamp(audio.bass * K));
          gl.uniform1f(UF.u_bright, bright * (0.78 + 0.38 * kickE * K + 0.28 * audio.level));
          gl.uniform1f(UF.u_fb, fbAmt > 0.01 ? 1 : 0);
          gl.uniform1f(UF.u_kick, kickE * calmK);
          gl.uniform2f(UF.u_off, offX, offY);
          gl.uniform3fv(UF.u_pal, palArr);
          gl.uniform3f(UF.u_L, lx / ll, ly / ll, lz / ll);
          G.drawFullscreen();
          pp.swap();

          // pass 2: glow source
          const glow = !small_;
          if (glow) {
            small.bind();
            gl.useProgram(downProg);
            gl.bindTexture(gl.TEXTURE_2D, pp.read.texture);
            gl.uniform1i(UD.u_src, 0);
            gl.uniform2f(UD.u_px, 1.5 / bw, 1.5 / bh);
            G.drawFullscreen();
          }

          // pass 3: display
          gl.bindFramebuffer(gl.FRAMEBUFFER, null);
          gl.viewport(0, 0, W, H);
          gl.useProgram(dispProg);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, pp.read.texture);
          gl.uniform1i(UP.u_src, 0);
          gl.activeTexture(gl.TEXTURE1);
          gl.bindTexture(gl.TEXTURE_2D, small.texture);
          gl.uniform1i(UP.u_glow, 1);
          gl.uniform2f(UP.u_gpx, 1 / small.width, 1 / small.height);
          gl.uniform2f(UP.u_res, W, H);
          gl.uniform3fv(UP.u_bg, bgArr);
          gl.uniform1f(UP.u_glowAmt, glow ? (home ? 0.35 : 0.6 + 0.3 * burst) : 0);
          gl.uniform1f(UP.u_expo, 1.15 + 0.28 * burst + 0.24 * kickE * calmK);
          G.drawFullscreen();
          first = false;
        },

        dispose() {
          if (pp) pp.dispose();
          if (small) small.dispose();
          pp = null;
          small = null;
        },
      };
    },
  });
})();
