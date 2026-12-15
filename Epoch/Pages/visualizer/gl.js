/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * EpochViz Shared WebGL2 Engine (engine/gl.js)
 * ============================================================================
 * Maintains a SINGLE offscreen WebGL2 context shared by all `kind: 'gl'`
 * designs so browser WebGL context limits are never hit.
 *
 * Provides per-design resource scoping (`EpochVizGL.createScope()`), readable
 * shader compile/link errors, fullscreen triangle rendering, float/half-float
 * render targets with automatic fallback, ping-pong buffers, 2D-canvas texture
 * upload, and full GL state reset between renders.
 */
(function (root) {
  'use strict';

  const FULLSCREEN_VERT = `#version 300 es
out vec2 v_uv;
void main() {
  vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  v_uv = p;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}`;

  let initialized = false;
  let glCanvas = null;
  let gl = null;
  let emptyVao = null;
  let contextLost = false;
  const lostListeners = new Set();
  const restoredListeners = new Set();
  let ext = {
    floatRT: false,
    halfFloatRT: false,
    floatLinear: false,
    halfFloatLinear: false,
  };

  function setupContext() {
    ext.floatRT = !!gl.getExtension('EXT_color_buffer_float');
    ext.halfFloatRT = !!(gl.getExtension('EXT_color_buffer_half_float') || ext.floatRT);
    ext.floatLinear = !!gl.getExtension('OES_texture_float_linear');
    ext.halfFloatLinear = !!gl.getExtension('OES_texture_half_float_linear');
    emptyVao = gl.createVertexArray();
  }

  function isLost() {
    return contextLost || !gl || gl.isContextLost();
  }

  function init() {
    if (initialized) return !!gl;
    initialized = true;
    try {
      glCanvas = document.createElement('canvas');
      glCanvas.width = 2;
      glCanvas.height = 2;
      gl = glCanvas.getContext('webgl2', {
        alpha: false,
        antialias: true,
        depth: false,
        stencil: false,
        preserveDrawingBuffer: true,
        powerPreference: 'default',
      });
      if (!gl) {
        glCanvas = null;
        return false;
      }
      contextLost = gl.isContextLost();
      if (!contextLost) setupContext();
      glCanvas.addEventListener('webglcontextlost', (event) => {
        event.preventDefault();
        contextLost = true;
        emptyVao = null;
        for (const fn of [...lostListeners]) {
          try { fn(); } catch (err) { console.error('[EpochVizGL] context lost listener error:', err); }
        }
      });
      glCanvas.addEventListener('webglcontextrestored', () => {
        contextLost = false;
        setupContext();
        for (const fn of [...restoredListeners]) {
          try { fn(); } catch (err) { console.error('[EpochVizGL] context restored listener error:', err); }
        }
      });
      return true;
    } catch (_) {
      gl = null;
      glCanvas = null;
      return false;
    }
  }

  function isSupported() {
    return init() && !isLost();
  }

  function onContextLost(fn) {
    lostListeners.add(fn);
    return () => lostListeners.delete(fn);
  }

  function onContextRestored(fn) {
    restoredListeners.add(fn);
    return () => restoredListeners.delete(fn);
  }

  function ensureSize(w, h) {
    if (!isSupported()) return;
    w = Math.max(1, w | 0);
    h = Math.max(1, h | 0);
    if (glCanvas.width !== w || glCanvas.height !== h) {
      glCanvas.width = w;
      glCanvas.height = h;
    }
    gl.viewport(0, 0, w, h);
  }

  function resetState() {
    if (!gl || isLost()) return;
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    gl.bindVertexArray(null);
    gl.bindBuffer(gl.ARRAY_BUFFER, null);
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, null);
    gl.useProgram(null);
    gl.disable(gl.BLEND);
    gl.disable(gl.DEPTH_TEST);
    gl.disable(gl.CULL_FACE);
    gl.disable(gl.SCISSOR_TEST);
    gl.disable(gl.STENCIL_TEST);
    gl.blendFunc(gl.ONE, gl.ZERO);
    gl.blendEquation(gl.FUNC_ADD);
    gl.colorMask(true, true, true, true);
    gl.depthMask(true);
    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, false);
    for (let i = 0; i < 8; i++) {
      gl.activeTexture(gl.TEXTURE0 + i);
      gl.bindTexture(gl.TEXTURE_2D, null);
    }
    gl.activeTexture(gl.TEXTURE0);
    gl.viewport(0, 0, glCanvas.width, glCanvas.height);
  }

  function formatShaderError(kind, log, source) {
    const lines = source.split('\n');
    const errorLines = new Set();
    const re = /ERROR:\s*\d+:(\d+):/g;
    let m;
    while ((m = re.exec(log))) errorLines.add(parseInt(m[1], 10));
    const numbered = lines
      .map((ln, idx) => {
        const n = idx + 1;
        const mark = errorLines.has(n) ? '>>' : '  ';
        return `${mark} ${String(n).padStart(3, ' ')} | ${ln}`;
      })
      .filter((_, idx) => errorLines.size === 0 || [...errorLines].some((e) => Math.abs(e - (idx + 1)) <= 3))
      .join('\n');
    return `[EpochVizGL] ${kind} shader compile failed:\n${log.trim()}\n${numbered}`;
  }

  function resolveTargetFormats(preferred) {
    const candidates = [];
    if (preferred === 'float' && ext.floatRT) {
      candidates.push({
        name: 'rgba32f',
        internalFormat: gl.RGBA32F,
        format: gl.RGBA,
        type: gl.FLOAT,
        linear: ext.floatLinear,
      });
    }
    if ((preferred === 'half' || preferred === 'float' || !preferred) && ext.halfFloatRT) {
      candidates.push({
        name: 'rgba16f',
        internalFormat: gl.RGBA16F,
        format: gl.RGBA,
        type: gl.HALF_FLOAT,
        linear: true, // WebGL2 core guarantees linear filtering for HALF_FLOAT
      });
    }
    candidates.push({
      name: 'rgba8',
      internalFormat: gl.RGBA8,
      format: gl.RGBA,
      type: gl.UNSIGNED_BYTE,
      linear: true,
    });
    return candidates;
  }

  function createScope() {
    if (!isSupported()) {
      throw new Error('[EpochVizGL] WebGL2 is not supported or context is lost.');
    }

    const resources = {
      programs: new Set(),
      shaders: new Set(),
      buffers: new Set(),
      textures: new Set(),
      framebuffers: new Set(),
      renderbuffers: new Set(),
      vaos: new Set(),
    };

    function track(kind, res) {
      if (res && resources[kind]) resources[kind].add(res);
      return res;
    }

    function compileShader(type, source) {
      if (isLost()) throw new Error('[EpochVizGL] WebGL2 context lost.');
      const sh = gl.createShader(type);
      if (!sh) throw new Error('[EpochVizGL] WebGL2 context lost.');
      gl.shaderSource(sh, source);
      gl.compileShader(sh);
      if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
        const log = gl.getShaderInfoLog(sh) || 'Unknown shader compile error';
        gl.deleteShader(sh);
        if (isLost()) throw new Error('[EpochVizGL] WebGL2 context lost.');
        const label = type === gl.VERTEX_SHADER ? 'VERTEX' : 'FRAGMENT';
        throw new Error(formatShaderError(label, log, source));
      }
      return track('shaders', sh);
    }

    function createProgram(vertSrc, fragSrc) {
      const vs = compileShader(gl.VERTEX_SHADER, vertSrc);
      const fs = compileShader(gl.FRAGMENT_SHADER, fragSrc);
      if (isLost()) {
        gl.deleteShader(vs);
        gl.deleteShader(fs);
        resources.shaders.delete(vs);
        resources.shaders.delete(fs);
        throw new Error('[EpochVizGL] WebGL2 context lost.');
      }
      const prog = gl.createProgram();
      if (!prog) {
        gl.deleteShader(vs);
        gl.deleteShader(fs);
        resources.shaders.delete(vs);
        resources.shaders.delete(fs);
        throw new Error('[EpochVizGL] WebGL2 context lost.');
      }
      gl.attachShader(prog, vs);
      gl.attachShader(prog, fs);
      gl.linkProgram(prog);
      // Shaders can be deleted once linked
      gl.deleteShader(vs);
      gl.deleteShader(fs);
      resources.shaders.delete(vs);
      resources.shaders.delete(fs);
      if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) {
        const log = gl.getProgramInfoLog(prog) || 'Unknown program link error';
        gl.deleteProgram(prog);
        if (isLost()) throw new Error('[EpochVizGL] WebGL2 context lost.');
        throw new Error(`[EpochVizGL] Program link failed:\n${log.trim()}`);
      }
      return track('programs', prog);
    }

    function createFullscreenProgram(fragSrc) {
      return createProgram(FULLSCREEN_VERT, fragSrc);
    }

    function drawFullscreen() {
      gl.bindVertexArray(emptyVao);
      gl.drawArrays(gl.TRIANGLES, 0, 3);
      gl.bindVertexArray(null);
    }

    function createTarget(w, h, opts) {
      opts = opts || {};
      const wrap = opts.wrap || gl.CLAMP_TO_EDGE;
      const wantFilter = opts.filter || gl.LINEAR;
      const candidates = resolveTargetFormats(opts.type || 'half');

      const tex = track('textures', gl.createTexture());
      const fbo = track('framebuffers', gl.createFramebuffer());
      let chosen = candidates[candidates.length - 1];
      let width = Math.max(1, w | 0);
      let height = Math.max(1, h | 0);

      function allocate(nw, nh) {
        width = Math.max(1, nw | 0);
        height = Math.max(1, nh | 0);
        gl.bindTexture(gl.TEXTURE_2D, tex);
        gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);

        for (const cand of candidates) {
          const filter = wantFilter === gl.LINEAR && !cand.linear ? gl.NEAREST : wantFilter;
          gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filter);
          gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filter);
          gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, wrap);
          gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, wrap);
          gl.texImage2D(gl.TEXTURE_2D, 0, cand.internalFormat, width, height, 0, cand.format, cand.type, null);
          gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, tex, 0);
          if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) === gl.FRAMEBUFFER_COMPLETE) {
            chosen = cand;
            break;
          }
        }
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        gl.bindTexture(gl.TEXTURE_2D, null);
      }

      allocate(width, height);

      return {
        fbo,
        texture: tex,
        get width() { return width; },
        get height() { return height; },
        get format() { return chosen.name; },
        bind() {
          gl.bindFramebuffer(gl.FRAMEBUFFER, fbo);
          gl.viewport(0, 0, width, height);
        },
        resize(nw, nh) {
          nw = Math.max(1, nw | 0);
          nh = Math.max(1, nh | 0);
          if (nw !== width || nh !== height) allocate(nw, nh);
        },
        dispose() {
          if (resources.framebuffers.has(fbo)) {
            gl.deleteFramebuffer(fbo);
            resources.framebuffers.delete(fbo);
          }
          if (resources.textures.has(tex)) {
            gl.deleteTexture(tex);
            resources.textures.delete(tex);
          }
        },
      };
    }

    function createPingPong(w, h, opts) {
      let a = createTarget(w, h, opts);
      let b = createTarget(w, h, opts);
      return {
        get read() { return a; },
        get write() { return b; },
        get width() { return a.width; },
        get height() { return a.height; },
        swap() {
          const tmp = a;
          a = b;
          b = tmp;
        },
        resize(nw, nh) {
          a.resize(nw, nh);
          b.resize(nw, nh);
        },
        clear(r = 0, g = 0, bl = 0, al = 0) {
          a.bind();
          gl.clearColor(r, g, bl, al);
          gl.clear(gl.COLOR_BUFFER_BIT);
          b.bind();
          gl.clear(gl.COLOR_BUFFER_BIT);
          gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        },
        dispose() {
          a.dispose();
          b.dispose();
        },
      };
    }

    function createTextureFromCanvas(sourceCanvas, opts) {
      opts = opts || {};
      const filter = opts.filter || gl.LINEAR;
      const wrap = opts.wrap || gl.CLAMP_TO_EDGE;
      const flipY = opts.flipY !== undefined ? !!opts.flipY : true;
      const tex = track('textures', gl.createTexture());

      function upload(cv) {
        gl.bindTexture(gl.TEXTURE_2D, tex);
        gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, flipY);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, filter);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, filter);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, wrap);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, wrap);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, cv);
        gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, false);
        gl.bindTexture(gl.TEXTURE_2D, null);
      }

      if (sourceCanvas) upload(sourceCanvas);

      return {
        texture: tex,
        get width() { return sourceCanvas ? sourceCanvas.width : 0; },
        get height() { return sourceCanvas ? sourceCanvas.height : 0; },
        update(cv) {
          sourceCanvas = cv || sourceCanvas;
          if (sourceCanvas) upload(sourceCanvas);
        },
        dispose() {
          if (resources.textures.has(tex)) {
            gl.deleteTexture(tex);
            resources.textures.delete(tex);
          }
        },
      };
    }

    function dispose() {
      if (!gl || isLost()) {
        for (const k of Object.keys(resources)) resources[k].clear();
        return;
      }
      for (const p of resources.programs) gl.deleteProgram(p);
      for (const s of resources.shaders) gl.deleteShader(s);
      for (const b of resources.buffers) gl.deleteBuffer(b);
      for (const t of resources.textures) gl.deleteTexture(t);
      for (const f of resources.framebuffers) gl.deleteFramebuffer(f);
      for (const r of resources.renderbuffers) gl.deleteRenderbuffer(r);
      for (const v of resources.vaos) gl.deleteVertexArray(v);
      for (const k of Object.keys(resources)) resources[k].clear();
    }

    return {
      gl,
      canvas: glCanvas,
      FULLSCREEN_VERT,
      extensions: Object.assign({}, ext),
      compileShader,
      createProgram,
      createFullscreenProgram,
      drawFullscreen,
      createTarget,
      createPingPong,
      createTextureFromCanvas,
      createBuffer: () => track('buffers', gl.createBuffer()),
      createTexture: () => track('textures', gl.createTexture()),
      createVertexArray: () => track('vaos', gl.createVertexArray()),
      createFramebuffer: () => track('framebuffers', gl.createFramebuffer()),
      createRenderbuffer: () => track('renderbuffers', gl.createRenderbuffer()),
      track,
      dispose,
    };
  }

  root.EpochVizGL = {
    isSupported,
    isLost,
    onContextLost,
    onContextRestored,
    get canvas() { init(); return glCanvas; },
    get gl() { init(); return gl; },
    FULLSCREEN_VERT,
    ensureSize,
    resetState,
    createScope,
  };
})(window);
