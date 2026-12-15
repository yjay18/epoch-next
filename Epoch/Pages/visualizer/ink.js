/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Ink — a GPU stable-fluids simulation (advection, divergence, Jacobi pressure,
 * vorticity confinement, buoyancy) carrying three dyes: pale smoke, a dedicated
 * accent "thread", and a contrast ink. Rendered as lit, self-shadowed volume.
 * Kicks burst dye from drifting emitters, snares shear vortex pairs, hats add
 * fine turbulence, the build winds up a swirl and the drop blooms the frame.
 */
(function () {
  'use strict';
  const { clamp, lerp } = EpochViz.util;

  const MAXS = 16;
  const EPOCH_SMOKE = [236, 230, 222];
  const HEAD = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
`;

  const ADVECT = HEAD + `
uniform sampler2D uVel;
uniform sampler2D uSrc;
uniform float uDt;
uniform vec4 uDiss;
uniform float uEdge;
uniform float uFloor;
uniform float uAspect;
void main() {
  vec2 v = texture(uVel, v_uv).xy;
  vec2 c = v_uv - uDt * v * vec2(1.0 / uAspect, 1.0);
  o = texture(uSrc, c) / (1.0 + uDiss * uDt);
  // dye fades against the walls instead of piling up
  vec2 e2 = min(v_uv, 1.0 - v_uv) * vec2(uAspect, 1.0);
  o *= 1.0 - uEdge * uDt * (1.0 - smoothstep(0.0, 0.08, min(e2.x, e2.y)));
  // linear floor decay clears the faint haze that exponential decay leaves behind
  o = max(o - uFloor * uDt, vec4(0.0));
}`;

  const CURL = HEAD + `
uniform sampler2D uVel;
uniform vec2 uTx;
void main() {
  float L = texture(uVel, v_uv - vec2(uTx.x, 0.0)).y;
  float R = texture(uVel, v_uv + vec2(uTx.x, 0.0)).y;
  float B = texture(uVel, v_uv - vec2(0.0, uTx.y)).x;
  float T = texture(uVel, v_uv + vec2(0.0, uTx.y)).x;
  o = vec4(0.5 * (R - L - T + B), 0.0, 0.0, 1.0);
}`;

  const VORT = HEAD + `
uniform sampler2D uVel;
uniform sampler2D uCurl;
uniform vec2 uTx;
uniform float uEps;
uniform float uDt;
void main() {
  float L = texture(uCurl, v_uv - vec2(uTx.x, 0.0)).x;
  float R = texture(uCurl, v_uv + vec2(uTx.x, 0.0)).x;
  float B = texture(uCurl, v_uv - vec2(0.0, uTx.y)).x;
  float T = texture(uCurl, v_uv + vec2(0.0, uTx.y)).x;
  float C = texture(uCurl, v_uv).x;
  vec2 f = 0.5 * vec2(abs(T) - abs(B), abs(R) - abs(L));
  f /= length(f) + 1e-5;
  f *= uEps * C * vec2(1.0, -1.0);
  vec2 v = texture(uVel, v_uv).xy + f * uDt;
  o = vec4(clamp(v, -6.0, 6.0), 0.0, 1.0);
}`;

  const DIV = HEAD + `
uniform sampler2D uVel;
uniform vec2 uTx;
void main() {
  float L = texture(uVel, v_uv - vec2(uTx.x, 0.0)).x;
  float R = texture(uVel, v_uv + vec2(uTx.x, 0.0)).x;
  float B = texture(uVel, v_uv - vec2(0.0, uTx.y)).y;
  float T = texture(uVel, v_uv + vec2(0.0, uTx.y)).y;
  vec2 C = texture(uVel, v_uv).xy;
  // solid walls: reflect velocity at the borders
  if (v_uv.x - uTx.x < 0.0) L = -C.x;
  if (v_uv.x + uTx.x > 1.0) R = -C.x;
  if (v_uv.y - uTx.y < 0.0) B = -C.y;
  if (v_uv.y + uTx.y > 1.0) T = -C.y;
  o = vec4(0.5 * (R - L + T - B), 0.0, 0.0, 1.0);
}`;

  const SCALE = HEAD + `
uniform sampler2D uSrc;
uniform float uK;
void main() { o = texture(uSrc, v_uv) * uK; }`;

  const JACOBI = HEAD + `
uniform sampler2D uP;
uniform sampler2D uDiv;
uniform vec2 uTx;
void main() {
  float L = texture(uP, v_uv - vec2(uTx.x, 0.0)).x;
  float R = texture(uP, v_uv + vec2(uTx.x, 0.0)).x;
  float B = texture(uP, v_uv - vec2(0.0, uTx.y)).x;
  float T = texture(uP, v_uv + vec2(0.0, uTx.y)).x;
  float d = texture(uDiv, v_uv).x;
  o = vec4((L + R + B + T - d) * 0.25, 0.0, 0.0, 1.0);
}`;

  const GRAD = HEAD + `
uniform sampler2D uP;
uniform sampler2D uVel;
uniform vec2 uTx;
void main() {
  float L = texture(uP, v_uv - vec2(uTx.x, 0.0)).x;
  float R = texture(uP, v_uv + vec2(uTx.x, 0.0)).x;
  float B = texture(uP, v_uv - vec2(0.0, uTx.y)).x;
  float T = texture(uP, v_uv + vec2(0.0, uTx.y)).x;
  vec2 v = texture(uVel, v_uv).xy - vec2(R - L, T - B);
  o = vec4(v, 0.0, 1.0);
}`;

  // forces: splats, build swirl, ambient drift, smoke buoyancy
  const FORCE = HEAD + `
uniform sampler2D uVel;
uniform sampler2D uDye;
uniform vec4 uS[${MAXS}];   // x, y, radius^2, unused
uniform vec4 uF[${MAXS}];   // fx, fy
uniform int uN;
uniform float uAspect;
uniform float uSwirl;
uniform vec2 uSwirlC;
uniform float uDrift;
uniform float uBuoy;
uniform float uTime;
uniform float uDt;
float h21(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
float vnoise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(h21(i), h21(i + vec2(1, 0)), f.x), mix(h21(i + vec2(0, 1)), h21(i + vec2(1, 1)), f.x), f.y);
}
void main() {
  vec2 v = texture(uVel, v_uv).xy;
  vec2 p = v_uv * vec2(uAspect, 1.0);
  for (int i = 0; i < ${MAXS}; i++) {
    if (i >= uN) break;
    vec2 d = p - uS[i].xy * vec2(uAspect, 1.0);
    v += uF[i].xy * exp(-dot(d, d) / uS[i].z);
  }
  vec2 c = p - uSwirlC * vec2(uAspect, 1.0);
  float r2 = dot(c, c);
  v += uSwirl * vec2(-c.y, c.x) * exp(-r2 * 6.0) * uDt;
  // gentle drift: curl of a slow value-noise field
  vec2 q = p * 2.2 + vec2(uTime * 0.05, -uTime * 0.03);
  float e = 0.05;
  float n0 = vnoise(q), nx = vnoise(q + vec2(e, 0.0)), ny = vnoise(q + vec2(0.0, e));
  v += uDrift * vec2(ny - n0, -(nx - n0)) / e * uDt;
  float smoke = dot(texture(uDye, v_uv), vec4(1.0, 0.6, 0.6, 0.8));
  v.y += uBuoy * smoke * uDt;
  o = vec4(v, 0.0, 1.0);
}`;

  const DYE = HEAD + `
uniform sampler2D uDye;
uniform vec4 uS[${MAXS}];
uniform vec4 uC[${MAXS}];
uniform int uN;
uniform float uAspect;
void main() {
  vec4 d = texture(uDye, v_uv);
  vec2 p = v_uv * vec2(uAspect, 1.0);
  for (int i = 0; i < ${MAXS}; i++) {
    if (i >= uN) break;
    vec2 q = p - uS[i].xy * vec2(uAspect, 1.0);
    d += uC[i] * exp(-dot(q, q) / uS[i].w);
  }
  o = min(d, vec4(4.0));
}`;

  const DISPLAY = HEAD + `
uniform sampler2D uDye;
uniform vec2 uTx;          // dye texel
uniform vec3 uBg;
uniform vec3 uSmoke;
uniform vec3 uAcc;
uniform vec3 uCon;
uniform vec3 uSecC;
uniform vec3 uGlowC;
uniform float uGain;
uniform float uLit;
uniform float uGlow;
uniform float uAspect;
uniform float uTime;
float dens(vec2 uv) { vec4 d = texture(uDye, uv); return log(1.0 + 1.4 * (d.r + d.g * 0.7 + d.b + d.a)); }
void main() {
  vec4 d = texture(uDye, v_uv);
  float D = d.r + d.g * 0.7 + d.b + d.a;
  vec2 c = (v_uv - 0.5) * vec2(uAspect, 1.0);
  vec3 bg = uBg * (1.0 + 0.6 * exp(-dot(c, c) * 1.4)) + uGlowC * 0.012 * exp(-dot(c, c) * 2.0);

  // absorption-style colour per dye
  vec4 a = vec4(1.0) - exp(-d * vec4(1.5, 2.2, 1.4, 1.5));
  vec3 col = (uSmoke * a.r + uAcc * a.g * 1.5 + uCon * a.b + uSecC * a.a) * 1.9;
  float cover = 1.0 - exp(-D * 1.6);

  if (uLit > 0.5) {
    // treat density as a height field for a soft key light
    float s = 1.2;
    float dx = dens(v_uv + vec2(uTx.x * s, 0.0)) - dens(v_uv - vec2(uTx.x * s, 0.0));
    float dy = dens(v_uv + vec2(0.0, uTx.y * s)) - dens(v_uv - vec2(0.0, uTx.y * s));
    vec3 n = normalize(vec3(-dx * 1.3, -dy * 1.3, 1.0));
    vec3 L = normalize(vec3(-0.45, 0.6, 0.66));
    float diff = clamp(dot(n, L), 0.0, 1.0);
    // self-shadowing: accumulate density toward the light
    vec2 ld = normalize(L.xy) * vec2(1.0 / uAspect, 1.0) * 0.012;
    float occ = 0.0;
    for (int i = 1; i <= 6; i++) occ += dens(v_uv + ld * float(i) * (1.0 + float(i) * 0.35));
    float T = exp(-occ * 0.2);
    float spec = pow(clamp(dot(reflect(-L, n), vec3(0.0, 0.0, 1.0)), 0.0, 1.0), 24.0);
    col *= (0.55 + 0.65 * diff) * mix(0.6, 1.08, T);
    col += (uSmoke * 0.5 + 0.5) * spec * 0.22 * cover;
    // thin dye edges glow slightly (forward scattering)
    col += uAcc * a.g * (1.0 - a.g) * 0.5;
  }

  // soft glow of the accent thread
  if (uGlow > 0.0) {
    float g = 0.0;
    for (int i = 0; i < 8; i++) {
      float ang = float(i) * 0.785 + 0.3;
      vec2 off = vec2(cos(ang), sin(ang)) * vec2(1.0 / uAspect, 1.0) * 0.035;
      g += texture(uDye, v_uv + off).g + texture(uDye, v_uv + off * 2.2).g * 0.6;
    }
    col += uAcc * (1.0 - exp(-g * 0.08)) * uGlow;
  }

  vec3 outc = bg * (1.0 - cover * 0.85) + col * uGain;
  outc = 1.0 - exp(-outc * 1.15);
  float vig = 1.0 - 0.55 * dot(c, c);
  outc *= vig;
  float gr = fract(sin(dot(gl_FragCoord.xy + uTime, vec2(12.9898, 78.233))) * 43758.5453);
  outc += (gr - 0.5) / 255.0;
  o = vec4(outc, 1.0);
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

  const SIM = { full: 176, home: 128, mini: 96, tile: 80 };
  const DYE_RES = { full: 900, home: 560, mini: 400, tile: 300 };
  const ITERS = { full: 24, home: 16, mini: 12, tile: 8 };
  const DETAIL = { low: 0.7, medium: 1, high: 1.35 };

  EpochViz.register({
    id: 'ink',
    name: 'Ink',
    description: 'A real fluid simulation: kicks burst ink, hats stir it, and the drop blooms the frame. One thread of orange.',
    kind: 'gl',
    accent: '255,106,26',
    settings: [
      { key: 'swirl', label: 'Swirl', type: 'range', min: 0, max: 2, step: 0.1, default: 1 },
      { key: 'linger', label: 'Linger', type: 'range', min: 0.3, max: 2, step: 0.1, default: 1 },
      { key: 'lighting', label: 'Volumetric light', type: 'toggle', default: true },
      { key: 'detail', label: 'Detail', type: 'select', options: ['low', 'medium', 'high'], default: 'medium' },
    ],
    create(ctx) {
      const G = ctx.gl;
      const gl = G.gl;
      const rand = ctx.rand;
      const P = {
        advect: makeProgram(G, ADVECT),
        curl: makeProgram(G, CURL),
        vort: makeProgram(G, VORT),
        div: makeProgram(G, DIV),
        scale: makeProgram(G, SCALE),
        jacobi: makeProgram(G, JACOBI),
        grad: makeProgram(G, GRAD),
        force: makeProgram(G, FORCE),
        dye: makeProgram(G, DYE),
        display: makeProgram(G, DISPLAY),
      };

      let vel = null, dye = null, prs = null;
      const divT = G.createTarget(4, 4, { type: 'half' });
      const curlT = G.createTarget(4, 4, { type: 'half' });

      let W = 0, H = 0, aspect = 1, sw = 0, sh = 0, dw = 0, dh = 0, sizeKey = '', built = false;

      // copy a field into a new resolution so resizing keeps the ink's history
      function resample(pp, w, h) {
        const n = G.createPingPong(w, h, { type: 'half' });
        n.clear();
        if (pp) {
          n.write.bind();
          gl.useProgram(P.scale.p);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, pp.read.texture);
          gl.uniform1i(P.scale.u.uSrc, 0);
          gl.uniform1f(P.scale.u.uK, 1);
          G.drawFullscreen();
          n.swap();
          pp.dispose();
        }
        return n;
      }

      function sizeTargets() {
        const q = ctx.quality;
        const det = DETAIL[ctx.settings.detail] || 1;
        aspect = W / Math.max(1, H);
        const base = Math.round((SIM[q] || SIM.full) * det);
        const dres = Math.round((DYE_RES[q] || DYE_RES.full) * det);
        // keep texels square; base resolution on the short side
        if (aspect >= 1) { sh = base; sw = Math.round(base * aspect); dh = Math.min(H, dres); dw = Math.round(dh * aspect); }
        else { sw = base; sh = Math.round(base / aspect); dw = Math.min(W, dres); dh = Math.round(dw / aspect); }
        if (!vel || vel.width !== sw || vel.height !== sh) {
          vel = resample(vel, sw, sh);
          if (prs) prs.dispose();
          prs = G.createPingPong(sw, sh, { type: 'half' });
          prs.clear();
          divT.resize(sw, sh); curlT.resize(sw, sh);
        }
        if (!dye || dye.width !== dw || dye.height !== dh) dye = resample(dye, dw, dh);
        sizeKey = q + ':' + ctx.settings.detail;
      }

      // ---- splat queue (no per-frame allocation) ----
      const SP = new Float32Array(MAXS * 4);
      const SF = new Float32Array(MAXS * 4);
      const SC = new Float32Array(MAXS * 4);
      let nS = 0;
      const smoke = new Float32Array(3), acc = new Float32Array(3), con = new Float32Array(3), bgc = new Float32Array(3), glowC = new Float32Array(3), secC = new Float32Array(3);

      // rf: force radius, rd: dye radius; dye channels: smoke, accent thread, contrast, secondary
      function splat(x, y, fx, fy, rf, rd, cs, ca, cc, c2) {
        if (nS >= MAXS) return;
        const i = nS * 4;
        // forces narrower than ~3 sim cells feed grid-scale noise (combing), so clamp them
        const rr = Math.max(rf, 3 / Math.max(1, Math.min(sw, sh)));
        SP[i] = x; SP[i + 1] = y; SP[i + 2] = rr * rr; SP[i + 3] = rd * rd;
        SF[i] = fx; SF[i + 1] = fy;
        SC[i] = cs; SC[i + 1] = ca; SC[i + 2] = cc; SC[i + 3] = c2;
        nS++;
      }

      // ---- emitters ----
      const EX = [0.22, 0.78, 0.5, 0.3, 0.7];
      const EY = [0.3, 0.32, 0.22, 0.72, 0.7];
      let emit = 0;
      let thx = 0.5, thy = 0.3, thA = 0;

      let secName = '', secAge = 0;
      let wBuild = 0, wDrop = 0, wBreak = 0, tension = 0, dropHit = 0, swirlA = 0;
      let kickFlash = 0, snareFlash = 0, hatFlash = 0, bassEnv = 0;
      let lastPhase = 0, beats = 0;

      function seed() {
        // an immediate composition so the first frames already read as ink
        splat(0.3, 0.3, 0.25, 0.55, 0.06, 0.07, 1.1, 0, 0, 0.2);
        splat(0.7, 0.34, -0.3, 0.5, 0.06, 0.06, 0.3, 0, 0, 1.0);
        splat(0.52, 0.2, 0.05, 0.8, 0.04, 0.03, 0, 1.4, 0, 0);
        splat(0.45, 0.66, 0.45, -0.15, 0.05, 0.05, 0.6, 0, 0.35, 0);
      }

      function pass(prog, target) {
        target.bind();
        gl.useProgram(prog.p);
      }
      function tex(unit, t, loc) {
        gl.activeTexture(gl.TEXTURE0 + unit);
        gl.bindTexture(gl.TEXTURE_2D, t.texture);
        gl.uniform1i(loc, unit);
      }
      function lin(rgb, out, k) {
        out[0] = Math.pow(rgb[0] / 255, 2.2) * k;
        out[1] = Math.pow(rgb[1] / 255, 2.2) * k;
        out[2] = Math.pow(rgb[2] / 255, 2.2) * k;
      }

      function simulate(dt, swirl, eps, drift, buoy, velDiss, dyeDiss, iters, time) {
        const sTx = 1 / sw, sTy = 1 / sh;
        gl.disable(gl.BLEND);
        // curl + vorticity confinement
        pass(P.curl, curlT);
        tex(0, vel.read, P.curl.u.uVel);
        gl.uniform2f(P.curl.u.uTx, sTx, sTy);
        G.drawFullscreen();

        pass(P.vort, vel.write);
        tex(0, vel.read, P.vort.u.uVel);
        tex(1, curlT, P.vort.u.uCurl);
        gl.uniform2f(P.vort.u.uTx, sTx, sTy);
        gl.uniform1f(P.vort.u.uEps, eps);
        gl.uniform1f(P.vort.u.uDt, dt);
        G.drawFullscreen();
        vel.swap();

        // forces
        pass(P.force, vel.write);
        tex(0, vel.read, P.force.u.uVel);
        tex(1, dye.read, P.force.u.uDye);
        gl.uniform4fv(P.force.u.uS, SP);
        gl.uniform4fv(P.force.u.uF, SF);
        gl.uniform1i(P.force.u.uN, nS);
        gl.uniform1f(P.force.u.uAspect, aspect);
        gl.uniform1f(P.force.u.uSwirl, swirl);
        gl.uniform2f(P.force.u.uSwirlC, 0.5, 0.5);
        gl.uniform1f(P.force.u.uDrift, drift);
        gl.uniform1f(P.force.u.uBuoy, buoy);
        gl.uniform1f(P.force.u.uTime, time % 1000);
        gl.uniform1f(P.force.u.uDt, dt);
        G.drawFullscreen();
        vel.swap();

        // divergence + pressure solve
        pass(P.div, divT);
        tex(0, vel.read, P.div.u.uVel);
        gl.uniform2f(P.div.u.uTx, sTx, sTy);
        G.drawFullscreen();

        pass(P.scale, prs.write);
        tex(0, prs.read, P.scale.u.uSrc);
        gl.uniform1f(P.scale.u.uK, 0.8);
        G.drawFullscreen();
        prs.swap();

        gl.useProgram(P.jacobi.p);
        gl.uniform2f(P.jacobi.u.uTx, sTx, sTy);
        tex(1, divT, P.jacobi.u.uDiv);
        for (let i = 0; i < iters; i++) {
          prs.write.bind();
          tex(0, prs.read, P.jacobi.u.uP);
          G.drawFullscreen();
          prs.swap();
        }

        pass(P.grad, vel.write);
        tex(0, prs.read, P.grad.u.uP);
        tex(1, vel.read, P.grad.u.uVel);
        gl.uniform2f(P.grad.u.uTx, sTx, sTy);
        G.drawFullscreen();
        vel.swap();

        // advect velocity, then dye
        pass(P.advect, vel.write);
        tex(0, vel.read, P.advect.u.uVel);
        tex(1, vel.read, P.advect.u.uSrc);
        gl.uniform1f(P.advect.u.uDt, dt);
        gl.uniform4f(P.advect.u.uDiss, velDiss, velDiss, velDiss, velDiss);
        gl.uniform1f(P.advect.u.uEdge, 0);
        gl.uniform1f(P.advect.u.uFloor, 0);
        gl.uniform1f(P.advect.u.uAspect, aspect);
        G.drawFullscreen();
        vel.swap();

        pass(P.dye, dye.write);
        tex(0, dye.read, P.dye.u.uDye);
        gl.uniform4fv(P.dye.u.uS, SP);
        gl.uniform4fv(P.dye.u.uC, SC);
        gl.uniform1i(P.dye.u.uN, nS);
        gl.uniform1f(P.dye.u.uAspect, aspect);
        G.drawFullscreen();
        dye.swap();

        pass(P.advect, dye.write);
        tex(0, vel.read, P.advect.u.uVel);
        tex(1, dye.read, P.advect.u.uSrc);
        gl.uniform1f(P.advect.u.uDt, dt);
        gl.uniform4f(P.advect.u.uDiss, dyeDiss, dyeDiss * 0.65, dyeDiss * 1.2, dyeDiss);
        gl.uniform1f(P.advect.u.uEdge, 4);
        gl.uniform1f(P.advect.u.uFloor, 0.008);
        gl.uniform1f(P.advect.u.uAspect, aspect);
        G.drawFullscreen();
        dye.swap();
      }

      // warm start: run a short scripted pre-roll so the ink is already alive
      // the moment it appears (opening a placement, resizing, changing detail)
      function preroll(sec) {
        const build = sec === 'build';
        const steps = ctx.quality === 'tile' ? 30 : 48;
        const iters = Math.max(6, (ITERS[ctx.quality] || 16) >> 1);
        for (let k = 0; k < steps; k++) {
          nS = 0;
          if (k === 0) seed();
          const a = k * 0.02;
          let tx = 0.5 + 0.34 * Math.sin(a * 0.83), ty = 0.46 + 0.26 * Math.sin(a * 1.31 + 0.6);
          if (build) {
            const sa = k * 0.09, sr = 0.32 - 0.002 * k;
            tx = 0.5 + Math.cos(sa) * sr / aspect; ty = 0.5 + Math.sin(sa) * sr;
            if (k % 6 === 0) {
              const ang = sa + (k % 12 ? 3.14 : 0);
              splat(0.5 + Math.cos(ang) * 0.26 / aspect, 0.5 + Math.sin(ang) * 0.26, -Math.sin(ang) * 0.7, Math.cos(ang) * 0.7, 0.022, 0.018, 0.3, 0, 0.3, 0);
            }
          }
          for (let j = 1; j <= 3; j++) {
            const f = j / 3;
            splat(thx + (tx - thx) * f, thy + (ty - thy) * f, 0, 0.01, 0.012, 0.0075, 0, k ? 0.3 : 0, 0, 0);
          }
          thx = tx; thy = ty; thA = a;
          if (k === 12 || k === 26 || k === 38) {
            const e = (k / 12) | 0;
            const ex = EX[e], ey = EY[e];
            splat(ex, ey, 0, 0.3, 0.04, 0.04, e === 2 ? 0.3 : 1.0, 0, 0, e === 2 ? 0.9 : 0.1);
            for (let j = 0; j < 3; j++) {
              const an = j * 2.094 + e;
              splat(ex + Math.cos(an) * 0.02, ey + Math.sin(an) * 0.02, Math.cos(an) * 0.8, Math.sin(an) * 0.8, 0.028, 0.02, 0.4, 0, 0, 0.2);
            }
          }
          simulate(1 / 30, build ? 3.5 : 0, build ? 1.3 : 0.8, 0.025, 0.03, 0.35, 0.3, iters, k / 30);
        }
        nS = 0;
      }

      return {
        resize(w, h) {
          W = w; H = h;
          sizeTargets();
        },

        frame(audio, t, dtIn) {
          const S = ctx.settings;
          if (sizeKey !== ctx.quality + ':' + S.detail) sizeTargets();
          if (!built) { preroll(audio.section); built = true; }
          const K = ctx.intensity;
          const mode = ctx.mode;
          const home = mode === 'home';
          const q = ctx.quality;
          const calmK = home ? 0.5 : 1;
          const pal = ctx.palette;
          const dt = Math.min(dtIn, 1 / 30) * (home ? 0.6 : 1);
          nS = 0;

          // --- sections ---
          if (audio.section !== secName) { secName = audio.section; secAge = 0; }
          secAge += dtIn;
          const s = secName;
          const ease = 1 - Math.exp(-dtIn * 2);
          wBuild += ((s === 'build' ? 1 : 0) - wBuild) * ease;
          wDrop += ((s === 'drop' ? 1 : 0) - wDrop) * ease;
          wBreak += ((s === 'break' ? 1 : 0) - wBreak) * (1 - Math.exp(-dtIn * 1.2));
          const tgtT = s === 'build' ? clamp(Math.max(secAge / 14, (audio.air + audio.highMid) * 0.8 - 0.25)) : 0;
          tension += (tgtT - tension) * (1 - Math.exp(-dtIn * (s === 'build' ? 1.5 : 2.5)));
          dropHit *= Math.exp(-dtIn * 0.8);
          if (audio.beatPhase < lastPhase - 0.5) beats++;
          lastPhase = audio.beatPhase;

          // --- crisp beat/band envelopes for immediate visual sync ---
          if (audio.kick.hit) kickFlash = Math.max(kickFlash, 0.55 + 0.45 * audio.kick.strength);
          kickFlash *= Math.exp(-dtIn * 9.5);
          if (audio.snare.hit) snareFlash = Math.max(snareFlash, 0.5 + 0.5 * audio.snare.strength);
          snareFlash *= Math.exp(-dtIn * 12);
          if (audio.hat.hit) hatFlash = Math.max(hatFlash, 0.4 + 0.6 * audio.hat.strength);
          hatFlash *= Math.exp(-dtIn * 15);
          bassEnv += (audio.bass - bassEnv) * Math.min(1, dtIn * (audio.bass > bassEnv ? 28 : 9));
          const energy = clamp(audio.level * 1.35 + bassEnv * 0.4 + kickFlash * 0.45);
          const quietScale = audio.playing === false ? 0.08 : clamp(0.10 + energy * 1.15, 0.10, 1.35);

          // --- the accent thread: moves and breathes WITH the music (rests in silence, surges on beats) ---
          thA += dt * (0.06 + 0.52 * energy * K + 0.75 * kickFlash * K + 0.85 * tension + 0.45 * wDrop - 0.10 * wBreak) * calmK;
          // in the build the thread is drawn into a tightening spiral around the centre
          const spR = 0.34 - 0.2 * tension + 0.04 * kickFlash;
          const spA = thA * 2.6;
          const tx = lerp(0.5 + (0.28 + 0.12 * bassEnv) * Math.sin(thA * 0.83) + 0.04 * Math.sin(t * 0.37), 0.5 + Math.cos(spA) * spR / aspect, wBuild);
          const ty = lerp(0.46 + (0.22 + 0.10 * audio.mid) * Math.sin(thA * 1.31 + 0.6), 0.5 + Math.sin(spA) * spR, wBuild);
          const idt = 1 / Math.max(dt, 1e-3);
          const tvx = (tx - thx) * idt, tvy = (ty - thy) * idt;
          const px0 = thx, py0 = thy;
          thx = tx; thy = ty;
          const beatPush = Math.max(kickFlash, Math.pow(1 - audio.beatPhase, 3.5) * clamp(audio.kick.strength + audio.pulse * 0.5));
          const thr = (0.0045 + 0.0055 * beatPush + 0.0025 * bassEnv + 0.002 * wDrop) * (mode === 'mini' ? 1.8 : 1);
          // sub-step along the segment so a fast thread stays a continuous filament
          const segL = Math.hypot((tx - px0) * aspect, ty - py0);
          const nSub = Math.max(1, Math.min(4, Math.ceil(segL / (thr * 0.9))));
          const dyeAmt = (0.15 + 0.95 * quietScale + 2.4 * beatPush * K) * dt * 26 * (home ? 0.72 : 1) / nSub;
          for (let k = 1; k <= nSub; k++) {
            const f = k / nSub;
            splat(px0 + (tx - px0) * f, py0 + (ty - py0) * f, -tvy * (0.07 + 0.08 * beatPush) / nSub, (tvx * (0.07 + 0.08 * beatPush) + 0.02 * quietScale) / nSub, thr * 1.7, thr, 0, dyeAmt, 0, 0);
          }

          // --- kicks: punchy radial fluid bursts from drifting emitters + unmistakable shock motion ---
          if (audio.kick.hit && nS < MAXS - 5) {
            emit = (emit + 1 + (beats % 2)) % 5;
            const ex = EX[emit] + 0.08 * Math.sin(t * 0.21 + emit);
            const ey = EY[emit] + 0.06 * Math.cos(t * 0.17 + emit * 2);
            const st = (0.85 + 0.95 * audio.kick.strength) * K * calmK * (1 + 0.65 * wDrop - 0.25 * wBreak);
            const alt = emit % 2;
            const base = rand() * 6.283;
            const nArm = 3 + (emit % 2);
            for (let k = 0; k < nArm; k++) {
              const a = base + (k * 6.283) / nArm + 0.35 * rand();
              const v = (1.35 + 0.75 * rand()) * st;
              splat(ex + Math.cos(a) * 0.025, ey + Math.sin(a) * 0.025, Math.cos(a) * v, Math.sin(a) * v,
                0.044, 0.056, (alt ? 0.35 : 1.55) * st, (0.35 + 0.35 * wDrop) * st, 0, (alt ? 1.55 : 0.25) * st);
            }
          }

          // --- snares: crisp luminous shearing vortex pair ---
          if (audio.snare.hit && !home && nS < MAXS - 2) {
            let cx, cy, a;
            if (s === 'build') {
              const arm = (beats + nS) % 2;
              const ang = thA * 2.2 + arm * 3.1416;
              const rr = 0.3 - 0.16 * tension;
              cx = 0.5 + Math.cos(ang) * rr / aspect; cy = 0.5 + Math.sin(ang) * rr;
              a = ang + 1.5708;
            } else {
              a = rand() * 6.283; cx = 0.22 + 0.56 * rand(); cy = 0.22 + 0.56 * rand();
            }
            const nx = Math.cos(a), ny = Math.sin(a);
            const v = (0.95 + 0.85 * audio.snare.strength) * K * (1 + 0.8 * tension);
            const dc = (s === 'build' ? 0.55 : 0.42) * (0.5 + audio.snare.strength) * K;
            splat(cx + ny * 0.022, cy - nx * 0.022, nx * v, ny * v, 0.028, 0.024, dc * 0.85, dc * 0.45, dc * 1.15, 0);
            splat(cx - ny * 0.022, cy + nx * 0.022, -nx * v * 0.8, -ny * v * 0.8, 0.028, 0.020, 0, dc * 0.2, dc * 0.85, dc * 0.35);
          }

          // --- hats: crisp micro-vortices & shimmer puffs ---
          if (audio.hat.hit && nS < MAXS - 3) {
            const nh = q === 'tile' ? 1 : 3;
            for (let k = 0; k < nh; k++) {
              const a = rand() * 6.283;
              const v = (0.45 + 0.45 * audio.hat.strength) * K * calmK;
              splat(0.1 + 0.8 * rand(), 0.1 + 0.8 * rand(), Math.cos(a) * v, Math.sin(a) * v, 0.014, 0.010, 0.12 * audio.hat.strength, 0.06 * audio.hat.strength, 0, 0.05 * audio.hat.strength);
            }
          }

          // --- the drop: petals of ink bloom out from the centre and fill the frame ---
          if (audio.drop) {
            dropHit = 1;
            nS = Math.min(nS, MAXS - 12);
            const v = (home ? 1.6 : 4.2) * K;
            for (let k = 0; k < 12; k++) {
              const a = (k / 12) * 6.283 + 0.2;
              const c = k % 3;
              splat(0.5 + Math.cos(a) * 0.1 / aspect, 0.5 + Math.sin(a) * 0.1, Math.cos(a) * v, Math.sin(a) * v,
                0.044, 0.038, c === 0 ? 1.5 : 0.15, c === 1 ? 1.8 : 0.1, 0, c === 2 ? 1.5 : 0.1);
            }
          }

          // --- simulation ---
          const swirlAmt = (S.swirl == null ? 1 : S.swirl);
          swirlA = (0.45 * bassEnv + 1.8 * kickFlash + 0.6 * tension * tension * 9 + 0.9 * wDrop) * swirlAmt * K * calmK;
          const linger = S.linger == null ? 1 : S.linger;
          simulate(dt,
            swirlA * (s === 'build' ? 1 : 0.55),
            (0.75 + 0.55 * bassEnv + 0.6 * tension) * (0.3 + 0.7 * swirlAmt) * calmK,
            (0.018 + 0.065 * (audio.mid + audio.lowMid * 0.5) * K + 0.05 * snareFlash) * calmK,
            0.0 * calmK,
            0.38 + 0.55 * wBreak + (audio.level < 0.04 ? 0.6 : 0),
            (0.24 + 0.22 * wDrop - 0.06 * wBreak + 0.2 * dropHit + (audio.level < 0.04 ? 0.35 : 0)) / linger,
            ITERS[q] || 16,
            t);

          // --- display ---
          const isEpoch = pal.id === 'epoch';
          lin(isEpoch ? EPOCH_SMOKE : pal.rgb[2], smoke, 0.85);
          lin(pal.rgb[0], acc, 1);
          lin(pal.rgb[3], con, 1);
          lin(pal.bgRgb, bgc, 1);
          lin(pal.rgb[1], glowC, 1);
          lin(pal.rgb[1], secC, 0.9);

          gl.bindFramebuffer(gl.FRAMEBUFFER, null);
          const vw = gl.drawingBufferWidth, vh = gl.drawingBufferHeight;
          gl.viewport(0, 0, vw, vh);
          const D = P.display;
          gl.useProgram(D.p);
          tex(0, dye.read, D.u.uDye);
          gl.uniform2f(D.u.uTx, 1 / dw, 1 / dh);
          gl.uniform3fv(D.u.uBg, bgc);
          gl.uniform3fv(D.u.uSmoke, smoke);
          gl.uniform3fv(D.u.uAcc, acc);
          gl.uniform3fv(D.u.uCon, con);
          gl.uniform3fv(D.u.uGlowC, glowC);
          gl.uniform3fv(D.u.uSecC, secC);
          // Immediate rhythmic exposure & thread-glow pulse so every beat registers on the exact frame
          const musicGain = 0.78 + 0.28 * bassEnv * K + 0.36 * kickFlash * K + 0.16 * snareFlash * K + 0.25 * dropHit;
          gl.uniform1f(D.u.uGain, (home ? 0.85 : 1) * musicGain);
          gl.uniform1f(D.u.uLit, S.lighting === false || q === 'tile' ? 0 : 1);
          gl.uniform1f(D.u.uGlow, q === 'tile' ? 0 : (0.45 + 0.55 * bassEnv + 0.65 * kickFlash + 0.3 * hatFlash + 0.3 * wDrop) * (home ? 0.75 : 1));
          gl.uniform1f(D.u.uAspect, vw / Math.max(1, vh));
          gl.uniform1f(D.u.uTime, t % 100);
          G.drawFullscreen();
        },

        dispose() {
          if (vel) vel.dispose();
          if (dye) dye.dispose();
          if (prs) prs.dispose();
          divT.dispose(); curlT.dispose();
        },
      };
    },
  });

})();
