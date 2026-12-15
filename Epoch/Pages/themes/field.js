/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// One full-screen analytic field per design (§157): each design supplies only its GLSL `art(uv, e)` and `order(uv)`.
// The host contract, moments, dashboard ink and pointer smoothing are shared here. No particle buffers, no listeners.
(() => {
'use strict';
const vertex = `#version 300 es
precision highp float;
out vec2 vUV;
void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);vUV=p;gl_Position=vec4(p*2.-1.,0.,1.);}`;
// uResp = smoothed pointer x, y (-1..1), pointer speed, minute pulse (0..1). uParam = seconds since the minute tick, design extra.
const prelude = `#version 300 es
precision highp float;
in vec2 vUV;out vec4 frag;
uniform vec2 uSize;
uniform vec4 uParam,uResp;
uniform float uTime,uP,uMode,uLight,uReduced,uFromStart,uToStart,uOpacity;
uniform sampler2D uA,uB;
const vec3 orange=vec3(1.,.353,.122);
float ease(float a,float b,float t){return smoothstep(a,b,t);}
mat2 rot(float a){float c=cos(a),s=sin(a);return mat2(c,-s,s,c);}
vec3 bg(){return mix(vec3(.05098),vec3(.95686,.94902,.93333),uLight);}
vec3 inkc(){return mix(vec3(.80,.82,.83),vec3(.15,.16,.17),uLight);}
float hash(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float vnoise(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(hash(i),hash(i+vec2(1.,0.)),f.x),mix(hash(i+vec2(0.,1.)),hash(i+vec2(1.,1.)),f.x),f.y);}
float fbm(vec2 p){float a=.5,s=0.;for(int i=0;i<4;i++){s+=a*vnoise(p);p=rot(.5)*p*2.03+11.7;a*=.5;}return s;}
float dotprint(vec2 p,float r){vec2 q=fract(p)-.5;float d=length(q);float aa=max(fwidth(d),.012);return (1.-smoothstep(r-aa,r+aa,d))*step(.004,r);}
vec3 image(sampler2D tex,vec2 uv){vec4 ink=texture(tex,clamp(uv,vec2(0.),vec2(1.)));return mix(bg(),ink.rgb,ink.a);}
// The dashboard's card geometry, printed as dots that register into the real cards.
vec3 encoded(sampler2D tex,vec2 uv,float registration,float pitch){
 vec2 p=uv*uSize;
 vec2 cell=(floor(p/pitch)+.5)*pitch/uSize;
 vec3 source=image(tex,cell);
 vec3 paper=bg();
 float lum=dot(source-paper,vec3(.2126,.7152,.0722));
 float amount=clamp(abs(lum)*3.8+.065,0.,1.);
 float dots=dotprint(p/pitch,sqrt(amount)*.56);
 vec3 ink=mix(vec3(.86),vec3(.09),uLight);
 vec3 printColor=mix(paper,ink,dots*clamp(abs(lum)*4.+.18,0.,1.));
 printColor=mix(printColor,source,dots*.30);
 return mix(printColor,image(tex,uv),registration);
}
`;
const main = `
void main(){
 vec2 uv=vec2(vUV.x,1.-vUV.y);
 float p=clamp(uP,0.,1.);
 vec3 base=bg();vec3 col=base;float alpha=1.;
 float o=clamp(order(uv),0.,1.);
 if(uReduced>.5 && uMode>.5){
  vec3 a=image(uA,uv),b=image(uB,uv);
  if(uFromStart>.5)a=art(uv,0.);
  if(uMode<1.5)a=base;
  if(uToStart>.5)b=art(uv,0.);
  col=mix(a,b,ease(0.,1.,p));
  if(uToStart<.5)alpha=1.-ease(.84,1.,p);
 }else if(uMode<.5){
  col=art(uv,0.);
 }else if(uMode<1.5){
  col=mix(base,art(uv,1.-ease(.02,.96,p)),ease(o*.35,o*.35+.5,p));
 }else if(uMode<2.5){
  vec3 a=art(uv,ease(.0,.55,p)*.8);
  vec3 print=encoded(uB,uv,ease(.66,.94,p),mix(6.8,2.6,ease(.44,.85,p)));
  col=mix(a,print,ease(o*.36+.12,o*.36+.50,p));
  alpha=1.-ease(.83,1.,p);
 }else if(uMode<3.5){
  vec3 print=encoded(uA,uv,1.-ease(.0,.48,p),5.8);
  vec3 a=art(uv,(1.-ease(.28,.92,p))*.8);
  col=mix(print,a,ease((1.-o)*.34+.14,(1.-o)*.34+.56,p));
 }else if(uMode<4.5){
  float fold=sin(ease(0.,1.,p)*3.14159265);
  vec3 a=encoded(uA,uv,1.-ease(.0,.30,p),5.8);
  vec3 b=encoded(uB,uv,ease(.65,.96,p),5.8);
  col=mix(mix(a,b,ease(o*.22+.30,o*.22+.52,p)),art(uv,fold*.5),pow(fold,7.)*.55);
  alpha=1.-ease(.86,1.,p);
 }else if(uMode<5.5){
  vec3 a=image(uA,uv);
  col=mix(a,art(uv,(1.-ease(.0,.5,p))*.6),ease(o*.3,o*.3+.26,p));
  col=mix(col,encoded(uB,uv,ease(.68,.96,p),mix(6.,2.6,ease(.50,.91,p))),ease(o*.26+.40,o*.26+.70,p));
  alpha=1.-ease(.86,1.,p);
 }else{
  vec3 source=image(uA,uv);
  if(uFromStart>.5)source=art(uv,0.);
  else source=mix(source,encoded(uA,uv,1.-ease(.0,.55,p),5.8),sin(p*3.14159265)*.75);
  alpha=1.-ease(o*.55,o*.55+.43,p);
  col=source;
 }
 if(uMode>2.5&&uMode<5.5)alpha*=ease(0.,.12,p);
 frag=vec4(col,alpha*uOpacity);
}`;
const names = ['uParam','uResp','uSize','uTime','uP','uMode','uLight','uReduced','uFromStart','uToStart','uOpacity','uA','uB'];
const modes = { launch: 1, open: 2, home: 3, switch: 4, frompage: 5, topage: 6 };

/** @param {{glsl:string, extra?:(frame:object)=>number, speed?:number}} spec */
window.EpochThemeField = spec => () => {
 let gpu, gl, canvas, program, textureA, textureB;
 let width=1, height=1, light=false, reduced=false, animation=null;
 let from={state:'home',rects:[]}, to={state:'home',rects:[]};
 let hand={x:0,y:0,strength:0}, lastTime=null;
 let pointerX=0, pointerY=0, targetX=0, targetY=0, pointerSpeed=0, targetSpeed=0;
 let pointerAt=-10000, pointerLastX=0, pointerLastY=0, pointerSeen=false;
 const uniforms={};
 function capture() {
  if(!gl)return;
  for(const [state,texture,unit] of [[from,textureA,0],[to,textureB,1]]){
   const ink=EpochThemeGPU.ink(state.state==='dashboard'?state.rects:[],width,height,light);
   gl.activeTexture(gl.TEXTURE0+unit);gl.bindTexture(gl.TEXTURE_2D,texture);
   gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL,false);
   gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,ink);
  }
 }
 function resetResponse() { pointerX=pointerY=targetX=targetY=pointerSpeed=targetSpeed=0; pointerSeen=false; pointerAt=-10000; }
 // The host already supplies a gentle pointer; this only eases it and lets it settle back when it stops.
 function response(time,dt) {
  if(reduced){resetResponse();return;}
  if(hand.strength>0){
   const dx=hand.x-pointerLastX,dy=hand.y-pointerLastY;
   if(!pointerSeen||dx!==0||dy!==0){
    const elapsed=Math.max(8,(time-pointerAt)*1000);
    targetSpeed=pointerSeen?Math.min(1,Math.hypot(dx,dy)/elapsed*.3)*hand.strength:0;
    targetX=(hand.x/width-.5)*2*hand.strength;targetY=(hand.y/height-.5)*2*hand.strength;
    pointerLastX=hand.x;pointerLastY=hand.y;pointerAt=time;pointerSeen=true;
   }
  }else{targetX=0;targetY=0;targetSpeed=0;pointerSeen=false;}
  const relaxation=1-Math.exp(-dt*5.5);
  if(time-pointerAt>.12){targetX*=Math.exp(-dt*2.3);targetY*=Math.exp(-dt*2.3);targetSpeed*=Math.exp(-dt*7);}
  pointerX+=(targetX-pointerX)*relaxation;
  pointerY+=(targetY-pointerY)*relaxation;
  pointerSpeed+=(targetSpeed-pointerSpeed)*relaxation;
 }
 return {
  mount(options) {
   canvas=options.canvas;gpu=EpochThemeGPU.device(canvas);gl=gpu.gl;
   program=gpu.program(vertex,prelude+spec.glsl+main);gl.useProgram(program);
   for(const name of names)uniforms[name]=gl.getUniformLocation(program,name);
   textureA=gpu.texture();textureB=gpu.texture();
   gl.uniform1i(uniforms.uA,0);gl.uniform1i(uniforms.uB,1);
   lastTime=null;resetResponse();
  },
  resize(size) { width=size.width;height=size.height; if(gl){gl.viewport(0,0,canvas.width,canvas.height);capture();} },
  theme(value) { const next=value==='light'; if(next!==light){light=next;capture();} },
  moment(name,source,target,durations) {
   animation={name,duration:durations[name]};
   from={state:source.state,rects:source.rects||[]};to={state:target.state,rects:target.rects||[]};
   capture();
  },
  pointer(value) {hand=value;},
  reducedMotion(value) {reduced=value;if(reduced)resetResponse();},
  frame(f) {
   if(!gl)return;
   const dt=lastTime===null?0:Math.max(0,Math.min(f.time-lastTime,.05));lastTime=f.time;
   response(f.time,dt);
   const t=reduced?0:f.time*(spec.speed||1);
   const tick=reduced?0:Math.max(0,.72-f.tickAge);
   const minute=reduced?0:Math.sin((1-tick/.72)*Math.PI)*(tick>0?1:0);
   let mode=!reduced&&f.active?(modes[animation?.name]||0):0;
   if(mode===5&&to.state==='home')mode=1; // a page arriving at Home uses the launch reveal
   gl.useProgram(program);
   gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,textureA);
   gl.activeTexture(gl.TEXTURE1);gl.bindTexture(gl.TEXTURE_2D,textureB);
   gl.uniform2f(uniforms.uSize,width,height);
   gl.uniform4f(uniforms.uParam,reduced||f.frozen?99:f.tickAge,spec.extra?spec.extra(f):0,0,0);
   gl.uniform4f(uniforms.uResp,pointerX,pointerY,pointerSpeed,minute);
   gl.uniform1f(uniforms.uTime,t);
   gl.uniform1f(uniforms.uP,f.t);gl.uniform1f(uniforms.uMode,mode);
   gl.uniform1f(uniforms.uLight,light?1:0);
   gl.uniform1f(uniforms.uReduced,reduced?1:0);
   gl.uniform1f(uniforms.uFromStart,from.state==='home'?1:0);gl.uniform1f(uniforms.uToStart,to.state==='home'?1:0);
   gl.uniform1f(uniforms.uOpacity,f.art);
   gl.drawArrays(gl.TRIANGLES,0,3);
  },
  dispose() {gpu?.dispose();gpu=gl=canvas=program=textureA=textureB=null;lastTime=null;resetResponse();}
 };
};
})();
