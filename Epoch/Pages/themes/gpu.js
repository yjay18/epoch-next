/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Shared bounded WebGL resources and geometry-only dashboard ink. No page pixels, text, images or network.
(() => {
  'use strict';
  function device(canvas, options = {}) {
    const gl = canvas.getContext('webgl2', { alpha: true, antialias: false, premultipliedAlpha: false, powerPreference: 'low-power', preserveDrawingBuffer: canvas.dataset?.freeze === 'true', ...options });
    if (!gl) throw Error('WebGL2 unavailable');
    const resources = [];
    const own = (kind, value) => { resources.push([kind, value]); return value; };
    function program(v, f) {
      const shaders = [v, f].map((source, i) => { const s = own('Shader', gl.createShader(i ? gl.FRAGMENT_SHADER : gl.VERTEX_SHADER)); gl.shaderSource(s, source); gl.compileShader(s); if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw Error(gl.getShaderInfoLog(s)); return s; });
      const p = own('Program', gl.createProgram()); shaders.forEach(s => gl.attachShader(p, s)); gl.linkProgram(p); if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw Error(gl.getProgramInfoLog(p)); return p;
    }
    const texture = () => { const t = own('Texture', gl.createTexture()); gl.bindTexture(gl.TEXTURE_2D, t); for (const p of [gl.TEXTURE_MIN_FILTER, gl.TEXTURE_MAG_FILTER]) gl.texParameteri(gl.TEXTURE_2D, p, gl.LINEAR); for (const p of [gl.TEXTURE_WRAP_S, gl.TEXTURE_WRAP_T]) gl.texParameteri(gl.TEXTURE_2D, p, gl.CLAMP_TO_EDGE); return t; };
    return { gl, own, program, texture, dispose() { for (const [kind, value] of resources.reverse()) gl['delete' + kind](value); resources.length = 0; gl.getExtension('WEBGL_lose_context')?.loseContext(); } };
  }
  function ink(rects, width, height, light) {
    const canvas = document.createElement('canvas'), ratio = Math.min(1, 1600 / width);
    canvas.width = Math.max(1, Math.round(width * ratio)); canvas.height = Math.max(1, Math.round(height * ratio));
    const c = canvas.getContext('2d'); c.scale(ratio, ratio);
    c.fillStyle = light ? '#dedede' : '#222'; c.strokeStyle = light ? '#999' : '#888'; c.lineWidth = 1;
    for (const r of rects || []) { c.beginPath(); c.roundRect(r.x, r.y, r.width, r.height, r.radius || 12); c.fill(); c.stroke(); }
    return canvas;
  }
  window.EpochThemeGPU = { device, ink };
  window.EpochDesigns = Object.create(null);
})();
