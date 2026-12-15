/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Moiré v3's approved analytic printing plates, driven exclusively by the theme host.
(() => {
'use strict';
window.EpochDesigns['moire'] = () => {
 let gpu, gl, canvas, program, textureA, textureB;
 let width=1, height=1, light=false, reduced=false, animation=null;
 let from={state:'home',rects:[]}, to={state:'home',rects:[]};
 let hand={x:0,y:0,strength:0}, lastTime=null;
 let pointerX=0, pointerY=0, targetX=0, targetY=0, pointerSpeed=0, targetSpeed=0;
 let pointerAt=-10000, pointerLastX=0, pointerLastY=0, pointerSeen=false;
 const uniforms={};
 const modes={launch:1,open:2,home:3,switch:4,frompage:5,topage:6};
// Four analytic printing plates, one full-screen triangle, no particle buffers.
const vertex = `#version 300 es
precision highp float;
out vec2 vUV;
void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);vUV=p;gl_Position=vec4(p*2.-1.,0.,1.);}`;
const fragment = `#version 300 es
precision highp float;
in vec2 vUV;out vec4 frag;
uniform vec2 uSize;
uniform vec4 uPlate,uResponse;
uniform float uTime,uP,uMode,uLight,uTick,uReduced,uFromStart,uToStart,uOpacity;
uniform sampler2D uA,uB;
const vec3 orange=vec3(1.,.353,.122);
// Exactly cubic-bezier(1/3,0,2/3,1), with zero velocity at each phase boundary.
float ease(float a,float b,float t){return smoothstep(a,b,t);}
mat2 rot(float a){float c=cos(a),s=sin(a);return mat2(c,-s,s,c);}
float dotprint(vec2 p,float r){vec2 q=fract(p)-.5;float d=length(q);float aa=max(fwidth(d),.012);return 1.-smoothstep(r-aa,r+aa,d);}
vec3 bg(){return mix(vec3(.05098),vec3(.95686,.94902,.93333),uLight);}
vec3 image(sampler2D tex,vec2 uv){vec4 ink=texture(tex,clamp(uv,vec2(0.),vec2(1.)));return mix(bg(),ink.rgb,ink.a);}
float lineprint(float p){
 float d=abs(fract(p)-.5);
 float aa=max(fwidth(p)*.65,.008);
 return 1.-smoothstep(.135-aa,.135+aa,d);
}
vec3 silk(vec2 uv,float lock,float aperture,float shear){
 float unit=min(uSize.x,uSize.y);
 vec2 p=(uv-vec2(.54,.43))*uSize/unit;
 float freedom=1.-lock;
 // The same shallow optical lens on all four plates; differential registration
 // creates the long folds without noise, particles, or a soft silhouette.
 vec2 q=rot(-.48+shear)*p;
 q.x+=.21*q.y*q.y;
 q.y+=.045*q.x*q.x;
 float pitch=unit/7.2;
 vec2 a=q*pitch;
 vec2 r=rot((uPlate.x+uResponse.x*.013)*freedom)*q;
 r*=1.+uPlate.y*freedom;
 vec2 delta=vec2(2.4*q.y*q.y+1.8*q.x*q.x,-.34*q.x*q.x)*freedom;
 vec2 b=r*pitch+delta;
 b+=vec2(.17+uPlate.z+uResponse.y*.72,.31+uPlate.w+uResponse.z*.62)*freedom;
 float beat=.5+.5*cos(6.2831853*(b.x-a.x));
 float crossbeat=.5+.5*cos(6.2831853*(b.y-a.y));
 float l1=lineprint(a.x);
 float l2=lineprint(b.x);
 float d1=dotprint(a+vec2(.0,.25),.255);
 float d2=dotprint(b+vec2(.0,.25),.255);
 // A coherent low-frequency envelope is the optical beat of the two line plates.
 // Fine, derivative-filtered marks remain visible through every broad wave.
 float fold=beat*beat;
 float weave=(l1*.18+l2*.18+l1*l2*.26)+(d1*.085+d2*.085+d1*d2*.18);
 float sheen=(.075+.28*fold+.065*crossbeat)*(.62+.38*weave);
 float silver=clamp(weave*.62+sheen,0.,.88);
 float clockSpace=smoothstep(.16,.65,uv.x+(1.-uv.y)*.40);
 silver*=mix(.47,1.,clockSpace)*.90;
 vec3 ink=mix(vec3(.76,.80,.81),vec3(.16,.18,.19),uLight);
 vec3 color=mix(bg(),ink,silver);
 // Only the second dot plate carries pigment. Colour appears at registration edges.
 float separation=clamp(d2-d1*.68,0.,1.);
 float orangeInk=separation*(.07+.19*fold)*freedom*clockSpace*.90;
 color=mix(color,orange,orangeInk);
 return color;
}
vec3 encoded(sampler2D tex,vec2 uv,float registration,float pitch,float strain){
 vec2 p=uv*uSize;
 p.x+=sin(uv.y*7.+uTime*.12)*strain*18.;
 vec2 cell=(floor(p/pitch)+.5)*pitch/uSize;
 vec3 source=image(tex,cell);
 vec3 paper=bg();
 float lum=dot(source-paper,vec3(.2126,.7152,.0722));
 float amount=clamp(abs(lum)*3.8+.065,0.,1.);
 float radius=sqrt(amount)*.56;
 float dots=dotprint(p/pitch,radius);
 vec3 ink=mix(vec3(.86),vec3(.09),uLight);
 vec3 printColor=mix(paper,ink,dots*clamp(abs(lum)*4.+.18,0.,1.));
 printColor=mix(printColor,source,dots*.30);
 return mix(printColor,image(tex,uv),registration);
}
void main(){
 vec2 uv=vec2(vUV.x,1.-vUV.y);
 float p=clamp(uP,0.,1.);
 vec3 base=bg();vec3 col=base;float alpha=1.;
 if(uReduced>.5 && uMode>.5){
  vec3 a=image(uA,uv),b=image(uB,uv);
  if(uFromStart>.5)a=silk(uv,0.,0.,0.);
  if(uMode<1.5)a=base;
  if(uToStart>.5)b=silk(uv,0.,0.,0.);
  col=mix(a,b,ease(0.,1.,p));
  if(uToStart<.5)alpha=1.-ease(.84,1.,p);
 }else if(uMode<.5){
  col=silk(uv,0.,0.,0.);
 }else if(uMode<1.5){
  float arrival=ease(0.,1.,p);
  vec2 center=vec2(.54,.43);
  vec2 q=center+(uv-center)/mix(1.16,1.,arrival);
  col=mix(base,silk(q,1.-ease(.02,.96,p),0.,(1.-arrival)*.08),ease(0.,.68,p));
 }else if(uMode<2.5){
  float lock=ease(.02,.47,p);
  float spread=ease(.18,.70,p)*1.35;
  vec3 art=silk(uv,lock,spread,0.);
  vec3 print=encoded(uB,uv,ease(.66,.94,p),mix(6.8,2.6,ease(.44,.85,p)),(1.-lock)*.5);
  float imageWeight=ease(.30,.71,p);
  col=mix(art,print,imageWeight);
  alpha=1.-ease(.83,1.,p);
 }else if(uMode<3.5){
  float reclaim=ease(.0,.48,p);
  vec3 print=encoded(uA,uv,1.-reclaim,5.8,0.);
  float unlock=ease(.28,.89,p);
  vec3 art=silk(uv,1.-unlock,(1.-ease(.37,.93,p))*1.35,-sin(p*3.14159265)*.065);
  col=mix(print,art,ease(.26,.80,p));
 }else if(uMode<4.5){
  float fold=sin(ease(.0,1.,p)*3.14159265);
  vec2 q=uv; q.x+=sin(uv.y*5.6-1.)*.055*fold;
  vec3 a=encoded(uA,q,1.-ease(.0,.30,p),5.8,fold*.8);
  vec3 b=encoded(uB,q,ease(.65,.96,p),5.8,fold*.8);
  float wave=ease(.34+uv.y*.14,.56+uv.y*.14,p);
  vec3 art=silk(uv,1.-fold,2.,fold*.12);
  col=mix(mix(a,b,wave),art,pow(fold,7.)*.63);
  alpha=1.-ease(.86,1.,p);
 }else if(uMode<5.5){
  float front=ease(.0,.42,p);
  float cover=1.-ease(front*1.4-.26,front*1.4-.02,uv.x*.65+uv.y*.35);
  vec3 a=image(uA,uv);
  vec3 art=silk(uv,ease(.12,.51,p),2.,(1.-front)*-.12);
  vec3 print=encoded(uB,uv,ease(.68,.96,p),mix(6.,2.6,ease(.50,.91,p)),0.);
  col=mix(a,art,cover);
  col=mix(col,print,ease(.39,.78,p));
  alpha=1.-ease(.86,1.,p);
 }else{
  float leave=ease(0.,1.,p);
  vec3 source=image(uA,uv);
  if(uFromStart>.5)source=silk(uv,0.,0.,0.);
  vec3 print=encoded(uA,uv,1.-ease(.0,.55,p),5.8,leave*.35);
  if(uFromStart<.5)source=mix(source,print,sin(p*3.14159265)*.75);
  float edge=uv.x*.7+(1.-uv.y)*.3;
  alpha=1.-ease(edge*.55,edge*.55+.43,p);
  col=source;
 }
 // Keep the actual source visible during the first registration, and the real
 // destination visible during the final one, avoiding a raster/HTML boundary cut.
 if(uMode>2.5&&uMode<5.5)alpha*=ease(0.,.12,p);
 frag=vec4(col,alpha*uOpacity);
}`;


 function capture() {
  if(!gl)return;
  for(const [state,texture,unit] of [[from,textureA,0],[to,textureB,1]]){
   const ink=EpochThemeGPU.ink(state.state==='dashboard'?state.rects:[],width,height,light);
   gl.activeTexture(gl.TEXTURE0+unit);gl.bindTexture(gl.TEXTURE_2D,texture);
   gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL,false);
   gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,ink);
  }
 }
 function resetResponse() {
  pointerX=0;pointerY=0;targetX=0;targetY=0;pointerSpeed=0;targetSpeed=0;
  pointerSeen=false;pointerAt=-10000;
 }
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
   program=gpu.program(vertex,fragment);gl.useProgram(program);
   for(const name of ['uPlate','uResponse','uSize','uTime','uP','uMode','uLight','uTick','uReduced','uFromStart','uToStart','uOpacity','uA','uB'])uniforms[name]=gl.getUniformLocation(program,name);
   textureA=gpu.texture();textureB=gpu.texture();
   gl.uniform1i(uniforms.uA,0);gl.uniform1i(uniforms.uB,1);
   lastTime=null;resetResponse();
  },
  resize(size) {
   width=size.width;height=size.height;
   if(gl){gl.viewport(0,0,canvas.width,canvas.height);capture();}
  },
  theme(value) {
   const next=value==='light';
   if(next!==light){light=next;capture();}
  },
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
   const t=reduced?0:f.time*.8;
   const tick=reduced?0:Math.max(0,.72-f.tickAge);
   const breath=.5-.5*Math.cos(t*.078);
   const minute=reduced?0:Math.sin((1-tick/.72)*Math.PI)*(tick>0?1:0);
   let mode=!reduced&&f.active?(modes[animation?.name]||0):0;
   // The prototype's page arrival targets a dashboard; Home uses its launch reveal.
   if(mode===5&&to.state==='home')mode=1;
   gl.useProgram(program);
   gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,textureA);
   gl.activeTexture(gl.TEXTURE1);gl.bindTexture(gl.TEXTURE_2D,textureB);
   gl.uniform2f(uniforms.uSize,width,height);
   gl.uniform4f(uniforms.uPlate,
    .0105+.0034*(.5-.5*Math.cos(t*.053)),
    .005+.00225*breath,
    Math.sin(t*.043)*.17+minute*.10,
    Math.sin(t*.037)*.14);
   // The host supplies gentle pointer motion; its contract has no click impulse.
   gl.uniform4f(uniforms.uResponse,
    (pointerX*.65+pointerY*.35)*.67,
    (pointerX+pointerSpeed*.22)*.67,
    pointerY*.67,0);
   gl.uniform1f(uniforms.uTime,t);
   gl.uniform1f(uniforms.uP,f.t);gl.uniform1f(uniforms.uMode,mode);
   gl.uniform1f(uniforms.uLight,light?1:0);gl.uniform1f(uniforms.uTick,tick);
   gl.uniform1f(uniforms.uReduced,reduced?1:0);
   gl.uniform1f(uniforms.uFromStart,from.state==='home'?1:0);gl.uniform1f(uniforms.uToStart,to.state==='home'?1:0);
   gl.uniform1f(uniforms.uOpacity,f.art);
   gl.drawArrays(gl.TRIANGLES,0,3);
  },
  dispose() {gpu?.dispose();gpu=gl=canvas=program=textureA=textureB=null;lastTime=null;resetResponse();}
 };
};
})();
