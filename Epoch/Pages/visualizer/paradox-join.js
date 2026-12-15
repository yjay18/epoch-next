/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Paradox — one continuous six-act journey (Act I: Impossible Architecture, Act II: Cosmic Light & Glass,
 * Act III: Living Sketchbook, Act IV: Impossible Clockwork, Act V: Fractal Cathedral, Act VI: Shadow play) with six
 * signature in-world handovers:
 *   1 -> 2  Dive into an architectural lantern whose refractive glass aperture opens into the cosmic light world.
 *   2 -> 3  Luminous cosmic strands cool and condense into wet India ink as darkness bleaches into cotton paper.
 *   3 -> 4  A compass-drawn technical gear study ignites along its ink lines into solid brushed brass clockwork.
 *   4 -> 5  The watch wheel becomes a rose window as the lens pulls into the nave.
 *   5 -> 6  The inked nave is a shadow cast by pointed paper hoops.
 *   6 -> 1  The last shadow develops into the Penrose tower around the eclipse.
 *
 * Outside an inter-act handover, only the active act renders directly to screen with zero extra overhead.
 * During a handover, both acts render into adaptive-budget offscreen targets with clean GL state resets between
 * them and combine through a dedicated physical handover shader. Exposes backward-compatible `pose()` and
 * `trace()` hooks for hidden shots, 4K timing, and video recording harnesses.
 */
(function () {
  'use strict';
  const { clamp, lerp, createRng } = EpochViz.util;
  const PI = Math.PI;

  const HEAD = '#version 300 es\nprecision highp float;\nin vec2 v_uv;\nout vec4 o;\n';

  // Handover 1 -> 2: Dive into a glowing architectural lantern opening into the cosmic light world.
  const HO_1TO2_FS = HEAD + `
uniform sampler2D uA, uB;
uniform vec2 uRes;
uniform float uP, uTime, uKick;
uniform vec3 uPal0, uPal1, uPal2;
const float PI = 3.14159265;

void main() {
  if (uP <= 0.0005) { o = texture(uA, v_uv); return; }
  if (uP >= 0.9995) { o = texture(uB, v_uv); return; }
  float asp = uRes.x / max(uRes.y, 1.0);
  vec2 d = v_uv - 0.5;
  vec2 q = d * vec2(asp, 1.0);
  float r = length(q);
  float ang = atan(q.y, q.x);
  vec2 dir = q / max(r, 1e-4);

  // Opening glass lantern aperture: starts as a faceted lantern core, accelerates open as the camera dives through.
  float openP = smoothstep(0.06, 0.95, uP);
  float maxR = length(vec2(asp * 0.5, 0.5)) * 1.24;
  float fluteAmt = smoothstep(0.0, 0.16, uP) * (1.0 - smoothstep(0.45, 0.85, uP));
  float flute = 1.0 + 0.028 * cos(ang * 6.0 + uTime * 0.4) * fluteAmt;
  float rad = maxR * pow(openP, 1.62) * flute;

  // Outside the portal: Act I architecture rushes past radially with warm lantern glow on surrounding walls.
  float tunnelPush = 0.24 * pow(openP, 1.35) * smoothstep(rad * 0.8, rad + 0.42, r);
  vec2 uvA = clamp(0.5 + d * (1.0 - tunnelPush), vec2(0.001), vec2(0.999));
  vec3 colA = texture(uA, uvA).rgb;

  // Inside the portal: Act II cosmic world viewed through a refractive crystal lantern lens.
  float normR = clamp(r / max(rad, 0.001), 0.0, 1.0);
  float lensAmt = smoothstep(0.0, 0.14, uP) * (1.0 - smoothstep(0.58, 0.96, uP));
  float globeZoom = mix(1.0, 2.35, (1.0 - smoothstep(0.16, 0.70, uP)) * smoothstep(0.0, 0.12, uP));
  float barrel = mix(1.0, 0.72 + 0.28 * normR * normR, lensAmt * 0.75);
  vec2 uvB = clamp(0.5 + d * globeZoom * barrel, vec2(0.001), vec2(0.999));

  float rimW = mix(0.026, 0.072, openP);
  float rimEnv = sin(PI * uP);
  float rimBand = exp(-pow((r - rad) / rimW, 2.0)) * rimEnv;
  vec2 caOff = (dir / vec2(asp, 1.0)) * (rimBand * 0.015 * (1.0 - 0.35 * uP));
  vec3 colB = vec3(
    texture(uB, clamp(uvB + caOff, vec2(0.001), vec2(0.999))).r,
    texture(uB, uvB).g,
    texture(uB, clamp(uvB - caOff, vec2(0.001), vec2(0.999))).b
  );
  float coreJewel = smoothstep(0.0, 0.14, uP) * (1.0 - smoothstep(0.24, 0.56, uP)) * (1.0 - normR * normR * 0.6);
  colB += mix(uPal0, uPal2, 0.65) * coreJewel * 0.36;

  float soft = mix(0.018, 0.095, openP);
  float inPortal = (1.0 - smoothstep(rad - soft, rad + soft, r)) * smoothstep(0.0, 0.09, uP);
  inPortal = mix(inPortal, 1.0, smoothstep(0.88, 0.99, uP));

  vec3 warmGold = mix(uPal0, uPal2, 0.56);
  vec3 prismRim = mix(uPal1, uPal2, 0.62);
  float spill = exp(-max(0.0, r - rad) * 4.4) * rimEnv * (0.28 + 0.10 * uKick);
  colA += warmGold * spill * (1.0 - inPortal);

  vec3 col = mix(colA, colB, inPortal);
  float specAng = 0.55 + 0.45 * clamp(dot(dir, normalize(vec2(-0.55, 0.65))), 0.0, 1.0);
  col += mix(warmGold, prismRim, 0.45) * rimBand * specAng * (0.48 + 0.18 * uKick) * (1.0 - smoothstep(0.85, 0.99, uP));
  o = vec4(clamp(col, 0.0, 1.0), 1.0);
}`;

  // Handover 2 -> 3: Glowing cosmic strands cool into wet India ink as dark space turns organically into cotton paper.
  const HO_2TO3_FS = HEAD + `
uniform sampler2D uA, uB;
uniform vec2 uRes;
uniform float uP, uTime, uKick;
uniform vec3 uPaper, uInk, uWashA, uWashB;
const float PI = 3.14159265;

float h21(vec2 p) {
  p = fract(p * vec2(234.34, 435.345));
  p += dot(p, p + 34.23);
  return fract(p.x * p.y);
}
float vnoise(vec2 p) {
  vec2 i = floor(p), f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(
    mix(h21(i), h21(i + vec2(1.0, 0.0)), u.x),
    mix(h21(i + vec2(0.0, 1.0)), h21(i + vec2(1.0, 1.0)), u.x),
    u.y
  );
}
float fbm3(vec2 p) {
  float v = 0.0, a = 0.52;
  mat2 m = mat2(0.8, 0.6, -0.6, 0.8);
  for (int i = 0; i < 3; i++) {
    v += a * vnoise(p);
    p = m * p * 2.03 + vec2(13.7, 29.1);
    a *= 0.48;
  }
  return v;
}

void main() {
  if (uP <= 0.0005) { o = texture(uA, v_uv); return; }
  if (uP >= 0.9995) { o = texture(uB, v_uv); return; }
  float asp = uRes.x / max(uRes.y, 1.0);
  vec2 p = (v_uv - 0.5) * vec2(asp * 2.0, 2.0);

  vec3 colA = texture(uA, v_uv).rgb;
  vec3 colB = texture(uB, v_uv).rgb;

  float nCoarse = fbm3(p * 1.42 + vec2(3.1, -1.7));
  float nMed = vnoise(p * 4.8 + vec2(nCoarse * 1.6, -nCoarse * 1.2));
  float tooth = vnoise(gl_FragCoord.xy * 0.46);
  float fibre = 0.5 * (vnoise(p * vec2(96.0, 12.0)) + vnoise(p * vec2(12.0, 96.0)));

  float pool1 = length(p - vec2(-0.18, 0.10)) * 0.42;
  float pool2 = length(p - vec2(0.38, -0.20)) * 0.46;
  float radial = clamp(min(pool1, pool2), 0.0, 1.0);

  float peakA = max(colA.r, max(colA.g, colA.b));
  float strand = smoothstep(0.14, 0.68, peakA);
  float core = smoothstep(0.36, 0.92, peakA);
  float front = nCoarse * 0.36 + nMed * 0.16 + radial * 0.34 + strand * 0.14;

  float sweep = uP * 1.32 - 0.16;
  float soak = smoothstep(front - 0.25, front + 0.25, sweep);
  float wetRim = 4.0 * soak * (1.0 - soak);

  vec3 paperTex = uPaper * (0.955 + 0.045 * nCoarse + 0.025 * (tooth - 0.5) + 0.015 * (fibre - 0.5));
  vec3 hueA = colA / max(peakA, 0.06);

  vec3 pigColor = mix(uWashA * 0.62 + uWashB * 0.22, hueA * 0.65, 0.45);
  vec3 cooledStrand = mix(paperTex, mix(pigColor, uInk, smoothstep(0.18, 0.78, core)), strand * (0.86 + 0.14 * tooth));
  vec3 dampPaper = mix(paperTex, paperTex * mix(vec3(1.0), pigColor * 0.82 + vec3(0.12), 0.55), wetRim * (0.45 + 0.28 * tooth));

  float coolToInk = smoothstep(0.10, 0.58, soak);
  vec3 midState = mix(colA, mix(dampPaper, cooledStrand, strand), coolToInk);
  midState += mix(uWashA, uInk, 0.45) * wetRim * strand * 0.18;

  float drawnB = clamp(length(uPaper - colB) * 2.7, 0.0, 1.0);
  float revealB = smoothstep(0.42, 0.96, soak) * smoothstep(0.18, 0.92, uP);
  float strokeTakeover = clamp(revealB + drawnB * smoothstep(0.24, 0.70, soak) * 0.82, 0.0, 1.0);
  vec3 col = mix(midState, colB, strokeTakeover);
  col = mix(col, colB, smoothstep(0.88, 0.995, uP));
  o = vec4(clamp(col, 0.0, 1.0), 1.0);
}`;

  // Cylindrical page roll. The untouched sheet keeps its registration. Only
  // the curling strip is reprojected, with the paper's reverse facing the lens.
  const HO_3TO4_FS = HEAD + `
uniform sampler2D uA, uB;
uniform vec2 uRes;
uniform float uP;
uniform vec3 uPaper;

void main() {
  vec3 metal = texture(uB, v_uv).rgb;
  if (uP > 0.94) { o = vec4(metal, 1.0); return; }
  if (uP < 0.025) { o = texture(uA, v_uv); return; }
  vec2 q = v_uv - 0.5;
  vec2 n = normalize(vec2(1.0, -0.31));
  float p = smoothstep(0.025, 0.94, uP);
  float ordinate = dot(q, vec2(-n.y, n.x));
  float hinge = mix(0.66, -0.78, p) + sin(ordinate * 4.5 + 0.7) * (0.049 * sin(3.141593 * p));
  float d = dot(q, n) - hinge;
  float radius = 0.112 + 0.055 * sin(3.141593 * p);
  float aa = 1.5 / max(1.0, uRes.y);
  vec3 paper = texture(uA, v_uv).rgb;
  float nearShade = exp(-abs(d) * 24.0);
  if (d < 0.0) {
    o = vec4(paper * (1.0 - nearShade * 0.15), 1.0);
    return;
  }
  float h = clamp(d / radius, 0.0, 1.0);
  float theta = asin(h);
  vec2 rolled = clamp(v_uv + n * (theta * radius - d), 0.0, 1.0);
  vec3 fibers = texture(uA, rolled).rgb;
  vec3 inkless = max(fibers, uPaper * 0.83);
  float backside = smoothstep(0.10, 0.66, h);
  vec3 back = mix(uPaper * vec3(0.82, 0.76, 0.67), inkless * vec3(0.98, 0.93, 0.83), 0.66);
  float bendLight = 0.84 + 0.29 * sin(theta * 1.9) - 0.10 * h * h;
  vec3 page = mix(fibers * 0.85, back * bendLight, backside);
  float lip = exp(-abs(d - radius + 0.002) * 460.0);
  page += vec3(0.22, 0.18, 0.109) * lip;
  float shadow = exp(-max(d - radius, 0.0) * 16.0) * 0.60;
  vec3 col = mix(page, metal * (1.0 - shadow), smoothstep(radius - aa, radius + aa, d));
  o = vec4(clamp(col, 0.0, 1.0), 1.0);
}`;

  // Act IV's face-on wheel and Act V's pane share the center and rim.
  // Light separates the panes along the radial leads before the lens withdraws.
  const HO_4TO5_FS = HEAD + `
uniform sampler2D uA, uB;
uniform vec2 uRes;
uniform float uP, uWheelPhase;
void main() {
  vec3 metal=texture(uA,v_uv).rgb;
  if(uP<=.13) { o=vec4(metal,1.); return; }
  vec3 cathedral=texture(uB,v_uv).rgb;
  if(uP>=.52) { o=vec4(cathedral,1.); return; }
  vec2 q=(v_uv-.5)*vec2(uRes.x/uRes.y,1.)/.454;
  float r=length(q);
  float a=atan(q.y,q.x)-uWheelPhase-.18;
  float spoke=abs(sin(a*2.));
  float unfold=smoothstep(.13,.41,uP);
  float surround=smoothstep(.30,.52,uP);
  // The pane grows one foiled opening at a time inside the escapement.
  float angle=abs(fract((a-.392699)/.785398+.5)-.5)*.785398;
  vec2 leaf=r*vec2(cos(angle),sin(angle));
  float cell=length((leaf-vec2(.58,0.))*vec2(.89,1.54));
  float scallop=mix(.005,.253,unfold)-cell;
  float branches=smoothstep(-.012,.013,scallop)*smoothstep(.18,.30,uP);
  float hub=1.-smoothstep(-.014,.016,r-.338*smoothstep(.15,.32,uP));
  float glaze=smoothstep(-.02,.024,1.13*smoothstep(.31,.43,uP)-r-.07*spoke);
  float interior=max(max(branches,hub),glaze)*(1.-smoothstep(.82,.94,r));
  float leadPhase=smoothstep(.17,.39,uP);
  float leads=(1.-smoothstep(.018,.144,spoke))*smoothstep(.16,.26,r)
    *(1.-smoothstep(.85,.94,r))*leadPhase;
  float outer=r-mix(.85,2.52,surround);
  float masonry=(1.-smoothstep(-.023,.033,outer))*smoothstep(0.,.16,surround);
  float lap=exp(-abs(scallop)*63.)*sin(3.141593*unfold)*smoothstep(.2,.3,uP);
  float lining=exp(-abs(outer)*44.)*sin(3.141593*surround);
  vec3 color=mix(metal,cathedral,max(max(interior,leads),masonry));
  color+=vec3(.112,.051,.011)*(lap+.41*lining);
  o=vec4(clamp(color,0.,1.),1.);
}`;

  const PAPER_HANDOFF = HEAD + `
uniform sampler2D uA, uB;
uniform vec2 uRes, uTexel;
uniform float uP;
uniform vec3 uPaper, uInk, uSun;
float hash(vec2 p) {
  vec3 q=fract(vec3(p.xyx)*.1031);
  q+=dot(q,q.yzx+33.33);
  return fract((q.x+q.y)*q.z);
}
float wet(vec2 p) {
  vec2 i=floor(p), f=fract(p); f=f*f*(3.-2.*f);
  return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);
}
float lum(vec3 c) { return dot(c,vec3(.23,.66,.11)); }
float pen(vec2 q,vec2 direction,float weight) {
  float line=dot(q,direction), row=floor(line);
  float seed=hash(vec2(row,direction.y));
  float x=dot(q,normalize(vec2(direction.y,-direction.x)))*(12.+seed*8.)+seed*3.1;
  float t=fract(x), press=hash(vec2(row,floor(x)));
  float lift=smoothstep(.005,.15,t)*(1.-smoothstep(.76+.17*press,1.,t));
  float wobble=(seed-.5)*.24+sin(t*4.4+seed*6.28)*.10;
  float width=(.115+.129*weight)*(.65+.4*press)*lift;
  float aa=clamp(fwidth(line)*.55,.026,.29);
  return (1.-smoothstep(width-aa,width+aa,abs(fract(line)-.5-wobble)))*lift;
}
float hatch(vec2 q,float strength) {
  return max(pen(q,vec2(143.,149.),strength),
    pen(q,vec2(-148.,116.),strength)*smoothstep(.17,.61,strength));
}
vec3 cotton(vec2 q) {
  float grain=wet(q*vec2(231.,517.));
  return uPaper*(.99+.035*(grain-.5)+.038*(wet(q*18.)-.5));
}`;
  const HO_5TO6_FS = PAPER_HANDOFF + EpochViz._paradoxActs.act6.navePrintFS + `
void main() {
  if(uP>.49) { o=vec4(texture(uB,v_uv).rgb,1); return; }
  vec2 q=(v_uv-.5)*vec2(uRes.x/uRes.y,1.);
  vec3 paper=cotton(q);
  vec3 stone=texture(uA,v_uv).rgb;
  float tooth=wet(q*147.);
  float edge=max(abs(q.x),abs(q.y)*1.13);
  float cap=mix(1.01,-.14,smoothstep(.007,.29,uP));
  float front=edge-cap+.042*(wet(q*8.)-.27)+.013*(tooth-.5);
  float ink=smoothstep(-.050,.044,front);
  vec3 print=drawNave(uA,v_uv,q,uTexel,paper,smoothstep(.39,.66,uP));
  vec3 page=mix(stone,print,ink);
  float pigment=exp(-abs(front)*24.)*smoothstep(.04,.14,uP)*(1.-smoothstep(.22,.31,uP));
  page=mix(page,vec3(.86,.43,.27),pigment*(.12+.17*tooth));
  float registration=smoothstep(.37,.49,uP);
  vec3 wall=texture(uB,v_uv).rgb;
  o=vec4(mix(page,wall,registration),1.);
}`;
  const HO_6TO1_FS = PAPER_HANDOFF + `
void main() {
  if(uP<.045) { o=vec4(texture(uA,v_uv).rgb,1); return; }
  vec4 tower=texture(uB,v_uv);
  if(uP>.975) { o=vec4(tower.rgb,1); return; }
  vec2 as=vec2(uRes.x/uRes.y,1.);
  vec2 q=(v_uv-.5)*as, sun=(uSun.xy-.5)*as;
  float n=.075*wet(q*8.)+.036*wet(q*27.);
  vec3 paper=cotton(q);
  vec3 night=uP<.265?texture(uA,v_uv).rgb:paper;
  float page=smoothstep(-.013,.018,(uP-.038)*14.6-length(q*vec2(.79,.91))+n*.55);
  float floorLine=1.-smoothstep(.0008,.0023,abs(q.y+.425+q.x*.043));
  paper=mix(paper,uInk,.37*floorLine);
  float matte=smoothstep(.10,.82,tower.a);
  float a=texture(uB,v_uv+vec2(uTexel.x,0)).a, b=texture(uB,v_uv-vec2(uTexel.x,0)).a;
  float c=texture(uB,v_uv+vec2(0,uTexel.y)).a, d=texture(uB,v_uv-vec2(0,uTexel.y)).a;
  float outline=abs(a-b)+abs(c-d);
  vec3 neighbour=texture(uB,v_uv+uTexel).rgb;
  float tone=1.-smoothstep(.28,.92,lum(tower.rgb));
  float facet=abs(lum(tower.rgb)-lum(neighbour));
  float crosshatch=hatch(q+.0035*tone,tone);
  vec3 shade=mix(paper,vec3(.076,.047,.034),clamp(.013+.36*tone+.84*crosshatch+1.74*facet,0.,.99));
  float grain=wet(q*178.);
  vec2 warp=vec2(wet(q*21.)-.5,wet(q*25.+12.)-.5);
  vec2 bleedStep=vec2(.017/as.x,.017)*(.46+.95*wet(q*33.));
  float rim=max(max(texture(uB,v_uv+bleedStep*vec2(1.,0.)+warp*.010).a,
    texture(uB,v_uv-bleedStep*vec2(1.,0.)+warp*.010).a),
    max(texture(uB,v_uv+bleedStep*vec2(0.,1.)+warp*.010).a,
    texture(uB,v_uv-bleedStep*vec2(0.,1.)+warp*.010).a));
  float bleed=smoothstep(.015,.94,rim)*(1.-matte)*(.36+.35*grain);
  paper=mix(paper,mix(vec3(.92,.44,.28),vec3(.68,.16,.069),grain*.70),bleed);
  vec3 sketch=mix(paper,shade,matte);
  sketch=mix(sketch,uInk,clamp(outline*.83,0.,.82));
  float r=length(q-sun);
  float phase=smoothstep(.19,.95,uP);
  float radius=mix(-.14,1.66,pow(phase,1.42))-.11*sin(3.141593*phase);
  float pigment=r-radius+n+.053*sin(q.y*13.+q.x*12.);
  float paint=smoothstep(.024,-.027,pigment);
  float wetLip=exp(-abs(pigment)*67.)*smoothstep(.22,.41,uP)*(1.-smoothstep(.82,.96,uP));
  float bulb=exp(-pow(r/max(.04,uSun.z*.86),2.)*1.48)*(1.-paint);
  vec2 beam=q-sun;
  float pool=exp(-dot(beam*vec2(.78,1.13),beam*vec2(.78,1.13))*3.9);
  sketch=mix(sketch,vec3(1.,.838,.550),(.17*pool+bulb*.79)*(1.-paint));
  vec2 facing=normalize(vec2(.86,-.42));
  float axial=dot(beam,facing);
  float spread=max(.045,.054+axial*.54);
  float cone=(1.-smoothstep(.55,1.02,abs(dot(beam,vec2(-facing.y,facing.x)))/spread))*
    smoothstep(.015,.12,axial)*(1.-smoothstep(.57,1.14,axial));
  sketch=mix(sketch,vec3(.996,.778,.446),cone*.28*(1.-matte)*(1.-paint));
  vec2 aim=normalize(vec2(.86,-.42)), lens=vec2(dot(q-sun,aim),dot(q-sun,vec2(-aim.y,aim.x)));
  float hood=max(max(-lens.x-.151,lens.x+.005),abs(lens.y)-.059-lens.x*.28);
  float ferrule=max(abs(lens.x+.169)-.025,abs(lens.y)-.019);
  float arm=max(max(-lens.x-.82,lens.x+.184),abs(lens.y+.12*(lens.x+.186))-.009);
  float metal=1.-smoothstep(-.004,.003,min(hood,min(ferrule,arm)));
  vec3 brass=mix(uInk,vec3(.64,.43,.208),smoothstep(.001,-.003,min(ferrule,arm)));
  float gleam=exp(-abs(lens.y+.028+lens.x*.11)*76.);
  sketch=mix(sketch,brass+vec3(.21,.17,.12)*gleam,metal*(1.-smoothstep(.27,.56,uP)));
  vec3 col=mix(sketch,tower.rgb,paint);
  col-=vec3(.02,.036,.05)*wetLip;
  o=vec4(mix(night,col,page),1);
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

  function resetGL(gl) {
    if (typeof EpochVizGL !== 'undefined' && EpochVizGL.resetState) EpochVizGL.resetState();
    gl.disable(gl.POLYGON_OFFSET_FILL);
    gl.depthFunc(gl.LEQUAL);
  }

  const ORDER = ['act1', 'act2', 'act3', 'act4', 'act5', 'act6'];
  const HO_KINDS = ORDER.map((id, i) => id.slice(3) + 'to' + ORDER[(i + 1) % ORDER.length].slice(3));
  const HO_BUDGET = { full: 1.60e6, home: 0.90e6, mini: 0.35e6, tile: 0.18e6 };

  EpochViz.register({
    id: 'paradox',
    name: 'Paradox',
    description: 'One continuous six-act journey through impossible architecture, cosmic light and glass, living sketchbook, impossible clockwork, fractal cathedral, and shadow play.',
    kind: 'gl',
    accent: '255,179,107',
    settings: [
      { key: 'pace', label: 'Pace', type: 'range', min: 0.5, max: 2, step: 0.1, default: 1 },
      { key: 'shadows', label: 'Shadows', type: 'toggle', default: true },
    ],
    create(ctx) {
      const G = ctx.gl, gl = G.gl;
      const actsNs = EpochViz._paradoxActs || {};
      if (ORDER.some((id) => !actsNs[id])) throw new Error('All Paradox acts must load before the journey.');

      // Deterministic per-act context proxies sharing live getters (mode, quality, palette, settings, etc.).
      const rootSeed = Math.floor(ctx.rand() * 4294967295);
      function makeSubCtx(tag) {
        const subRand = createRng('paradox-join:' + tag + ':' + rootSeed);
        return {
          canvas: ctx.canvas,
          c: ctx.c,
          ctx2d: ctx.ctx2d,
          gl: ctx.gl,
          get mode() { return ctx.mode; },
          get quality() { return ctx.quality; },
          get palette() { return ctx.palette; },
          get intensity() { return ctx.intensity; },
          get frameMs() { return ctx.frameMs; },
          get sprites() { return ctx.sprites; },
          get lyrics() { return ctx.lyrics; },
          get settings() { return ctx.settings; },
          rand: subRand,
          createCanvas: ctx.createCanvas,
        };
      }

      const acts = ORDER.map((id) => actsNs[id].create(makeSubCtx(id)));

      // Handover shaders (tiny fullscreen programs compiled once).
      const hoProgs = {
        '1to2': makeProgram(G, HO_1TO2_FS),
        '2to3': makeProgram(G, HO_2TO3_FS),
        '3to4': makeProgram(G, HO_3TO4_FS),
        '4to5': makeProgram(G, HO_4TO5_FS),
        '5to6': makeProgram(G, HO_5TO6_FS),
        '6to1': makeProgram(G, HO_6TO1_FS),
      };

      const copyHandoff = makeProgram(G, HEAD + `
uniform sampler2D uImage;
void main() { o = texture(uImage, v_uv); }`);

      // Adaptive-budget offscreen handover targets (allocated lazily on first handover).
      let hoA = null, hoB = null, hoComposite = null;
      let W = 2, H = 2, hoW = 2, hoH = 2, lastQ = '';
      function computeHoSize(kind) {
        const q = ctx.quality;
        const cap = HO_BUDGET[q] || HO_BUDGET.full;
        const cathedralCap = W * H > 3.2e6 ? (kind === '5to6' ? 0.28e6 : 0.51e6) : 0.68e6;
        const budget = kind === '4to5' || kind === '5to6' || kind === '6to1' ? Math.min(cap, cathedralCap) : cap;
        const sc = Math.min(1, Math.sqrt(budget / Math.max(1, W * H)));
        hoW = Math.max(2, Math.round(W * sc));
        hoH = Math.max(2, Math.round(H * sc));
        lastQ = q;
      }
      function ensureHoTargets(kind = ho?.kind) {
        computeHoSize(kind);
        if (!hoA) {
          hoA = G.createTarget(hoW, hoH, { type: 'byte' });
          hoB = G.createTarget(hoW, hoH, { type: 'byte' });
        } else {
          hoA.resize(hoW, hoH);
          hoB.resize(hoW, hoH);
        }
      }

      // Palette colour helpers matching Act III's archival paper & India ink across palettes.
      const pal = {
        id: '',
        p0: [1, 0.42, 0.1], p1: [1, 0.7, 0.42], p2: [0.95, 0.94, 0.91],
        paper: [0.91, 0.88, 0.82], ink: [0.09, 0.08, 0.07],
        washA: [0.88, 0.42, 0.24], washB: [0.35, 0.48, 0.68],
      };
      function syncPalette() {
        const p = ctx.palette;
        if (p.id === pal.id) return;
        pal.id = p.id;
        const c0 = p.rgb[0].map((v) => v / 255);
        const c1 = p.rgb[1].map((v) => v / 255);
        const c2 = p.rgb[2].map((v) => v / 255);
        const bg = p.bgRgb.map((v) => v / 255);
        const warmPaper = p.id === 'ice' ? [0.89, 0.91, 0.93] : p.id === 'mono' ? [0.89, 0.88, 0.86] : [0.92, 0.89, 0.83];
        for (let i = 0; i < 3; i++) {
          pal.p0[i] = c0[i]; pal.p1[i] = c1[i]; pal.p2[i] = c2[i];
          pal.paper[i] = clamp(lerp(warmPaper[i], c2[i], 0.22), 0.78, 0.93);
          pal.ink[i] = clamp(bg[i] * 0.45 + 0.045, 0.04, 0.14);
          pal.washA[i] = clamp(c0[i] * 0.92 + 0.05, 0.05, 0.98);
          pal.washB[i] = clamp(c1[i] * 0.88 + 0.06, 0.05, 0.96);
        }
      }

      const reviewClock = new URLSearchParams(location.hash.slice(1));
      const fixedReview = new URLSearchParams(location.search).get('shots') === '1' && reviewClock.has('t');
      const override = Number(reviewClock.get('acts'));
      const reviewBeats = fixedReview && Number.isFinite(override) && override > 0 ? Math.max(4, override) : 0;

      // ---- Journey state
      let curAct = 0;
      let actBeats = 0;        // beats elapsed in the current act
      let ho = null;           // active handover: { from, to, kind, beats, dur, p, startT, posed }
      let posed = false;       // true when locked by pose()
      let lastBarPhase = 0;
      let totalBeats = 0;
      let kickE = 0;
      const handoffLog = [];

      function startHandoff(fromIdx, tNow, home) {
        const toIdx = (fromIdx + 1) % acts.length;
        const kind = HO_KINDS[fromIdx];
        const dur = home ? 16 : 12; // 6 s @ 120 BPM (8 s in calm home mode)
        if (acts[toIdx].prepareHandoff) acts[toIdx].prepareHandoff(kind, 'in');
        if (acts[fromIdx].prepareHandoff) acts[fromIdx].prepareHandoff(kind, 'out');
        ho = { from: fromIdx, to: toIdx, kind, beats: 0, dur, p: 0, startT: tNow, posed: false };
        handoffLog.push({ t: +tNow.toFixed(2), end: -1, kind: 'handoff-' + kind, a: 'act' + (fromIdx + 1), b: 'act' + (toIdx + 1), held: false, beats: dur });
      }

      function renderHandoffPass(kind, p, t, wheelPhase, arrival) {
        const prog = hoProgs[kind];
        const u = prog.u;
        // Resolve the moving tracery and light edges at the source scale before the UHD copy.
        const buffered = W * H > 3.2e6 && (
          (kind === '4to5' && p > .13 && p < .52) ||
          (kind === '5to6' && p <= .49) ||
          (kind === '6to1' && p > .045 && p < .975)
        );
        if (buffered) {
          if (!hoComposite) hoComposite = G.createTarget(hoW, hoH, { type: 'byte' });
          else hoComposite.resize(hoW, hoH);
          hoComposite.bind();
        } else {
          gl.bindFramebuffer(gl.FRAMEBUFFER, null);
          gl.viewport(0, 0, W, H);
        }
        gl.useProgram(prog.p);
        gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, hoA.texture); gl.uniform1i(u.uA, 0);
        gl.activeTexture(gl.TEXTURE1); gl.bindTexture(gl.TEXTURE_2D, hoB.texture); gl.uniform1i(u.uB, 1);
        gl.uniform2f(u.uRes, W, H);
        if (u.uTexel) gl.uniform2f(u.uTexel, 1 / hoW, 1 / hoH);
        gl.uniform1f(u.uP, clamp(p));
        gl.uniform1f(u.uTime, t % 1000);
        gl.uniform1f(u.uKick, kickE);
        if (u.uWheelPhase) gl.uniform1f(u.uWheelPhase, wheelPhase ?? 0);
        if (u.uPal0) gl.uniform3fv(u.uPal0, pal.p0);
        if (u.uPal1) gl.uniform3fv(u.uPal1, pal.p1);
        if (u.uPal2) gl.uniform3fv(u.uPal2, pal.p2);
        if (u.uSun) gl.uniform3fv(u.uSun, arrival || [.155, .70, .065]);
        if (u.uPaper) gl.uniform3fv(u.uPaper, pal.paper);
        if (u.uInk) gl.uniform3fv(u.uInk, pal.ink);
        if (u.uWashA) gl.uniform3fv(u.uWashA, pal.washA);
        if (u.uWashB) gl.uniform3fv(u.uWashB, pal.washB);
        G.drawFullscreen();
        if (buffered) {
          gl.bindFramebuffer(gl.FRAMEBUFFER, null);
          gl.viewport(0, 0, W, H);
          gl.useProgram(copyHandoff.p);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, hoComposite.texture);
          gl.uniform1i(copyHandoff.u.uImage, 0);
          G.drawFullscreen();
        }
      }

      return {
        resize(w, h, dpr) {
          W = w; H = h;
          for (const a of acts) a.resize(w, h, dpr);
          if (hoA) ensureHoTargets();
        },

        // Backward-compatible pose hook:
        //  - Act I poses `{ a: 'stairs', ... }` (no `act`, no `handoff`) -> Act I directly
        //  - Explicit act poses `{ act: 1 | 2 | 3 | 4 | 5 | 6, ... }` -> that act directly
        //  - Handover poses `{ handoff: '1to2' | '2to3' | '3to4' | '4to5' | '5to6' | '6to1', p: 0..1, outPose?, inPose? }`
        //  - `null` -> release pose lock
        pose(spec) {
          if (!spec) {
            posed = false;
            ho = null;
            for (const a of acts) if (a.pose) a.pose(null);
            return;
          }
          if (spec.handoff) {
            const idx = HO_KINDS.indexOf(spec.handoff);
            const fromIdx = idx >= 0 ? idx : 0;
            const toIdx = (fromIdx + 1) % acts.length;
            const kind = HO_KINDS[fromIdx];
            posed = true;
            curAct = fromIdx;
            // Seek through the same entry points as a live join, including when
            // the capture page reuses an Act VI instance from a previous pose.
            if (kind === '5to6' || kind === '6to1') {
              acts[fromIdx].prepareHandoff?.(kind, 'out');
              acts[toIdx].prepareHandoff?.(kind, 'in');
            }
            if (spec.outPose && acts[fromIdx].pose) acts[fromIdx].pose(spec.outPose);
            else if (fromIdx === 0) acts[0].pose({ a: 'cathedral', at: 10 });
            else if (fromIdx === 1) acts[1].pose({ a: 'knot', k: 0, f: 0.45 });
            else if (fromIdx === 2) acts[2].pose({ a: 'gears', at: 12, lift: 0.0 });
            else if (fromIdx === 3) acts[3].pose({ a: 'return', at: 1.5 });
            else if (fromIdx === 4) acts[4].pose({ a: 'night', p: 1 });
            else if (fromIdx === 5) acts[5].pose({ a: 'night', p: 1 });

            if (spec.inPose && acts[toIdx].pose) acts[toIdx].pose(spec.inPose);
            else if (toIdx === 0) acts[0].pose({ a: 'stairs', at: 14, shadow: true });
            else if (toIdx === 1) acts[1].pose({ a: 'knot', k: 0, f: 0.35 });
            else if (toIdx === 2) acts[2].pose({ a: 'stairs', at: 0, lift: 0.10 });
            else if (toIdx === 3) acts[3].pose({ a: 'orrery', at: 1.0 });
            else if (toIdx === 4) acts[4].pose({ a: 'dawn', p: 0 });
            else if (toIdx === 5) acts[5].pose({ a: 'lamp', p: 0 });

            ho = { from: fromIdx, to: toIdx, kind, beats: 0, dur: 12, p: spec.p == null ? 0.5 : clamp(spec.p), startT: 0, posed: true };
            return;
          }
          const actNum = spec.act != null ? clamp(Math.round(spec.act), 1, acts.length) : 1;
          posed = true;
          ho = null;
          curAct = actNum - 1;
          if (acts[curAct].pose) acts[curAct].pose(spec);
        },

        // Toolbar "Act" menu: leave any handover and start act n from its entry.
        jump(n) {
          const i = clamp(Math.round(n), 1, acts.length) - 1;
          posed = false; ho = null; curAct = i; actBeats = 0;
          acts[i].pose?.(null);
          if (i > 0 && acts[i].prepareHandoff) acts[i].prepareHandoff(HO_KINDS[i - 1], 'in');
        },

        // Combined morph & handover trace for recording & continuity metrics.
        trace() {
          const all = handoffLog.slice();
          for (let i = 0; i < acts.length; i++) {
            const tr = acts[i].trace ? acts[i].trace() : [];
            for (const item of tr) all.push(item);
          }
          all.sort((a, b) => a.t - b.t);
          return all;
        },

        get stats() {
          return {
            act: curAct + 1,
            handoff: ho ? ho.kind : null,
            hoP: ho ? +ho.p.toFixed(3) : 0,
            hoW, hoH, W, H,
            handoffs: handoffLog.slice(),
            ...(ORDER[curAct]==='act6'?{shadow:acts[curAct].stats}:{}),
          };
        },

        frame(audio, t, dt) {
          syncPalette();
          if (hoA && ctx.quality !== lastQ) ensureHoTargets();

          const home = ctx.mode === 'home';
          const pace = clamp((ctx.settings && ctx.settings.pace) || 1, 0.5, 2);
          const bpm = audio.bpm > 0 ? clamp(audio.bpm, 60, 190) : 100;
          const db = dt * (bpm / 60);
          totalBeats += db;
          const barEdge = audio.bpm > 0
            ? audio.barPhase < lastBarPhase - 0.5
            : Math.floor(totalBeats / 4) !== Math.floor((totalBeats - db) / 4);
          lastBarPhase = audio.barPhase;

          if (audio.kick && audio.kick.hit) kickE = Math.max(kickE, 0.6 + 0.4 * audio.kick.strength);
          kickE *= Math.exp(-dt * 7.5);

          const targetBeats = (fixedReview ? reviewBeats || (home ? 128 : 72) : home ? 480 : 360) / pace;

          // ---- inter-act journey scheduler (skipped when frozen by pose())
          let suppressMorph = false;
          let prepareExit = null;
          if (!posed) {
            if (ho) {
              ho.beats += db;
              ho.p = clamp(ho.beats / ho.dur);
              if (ho.p >= 1) {
                if (handoffLog.length) handoffLog[handoffLog.length - 1].end = +t.toFixed(2);
                curAct = ho.to;
                actBeats = 0;
                ho = null;
              }
            } else {
              actBeats += db;
              // The review clock advances through the short cut. Live shows explore an
              // entire song per act before the separate bar-aligned handover.
              const nextHoKind = HO_KINDS[curAct];
              if (actBeats >= targetBeats - 24) prepareExit = nextHoKind;
              if (actBeats >= targetBeats - 12) suppressMorph = true;
              const activeMorph = acts[curAct].isMorphing ? acts[curAct].isMorphing() : false;
              const exitReady = acts[curAct].isReadyForExit ? acts[curAct].isReadyForExit(nextHoKind) : true;
              if (actBeats >= targetBeats && !activeMorph && ((exitReady && (barEdge || actBeats >= targetBeats + 12)) || actBeats >= targetBeats + 20)) {
                startHandoff(curAct, t, home);
              }
            }
          }

          // ---- outside a handover: only the active act runs, straight to screen (zero overhead!)
          if (!ho) {
            acts[curAct].frame(audio, t, dt, { outFbo: null, outW: W, outH: H, suppressMorph, prepareExit, durationBeats: targetBeats, barEdge });
            return;
          }

          // ---- during a handover: render outgoing -> hoA, reset GL, incoming -> hoB, reset GL, composite -> screen
          ensureHoTargets();
          const p = clamp(ho.p);

          resetGL(gl);
          const passA = ho.kind === '4to5' ? p < .52 : ho.kind === '5to6' ? p < .70 : ho.kind !== '6to1' || p < .265;
          const passB = ho.kind === '4to5' ? p > .13 : ho.kind === '5to6' ? p >= .37 : ho.kind !== '6to1' || p >= .045;
          const outgoing = passA ? acts[ho.from].frame(audio, t, dt, {
            outFbo: hoA.fbo, outW: hoW, outH: hoH, suppressMorph: true,
            handoff: { kind: ho.kind, role: 'out', p },
          }) : undefined;

          resetGL(gl);
          const arrival = passB ? acts[ho.to].frame(audio, t, dt, {
            outFbo: hoB.fbo, outW: hoW, outH: hoH, suppressMorph: true,
            handoff: { kind: ho.kind, role: 'in', p, wheelPhase: ho.kind === '4to5' ? outgoing : undefined,
              source: ho.kind === '5to6' && passA ? hoA.texture : null },
          }) : undefined;

          resetGL(gl);
          renderHandoffPass(ho.kind, p, t, outgoing, arrival);
        },

        dispose() {
          for (const a of acts) if (a && a.dispose) a.dispose();
          if (hoA) { hoA.dispose(); hoA = null; }
          if (hoB) { hoB.dispose(); hoB = null; }
          if (hoComposite) { hoComposite.dispose(); hoComposite = null; }
        },
      };
    },
  });
})();
