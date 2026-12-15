/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Nebula v5's approved volume, flight and radiance shaders. Dashboard ink is real measured card geometry.
(() => {
'use strict';
window.EpochDesigns.nebula = () => {
let gpu,gl,canvas,dustProgram,postProgram,dustVAO,postVAO,target,emission,textureA,textureB;
let width=1,height=1,light=false,reduced=false,animation=null,from=[],to=[],hand={x:0,y:0,strength:0};
const COUNT=196608,u={},post={};
let hdr=false;
const clamp=x=>Math.max(0,Math.min(1,x));
const phase=(p,a,b)=>{const x=clamp((p-a)/(b-a));return x*x*x*(x*(x*6-15)+10);};
const speedAt=(p,a,b,duration)=>{const q=clamp((p-a)/(b-a));return 30*q*q*(1-q)*(1-q)/(b-a)/duration*7;};
let seed=351710;
function random(){seed=(Math.imul(seed,1664525)+1013904223)>>>0;return seed/4294967296;}
function gaussian(){return Math.sqrt(-2*Math.log(Math.max(.000001,random())))*Math.cos(random()*Math.PI*2);}
const vertex=`#version 300 es
precision highp float;
layout(location=0) in vec4 aDust;
layout(location=1) in vec4 aMaterial;
uniform vec2 uResolution;
uniform float uTime,uMorph,uFlight,uArrival,uExit,uTurn,uDpr,uTick;
uniform float uSpeed,uSide,uSheetDepth,uHover,uLayer,uMix;
uniform vec2 uPointer,uTilt;
out vec2 vLocal,vUV;
out float vEnergy,vSoft,vCore,vFade,vStreak,vBlend;
void main(){
 float id=float(gl_InstanceID);
 if(uMorph>=1.&&uExit<=0.){
  vec2 uv=vec2(mod(id,512.)/511.,floor(id/512.)/383.);
  vec2 sheet=(vec2(uv.x*2.-1.,1.-uv.y*2.)+vec2(uSide,0.))/(1.+uSheetDepth);
  vec2 corner=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*2.-1.;
  gl_Position=vec4(sheet+corner*2.5/uResolution,0.,1.);
  vLocal=corner;vUV=uv;vEnergy=0.;vSoft=0.;vCore=0.;vFade=1.;vStreak=0.;vBlend=uLayer<0.?uMix:uLayer;
  return;
 }
 vec3 p=aDust.xyz;
 if(uHover>0.)p.z+=p.x*uTilt.x*.035+p.y*uTilt.y*.025;
 float orbit=uTime*.017+uTurn;
 float co=cos(orbit),si=sin(orbit);p.xy=mat2(co,-si,si,co)*p.xy;
 float tilt=1.0+.012*sin(uTime*.11),ct=cos(tilt),st=sin(tilt);
 p.yz=mat2(ct,-st,st,ct)*p.yz;
 p.xy=mat2(.927,.375,-.375,.927)*p.xy;
 float arrival=1.-uArrival;
 p.xy*=.80*(1.+arrival*.68);p.z-=arrival*3.8;
 // Dolly through the core; the small curved offset gives the near field real parallax.
 float cam=7.5-uFlight*7.0;
 vec2 camera=vec2(.18*sin(uFlight*3.14159265),-.10*sin(uFlight*6.2831853));
 float depth=cam-p.z;
 float lens=2.90;
 vec2 projected=(p.xy-camera)*lens/max(.12,depth);
 vec2 cloud=projected;
 cloud.x/=uResolution.x/uResolution.y;
 vec2 center=vec2(.12,-.045)*(1.-uFlight*.78);
 cloud+=center;
 vec2 uv=vec2(mod(id,512.)/511.,floor(id/512.)/383.);
 vec2 sheet=vec2(uv.x*2.-1.,1.-uv.y*2.);
 // Both sheets share a camera, with a quiet depth arc on the lateral journey.
 sheet=(sheet+vec2(uSide,0.))/(1.+uSheetDepth);
 float m=uMorph;
 vec2 pos=mix(cloud,sheet,m);
 float fold=sin(m*3.14159265);
 pos+=vec2(sin(uv.y*6.283+aDust.w*1.4)*.026,cos(uv.x*6.283)*.016)*fold;
 if(uExit>0.)pos=center+(pos-center)*(1.+uExit*1.3);
 vec2 direction=normalize((cloud-center)*vec2(uResolution.x/uResolution.y,1.)+vec2(.0001));
 float nearDepth=clamp((6.9-depth)/3.8,0.,1.);
 float focusDepth=7.35-uFlight*5.6;
 float dof=pow(abs(depth-focusDepth)*.65,1.6)*aMaterial.z;
 float size=(.45+aDust.w*.72)+dof*1.05;
 // Sparse deliberately defocused foreground stars; the luminous disc stays sharp.
 size+=aMaterial.y*(8.+nearDepth*15.);
 // A short shutter trail follows actual perspective motion, only on sparse near stars.
 float travel=abs(uSpeed)*.010;
 vec2 oldProjection=(p.xy-camera)*lens/max(.12,depth+travel);
 float screenSpeed=length((projected-oldProjection)*uResolution.y*.5);
 float streak=min(38.,screenSpeed)*step(.93,aDust.w)*(1.-m);
 streak+=abs(uSide)*uExit*3.;
 float radius=mix(clamp(size, .6,25.),1.25,m);
 vCore=id<.5?1.:0.;
 if(vCore>.5)radius=mix(76.*(1.+uTick*.12)*(1.+uFlight*1.8),1.25,m);
 vec2 corner=vec2(float(gl_VertexID&1),float(gl_VertexID>>1))*2.-1.;
 vec2 side=vec2(-direction.y,direction.x);
 vec2 offset=(direction*corner.x*(radius+streak)+side*corner.y*radius)*uDpr;
 pos+=offset/uResolution*2.;
 gl_Position=vec4(pos,0.,1.);
 vLocal=corner;vUV=uv;vBlend=uLayer<0.?uMix:uLayer;
 vEnergy=aMaterial.x/(1.+dof*.24+aMaterial.y*9.+streak*.12);
 if(uHover>0.){
  vec2 pointerDelta=(pos-uPointer)*vec2(uResolution.x/uResolution.y,1.);
  vEnergy*=1.+uHover*.60*exp(-dot(pointerDelta,pointerDelta)/.018);
 }
 // Passing the gaps between the original filaments briefly shades the lens.
 float lane=sin(p.x*3.1+p.z*2.7+uFlight*4.);
 float dust=exp(-lane*lane*55.)*exp(-depth*depth*.65);
 vEnergy*=1.-dust*.48*sin(uFlight*3.14159265);
 vSoft=clamp(dof*.2+aMaterial.y,0.,1.);
 vStreak=clamp(streak*.05,0.,1.);
 float quiet=1.-.92*(1.-smoothstep(-.68,-.20,cloud.x))*smoothstep(.02,.40,cloud.y);
 vFade=smoothstep(.12,.50,depth)*(1.-uExit)*mix(mix(quiet,1.,uFlight),1.,m);
}`;
const fragment=`#version 300 es
precision highp float;
uniform sampler2D uA,uB;
uniform float uMix,uMorph,uHDR;
in vec2 vLocal,vUV;
in float vEnergy,vSoft,vCore,vFade,vStreak,vBlend;
out vec4 frag;
void main(){
 float r=dot(vLocal,vLocal);if(r>1.)discard;
 float sharp=exp(-r*5.5);
 float bokeh=exp(-r*3.)*.72+exp(-pow((sqrt(r)-.65)*7.,2.))*.10;
 float shape=mix(sharp,bokeh,vSoft*.8);
 shape*=mix(1.,pow(max(0.,1.-vLocal.x*vLocal.x),.6),vStreak);
 float e=vEnergy*shape*vFade;
 // Dust is near-neutral warm white. Only the one core supplies orange light.
 vec3 color=vec3(1.,.96,.88);
 if(vCore>.5){
  e=(exp(-r*2200.)*35.+exp(-r*145.)*3.8+exp(-r*9.)*.20)*vFade;
  color=vec3(1.,.22,.035);
 }
 vec4 ink=mix(texture(uA,vUV),texture(uB,vUV),vBlend);
 float sheet=ink.r*exp(-r*3.8)*4.0;
 e=mix(e,sheet,uMorph);
 color=mix(color,vec3(1.),uMorph);
 // RGBA8 is a lower-range fallback for hardware without float render targets.
 e*=mix(.20,1.,uHDR);
 if(e<.0004)discard;
 frag=vec4(color*e,e);
}`;
const postVertex=`#version 300 es
precision highp float;
out vec2 vUV;
void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));vUV=p;gl_Position=vec4(p*2.-1.,0.,1.);}`;
const postFragment=`#version 300 es
precision highp float;
uniform sampler2D uEmission;
uniform float uLight,uAlpha,uCut,uHDR,uMorph;
in vec2 vUV;
out vec4 frag;
vec3 aces(vec3 x){return clamp((x*(2.51*x+.03))/(x*(2.43*x+.59)+.14),0.,1.);}
void main(){
 vec3 e=texture(uEmission,vUV).rgb*mix(5.,1.,uHDR);
 // Tone-map the sum, not individual sprites: dense filaments retain their highlights.
 vec3 light=aces(e*mix(1.8,1.25,uMorph));
 float density=max(light.r,max(light.g,light.b));
 float orange=clamp((e.r-e.g*1.13)/max(.04,e.r),0.,1.);
 vec3 graphite=mix(vec3(.105,.098,.086),vec3(.98,.27,.055),orange);
 vec3 color=mix(light,graphite*density,uLight);
 // Incoming HTML is exposed along the same exact pixel boundary as the dot sheet.
 float mask=step(uCut,vUV.x);
 frag=vec4(color,density)*uAlpha*mask;
}`;

function textures() {
 if(!gl)return;
 for(const [rects,texture] of [[from,textureA],[to,textureB]]) { gl.bindTexture(gl.TEXTURE_2D,texture); gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,EpochThemeGPU.ink(rects,width,height,light)); }
}
return {
 mount(options) {
  canvas=options.canvas;gpu=EpochThemeGPU.device(canvas,{premultipliedAlpha:true,depth:false,stencil:false});gl=gpu.gl;
  hdr=!!gl.getExtension('EXT_color_buffer_float');
  dustProgram=gpu.program(vertex,fragment);postProgram=gpu.program(postVertex,postFragment);
  for(const name of ['Resolution','Time','Morph','Flight','Arrival','Exit','Turn','Dpr','Tick','Mix','A','B','HDR','Speed','Side','SheetDepth','Hover','Pointer','Tilt','Layer'])u[name]=gl.getUniformLocation(dustProgram,'u'+name);
  for(const name of ['Emission','Light','Alpha','Cut','HDR','Morph'])post[name]=gl.getUniformLocation(postProgram,'u'+name);
  seed=351710;
  const data=new Float32Array(COUNT*8);
  data[4]=1;data[6]=1;
  for(let i=1;i<COUNT;i++){
   let r=Math.pow(random(),.66)*3.16;
   const arm=i%3, filament=i%11;
   let theta=r*1.72+arm*Math.PI*2/3+gaussian()*(.075+.045*r);
   // Adjacent sub-filaments and actual empty inter-arm lanes, rather than a fog disc.
   theta+=filament<3?.17*Math.sin(r*5.2+arm):0;
   if(i%8===0)theta=random()*Math.PI*2;
   if(i%7===0)r=.10+Math.abs(gaussian())*.39;
   r=Math.max(.10,r);
   let z=gaussian()*(.045+.13*Math.exp(-r))+.07*Math.sin(theta*3.+r);
   let x=Math.cos(theta)*r,y=Math.sin(theta)*r;
   let bokeh=0,energy=.043+Math.pow(random(),6)*1.12;
   energy*=1.+1.1*Math.exp(-r*r*3.);
   if(i%2791===0){z+=1.7+random()*1.5;bokeh=.75+random()*.25;energy=1.5+random()*1.7;}
   // A sparse full-volume star field keeps the warp populated around the camera.
   if(i%127===0){x=(random()-.5)*9;y=(random()-.5)*6;z=(random()-.5)*5;energy=.5+random()*2.;}
   data[i*8]=x;data[i*8+1]=y;data[i*8+2]=z;data[i*8+3]=random();
   data[i*8+4]=energy;data[i*8+5]=bokeh;data[i*8+6]=.25+random()*.75;data[i*8+7]=0;
  }

  dustVAO=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(dustVAO);
  const buffer=gpu.own('Buffer',gl.createBuffer());gl.bindBuffer(gl.ARRAY_BUFFER,buffer);gl.bufferData(gl.ARRAY_BUFFER,data,gl.STATIC_DRAW);
  for(let i=0;i<2;i++){gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,4,gl.FLOAT,false,32,i*16);gl.vertexAttribDivisor(i,1);}
  postVAO=gpu.own('VertexArray',gl.createVertexArray());textureA=gpu.texture();textureB=gpu.texture();emission=gpu.texture();target=gpu.own('Framebuffer',gl.createFramebuffer());
  gl.useProgram(dustProgram);gl.uniform1i(u.A,0);gl.uniform1i(u.B,1);gl.uniform1f(u.HDR,hdr?1:0);
  gl.useProgram(postProgram);gl.uniform1i(post.Emission,0);gl.uniform1f(post.HDR,hdr?1:0);gl.disable(gl.DEPTH_TEST);
 },
 resize(size) {
  width=size.width;height=size.height;
  gl.bindTexture(gl.TEXTURE_2D,emission);gl.texImage2D(gl.TEXTURE_2D,0,hdr?gl.RGBA16F:gl.RGBA,canvas.width,canvas.height,0,gl.RGBA,hdr?gl.HALF_FLOAT:gl.UNSIGNED_BYTE,null);
  gl.bindFramebuffer(gl.FRAMEBUFFER,target);gl.framebufferTexture2D(gl.FRAMEBUFFER,gl.COLOR_ATTACHMENT0,gl.TEXTURE_2D,emission,0);
  if(gl.checkFramebufferStatus(gl.FRAMEBUFFER)!==gl.FRAMEBUFFER_COMPLETE)throw Error('Incomplete nebula framebuffer');
  gl.bindFramebuffer(gl.FRAMEBUFFER,null);textures();
 },
 theme(value){const next=value==='light';if(next!==light){light=next;textures();}},
 moment(name,source,destination,durations){animation={name,duration:durations[name]};from=source.rects||[];to=destination.rects||[];textures();},
 pointer(value){hand=value;},reducedMotion(value){reduced=value;},
 frame(f) {
  const p=f.t,n=animation?.name,duration=animation?.duration||1;
  let morph=0,flight=0,speed=0,arrival=1,exit=0,turn=0,side=0,sheetDepth=0,mix=0,alpha=f.art;
  if(f.active&&!reduced){
   if(n==='launch'||n==='frompage'&&f.to==='home'){flight=1-phase(p,0,1);speed=-speedAt(p,0,1,duration);turn=.08*flight;alpha=phase(p,0,.18);}
   if(n==='open'||n==='home'){const q=n==='home'?1-p:p;flight=phase(q,0,.76);speed=speedAt(q,0,.76,duration)*(n==='home'?-1:1);turn=.08*flight;morph=phase(q,.48,.84);alpha=n==='home'?phase(p,0,.16):1-phase(p,.84,1);}
   if(n==='switch'){morph=1;mix=phase(p,.4,.6);const q=phase(p,.1,.9);side=-q*2.3;sheetDepth=.26*Math.sin(Math.PI*q)**2;alpha=phase(p,0,.16)*(1-phase(p,.84,1));}
   if(n==='frompage'&&f.to!=='home'){flight=phase(p,.02,.71);speed=speedAt(p,.02,.71,duration);turn=.08*flight;morph=1-phase(p,.04,.31)+phase(p,.53,.84);mix=phase(p,.35,.52);alpha=phase(p,0,.13)*(1-phase(p,.84,1));}
   if(n==='topage'){flight=phase(p,0,1)*.44;speed=speedAt(p,0,1,duration)*.44;morph=f.from==='home'?0:1-phase(p,0,1)*.24;exit=phase(p,0,1);alpha=1-phase(p,0,1);}
  }
  gl.bindFramebuffer(gl.FRAMEBUFFER,null);gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
  gl.bindFramebuffer(gl.FRAMEBUFFER,target);gl.viewport(0,0,canvas.width,canvas.height);gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
  gl.useProgram(dustProgram);gl.bindVertexArray(dustVAO);gl.enable(gl.BLEND);gl.blendFunc(gl.ONE,gl.ONE);
  gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,textureA);gl.activeTexture(gl.TEXTURE1);gl.bindTexture(gl.TEXTURE_2D,n==='home'||n==='topage'?textureA:textureB);
  gl.uniform2f(u.Resolution,width,height);gl.uniform1f(u.Dpr,1);
  for(const [key,value] of Object.entries({Time:reduced?0:f.time,Morph:morph,Flight:flight,Arrival:arrival,Exit:exit,Turn:turn,Mix:mix,Layer:n==='switch'&&f.active&&!reduced?0:-1,Speed:speed,Side:side,SheetDepth:sheetDepth,Hover:reduced?0:hand.strength*.12,Tick:reduced?0:Math.exp(-f.tickAge*7)*Math.sin(f.tickAge*8)}))gl.uniform1f(u[key],value);
  gl.uniform2f(u.Pointer,hand.x/width*2-1,1-hand.y/height*2);gl.uniform2f(u.Tilt,hand.x/width*2-1,1-hand.y/height*2);
  gl.drawArraysInstanced(gl.TRIANGLE_STRIP,0,4,COUNT);
  if(n==='switch'&&f.active&&!reduced){gl.uniform1f(u.Layer,1);gl.uniform1f(u.Side,side+2.3);gl.drawArraysInstanced(gl.TRIANGLE_STRIP,0,4,COUNT);}
  gl.bindFramebuffer(gl.FRAMEBUFFER,null);gl.viewport(0,0,canvas.width,canvas.height);gl.disable(gl.BLEND);gl.useProgram(postProgram);gl.bindVertexArray(postVAO);
  gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,emission);
  gl.uniform1f(post.Light,light?1:0);gl.uniform1f(post.Alpha,alpha);gl.uniform1f(post.Cut,0);gl.uniform1f(post.Morph,morph);gl.drawArrays(gl.TRIANGLES,0,3);
 },
 dispose(){gpu?.dispose();gpu=gl=null;}
};
};
})();
