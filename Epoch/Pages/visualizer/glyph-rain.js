/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Glyph rain — cinematic runic rain in 3D (WebGL2). Columns of original angular runes recede
 * into depth with white-hot heads and fading tails; loudness sets density and speed; beats
 * flash short rune words (or live song lyrics when enabled). The build tilts the camera up
 * into an accelerating, converging rain; the drop freezes it for a beat, then glyphs fly
 * together into a big runic sigil (or chorus word) that holds for a bar and crumbles back.
 */
(function () {
  'use strict';
  const { clamp, lerp, fract } = EpochViz.util;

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



  // ---------- original 54-glyph angular runic script (5x7 grid) + 26 lyric letters ----------
  // Each glyph spec: space-separated polylines of (x,y) digit pairs (x: 0..4, y: 0..6),
  // plus optional '.xy' angular diamond dots. Built strictly from stems, branches, hooks & dots.
  const RUNE_SPECS = [
    // 1. Spined twigs & hooked branches
    '2026 214243 2405 .01',
    '2026 210203 2445 .41',
    '2026 012241 2436 .15',
    '2026 2240 230506 .45',
    '2026 0022 234546 .04',
    '2026 112231 142534 .20',
    // 2. Stepped & split staves
    '1013 3336 1333 1130 .05',
    '3033 1316 3313 3110 .45',
    '2022 2426 022342 .23',
    '2022 2426 042344 1030',
    '1012 3135 1233 1534 .04',
    '3032 1115 3213 3514 .44',
    // 3. Lozenge & crystal sigils
    '2042240220 2426 .22',
    '2244260422 2022 .24',
    '2143250321 2021 2526 .01 .45',
    '204224 022426 0103 .45',
    '200224 422426 4143 .05',
    '2032231220 2326 052445',
    // 4. Twin pillars & gates
    '1016 3036 1234 3142 .05',
    '1016 3036 1432 1102 .45',
    '101506 303546 1232 2224',
    '011016 413036 1434 2422',
    '1016 3236 1132 1435 .30',
    '3036 1216 3112 3415 .10',
    // 5. Chevrons & trident forks
    '002240 2226 042544 .21',
    '062446 2024 022142 .25',
    '012041 032243 2226 .15 .35',
    '052645 032443 2024 .11 .31',
    '102230 2205 2245 .24',
    '022042 1216 3236 .24',
    // 6. Scythes & hooked crests
    '1016 104123 1445 .36',
    '3036 300123 3405 .16',
    '1016 1240 134436 .03',
    '3036 3200 330416 .43',
    '003136 3304 1534 .12',
    '401116 1344 3514 .32',
    // 7. Cross-staves & weaves
    '0145 4105 2022 2426 .03 .43',
    '0044 4004 2426 1636 .21',
    '0246 4206 2022 1030 .25',
    '0134 1542 2026 .05 .41',
    '4114 3502 2026 .45 .01',
    '1133 3113 1335 3315 .20 .26',
    // 8. Notched enclosures & monoliths
    '00404223 000626 2325 .35',
    '40000223 404626 2325 .15',
    '0120414526 010423 .22',
    '0526454120 050223 .24',
    '0004264440 2023 1232',
    '0602204246 2623 1434',
    // 9. Serrated & astral marks
    '10421446 0323 .01 .05',
    '30023406 4323 .41 .45',
    '200324 224326 .01 .45',
    '204324 220326 .41 .05',
    '012341 052345 0313 3343',
    '1021132416 31423445 .22',
  ];

  const RUNES = RUNE_SPECS.map((spec) => {
    const strokes = [];
    const dots = [];
    const parts = spec.split(' ');
    for (let i = 0; i < parts.length; i++) {
      const p = parts[i];
      if (!p) continue;
      if (p[0] === '.') {
        dots.push([+p[1], +p[2]]);
      } else {
        const pts = [];
        for (let j = 0; j + 1 < p.length; j += 2) pts.push([+p[j], +p[j + 1]]);
        strokes.push(pts);
      }
    }
    return { strokes, dots };
  });

  function drawRune(ctx2d, idx, x, y, w, h, lw) {
    const r = RUNES[((idx % RUNES.length) + RUNES.length) % RUNES.length];
    ctx2d.strokeStyle = '#fff';
    ctx2d.fillStyle = '#fff';
    ctx2d.lineWidth = lw;
    ctx2d.lineCap = 'square';
    ctx2d.lineJoin = 'miter';
    ctx2d.miterLimit = 2.5;
    for (let i = 0; i < r.strokes.length; i++) {
      const pts = r.strokes[i];
      ctx2d.beginPath();
      for (let j = 0; j < pts.length; j++) {
        const px = x + (pts[j][0] / 4) * w;
        const py = y + (pts[j][1] / 6) * h;
        if (j === 0) ctx2d.moveTo(px, py);
        else ctx2d.lineTo(px, py);
      }
      ctx2d.stroke();
    }
    const dr = Math.max(1.3, lw * 0.68);
    for (let i = 0; i < r.dots.length; i++) {
      const dx = x + (r.dots[i][0] / 4) * w;
      const dy = y + (r.dots[i][1] / 6) * h;
      ctx2d.beginPath();
      ctx2d.moveTo(dx, dy - dr);
      ctx2d.lineTo(dx + dr, dy);
      ctx2d.lineTo(dx, dy + dr);
      ctx2d.lineTo(dx - dr, dy);
      ctx2d.closePath();
      ctx2d.fill();
    }
  }

  // Atlas layout: [0..53] original runes, [54..79] lowercase a-z for live lyrics
  const RUNE_COUNT = RUNES.length; // 54
  const LETTERS = 'abcdefghijklmnopqrstuvwxyz';
  const TOTAL_GLYPHS = RUNE_COUNT + LETTERS.length; // 80
  const AC = 16, AR = Math.ceil(TOTAL_GLYPHS / AC), CELLPX = 64; // 16 x 5

  // Fixed, stable letter-to-rune cipher for the unreadable Drop word
  function cipherRune(ch) {
    const code = ch.toLowerCase().charCodeAt(0);
    return (Math.imul(code + 7, 2654435761) >>> 0) % RUNE_COUNT;
  }

  function letterGlyphIndex(ch) {
    const code = ch.charCodeAt(0) - 97;
    if (code >= 0 && code < 26) return RUNE_COUNT + code;
    return -1;
  }

  const VS_RAIN = `#version 300 es
precision highp float;
layout(location=0) in vec4 a0; // x, z, headY, len
layout(location=1) in vec4 a1; // seed, bright, rate, active
uniform mat4 u_vp; uniform vec3 u_right, u_up;
uniform float u_cell, u_gt, u_hat, u_base, u_count, u_headK, u_dim, u_fog;
uniform vec3 u_cHead, u_cTail, u_cFar;
out vec2 v_uv; out vec3 v_col; out float v_bias;
const vec2 CORN[6] = vec2[6](vec2(0.0,0.0), vec2(1.0,0.0), vec2(1.0,1.0), vec2(0.0,0.0), vec2(1.0,1.0), vec2(0.0,1.0));
float h1(float n){ return fract(sin(n * 12.9898) * 43758.5453); }
void main(){
  int k = gl_VertexID / 6;
  vec2 cr = CORN[gl_VertexID - k * 6];
  float fk = float(k);
  if (fk >= a0.w || a1.w <= 0.0) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
  float hr = floor(a0.z / u_cell);
  float row = hr + fk;
  vec3 c = vec3(a0.x, row * u_cell, a0.y);
  float s = u_cell * 0.92;
  vec3 p = c + (u_right * (cr.x - 0.5) + u_up * (cr.y - 0.5)) * s;
  gl_Position = u_vp * vec4(p, 1.0);
  float sd = a1.x;
  float rate = k == 0 ? 14.0 : (k < 3 ? 4.0 : a1.z);
  float tick = floor(u_gt * rate * (0.6 + 0.8 * h1(sd + row)) + h1(sd * 3.1 + row) * 10.0);
  float g = u_base + floor(h1(sd * 1.31 + row * 7.13 + tick * 3.77) * u_count);
  v_uv = vec2((mod(g, ${AC}.0) + cr.x) / ${AC}.0, 1.0 - (floor(g / ${AC}.0) + 1.0 - cr.y) / ${AR}.0);
  float f = 1.0 - fk / a0.w;
  vec3 col;
  if (k == 0) col = u_cHead * u_headK * (1.0 + u_hat * step(0.6, h1(sd * 9.1 + floor(u_gt * 8.0))));
  else if (k < 3) col = mix(u_cHead, u_cTail, fk / 2.5) * (1.1 - 0.2 * fk);
  else col = mix(u_cTail * 0.7, u_cFar, smoothstep(0.1, 0.8, 1.0 - f)) * f * f * f;
  float fog = exp(-a0.y * u_fog);
  v_col = col * a1.y * a1.w * fog * u_dim;
  v_bias = clamp((4.2 - a0.y) * 1.3, 0.0, 3.5);
}`;
  const VS_FREE = `#version 300 es
precision highp float;
layout(location=0) in vec4 a0; // xyz, size
layout(location=1) in vec4 a1; // glyph, rgb premult
uniform mat4 u_vp; uniform vec3 u_right, u_up;
out vec2 v_uv; out vec3 v_col; out float v_bias;
const vec2 CORN[6] = vec2[6](vec2(0.0,0.0), vec2(1.0,0.0), vec2(1.0,1.0), vec2(0.0,0.0), vec2(1.0,1.0), vec2(0.0,1.0));
void main(){
  vec2 cr = CORN[gl_VertexID];
  vec3 p = a0.xyz + (u_right * (cr.x - 0.5) + u_up * (cr.y - 0.5)) * a0.w;
  gl_Position = u_vp * vec4(p, 1.0);
  float g = a1.x;
  v_uv = vec2((mod(g, ${AC}.0) + cr.x) / ${AC}.0, 1.0 - (floor(g / ${AC}.0) + 1.0 - cr.y) / ${AR}.0);
  v_col = a1.yzw;
  v_bias = 0.0;
}`;
  const FS_GLYPH = `#version 300 es
precision highp float;
in vec2 v_uv; in vec3 v_col; in float v_bias; uniform sampler2D u_at; out vec4 o;
void main(){
  float a = texture(u_at, v_uv, v_bias).a;
  o = vec4(v_col * a, 1.0);
}`;
  const FS_BG = `#version 300 es
precision highp float;
in vec2 v_uv; out vec4 o;
uniform vec3 u_c0, u_c4; uniform float u_glow, u_asp, u_hy;
void main(){
  vec2 q = (v_uv - vec2(0.5, u_hy)) * vec2(u_asp, 1.0);
  float g = exp(-dot(q, q) * 2.2);
  o = vec4((u_c0 * 0.006 + u_c4 * 0.002) * g * u_glow, 1.0);
}`;

  const QUAL = {
    full: { cols: 760, minPx: 1, bloom2: true },
    home: { cols: 460, minPx: 1, bloom2: true },
    mini: { cols: 340, minPx: 1, bloom2: true },
    tile: { cols: 170, minPx: 1, bloom2: false },
  };
  const ROWS = 44, MAXF = 2200, FOV = 1.05, CELL = 0.3, ZN = 3.4, ZF = 46;

  EpochViz.register({
    id: 'glyph-rain',
    name: 'Glyph rain',
    description: 'Cinematic rain of runes in 3D that accelerates through the build, freezes on the drop and forms a glowing word.',
    kind: 'gl',
    accent: '255,106,26',
    settings: [
      { key: 'word', label: 'Drop word', type: 'text', default: 'epoch', maxLength: 12 },
      { key: 'speed', label: 'Speed', type: 'range', min: 0.5, max: 2, step: 0.1, default: 1 },
    ],
    create(ctx) {
      const G = ctx.gl;
      const gl = G.gl;
      const rand = ctx.rand;
      const post = EpochVizBloom.makePost(G, FS_COMP);
      const pRain = G.createProgram(VS_RAIN, FS_GLYPH);
      const pFree = G.createProgram(VS_FREE, FS_GLYPH);
      const pBg = G.createFullscreenProgram(FS_BG);
      const uni = (p, list) => { const o = {}; for (const n of list) o[n] = gl.getUniformLocation(p, n); return o; };
      const uR = uni(pRain, ['u_vp', 'u_right', 'u_up', 'u_cell', 'u_gt', 'u_hat', 'u_base', 'u_count', 'u_headK', 'u_dim', 'u_fog', 'u_cHead', 'u_cTail', 'u_cFar', 'u_at']);
      const uF = uni(pFree, ['u_vp', 'u_right', 'u_up', 'u_at']);
      const uB = uni(pBg, ['u_c0', 'u_c4', 'u_glow', 'u_asp', 'u_hy']);

      // Atlas: [0..53] invented angular runes, [54..79] lowercase letters for lyrics mode
      const acv = ctx.createCanvas(AC * CELLPX, AR * CELLPX);
      const ax = acv.getContext('2d');
      for (let i = 0; i < RUNE_COUNT; i++) {
        const ox = (i % AC) * CELLPX;
        const oy = ((i / AC) | 0) * CELLPX;
        drawRune(ax, i, ox + 14, oy + 7, 36, 50, 4.2);
      }
      ax.fillStyle = '#fff';
      ax.textAlign = 'center';
      ax.textBaseline = 'middle';
      ax.font = `600 ${CELLPX * 0.74}px ui-monospace, "SF Mono", Menlo, Consolas, monospace`;
      for (let i = 0; i < LETTERS.length; i++) {
        const idx = RUNE_COUNT + i;
        ax.fillText(LETTERS[i], (idx % AC + 0.5) * CELLPX, (((idx / AC) | 0) + 0.54) * CELLPX);
      }
      const atlas = G.createTextureFromCanvas(acv, { filter: gl.LINEAR });
      gl.bindTexture(gl.TEXTURE_2D, atlas.texture);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
      gl.generateMipmap(gl.TEXTURE_2D);
      gl.bindTexture(gl.TEXTURE_2D, null);

      function mkVao(buf, bytes) {
        gl.bindBuffer(gl.ARRAY_BUFFER, buf); gl.bufferData(gl.ARRAY_BUFFER, bytes, gl.DYNAMIC_DRAW);
        const v = G.createVertexArray();
        gl.bindVertexArray(v);
        for (let i = 0; i < 2; i++) { gl.enableVertexAttribArray(i); gl.vertexAttribPointer(i, 4, gl.FLOAT, false, 32, i * 16); gl.vertexAttribDivisor(i, 1); }
        gl.bindVertexArray(null); gl.bindBuffer(gl.ARRAY_BUFFER, null);
        return v;
      }
      const MAXC = QUAL.full.cols;
      const cData = new Float32Array(MAXC * 8);
      const cbo = G.createBuffer();
      const cvao = mkVao(cbo, cData.byteLength);
      const fData = new Float32Array(MAXF * 8);
      const fbo = G.createBuffer();
      const fvao = mkVao(fbo, fData.byteLength);

      // ----- columns -----
      const cx = new Float32Array(MAXC), cz = new Float32Array(MAXC), cy = new Float32Array(MAXC), clen = new Float32Array(MAXC);
      const csp = new Float32Array(MAXC), cseed = new Float32Array(MAXC), cbr = new Float32Array(MAXC), crate = new Float32Array(MAXC), con = new Float32Array(MAXC);
      let NC = 0, builtQ = '', pitch = 0, density = 0.6, zFar = ZF;
      const yTop = (z) => z * Math.tan(pitch + FOV / 2) + 0.6;
      const yBot = (z) => z * Math.tan(pitch - FOV / 2) - 0.4;
      function spawn(i, fill) {
        const u = rand();
        const z = ZN + (zFar - ZN) * Math.pow(u, 0.75);
        cz[i] = z;
        cx[i] = (rand() * 2 - 1) * z * Math.tan(FOV / 2) * ASP * 1.08;
        const top = yTop(z), bot = yBot(z);
        cy[i] = fill ? bot + rand() * (top - bot + 6) : top + rand() * 2;
        clen[i] = Math.min(ROWS, 6 + ((rand() * rand() * 34) | 0));
        csp[i] = 0.6 + rand() * 0.9;
        cseed[i] = rand() * 100;
        cbr[i] = 0.55 + 0.6 * rand();
        crate[i] = 0.4 + 2 * rand() * rand();
        con[i] = rand() < density ? 1 : 0;
      }
      let ASP = 1.6;

      // ----- free glyphs (beat words + the drop word) -----
      const fx = new Float32Array(MAXF), fy = new Float32Array(MAXF), fz = new Float32Array(MAXF);
      const fsx = new Float32Array(MAXF), fsy = new Float32Array(MAXF), fsz = new Float32Array(MAXF);
      const ftx = new Float32Array(MAXF), fty = new Float32Array(MAXF), ftz = new Float32Array(MAXF);
      const fvy = new Float32Array(MAXF), fvx = new Float32Array(MAXF), fg = new Float32Array(MAXF), fage = new Float32Array(MAXF), flife = new Float32Array(MAXF);
      const flyric = new Uint8Array(MAXF), fword = new Int16Array(MAXF), flit = new Float32Array(MAXF), fglow = new Float32Array(MAXF), fkind = new Uint8Array(MAXF), fdel = new Float32Array(MAXF), fsize = new Float32Array(MAXF), falive = new Uint8Array(MAXF);
      let fCursor = 0;
      function takeFree() {
        for (let k = 0; k < MAXF; k++) { const s = (fCursor + k) % MAXF; if (!falive[s]) { fCursor = (s + 1) % MAXF; return s; } }
        return -1;
      }

      const P = new Float32Array(16), V = new Float32Array(16), VP = new Float32Array(16);
      const RIGHT = new Float32Array(3), UP = new Float32Array(3);
      let camX = 0, camY = 0;
      let dropWordIdx = 0;

      function getLyricsWords() {
        const lyr = ctx.lyrics;
        if (!lyr || !lyr.enabled || !lyr.words || !lyr.words.length) return null;
        return lyr.words;
      }

      function beatWord(t, strong, aged, placement) {
        const synced = ctx.lyrics?.mode === 'synced';
        // The karaoke line is the focus; between timed lines, and for lyrics outside a-z, beats show runes.
        if (!placement && synced && ctx.lyrics.line?.words?.length) return;
        const lyricWords = placement ? [placement.text] : synced ? null : getLyricsWords();
        let glyphs;
        if (lyricWords) {
          const poolN = Math.min(lyricWords.length, 8);
          const pick = lyricWords[Math.floor(Math.pow(rand(), 1.4) * poolN)].slice(0, 12);
          glyphs = [];
          for (let i = 0; i < pick.length; i++) {
            const gi = letterGlyphIndex(pick[i]);
            if (gi >= 0) glyphs.push(gi);
          }
        }
        if (!glyphs || !glyphs.length) {
          // Short indecipherable rune "word" (3-7 runes)
          const len = 3 + ((rand() * 5) | 0);
          glyphs = new Array(len);
          for (let i = 0; i < len; i++) glyphs[i] = randomGlyph();
        }
        const z = placement ? 10 : 5 + rand() * 8;
        const size = placement?.size ?? CELL * (1.2 + 0.5 * rand());
        const step = size * (lyricWords ? 0.74 : 0.95);
        const span = glyphs.length * step;
        const maxHalf = z * Math.tan(FOV / 2) * ASP * 0.76;
        const slack = Math.max(0, maxHalf - span * 0.5);
        const centerOff = placement?.center ?? (rand() * 2 - 1) * slack;
        const cyw = camY + z * Math.tan(pitch);
        const y0 = cyw + (placement?.y ?? (rand() * 2 - 1) * z * Math.tan(FOV / 2) * 0.62);
        for (let i = 0; i < glyphs.length; i++) {
          const s = takeFree();
          if (s < 0) return;
          const along = centerOff + (i - (glyphs.length - 1) * 0.5) * step;
          falive[s] = 1; fkind[s] = 0; fage[s] = aged ? 0.3 + i * 0.015 : 0; flife[s] = placement ? 600 : strong ? 1.15 : 0.85; fdel[s] = i * 0.015; flyric[s] = placement ? 1 : 0;
          fword[s] = placement ? placement.index : -1; flit[s] = -1; fglow[s] = placement?.glow ?? 1;
          fx[s] = camX + along * RIGHT[0]; fy[s] = y0 + along * RIGHT[1]; fz[s] = z + along * RIGHT[2];
          fsize[s] = size; fg[s] = glyphs[i]; fvy[s] = 0; fvx[s] = 0;
        }
      }

      // Karaoke: the whole line appears dim just before it is sung; the lyric timer lights each word.
      // Line-only words fire on their expected times: on real mixes the vocal onset signal mistimed them (§275).
      const timer = globalThis.EpochVizLyricTimer?.createTimer({ onsets: false });
      // The rain, flickers, beat words and big-word particles stay in the runic script (lyric words are letters).
      const glyphBase = 0, glyphCount = RUNE_COUNT;
      const randomGlyph = () => glyphBase + ((rand() * glyphCount) | 0);
      // The chorus word lands on the moment its word is sung, once per chorus block.
      let lineId, hookPlan = null, chorusDone = false, bigWord = '', hookFlash = -9;
      const bare = text => text.replace(/'/g, '');
      function updateLine(t, bpm, home, audio) {
        const line = home || !timer ? null : ctx.lyrics?.line;
        const words = line?.words?.length ? line : null;
        if (line?.id !== lineId) {
          lineId = line?.id;
          // The previous line fades out as the next one appears.
          for (let k = 0; k < MAXF; k++) if (falive[k] && flyric[k]) { flife[k] = Math.min(flife[k], fage[k] - fdel[k] + 0.3); fword[k] = -1; }
          hookPlan = null;
          if (words && !line.chorus) chorusDone = false;
          if (words && line.chorus && !chorusDone && wordT > 6) {
            const hooks = new Set((ctx.lyrics.hook || []).map(bare));
            const index = line.words.findIndex(word => hooks.has(bare(word.text)));
            if (index >= 0) { hookPlan = { at: line.words[index].at, text: bare(line.words[index].text) }; chorusDone = true; }
          }
          if (words) {
            const half = 10 * Math.tan(FOV / 2) * ASP * 0.76;
            const base = Math.min(CELL * 1.35, half / 7);
            // While the chorus word builds in the centre, the line sits in the lower third so both stay readable.
            const top = hookPlan || wordT < wordBeat + wordFly + wordBar + 1 ? -0.62 * 10 * Math.tan(FOV / 2) : 1;
            // Centred rows so the line reads left to right; content words are larger.
            const rows = [[]];
            let x = 0;
            line.words.forEach((word, index) => {
              const size = word.content ? base * 1.2 : base;
              const width = word.text.replace(/'/g, '').length * size * 0.74;
              if (x && x + width > 2 * half) { rows.push([]); x = 0; }
              rows.at(-1).push({ word, index, size, width, x });
              x += width + base * 0.9;
            });
            rows.forEach((row, r) => {
              const span = row.at(-1).x + row.at(-1).width;
              for (const { word, index, size, width, x } of row) beatWord(t, false, false, {
                text: word.text, index, size, center: x + width / 2 - span / 2, y: top - r * base * 1.6,
                glow: (word.content ? 1.2 : 1) * (line.chorus ? 1.25 : 1)
              });
            });
          }
        }
        if (hookPlan && words) {
          // Fly in over up to 0.6 s so the word lands as it is sung.
          const until = hookPlan.at - line.at;
          if (until <= 0.6) { startWord(hookPlan.text, bpm, false, Math.max(0.12, until)); hookPlan = null; }
        }
        if (!timer) return;
        const result = timer.step(words, audio);
        if (!words) return;
        for (const index of result.fired) if (bigWord && bare(line.words[index].text) === bigWord) hookFlash = t;
        for (let k = 0; k < MAXF; k++) {
          if (!falive[k] || !flyric[k] || fword[k] < 0) continue;
          if (result.changed) flit[k] = -1;
          const at = result.litAt[fword[k]];
          // A word sung now flashes; one already sung when the line appeared (a seek) is simply lit.
          if (flit[k] < 0 && Number.isFinite(at)) flit[k] = result.fired.includes(fword[k]) ? t : t - 1;
        }
      }

      // drop word: readable chorus word when lyrics are active, else fixed cipher in runes
      let wordT = 99, wordN = 0, wordBeat = 0.5, wordBar = 2, wordFly = 0.75, wordInstant = false;
      const wcv = ctx.createCanvas(256, 64);
      const wx = wcv.getContext('2d', { willReadFrequently: true });

      function rasterizeDropMask(text, useReadable) {
        let hpx = useReadable ? 30 : 38;
        const chars = Array.from(text);
        for (let attempt = 0; attempt < 5; attempt++) {
          let tw, th;
          if (useReadable) {
            wx.font = `800 ${hpx}px system-ui, -apple-system, "Helvetica Neue", Arial, sans-serif`;
            tw = Math.min(256, Math.ceil(wx.measureText(text).width) + 6);
            th = Math.ceil(hpx * 1.15);
            wcv.width = Math.max(4, tw); wcv.height = Math.max(4, th);
            wx.font = `800 ${hpx}px system-ui, -apple-system, "Helvetica Neue", Arial, sans-serif`;
            wx.fillStyle = '#fff'; wx.textBaseline = 'middle'; wx.textAlign = 'center';
            wx.clearRect(0, 0, wcv.width, wcv.height);
            wx.fillText(text, wcv.width / 2, th * 0.53);
          } else {
            const rw = Math.max(8, Math.round(hpx * 0.68));
            const gap = Math.max(3, Math.round(hpx * 0.28));
            const pad = Math.max(4, Math.round(hpx * 0.16));
            const rawW = chars.length * rw + Math.max(0, chars.length - 1) * gap + pad * 2;
            if (rawW > 256 && hpx > 12) {
              hpx = Math.max(12, Math.floor(hpx * (250 / rawW)));
              continue;
            }
            tw = Math.min(256, Math.max(8, rawW));
            th = Math.max(8, hpx + pad * 2);
            wcv.width = tw; wcv.height = th;
            wx.clearRect(0, 0, tw, th);
            const lw = Math.max(1.8, hpx * 0.105);
            const totalSpan = chars.length * rw + Math.max(0, chars.length - 1) * gap;
            const startX = (tw - totalSpan) * 0.5;
            const startY = (th - hpx) * 0.5;
            for (let i = 0; i < chars.length; i++) {
              if (chars[i] === ' ') continue;
              drawRune(wx, cipherRune(chars[i]), startX + i * (rw + gap), startY, rw, hpx, lw);
            }
          }

          const img = wx.getImageData(0, 0, wcv.width, wcv.height).data;
          let pts = 0;
          for (let y = 0; y < wcv.height; y++) {
            for (let x = 0; x < wcv.width; x++) {
              if (img[(y * wcv.width + x) * 4 + 3] > 120) pts++;
            }
          }
          if (pts <= 1500 || hpx <= 12) return { img, tw: wcv.width, th: wcv.height };
          hpx = Math.max(12, Math.floor(hpx * Math.sqrt(1500 / pts)));
        }
        return { img: wx.getImageData(0, 0, wcv.width, wcv.height).data, tw: wcv.width, th: wcv.height };
      }

      function startWord(settingText, bpm, instant, land) {
        const lyricWords = ctx.lyrics?.hook?.length ? ctx.lyrics.hook : getLyricsWords();
        let text, useReadable;
        bigWord = '';
        if (land !== undefined) {
          text = String(settingText).slice(0, 12);
          useReadable = true;
          bigWord = text;
        } else if (lyricWords) {
          const topN = Math.min(lyricWords.length, 3);
          text = lyricWords[dropWordIdx % topN].slice(0, 12);
          dropWordIdx++;
          useReadable = true;
        } else {
          text = String(settingText || 'epoch').trim().slice(0, 12) || 'epoch';
          useReadable = false;
        }
        wordBeat = 60 / clamp(bpm || 120, 70, 180); wordBar = wordBeat * 4; wordFly = 0.75;
        // A sung chorus word skips the freeze and flies in exactly as long as it takes to land on the word.
        if (land !== undefined) { wordBeat = 0; wordFly = clamp(land - 0.06, 0.12, 0.75); }
        wordT = instant ? wordBeat + wordFly + 0.5 : 0; wordInstant = instant;

        const { img, tw, th } = rasterizeDropMask(text, useReadable);
        const D = 11;
        const viewH = 2 * D * Math.tan(FOV / 2), viewW = viewH * ASP;
        const cell = Math.min((viewW * 0.72) / tw, (viewH * 0.55) / th);
        let n = 0;
        for (let k = 0; k < MAXF; k++) if (falive[k] && fkind[k] === 1) falive[k] = 0;
        for (let y = 0; y < th; y++) for (let x = 0; x < tw; x++) {
          if (img[(y * tw + x) * 4 + 3] <= 120) continue;
          const s = takeFree();
          if (s < 0) break;
          falive[s] = 1; fkind[s] = 1; fage[s] = 0; fsize[s] = cell * 0.98;
          ftx[s] = (x - tw / 2 + 0.5) * cell; fty[s] = -(y - th / 2 + 0.5) * cell; ftz[s] = D;
          let j = (rand() * NC) | 0;
          for (let tries = 0; tries < 8 && !con[j]; tries++) j = (rand() * NC) | 0;
          const row = Math.floor(cy[j] / CELL) + ((rand() * clen[j]) | 0);
          fsx[s] = cx[j]; fsy[s] = row * CELL; fsz[s] = cz[j];
          fdel[s] = (rand() * 0.25 + (Math.abs(x - tw / 2) / tw) * 0.15) * (land !== undefined ? 0.15 : 1);
          fvy[s] = 0; fvx[s] = (rand() - 0.5) * 0.6; flife[s] = 0.9 + rand() * 0.9;
          fg[s] = rand() * 1000;
          n++;
        }
        wordN = n;
      }

      let W = 1, H = 1, gt = 0, prevSec = '', wBuild = 0, wDrop = 0, wBreak = 0, buildT = 0, hatE = 0, kickE = 0, snareE = 0, lastPal = '', beatN = 0;
      const cols = new Float32Array(15);
      const CV = [0, 1, 2, 3, 4].map((i) => cols.subarray(i * 3, i * 3 + 3));
      const PO = { trails: 0, th: 0, k1: 0, k2: 0, exp: 1, time: 0, bg: null };
      function syncPal() {
        const pal = ctx.palette;
        if (pal.id === lastPal) return;
        lastPal = pal.id;
        for (let i = 0; i < 5; i++) {
          const c = pal.id === 'dot' && i === 2 ? [255, 242, 230] : pal.rgb[i];
          for (let j = 0; j < 3; j++) cols[i * 3 + j] = Math.pow(c[j] / 255, 2.2);
        }
      }

      return {
        resize(w, h) {
          W = w; H = h; ASP = w / h;
          post.resize(w, h);
          builtQ = '';
        },

        frame(audio, t, dt) {
          const q = QUAL[ctx.quality] ? ctx.quality : 'full';
          syncPal();
          const S = ctx.settings;
          const home = ctx.mode === 'home';
          const K = ctx.intensity * (home ? 0.55 : 1);
          const ts = (home ? 0.6 : 1) * clamp(+S.speed || 1, 0.5, 2);
          const sec = audio.section;
          const snap = prevSec === '';
          const k = snap ? 1 : Math.min(1, dt * 1.5);
          if (sec === 'build') buildT += dt; else buildT = 0;
          const tension = sec === 'build' ? clamp(Math.max(buildT / 14, (audio.air - 0.2) * 1.6)) : 0;
          wBuild += (tension - wBuild) * k;
          wDrop += ((sec === 'drop' ? 1 : 0) - wDrop) * k;
          wBreak += ((sec === 'break' ? 1 : 0) - wBreak) * (snap ? 1 : Math.min(1, dt * 0.6));

          // camera: tilts up into the rain on the build (perspective convergence)
          const pitchT = 0.08 + 0.5 * wBuild * wBuild + 0.04 * wDrop - 0.05 * wBreak;
          pitch += (pitchT - pitch) * (snap ? 1 : Math.min(1, dt * 1.2));
          camX = 0.25 * Math.sin(t * 0.05); camY = 0.15 * Math.sin(t * 0.037);
          persp(P, FOV, ASP, 0.1, 80);
          lookAt(V, camX, camY, 0, camX + 0.2 * Math.sin(t * 0.021), camY + 10 * Math.tan(pitch), 10);
          mul(VP, P, V);
          RIGHT[0] = V[0]; RIGHT[1] = V[4]; RIGHT[2] = V[8];
          UP[0] = V[1]; UP[1] = V[5]; UP[2] = V[9];

          // columns (initialized before startWord so drop particles can launch from live columns)
          const level = clamp(audio.level * K * 1.2);
          density = clamp((0.2 + 0.45 * level + 0.3 * wBuild + 0.15 * wDrop - 0.12 * wBreak) * (home ? 0.75 : q === 'mini' || q === 'tile' ? 1.35 : 1), 0.1, 0.9);
          if (q !== builtQ) { builtQ = q; NC = QUAL[q].cols; zFar = q === 'tile' || q === 'mini' ? ZF * 0.5 : ZF; for (let i = 0; i < NC; i++) spawn(i, true); }

          // drop word sequence (with synced lyrics the big word only comes from the sung chorus word)
          updateLine(t, audio.bpm, home, audio);
          if (ctx.lyrics?.mode !== 'synced' && (audio.drop || (sec === 'drop' && prevSec !== 'drop')) && wordT > 6) startWord(S.word || 'epoch', audio.bpm, snap && !audio.drop);
          wordT += dt;
          const flyT = wordFly;
          const tFly0 = wordBeat, tHold0 = wordBeat + flyT, tRel = tHold0 + wordBar;
          const freeze = wordT < wordBeat ? 1 : 0;
          const wordOn = wordT < tRel + 2.5;
          const holdDim = wordT < tRel ? 1 : wordT < tRel + 1 ? 1 - (wordT - tRel) : 0;

          // audio envelopes (kicks surge rain & heads, snares flash tails, hats spark flips)
          if (audio.hat.hit) hatE = Math.max(hatE, (0.55 + 0.85 * audio.hat.strength) * K);
          hatE *= Math.exp(-dt * 12);
          if (audio.kick.hit) kickE = Math.max(kickE, (0.55 + 0.65 * audio.kick.strength) * K);
          kickE *= Math.exp(-dt * 8.5);
          if (audio.snare.hit) snareE = Math.max(snareE, (0.5 + 0.7 * audio.snare.strength) * K);
          snareE *= Math.exp(-dt * 11);

          const speedK = freeze ? 0 : ts * (1.8 + 14 * level + 19 * kickE + 9 * audio.bass * K + 28 * wBuild * wBuild + 8 * wDrop - 1.2 * wBreak) * (wordT < tRel && wordT >= wordBeat ? 0.15 : 1);
          if (!freeze) gt += dt * ts * (0.45 + 1.2 * level + 1.5 * snareE + 0.8 * hatE);
          let nc = 0;
          for (let i = 0; i < NC; i++) {
            cy[i] -= csp[i] * speedK * CELL * dt;
            if (cy[i] + clen[i] * CELL < yBot(cz[i])) spawn(i, false);
            if (!con[i]) continue;
            const o = nc * 8;
            cData[o] = cx[i]; cData[o + 1] = cz[i]; cData[o + 2] = cy[i]; cData[o + 3] = Math.min(ROWS, clen[i] * (1 + 0.35 * audio.bass + 0.6 * wBuild));
            cData[o + 4] = cseed[i]; cData[o + 5] = cbr[i]; cData[o + 6] = crate[i]; cData[o + 7] = 1;
            nc++;
          }

          // beat words (runes by default, readable chorus words when lyrics are active)
          if ((audio.beat || audio.snare.hit) && !wordOn) {
            beatN++;
            const every = sec === 'calm' ? 2 : sec === 'break' ? 3 : 1;
            if ((audio.beat && beatN % every === 0) || (audio.snare.hit && sec !== 'calm')) {
              const synced = ctx.lyrics?.mode === 'synced';
              if (!(home && rand() < 0.45) && (!synced || (audio.beat && beatN % 2 === 0))) {
                beatWord(t, sec === 'drop' || audio.kick.hit);
                if (!synced && (wDrop > 0.5 || wBuild > 0.6)) beatWord(t, false);
              }
            }
          }
          if (snap && sec !== 'drop' && ctx.lyrics?.mode !== 'synced') { beatWord(t, false, true); if (sec === 'build') beatWord(t, false, true); }

          // free glyph update (word targets live in camera space so the word stays framed)
          const FX = -V[2], FY = -V[6], FZ = -V[10];
          let nf = 0;
          for (let s = 0; s < MAXF; s++) {
            if (!falive[s]) continue;
            fage[s] += dt;
            let x, y, z, br, g, ci = 0;
            if (fkind[s] === 0) {
              const a = fage[s] - fdel[s];
              if (a > flife[s]) { falive[s] = 0; continue; }
              if (a < 0) continue;
              x = fx[s]; y = fy[s]; z = fz[s];
              if (flyric[s]) {
                // Karaoke word: dim until sung, a white-hot flash when sung, then steady; fades with its line.
                const since = flit[s] < 0 ? -1 : Math.max(0, t - flit[s]);
                br = (since < 0 ? 0.14 : 1.35 + 1.5 * Math.exp(-since * 5)) * fglow[s] * clamp(a / 0.15) * clamp((flife[s] - a) / 0.3);
                if (since >= 0 && since < 0.45) ci = 2;
              } else br = (a < 0.025 ? a / 0.025 : Math.exp(-(a - 0.025) * 3.0)) * 2.6;
              br *= home ? 0.5 : 1;
              g = a < 0.16 ? randomGlyph() : fg[s];
            } else {
              const T = wordT;
              const d = fdel[s];
              g = glyphBase + Math.floor(fract(Math.sin(fg[s] + Math.floor(T * (T < tHold0 ? 12 : 2.5) + fg[s])) * 43758.5) * glyphCount);
              if (T < tFly0 + d) {
                x = fsx[s]; y = fsy[s]; z = fsz[s];
                br = T < tFly0 ? 0.6 + 1.4 * (T / tFly0) : 2;
                ci = 2;
              } else if (T < tHold0 + d) {
                const u = clamp((T - tFly0 - d) / flyT);
                const e = u < 0.5 ? 4 * u * u * u : 1 - Math.pow(-2 * u + 2, 3) / 2;
                const wx_ = camX + FX * ftz[s] + RIGHT[0] * ftx[s] + UP[0] * fty[s];
                const wy_ = camY + FY * ftz[s] + RIGHT[1] * ftx[s] + UP[1] * fty[s];
                const wz_ = FZ * ftz[s] + RIGHT[2] * ftx[s] + UP[2] * fty[s];
                x = lerp(fsx[s], wx_, e); y = lerp(fsy[s], wy_, e) + Math.sin(u * Math.PI) * 0.8; z = lerp(fsz[s], wz_, e);
                br = 2.2;
                ci = u > 0.8 ? 0 : 2;
              } else if (T < tRel + d * 2) {
                const pulse = 1 + 0.03 * kickE;
                x = camX + FX * ftz[s] + (RIGHT[0] * ftx[s] + UP[0] * fty[s]) * pulse;
                y = camY + FY * ftz[s] + (RIGHT[1] * ftx[s] + UP[1] * fty[s]) * pulse;
                z = FZ * ftz[s] + (RIGHT[2] * ftx[s] + UP[2] * fty[s]) * pulse;
                fx[s] = x; fy[s] = y; fz[s] = z;
                br = 1.9 + 0.8 * kickE + 1.3 * Math.exp(-Math.max(0, t - hookFlash) * 5);
              } else {
                const a = T - tRel - d * 2;
                if (a > flife[s] + 0.6) { falive[s] = 0; continue; }
                fvy[s] -= 9 * dt; fx[s] += fvx[s] * dt; fy[s] += fvy[s] * dt;
                x = fx[s]; y = fy[s]; z = fz[s];
                br = 1.9 * clamp(1 - a / (flife[s] + 0.6));
              }
              br *= home ? 0.5 : 1;
            }
            const o = nf * 8;
            fData[o] = x; fData[o + 1] = y; fData[o + 2] = z; fData[o + 3] = fsize[s];
            const c0 = ci * 3;
            fData[o + 4] = g; fData[o + 5] = cols[c0] * br; fData[o + 6] = cols[c0 + 1] * br; fData[o + 7] = cols[c0 + 2] * br;
            nf++;
          }

          // ----- scene -----
          post.scene.bind();
          gl.disable(gl.BLEND);
          gl.useProgram(pBg);
          gl.uniform3fv(uB.u_c0, CV[0]); gl.uniform3fv(uB.u_c4, CV[4]);
          gl.uniform1f(uB.u_glow, (0.7 + 1.4 * audio.bass * K + 1.8 * kickE + 1.2 * snareE + 1.5 * wBuild + 1 * wDrop) * (home ? 0.65 : 1));
          gl.uniform1f(uB.u_asp, ASP);
          gl.uniform1f(uB.u_hy, 0.5 + pitch * 0.6);
          G.drawFullscreen();

          gl.enable(gl.BLEND);
          gl.blendFunc(gl.ONE, gl.ONE);
          gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, atlas.texture);
          gl.useProgram(pRain);
          gl.uniformMatrix4fv(uR.u_vp, false, VP);
          gl.uniform3fv(uR.u_right, RIGHT); gl.uniform3fv(uR.u_up, UP);
          gl.uniform1f(uR.u_cell, CELL);
          gl.uniform1f(uR.u_gt, gt);
          gl.uniform1f(uR.u_hat, hatE);
          gl.uniform1f(uR.u_base, glyphBase); gl.uniform1f(uR.u_count, glyphCount);
          gl.uniform1f(uR.u_headK, (1.8 + 0.9 * wBuild + 0.6 * wDrop + (freeze ? 1.2 : 0)) * (1 + 0.95 * kickE + 0.45 * snareE));
          gl.uniform1f(uR.u_dim, (wordOn ? lerp(1, 0.2, holdDim) : 1) * (home ? 0.72 : q === 'mini' || q === 'tile' ? 1.25 : 1) * (0.58 + 0.35 * level + 0.32 * kickE + 0.22 * snareE + 0.15 * wBuild + 0.1 * wDrop));
          gl.uniform1f(uR.u_fog, 0.05);
          gl.uniform3f(uR.u_cHead, cols[6] * 1.0, cols[7] * 1.0, cols[8] * 1.0);
          gl.uniform3fv(uR.u_cTail, CV[0]);
          gl.uniform3f(uR.u_cFar, cols[3] * 0.35 + cols[12] * 0.25, cols[4] * 0.35 + cols[13] * 0.25, cols[5] * 0.35 + cols[14] * 0.25);
          gl.uniform1i(uR.u_at, 0);
          gl.bindBuffer(gl.ARRAY_BUFFER, cbo);
          gl.bufferSubData(gl.ARRAY_BUFFER, 0, cData, 0, nc * 8);
          gl.bindVertexArray(cvao);
          gl.drawArraysInstanced(gl.TRIANGLES, 0, 6 * ROWS, nc);

          if (nf) {
            gl.useProgram(pFree);
            gl.uniformMatrix4fv(uF.u_vp, false, VP);
            gl.uniform3fv(uF.u_right, RIGHT); gl.uniform3fv(uF.u_up, UP);
            gl.uniform1i(uF.u_at, 0);
            gl.bindBuffer(gl.ARRAY_BUFFER, fbo);
            gl.bufferSubData(gl.ARRAY_BUFFER, 0, fData, 0, nf * 8);
            gl.bindVertexArray(fvao);
            gl.drawArraysInstanced(gl.TRIANGLES, 0, 6, nf);
          }
          gl.bindVertexArray(null);
          prevSec = sec;

          PO.trails = 0;
          PO.th = 0.18;
          PO.k1 = home ? 0.5 : 0.8;
          PO.k2 = QUAL[q].bloom2 ? (home ? 0.35 : 0.6) : 0;
          PO.exp = home ? 0.7 : 1.0;
          PO.time = t;
          PO.bg = ctx.palette.bgRgb;
          post.finish(PO);
        },

        dispose() {
          falive.fill(0);
        },
      };
    },
  });
})();
