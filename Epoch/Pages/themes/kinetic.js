/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Kinetic v5's approved five sculptures and shaders, driven exclusively by the theme host.
(() => {
'use strict';
window.EpochDesigns.kinetic = () => {
  let gpu, gl, canvas, floor, program, vao, buffer, uniforms = {}, light = false, reduced = false, shape = 1;
  let w = 1, h = 1, fieldWidth = 1, fieldHeight = 1, from = [], to = [], animation = null, hand = { x: 0, y: 0, strength: 0 };
  const COLS = 160, ROWS = 80, COUNT = COLS * ROWS, data = new Float32Array(COUNT * 12), poses = new Float32Array(COUNT * 4), pose = new Float64Array(4);
  function shapePose(id,u,v,time,out) {
    let x,y,z;const breath=Math.sin(time*.32+u*1.4+v*.8)*.0015;
    if(id===1) { x=u*.50+v*v*.025;y=-.172*u*u-.035*u+.103*v+.048*u*v+.032*v*v+breath;z=.16*v+.055*u*u-.025; }
    else if(id===2) { x=u*.50+v*v*.018;y=.095*v+Math.sin(u*4.2+v*1.6-time*.23)*.056+Math.sin(u*2.8-v*3.5+time*.19)*.043+breath;z=.19*v+.024*Math.cos(u*3.+time*.16); }
    else if(id===3) {
      const a=(u+1)*Math.PI,strip=v*.13,r=.29+strip*Math.cos(a*.5);
      x=r*Math.cos(a);y=strip*Math.sin(a*.5);z=r*Math.sin(a);
      const turn=.26+time*.065,c=Math.cos(turn),sn=Math.sin(turn),xx=x*c-z*sn;
      z=x*sn+z*c;x=xx;const yy=y*.8660254-z*.5;z=y*.5+z*.8660254;y=yy-.015;
      const scale=Math.min(1,h/fieldWidth*1.85);x*=scale;y*=scale;z*=scale;
    } else if(id===4) {
      const a=(u+.2625)*Math.PI+Math.PI*.5+time*.065,r=Math.min(.235,h/fieldWidth*.245),ring=Math.sqrt(Math.max(0,1-v*v));
      x=Math.cos(a)*ring*r;y=v*r-.025;z=Math.sin(a)*ring*r;
    } else {
      const dx=(u+.2625)*.50,dz=(v-.125)*.23,d=Math.hypot(dx,dz);
      x=u*.50;y=.085*v+Math.cos(d*43-time*.68)*.025*Math.exp(-d*1.5)-.014*Math.exp(-d*d*120)+breath;z=.23*v;
    }
    out[0]=x*.995-z*.10;out[1]=y;out[2]=x*.10+z*.995;out[3]=id===3||id===4?0:1;
  }
  const vertex=`#version 300 es
    precision highp float;
    layout(location=0) in vec4 aGrid;
    layout(location=1) in vec4 aA;
    layout(location=2) in vec4 aB;
    layout(location=3) in vec4 aPose;
    uniform vec2 uViewport,uField,uOrigin;
    uniform vec4 uGridA,uGridB;
    uniform float uTime,uPhase,uReveal,uPass,uFromB,uToB,uTick;
    uniform int uMode,uShape;
    uniform float uMorph,uMorphing;
    uniform vec4 uHand;
    uniform vec3 uClick;
    uniform vec2 uHandMotion;
    out vec2 vLocal;
    out float vLuma,vMask,vDot,vSettle,vBlur,vAlpha,vAO,vWire,vTouch;
    const vec2 SOURCE=vec2(-.2625,.125);
    float E(float x) { x=clamp(x,0.,1.); return x*x*x*(x*(x*6.-15.)+10.); }
    float spring(float x) { x=clamp(x,0.,1.); return (1.-(1.+8.*x)*exp(-8.*x))/.996980836; }
    vec4 shapePose(int id,vec2 uv,float time) {
      float u=uv.x,v=uv.y;
      float breath=sin(time*.32+u*1.4+v*.8)*.0015;
      vec3 p;
      if(id==1) p=vec3(u*.50+v*v*.025,-.172*u*u-.035*u+.103*v+.048*u*v+.032*v*v+breath,.16*v+.055*u*u-.025);
      else if(id==2) p=vec3(u*.50+v*v*.018,.095*v+sin(u*4.2+v*1.6-time*.23)*.056+sin(u*2.8-v*3.5+time*.19)*.043+breath,.19*v+.024*cos(u*3.+time*.16));
      else if(id==3) {
        float a=(u+1.)*3.14159265,strip=v*.13,r=.29+strip*cos(a*.5);
        p=vec3(r*cos(a),strip*sin(a*.5),r*sin(a));
        float turn=.26+time*.065,c=cos(turn),s=sin(turn);
        p.xz=vec2(p.x*c-p.z*s,p.x*s+p.z*c);
        p.yz=vec2(p.y*.8660254-p.z*.5,p.y*.5+p.z*.8660254);
        p.y-=.015;p*=min(1.,uViewport.y/uField.x*1.85);
      } else if(id==4) {
        float a=(u+.2625)*3.14159265+1.57079633+time*.065;
        float r=min(.235,uViewport.y/uField.x*.245),ring=sqrt(max(0.,1.-v*v));
        p=vec3(cos(a)*ring*r,v*r-.025,sin(a)*ring*r);
      } else {
        float d=length(vec2((u+.2625)*.50,(v-.125)*.23));
        p=vec3(u*.50,.085*v+cos(d*43.-time*.68)*.025*exp(-d*1.5)-.014*exp(-d*d*120.)+breath,.23*v);
      }
      return vec4(p.x*.995-p.z*.10,p.y,p.x*.10+p.z*.995,id==3||id==4?0.:1.);
    }
    void main() {
      vec2 uv=aGrid.xy, nUV=uv*.5+.5;
      vec2 parent=(floor(nUV*vec2(80.,40.))+.5)/vec2(80.,40.)*2.-1.;
      float row=(parent.y+1.)*.5, column=(parent.x+1.)*.5;
      float distanceFromDot=length((parent-SOURCE)*vec2(1.,.74));
      float ripple=uTick<2.4 ? sin((distanceFromDot-uTick*.72)*22.)*exp(-pow((distanceFromDot-uTick*.72)*5.8,2.))*exp(-uTick*2.2)*.007 : 0.;
      vec4 pose=shapePose(uShape,parent,uTime);
      float morph=E((uMorph-.04-distanceFromDot*.16-(parent.y+1.)*.025)/.87);
      if(uMorphing>.5) {
        pose=mix(aPose,pose,morph);
        float arch=sin(morph*3.14159265);
        pose.y-=arch*.038;
        pose.z+=arch*.065*sin(parent.x*2.4+parent.y*1.2);
      }
      float py=(pose.y+ripple)*uField.x,rx=pose.x*uField.x,z=pose.z*uField.x;
      float perspective=uViewport.x*1.45/(uViewport.x*1.45-z);
      vec2 rest=vec2(uViewport.x*.540,uViewport.y*.665)+vec2(rx,py)*perspective;
      vec2 handDelta=(rest-uHand.xy)/uHand.z;
      float handFalloff=1.-smoothstep(0.,1.,length(handDelta));
      float touch=handFalloff*handFalloff*uHand.w;
      vec2 handOffset=(handDelta*10.+vec2(0.,-12.)+uHandMotion*2.5)*touch;
      float clickWave=0.;
      if(uClick.z<1.35) {
        vec2 clickDelta=(rest-uClick.xy)/uHand.z;
        float d=length(clickDelta),front=uClick.z*2.;
        float ring=1.-smoothstep(0.,.32,abs(d-front));
        clickWave=sin((d-front)*9.)*ring*exp(-uClick.z*3.)*(1.-smoothstep(.8,2.5,d));
        handOffset+=(clickDelta/max(d,.15)*2.5+vec2(0.,-4.))*clickWave;
      }
      rest+=handOffset;
      vec4 ga=mix(uGridA,uGridB,uFromB),gb=mix(uGridA,uGridB,uToB);
      vec2 wallA=ga.xy+nUV*ga.zw,wallB=gb.xy+nUV*gb.zw;
      vec2 wall=wallB,center=rest;
      vec4 sampleA=mix(aA,aB,uFromB),sampleB=mix(aA,aB,uToB),sampleValue=sampleB;
      float settle=0.,alpha=1.,pulse=0.,child=0.,visibility=1.,depth=z;
      float phase=uPhase;
      if(uMode==1) {
        float local=E((phase-.16-row*.30)/.50);
        center.y=mix(-uViewport.y*.18-row*uViewport.y*.45,rest.y,local);
        alpha=smoothstep(0.,.06,phase-.16-row*.30);
        if(aA.z>.5) { center=rest; alpha=E((phase-.025)/.12); }
      } else if(uMode==2) {
        float arrival=.12+distanceFromDot*.185;
        settle=spring((phase-arrival)/.46);
        pulse=exp(-pow((phase-arrival)/.065,2.))*(1.-settle);
        center=mix(rest,wallB,settle);
        center.y-=pulse*uField.x*.040;
        center.y+=aA.z*(smoothstep(.025,.18,phase)*(1.-smoothstep(.20,.49,phase)))*uField.x*.065;
      } else if(uMode==3) {
        float loosen=E((phase-.12-(1.-row)*.16)/.46);
        settle=1.-loosen; wall=wallA; sampleValue=sampleA;
        center=mix(rest,wallA,settle);
        center.y-=sin(loosen*3.14159265)*uField.x*.025;
      } else if(uMode==4) {
        float morph=E((phase-.16-column*.40)/.25);
        float crest=sin(morph*3.14159265);
        settle=1.-crest*.92;
        sampleValue=mix(sampleA,sampleB,morph);
        wall=mix(wallA,wallB,morph);
        // The sheet briefly remembers the selected sculpture as A folds into B.
        center=mix(wall,rest,crest*.14)+vec2(crest*uField.x*.018,-crest*uField.x*.035);
        depth=crest*uField.x*.15;
        child=1.;
      } else if(uMode==5) {
        float descend=E((phase-.025-row*.19)/.46);
        float gather=E((phase-.22)/.52);
        vec2 rain=vec2(nUV.x*uViewport.x,-uViewport.y*.12-row*uViewport.y*.90);
        center=mix(mix(rain,rest,descend),wallB,gather);
        alpha=smoothstep(0.,.05,phase-.025-row*.19);
        settle=E((phase-.48)/.30); child=1.;
        depth=0.;
      } else if(uMode==6) {
        settle=uFromB<-.5?0.:1.; sampleValue=sampleA; wall=wallA;
        center=mix(rest,wallA,settle);
        float drop=E((phase-.045-(1.-row)*.055)/.24);
        center.y+=drop*(uViewport.y+uField.x*.48);
        center.x+=sin(drop*3.14159265)*uField.x*.008*(column-.5);
      }
      if(uMode!=4) depth=mix(z,sampleValue.x*18.,settle);
      float cell=min(mix(ga.z,gb.z,uMode==3?0.:1.)/160.,mix(ga.w,gb.w,uMode==3?0.:1.)/80.);
      float restRadius=uField.x/80.*.253*perspective;
      float reliefRadius=cell*mix(.16,.455,sampleValue.y);
      child=max(child,aGrid.z<.5?1.:smoothstep(.07,.48,settle));
      float radius=mix(restRadius,reliefRadius,settle)*child;
      if(uMode==5) radius=mix(cell*.40,reliefRadius,settle);
      float distanceToReveal=length(wall-uOrigin);
      float vanish=smoothstep(distanceToReveal-18.,distanceToReveal+4.,uReveal);
      radius*=1.-vanish;
      vAlpha=alpha; vWire=0.;
      vBlur=clamp((-z/uField.x+.06)*.45,0.,.08)*(1.-settle);
      vec2 local=vec2((gl_VertexID & 1)==0?-1.:1.,gl_VertexID<2?-1.:1.);
      vec2 screen=center+local*radius*1.35;
      vLocal=local*1.35;
      if(uPass>1.5) {
        float end=center.y-radius;
        screen=vec2(center.x+local.x*.32,mix(-20.,end,(local.y+1.)*.5));
        vWire=1.; vAlpha*=.075*(1.-settle)*child*(1.-vanish)*pose.w;
        if(uMode==4) vAlpha=0.;
      } else if(uPass>.5) {
        float floorY=uViewport.y*.84;
        screen.y=floorY+(floorY-screen.y)*.35;
        vAlpha*=.10*exp(-abs(floorY-center.y)/max(1.,uViewport.y*.18))*(1.-settle);
        vBlur=.28;
      }
      vLuma=sampleValue.x; vMask=sampleValue.y; vDot=aA.z;
      vSettle=settle; vAO=mix(.22,.08,settle);vTouch=(touch+abs(clickWave)*.12)*(1.-settle);
      gl_Position=vec4(screen.x/uViewport.x*2.-1.,1.-screen.y/uViewport.y*2.,-depth/(uViewport.x*3.),1.);
      if(radius<.035||vAlpha<.001) gl_Position=vec4(3.,3.,0.,1.);
    }`;

  const fragment = `#version 300 es
    precision highp float;
    in vec2 vLocal;
    in float vLuma, vMask, vDot, vSettle, vBlur, vAlpha, vAO, vTouch;
    uniform float uLight, uOpacity;
    in float vWire;
    out vec4 outColor;
    vec3 aces(vec3 c) { return clamp((c*(2.51*c+.03))/(c*(2.43*c+.59)+.14),0.,1.); }
    void main() {
      if (vWire > .5) { outColor=vec4(mix(vec3(.66),vec3(.20),uLight),vAlpha*uOpacity*mix(1.,.32*clamp(vLocal.y*.5+.5,0.,1.),uLight)); return; }
      float rr = dot(vLocal,vLocal);
      float aa = max(fwidth(rr)*.75,.001)+vBlur;
      float coverage = 1.-smoothstep(1.-aa,1.+aa,rr);
      if (coverage < .006) discard;
      vec3 n = vec3(vLocal.x,-vLocal.y,sqrt(max(.0001,1.-min(rr,1.))));
      n = normalize(n);
      vec3 r = reflect(vec3(0.,0.,-1.),n);
      // Two photographic softboxes and a dark horizon reflected in polished metal.
      float horizon = smoothstep(-.75,.9,r.y);
      vec3 environment = mix(vec3(.025,.029,.033),vec3(.24,.27,.29),horizon);
      environment *= 1.-.82*exp(-pow((r.y+.09)*7.5,2.));
      float boxA = exp(-pow(abs((r.x+.40)/.42),8.)-pow(abs((r.y-.43)/.24),8.));
      float boxB = exp(-pow(abs((r.x-.64)/.105),6.)-pow(abs((r.y-.18)/.56),8.));
      environment += vec3(2.7,2.68,2.58)*boxA + vec3(1.55,1.66,1.78)*boxB;
      environment += vec3(.11,.085,.056)*exp(-pow((r.y+.65)*3.,2.));
      float key = pow(max(dot(n,normalize(vec3(-.53,.69,1.2))),0.),110.);
      float fresnel = pow(1.-n.z,5.);
      float brush = sin(r.y*235.+r.x*17.)*.008;
      vec3 warm = mix(vec3(.91,.96,1.),vec3(1.,.95,.86),uLight);
      vec3 chrome = environment*warm*(.76+fresnel*.24);
      chrome += key*1.3 + fresnel*.12 + brush*(.2+boxA);
      // Neighbour occlusion darkens the contacting rims; the front remains reflective.
      chrome *= 1.-vAO*pow(1.-n.z,1.6)*(1.-n.y*.35);
      vec3 orange = vec3(1.,.115,.012)*(.48+environment*.85)+vec3(key*.45)+fresnel*vec3(.25,.045,.005);
      chrome+=vec3(.24)*vTouch*pow(max(n.z,0.),3.);
      vec3 material = mix(chrome,orange,vDot);
      material = pow(aces(material),vec3(1./2.2));
      float plate = mix(mix(.012,.14+.72*pow(vLuma,.66),vMask),mix(.50,.12+.77*vLuma,vMask),uLight);
      vec3 relief = vec3(plate)*warm + (material-.48)*mix(.19,.12,vMask);
      relief = mix(relief,material,vDot*.68);
      material = mix(material,relief,vSettle);
      outColor = vec4(clamp(material,0.,1.),coverage*vAlpha*uOpacity);
    }`;

  const ease = x => { x = Math.max(0, Math.min(1, x)); return x*x*x*(x*(x*6-15)+10); };
  function sample() {
    if (!gl) return;
    const a = EpochThemeGPU.ink(from, w, h, light), b = EpochThemeGPU.ink(to, w, h, light);
    const ac = a.getContext('2d').getImageData(0, 0, a.width, a.height), bc = b.getContext('2d').getImageData(0, 0, b.width, b.height);
    for (let row = 0; row < ROWS; row++) for (let col = 0; col < COLS; col++) {
      const k = (row * COLS + col) * 12, u = (col + .5) / COLS, v = (row + .5) / ROWS;
      data[k] = u * 2 - 1; data[k + 1] = v * 2 - 1; data[k + 2] = col % 2 + row % 2 * 2;
      data[k + 3] = ((Math.imul(row * COLS + col + 17, 1664525) + 1013904223) >>> 0) / 4294967296;
      for (const [image, offset] of [[ac, 4], [bc, 8]]) {
        const x=Math.min(image.width-1,Math.floor(u*image.width)), y=Math.min(image.height-1,Math.floor(v*image.height));
        let luma=0, alpha=0, maxLuma=0, minLuma=1;
        for (let dy=-1;dy<=1;dy++) for (let dx=-1;dx<=1;dx++) {
          const i=(Math.max(0,Math.min(image.height-1,y+dy))*image.width+Math.max(0,Math.min(image.width-1,x+dx)))*4;
          const a=image.data[i+3]/255, l=(image.data[i]*.2126+image.data[i+1]*.7152+image.data[i+2]*.0722)/255;
          luma+=l*a; alpha+=a; maxLuma=Math.max(maxLuma,l*a); minLuma=Math.min(minLuma,l);
        }
        const average=alpha ? luma/alpha : 0;
        data[k+offset]=light ? average*.65+minLuma*.35 : average*.55+maxLuma*.45;
        data[k+offset+1]=Math.min(1,alpha/9);
      }
      data[k + 6] = col === 58 && row === 44 ? 1 : 0; data[k + 10] = data[k + 6];
    }
    gl.bindBuffer(gl.ARRAY_BUFFER, buffer); gl.bufferData(gl.ARRAY_BUFFER, data, gl.DYNAMIC_DRAW);
  }
  return {
    mount(options) {
      canvas = options.canvas; shape = options.shape || 1;
      floor = document.createElement('div'); floor.className = 'dotted-kinetic-floor'; canvas.before(floor);
      gpu = EpochThemeGPU.device(canvas); gl = gpu.gl;
      program = gpu.program(vertex, fragment); gl.useProgram(program);
      vao = gpu.own('VertexArray', gl.createVertexArray()); gl.bindVertexArray(vao);
      buffer = gpu.own('Buffer', gl.createBuffer()); gl.bindBuffer(gl.ARRAY_BUFFER, buffer); gl.bufferData(gl.ARRAY_BUFFER, data, gl.DYNAMIC_DRAW);
      for (let i = 0; i < 3; i++) { gl.enableVertexAttribArray(i); gl.vertexAttribPointer(i, 4, gl.FLOAT, false, 48, i * 16); gl.vertexAttribDivisor(i, 1); }
      const pb = gpu.own('Buffer', gl.createBuffer()); gl.bindBuffer(gl.ARRAY_BUFFER, pb);
      for (let row = 0; row < ROWS; row++) for (let col = 0; col < COLS; col++) { shapePose(shape, (Math.floor(col / 2) + .5) / 80 * 2 - 1, (Math.floor(row / 2) + .5) / 40 * 2 - 1, 0, pose); poses.set(pose, (row * COLS + col) * 4); }
      gl.bufferData(gl.ARRAY_BUFFER, poses, gl.STATIC_DRAW); gl.enableVertexAttribArray(3); gl.vertexAttribPointer(3, 4, gl.FLOAT, false, 16, 0); gl.vertexAttribDivisor(3, 1);
      for (const name of ['uViewport','uField','uOrigin','uGridA','uGridB','uTime','uPhase','uReveal','uPass','uFromB','uToB','uTick','uMode','uLight','uOpacity','uShape','uMorph','uMorphing','uHand','uHandMotion','uClick']) uniforms[name] = gl.getUniformLocation(program, name);
      gl.enable(gl.BLEND); gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA); gl.enable(gl.DEPTH_TEST); gl.depthFunc(gl.LEQUAL);
    },
    resize(size) { w = size.width; h = size.height; fieldWidth = w < 700 ? w * 1.03 : Math.min(w * .75, 1900); fieldHeight = fieldWidth * .69; gl.viewport(0, 0, canvas.width, canvas.height); sample(); },
    theme(value) { const next = value === 'light'; if (floor) floor.dataset.look = value; if (next !== light) { light = next; sample(); } },
    moment(name, source, target, durations) { animation = { name, duration: durations[name] }; from = source.rects || []; to = target.rects || []; sample(); },
    reducedMotion(value) { reduced = value; },
    pointer(value) { hand = value; },
    frame(f) {
      gl.clearColor(0, 0, 0, 0); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
      gl.useProgram(program); gl.bindVertexArray(vao);
      let mode = !reduced && f.active ? ({ launch: 1, open: 2, home: 3, switch: 4, frompage: 5, topage: 6 }[animation?.name] || 0) : 0;
      if (animation?.name === 'frompage' && f.to === 'home' && mode) mode = 1;
      const p = f.t * (animation?.duration || 1), band = (a, b) => ease((p-a)/(b-a));
      let ground = f.art, reveal = -60;
      const rx = w*.365625, ry = h*.55625, max = Math.hypot(Math.max(rx,w-rx),Math.max(ry,h-ry))+45;
      if (mode) {
        ground = 0;
        if (mode===1) ground=band(.40,.95);
        if (mode===2) { ground=1-band(.18,.72); reveal=-60+band(1.12,1.44)*(max+60); }
        if (mode===3) { ground=band(.40,.80); reveal=-60+(1-band(0,.16))*(max+60); }
        if (mode===4) reveal=p<.17?-60+(1-band(0,.16))*(max+60):-60+band(.78,1)*(max+60);
        if (mode===5) reveal=-60+band(.89,1.16)*(max+60);
        if (mode===6 && f.from!=='home') reveal=-60+(1-band(0,.075))*(max+60);
      }
      floor.style.opacity = String(ground);
      gl.uniform2f(uniforms.uViewport, w, h); gl.uniform2f(uniforms.uField, fieldWidth, fieldHeight);
      gl.uniform4f(uniforms.uGridA, 0, 0, w, h); gl.uniform4f(uniforms.uGridB, 0, 0, w, h);
      gl.uniform2f(uniforms.uOrigin, w * .365625, h * .55625);
      gl.uniform1f(uniforms.uTime, reduced || f.frozen ? 0 : f.time); gl.uniform1f(uniforms.uTick, reduced || f.active || f.frozen ? 99 : f.tickAge);
      gl.uniform1f(uniforms.uPhase, f.t * (animation?.duration || 1)); gl.uniform1i(uniforms.uMode, mode); gl.uniform1f(uniforms.uReveal, reveal);
      gl.uniform1f(uniforms.uFromB, mode === 6 && f.from === 'home' ? -1 : 0); gl.uniform1f(uniforms.uToB, 1);
      gl.uniform1f(uniforms.uLight, light ? 1 : 0); gl.uniform1f(uniforms.uOpacity, mode ? 1 : f.art);
      gl.uniform1i(uniforms.uShape, shape); gl.uniform1f(uniforms.uMorph, 1.2); gl.uniform1f(uniforms.uMorphing, 0);
      gl.uniform4f(uniforms.uHand, hand.x, hand.y, Math.max(85, Math.min(210, fieldWidth * .11)), reduced ? 0 : hand.strength * .18);
      gl.uniform2f(uniforms.uHandMotion, 0, 0); gl.uniform3f(uniforms.uClick, 0, 0, 99);
      gl.depthMask(false); gl.uniform1f(uniforms.uPass, 2); gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, COUNT);
      if (!mode || mode===1 || mode===2 || mode===3) { gl.uniform1f(uniforms.uPass, 1); gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, COUNT); }
      gl.depthMask(true); gl.uniform1f(uniforms.uPass, 0); gl.drawArraysInstanced(gl.TRIANGLE_STRIP, 0, 4, COUNT);
    },
    dispose() { floor?.remove(); floor = null; gpu?.dispose(); gpu = gl = null; }
  };
};
})();
