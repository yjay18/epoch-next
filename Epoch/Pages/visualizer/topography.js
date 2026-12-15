/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
(function () {
  'use strict';
  const { clamp } = EpochViz.util;

  // Height field shared by the flat map shader and the 3D slab mesh.
  const HEIGHT_GLSL = `
uniform vec4 u_pk[6];
uniform vec2 u_seedA, u_seedB, u_drift;
uniform float u_ridge, u_fine, u_scale, u_front, u_quake, u_oct;
float hh(vec2 p) { p = fract(p * vec2(233.34, 851.73)); p += dot(p, p + 23.45); return fract(p.x * p.y); }
float vn(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
  float a = hh(i), b = hh(i + vec2(1.0, 0.0)), c = hh(i + vec2(0.0, 1.0)), d = hh(i + vec2(1.0, 1.0));
  return mix(mix(a, b, u.x), mix(c, d, u.x), u.y) * 2.0 - 1.0;
}
const mat2 RM = mat2(1.6, 1.2, -1.2, 1.6);
float fbm(vec2 p) {
  float s = 0.0, a = 0.5;
  for (int i = 0; i < 5; i++) { if (float(i) >= u_oct) break; s += a * vn(p); p = RM * p; a *= 0.5; }
  return s;
}
float ridged(vec2 p) {
  float s = 0.0, a = 0.5;
  for (int i = 0; i < 3; i++) {
    float x = vn(p);
    float n = 1.0 - sqrt(x * x + 0.05);
    s += a * n * n;
    p = RM * p;
    a *= 0.5;
  }
  return s;
}
float terrain(vec2 p, vec2 seed) {
  vec2 q = p + seed + u_drift;
  float h = fbm(q * 0.62) * 0.85;
  h += (ridged(q * 1.25 + 3.1) - 0.3) * u_ridge * 0.6;
  if (u_fine > 0.02) h += (vn(q * 4.2) * 0.015 + vn(q * 8.0) * 0.005) * u_fine;
  return h;
}
float height(vec2 p) {
  float h;
  if (u_front > 0.0) {
    // behind the quake front the new landscape, ahead the old; only blend inside the band
    float r = length(p);
    float k = smoothstep(u_front - 0.3, u_front + 0.02, r);
    if (k <= 0.0) h = terrain(p, u_seedB);
    else if (k >= 1.0) h = terrain(p, u_seedA);
    else h = mix(terrain(p, u_seedB), terrain(p, u_seedA), k);
    float d = r - u_front;
    h += u_quake * sin(d * 30.0) * exp(-d * d * 22.0);
  } else {
    h = terrain(p, u_seedA);
  }
  for (int i = 0; i < 6; i++) {
    vec2 d = p - u_pk[i].xy;
    h += u_pk[i].z * exp(-dot(d, d) / (u_pk[i].w * u_pk[i].w));
  }
  return h * u_scale;
}`;

  // Surface colouring shared by both views: contours, index lines, hillshade, sweep, grid, ping.
  const SURFACE_GLSL = `
uniform float u_lv, u_lvOff, u_lw, u_sweepX, u_sweepA, u_gridA, u_relief, u_dim, u_idxBoost;
uniform vec3 u_cMinor, u_cIndex, u_cSweep, u_cLow, u_bg;
uniform vec4 u_ping;
vec3 surface(vec2 p, float h, vec2 g, float strata) {
  float v = h * u_lv + u_lvOff;
  // Euclidean screen-space derivative for orientation-independent contour width
  float gv = length(vec2(dFdx(v), dFdy(v)));
  float gSafe = max(gv, 1e-4);

  // Minor contours (every 1.0 level) and index contours (every 5.0 levels) evaluated separately
  // so index lines never clip at minor midpoints or break on steep slopes.
  float fm = abs(fract(v + 0.5) - 0.5);
  float dm = fm / gSafe;
  float wMinor = u_lw;
  float minorLine = 1.0 - smoothstep(wMinor * 0.5 - 0.5, wMinor * 0.5 + 0.5, dm);
  // Guard flat extrema/saddles (prevent blobs) and steep Nyquist crowding (prevent mush)
  float flatGuard = smoothstep(0.0005, 0.0025, gv);
  minorLine *= flatGuard * (1.0 - smoothstep(0.32, 0.68, gv));

  float v5 = v * 0.2;
  float gv5 = gv * 0.2;
  float fi = abs(fract(v5 + 0.5) - 0.5);
  float di = fi / max(gv5, 1e-4);
  float wIndex = u_lw * 1.75;
  float indexLine = 1.0 - smoothstep(wIndex * 0.5 - 0.5, wIndex * 0.5 + 0.5, di);
  indexLine *= smoothstep(0.0004, 0.002, gv) * (1.0 - smoothstep(0.32, 0.68, gv5));

  vec3 n = normalize(vec3(-g * u_relief, 1.0));
  float sh = dot(n, normalize(vec3(-0.55, 0.6, 0.58)));
  vec3 col = u_bg * 1.35 + vec3(0.012);
  col += u_cLow * smoothstep(0.1, -0.7, h) * 0.05;
  col += u_cIndex * smoothstep(0.7, 1.9, h) * 0.07;
  col *= 0.55 + 0.75 * clamp(sh, 0.0, 1.2);
  col += u_cMinor * pow(max(sh, 0.0), 6.0) * 0.035;
  col *= mix(1.0, 0.62, strata);

  // Refined survey sweep: thin hairline + soft trailing wash fading toward top/bottom edges
  float px = max(length(vec2(dFdx(p.x), dFdy(p.x))), 1e-5);
  float dx = p.x - u_sweepX;
  float vFade = smoothstep(0.98, 0.26, abs(p.y));
  float lead = smoothstep(px * 1.5, -px * 2.5, dx);
  float trail = lead * exp(min(dx, 0.0) * 3.8);
  float contourWake = trail * mix(0.45, 1.0, vFade) * u_sweepA;

  // Grid crosses (graticule)
  vec2 gq = abs(fract(p * 4.0 + 0.5) - 0.5) / 4.0;
  float arm = 0.012;
  float cross = (1.0 - smoothstep(px * 0.5, px * 1.5, gq.x)) * step(gq.y, arm)
              + (1.0 - smoothstep(px * 0.5, px * 1.5, gq.y)) * step(gq.x, arm);
  col += u_cMinor * min(cross, 1.0) * 0.12 * u_gridA * (1.0 - strata);

  // Soft trailing wash on terrain behind the hairline
  col += u_cSweep * trail * trail * 0.022 * u_sweepA * vFade * (1.0 - strata * 0.5);

  // Composite minor lines first, then index lines cleanly on top
  float strataAlpha = mix(1.0, 0.78, strata);
  vec3 minorCol = mix(u_cMinor * 0.42, u_cSweep * 0.78, contourWake * 0.55) * (1.0 + 0.45 * contourWake);
  col = mix(col, minorCol, minorLine * 0.76 * strataAlpha);

  vec3 indexCol = mix(u_cIndex, u_cSweep, contourWake * 0.22) * (0.82 + u_idxBoost + 0.32 * contourWake);
  col = mix(col, indexCol, indexLine * 0.94 * strataAlpha);

  // Delicate hairline + gentle localized sheen (never a solid neon bar)
  float hair = 1.0 - smoothstep(0.0, px * 1.15, abs(dx));
  float sheen = exp(-abs(dx) / (px * 5.5));
  col += u_cSweep * (hair * 0.24 + sheen * 0.04) * u_sweepA * vFade * (1.0 - strata);

  // Snare survey ping
  float pr = length(p - u_ping.xy);
  float ring = 1.0 - smoothstep(px * 0.5, px * 2.0, abs(pr - u_ping.z));
  col += u_cSweep * ring * u_ping.w * 0.65 * (1.0 - strata);
  return col * u_dim;
}`;

  const FLAT_FS = `#version 300 es
precision highp float;
out vec4 o;
uniform vec2 u_res, u_shake;
${HEIGHT_GLSL}
${SURFACE_GLSL}
void main() {
  vec2 p = (gl_FragCoord.xy - 0.5 * u_res) / (0.5 * u_res.y) + u_shake;
  float h = height(p);
  float pxm = 2.0 / u_res.y;
  vec2 g = vec2(dFdx(h), dFdy(h)) / pxm;
  vec3 col = surface(p, h, g, 0.0);
  vec2 q = gl_FragCoord.xy / u_res - 0.5;
  col *= 1.0 - 0.55 * smoothstep(0.35, 0.85, length(q * vec2(u_res.x / u_res.y, 1.0)));
  o = vec4(col, 1.0);
}`;

  const PROJ_GLSL = `
uniform float u_tilt, u_yaw, u_zoom, u_asp, u_yoff, u_persp, u_hs;
vec4 project(vec3 P) {
  float cy = cos(u_yaw), sy = sin(u_yaw);
  vec2 xy = vec2(cy * P.x - sy * P.y, sy * P.x + cy * P.y);
  float ct = cos(u_tilt), st = sin(u_tilt);
  float Y = xy.y * ct + P.z * st;
  float D = xy.y * st - P.z * ct;
  float w = 1.0 + D * u_persp;
  return vec4(xy.x * u_zoom / u_asp, Y * u_zoom + u_yoff * w, 0.0, w);
}`;

  const MESH_VS = `#version 300 es
precision highp float;
in vec3 a_p;
out vec2 v_p;
out float v_h;
out float v_k;
uniform float u_base;
uniform vec2 u_shake;
${HEIGHT_GLSL}
${PROJ_GLSL}
void main() {
  float h = height(a_p.xy + u_shake);
  float z = a_p.z > 0.5 ? u_base : h;
  v_p = a_p.xy + u_shake;
  v_h = z;
  v_k = a_p.z < -0.5 ? 0.0 : 1.0;
  gl_Position = project(vec3(a_p.xy, z * u_hs));
}`;

  const MESH_FS = `#version 300 es
precision highp float;
in vec2 v_p;
in float v_h;
in float v_k;
out vec4 o;
${HEIGHT_GLSL}
${SURFACE_GLSL}
void main() {
  if (v_k > 0.5) {
    // extruded strata on the slab sides: contour levels become horizontal bands
    vec3 col = surface(v_p, v_h, vec2(0.0), 1.0);
    o = vec4(col * 0.85, 1.0);
    return;
  }
  float h = height(v_p);
  vec2 dpx = dFdx(v_p), dpy = dFdy(v_p);
  float dhx = dFdx(h), dhy = dFdy(h);
  float det = dpx.x * dpy.y - dpx.y * dpy.x;
  vec2 g = abs(det) > 1e-12 ? vec2(dhx * dpy.y - dhy * dpx.y, dhy * dpx.x - dhx * dpy.x) / det : vec2(0.0);
  o = vec4(surface(v_p, h, g, 0.0), 1.0);
}`;

  const BG_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform vec3 u_bg, u_tint;
uniform float u_asp;
void main() {
  vec2 q = (v_uv - vec2(0.5, 0.45)) * vec2(u_asp, 1.0);
  float r = length(q);
  vec3 col = u_bg + u_tint * 0.035 * exp(-r * r * 2.5);
  // soft contact shadow under the slab
  col *= 1.0 - 0.35 * exp(-pow(length((v_uv - vec2(0.5, 0.3)) * vec2(u_asp * 0.8, 3.2)), 2.0));
  o = vec4(col, 1.0);
}`;

  const LABEL_VS = `#version 300 es
precision highp float;
uniform vec4 u_q[30];
uniform vec2 u_res, u_gsz;
uniform float u_ng;
out vec2 v_uv;
out float v_a;
out float v_mark;
void main() {
  int qi = gl_VertexID / 6;
  int vi = gl_VertexID - qi * 6;
  vec2 c = vi == 0 ? vec2(0.0, 0.0) : vi == 1 ? vec2(1.0, 0.0) : vi == 2 ? vec2(0.0, 1.0) : vi == 3 ? vec2(0.0, 1.0) : vi == 4 ? vec2(1.0, 0.0) : vec2(1.0, 1.0);
  vec4 q = u_q[qi];
  vec2 px = q.xy + c * u_gsz;
  gl_Position = vec4(px / u_res * 2.0 - 1.0, 0.0, 1.0);
  v_uv = vec2((q.z + c.x) / u_ng, c.y);
  v_a = q.w;
  v_mark = q.z > 9.5 ? 1.0 : 0.0;
}`;

  const LABEL_FS = `#version 300 es
precision highp float;
in vec2 v_uv;
in float v_a;
in float v_mark;
out vec4 o;
uniform sampler2D u_atlas;
uniform vec3 u_cText, u_cMark;
void main() {
  float a = texture(u_atlas, v_uv).a * v_a;
  o = vec4(mix(u_cText, u_cMark, v_mark) * a, a);
}`;

  function locs(gl, prog, names) {
    const L = {};
    for (const n of names) L[n] = gl.getUniformLocation(prog, n);
    return L;
  }

  const H_UNIS = ['u_pk', 'u_seedA', 'u_seedB', 'u_drift', 'u_ridge', 'u_fine', 'u_scale', 'u_front', 'u_quake', 'u_oct'];
  const S_UNIS = ['u_lv', 'u_lvOff', 'u_lw', 'u_sweepX', 'u_sweepA', 'u_gridA', 'u_relief', 'u_dim', 'u_idxBoost',
    'u_cMinor', 'u_cIndex', 'u_cSweep', 'u_cLow', 'u_bg', 'u_ping'];
  const P_UNIS = ['u_tilt', 'u_yaw', 'u_zoom', 'u_asp', 'u_yoff', 'u_persp', 'u_hs'];
  const NG = 11; // 0-9 + survey marker

  EpochViz.register({
    id: 'topography',
    name: 'Topography',
    description: 'A living survey map: bass raises the peaks, the drop sends an earthquake through the land.',
    kind: 'gl',
    accent: '255,106,26',
    settings: [
      { key: 'view', label: 'View', type: 'select', options: ['flat', '3d'], default: 'flat' },
      { key: 'density', label: 'Contour density', type: 'range', min: 0.6, max: 1.6, step: 0.1, default: 1 },
      { key: 'labels', label: 'Height labels', type: 'toggle', default: true },
      { key: 'sweep', label: 'Survey sweep', type: 'toggle', default: true },
    ],
    create(ctx) {
      const G = ctx.gl;
      const gl = G.gl;
      const flatProg = G.createFullscreenProgram(FLAT_FS);
      const meshProg = G.createProgram(MESH_VS, MESH_FS);
      const bgProg = G.createFullscreenProgram(BG_FS);
      const labelProg = G.createProgram(LABEL_VS, LABEL_FS);
      const UF = locs(gl, flatProg, ['u_res', 'u_shake', ...H_UNIS, ...S_UNIS]);
      const UM = locs(gl, meshProg, ['u_base', 'u_shake', ...H_UNIS, ...S_UNIS, ...P_UNIS]);
      const UB = locs(gl, bgProg, ['u_bg', 'u_tint', 'u_asp']);
      const UL = locs(gl, labelProg, ['u_q', 'u_res', 'u_gsz', 'u_ng', 'u_atlas', 'u_cText', 'u_cMark']);
      const aP = gl.getAttribLocation(meshProg, 'a_p');

      // glyph atlas: digits and a survey triangle, white on transparent
      const GW = 32, GH = 48;
      const atlasCv = ctx.createCanvas(GW * NG, GH);
      {
        const x = atlasCv.getContext('2d');
        x.fillStyle = '#fff';
        x.textAlign = 'center';
        x.textBaseline = 'middle';
        x.font = '500 34px ui-monospace, Menlo, monospace';
        for (let i = 0; i < 10; i++) x.fillText(String(i), i * GW + GW / 2, GH / 2 + 1);
        x.beginPath();
        x.moveTo(10 * GW + GW / 2, GH / 2 - 10);
        x.lineTo(10 * GW + GW / 2 + 11, GH / 2 + 9);
        x.lineTo(10 * GW + GW / 2 - 11, GH / 2 + 9);
        x.closePath();
        x.lineWidth = 3;
        x.strokeStyle = '#fff';
        x.stroke();
        x.beginPath();
        x.arc(10 * GW + GW / 2, GH / 2 + 3, 2.6, 0, Math.PI * 2);
        x.fill();
      }
      const atlas = G.createTextureFromCanvas(atlasCv, { flipY: true });

      // mesh buffers (built per quality tier)
      const vao = G.createVertexArray();
      const labelVao = G.createVertexArray();
      const vbo = G.createBuffer();
      const ibo = G.createBuffer();
      let meshKey = '', terrainCount = 0, totalCount = 0;
      const EXT = 1.0; // slab half-extent in map units (y); x uses EXT * SLAB_ASP
      const SLAB_ASP = 1.45;
      const YAW = 0.5, TILT = 0.98;

      function buildMesh(nx, ny) {
        const key = nx + 'x' + ny;
        if (key === meshKey) return;
        meshKey = key;
        const ax = EXT * SLAB_ASP, ay = EXT;
        const nTerrain = (nx + 1) * (ny + 1);
        const nSkirt = (nx + 1) * 2 + (ny + 1) * 2;
        const v = new Float32Array((nTerrain + nSkirt) * 3);
        let k = 0;
        for (let j = 0; j <= ny; j++) {
          for (let i = 0; i <= nx; i++) {
            v[k++] = -ax + (2 * ax * i) / nx;
            v[k++] = -ay + (2 * ay * j) / ny;
            v[k++] = -1;
          }
        }
        // skirts: south edge (y = -ay) and west edge (x = -ax); each column has top (0) and bottom (1)
        const southBase = nTerrain;
        for (let i = 0; i <= nx; i++) {
          const x = -ax + (2 * ax * i) / nx;
          v[k++] = x; v[k++] = -ay; v[k++] = 0;
          v[k++] = x; v[k++] = -ay; v[k++] = 1;
        }
        const westBase = southBase + (nx + 1) * 2;
        for (let j = 0; j <= ny; j++) {
          const y = -ay + (2 * ay * j) / ny;
          v[k++] = -ax; v[k++] = y; v[k++] = 0;
          v[k++] = -ax; v[k++] = y; v[k++] = 1;
        }
        // painter's order: sort terrain quads far -> near for the slab yaw
        const nq = nx * ny;
        const order = new Uint32Array(nq);
        const depth = new Float32Array(nq);
        const sy = Math.sin(YAW), cy = Math.cos(YAW);
        for (let j = 0; j < ny; j++) {
          for (let i = 0; i < nx; i++) {
            const q = j * nx + i;
            order[q] = q;
            depth[q] = sy * (i + 0.5) / nx * 2 * ax + cy * (j + 0.5) / ny * 2 * ay;
          }
        }
        order.sort((a, b) => depth[b] - depth[a]);
        const idx = new Uint32Array(nq * 6 + (nx + ny) * 6);
        let n = 0;
        for (let o = 0; o < nq; o++) {
          const q = order[o];
          const i = q % nx, j = (q / nx) | 0;
          const a = j * (nx + 1) + i, b = a + 1, c = a + nx + 1, d = c + 1;
          idx[n++] = a; idx[n++] = b; idx[n++] = c;
          idx[n++] = c; idx[n++] = b; idx[n++] = d;
        }
        terrainCount = n;
        for (let i = 0; i < nx; i++) {
          const a = southBase + i * 2, b = a + 2;
          idx[n++] = a; idx[n++] = a + 1; idx[n++] = b;
          idx[n++] = b; idx[n++] = a + 1; idx[n++] = b + 1;
        }
        for (let j = 0; j < ny; j++) {
          const a = westBase + j * 2, b = a + 2;
          idx[n++] = a; idx[n++] = a + 1; idx[n++] = b;
          idx[n++] = b; idx[n++] = a + 1; idx[n++] = b + 1;
        }
        totalCount = n;
        gl.bindVertexArray(vao);
        gl.bindBuffer(gl.ARRAY_BUFFER, vbo);
        gl.bufferData(gl.ARRAY_BUFFER, v, gl.STATIC_DRAW);
        gl.enableVertexAttribArray(aP);
        gl.vertexAttribPointer(aP, 3, gl.FLOAT, false, 0, 0);
        gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, ibo);
        gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, idx, gl.STATIC_DRAW);
        gl.bindVertexArray(null);
      }

      // state
      const PK = 6;
      const pk = new Float32Array(PK * 4);
      const pkAmp = new Float32Array(PK);
      const pkPh = new Float32Array(PK);
      for (let i = 0; i < PK; i++) pkPh[i] = ctx.rand() * 100;
      const quads = new Float32Array(30 * 4);
      const labelVal = new Float32Array(PK);
      let W = 0, H = 0, asp = 1, pxScale = 1;
      let seedAx = 3.7, seedAy = 1.3, seedBx = 0, seedBy = 0, front = -1, quake = 0;
      let driftX = 0, driftY = 0, ridge = 0.3, fine = 0.3, scale = 1, lvl = 9, lvOff = 0;
      let sec = '', secAge = 0, tension = 0, viewT = 0, shake = 0, shX = 0, shY = 0;
      let lastBar = 0, barCount = 0, sweepA = 0, ping = 0, pingX = 0, pingY = 0, pingR = 0, idxBoost = 0;
      let palId = '';
      const cMinor = new Float32Array(3), cIndex = new Float32Array(3), cSweep = new Float32Array(3);
      const cLow = new Float32Array(3), cBg = new Float32Array(3);

      function setRgb(dst, rgb, k) {
        dst[0] = (rgb[0] / 255) * k; dst[1] = (rgb[1] / 255) * k; dst[2] = (rgb[2] / 255) * k;
      }
      function syncPalette() {
        const pal = ctx.palette;
        if (pal.id === palId) return;
        palId = pal.id;
        setRgb(cMinor, pal.id === 'dot' ? [236, 228, 218] : pal.rgb[2], 1);
        setRgb(cIndex, pal.rgb[0], 1);
        setRgb(cSweep, pal.id === 'mono' ? pal.rgb[2] : pal.rgb[1], 1);
        setRgb(cLow, pal.id === 'mono' ? pal.rgb[4] : pal.rgb[4], 1);
        setRgb(cBg, pal.bgRgb, 1);
      }

      function setHeightUnis(U, oct) {
        gl.uniform4fv(U.u_pk, pk);
        gl.uniform2f(U.u_seedA, seedAx, seedAy);
        gl.uniform2f(U.u_seedB, seedBx, seedBy);
        gl.uniform2f(U.u_drift, driftX, driftY);
        gl.uniform1f(U.u_ridge, ridge);
        gl.uniform1f(U.u_fine, fine);
        gl.uniform1f(U.u_scale, scale);
        gl.uniform1f(U.u_front, front);
        gl.uniform1f(U.u_quake, quake);
        gl.uniform1f(U.u_oct, oct);
      }
      function setSurfUnis(U, lw, dim, gridA, sweepOn) {
        gl.uniform1f(U.u_lv, lvl);
        gl.uniform1f(U.u_lvOff, lvOff);
        gl.uniform1f(U.u_lw, lw);
        gl.uniform1f(U.u_sweepX, sweepX);
        gl.uniform1f(U.u_sweepA, sweepOn ? sweepA : 0);
        gl.uniform1f(U.u_gridA, gridA);
        gl.uniform1f(U.u_relief, 0.38);
        gl.uniform1f(U.u_dim, dim);
        gl.uniform1f(U.u_idxBoost, idxBoost);
        gl.uniform3fv(U.u_cMinor, cMinor);
        gl.uniform3fv(U.u_cIndex, cIndex);
        gl.uniform3fv(U.u_cSweep, cSweep);
        gl.uniform3fv(U.u_cLow, cLow);
        gl.uniform3fv(U.u_bg, cBg);
        gl.uniform4f(U.u_ping, pingX, pingY, pingR, ping);
      }

      let sweepX = 0;
      // JS mirror of PROJ_GLSL for label placement
      let pTilt = 0, pYaw = 0, pZoom = 1, pYoff = 0, pPersp = 0, pHs = 0.3;
      function projectPx(x, y, z, out, k) {
        const cy = Math.cos(pYaw), sy = Math.sin(pYaw);
        const X = cy * x - sy * y, Yy = sy * x + cy * y;
        const ct = Math.cos(pTilt), st = Math.sin(pTilt);
        const Y = Yy * ct + z * st;
        const D = Yy * st - z * ct;
        const w = 1 + D * pPersp;
        const cx = (X * pZoom / asp) / w;
        const cyy = (Y * pZoom + pYoff * w) / w;
        out[k] = (cx * 0.5 + 0.5) * W;
        out[k + 1] = (cyy * 0.5 + 0.5) * H;
      }
      const tmp2 = new Float32Array(2);

      let first = true;
      return {
        resize(w, h, dpr) {
          W = w; H = h; asp = W / H;
          pxScale = Math.max(1, dpr || 1);
        },

        frame(audio, t, dt) {
          syncPalette();
          const K = ctx.intensity;
          const S = ctx.settings;
          const sdt = first ? 100 : dt; // first frame snaps smoothed values to their targets
          const q = ctx.quality;
          const mode = ctx.mode;
          const home = mode === 'home';
          const small = q === 'mini' || q === 'tile';
          const slow = home ? 0.5 : 1;

          const s = audio.section;
          if (s !== sec) { sec = s; secAge = 0; }
          secAge += dt;
          const tT = s === 'build' ? clamp(0.3 + secAge / 9 + (audio.air - 0.3)) : s === 'drop' ? 0.85 : 0;
          tension += (tT - tension) * Math.min(1, sdt * 1.2);

          // bars and sweep
          if (audio.barPhase < lastBar - 0.5) barCount++;
          lastBar = audio.barPhase;
          const bars = home ? 2 : 1;
          const sp = ((barCount % bars) + audio.barPhase) / bars;
          const sweepOn = S.sweep !== false;
          const sweepTgt = (s === 'break' ? 0.35 : 1) * (home ? 0.5 : small ? 0.72 : 1);
          sweepA += (sweepTgt - sweepA) * Math.min(1, sdt * 2);

          // terrain dynamics driven directly by kicks, bass, snares, and level
          const driftSpd = (0.008 + 0.045 * audio.level * K + tension * 0.03) * slow;
          driftX += dt * driftSpd;
          driftY += dt * driftSpd * 0.6;
          idxBoost *= Math.exp(-dt * 9);
          if (audio.kick.hit) idxBoost = Math.max(idxBoost, (0.55 + 0.55 * audio.kick.strength) * (home ? 0.6 : 1));
          const scaleT = (s === 'break' ? 0.76 : s === 'build' ? 1 + tension * 0.45 : s === 'drop' ? 1.24 : 0.96) * (1 + 0.22 * idxBoost * K + 0.14 * audio.bass * K) * (home ? 0.9 : 1);
          scale += (scaleT - scale) * Math.min(1, sdt * (scaleT > scale ? 22 : 7));
          const ridgeT = 0.10 + audio.mid * 0.7 * K + (audio.snare.hit ? 0.45 * K : 0);
          ridge += (ridgeT - ridge) * Math.min(1, sdt * (audio.snare.hit ? 34 : 6));
          if (audio.hat.hit) fine = Math.min(1.8, fine + 0.55 * audio.hat.strength * K);
          fine += (audio.high * 1.15 * K - fine) * Math.min(1, sdt * 7);
          const lvlT = (small ? 6.5 : 11) * (+S.density || 1) * (1 + tension * 0.55 + 0.12 * audio.bass) * (s === 'break' ? 0.85 : 1);
          lvl += (lvlT - lvl) * Math.min(1, sdt * 4);
          lvOff -= dt * (0.04 + 0.26 * audio.level * K + 0.45 * idxBoost) * slow * (s === 'break' ? 0.5 : 1);

          // peaks: fast attack on kicks/bands, musical decay so mountains physically breathe with the beat
          const bands = [audio.bass, audio.bass, audio.lowMid, audio.mid, audio.highMid, audio.sub];
          const gain = [1.45, 1.15, 0.85, 0.75, 0.6, 0.55];
          const rad = [0.32, 0.28, 0.28, 0.22, 0.16, 0.52];
          const wx = asp * 0.62;
          for (let i = 0; i < PK; i++) {
            const ph = pkPh[i];
            pk[i * 4] = wx * Math.sin(t * 0.031 * slow * (1 + i * 0.17) + ph);
            pk[i * 4 + 1] = 0.6 * Math.cos(t * 0.027 * slow * (1 + i * 0.23) + ph * 1.3);
            let a = bands[i] * gain[i] * K;
            if (i < 2) a += (audio.kick.strength * 0.48 + idxBoost * 0.25) * K;
            const rate = a > pkAmp[i] ? (i < 2 ? 28 : 20) : (i < 2 ? 7.5 : 5.5);
            pkAmp[i] += (a - pkAmp[i]) * Math.min(1, sdt * rate);
            pk[i * 4 + 2] = pkAmp[i] * (s === 'break' ? 0.65 : 1);
            pk[i * 4 + 3] = rad[i] * (1 - tension * 0.2 + (i < 2 ? 0.12 * idxBoost : 0));
          }

          // snare survey ping from the main peak
          if (audio.snare.hit && ping < 0.72 && !small) {
            ping = (0.75 + 0.35 * audio.snare.strength) * (home ? 0.65 : 1);
            pingX = pk[0]; pingY = pk[1]; pingR = 0.02;
          }
          ping = Math.max(0, ping - dt * 2.2);
          pingR += dt * 0.68;

          // drop: earthquake ripple from the centre re-forms the land
          if (audio.drop) {
            if (front > 0) { seedAx = seedBx; seedAy = seedBy; }
            seedBx = seedAx + 2.3 + ctx.rand() * 3;
            seedBy = seedAy + 1.1 + ctx.rand() * 3;
            front = 0.14;
            quake = 0.42;
            shake = 1;
          }
          if (front > 0) {
            front += dt * 0.95;
            quake *= Math.exp(-dt * 0.9);
            if (front > Math.hypot(asp, 1) * 1.6 + 0.4) {
              seedAx = seedBx; seedAy = seedBy; front = -1; quake = 0;
            }
          }
          shake = Math.max(0, shake - dt * 1.4);
          const sa = shake * shake * 0.012 * (home ? 0.3 : 1);
          shX = Math.sin(t * 71) * sa;
          shY = Math.cos(t * 59) * sa;

          // view transition
          const want3d = S.view === '3d' ? 1 : 0;
          viewT += (want3d - viewT) * Math.min(1, sdt * 3);
          if (Math.abs(want3d - viewT) < 0.002) viewT = want3d;

          const oct = q === 'tile' ? 3 : 4;
          const lw = pxScale * (s === 'break' ? 0.92 : 1);
          const dim = home ? 0.78 : 1;
          const gridA = small ? 0 : home ? 0.5 : 1;

          gl.bindFramebuffer(gl.FRAMEBUFFER, null);
          gl.viewport(0, 0, W, H);

          if (viewT < 0.001) {
            sweepX = (sp * 2 - 1) * asp * 1.05;
            gl.useProgram(flatProg);
            gl.uniform2f(UF.u_res, W, H);
            gl.uniform2f(UF.u_shake, shX, shY);
            setHeightUnis(UF, oct);
            setSurfUnis(UF, lw, dim, gridA, sweepOn);
            G.drawFullscreen();
            pTilt = 0; pYaw = 0; pZoom = 1; pYoff = 0; pPersp = 0;
          } else {
            const e = viewT * viewT * (3 - 2 * viewT);
            pTilt = TILT * e;
            pYaw = YAW * e;
            pPersp = 0.22 * e;
            pHs = 0.42;
            // zoom: flat fills the screen; slab fits with margin
            const slabZoom = small ? 0.58 : 0.6;
            pZoom = 1 + (slabZoom - 1) * e;
            pYoff = 0.16 * e;
            sweepX = (sp * 2 - 1) * EXT * SLAB_ASP;
            gl.useProgram(bgProg);
            gl.uniform3fv(UB.u_bg, cBg);
            gl.uniform3fv(UB.u_tint, cIndex);
            gl.uniform1f(UB.u_asp, asp);
            G.drawFullscreen();

            buildMesh(q === 'full' ? 300 : q === 'home' ? 220 : 120, q === 'full' ? 210 : q === 'home' ? 150 : 84);
            gl.useProgram(meshProg);
            setHeightUnis(UM, oct);
            setSurfUnis(UM, lw, dim, gridA * 0.7, sweepOn);
            gl.uniform1f(UM.u_base, -1.05 * scale);
            gl.uniform2f(UM.u_shake, shX, shY);
            gl.uniform1f(UM.u_tilt, pTilt);
            gl.uniform1f(UM.u_yaw, pYaw);
            gl.uniform1f(UM.u_zoom, pZoom);
            gl.uniform1f(UM.u_asp, asp);
            gl.uniform1f(UM.u_yoff, pYoff);
            gl.uniform1f(UM.u_persp, pPersp);
            gl.uniform1f(UM.u_hs, pHs * e);
            gl.bindVertexArray(vao);
            gl.drawElements(gl.TRIANGLES, e > 0.98 ? totalCount : terrainCount, gl.UNSIGNED_INT, 0);
            gl.bindVertexArray(null);
          }

          // height labels that follow the peaks
          const labelsOn = S.labels !== false && !small;
          if (labelsOn) {
            const gs = Math.max(9, Math.round(H * 0.017)) * (home ? 0.9 : 1);
            const gw = gs * (GW / GH) * 1.0;
            let nq = 0;
            const e = viewT * viewT * (3 - 2 * viewT);
            for (let i = 0; i < 5; i++) {
              const a = pk[i * 4 + 2];
              if (a < 0.22) continue;
              const al = clamp((a - 0.22) * 4) * (home ? 0.5 : 0.85);
              const px = pk[i * 4], py = pk[i * 4 + 1];
              if (viewT < 0.001) {
                tmp2[0] = ((px - shX) * 0.5 * H) + W / 2;
                tmp2[1] = ((py - shY) * 0.5 * H) + H / 2;
              } else {
                projectPx(px, py, (a + 0.3) * scale * pHs * e, tmp2, 0);
              }
              // smooth, quantised elevation readout
              const target = 900 + a * scale * 1250;
              labelVal[i] += (target - labelVal[i]) * Math.min(1, sdt * 6);
              let val = Math.max(0, Math.min(9999, Math.round(labelVal[i] / 10) * 10));
              const x0 = tmp2[0] - gw * 0.5, y0 = tmp2[1] - gs * 0.5;
              if (x0 < 0 || x0 > W - gw * 6 || y0 < 0 || y0 > H - gs) continue;
              quads[nq * 4] = x0; quads[nq * 4 + 1] = y0; quads[nq * 4 + 2] = 10; quads[nq * 4 + 3] = al; nq++;
              const nd = val >= 1000 ? 4 : val >= 100 ? 3 : val >= 10 ? 2 : 1;
              for (let d = nd - 1; d >= 0; d--) {
                const digit = val % 10;
                val = (val / 10) | 0;
                quads[nq * 4] = x0 + gw * (1.4 + d * 0.78);
                quads[nq * 4 + 1] = y0;
                quads[nq * 4 + 2] = digit;
                quads[nq * 4 + 3] = al * 0.8;
                nq++;
              }
            }
            if (nq) {
              gl.enable(gl.BLEND);
              gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
              gl.useProgram(labelProg);
              gl.uniform4fv(UL.u_q, quads);
              gl.uniform2f(UL.u_res, W, H);
              gl.uniform2f(UL.u_gsz, gw, gs);
              gl.uniform1f(UL.u_ng, NG);
              gl.activeTexture(gl.TEXTURE0);
              gl.bindTexture(gl.TEXTURE_2D, atlas.texture);
              gl.uniform1i(UL.u_atlas, 0);
              gl.uniform3fv(UL.u_cText, cMinor);
              gl.uniform3fv(UL.u_cMark, cIndex);
              gl.bindVertexArray(labelVao);
              gl.drawArrays(gl.TRIANGLES, 0, nq * 6);
              gl.bindVertexArray(null);
              gl.disable(gl.BLEND);
            }
          }
          first = false;
        },

        dispose() {
          atlas.dispose();
        },
      };
    },
  });
})();
