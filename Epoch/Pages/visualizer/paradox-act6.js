/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/* Paradox VI — Shadow play. One paper sculpture, three incompatible projections. */
(function () {
  'use strict';

  const chapters = ['lamp', 'three', 'morph', 'city', 'colour', 'screen', 'stairs', 'night'];
  const boundaries = [0, 40, 64, 96, 160, 192, 232, 336, 360];
  const clamp = (x) => Math.max(0, Math.min(1, x));
  const mix = (a, b, t) => a + (b - a) * t;
  const smooth = (x) => { const t = clamp(x); return t * t * (3 - 2 * t); };
  const blend = (a, b, t) => a.map((n, i) => mix(n, b[i], t));
  const minus = (a, b) => a.map((n, i) => n - b[i]);
  const unit = (a) => { const d = Math.hypot(...a); return a.map((n) => n / d); };
  const cross = (a, b) => [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]];

  function cue(beat, duration) {
    const at = clamp(beat / duration) * 360;
    const index = boundaries.findIndex((end) => end > at) - 1;
    const i = index < 0 ? chapters.length - 1 : index;
    return { index: i, name: chapters[i], progress: (at - boundaries[i]) / (boundaries[i + 1] - boundaries[i]) };
  }

  const classicLamps = [[7.08,3.48,.61], [.61,3.48,7.08], [2.54,5.87,2.52]];
  const classicCenter = [2.52,2.94,2.51];

  function projectionBasis(center, lamps) {
    const axes = [0,2,1].map((i)=>minus(lamps[i],center));
    const distance = axes.map((axis)=>Math.hypot(...axis));
    const norms = axes.map(unit);
    return norms.map((axis,i)=>{
      const dual = cross(norms[(i+1)%3],norms[(i+2)%3]);
      const dot = axis.reduce((sum,n,j)=>sum+n*dual[j],0);
      return [...dual.map((n)=>n/dot), 1/distance[i]];
    });
  }

  // Neighbouring cues share the same eye, aim and lens at their join.
  const opening = [[11.4,4.25,6.75], [1.82,2.53,1.18], 1.35];
  const firstLight = [[10.15,3.96,5.25], [1.73,2.52,1.26], 1.40];
  const threeShadows = [[8.52,4.41,8.55], [1.87,2.68,1.93], .96];
  const folds = [[8.85,4.52,8.28], [.92,2.62,3.87], 1.34];
  const cityWide = [[8.68,4.58,8.10], [.84,2.64,4.22], 1.40];
  const gels = [[7.60,3.12,9.79], [2.05,2.49,1.96], 1.15];
  const behindScreen = [[-7.22,2.86,4.32], [0,2.55,4.03], 1.34];
  const stairReveal = [[7.99,4.17,8.26], [1.44,2.06,3.42], 1.36];
  const lastLight = [[8.72,3.98,9.33], [1.73,2.01,2.68], 1.32];
  const closing = [[9.70,3.25,9.94], [2.03,1.86,2.10], 1.23];
  function travel(a,b,t) {
    return [blend(a[0],b[0],t),blend(a[1],b[1],t),mix(a[2],b[2],t)];
  }
  // Interpolate bearing, elevation and distance. A straight chord between
  // neighbouring lamp positions would take the lens through the sculpture.
  function orbit(a,b,p,pivot,even=false) {
    const r=.15;
    const t=!even?smooth(p):p<r?p*p/(2*r*(1-r)):p>1-r?1-(1-p)*(1-p)/(2*r*(1-r)):(p-r/2)/(1-r);
    const polar=(eye)=>{
      const [x,y,z]=minus(eye,pivot), flat=Math.hypot(x,z);
      return [Math.atan2(x,z),Math.atan2(y,flat),Math.hypot(flat,y)];
    };
    const [bearing,pitch,radius]=blend(polar(a[0]),polar(b[0]),t);
    const flat=radius*Math.cos(pitch);
    const eye=[pivot[0]+flat*Math.sin(bearing),pivot[1]+radius*Math.sin(pitch),pivot[2]+flat*Math.cos(bearing)];
    return [eye,blend(a[1],b[1],t),mix(a[2],b[2],t)];
  }
  const lampViews=classicLamps.map((lamp,i)=>{
    const eye=blend(classicCenter,lamp,.87);
    // Just off the vertical axis keeps the top view's horizon defined.
    if(i===2) { eye[0]+=.09; eye[2]+=.17; }
    return [eye,classicCenter,i===2?.66:.88];
  });
  const lampMarks=[firstLight,...lampViews,threeShadows];
  const lampStops=[0,.21,.48,.68,1];
  const screenPivot=[0,1.88,4.0];
  // The cutouts are authored in wall coordinates. Each piece moves on its own
  // lamp rays after the lock, so the city holds still while the object moves.
  const cityLamp = [6.45, 4.25, 4.07];
  const bridgeLamp = [4.07, 4.22, 6.45];
  const stairLamp = [6.55, 4.6, 4.0];
  const panelSize = [8, 5.5];
  const fieldSize = [1024, 704];
  const cityLook = [[6.24,4.13,4.20], [0,2.67,4.17], 1.12];
  const cityEdge = [[6.30,4.21,4.65],cityLook[1],1.12];
  const bridgeView = [[8.38,4.52,8.39],[4.20,2.35,1.04],1.33];
  const stairLook = [[8.18, 3.53, 6.05], [.23, 2.36, 4.06], 1.48];
  const stairSide = [[7.71, 5.47, 8.68], [1.95, 2.66, 4.03], 1.39];
  const emitOn = [96, 288];

  function scoreClock() {
    const fired = [null, null];
    return {
      fired,
      advance(beat, duration, drop, downbeat) {
        const scale = duration / 360;
        let at = beat / scale;
        for (const [i, cueBeat] of emitOn.entries()) {
          const nominal = cueBeat * scale;
          const armed = beat >= nominal - 2 * scale - 1e-8;
          const musical = drop && beat <= nominal + .09;
          if (!fired[i] && armed && (musical || (beat >= nominal - 1e-8 && downbeat))) {
            fired[i] = { beat: +beat.toFixed(5), trigger: musical ? 'drop' : 'bar' };
          }
          if (at < cueBeat - 2) continue;
          if (!fired[i]) return Math.min(at, cueBeat - .005);
          const elapsed = (beat - fired[i].beat) / scale;
          const dissolve = smooth(elapsed / 16);
          at += (cueBeat + elapsed - at) * (1 - dissolve);
        }
        return at;
      },
    };
  }

  const rect = (x, y, cx, cy, w, h) => Math.max(Math.abs(x - cx) - w, Math.abs(y - cy) - h);
  const ogive = (x, y, width, spring, base) => Math.max(
    Math.hypot(Math.abs(x) + width * .73, Math.max(0, y - spring)) - width * 1.73, base - y);
  const repeat = (x, step) => x - Math.round(x / step) * step;

  function cityDistance(x, y, variant = 0) {
    const u = x - 4.06;
    const base = .55;
    const width = variant ? 3.27 : 3.02;
    const deck = variant ? 2.22 : 1.70;
    const bay = repeat(u + (variant ? 0 : .309), variant ? .72 : .618);
    const arcade = Math.max(
      rect(u, y, 0, (base + deck) / 2, width, (deck - base) / 2),
      -ogive(bay, y, variant ? .274 : .213, deck - .57, base - .06));
    const rail = Math.max(rect(u, y, 0, deck + .082, width + .085, .092),
      -rect(repeat(u, .182), y, 0, deck + .13, .058, .047));
    const upperX = repeat(u, .38);
    const upper = Math.max(rect(u, y, variant ? -.52 : .28, deck + .49, variant ? 1.47 : 1.69, .36),
      -ogive(upperX, y, .122, deck + .40, deck + .122));
    const d = Math.min(arcade, rail, upper);
    const tower = (cx, shoulder, h, w) => {
      const t = u - cx;
      const shaft = rect(t, y, 0, (shoulder + base) / 2, w, (shoulder - base) / 2);
      const plinth = rect(t, y, 0, shoulder - .16, w + .058, .044);
      const neck = rect(t, y, 0, shoulder + .11, w * .79, .19);
      const spire = Math.max(Math.abs(t) + (y - shoulder - .21) * (w * .84 / h) - w * .84, shoulder - .24 - y);
      const slot = ogive(repeat(t, w * .89), repeat(y - shoulder + .31, .40), w * .24, -.011, -.127);
      const window = Math.max(slot, Math.abs(t) - w + .063, 1.29 - y, y - shoulder + .19);
      return Math.max(Math.min(shaft, plinth, neck, spire), -window);
    };
    const left = tower(variant ? -2.07 : -1.98, 3.54, .82, .285);
    const right = tower(variant ? 2.07 : 1.95, variant ? 3.54 : 3.96, .72, .305);
    const lantern = variant ? 1 : tower(.02, 3.03, .57, .352);
    const portal = Math.max(rect(u, y, .02, 2.38, .68, 1.17),
      -ogive(u - .02, y, .47, 2.23, base - .02));
    const rib = Math.max(Math.abs(Math.abs(u) - 2.49) + (y - 1.52) * .19 - .175,
      base - y, y - 2.32);
    const run = variant ? u + 2.87 : 2.96 - u;
    const stairTop = .62 + .156 * Math.floor(Math.max(0, Math.min(10, run / .144)));
    const staircase = Math.max(-run, run - 1.48, base - y, y - stairTop);
    return Math.max(base - y, Math.min(d, left, right, lantern, variant ? 1 : portal, rib, staircase));
  }

  function polygonDistance(x, y, points) {
    let edge = -Infinity;
    const sign = Math.sign(points.reduce((area, a, i) => {
      const b = points[(i + 1) % points.length];
      return area + a[0]*b[1] - a[1]*b[0];
    }, 0));
    for (let i=0;i<points.length;i++) {
      const a=points[i], b=points[(i+1)%points.length];
      const dx=b[0]-a[0], dy=b[1]-a[1];
      edge=Math.max(edge,sign*((x-a[0])*dy-(y-a[1])*dx)/Math.hypot(dx,dy));
    }
    return edge;
  }

  function drawingField() {
    const [w, h] = fieldSize;
    const pixels = new Uint8Array(w * h * 4);
    for (let j = 0; j < h; j++) for (let i = 0; i < w; i++) {
      const x = (i + .5) / w * panelSize[0], y = (j + .5) / h * panelSize[1];
      const k=(j*w+i)*4;
      for (let v=0;v<2;v++) pixels[k+v]=Math.round(clamp(.5 + cityDistance(x,y,v)/.32)*255);
      pixels[k+2]=255;
    }
    const pixelX=w/panelSize[0], pixelY=h/panelSize[1];
    const faceOrder=[['rim',.84],['nose',.70],['tread',.18]];
    for (const [face, shade] of faceOrder) for (const step of stairPieces()) {
      const points=step[face];
      const minX=Math.floor((Math.min(...points.map(p=>p[0]))-.17)*pixelX);
      const maxX=Math.ceil((Math.max(...points.map(p=>p[0]))+.17)*pixelX);
      const minY=Math.floor((Math.min(...points.map(p=>p[1]))-.17)*pixelY);
      const maxY=Math.ceil((Math.max(...points.map(p=>p[1]))+.17)*pixelY);
      for (let y=minY;y<=maxY;y++) for (let x=minX;x<=maxX;x++) {
        const d=polygonDistance((x+.5)/pixelX,(y+.5)/pixelY,points);
        const i=(y*w+x)*4;
        pixels[i+2]=Math.min(pixels[i+2],Math.round(clamp(.5+d/.32)*255));
        const coverage=clamp(.65-d*46);
        if(coverage>.001) pixels[i+3]=Math.round(mix(pixels[i+3],(shade+.16*Math.exp(-Math.abs(d)*53))*255,coverage));
      }
    }
    return pixels;
  }

  function random(seed) {
    let n = seed >>> 0;
    return () => {
      n = (Math.imul(n, 1664525) + 1013904223) >>> 0;
      return n / 4294967296;
    };
  }

  function clipCell(cell, normal, intercept) {
    const dot = p => p[0] * normal[0] + p[1] * normal[1] - intercept;
    const result = [];
    let a = cell.at(-1), da = dot(a);
    for (const b of cell) {
      const db = dot(b);
      if ((da <= 0) !== (db <= 0)) result.push(blend(a, b, da / (da - db)));
      if (db <= 0) result.push(b);
      a = b;
      da = db;
    }
    return result;
  }

  function cityPieces() {
    const rng = random(0x302a), cols = 34, rows = 25;
    const width = 7 / cols, height = 4.55 / rows;
    const sites = Array.from({length: cols * rows}, (_, i) =>
      [.56 + (i % cols + .19 + rng() * .62) * width, .40 + (Math.floor(i / cols) + .19 + rng() * .62) * height]);
    const pieces = [];
    for (const [i, site] of sites.entries()) {
      if (cityDistance(...site) > .135 && cityDistance(...site, 1) > .135) continue;
      const nearest = sites.filter((_, j) => i !== j && Math.abs(i % cols - j % cols) < 4 &&
        Math.abs(Math.floor(i / cols) - Math.floor(j / cols)) < 4);
      let cell = [[0,0],[8,0],[8,5.5],[0,5.5]];
      for (const other of nearest) {
        const normal = minus(other, site);
        const mid = blend(site, other, .5);
        cell = clipCell(cell, normal, mid[0] * normal[0] + mid[1] * normal[1]);
      }
      const center = cell.reduce((sum,p) => [sum[0] + p[0] / cell.length, sum[1] + p[1] / cell.length], [0,0]);
      const points = cell.map(p => blend(center, p, 1.045));
      pieces.push({ center, points, depth: .28 + .49 * rng(), seed: rng() });
    }
    return pieces;
  }

  function alongRay(lamp, point, depth, axis = 0) {
    const wall = axis === 0 ? [0, point[1], point[0]] : [point[0], point[1], 0];
    return blend(lamp, wall, depth);
  }

  function stairPieces() {
    // Each flight has its own vanishing direction in the wall drawing. The
    // last landing meets the first there, even though their depths differ.
    const corners = [[4.13,4.06],[6.76,2.76],[4.13,1.10],[1.50,2.80]];
    const inner = [[4.13,3.16],[5.16,2.49],[4.13,1.91],[3.07,2.61]];
    const steps = [];
    for (let flight = 0; flight < 4; flight++) {
      const next = (flight + 1) % 4;
      for (let j = 0; j < 5; j++) {
        const a=(j+(j===0?0:.075))/5, b=(j+1-(j===4?0:.075))/5;
        const outA=blend(corners[flight],corners[next],a), outB=blend(corners[flight],corners[next],b);
        const inA=blend(inner[flight],inner[next],a), inB=blend(inner[flight],inner[next],b);
        const rise=j===4?0:.145;
        const outerLip=[outB[0],outB[1]+rise], innerLip=[inB[0],inB[1]+rise];
        const tread=[outA,outerLip,innerLip,inA];
        const center=blend(blend(outA,outerLip,.5),blend(inA,innerLip,.5),.5);
        const rim=[outA,outerLip,[outB[0],outB[1]-.12],[outA[0],outA[1]-.12]];
        const nose=[outerLip,innerLip,[inB[0],inB[1]-.072],[outB[0],outB[1]-.072]];
        steps.push({ center,tread,rim,nose,depth:.76-steps.length*.017,seed:steps.length/20 });
      }
    }
    return steps;
  }

  function shot(index, p) {
    const t=smooth(p), bow=Math.sin(Math.PI*p)**2;
    switch (index) {
      case 0: return travel(opening,firstLight,t);
      case 1: {
        const i=Math.min(lampStops.length-2,lampStops.findLastIndex(stop=>stop<=p));
        return orbit(lampMarks[i],lampMarks[i+1],(p-lampStops[i])/(lampStops[i+1]-lampStops[i]),classicCenter,true);
      }
      case 2: return travel(threeShadows,folds,t);
      case 3:
        if(p<.20) return travel(folds,cityWide,smooth(p/.20));
        if(p<.44) return travel(cityWide,cityLook,smooth((p-.20)/.24));
        if(p<.59) return travel(cityLook,cityEdge,smooth((p-.44)/.15));
        if(p<.84) return travel(cityEdge,bridgeView,smooth((p-.59)/.25));
        return travel(bridgeView,cityWide,smooth((p-.84)/.16));
      case 4: {
        const view=travel(cityWide,gels,t);
        view[0][1]-=1.04*bow;
        view[1][1]-=.20*bow;
        view[1][2]-=.08*bow;
        view[2]-=.23*bow;
        return view;
      }
      case 5: return orbit(gels,behindScreen,p,screenPivot);
      case 6: {
        const b=104*p;
        const held=[[7.23,3.72,5.83],[0,2.36,4.01],1.35];
        if(b<22) return orbit(behindScreen,stairLook,b/22,screenPivot,true);
        if(b<36) return travel(stairLook,held,smooth((b-22)/14));
        if(b<56) return travel(held,stairSide,smooth((b-36)/20));
        if(b<76) return travel(stairSide,stairReveal,smooth((b-56)/20));
        return travel(stairReveal,lastLight,smooth((b-76)/28));
      }
      default: return travel(lastLight,closing,t);
    }
  }

  if (typeof module !== 'undefined') module.exports = { chapters, boundaries, cue, shot, classicLamps, classicCenter, projectionBasis, scoreClock, cityDistance, cityPieces, drawingField, fieldSize, polygonDistance, stairPieces, alongRay, stairLamp, lampStops };
  if (typeof EpochViz === 'undefined') return;

  function stairDestination(index) {
    const order=(19-index)*.5;
    const x=(order+.5)*.29;
    return [.19+x,(10.-order)*.222,3.91-x*.25];
  }

  function paperMesh() {
    const city = cityPieces();
    const stairs = stairPieces();
    const entries = city.map(piece => ({ ...piece, face: 0 }));
    for (const step of stairs) for (const [face, key] of ['tread','rim','nose'].entries()) {
      entries.push({ ...step, points: step[key], face: face + 1 });
    }
    const vertices = Math.max(...entries.map(piece => piece.points.length));
    const stride = 2 * vertices + 2;
    const data = new Float32Array(entries.length * stride * 4);
    for (const [i, piece] of entries.entries()) {
      const row = i * stride * 4;
      data.set([...piece.center, piece.depth, piece.seed, piece.face, 0, 0, 0], row);
      for (let j = 0; j < vertices; j++) {
        const a = piece.points[Math.min(j, piece.points.length - 1)];
        const b = piece.points[(j + 1) % piece.points.length];
        data.set([...a, ...b], row + (j + 2) * 4);
        if(piece.face>0) {
          const index=Math.min(j,3);
          const center=stairDestination(piece.seed*20);
          const offsets=[
            [[-.073,0,.54],[.073,0,.54],[.073,0,-.54],[-.073,0,-.54]],
            [[-.073,0,.54],[.073,0,.54],[.073,-.16,.54],[-.073,-.16,.54]],
            [[.073,0,.54],[.073,0,-.54],[.073,-.14,-.54],[.073,-.14,.54]],
          ][piece.face-1];
          data.set(center.map((v,k)=>v+offsets[index][k]),row+(j+2+vertices)*4);
        }
      }
    }
    return { data, stride, vertices, city: city.length, stairs: stairs.length * 3, steps: stairs };
  }

  const fieldGLSL = `
uniform sampler2D uCityField;
float cityInk(vec2 q,float bridge) {
  vec2 s=texture(uCityField,q/vec2(8.,5.5)).rg;
  return (mix(s.x,s.y,bridge)-.5)*.32;
}
`;

  const meshVS = `#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2D uPieces;
uniform vec3 uEye, uForward, uRight, uUp;
uniform vec2 uScale;
uniform vec4 uPaperMove;
uniform float uClock, uKick;
uniform int uOffset,uCorners;
out vec3 vWorld;
out vec2 vPaper;
flat out vec2 vCenter;
flat out vec3 vStyle;
flat out int vRow;
const vec3 CITY=vec3(${cityLamp.join(',')});
const vec3 BRIDGE=vec3(${bridgeLamp.join(',')});
const vec3 STAIR=vec3(${stairLamp.join(',')});
vec2 spin(vec2 p,float a) { return mat2(cos(a),sin(a),-sin(a),cos(a))*p; }
void main() {
  int row=gl_InstanceID+uOffset;
  vec4 piece=texelFetch(uPieces,ivec2(0,row),0);
  float face=texelFetch(uPieces,ivec2(1,row),0).x;
  vec2 q=texelFetch(uPieces,ivec2(gl_VertexID+2,row),0).xy;
  float noise=piece.w, id=float(row);
  float bridge=uPaperMove.y;
  vec3 world;
  if(face<.5) {
    float wave=sin(piece.x*2.7-uClock*2.9+noise*5.);
    float d=piece.z+.075*wave+.038*uKick*sin(piece.y*4.8+uClock*6.);
    float loose=uPaperMove.x;
    float split=smoothstep(.03,.61,uPaperMove.z+noise*.20);
    float flight=sin(bridge*3.141593);
    vec2 delta=q-piece.xy;
    vec2 turn=spin(delta,uClock*(1.60+2.*noise)+id*.392);
    vec2 shape=piece.xy+mix(delta,turn,loose*.93+flight*.05);
    vec3 a=mix(CITY,vec3(0.,shape.y,shape.x),d);
    vec3 b=mix(BRIDGE,vec3(shape.x,shape.y,0.),d);
    vec3 locked=mix(a,b,bridge);
    vec3 center=mix(mix(CITY,vec3(0.,piece.y,piece.x),d),
      mix(BRIDGE,vec3(piece.x,piece.y,0.),d),bridge);
    vec3 shard=locked-center;
    shard.xz=spin(shard.xz,loose*sin(uClock*(2.2+noise)+id*2.4)*2.6);
    float swirl=id*2.39996+uClock*(.50+noise);
    // Shells of fragments unroll from the fold, then converge on the cast rays.
    float radius=(.28+.86*sqrt(noise))*split;
    float band=(piece.y-2.2)*.71;
    vec3 ribbon=vec3(cos(swirl)*1.16+.38*sin(band),sin(swirl)*.62+band*.61,sin(swirl)*.94+.23*cos(band));
    vec3 opened=vec3(2.63,2.72,2.82)+ribbon*radius;
    world=mix(center,opened,loose)+shard*mix(1.,.27+.73*split,loose);
    world+=flight*vec3(.39*cos(swirl),.48*sin(swirl*.91),.49*sin(swirl));
  } else {
    vec3 point=mix(STAIR,vec3(0.,q.y,q.x),piece.z);
    float peel=uPaperMove.w;
    float release=smoothstep(piece.w*.26,.70+piece.w*.27,peel);
    float turn=sin(release*3.141593);
    vec3 destination=texelFetch(uPieces,ivec2(uCorners+gl_VertexID+2,row),0).xyz;
    world=mix(point,destination,release)+turn*vec3(.39,.24+.26*sin(id*.43),.21*sin(id*.41));
    vStyle=vec3(noise,face,peel);
  }
  if(face<.5) vStyle=vec3(noise,face,bridge);
  vWorld=world; vPaper=q; vCenter=piece.xy; vRow=row;
  vec3 v=world-uEye;
  float z=dot(v,uForward);
  gl_Position=vec4(dot(v,uRight)*uScale.x,dot(v,uUp)*uScale.y,z*.998-.04,z);
}`;

  const meshFS = `#version 300 es
precision highp float;
precision highp int;
in vec3 vWorld;
in vec2 vPaper;
flat in vec2 vCenter;
flat in vec3 vStyle;
flat in int vRow;
out vec4 o;
uniform vec3 uEye, uPaper, uWash, uLight;
uniform int uCastPass, uCorners;
uniform highp sampler2D uPieces;
uniform float uFlash;
` + fieldGLSL + `
void main() {
  float depth=length(vWorld-uEye);
  float noise=vStyle.x, face=vStyle.y;
  float d=face<.5?cityInk(vPaper,vStyle.z):-.14;
  if(d>.0009 || (face>.5 && vStyle.z>.993)) discard;
  if(uCastPass>0) {
    float packed=depth/24.*255.;
    gl_FragDepth=depth/55.;
    o=vec4(floor(packed)/255.,fract(packed),.012,1.);
    return;
  }
  gl_FragDepth=depth/55.;
  vec3 n=normalize(cross(dFdx(vWorld),dFdy(vWorld)));
  float lambert=abs(dot(n,normalize(uLight-vWorld)));
  float grain=fract(sin(dot(floor(vPaper*480.),vec2(127.1,311.7)))*43758.5453);
  float b=.47+.51*lambert+.12*uFlash;
  vec3 col=uPaper*vec3(1.,.96,.87)*b*(.96+.07*grain);
  if(face>1.5) col*=face>2.5?.71:.55;
  float line=vPaper.x*25.+vPaper.y*38.+(noise-.5)*.10;
  float aa=clamp(fwidth(line)*.45,.026,.29);
  float shade=(1.-smoothstep(.075,.12+aa,abs(fract(line)-.5)))*(1.-lambert)*.75;
  float accent=smoothstep(.86,.99,noise)*.64;
  col=mix(col,uWash*vec3(.84,.72,.69),accent);
  float edge=.18;
  for(int j=0;j<uCorners;j++) {
    vec4 pair=texelFetch(uPieces,ivec2(j+2,vRow),0);
    vec2 side=pair.zw-pair.xy;
    float h=length(side);
    if(h>.001) edge=min(edge,abs(dot(vPaper-pair.xy,vec2(-side.y,side.x)))/h);
  }
  float outline=max(smoothstep(-.014,-.003,d),1.-smoothstep(.004,.008+fwidth(vPaper.x),edge));
  if(face>.5) {
    float band=abs(fract(vPaper.x*16.+vPaper.y*21.)-.5);
    shade=max(shade,(1.-smoothstep(.055,.105+aa,band))*float(face>1.5)*.52);
  }
  // Alternate a deckled cut with a pencilled fold inside the same piece.
  float crease=(1.-smoothstep(.001,.006+fwidth(vPaper.x),abs(vPaper.x-vCenter.x+.6*(vPaper.y-vCenter.y))))*.24;
  col=mix(col,vec3(.038,.024,.021),max(shade,max(outline*.83,crease)));
  o=vec4(clamp(col,0.,1.),min(depth/20.,1.));
}`;

  const head = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
`;
  const state = fieldGLSL + `
#define LAMPS 9
uniform vec4 uLamp[LAMPS];
uniform vec4 uAim[LAMPS];
uniform vec3 uJoint[LAMPS], uAnchor[LAMPS];
uniform float uFixture[LAMPS];
uniform vec4 uConeA[3], uDual[3], uDesign[3];
uniform vec3 uCenter;
uniform vec4 uStage, uMusic;
uniform vec2 uCut;
uniform float uClock, uNight, uPeel, uNave, uBack, uPanel, uShatter, uDance, uFlash, uDraw, uWet, uStairRelease;
uniform int uCount;
uniform vec4 uSet;
uniform vec3 uBall;
uniform int uMeshDepth;
const vec3 INK=vec3(.019,.013,.012);
const vec3 RED=vec3(.77,.22,.115);
const float ROOT=.7071067812;
vec3 side(vec3 f) { return normalize(cross(f,vec3(0,1,.005))); }
float hash(vec2 p) {
  vec3 q=fract(vec3(p.xyx)*.1031);
  q+=dot(q,q.yzx+33.33);
  return fract((q.x+q.y)*q.z);
}
float wash(vec2 p) {
  vec2 i=floor(p), f=fract(p); f=f*f*(3.-2.*f);
  return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);
}
float box2(vec2 p,vec2 b) { vec2 q=abs(p)-b; return max(q.x,q.y); }
float box3(vec3 p,vec3 b) { vec3 q=abs(p)-b; return max(q.x,max(q.y,q.z)); }
float tri(vec2 p) { return max(-p.y-.65,abs(p.x)*.83+p.y*.55-.49); }
float arch(vec2 p, float halfWidth, float spring) {
  return max(length(vec2(abs(p.x)+halfWidth*.70,max(0.,p.y-spring)*.78))-halfWidth*1.70,-p.y-1.12);
}
float staircase(vec2 p) {
  float stepX=floor(clamp((p.x+.97)*3.6,0.,6.));
  vec2 q=vec2(-.97+stepX/3.6,-.95);
  float h=(7.-stepX)*.255;
  float d=box2(p-q-vec2(.144,h*.5),vec2(.145,h*.5));
  return min(d,box2(p-q-vec2(-.135,(h+.255)*.5),vec2(.140,(h+.255)*.5)) + (stepX<1.?3.:0.));
}
vec2 rot(vec2 p,float a) { return mat2(cos(a),sin(a),-sin(a),cos(a))*p; }
vec2 chart(vec3 p,int i) {
  return i==0?p.zy:i==1?p.xy:vec2(p.x-p.z,-p.x-p.z)*ROOT;
}
float planeAxis(vec3 p,int i) { return i==0?p.x:i==1?p.z:p.y; }
vec2 coneUV(vec3 p,int i,out float inverseT) {
  vec3 l=uDesign[i].xyz;
  float axis=planeAxis(l,i);
  inverseT=(axis-planeAxis(p,i))/axis;
  return (chart(l,i)+(chart(p,i)-chart(l,i))/max(.05,inverseT)-uConeA[i].xy)*uConeA[i].zw;
}
// The three lamp centres lie on w=0. In this chart their rays are parallel
// to the corresponding axes, so the three silhouettes share one real hull.
vec3 classic(vec3 p) {
  vec3 q=p-uCenter;
  vec3 v=vec3(dot(q,uDual[0].xyz),dot(q,uDual[1].xyz),dot(q,uDual[2].xyz));
  float w=1.-dot(v,vec3(uDual[0].w,uDual[1].w,uDual[2].w));
  float r=.745*w;
  float square=max(abs(v.z),abs(v.y))-r;
  float circle=length(v.xy)-r;
  float triangle=max(v.z-r,abs(v.x)-.5*v.z-.5*r);
  return vec3(square,circle,triangle);
}
vec3 cones(vec3 p) {
  float ink=uStage.x;
  if(ink<.001) return classic(p);
  float k; vec2 s=coneUV(p,0,k);
  float a=staircase(vec2(-s.x,s.y))*k/uConeA[0].z;
  s=coneUV(p,1,k);
  float outer=min(arch(s,.82,-.10),length(s*vec2(1.06,1.12)+vec2(0,.27))-1.0);
  float b=max(outer,-arch(s+vec2(0,.28),.38,-.01))*k/uConeA[1].z;
  s=coneUV(p,2,k);
  float t=tri(s);
  float c=max(t,-tri((s+vec2(0,.075))*1.98))*k/uConeA[2].z;
  vec3 folded=vec3(a,b,c);
  return ink>.999?folded:mix(classic(p),folded,ink);
}
float gelArch(vec2 q) {
  q-=vec2(.72,-.16);
  return max(box2(q,vec2(.46,.79)),-arch(q+vec2(0.,.21),.296,-.10));
}
float gelTower(vec2 q) {
  q-=vec2(.56,.07);
  float shaft=box2(q,vec2(.164,.89));
  float roof=max(abs(q.x)*2.34+q.y-1.18,.88-q.y);
  return min(shaft,roof);
}
vec3 gelPaperChart(vec3 p) {
  p.xz=rot(p.xz,.81); p.xy=rot(p.xy,-.36);
  return p;
}
float gelPaper(vec2 q) { return tri(q*1.72+vec2(-.19,.01))*.51; }
float gelStair(vec2 q) {
  q-=vec2(-.14,-.38);
  return staircase(q*vec2(1.64,1.67)+vec2(.06,-.34))*.60;
}
float colouredSet(vec3 p) {
  vec3 q=p-uCenter;
  float portal=max(abs(q.x+.52)-.039,gelArch(q.zy));
  float tower=max(abs(q.z+.58)-.044,gelTower(q.xy));
  float stair=max(abs(q.z+.29*q.x-.45)-.035,gelStair(q.xy));
  vec3 r=gelPaperChart(q);
  float paper=max(abs(r.z)-.020,gelPaper(r.xy));
  return min(min(portal,tower),min(stair,paper));
}
float solidStairs(vec3 p) {
  float s=1.-uPeel;
  vec3 q=p-vec3(.19+1.20*s,.0,3.91-.33*s);
  q.z+=q.x*.25;
  float d=box3(q-vec3(1.46,1.12,0),vec3(1.47,1.13,.58));
  if(d>.14) return d;
  float width=mix(.17,.57,uPeel);
  d=2.;
  for(int j=0;j<10;j++) {
    float tread=float(j), x=(tread+.5)*.29, y=(10.-tread)*.222;
    float low=j==0||j>6?0.:y-.24;
    vec3 a=q-vec3(x,(y+low)*.5,0.);
    d=min(d,box3(a,vec3(.147,(y-low)*.5,width)));
  }
  return d+max(0.,.04-uPeel)*25.;
}
float fragments(vec3 p) {
  vec3 q=p-uCenter-vec3(.48,.16,-.18);
  float gather=smoothstep(.24,.81,uNight);
  q=mix(q,p-uCenter,gather);
  float drift=uShatter*mix(.88,.31,gather);
  q.xz=rot(q.xz,.30+uShatter*.22);
  float d=5.;
  for(int i=0;i<5;i++) {
    float j=float(i), a=j*2.39996+uClock*.23;
    vec3 r=q-vec3(cos(a),sin(j*.8+.17*uClock),sin(a))*drift;
    r.xy=rot(r.xy,a);
    r*=1.+gather*.88;
    float fold=abs(r.x)*.31;
    float size=3.65+.43*j;
    d=min(d,max(tri(r.xy*size)/size,abs(r.z-fold)-.011));
  }
  vec3 r=q; r.yz=rot(r.yz,.48+uShatter*.32);
  float wire=length(vec2(length(r.xy)-.74-uShatter*.12,r.z))-.010;
  wire=max(wire,abs(r.y+.1)-.30);
  return min(d,wire)+gather*.105;
}
const vec2 NAVE_HOTSPOT=vec2(4.13,1.43);
float naveProfile(vec2 k) {
  float archway=arch(k*vec2(1.,1.43),.334,.098);
  float shell=max(max(archway,-arch((k+vec2(0.,.016))*vec2(1.,1.51),.302,.078)),-k.y-.238);
  vec2 pillar=vec2(abs(k.x)-.313,k.y+.129);
  vec2 aisle=vec2(abs(k.x)-.434,k.y+.096);
  float flying=max(abs(arch(aisle*vec2(1.,1.52),.152,-.065))-.014,-aisle.y-.125);
  return min(shell,min(box2(pillar,vec2(.028,.109)),flying));
}
float naveHoops(vec3 p) {
  vec3 l=uLamp[0].xyz;
  float axial=l.x-p.x;
  vec2 q=p.zy-mix(NAVE_HOTSPOT,l.zy,p.x/l.x);
  // Cathedral bays are six units apart. Keep the 1:19 spacing
  // along the lamp's projection axis and register to its vanishing point.
  const float spacing=6./19.;
  float moved=mix(.17,spacing,uNave);
  float near=mix(2.15,1.57,uNave);
  float gate=clamp(floor((axial-near)/moved+.5),0.,7.);
  float d=10.;
  for(int i=-1;i<=1;i++) {
    float j=clamp(gate+float(i),0.,7.);
    float rib=abs(axial-(near+j*moved));
    d=min(d,max(naveProfile(rot(q,(1.-uNave)*(j-3.5)*.57)),rib-.020));
  }
  return d;
}
float screenSet(vec3 p) {
  vec3 l=uLamp[0].xyz;
  float t=l.x/max(.10,l.x-p.x);
  vec3 q=l+(p-l)*t;
  vec2 uv=q.zy;
  // Reveal the elevation from the sill up. Thinning the entire cutout
  // below the ray-march tolerance made every tower appear on the same frame.
  float height=mix(.43,5.08,smoothstep(.04,.90,uPanel));
  float face=max(cityInk(uv,0.),uv.y-height)/t;
  float panel=p.x-1.85-.24*sin((q.z-4.)*1.46)*uPanel;
  return max(abs(panel)-.085,face*.65);
}
vec3 form(vec3 p) {
  vec3 d=cones(p);
  vec3 l=uDesign[0].xyz;
  float t=max(.026,(l.x-p.x)/l.x);
  vec2 q=l.zy+(p.zy-l.zy)/t;
  float square=box2(q-vec2(2.94,2.47),vec2(.91))*t;
  d.x=mix(square,d.x,max(uCut.x,uStage.x));
  return vec3(d.x,d.y+(uCut.x-1.)*3.,d.z+(uCut.y-1.)*3.);
}
float sculpture(vec3 p) {
  vec3 q=p-uCenter;
  if(uNave>.94) return naveHoops(p);
  if(uPanel>.80) return screenSet(p);
  if(uStairRelease>.001 && uShatter<.985) return uShatter>.001?fragments(p)+(1.-uShatter)*.37:4.;
  if(uStage.z>.998 && uPanel<.005) return colouredSet(p);
  float debris=4.;
  if(uShatter>.001) {
    debris=fragments(p)+(1.-uShatter)*.20;
    if(uNight>.24) {
      float close=smoothstep(.28,.80,uNight);
      vec3 r=q; r.xz=rot(r.xz,-.53);
      float plate=box3(r+vec3(0.,-.13,0.),vec3(.43,.64,.020));
      float crease=box3(r-vec3(.025,-.485,.22),vec3(.44,.022,.28)*vec3(1.,1.,close));
      debris=mix(min(debris,min(plate,crease)+(1.-close)*.073),min(plate,crease),close);
    }
  }
  if(uShatter>.985) return uPanel>.005?min(screenSet(p),debris+.25*smoothstep(.20,.80,uPanel)):debris;
  vec3 d=form(p);
  float hull=max(max(d.x,d.y),d.z);
  float bound=box3(q,vec3(1.63,1.44,1.61));
  // The lens along Z sees the circular cylinder. Cutting it with the
  // triangular floor cone leaves a wedge, with the X view bounded by a square.
  float blank=abs(q.x+.34*abs(q.y-.07)-.21*q.z)-.30;
  float face=max(bound,max(hull,blank-uCut.x*.32-uCut.y*1.48-uStage.x*.91));
  if(uCut.x<.999 && uStage.x<.01) {
    // The thin rear fold intercepts every ray in the square cone. The
    // ring, arch and folded vane sit ahead of it inside that same cone.
    vec3 r=q+vec3(.11,.12,.34); r.xz=rot(r.xz,-.38);
    float backing=abs(r.z-.18+r.y*.05)-.019;
    float radius=length(r.yz*vec2(1.02,1.08)+vec2(-.015,.026));
    float ring=max(abs(radius-.51)-.037,abs(r.x-.31)-.18);
    vec2 column=vec2(abs(r.z+.13)-.445,r.y+.26);
    float archFrame=max(max(abs(column.x)-.026,abs(column.y)-.24),abs(r.x-.13)-.19);
    float vane=max(abs(r.x-.45+r.z*.45-r.y*.17)-.024,tri(vec2(r.z+.23,r.y+.29)*2.87)*.38);
    float folds=max(max(bound,hull),min(min(backing,ring),min(archFrame,vane)));
    face=mix(folds,face,smoothstep(.04,.83,uCut.x));
  }
  if(uStage.x>.001) {
    vec3 r=q;
    r.xz=rot(r.xz,-.62);
    float opening=box2(rot(vec2((q.x-q.z)*ROOT,q.y-.095),.29),vec2(.31,.28));
    float spine=max(abs(box2(r.yz,vec2(.73,.78)))-.033,abs(r.x+.28)-.040);
    vec3 ribbon=q;
    ribbon.xy=rot(ribbon.xy,.80+.29*uStage.x);
    ribbon.xz=rot(ribbon.xz,-.70);
    float band=max(abs(length(ribbon.yz)-.77)-.027,abs(ribbon.x+.09)-.17);
    float gusset=max(abs(r.x-.53*r.y+.31*r.z-.31)-.035,
      tri(rot(r.yz,1.29)*1.62+vec2(.19,.0))*.44);
    float planes=min(spine,min(band,gusset));
    float loop=length(vec2(length(ribbon.xy*vec2(.92,1.))-1.02,ribbon.z+.16))-.014;
    float hoop=length(vec2(length(rot(r.yz,.39)*vec2(.91,1.13))-.92,r.x-.56*r.z))-.015;
    float strut=max(length(vec2(r.x+.49*r.y-.24,r.z-.38*r.y+.14))-.016,abs(r.y)-.98);
    float wire=min(loop,min(hoop,strut))+(1.-uStage.x)*.18;
    float shell=min(mix(-1.,max(-opening,-hull-.31),uStage.x),planes);
    face=max(face,shell);
    face=min(face,max(wire,hull-(.21+.42*uStage.y)*uStage.x));
  }
  if(uSet.x>.001) face+=smoothstep(.12,.72,uSet.x)*.59;
  if(uPanel>.005) face+=uPanel*.44;
  if(uStage.z>.003) {
    // The thin gel pieces must survive until the screen starts casting.
    float foldAway=smoothstep(.65,.80,uPanel)*.42;
    face=min(face+uStage.z*.45,colouredSet(p)+(1.-uStage.z)*.16+foldAway);
  }
  if(uPanel>.005) face=min(face,screenSet(p));
  if(uShatter>.001) face=min(face+uShatter*.32,debris);
  if(uNave>.005) face=min(face+max(0.,uNave-.45)*.19,naveHoops(p)+(1.-uNave)*.25);
  return face;
}
vec2 interval(vec3 ro,vec3 rd,vec3 center,vec3 halfSize) {
  vec3 inv=1./(sign(rd+vec3(1.e-6))*max(abs(rd),vec3(1.e-6)));
  vec3 a=(center-halfSize-ro)*inv,b=(center+halfSize-ro)*inv;
  vec3 n=min(a,b), f=max(a,b);
  return vec2(max(n.x,max(n.y,n.z)),min(f.x,min(f.y,f.z)));
}
float traceBall(vec3 ro,vec3 rd,float limit) {
  if(uBall.y<.01) return limit;
  vec3 v=ro-uBall;
  float b=dot(v,rd), d=b*b-dot(v,v)+.071*.071;
  float t=-b-sqrt(max(0.,d));
  return d>0. && t>.018?min(t,limit):limit;
}
vec3 traceObject(vec3 ro,vec3 rd,float limit,int steps) {
  if(uSet.x>.76 && uPanel<.005 && uStage.z<.004 && uPeel<.044) return vec3(limit,.34,limit);
  if(uSet.w>.85 && uPanel<.005 && uPeel<.044) return vec3(limit,.34,limit);
  vec3 center=uCenter, dims=vec3(1.79,1.48,1.73);
  if(uNave>.005) { center=mix(center,uLamp[0].xyz+uAim[0].xyz*2.68,uNave); dims=vec3(2.15,1.90,2.09); }
  if(uPanel>.005) dims=vec3(2.25,1.83,2.34);
  if(uShatter>.55) dims=vec3(1.72,1.45,1.70);
  vec2 span=interval(ro,rd,center,dims);
  vec2 stair=interval(ro,rd,vec3(1.66,1.02,3.62),vec3(1.65,1.06,.87));
  if(uPeel>.044) span=vec2(min(span.x,stair.x),max(span.y,stair.y));
  float t=max(span.x,.018), end=min(span.y,limit);
  float nearest=.34, nearestT=limit;
  for(int i=0;i<82;i++) {
    if(t>end||i>=steps) break;
    vec3 p=ro+t*rd;
    float d=sculpture(p);
    if(uPeel>.044) d=min(d,solidStairs(p));
    if(d<nearest) { nearest=d; nearestT=t; }
    if(d<.0026) return vec3(t,-.016,t);
    t+=max(.006,d*mix(.58,.42,uStage.y));
  }
  return vec3(limit,nearest,nearestT);
}
`;

  const camera = `
uniform vec3 uEye, uForward, uRight, uUp;
uniform vec2 uRes;
uniform float uLens;
vec3 ray() {
  vec2 q=(v_uv-.5)*vec2(uRes.x/uRes.y,1.);
  return normalize(uForward*uLens+uRight*q.x+uUp*q.y);
}
vec3 gel(int i) {
  int band=i==4?2:i%3;
  return band==0?vec3(1.,.29,.21):band==1?vec3(.17,.43,1.):vec3(1.,.75,.26);
}
vec3 lampTint(int i) { return mix(vec3(1.,.73,.41),gel(i),uStage.z); }
`;
  const shadowFS = head + state + `
void main() {
  vec2 tile=floor(v_uv*3.);
  int i=int(tile.x)+3*int(tile.y);
  if(uMeshDepth>0) gl_FragDepth=1.;
  if(i>=uCount||uLamp[i].w<.003) { o=vec4(1,0,1,1); return; }
  vec3 f=uAim[i].xyz, r=side(f), up=cross(r,f);
  vec2 v=(fract(v_uv*3.)*2.-1.)*uAim[i].w;
  vec3 origin=uLamp[i].xyz, dir=normalize(f+r*v.x+up*v.y);
  vec3 hit=traceObject(origin,dir,18.,uStage.y<.09?74:61);
  float ball=traceBall(origin,dir,hit.x);
  if(ball<hit.x) hit=vec3(ball,-.04,ball);
  if(uMeshDepth>0) gl_FragDepth=hit.x<18.?hit.x/55.:1.;
  float depth=hit.z/24.*255.;
  o=vec4(floor(depth)/255.,fract(depth),clamp(hit.y*5.4+.12,0.,1.),1.);
}`;
  const navePrintFS = `
float printLight(vec3 c) { return dot(c,vec3(.23,.66,.11)); }
float printWarm(vec3 c) {
  return smoothstep(.17,.43,c.r-c.b)*smoothstep(.26,.65,printLight(c));
}
vec3 drawNave(sampler2D source,vec2 uv,vec2 q,vec2 texel,vec3 cream,float gathered) {
  vec4 stone=texture(source,uv);
  vec4 dx=texture(source,uv+vec2(texel.x,0.))-texture(source,uv-vec2(texel.x,0.));
  vec4 dy=texture(source,uv+vec2(0.,texel.y))-texture(source,uv-vec2(0.,texel.y));
  float blue=smoothstep(.04,.31,stone.b-stone.r);
  float dark=(1.-smoothstep(.033,.32,printLight(stone.rgb)))*
    smoothstep(.028,.16,stone.a)*(1.-.87*blue);
  float edge=(abs(printLight(dx.rgb))+abs(printLight(dy.rgb)))*(1.-.92*blue)+
    1.32*(abs(dx.a)+abs(dy.a));
  vec2 row=vec2(q.x+q.y,q.y-q.x)*155.;
  vec2 line=1.-smoothstep(vec2(.060),vec2(.252),abs(fract(row)-.5));
  float crosshatch=max(line.x,line.y*smoothstep(.21,.76,dark));
  float ink=clamp(.86*crosshatch*dark+edge*2.56,0.,.98);
  vec3 drawing=mix(cream,vec3(.033,.025,.021),ink);
  const vec2 focus=vec2(.5,.263);
  vec2 from=focus+(uv-focus)/mix(1.,.25,gathered);
  float within=step(0.,min(min(from.x,1.-from.x),min(from.y,1.-from.y)));
  float warmth=printWarm(texture(source,clamp(from,0.,1.)).rgb)*within;
  return mix(drawing,vec3(1.,.66,.25),warmth*(.89-.45*gathered));
}`;
  const sceneFS = head + state + camera + navePrintFS + `
uniform sampler2D uMaps, uNavePrint;
uniform vec3 uPaper, uWash;
uniform float uMapSize, uStrokeScale;
uniform int uSteps, uCast, uHasPrint;
uniform float uPrint, uGather, uReveal;

float stroke(float v,float width,float aa) { return 1.-smoothstep(width-aa,width+aa,abs(v)); }
// Each stroke has one paper-space row. Pressure changes along its length
// without interrupting the line or moving it to the next row.
float pen(vec2 q,float angle,float density,float pixel) {
  vec2 a=rot(q,angle);
  float row=floor(a.y*density+.5);
  float seed=hash(vec2(row,angle*29.));
  float boil=hash(vec2(row+angle*23.,floor(uClock*12.)));
  float wobble=(seed-.5)*.084+(.031+.018*uMusic.y)*sin(a.x*6.4+seed*6.28)+(boil-.5)*.145;
  float width=.133*(.86+.25*seed+.13*sin(a.x*4.+seed*6.28));
  float rate=pixel*density;
  float aa=clamp(rate*.52,.024,.44);
  float line=stroke(a.y*density-row-wobble,width,aa);
  return mix(line,2.*width,smoothstep(.35,.76,rate));
}
vec2 paperUV(vec3 p,int wall) { return wall==0?p.zy:wall==1?p.xy:p.xz; }
vec3 paper(vec2 q,float n,float tooth) {
  float fibre=wash(rot(q,.30)*vec2(57.,421.));
  float striation=wash(rot(q,-.57)*vec2(281.,42.));
  vec2 strands=rot(q,.24)+vec2(.10*sin(q.y*4.3),0);
  float thread=pow(wash(strands*vec2(43.,8.5)),14.);
  return uPaper*(.990+(n-.5)*.056+(tooth-.5)*.043+(fibre+striation-1.)*.043-thread*.13);
}
float paperEdge() {
  float open=1.-uPanel;
  return 8.15+55.*open*open;
}
vec3 receiver(vec3 ro,vec3 rd,out int wall,out float depth) {
  float floorHit=rd.y<-.00001?-ro.y/rd.y:55.;
  float farWall=rd.z<-.00001?-ro.z/rd.z:55.;
  depth=min(55.,min(floorHit,farWall));
  wall=farWall<floorHit?1:2;
  if(abs(rd.x)>.00001) {
    float t=-ro.x/rd.x;
    if(t>0. && t<depth && ro.z+rd.z*t<paperEdge()) { depth=t; wall=0; }
  }
  return ro+rd*depth;
}
vec3 mapTap(int i,vec3 v, float axial) {
  vec3 f=uAim[i].xyz,r=side(f),up=cross(r,f);
  vec2 q=.5+.5*vec2(dot(v,r),dot(v,up))/(axial*uAim[i].w);
  if(max(abs(q.x-.5),abs(q.y-.5))>.498) return vec3(24.,1.,0.);
  vec2 pix=clamp(q,vec2(.5/uMapSize),vec2(1.-.5/uMapSize));
  vec2 tile=vec2(float(i%3),float(i/3));
  vec3 tap=texture(uMaps,(tile+pix)/3.).rgb;
  return vec3((tap.r+tap.g/255.)*24.,tap.b,1.);
}
// Thin gel cutouts cast crisp projections through their own drawing planes.
float gelShadow(vec3 lamp,vec3 ray) {
  vec3 l=lamp-uCenter;
  float tx=(-.52-l.x)/(ray.x+1.e-6);
  float tz=(-.58-l.z)/(ray.z+1.e-6);
  float ts=(.45-l.z-.29*l.x)/(ray.z+.29*ray.x+1.e-6);
  float arch=tx>.015&&tx<.995?gelArch((l+tx*ray).zy)/tx:1.;
  float tower=tz>.015&&tz<.995?gelTower((l+tz*ray).xy)/tz:1.;
  float stairs=ts>.015&&ts<.995?gelStair((l+ts*ray).xy)/ts:1.;
  vec3 r=gelPaperChart(l), v=gelPaperChart(ray);
  float tf=-r.z/(v.z+1.e-6);
  float fold=tf>.015&&tf<.995?gelPaper((r+tf*v).xy)/tf:1.;
  return min(min(arch,tower),min(stairs,fold));
}
float naveShadow(vec2 q,float axial,out float ribs) {
  // Project each physical rib onto the same plane. Keep its ink edge visible
  // where several thin casts overlap, like the ribs in the printed nave.
  float d=1.;
  ribs=0.;
  for(int j=0;j<8;j++) {
    float bay=1.57+float(j)*6./19.;
    if(bay>=axial) break;
    float scale=bay/uLamp[0].x;
    float rib=naveProfile((q-NAVE_HOTSPOT)*scale)/scale;
    d=min(d,rib);
    ribs=max(ribs,stroke(rib,.009,.009));
  }
  return d;
}
vec3 paintedRoom(vec3 p,int wall,float aa) {
  float back=wall==0?uBack:0.;
  vec2 q=paperUV(p,wall);
  float cloud=wash(q*.57)*.74+wash(q*2.7+6.5)*.26;
  float tooth=hash(floor(q*384.));
  vec3 page=paper(q,cloud,tooth);
  vec2 center=v_uv-.5;
  float vignette=dot(center*vec2(1.,.89),center*vec2(1.,.89));
  float pixel=aa*uStrokeScale;
  float dusk=mix(.16,.27,uStage.w)*(1.-.24*uStage.z-.16*uStairRelease);
  float veil=exp(-length(q-vec2(3.2,2.1))*.24);
  vec3 color=page*(dusk*(1.-.92*vignette)+.053*veil)*vec3(1.,.917,.841);
  float flood=wash(q*.23+9.3)+.19*wash(q*.79);
  vec3 blue=vec3(.185,.198,.348)*(.79+.31*flood+.059*(tooth-.5)-vignette*.77);
  blue=mix(blue,vec3(.112,.129,.297),smoothstep(.28,.65,vignette)*.72);
  color=mix(color,blue,uNight);

  vec2 pencil=q+.012*sin(q.yx*2.7)+.004*sin(q.yx*19.);
  float seam=stroke(min(abs(q.x),abs(q.y)),.009,aa);
  float lap=abs(mod(q.x+q.y*.025+.015*sin(q.y*4.6),2.77)-1.385);
  float relief=sin(q.x*12.3+.66*sin(q.y*8.6))*sin(q.y*9.4+.22*sin(q.x*5.4));
  float horizon=stroke(pencil.y-2.27,.004,aa)*float(wall!=2);
  vec2 pencilRay=wall==2?pencil:pencil-vec2(.02,2.27);
  float len=length(pencilRay);
  float slope=atan(pencilRay.y,pencilRay.x);
  float fan=stroke(fract(slope*1.27+.11)-.5,.008,aa/max(len,.20));
  float guides=(.13*fan+.30*horizon)*(.66+.34*cloud);
  float draw=smoothstep(.06,.84,uStage.w+.19*uMusic.z);
  guides*=1.-smoothstep(8.7*draw-.38,8.7*draw+.30,len);

  float pools=0., fringe=0., tide=0., contour=0., pattern=0., core=0., hits=0., ribs=0.;
  float water=wash(q*3.1)*.68+wash(q*9.1)*.32;
  float gravity=wall==2?.43:1.-smoothstep(.2,3.9,q.y);
  vec2 strongest=vec2(0.), directions=vec2(0.);
  vec3 light=vec3(0.), unblocked=vec3(0.);
  if(back>.5) color=page*vec3(.63,.442,.29)*(1.-.72*vignette);
  for(int i=0;i<LAMPS;i++) {
    if(i>=uCount) break;
    float strength=uLamp[i].w;
    if(strength<.003) continue;
    vec3 v=p-uLamp[i].xyz;
    float ax=dot(v,uAim[i].xyz), dist=length(v);
    float angle=ax/max(.01,dist);
    float beam=smoothstep(.77-.10*uNight,.992,angle)*strength;
    if(uStage.z>.001) beam=mix(beam,strength*smoothstep(.79,.987,angle),uStage.z);
    if(i==0) beam*=1.+.67*uNight+.36*uStairRelease;
    if(back>.5) {
      float halo=length(p.zy-(uLamp[i].zy+vec2(0.,-.43)));
      color+=vec3(.56,.44,.28)*(exp(-halo*halo*.96)*.29+exp(-halo*halo*18.)*.56+(1.-smoothstep(.103,.202,halo))*.82)*strength;
      beam=max(beam,strength*.19);
    }
    if(beam<.003 || (back>.5 && i!=0)) continue;
    bool solo=uDance<.00001 && uSet.x<.001 && uSet.w<.001 && uStage.y<.025 && uStage.z<.06 && uNave<.005 && uPanel<.005 && uNight<.01 && uPeel<.01;
    bool exact=solo && i==wall && uStage.x<.001 && (uCut.y>.999 || uCut.x<.001);
    vec3 tap;
    if(uCast==0||(solo&&wall!=i)) tap=vec3(24.,1.,0.);
    else if(exact) {
      // For the full convex wedge, projecting along a lamp axis eliminates
      // its coordinate. The single-lamp blank fills the same square cone.
      float shape=uCut.x<.001?box2(q-vec2(2.94,2.47),vec2(.91)):classic(p)[i];
      tap=vec3(dist-2.,.091+shape*2.7,1.);
    } else if(uStage.z>.998 && uPanel<.005) {
      tap=vec3(dist-2.,.091+gelShadow(uLamp[i].xyz,v)*5.4,1.);
    } else if(uNave>.999 && i==0) {
      float axial=-v.x;
      vec2 projected=uLamp[0].zy+v.zy*uLamp[0].x/max(.001,axial);
      float drawDistance=box2(projected-NAVE_HOTSPOT-vec2(0.,.39),vec2(2.27,1.52));
      float projectedDistance=drawDistance>.2?1.:naveShadow(projected,axial,ribs);
      if(wall!=0) ribs=0.;
      tap=vec3(dist-2.,.091+projectedDistance*5.4,1.);
    } else if (uSet.x>.98 && uSet.z>.999 && ((uSet.y<.001 && i==0 && wall==0) || (uSet.y>.999 && i==1 && wall==1))) {
      tap=vec3(dist-1.,.091+cityInk(q,uSet.y)*2.35,1.);
      exact=true;
    } else if(uSet.w>.985 && uPeel<.003 && uStairRelease<.001 && i==0 && wall==0) {
      vec4 drawing=texture(uCityField,q/vec2(8.,5.5));
      float cutout=(drawing.b-.5)*.32;
      vec3 dir=v/max(.01,dist);
      vec3 bead=uBall-uLamp[0].xyz;
      float axial=dot(bead,dir);
      float orb=axial>.01&&axial<dist-.011&&uBall.y>.01?(length(cross(bead,dir))-.071)*dist/axial:1.;
      tap=vec3(dist-2.,.091+min(cutout,orb)*2.5,1.);
      exact=true;
    } else if(back>.5 && uPanel>.93 && uCast>0) {
      tap=vec3(dist-2.,.091+cityInk(q,0.)*2.35,1.);
      exact=true;
    } else tap=mapTap(i,v,ax);
    float behind=smoothstep(.03,.46,dist-tap.x);
    float d=tap.y-.091;
    float soft=exact?aa*2.7:mix(.031,.059,back);
    float penumbra=uNight*(.032+.13*smoothstep(1.6,6.5,dist-tap.x));
    float body=(1.-smoothstep(-soft-penumbra,soft+penumbra,d))*behind;
    body*=1.-.20*(wall==1?uPeel*uShatter:0.);
    float city=uSet.x*float(wall==0||wall==1);
    float basePooling=1.-smoothstep(.50,1.55,q.y);
    float width=mix(.085+gravity*.19+water*water*.32,.065+basePooling*water*.70,city);
    width*=mix(.22,1.,uWet);
    if(uNight>.08) width*=1.-.86*uNight;
    float fragment=wall==1?uPeel*uShatter:0.;
    width*=1.-.96*fragment;
    float washDistance=d/max(.05,width);
    float outside=smoothstep(.012,.095,d)*behind*tap.z;
    if(city>.98 && exact) outside*=1.-smoothstep(.303,.365,d);
    float inkWeight=clamp(strength*1.45,0.,1.)*(i>=3?mix(.82,.22,uStage.y):1.)*(1.-.68*fragment);
    if(uStairRelease>.01 && i==0 && wall==0) inkWeight=max(inkWeight,.96*uStairRelease*(1.-uNight));
    if(uSet.x>.95 && uSet.z>.99) {
      bool main=uSet.y<.5?i==0&&wall==0:i==1&&wall==1;
      inkWeight*=main?1.:.28+uSet.y*(1.-uSet.y)*1.25;
    }
    if(uNight>.01 && i==0) inkWeight=max(inkWeight,.86*uNight);
    if(uStairRelease>.01 && uNight<.90 && i>0) inkWeight*=1.-.84*smoothstep(.08,.98,uStairRelease);
    float wet=(1.-smoothstep(.12,1.,washDistance));
    fringe=max(fringe,wet*outside*inkWeight*(.42+.58*gravity));
    tide=max(tide,stroke(washDistance-.88,.050,.115)*outside*inkWeight*.37);
    float edge=stroke(d,exact?soft*.93:.022,soft*.77)*behind;
    contour=max(contour,edge*inkWeight);
    float darkness=body*inkWeight;
    core=max(core,darkness);
    pattern+=darkness;
    if(darkness>strongest.x) {
      strongest=vec2(darkness,strongest.x);
      directions=vec2(float(i),directions.x);
    } else if(darkness>strongest.y) {
      strongest.y=darkness;
      directions.y=float(i);
    }
    float pool=beam*mix(.95,.60,smoothstep(3.,10.,dist));
    pools+=pool;
    vec3 c=lampTint(i)*max(pool,strength*.015);
    light+=c*(1.-body*.99);
    unblocked+=c;
    hits+=body;
  }

  float bright=1.-exp(-pools*1.28);
  vec3 amber=vec3(.92,.73,.47);
  vec3 chalk=vec3(.80,.66,.49)*(1.-.24*uStairRelease);
  color+=page*mix(amber,chalk,uCut.x)*bright*(1.-back)*mix(1.,.48,uNight);
  color+=page*bright*(relief*.018+.022*exp(-lap*47.));
  color*=1.-.105*exp(-lap*110.)*(.54+.46*cloud);
  if(uFlash>.001) color+=page*vec3(.19,.132,.071)*bright*uFlash;
  color=mix(color,INK,seam*.79*(1.-back)+guides*.44*(1.-.72*uNight)*(1.-back*.45));
  if(wall==2 && uNight>.01) {
    vec2 rq=rot(q-vec2(3.90,3.54),-.12);
    float mn=box2(rq,vec2(1.34,.83));
    float toothEdge=(wash(q*14.)-.5)*.019;
    float moon=(1.-smoothstep(-.046,.10,mn+(cloud-.5)*.038+toothEdge))*uNight;
    color+=vec3(.14,.14,.205)*exp(-9.*max(0.,mn))*uNight;
    color=mix(color,vec3(.93,.878,.755)*(.94+.08*cloud+.045*(tooth-.5)),moon*.96);
  }
  float gelInk=0.;
  if(uStage.z>.001) {
    vec3 ratio=(light+vec3(.054))/(unblocked+vec3(.054));
    vec3 additive=sqrt(clamp(ratio,.045,1.));
    vec3 gelRim=unblocked/(.58+unblocked);
    vec3 lit=page*(.18+.57*bright+gelRim*.40);
    color=mix(color,lit*additive,uStage.z*(1.-back));
    gelInk=smoothstep(.72,2.25,hits);
  }

  float soak=(.65+.35*wash(q*31.+cloud*3.))*(.84+.26*tooth);
  float bleed=(fringe*.80+tide*.40)*soak*(.74+.23*uStage.x+.20*uMusic.w+.43*uFlash);
  bleed*=mix(1.,.13,uStage.z)*(1.-.65*back)*(1.-.58*uNight);
  vec3 pigment=mix(uWash*vec3(1.21,1.03,1.39),uWash*vec3(.70,.40,.48),clamp(tide*2.7,0.,1.));
  color=mix(color,pigment,clamp(bleed,0.,.70));
  if(core>.002 || contour>.002) {
    float form=smoothstep(.20,.76,cloud+.21*uStage.x+.15*uMusic.x);
    float dark=(.35+.65*form)*core;
    vec2 angle=.7854+directions*.23+float(wall)*.044;
    float density=mix(23.5,28.,back);
    float primary=pen(q,angle.x,density,pixel);
    float first=primary*strongest.x;
    float second=pen(q,angle.y-1.50,density*.91,pixel)*max(dark,strongest.y);
    float third=pen(q,1.66,18.3,pixel)*smoothstep(1.30,2.9,pattern)*.83;
    float overshoot=smoothstep(.55,.89,water)*contour*.14;
    float handwriting=1.-smoothstep(uDraw*9.4-.17,uDraw*9.4+.18,q.x+.24*q.y);
    float weight=(max(first,max(second,third))+overshoot*primary)*handwriting;
    weight*=mix(1.,1.24,smoothstep(.25,.9,uSet.x)*uMusic.x);
    float silhouette=contour*mix(.98,.62,back)*(1.-.51*uNight);
    weight=max(weight,primary*strongest.x*(.31*uFlash+.24*uNight));
    float detail=ribs*.85, reserve=0.;
    if(back>.5) {
      vec2 s=(q-vec2(4.,1.68))*vec2(1.06,1.03);
      float a=abs(s.x);
      float stair=stroke(fract((s.y+.91)*7.5)-.5,.035,.048)*smoothstep(.8,1.15,a)*(1.-smoothstep(1.62,1.81,a));
      float mullion=stroke(a-2.38+.10*s.y,.013,aa);
      detail=max(stair,mullion)*.45*core;
    } else if(uStage.x>.01 && uNave<.1 && uStage.z<.06) {
      float inv; vec2 s=coneUV(p,wall,inv);
      if(wall==0) {
        float run=(-s.x+.97)*3.6;
        float z=(s.y+.95)*3.92-.32*s.x;
        float landing=fract(z);
        float nosing=stroke(landing-.58,.046,.039);
        float climb=smoothstep(.02,.08,-s.x*.97+s.y*.72+.24);
        reserve=(smoothstep(.53,.60,landing)-smoothstep(.78,.85,landing))*climb;
        detail=max(nosing*climb,stroke(fract(run)-.5,.019,.036)*reserve);
      } else if(wall==1) {
        float d=arch(s+vec2(0,.27),.51,.02);
        reserve=(1.-smoothstep(.049,.086,abs(d)))*.76;
        detail=max(stroke(d-.043,.012,.018),stroke(d+.043,.012,.018));
      } else {
        // Three rotated mitres give the inner and outer triangle different face orders.
        float angle=atan(s.x,s.y+.08);
        vec2 face=rot(s+vec2(0.,.08),floor((angle+1.0472)/2.0944)*2.0944);
        float top=face.y-abs(face.x)*.46;
        float joint=face.x+.49*(face.y+.32)-.25;
        reserve=smoothstep(.14,.21,top)*(1.-smoothstep(.017,.048,joint));
        detail=max(stroke(joint,.018,.021),stroke(top-.168,.020,.023));
      }
      reserve*=uStage.x*core;
      detail*=uStage.x*core;
    }
    weight=weight*(1.-reserve*.88)+detail*.83;
    if(uSet.w>.985 && uPeel<.003 && uStairRelease<.001 && wall==0) {
      float paperShade=texture(uCityField,q/vec2(8.,5.5)).a;
      weight*=mix(1.,.21+.79*smoothstep(.15,.80,paperShade),step(.01,paperShade));
      silhouette*=paperShade>.04?.88:1.;
    }
    weight=mix(weight,weight*(.61+.39*gelInk),uStage.z);
    weight=max(weight,silhouette*mix(1.,.67,uStage.z));
    vec3 ink=mix(INK,vec3(.030,.040,.093),uNight);
    ink=mix(ink,vec3(.128,.081,.054),back*.76);
    float darkWash=(.41*uNight+.26*uStairRelease*(1.-uNight)*float(wall==0))*core;
    color=mix(color,ink,clamp(weight+(1.-weight)*darkWash,0.,1.));
  }

  if(fringe>.025 && (uFlash>.02||uMusic.y>.12) && (uStage.x>.10||uSet.x>.8) && uStage.z<.1) {
    vec2 blot=q*8.6;
    vec2 j=floor(blot), offset=vec2(hash(j),hash(j+17.))*.65-.32;
    float size=.021+.087*hash(j-14.);
    float drop=1.-smoothstep(size-.017,size+.028,length(fract(blot)-.5-offset));
    float splash=drop*smoothstep(.72,.93,hash(j+9.))*smoothstep(.095,.46,max(uMusic.y,uFlash))*smoothstep(.035,.25,fringe);
    color=mix(color,INK,splash*(1.-back));
  }
  if(wall<2 && back<.5) {
    float inv; vec2 s=coneUV(p,wall,inv);
    float angle=atan(s.y,s.x);
    float radius=length(s*vec2(.88,1.));
    float arc=stroke(radius-1.23+.008*sin(angle*29.),.003,.018);
    float reach=smoothstep(-.7,-.43,angle)*(1.-smoothstep(.28,max(.29,2.65*draw+.10),angle));
    float ticks=stroke(fract(angle*2.8)-.5,.035,.026)*stroke(radius-1.23,.052,.025);
    float rule=stroke(s.x*.73+s.y-.83,.003,.012)*(1.-smoothstep(.72,2.8,radius));
    color=mix(color,INK,(arc*reach+ticks+rule*.44)*(.09+.17*uStage.x)*draw*(1.-core)*(1.-uNight*.85)*(1.-uPeel*.70));
  }
  if(uNave>.005 && wall==0) {
    // At registration the camera is normal to the wall. The print keeps
    // the same perspective chart as the camera withdraws along its normal.
    vec2 printQ=vec2(4.13-q.x,q.y-2.13)*(.98/2.89);
    vec2 uv=printQ/vec2(uRes.x/uRes.y,1.)+.5;
    float margin=min(min(uv.x,1.-uv.x),min(uv.y,1.-uv.y));
    float area=smoothstep(mix(-.11,.001,uGather),mix(-.07,.14,uGather),margin);
    if(uHasPrint>0 && area>.001 && uPrint>.001) {
      vec3 cream=page*vec3(1.014,.999,.951);
      vec2 texel=1./vec2(textureSize(uNavePrint,0));
      vec3 drawing=drawNave(uNavePrint,uv,printQ,texel,cream,uGather);
      color=mix(color,drawing,area*uPrint);
    }
    vec2 r=(q-NAVE_HOTSPOT)*vec2(.93,1.06);
    float hotspot=exp(-dot(r,r)*30.);
    float pool=exp(-dot(r,r)*5.5);
    float ignition=.19+.81*uGather;
    color=mix(color,vec3(1.,.90,.69),(hotspot*.86+pool*.27)*uNave*ignition*(1.-core*.96));
  }
  if(wall==0 && uPanel>.01) {
    float rim=1.-smoothstep(.012,.012+aa,paperEdge()-p.z);
    color=mix(color,INK,rim*.68*uPanel);
  }
  // The paper intercepts the projections before they can reach the floor
  // and scenery behind it. Leave soft reflected light on that side.
  if(wall!=0 && uPanel>.01 && p.x<0.) {
    vec3 lamp=uLamp[0].xyz;
    float atPaper=lamp.x/(lamp.x-p.x);
    float z=mix(lamp.z,p.z,atPaper);
    float shelter=(1.-smoothstep(paperEdge()-.22,paperEdge()+.22,z))*smoothstep(0.,.26,-p.x);
    float bounce=exp(p.x*.65);
    vec3 shade=page*(.67+.12*bounce-.16*vignette)*vec3(1.,.945,.84);
    shade=mix(shade,INK,seam*.23+guides*.25);
    color=mix(color,shade,shelter*uPanel);
  }
  return color;
}

vec3 normalOf(vec3 p, bool steps) {
  vec2 e=vec2(.0031,0.);
  if(steps) return normalize(vec3(solidStairs(p+e.xyy)-solidStairs(p-e.xyy),solidStairs(p+e.yxy)-solidStairs(p-e.yxy),solidStairs(p+e.yyx)-solidStairs(p-e.yyx)));
  return normalize(vec3(sculpture(p+e.xyy)-sculpture(p-e.xyy),sculpture(p+e.yxy)-sculpture(p-e.yxy),sculpture(p+e.yyx)-sculpture(p-e.yyx)));
}
vec3 sculptureInk(vec3 p, float depth) {
  bool steps=uPeel>.044 && solidStairs(p)<.007;
  vec3 n=normalOf(p,steps);
  vec3 q=p-uCenter;
  float lighting=.0;
  for(int i=0;i<4;i++) {
    if(i>=uCount) break;
    lighting+=max(0.,dot(n,normalize(uLamp[i].xyz-p)))*uLamp[i].w;
  }
  float shade=.887+.113*smoothstep(.06,1.01,lighting+.35*max(0.,n.y));
  float crease=0., faceInk=0.;
  if(!steps && uNave<.005 && uPanel<.1 && uShatter<.16 && uStage.z<.06) {
    vec3 d=form(p);
    float pair=max(max(d.x,d.y),d.z);
    // The wedge's flat end belongs to both the square and the triangle.
    // The crease there follows the cylinder's rim.
    float third=min(abs(d.x-d.y)+pair-max(d.x,d.y),min(abs(d.y-d.z)+pair-max(d.y,d.z),abs(d.z-d.x)+pair-max(d.z,d.x)));
    float px=depth/(uLens*1080.);
    float wedge=uCut.y*(1.-smoothstep(.015,.25,uStage.x));
    crease=mix(stroke(third,px*1.08,px*.64),stroke(abs(d.y-d.z),px*1.08,px*.64),wedge)*smoothstep(-.020,-.002,pair);
    if(uCut.x<.99 && uStage.x<.01) {
      float paper=abs(q.x+.34*abs(q.y-.07)-.21*q.z);
      float paperEdge=abs(paper-(.30+uCut.x*.32+uCut.y*1.48));
      crease=max(crease,stroke(q.y-.07,px,px*.71)*(1.-smoothstep(.006,.026,paperEdge)));
    }
    if(uStage.x>.001) {
      vec3 r=q; r.xz=rot(r.xz,-.62);
      vec3 ribbon=q; ribbon.xy=rot(ribbon.xy,.80+.29*uStage.x); ribbon.xz=rot(ribbon.xz,-.70);
      float band=stroke(abs(ribbon.x+.09)-.17,px,px*.61)*(1.-smoothstep(.024,.043,abs(length(ribbon.yz)-.77)));
      crease=max(crease,band*uStage.x);
      float wire=length(vec2(length(ribbon.xy*vec2(.92,1.))-1.02,ribbon.z+.16));
      float hoop=length(vec2(length(rot(r.yz,.39)*vec2(.91,1.13))-.92,r.x-.56*r.z));
      float strut=length(vec2(r.x+.49*r.y-.24,r.z-.38*r.y+.14));
      faceInk=(1.-smoothstep(.014,.028,min(wire,min(hoop,strut+max(0.,abs(r.y)-.98)))))*uStage.x;
    }
  }
  if(steps) {
    vec3 r=p-vec3(.19+1.20*(1.-uPeel),0.,3.91-.33*(1.-uPeel));
    r.z+=r.x*.25;
    float tread=floor(clamp(r.x/.29,0.,9.));
    float y=(10.-tread)*.222;
    float side=abs(r.z)-mix(.17,.57,uPeel);
    float nosing=abs(r.y-y);
    float upright=abs(r.x-(tread+.5)*.29)-.145;
    float e=min(max(abs(side),nosing),min(max(abs(upright),nosing),max(abs(upright),abs(side))));
    crease=max(crease,stroke(e,.008,.009));
    faceInk=.07*abs(n.z)+.72*(1.-max(0.,n.y))*pen(r.xy+vec2(r.z*.38,0.),.77,27.,depth/(uLens*1080.));
  }
  vec3 col=uPaper*vec3(1.025,.987,.933)*shade;
  col*=mix(.75,1.,smoothstep(.0,.93,lighting+.20*max(0.,n.y)));
  float px=depth/(uLens*1080.);
  // A fixed material direction stays continuous on the curved cylinder.
  float lines=pen(vec2(q.x*.25-q.z,q.y+q.x*.40),.61,36.,px);
  col=mix(col,INK,lines*(1.-smoothstep(.872,.974,shade))*.63);
  col=mix(col,INK,max(faceInk,crease*.98));
  return mix(col,col*vec3(.55,.62,.83),uNight*.63);
}

// Analytic capsule for the pins and rods, capped cones for the hardware.
vec2 rod(vec3 ro,vec3 rd,vec3 a,vec3 b,float r) {
  vec3 ab=b-a, q=ro-a;
  float vv=dot(ab,ab), vd=dot(ab,rd), vq=dot(ab,q), dq=dot(rd,q);
  float s=clamp((vq-vd*dq)/max(.001,vv-vd*vd),0.,1.);
  float t=dot(a+ab*s-ro,rd);
  float d2=dot(q+rd*t-ab*s,q+rd*t-ab*s)/(r*r);
  return vec2(t,d2);
}
float frustum(vec3 q,vec3 rd,vec3 f,float h,float base,float taper,float lim,out vec3 normal) {
  float y=dot(q,f), dz=dot(rd,f);
  vec3 v=q-f*y, d=rd-f*dz;
  float rad=base+y*taper, slope=dz*taper;
  float a=dot(d,d)-slope*slope,b=dot(v,d)-rad*slope,c=dot(v,v)-rad*rad;
  float disc=b*b-a*c;
  float best=lim;
  if(disc>=0. && abs(a)>.00001) {
    float sq=sqrt(disc);
    vec2 t=vec2(-b-sq,-b+sq)/a;
    for(int k=0;k<2;k++) {
      float s=y+t[k]*dz;
      if(t[k]>.02 && t[k]<best && s>-h && s<0.) {
        best=t[k]; normal=normalize(normalize(v+best*d)-taper*f);
      }
    }
  }
  return best;
}
vec3 hardware(vec3 ro,vec3 rd,vec3 color,inout float depth) {
  for(int i=0;i<LAMPS;i++) {
    if(i>=uCount) break;
    vec3 l=uLamp[i].xyz, f=uAim[i].xyz, joint=uJoint[i], end=uAnchor[i];
    float gain=uLamp[i].w;
    float cameraDist=length(l-ro);
    float nearLimit=uPanel>.12?2.94:uSet.x>.06||uSet.w>.06?2.:uCut.y>.9&&uStage.x<.08?2.45:.61;
    if(cameraDist<nearLimit || (uNave>.94 && uReveal<.58) ||
      (gain<.003 && (uNight<.01 || i>=5))) continue;
    float size=uFixture[i];
    if(size<.14) continue;
    vec3 brass=vec3(.61,.44,.227);
    vec3 head=l-f*.53*size;
    vec3 anchorLine=end-joint, alongArm=normalize(anchorLine);
    vec3 pin=normalize(cross(head-joint,anchorLine));
    vec2 a=rod(ro,rd,head,joint,.027*size);
    vec2 b=rod(ro,rd,joint,end,.027*size);
    vec3 offset=cross(pin,alongArm)*.057*size;
    vec3 springStart=joint+offset+alongArm*.075, springEnd=springStart+alongArm*.205;
    vec2 spring=rod(ro,rd,springStart,springEnd,.026*size);
    for(int k=0;k<3;k++) {
      vec2 m=k==0?a:k==1?b:spring;
      if(m.x>.02 && m.x<depth && m.y<1.12) {
        float glint=exp(-abs(sqrt(m.y)-.35)*5.);
        vec3 metal=brass*(.64+.57*glint)*mix(1.,.54,uNight);
        if(k==2) {
          float coil=dot(ro+rd*m.x-springStart,alongArm);
          metal*=.48+.65*smoothstep(-.36,.41,cos(coil*186.));
        }
        float stroke=smoothstep(.48,.92,m.y);
        color=mix(color,mix(metal,INK,stroke),1.-smoothstep(.88,1.11,m.y));
        if(m.y<.83) depth=m.x;
      }
    }
    vec3 discNormal=pin*sign(-dot(rd,pin));
    vec3 cap=joint+discNormal*.026*size;
    float tPin=dot(cap-ro,discNormal)/min(-.0001,dot(rd,discNormal));
    if(tPin>.02 && tPin<depth) {
      float rr=length(ro+rd*tPin-cap)/size;
      float alpha=1.-smoothstep(.067,.080,rr);
      float rim=1.-smoothstep(.059,.069,rr);
      float screw=1.-smoothstep(.012,.017,rr);
      vec3 disc=mix(INK,brass*(.86+.44*rim)*mix(1.,.57,uNight),rim);
      color=mix(color,mix(disc,INK,screw*.75),alpha);
      if(rr<.068) depth=tPin;
    }
    vec3 rel=ro-l;
    float along=-dot(rel,rd);
    vec3 near=rel+along*rd;
    if(along-.68>depth || along<.02 || dot(near,near)>.45*size*size) continue;
    vec3 n=vec3(0,1,0);
    float tz=frustum(rel,rd,f,.40*size,.263*size,.48,depth,n);
    float y=dot(rel+tz*rd,f)/size;
    if(tz<depth) {
      float highlight=pow(max(0.,dot(n,normalize(vec3(.32,.68,.39)))),5.);
      float rib=sin(atan(n.x+n.z,n.y)*165.);
      float rim=exp(-abs(y+.015)*101.);
      color=vec3(.079,.074,.068)+vec3(.20,.186,.154)*highlight+vec3(.009)*rib+vec3(.51,.32,.13)*rim;
      color=mix(color,color*vec3(.63,.67,1.),uNight);
      depth=tz;
    }
    tz=frustum(rel+f*.395*size,rd,f,.168*size,.084*size,.041,depth,n);
    if(tz<depth) {
      float gleam=pow(max(0.,dot(n,normalize(vec3(.50,.83,.3)))),4.);
      color=brass*(.64+.79*gleam)*mix(1.,.57,uNight);
      depth=tz;
    }
    float dn=dot(rd,f);
    if(dn<-.00001) {
      float t=-dot(rel,f)/dn;
      if(t>0. && t<depth) {
        float r=length(rel+t*rd)/size;
        if(r<.267) {
          float bulb=1.-smoothstep(.077,.110,r);
          float glaze=exp(-r*r*16.);
          float filament=1.-smoothstep(.005,.015,abs(r-.034));
          vec3 enamel=mix(vec3(.082,.077,.090),vec3(.75,.56,.30)*lampTint(i),clamp(gain,0.,1.));
          color=enamel*(.73+.30*glaze)+lampTint(i)*gain*(.82*bulb+.31*glaze+.23*filament);
          color=mix(color,INK,smoothstep(.236,.265,r)*.92);
          depth=t;
        }
      }
    }
  }
  return color;
}

void main() {
  vec3 rd=ray();
  float depth; int wall;
  vec3 p=receiver(uEye,rd,wall,depth);
  vec2 q=paperUV(p,wall);
  float aa=clamp(length(fwidth(q))*.47,.002,.034);
  vec3 color;
  if(uBack<.5 || wall!=0) {
    float nearClip=0.;
    if(uNave>.999 && uReveal<1.) {
      // Uncover complete ribs as the lens leaves the wall, between bay planes.
      float bay=1.57+(7.5-floor(uReveal*8.))*6./19.;
      nearClip=clamp((uEye.x-uLamp[0].x+bay)/max(.001,-rd.x),0.,depth);
    }
    vec3 obj=traceObject(uEye+rd*nearClip,rd,depth-nearClip,uSteps);
    obj.xz+=nearClip;
    float ball=traceBall(uEye,rd,obj.x);
    if(ball<obj.x) {
      depth=ball;
      vec3 n=normalize(uEye+rd*depth-uBall);
      float rim=pow(max(0.,dot(n,normalize(vec3(.4,1.,-.7)))),7.);
      color=INK+vec3(.60,.38,.20)*rim;
    } else if(obj.x<depth) {
      depth=obj.x;
      color=sculptureInk(uEye+rd*depth,depth);
    } else {
      color=paintedRoom(p,wall,aa);
      float edgeWidth=obj.z/(uLens*811.);
      float outline=1.-smoothstep(edgeWidth*.65,edgeWidth*1.23,obj.y);
      color=mix(color,INK,outline*.87);
    }
    color=hardware(uEye,rd,color,depth);
  } else color=paintedRoom(p,wall,aa);
  if(uMeshDepth>0) gl_FragDepth=depth/55.;
  o=vec4(clamp(color,0.,1.),min(depth/20.,1.));
}`;

  const hazeFS = head + state + camera + `
uniform sampler2D uScene;
void main() {
  vec3 rd=ray(), rgb=vec3(0.);
  float depth=texture(uScene,v_uv).a*20.;
  for(int i=0;i<LAMPS;i++) {
    if(i>=uCount) break;
    if(uLamp[i].w<.003) continue;
    vec3 l=uLamp[i].xyz, f=uAim[i].xyz;
    vec3 v=uEye-l;
    float cosa=dot(rd,f), vo=dot(v,rd), vf=dot(v,f);
    float den=max(.035,1.-cosa*cosa);
    float t=clamp((cosa*vf-vo)/den,.03,depth);
    vec3 q=v+rd*t;
    float axis=dot(q,f), r=length(q-f*axis);
    float radius=(.24+axis*.32)*uAim[i].w/.55;
    float core=1.-smoothstep(.06,1.10,r/max(.1,radius));
    float veil=wash(q.xy*3.4+q.z+uClock*.11)*.38+.63;
    float extent=smoothstep(.03,.41,axis)*(1.-smoothstep(4.0,8.0,axis));
    float eyeT=clamp(-dot(v,rd),.02,depth+.26);
    vec3 bulbQ=v+rd*eyeT;
    float bulb=exp(-dot(bulbQ,bulbQ)*13.);
    vec3 dustCell=(q+l)*vec3(43.,37.,41.)+vec3(uClock*.23,-uClock*.65,uClock*.54);
    float mote=step(.987,hash(floor(dustCell).xy+floor(dustCell.z)*17.5));
    mote*=1.-smoothstep(.16,.42,length(fract(dustCell)-.5));
    vec3 tint=lampTint(i);
    tint=mix(tint,tint*tint,uStage.z*.84);
    float litAir=(.30+.54*uStage.z+.53*uNight+.08*uMusic.w)*veil;
    rgb+=tint*uLamp[i].w*(core*extent*(litAir+mote*.48)+bulb*.63);
  }
  o=vec4(rgb/(1.+max(max(rgb.r,rgb.g),rgb.b)*3.1),depth/20.);
}`;
  const presentFS = head + `
uniform sampler2D uScene, uHaze;
uniform vec2 uTexel;
uniform float uClock,uDust,uFocus,uFocusMix;
void main() {
  vec4 scene=texture(uScene,v_uv);
  vec2 nearest=(floor(v_uv/uTexel-.5)+.5)*uTexel;
  vec2 f=clamp((v_uv-nearest)/uTexel,0.,1.);
  vec3 sum=vec3(0.); float total=0.;
  for(int j=0;j<2;j++) for(int i=0;i<2;i++) {
    vec2 k=vec2(float(i),float(j));
    vec4 h=texture(uHaze,nearest+k*uTexel);
    vec2 w=mix(1.-f,f,k);
    float a=w.x*w.y/(1.+120.*abs(h.a-scene.a));
    sum+=h.rgb*a; total+=a;
  }
  if(uFocusMix>.001) {
    float blur=smoothstep(.07,.49,abs(scene.a*20.-uFocus));
    vec2 d=uTexel*vec2(.53,.78)*blur;
    vec3 soft=texture(uScene,v_uv+d).rgb+texture(uScene,v_uv-d).rgb+
      texture(uScene,v_uv+vec2(d.x,-d.y)).rgb+texture(uScene,v_uv+vec2(-d.x,d.y)).rgb;
    scene.rgb=mix(scene.rgb,soft*.25,blur*.69*uFocusMix);
  }
  vec3 color=scene.rgb+sum/max(.0001,total);
  vec2 pt=v_uv*vec2(456.,289.)+vec2(uClock*1.27,uClock*-.62);
  float fleck=fract(sin(dot(floor(pt),vec2(127.1,311.7)))*43758.5453);
  float dust=smoothstep(.9984,.9999,fleck)*(1.-smoothstep(.075,.35,length(fract(pt)-.5)));
  color+=dust*vec3(.23,.18,.094)*uDust;
  o=vec4(clamp(color,0.,1.),1.);
}`;
  const displayFS = head + `uniform sampler2D uImage;
void main() { o=vec4(texture(uImage,v_uv).rgb,1.); }`;

  // The key lamps sit opposite the surfaces their cones constrain. The other heads
  // sweep across those same pieces and project distinct views of the city.
  const lamps = [
    [5.28,3.83,.77], [.77,3.83,5.28], [2.91,5.11,2.77],
    [5.76,3.24,2.01], [2.01,3.22,5.76], [4.36,5.15,1.64],
    [1.64,5.22,4.36], [5.92,2.06,3.11], [3.11,2.12,5.92],
  ];
  const anchors = [
    [8.52,4.57,.14], [.12,4.52,8.53], [3.30,8.24,2.62],
    [8.32,3.28,1.31], [1.25,3.31,8.68], [5.82,7.88,1.2],
    [1.1,7.93,5.74], [8.71,1.04,3.09], [3.07,1.09,8.81],
  ];
  const sizeByQuality = { full: 1760, home: 825, mini: 340, tile: 192 };
  const atlasByQuality = { full: 272, home: 104, mini: 72, tile: 48 };

  // Short drops from the ceiling let the cones cross without filling the
  // drawing with rods. The three early fixtures keep their original rig.
  const rail = [
    [6.45,5.86,4.07],[4.07,5.90,6.45],[2.65,7.05,2.77],
    [5.16,6.45,1.22],[1.29,6.48,5.33],[6.36,6.95,2.34],
    [2.41,6.87,6.40],[3.56,6.51,1.06],[1.04,6.72,3.55],
  ];
  const fill = [
    cityLamp, bridgeLamp, [2.65,5.87,2.77], [5.30,5.12,1.29], [1.36,5.06,5.44],
    [6.46,5.73,2.41], [2.51,5.64,6.50], [3.69,5.28,1.17], [1.15,5.46,3.67],
  ];

  // These lights cast along the step run, then fan out on both sides of it.
  const stairWave = [[5.90,2.43,1.27],[5.69,5.09,2.53],[6.31,5.34,3.00],
    [6.29,5.31,4.46],[6.18,5.16,5.07],[5.89,4.83,5.69],[5.31,4.65,6.42],[4.92,4.55,6.98]];

  function layout(at, clock, morph, city, colour, night, peel, nave, growth, kick, panel, env) {
    const center = classicCenter.map((v,i)=>v+.035*Math.sin(clock*(.37+i*.08)+i*.4));
    center[1]-=.25*Math.max(morph,city,colour,peel,nave);
    for (let i=0;i<3;i++) center[i]=mix(center[i],[3.25,1.85,2.57][i],night);
    const cut=[smooth((at-39)/6),smooth((at-45)/6)];
    const count = at>=76?9:at>=39?3:1;
    const src = [], axes = [], pins = [], arm = [], cone = [], designs=[];
    const rig=Math.max(morph,colour,night,peel,nave);
    for (let i=0;i<9;i++) {
      const designed=i<3?blend(classicLamps[i],lamps[i],rig):lamps[i].slice();
      if(i===2) { designed[1]-=.40*rig; designed[2]+=.055*rig; }
      if(i===0||i===1) designed[1]+=.28*colour;
      if(i===3) for(let j=0;j<3;j++) designed[j]=mix(designed[j],[.74,3.56,2.23][j],colour);
      if(i===4) for(let j=0;j<3;j++) designed[j]=mix(designed[j],[2.12,3.50,.73][j],colour);
      if(i===0 && nave>.005) {
        designed[0]=mix(designed[0],5.49,nave); designed[1]=mix(designed[1],3.89,nave); designed[2]=mix(designed[2],.80,nave);
      }
      const a=blend(designed,fill[i],env.rail);
      if(i>0) a[1]=mix(a[1],3.81+.16*i,panel*.91);
      if(i===1 && city>.005 && panel<.005) {
        a[0]-=.75*city*(1.-env.bridge);
        a[1]+=.56*city*(1.-env.bridge);
        a[2]+=.99*city*(1.-env.bridge);
      }
      if(i===0) {
        for(let j=0;j<3;j++) a[j]=mix(a[j],stairLamp[j],env.stair);
        a[0]=mix(a[0],5.33,night); a[1]=mix(a[1],3.30,night); a[2]=mix(a[2],1.53,night);
      }
      if(i<stairWave.length) {
        const waveRig=smooth((at-279)/9)*(1-smooth((at-331)/15));
        const target=i===0?blend(stairLamp,stairWave[i],smooth((at-292)/12)):stairWave[i];
        for(let j=0;j<3;j++) a[j]=mix(a[j],target[j],waveRig);
      }
      if(i<3 && env.dance>.00001) {
        const step=unit(minus(center,a));
        for(let j=0;j<3;j++) a[j]+=step[j]*env.dance*(.55+.58*kick);
        a[i===1?0:2]+=env.dance*Math.sin(clock*.51+i*2.7)*.64;
        a[1]+=env.dance*(.22+.56*env.snare)*Math.sin(clock*.83+i*3.1);
      }
      let aim=center.slice();
      if(i===2) aim=blend(aim,[2.43,1.35,2.52],rig*(1-city)*(.42-.27*morph));
      if(i>2) {
        aim[0]+=Math.sin(i*2.399)*(.48*city+.78*peel);
        aim[2]+=Math.cos(i*2.399)*(.45*city+.72*peel);
        aim[1]-=.33+.76*colour;
      }
      if(i===0) {
        aim=blend(aim,[0,2.19,3.90],env.rail);
        aim=blend(aim,[0,2.15,4.1],env.stair);
        aim=blend(aim,[.94,.26,4.17],night);
        aim=blend(aim,[2.52,2.56,2.62],nave);
      }
      if(i===1) aim=blend(aim,[4.05,2.06,0],env.rail);
      if(i<stairWave.length) {
        const waveRig=smooth((at-279)/9)*(1-smooth((at-331)/15));
        aim=blend(aim,i===0?blend([0,2.15,4.1],[.12,1.63,4.52],smooth((at-292)/12)):
          [1.44+.27*Math.sin(i),1.52,3.48+.38*Math.cos(i*.91)],waveRig);
      }
      const f=unit(minus(aim,a));
      const entry=i===0?.12+.88*smooth(at/7):i<3?cut[i-1]:0;
      const gel=i===2?0:i<5?1:0;
      const cityGain=i===0?1:i===1?mix(.20,.99,env.bridge):i===2?.29:i<6?.09:0;
      const screenGain=i===0?1:i<=4?.67:i<=6?.35:0;
      const stairGain=i===0?1:i===2?.11:0;
      const waveAge=at-288-i*.83;
      const wave=i<8?smooth((waveAge+.06)/.40):0;
      const surge=i<8&&waveAge>=0?Math.exp(-waveAge*2.7):0;
      const cityWave=i>1&&i<8?smooth((at-96-(i-2)*.62)/.54)*(1-smooth((at-102)/6)):0;
      const fadeBeat=328+(7-i)*4;
      const dead=i===0?0:smooth((at-fadeBeat)/1.95);
      const filament=1.0-dead+.095*Math.sin(dead*Math.PI)*Math.sin(clock*116.+i*2.);
      const base=i===0?entry:mix(entry,gel,colour);
      let gain=mix(base,cityGain+.15*cityWave,env.cityLight);
      gain=mix(gain,screenGain,panel);
      gain=mix(gain,stairGain,env.stair);
      const waves=smooth((at-288)/1.4);
      const secondary=(.14+.43*surge+.19*smooth((at-301)/7));
      gain=mix(gain,wave*(i===0?1.19:secondary),waves);
      const blink=Math.sin(clamp(i===0?entry:i<3?cut[i-1]:wave)*Math.PI)+.20*Math.sin(cityWave*Math.PI)+.42*surge;
      const flash=blink*(.55+.37*Math.sin(clock*79.+i*17.));
      const strength=(Math.max(i===0?nave*.92:0,gain)+flash*.43)*Math.max(0,filament)*
        (.79+.23*kick+.47*env.flash)*(1.-night*(i===0?.26:0.));
      const fixedAnchor=i<3?blend([[10.20,5.04,.22],[.22,5.01,10.20],[3.22,9.95,2.56]][i],anchors[i],rig):anchors[i];
      let end=blend(fixedAnchor,rail[i],Math.max(env.rail,env.stair));
      if(i===3||i===4) end=blend(end,[a[0]+.39,a[1]+1.7,a[2]-.28],colour);
      if(i<stairWave.length) {
        const rig=smooth((at-279)/9)*(1-smooth((at-331)/15));
        end=blend(end,[a[0]+.39,a[1]+1.46,a[2]+.32*Math.cos(i)],rig);
      }
      end=blend(end,[a[0]+1.20,a[1]+1.43,a[2]+.14],night*(i===0?1:.80));
      if(i===0) end=blend(end,[a[0]+1.65,a[1]+1.50,a[2]-.26],night);
      const joint=blend(a,end,.56);
      joint[1]+=(i===2?.37:.25)*(1-night*.43)*(1-.9*env.rail);
      joint[0]+=.16*env.rail*Math.sin(1.7*i+.5);
      src.push(...a,strength);
      axes.push(...f,i===2?.76:i===0&&env.rail>.4?.83:.70);
      pins.push(...joint);
      arm.push(...end);
      if(i<3) {
        designs.push(...designed,0);
        const axis=[0,2,1][i], k=(designed[axis]-center[axis])/designed[axis];
        const point=designed.map((n,j)=>n+(center[j]-n)/k);
        const x=i===0?point[2]:i===1?point[0]:(point[0]-point[2])*Math.SQRT1_2;
        const y=i===2?(-point[0]-point[2])*Math.SQRT1_2:point[1];
        const [dx,dy,rx,ry]=[[-.044,.386,.81,.90],[.036,-.096,.81,.61],[-.206,-.019,1.27,.80]][i];
        cone.push(x+dx/k,y+dy/k,k/rx,k/ry);
      }
    }
    const dual=projectionBasis(center,[designs.slice(0,3),designs.slice(4,7),designs.slice(8,11)]).flat();
    return { center,count,src,axes,pins,arm,cone,dual,cut,designs };
  }

  (EpochViz._paradoxActs = EpochViz._paradoxActs || {}).act6 = {
    navePrintFS,
    create(ctx) {
      const G=ctx.gl, gl=G.gl;
      function program(src, vertex) {
        const p=vertex?G.createProgram(vertex,src):G.createFullscreenProgram(src), u={};
        for(let i=0;i<gl.getProgramParameter(p,gl.ACTIVE_UNIFORMS);i++) {
          const { name }=gl.getActiveUniform(p,i);
          u[name.replace(/\[0\]$/,'')]=gl.getUniformLocation(p,name);
        }
        return {p,u};
      }
      // Compile lazily because Settings creates tiles for all designs and most journeys begin at I.
      let shadow, scene, haze, present, display, maps, material, volume, image;
      let mesh, geometry, piecesTex, fieldTex, vao;
      const depths=new Map();
      function texture(w,h,internal,format,type,data,filter) {
        const tex=G.createTexture();
        gl.bindTexture(gl.TEXTURE_2D,tex);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,filter);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,filter);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);
        gl.texImage2D(gl.TEXTURE_2D,0,internal,w,h,0,format,type,data);
        return tex;
      }
      function meshInit() {
        mesh=program(meshFS,meshVS);
        geometry=paperMesh();
        piecesTex=texture(geometry.stride,geometry.city+geometry.stairs,gl.RGBA32F,gl.RGBA,gl.FLOAT,geometry.data,gl.NEAREST);
        vao=G.createVertexArray();
      }
      function depthBuffer(target, enabled) {
        let d=depths.get(target);
        if(!d&&!enabled) return;
        if(!d) {
          d={ buffer:G.createRenderbuffer(), w:0, h:0 };
          depths.set(target,d);
        }
        if(!enabled) {
          gl.framebufferRenderbuffer(gl.FRAMEBUFFER,gl.DEPTH_ATTACHMENT,gl.RENDERBUFFER,null);
          return;
        }
        if(d.w!==target.width || d.h!==target.height) {
          d.w=target.width; d.h=target.height;
          gl.bindRenderbuffer(gl.RENDERBUFFER,d.buffer);
          gl.renderbufferStorage(gl.RENDERBUFFER,gl.DEPTH_COMPONENT24,d.w,d.h);
        }
        gl.framebufferRenderbuffer(gl.FRAMEBUFFER,gl.DEPTH_ATTACHMENT,gl.RENDERBUFFER,d.buffer);
        gl.enable(gl.DEPTH_TEST);
        gl.depthRange(0,1); gl.depthMask(true); gl.depthFunc(gl.ALWAYS);
      }
      function init() {
        shadow=program(shadowFS); scene=program(sceneFS); haze=program(hazeFS);
        present=program(presentFS); display=program(displayFS);
        maps=G.createTarget(2,2,{type:'byte'}); material=G.createTarget(2,2,{type:'byte'});
        volume=G.createTarget(2,2,{type:'byte'}); image=G.createTarget(2,2,{type:'byte'});
        fieldTex=texture(...fieldSize,gl.RGBA8,gl.RGBA,gl.UNSIGNED_BYTE,drawingField(),gl.LINEAR);
      }
      function bind(tex,slot,location) {
        gl.activeTexture(gl.TEXTURE0+slot);
        gl.bindTexture(gl.TEXTURE_2D,tex);
        gl.uniform1i(location,slot);
      }
      const reviewHash = new URLSearchParams(location.hash.slice(1));
      const fixed = new URLSearchParams(location.search).get('shots')==='1' && reviewHash.has('t');
      const review = Number(reviewHash.get('acts'));
      function duration(home) { return fixed ? (review>0 ? Math.max(4,review) : home?128:72) : home?480:360; }
      let W=2,H=2,beat=0,posed=null,previous=-1;
      let kick=0,snare=0,hats=0,energy=0,growth=.27,barPhase=0,score=scoreClock();
      const trace=[];
      return {
        resize(w,h) { W=w; H=h; },
        pose(spec) { posed=spec; },
        trace() { return trace.slice(); },
        get stats() { return { act:6, beat:+beat.toFixed(2), chapter:chapters[Math.max(0,previous)], setPieces:score.fired.slice() }; },
        isMorphing() { return false; },
        isReadyForExit() { return true; },
        prepareHandoff(kind,role) {
          if(role==='in') {
            beat=0; previous=-1; posed=null; kick=0; snare=0; hats=0; energy=0; growth=.27; barPhase=0;
            score=scoreClock(); trace.length=0;
          }
        },
        frame(audio,t,dt,opts={}) {
          if(!shadow) init();
          const w=opts.outW||W,h=opts.outH||H,quality=ctx.quality||'full',home=ctx.mode==='home';
          const length=opts.durationBeats||duration(home);
          const handoff=opts.handoff;
          let scored=cue(beat,length);
          if(!posed && !handoff) {
            const last=beat;
            beat+=dt*(audio.bpm>0?Math.max(60,Math.min(190,audio.bpm)):opts.durationBeats?100:120)/60;
            const onBar=opts.barEdge??(audio.bpm>0 ? audio.barPhase<barPhase-.5 : Math.floor(beat/4)>Math.floor(last/4));
            barPhase=audio.barPhase||0;
            scored=cue(score.advance(beat,length,audio.drop,onBar),360);
          }
          const index=posed ? Math.max(0,chapters.indexOf(posed.a)) : scored.index;
          const p=posed ? clamp(posed.p ?? (posed.at==null?.55:posed.at/16)) : scored.progress;
          let at=mix(boundaries[index],boundaries[index+1],p);
          if(!posed && !handoff && previous!==index) {
            if(trace.length) trace.at(-1).end=+t.toFixed(2);
            trace.push({t:+t.toFixed(2),end:-1,kind:'shadow-cue',a:chapters[previous]||chapters[index],b:chapters[index],held:false,beats:length*(boundaries[index+1]-boundaries[index])/360});
            if(trace.length>32) trace.shift();
            previous=index;
          }
          if(posed || (handoff && fixed)) {
            growth=audio.section==='drop'?1:audio.section==='build'?.62:.25;
            kick=.22+.51*growth; snare=growth*.60; hats=growth*.81; energy=.20+.58*growth;
          } else {
            kick=audio.kick?.hit?audio.kick.strength:kick*Math.exp(-dt*5.2);
            snare=audio.snare?.hit?audio.snare.strength:snare*Math.exp(-dt*6.2);
            hats=audio.hat?.hit?audio.hat.strength:hats*Math.exp(-dt*4.8);
            energy=mix(energy,.76*(audio.bass||0)+.24*(audio.level||0),1-Math.exp(-dt*2.0));
            growth=mix(growth,audio.section==='drop'?1:audio.section==='build'?.62:.25,1-Math.exp(-dt*1.6));
          }
          let clock=posed ? (posed.at ?? at*.5) : beat*.5;
          let morph=smooth((at-64)/19)*(1-smooth((at-151)/10));
          const city=smooth((at-76)/13)*(1-smooth((at-151)/9));
          const bridge=smooth((at-137)/8);
          const loose=1-smooth((at-89)/7);
          const crack=smooth((at-76)/16);
          const staircase=smooth((at-232)/10)*(1-smooth((at-305)/6));
          const paperPeel=smooth((at-289.6)/16.4);
          let colour=smooth((at-155)/9)*(1-smooth((at-202)/10));
          let night=smooth((at-329)/19);
          let peel=smooth((at-295)/12)*(1-smooth((at-329)/15));
          let light=.22+.78*smooth((at-2)/18);
          let [eye,aim,lens]=shot(index,p);
          let nave=0, print=0, gather=0, reveal=1, back=eye[0]<0?1:0;
          let shatter=smooth((at-303)/17);
          const panel=handoff?0:smooth((at-185)/25)*(1-smooth((at-232)/12));
          const phase=(at/16)%1;
          const swing=smooth((at-54)/6)*(1-smooth((at-91)/5));
          const dance=handoff?0:Math.pow(Math.sin(Math.PI*phase),2)*swing;
          const penFront=(age)=>smooth((age+.20)/1.72);
          const flare=(cueBeat)=>Math.exp(-Math.max(0,at-cueBeat)*1.12)*smooth((at-cueBeat+.035)/.035);
          const flash=handoff?0:Math.max(flare(96),flare(288));
          if(handoff?.kind==='5to6') {
            const hp=handoff.p;
            const pull=smooth((hp-.50)/.24), orbit=smooth((hp-.70)/.28);
            reveal=smooth((hp-.704)/.17);
            nave=1-smooth((hp-.884)/.116);
            print=1-smooth((hp-.48)/.21);
            gather=smooth((hp-.39)/.27);
            const head=shot(0,0);
            eye=blend([2.89+2.08*pull,2.13,4.13],head[0],orbit);
            aim=blend([0,2.13,4.13],head[1],orbit);
            lens=mix(.98,head[2],orbit);
            at=0; clock=0; morph=0; colour=0; night=0; peel=0; shatter=0; light=.73-.56*orbit; back=0;
          } else if(handoff?.kind==='6to1') {
            const hp=handoff.p;
            [eye,aim,lens]=shot(7,1);
            eye=blend(eye,[8.41,3.60,8.42],smooth(hp));
            at=360; clock=180+hp*2.; morph=0; colour=0; night=1; peel=0; shatter=1; light=1; back=0;
          }
          const forward=unit(minus(aim,eye)), right=unit(cross(forward,[0,1,0])), up=cross(right,forward);
          const meshes=!handoff&&(city>.001||staircase>.001);
          if(meshes&&!mesh) meshInit();
          const env={ rail:handoff?0:Math.max(smooth((at-76)/18)*(1-smooth((at-153)/9)),
            smooth((at-190)/23),panel), stair:handoff?0:smooth((at-230)/10)*(1-smooth((at-292)/9)),
            cityLight:handoff?0:smooth((at-74)/20)*(1-smooth((at-157)/7)), bridge, dance, flash, snare };
          const dyn=layout(at,clock,morph,handoff?0:city,colour,night,peel,nave,growth,kick,panel,env);
          // Fit the whole shade whenever it is near the edge of the moving view.
          const dot=(a,b)=>a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
          const fixtures=Array.from({length:9},(_,i)=>{
            const lamp=dyn.src.slice(i*4,i*4+3), f=dyn.axes.slice(i*4,i*4+3);
            const offset=minus(lamp.map((n,j)=>n-f[j]*.32),eye);
            const z=dot(offset,forward);
            if(z<.35) return 0;
            const margin=.5-Math.max(Math.abs(dot(offset,right)*h/w),Math.abs(dot(offset,up)))*lens/z;
            const size=city>.04||staircase>.04?.83:i>2?.94:1.09;
            return size*smooth(margin/(.54*size*lens/z));
          });
          const beatUnit=posed?at:beat;
          const stepAt=(beatUnit+20*Math.ceil(length/20))%20;
          const item=Math.floor(stepAt), hop=stepAt-item;
          let ball=[0,-10,0];
          if(!handoff&&at>239&&at<329) {
            if(!geometry) meshInit();
            const steps=geometry.steps;
            const next=steps[(item+1)%steps.length], step=steps[item];
            const q=blend(step.center,next.center,smooth(hop));
            const depth=mix(step.depth,next.depth,smooth(hop));
            ball=alongRay(stairLamp,[q[0],q[1]+.22*Math.sin(hop*Math.PI)+.104],depth);
            const solid=blend(stairDestination(item),stairDestination((item+1)%20),smooth(hop));
            solid[1]+=.092+.14*Math.sin(hop*Math.PI);
            const release=smooth((paperPeel-step.seed*.26)/.71);
            ball=blend(ball,solid,release);
            ball[0]+=.39*Math.sin(release*Math.PI);
          }
          const budget=sizeByQuality[quality]||sizeByQuality.full;
          const large=w*h>3.2e6;
          const busy=city>.005&&colour<.998&&panel<.80;
          // Keep the paper and its cast at one resolution as its edge turns past the lens.
          const screenMove=(!handoff&&index===5)||(index===6&&at<254);
          const assembly=screenMove&&panel>.005&&panel<.80&&shatter<.985;
          const mixingGels=index===4&&colour<.998;
          const floorView=index===1?smooth((p-.74)/.07)*(1-smooth((p-.87)/.09)):0;
          const uhdWidth=screenMove?1152:mixingGels?1184:busy?1512:
            index===2?1344:index===4?1344:index===6?1280:mix(1264,1104,floorView);
          const width=Math.max(2,Math.round(Math.min(w,budget,large?uhdWidth:budget)));
          const height=Math.max(2,Math.round(h*width/w));
          const atlas=Math.min(atlasByQuality[quality]||atlasByQuality.full,large?(screenMove?192:mixingGels?150:busy?224:index===2?208:188):272);
          const resolveW=Math.min(w,large?(index===2||busy?1760:1568):1920), resolveH=Math.max(2,Math.round(h*resolveW/w));
          const buffered=resolveW<w;
          maps.resize(atlas*3,atlas*3); material.resize(width,height);
          volume.resize(Math.ceil(width/3),Math.ceil(height/3));
          if(buffered) image.resize(resolveW,resolveH);
          const base=[.976,.940,.853], red=[.775,.257,.142];
          const pal=ctx.palette;
          const paper=pal.id==='dot'?base:blend(base,pal.rgb[2].map(n=>n/255),.17);
          const ink=pal.id==='dot'?red:blend(red,pal.rgb[0].map(n=>n/255),.30);
          const gain=(ctx.intensity||1)*(home?.66:1);
          gl.disable(gl.DEPTH_TEST); gl.disable(gl.BLEND); gl.disable(gl.CULL_FACE); gl.disable(gl.SCISSOR_TEST);
          gl.colorMask(true,true,true,true);
          function use(prog) {
            gl.useProgram(prog.p);
            const u=prog.u;
            gl.uniform4fv(u.uLamp,dyn.src); gl.uniform4fv(u.uAim,dyn.axes);
            gl.uniform3fv(u.uJoint,dyn.pins); gl.uniform3fv(u.uAnchor,dyn.arm); gl.uniform1fv(u.uFixture,fixtures);
            gl.uniform4fv(u.uConeA,dyn.cone); gl.uniform4fv(u.uDual,dyn.dual); gl.uniform4fv(u.uDesign,dyn.designs); gl.uniform3fv(u.uCenter,dyn.center);
            gl.uniform2fv(u.uCut,dyn.cut);
            gl.uniform4f(u.uStage,morph,handoff?0:city,colour,light);
            gl.uniform4f(u.uSet,handoff?0:city,bridge,loose<.0001?1:0,handoff?0:staircase);
            gl.uniform3fv(u.uBall,ball); gl.uniform1i(u.uMeshDepth,meshes?1:0);
            gl.uniform1f(u.uDance,dance); gl.uniform1f(u.uFlash,flash);
            gl.uniform1f(u.uDraw,handoff?1:index===0?penFront(at):index===3?penFront(at-96):index===6&&at>=288?penFront(at-288):1);
            gl.uniform1f(u.uWet,index===3?smooth((at-95.6)/4.):index===6&&at>=288?smooth((at-288)/4.):1);
            gl.uniform1f(u.uStairRelease,handoff?0:paperPeel);
            bind(fieldTex,2,u.uCityField);
            gl.uniform4f(u.uMusic,kick*gain,snare*gain,hats*gain,energy*gain);
            gl.uniform1f(u.uClock,posed?clock:t); gl.uniform1f(u.uNight,night); gl.uniform1f(u.uPeel,peel);
            gl.uniform1f(u.uNave,nave); gl.uniform1f(u.uBack,back); gl.uniform1f(u.uPanel,panel); gl.uniform1f(u.uShatter,shatter); gl.uniform1i(u.uCount,dyn.count);
            gl.uniform3fv(u.uEye,eye); gl.uniform3fv(u.uForward,forward);
            gl.uniform3fv(u.uRight,right); gl.uniform3fv(u.uUp,up);
            gl.uniform2f(u.uRes,w,h); gl.uniform1f(u.uLens,lens);
          }
          // Uniforms pruned by one of the shared passes use WebGL's no-op null locations.
          for(const prog of [shadow,scene,haze]) for(const key of [
            'uLamp','uAim','uJoint','uAnchor','uFixture','uConeA','uDual','uDesign','uCenter','uCut','uStage','uMusic','uClock','uNight','uPeel','uNave','uBack',
            'uSet','uBall','uMeshDepth','uDance','uFlash','uDraw','uWet','uStairRelease','uCityField',
            'uPanel','uShatter','uCount','uEye','uForward','uRight','uUp','uRes','uLens',
          ]) prog.u[key] ??= null;
          function drawMesh(castPass, origin, facing, r, upAxis, sx, sy, key) {
            const u=mesh.u;
            gl.useProgram(mesh.p);
            bind(piecesTex,3,u.uPieces); bind(fieldTex,2,u.uCityField);
            gl.uniform3fv(u.uEye,origin); gl.uniform3fv(u.uForward,facing);
            gl.uniform3fv(u.uRight,r); gl.uniform3fv(u.uUp,upAxis);
            gl.uniform2f(u.uScale,sx,sy);
            gl.uniform4f(u.uPaperMove,loose,bridge,crack,paperPeel);
            gl.uniform1f(u.uClock,clock); gl.uniform1f(u.uKick,kick); gl.uniform1f(u.uFlash,flash);
            gl.uniform3fv(u.uLight,key); gl.uniform3fv(u.uPaper,paper); gl.uniform3fv(u.uWash,ink);
            gl.uniform1i(u.uCastPass,castPass); gl.uniform1i(u.uCorners,geometry.vertices);
            gl.bindVertexArray(vao);
            gl.depthFunc(gl.LESS);
            if(city>.001) {
              gl.uniform1i(u.uOffset,0);
              gl.drawArraysInstanced(gl.TRIANGLE_FAN,0,geometry.vertices,geometry.city);
            }
            if(staircase>.001) {
              gl.uniform1i(u.uOffset,geometry.city);
              gl.drawArraysInstanced(gl.TRIANGLE_FAN,0,geometry.vertices,geometry.stairs);
            }
            gl.bindVertexArray(null);
          }
          const casts=ctx.settings?.shadows!==false;
          const classicCasts=!handoff&&index<2&&dance<.00001&&(dyn.cut[0]<.001||dyn.cut[1]>.999);
          const analytical=classicCasts||(colour>.998&&panel<.005&&!meshes)||nave>.999;
          if(casts&&!analytical) {
            maps.bind(); depthBuffer(maps,meshes); use(shadow); G.drawFullscreen();
            if(meshes) for(let i=0;i<dyn.count;i++) {
              if(dyn.src[i*4+3]<.003) continue;
              const origin=dyn.src.slice(i*4,i*4+3), f=dyn.axes.slice(i*4,i*4+3);
              const r=unit(cross(f,[0,1,.005]));
              const zoom=1/dyn.axes[i*4+3];
              gl.viewport(i%3*atlas,Math.floor(i/3)*atlas,atlas,atlas);
              drawMesh(1,origin,f,r,cross(r,f),zoom,zoom,origin);
            }
            gl.disable(gl.DEPTH_TEST);
          }
          material.bind(); depthBuffer(material,meshes); use(scene);
          bind(maps.texture,0,scene.u.uMaps);
          const plate=handoff?.source;
          bind(plate||maps.texture,1,scene.u.uNavePrint);
          gl.uniform1i(scene.u.uHasPrint,plate?1:0);
          gl.uniform1f(scene.u.uPrint,print); gl.uniform1f(scene.u.uGather,gather); gl.uniform1f(scene.u.uReveal,reveal);
          gl.uniform1f(scene.u.uMapSize,atlas);
          gl.uniform1f(scene.u.uStrokeScale,large?height/864:h/1080);
          gl.uniform3fv(scene.u.uPaper,paper); gl.uniform3fv(scene.u.uWash,ink);
          gl.uniform1i(scene.u.uCast,casts?1:0);
          gl.uniform1i(scene.u.uSteps,quality==='tile'?39:quality==='mini'?47:large&&assembly?34:large&&busy?43:large?59:68);
          G.drawFullscreen();
          if(meshes) drawMesh(0,eye,forward,right,up,2*lens*h/w,2*lens,dyn.src.slice(0,3));
          gl.disable(gl.DEPTH_TEST);
          volume.bind(); use(haze); bind(material.texture,0,haze.u.uScene); G.drawFullscreen();
          gl.bindFramebuffer(gl.FRAMEBUFFER,buffered?image.fbo:opts.outFbo||null);
          gl.viewport(0,0,resolveW,resolveH);
          gl.useProgram(present.p);
          bind(material.texture,0,present.u.uScene); bind(volume.texture,1,present.u.uHaze);
          gl.uniform2f(present.u.uTexel,1/volume.width,1/volume.height);
          const focus=index===6&&!handoff?smooth((p-.35)/.20)*(1-smooth((p-.81)/.19)):0;
          gl.uniform1f(present.u.uFocusMix,focus);
          gl.uniform1f(present.u.uFocus,focus>0?Math.hypot(...minus(eye,[1.44,1.18,3.76])):0);
          gl.uniform1f(present.u.uClock,clock); gl.uniform1f(present.u.uDust,(.22+hats*.65+night*.62)*gain);
          G.drawFullscreen();
          if(buffered) {
            gl.bindFramebuffer(gl.FRAMEBUFFER,opts.outFbo||null);
            gl.viewport(0,0,w,h);
            gl.useProgram(display.p); bind(image.texture,0,display.u.uImage);
            G.drawFullscreen();
          }
        },
        dispose() {
          for(const target of [maps,material,volume,image]) target?.dispose();
          for(const prog of [shadow,scene,haze,present,display,mesh]) if(prog) gl.deleteProgram(prog.p);
          for(const d of depths.values()) gl.deleteRenderbuffer(d.buffer);
          if(vao) gl.deleteVertexArray(vao);
          if(fieldTex) gl.deleteTexture(fieldTex);
          if(piecesTex) gl.deleteTexture(piecesTex);
        },
      };
    },
  };
})();
