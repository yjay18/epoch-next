/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
// Shared bloom passes preserve design-specific tone mapping and radius.
(function () {
  'use strict';
  const HDR = 'precision highp float;\nin vec2 v_uv;\nout vec4 o;\n';
  const FS_DOWN = `#version 300 es
${HDR}uniform sampler2D u_src; uniform vec2 u_tx; uniform float u_th;
void main(){
  vec3 c = texture(u_src, v_uv + u_tx*vec2(-1.,-1.)).rgb + texture(u_src, v_uv + u_tx*vec2(1.,-1.)).rgb
         + texture(u_src, v_uv + u_tx*vec2(-1.,1.)).rgb + texture(u_src, v_uv + u_tx*vec2(1.,1.)).rgb;
  c *= 0.25;
  float l = max(c.r, max(c.g, c.b));
  c *= max(l - u_th, 0.0) / max(l, 1e-4);
  o = vec4(c, 1.0);
}`;
  const FS_BLUR = `#version 300 es
${HDR}uniform sampler2D u_src; uniform vec2 u_dir;
void main(){
  vec3 c = texture(u_src, v_uv).rgb * 0.227027;
  c += (texture(u_src, v_uv + u_dir*1.384615).rgb + texture(u_src, v_uv - u_dir*1.384615).rgb) * 0.316216;
  c += (texture(u_src, v_uv + u_dir*3.230769).rgb + texture(u_src, v_uv - u_dir*3.230769).rgb) * 0.070270;
  o = vec4(c, 1.0);
}`;
  const FS_TRAIL = `#version 300 es
${HDR}uniform sampler2D u_prev, u_cur; uniform float u_decay;
void main(){ o = vec4(max(texture(u_prev, v_uv).rgb * u_decay, texture(u_cur, v_uv).rgb), 1.0); }`;

  function makePost(G, FS_COMP) {
    const gl = G.gl;
    const pDown = G.createFullscreenProgram(FS_DOWN);
    const pBlur = G.createFullscreenProgram(FS_BLUR);
    const pTrail = G.createFullscreenProgram(FS_TRAIL);
    const pComp = G.createFullscreenProgram(FS_COMP);
    const U = (p, names) => { const o = {}; for (const n of names) o[n] = gl.getUniformLocation(p, n); return o; };
    const uDown = U(pDown, ['u_src', 'u_tx', 'u_th']);
    const uBlur = U(pBlur, ['u_src', 'u_dir']);
    const uTrail = U(pTrail, ['u_prev', 'u_cur', 'u_decay']);
    const uComp = U(pComp, ['u_scene', 'u_b1', 'u_b2', 'u_k1', 'u_k2', 'u_exp', 'u_time', 'u_asp', 'u_bg']);
    let scene = null, trail = null, A = null, B = null, W = 0, H = 0, trailFresh = true;

    function tex(unit, t) { gl.activeTexture(gl.TEXTURE0 + unit); gl.bindTexture(gl.TEXTURE_2D, t); }
    function blur(pp) {
      gl.useProgram(pBlur);
      gl.uniform1i(uBlur.u_src, 0);
      pp.write.bind(); tex(0, pp.read.texture); gl.uniform2f(uBlur.u_dir, 1 / pp.width, 0); G.drawFullscreen(); pp.swap();
      pp.write.bind(); tex(0, pp.read.texture); gl.uniform2f(uBlur.u_dir, 0, 1 / pp.height); G.drawFullscreen(); pp.swap();
    }
    function down(src, sw, sh, dst, th) {
      gl.useProgram(pDown);
      dst.bind(); tex(0, src); gl.uniform1i(uDown.u_src, 0); gl.uniform2f(uDown.u_tx, 1 / sw, 1 / sh); gl.uniform1f(uDown.u_th, th);
      G.drawFullscreen();
    }
    return {
      resize(w, h) {
        W = w; H = h;
        const aw = Math.max(1, (w / 4) | 0), ah = Math.max(1, (h / 4) | 0);
        const bw = Math.max(1, (w / 12) | 0), bh = Math.max(1, (h / 12) | 0);
        if (!scene) {
          scene = G.createTarget(w, h); trail = G.createPingPong(w, h); A = G.createPingPong(aw, ah); B = G.createPingPong(bw, bh);
        } else { scene.resize(w, h); trail.resize(w, h); A.resize(aw, ah); B.resize(bw, bh); }
        trailFresh = true;
      },
      get scene() { return scene; },
      resetTrails() { trailFresh = true; },
      finish(o) {
        gl.disable(gl.BLEND);
        let src = scene;
        if (o.trails > 0 && !trailFresh) {
          gl.useProgram(pTrail);
          trail.write.bind();
          tex(0, trail.read.texture); tex(1, scene.texture);
          gl.uniform1i(uTrail.u_prev, 0); gl.uniform1i(uTrail.u_cur, 1); gl.uniform1f(uTrail.u_decay, o.trails);
          G.drawFullscreen(); trail.swap(); src = trail.read;
        } else if (o.trails > 0) {
          trail.clear(0, 0, 0, 1); trailFresh = false;
        }
        down(src.texture, W, H, A.read, o.th);
        blur(A);
        if (o.k2 > 0) {
          down(A.read.texture, A.width, A.height, B.read, 0);
          blur(B); blur(B);
        }
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        gl.viewport(0, 0, W, H);
        gl.useProgram(pComp);
        tex(0, src.texture); tex(1, A.read.texture); tex(2, B.read.texture);
        gl.uniform1i(uComp.u_scene, 0); gl.uniform1i(uComp.u_b1, 1); gl.uniform1i(uComp.u_b2, 2);
        gl.uniform1f(uComp.u_k1, o.k1); gl.uniform1f(uComp.u_k2, o.k2); gl.uniform1f(uComp.u_exp, o.exp);
        gl.uniform1f(uComp.u_time, o.time % 100); gl.uniform1f(uComp.u_asp, W / H);
        gl.uniform3f(uComp.u_bg, o.bg[0] / 255, o.bg[1] / 255, o.bg[2] / 255);
        G.drawFullscreen();
      },
    };
  }
  function blurBright(G, { bright, blur, rt, bA, bB, rw, rh, step }) {
    const gl = G.gl;
    gl.activeTexture(gl.TEXTURE0);
    bA.bind();
    gl.useProgram(bright.p);
    gl.bindTexture(gl.TEXTURE_2D, rt.texture);
    gl.uniform1i(bright.u.uTex, 0);
    gl.uniform2f(bright.u.uTexel, 1 / rw, 1 / rh);
    G.drawFullscreen();
    gl.useProgram(blur.p);
    gl.uniform1i(blur.u.uTex, 0);
    for (let it = 0; it < 2; it++) {
      bB.bind();
      gl.bindTexture(gl.TEXTURE_2D, bA.texture);
      gl.uniform2f(blur.u.uDir, (1 + it * step) / bA.width, 0);
      G.drawFullscreen();
      bA.bind();
      gl.bindTexture(gl.TEXTURE_2D, bB.texture);
      gl.uniform2f(blur.u.uDir, 0, (1 + it * step) / bA.height);
      G.drawFullscreen();
    }
  }
  window.EpochVizBloom = { HDR, makePost, blurBright };
})();
