/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * EpochViz Host & Design Contract (engine/host.js)
 * ============================================================================
 * This file defines the global `EpochViz` registry, palettes, settings store,
 * utility math/noise helpers, and the View host that runs both 2D and WebGL2
 * designs. This is the contract Epoch Next will reuse when embedding visualizers.
 *
 * DESIGN CONTRACT
 * ---------------
 * 1. Globals & DOM isolation:
 *    - Designs MUST touch no DOM beyond what `ctx` provides (no `document`,
 *      `window`, `localStorage`, etc.). Use `ctx.createCanvas(w, h)` for any
 *      offscreen 2D buffers or sprite atlases.
 *    - Designs MUST use no globals except `EpochViz` (for `EpochViz.register` and
 *      `EpochViz.util`).
 *
 * 2. Registration:
 *      EpochViz.register({
 *        id: 'orbit',                  // unique kebab-case slug
 *        name: 'Orbit',                // display title
 *        description: '...',           // short gallery subtitle
 *        kind: '2d' | 'gl',            // renderer type
 *        accent: '255,106,26',         // optional r,g,b accent for bar mode (defaults to palette[0])
 *        settings: [                   // optional schema rendered in fullscreen settings panel
 *          { key: 'speed', label: 'Speed', type: 'range', min: 0.2, max: 2, step: 0.1, default: 1 },
 *          { key: 'trails', label: 'Trails', type: 'toggle', default: true },
 *          { key: 'shape', label: 'Shape', type: 'select', options: ['circle', 'hex'], default: 'circle' },
 *          { key: 'word', label: 'Word', type: 'text', default: 'epoch', maxLength: 12 },
 *        ],
 *        create(ctx) {
 *          return {
 *            resize(w, h, dpr) {},     // pixel dimensions and effective DPR
 *            frame(audio, t, dt) {},   // render one frame; t in seconds, dt clamped <= 0.1s
 *            dispose() {},             // release any design-owned resources
 *          };
 *        },
 *      });
 *
 * 3. Context (`ctx`) passed to `create(ctx)`:
 *    - `ctx.canvas`        : HTMLCanvasElement (2D target or shared WebGL2 canvas)
 *    - `ctx.ctx2d` / `c`   : CanvasRenderingContext2D for kind === '2d' (null for 'gl')
 *    - `ctx.gl`            : Scoped EpochVizGL handle for kind === 'gl' (null for '2d')
 *    - `ctx.mode`          : Live placement mode: 'alone' | 'full' | 'home' | 'mini' | 'bar'
 *                            (designs can adapt, e.g. calmer/dimmer in 'home')
 *    - `ctx.quality`       : Live quality tier: 'tile' | 'mini' | 'home' | 'full'
 *    - `ctx.palette`       : Live palette: { id, name, bg, bgRgb, colors[5], rgb[5] }
 *                            Semantic color slots:
 *                              [0] primary accent  [1] secondary accent
 *                              [2] light/cream     [3] contrast A   [4] contrast B
 *    - `ctx.settings`      : Live object of persisted setting values keyed by `setting.key`
 *    - `ctx.intensity`     : Live intensity multiplier (0.3 calm -> 1.0 default -> 1.7 wild)
 *    - `ctx.frameMs`       : Live smoothed real interval between frames in ms (for adaptive resolution)
 *    - `ctx.rand()`        : Seeded deterministic PRNG returning [0, 1)
 *    - `ctx.createCanvas(w, h)` : Allocates an offscreen 2D canvas without touching `document`
 *    - `ctx.sprites`       : Live cached sprites for the active palette:
 *                            { accent, secondary, light, vignette }
 *    - `ctx.lyrics`        : Live lyrics state:
 *                            { enabled, status, words: [...ranked], latest: [...] }
 *                            (read-only snapshot; empty/disabled unless turned on)
 *
 * 4. Audio frame (`audio`) passed to `frame(audio, t, dt)`:
 *    - Bands (0..1, smoothed): sub, bass, lowMid, mid, highMid, high, air
 *    - Levels (0..1): level, avgLevel, pulse
 *    - Onsets: kick, snare, hat — each { hit: boolean, strength: number (0..1) }
 *              plus convenience `beat: boolean` and `beatCount: number`
 *    - Rhythm: bpm (number), beatPhase (0..1), barPhase (0..1 over 4 beats)
 *    - Structure: section ('intro' | 'build' | 'drop' | 'break' | 'calm'),
 *                 drop (boolean, true on the single frame a drop starts),
 *                 progress (0..1 position through current track or 96s sim cycle)
 *    - Raw buffers: spectrum (Float32Array(128), log-binned 0..1),
 *                   waveform (Float32Array(2048), -1..1)
 * ============================================================================
 */
(function (root) {
  'use strict';

  const TAU = Math.PI * 2;
  const clamp = (v, a = 0, b = 1) => (v < a ? a : v > b ? b : v);
  const lerp = (a, b, t) => a + (b - a) * t;
  const fract = (x) => x - Math.floor(x);

  function hexToRgb(hex) {
    const h = hex.replace('#', '');
    const n = parseInt(h.length === 3 ? h.replace(/(.)/g, '$1$1') : h, 16);
    return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
  }

  function rgba(rgb, a) {
    return `rgba(${rgb[0]},${rgb[1]},${rgb[2]},${a})`;
  }

  // Deterministic 3D value noise (exact v1 permutation & values for visual parity)
  const PERM = new Uint8Array(512);
  const RV = new Float32Array(256);
  (function initNoise() {
    let s = 1337;
    const r = () => (s = (s * 16807) % 2147483647) / 2147483647;
    const p = [];
    for (let i = 0; i < 256; i++) {
      p[i] = i;
      RV[i] = r() * 2 - 1;
    }
    for (let i = 255; i > 0; i--) {
      const j = (r() * (i + 1)) | 0;
      const tmp = p[i];
      p[i] = p[j];
      p[j] = tmp;
    }
    for (let i = 0; i < 512; i++) PERM[i] = p[i & 255];
  })();

  function noise3(x, y, z) {
    const X = Math.floor(x), Y = Math.floor(y), Z = Math.floor(z);
    const fx = x - X, fy = y - Y, fz = z - Z;
    const u = fx * fx * (3 - 2 * fx);
    const v = fy * fy * (3 - 2 * fy);
    const w = fz * fz * (3 - 2 * fz);
    const xi = X & 255, yi = Y & 255, zi = Z & 255;
    const a = PERM[xi] + yi, b = PERM[xi + 1] + yi;
    const aa = PERM[a] + zi, ab = PERM[a + 1] + zi;
    const ba = PERM[b] + zi, bb = PERM[b + 1] + zi;
    const x1 = RV[PERM[aa]] + (RV[PERM[ba]] - RV[PERM[aa]]) * u;
    const x2 = RV[PERM[ab]] + (RV[PERM[bb]] - RV[PERM[ab]]) * u;
    const x3 = RV[PERM[aa + 1]] + (RV[PERM[ba + 1]] - RV[PERM[aa + 1]]) * u;
    const x4 = RV[PERM[ab + 1]] + (RV[PERM[bb + 1]] - RV[PERM[ab + 1]]) * u;
    const y1 = x1 + (x2 - x1) * v;
    const y2 = x3 + (x4 - x3) * v;
    return y1 + (y2 - y1) * w;
  }

  function hashString(str) {
    let h = 2166136261 >>> 0;
    for (let i = 0; i < str.length; i++) {
      h ^= str.charCodeAt(i);
      h = Math.imul(h, 16777619);
    }
    return h >>> 0;
  }

  // Mulberry32 deterministic PRNG
  function createRng(seed) {
    let a = (typeof seed === 'string' ? hashString(seed) : seed) >>> 0;
    if (a === 0) a = 0x9e3779b9;
    return function rand() {
      a = (a + 0x6d2b79f5) >>> 0;
      let t = Math.imul(a ^ (a >>> 15), 1 | a);
      t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }

  function createCanvas(w, h) {
    const c = document.createElement('canvas');
    if (w) c.width = Math.max(1, Math.round(w));
    if (h) c.height = Math.max(1, Math.round(h));
    return c;
  }

  function makeGlowSprite(rgb) {
    const c = createCanvas(64, 64);
    const x = c.getContext('2d');
    const gr = x.createRadialGradient(32, 32, 0, 32, 32, 32);
    gr.addColorStop(0, rgba(rgb, 1));
    gr.addColorStop(0.22, rgba(rgb, 0.5));
    gr.addColorStop(0.55, rgba(rgb, 0.12));
    gr.addColorStop(1, rgba(rgb, 0));
    x.fillStyle = gr;
    x.fillRect(0, 0, 64, 64);
    return c;
  }

  function makeVignetteSprite() {
    const c = createCanvas(256, 256);
    const x = c.getContext('2d');
    const g = x.createRadialGradient(128, 128, 50, 128, 128, 182);
    g.addColorStop(0, 'rgba(0,0,0,0)');
    g.addColorStop(1, 'rgba(0,0,0,.72)');
    x.fillStyle = g;
    x.fillRect(0, 0, 256, 256);
    return c;
  }

  // Palettes: 5 colours + background each
  const RAW_PALETTES = [
    { id: 'epoch', name: 'Epoch Next', bg: '#0b0b0c', colors: ['#ff6a1a', '#ffb36b', '#f2efe9', '#e8366d', '#7b5cff'] },
    { id: 'mono', name: 'Mono', bg: '#09090a', colors: ['#f2f0ec', '#b8b4ad', '#ffffff', '#8a8680', '#5a5854'] },
    { id: 'ember', name: 'Ember', bg: '#0c0807', colors: ['#ff4518', '#ff9e3d', '#ffe8d1', '#c9184a', '#ffbe0b'] },
    { id: 'ice', name: 'Ice', bg: '#070a0f', colors: ['#38bdf8', '#a5f3fc', '#eef7ff', '#818cf8', '#2dd4bf'] },
    { id: 'neon', name: 'Neon', bg: '#08070e', colors: ['#ff2e97', '#00f5d4', '#f8f5ff', '#9b5de5', '#fee440'] },
  ];

  const PALETTES = RAW_PALETTES.map((p) => ({
    id: p.id,
    name: p.name,
    bg: p.bg,
    bgRgb: hexToRgb(p.bg),
    colors: p.colors.slice(),
    rgb: p.colors.map(hexToRgb),
  }));
  const PALETTE_MAP = Object.fromEntries(PALETTES.map((p) => [p.id, p]));

  const spriteCache = new Map();
  let sharedVignette = null;

  function getSpritesForPalette(pal) {
    if (!sharedVignette) sharedVignette = makeVignetteSprite();
    let s = spriteCache.get(pal.id);
    if (!s) {
      // For 'epoch', keep exact v1 light glow warmth (255,238,222)
      const lightRgb = pal.id === 'epoch' ? [255, 238, 222] : pal.rgb[2];
      s = {
        accent: makeGlowSprite(pal.rgb[0]),
        secondary: makeGlowSprite(pal.rgb[1]),
        light: makeGlowSprite(lightRgb),
        vignette: sharedVignette,
      };
      spriteCache.set(pal.id, s);
    }
    return s;
  }

  // Global host state
  let activePalette = PALETTE_MAP.epoch;
  let intensityMultiplier = 1.0; // 0.3..1.7
  const paletteListeners = [];

  function getPalette() {
    return activePalette;
  }

  function setPalette(id) {
    const p = PALETTE_MAP[id === 'dot' ? 'epoch' : id];
    if (!p) return activePalette;
    activePalette = p;
    for (const fn of paletteListeners) fn(p);
    return p;
  }

  function onPaletteChange(fn) {
    paletteListeners.push(fn);
  }

  function setIntensity(k) {
    intensityMultiplier = clamp(k, 0.1, 3.0);
  }

  function getIntensity() {
    return intensityMultiplier;
  }

  // Only the artwork's fixed defaults are needed here. Epoch Next Core stores
  // and validates the shared appearance, never the playback source.
  function getSettings(design) {
    return Object.fromEntries((design.settings || []).map(s => [s.key, s.default]));
  }

  // Design registry
  const designs = [];
  const designMap = new Map();

  function register(def) {
    if (!def || !def.id || typeof def.create !== 'function') {
      throw new Error('EpochViz.register: design must have id and create(ctx)');
    }
    const normalized = {
      id: def.id,
      name: def.name || def.id,
      description: def.description || '',
      kind: def.kind === 'gl' ? 'gl' : '2d',
      accent: def.accent || null,
      settings: Array.isArray(def.settings) ? def.settings : [],
      create: def.create,
    };
    const existingIdx = designs.findIndex((d) => d.id === normalized.id);
    if (existingIdx >= 0) designs[existingIdx] = normalized;
    else designs.push(normalized);
    designMap.set(normalized.id, normalized);
    return normalized;
  }

  function getDesign(idOrIndex) {
    if (typeof idOrIndex === 'number') return designs[idOrIndex] || null;
    return designMap.get(idOrIndex) || null;
  }

  // Quality tiers -> resolution scale factor relative to CSS pixels
  function getScaleForQuality(quality, w, h) {
    const dpr = Math.min(root.devicePixelRatio || 1, 1.5, Math.sqrt(1450000 / Math.max(w * h, 1)));
    switch (quality) {
      case 'tile':
        return dpr * 0.62;
      case 'mini':
        return Math.min(dpr, 1.5);
      case 'home':
        return Math.min(dpr, 1.5);
      case 'full':
      default:
        return dpr;
    }
  }

  // ResizeObserver shared across Views
  const ro = new ResizeObserver((entries) => {
    for (const entry of entries) {
      const v = entry.target._epochView;
      if (v) {
        v.cw = entry.contentRect.width;
        v.ch = entry.contentRect.height;
      }
    }
  });

  function drawWebGL2Fallback(ctx2d, w, h, pal) {
    ctx2d.setTransform(1, 0, 0, 1, 0, 0);
    ctx2d.globalAlpha = 1;
    ctx2d.globalCompositeOperation = 'source-over';
    ctx2d.fillStyle = pal.bg;
    ctx2d.fillRect(0, 0, w, h);
    ctx2d.fillStyle = 'rgba(242, 239, 233, 0.42)';
    const fs = Math.max(11, Math.round(Math.min(w, h) * 0.055));
    ctx2d.font = `500 ${fs}px Inter, system-ui, sans-serif`;
    ctx2d.textAlign = 'center';
    ctx2d.textBaseline = 'middle';
    ctx2d.fillText('Needs WebGL2', w / 2, h / 2);
  }

  function drawIdleFallback(ctx2d, w, h, pal) {
    ctx2d.setTransform(1, 0, 0, 1, 0, 0);
    ctx2d.globalAlpha = 1;
    ctx2d.globalCompositeOperation = 'source-over';
    ctx2d.fillStyle = pal.bg;
    ctx2d.fillRect(0, 0, w, h);
    const cx = w * 0.5, cy = h * 0.5, r = Math.max(w, h) * 0.45;
    const g = ctx2d.createRadialGradient(cx, cy, 0, cx, cy, r);
    g.addColorStop(0, rgba(pal.rgb[0], 0.28));
    g.addColorStop(0.55, rgba(pal.rgb[1], 0.1));
    g.addColorStop(1, rgba(pal.bgRgb, 0));
    ctx2d.fillStyle = g;
    ctx2d.fillRect(0, 0, w, h);
  }

  const views = new Set();
  let glContextHooked = false;
  function hookGLContext() {
    if (glContextHooked || !root.EpochVizGL || typeof root.EpochVizGL.onContextLost !== 'function') return;
    glContextHooked = true;
    root.EpochVizGL.onContextLost(() => {
      for (const view of [...views]) view.onContextLost();
    });
    root.EpochVizGL.onContextRestored(() => {
      for (const view of [...views]) view.onContextRestored();
    });
  }

  class View {
    constructor(canvas, design, opts) {
      opts = opts || {};
      this.cv = canvas;
      this.ctx2d = canvas.getContext('2d', { alpha: false });
      this.mode = opts.mode || 'alone';
      this.quality = opts.quality || 'full';
      this.directGL = !!opts.directGL;
      this.cw = canvas.clientWidth;
      this.ch = canvas.clientHeight;
      this.vis = true;
      this.w = 0;
      this.h = 0;
      this.lt = -1;
      this.lb = -1;
      this.frameMs = 16.67;
      this.lastNow = -1;
      this.inst = null;
      this.glScope = null;
      this.glMounted = false;
      this.needsFallback = false;
      this.contextLost = false;
      this.lastAudio = null;
      this.lastT = 0;
      this.lastOpts = null;
      canvas._epochView = this;
      views.add(this);
      ro.observe(canvas);
      if (design) this.set(design);
    }

    setMode(mode, quality) {
      this.mode = mode;
      if (quality) this.quality = quality;
      this.cw = 0;
      this.ch = 0;
      this.w = 0;
      this.h = 0;
      this.lastNow = -1;
    }

    detachDirectGL() {
      if (this.glMounted && root.EpochVizGL && root.EpochVizGL.canvas) {
        const glCv = root.EpochVizGL.canvas;
        if (glCv.parentNode) glCv.parentNode.removeChild(glCv);
        this.cv.style.display = '';
        this.glMounted = false;
      }
    }

    disposeCurrent() {
      this.detachDirectGL();
      if (this.inst && typeof this.inst.dispose === 'function') {
        try {
          this.inst.dispose();
        } catch (err) {
          console.error('[EpochViz] dispose error:', err);
        }
      }
      this.inst = null;
      if (this.glScope) {
        this.glScope.dispose();
        this.glScope = null;
      }
      this.needsFallback = false;
      this.contextLost = false;
    }

    paintFallback(W, H) {
      if (W !== this.w || H !== this.h) {
        this.cv.width = W;
        this.cv.height = H;
        this.w = W;
        this.h = H;
      }
      if (this.contextLost) drawIdleFallback(this.ctx2d, W, H, activePalette);
      else drawWebGL2Fallback(this.ctx2d, W, H, activePalette);
    }

    enterContextLost() {
      if (!this.design || this.design.kind !== 'gl') return;
      const prevW = this.w, prevH = this.h;
      this.disposeCurrent();
      this.needsFallback = true;
      this.contextLost = true;
      this.w = 0;
      this.h = 0;
      const cw = this.cw >= 4 ? this.cw : (this.cv.parentNode ? this.cv.parentNode.clientWidth : this.cv.clientWidth);
      const ch = this.ch >= 4 ? this.ch : (this.cv.parentNode ? this.cv.parentNode.clientHeight : this.cv.clientHeight);
      const scale = getScaleForQuality(this.quality, cw, ch);
      const W = Math.round(cw * scale) || prevW;
      const H = Math.round(ch * scale) || prevH;
      if (W >= 4 && H >= 4) this.paintFallback(W, H);
    }

    onContextLost() {
      this.enterContextLost();
    }

    onContextRestored() {
      if (!this.design || this.design.kind !== 'gl') return;
      this.set(this.design);
      if (!this.needsFallback && this.lastAudio) {
        const opts = this.lastOpts ? Object.assign({}, this.lastOpts, { skipBlit: false }) : undefined;
        this.render(this.lastAudio, this.lastT, opts);
      }
    }

    set(design) {
      this.disposeCurrent();
      this.design = design;
      this.w = 0;
      this.h = 0;
      this.lt = -1;
      this.lb = -1;
      this.frameMs = 16.67;
      this.lastNow = -1;
      if (!design) return;

      const isGL = design.kind === 'gl';
      if (isGL) hookGLContext();
      if (isGL && (!root.EpochVizGL || !root.EpochVizGL.isSupported())) {
        this.needsFallback = true;
        this.contextLost = !!(root.EpochVizGL && root.EpochVizGL.gl && root.EpochVizGL.isLost());
        return;
      }

      try {
        if (isGL) {
          this.glScope = root.EpochVizGL.createScope();
        }

        const self = this;
        const rand = createRng(design.id + ':' + (this.directGL ? 'fs' : 'tile'));
        const settings = getSettings(design);

        const EMPTY_LYRICS = Object.freeze({
          enabled: false,
          status: '',
          words: Object.freeze([]),
          latest: Object.freeze([]),
        });

        const ctx = {
          canvas: isGL ? this.glScope.canvas : this.cv,
          c: isGL ? null : this.ctx2d,
          ctx2d: isGL ? null : this.ctx2d,
          gl: isGL ? this.glScope : null,
          get mode() { return self.mode; },
          get quality() { return self.quality; },
          get palette() { return activePalette; },
          get intensity() { return intensityMultiplier; },
          get frameMs() { return self.frameMs; },
          get sprites() { return getSpritesForPalette(activePalette); },
          get lyrics() { return root.EpochVizLyrics ? root.EpochVizLyrics.getState() : EMPTY_LYRICS; },
          settings,
          rand,
          createCanvas,
        };

        this.inst = design.create(ctx);
      } catch (err) {
        if (isGL && (!root.EpochVizGL || !root.EpochVizGL.isSupported())) {
          this.enterContextLost();
          return;
        }
        throw err;
      }
    }

    syncDirectGLMount() {
      if (!this.directGL || !this.design || this.design.kind !== 'gl' || this.needsFallback) {
        this.detachDirectGL();
        return;
      }
      const parent = this.cv.parentNode;
      const glCv = root.EpochVizGL && root.EpochVizGL.canvas;
      if (!parent || !glCv) return;
      if (glCv.parentNode !== parent) {
        glCv.style.cssText = 'position:absolute;inset:0;width:100%;height:100%;display:block';
        parent.appendChild(glCv);
      }
      this.cv.style.display = 'none';
      this.glMounted = true;
    }

    render(audio, t, opts) {
      if (!this.design) return;
      this.lastAudio = audio;
      this.lastT = t;
      this.lastOpts = opts || null;
      // Measure container if canvas is hidden (directGL) or size not yet reported
      let cw = this.glMounted && this.cv.parentNode ? this.cv.parentNode.clientWidth : this.cw;
      let ch = this.glMounted && this.cv.parentNode ? this.cv.parentNode.clientHeight : this.ch;
      if (cw < 4 || ch < 4) {
        const el = this.glMounted && this.cv.parentNode ? this.cv.parentNode : this.cv;
        cw = el.clientWidth;
        ch = el.clientHeight;
      }
      const scale = getScaleForQuality(this.quality, cw, ch);
      const W = Math.round(cw * scale);
      const H = Math.round(ch * scale);
      if (W < 4 || H < 4) return;

      const isGL = this.design.kind === 'gl';
      if (isGL && (!root.EpochVizGL || !root.EpochVizGL.isSupported())) {
        if (!this.needsFallback || (root.EpochVizGL?.gl && !this.contextLost)) this.enterContextLost();
        this.paintFallback(W, H);
        return;
      }

      if (this.needsFallback) {
        this.paintFallback(W, H);
        return;
      }

      if (isGL && this.directGL) this.syncDirectGLMount();

      if (W !== this.w || H !== this.h) {
        if (!isGL || !this.glMounted) {
          this.cv.width = W;
          this.cv.height = H;
        }
        if (isGL) {
          root.EpochVizGL.ensureSize(W, H);
        }
        this.w = W;
        this.h = H;
        if (this.inst && typeof this.inst.resize === 'function') {
          this.inst.resize(W, H, scale);
        }
      } else if (isGL) {
        root.EpochVizGL.ensureSize(W, H);
      }

      if (!(opts && opts.fixedClock)) {
        const now = typeof performance !== 'undefined' ? performance.now() : Date.now();
        if (this.lastNow >= 0) {
          const realMs = now - this.lastNow;
          if (realMs <= 250) {
            this.frameMs += (clamp(realMs, 1, 200) - this.frameMs) * 0.12;
          }
        }
        this.lastNow = now;
      }

      const dt = this.lt < 0 ? 1 / 60 : Math.min(0.1, Math.max(0.001, t - this.lt));
      this.lt = t;

      // Per-view beat delivery (so 30fps tiles don't miss beats occurring on skipped frames)
      const beatChanged = this.lb >= 0 && audio.beatCount > this.lb;
      this.lb = audio.beatCount;
      const frameAudio = beatChanged && !audio.beat && !audio.suppressSyntheticBeat
        ? Object.assign({}, audio, { beat: true, kick: { hit: true, strength: Math.max(audio.kick.strength, 0.85) } })
        : audio;

      if (isGL) {
        if (!root.EpochVizGL || !root.EpochVizGL.isSupported()) {
          this.enterContextLost();
          this.paintFallback(W, H);
          return;
        }
        root.EpochVizGL.resetState();
        try {
          this.inst.frame(frameAudio, t, dt);
        } catch (err) {
          if (!root.EpochVizGL || !root.EpochVizGL.isSupported()) {
            this.enterContextLost();
            this.paintFallback(W, H);
            return;
          }
          throw err;
        }
        if (!root.EpochVizGL || !root.EpochVizGL.isSupported()) {
          this.enterContextLost();
          this.paintFallback(W, H);
          return;
        }
        root.EpochVizGL.resetState();
        if (!this.glMounted && !(opts && opts.skipBlit)) {
          const c = this.ctx2d;
          c.setTransform(1, 0, 0, 1, 0, 0);
          c.globalAlpha = 1;
          c.globalCompositeOperation = 'source-over';
          c.drawImage(root.EpochVizGL.canvas, 0, 0, W, H);
        }
      } else {
        const c = this.ctx2d;
        c.setTransform(1, 0, 0, 1, 0, 0);
        c.globalAlpha = 1;
        c.globalCompositeOperation = 'source-over';
        this.inst.frame(frameAudio, t, dt);
      }
    }

    destroy() {
      views.delete(this);
      this.lastAudio = null;
      this.lastOpts = null;
      this.disposeCurrent();
      ro.unobserve(this.cv);
      delete this.cv._epochView;
    }
  }

  root.EpochViz = {
    register,
    designs,
    getDesign,
    PALETTES,
    PALETTE_MAP,
    getPalette,
    setPalette,
    onPaletteChange,
    getIntensity,
    setIntensity,
    getSettings,
    View,
    util: {
      TAU,
      clamp,
      lerp,
      fract,
      noise3,
      hexToRgb,
      rgba,
      createRng,
    },
  };
})(window);
