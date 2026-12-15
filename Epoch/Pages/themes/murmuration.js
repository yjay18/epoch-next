/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Murmuration v5's approved flock, camera and shoreline; the host owns time, text and navigation.
(() => {
'use strict';
window.EpochDesigns['murmuration'] = () => {
let gpu,gl,canvas,program,targetA,targetB,locations,vao,skyProgram,skyVAO,skyTexture,skyLocations,flockTexture,flockTarget;
let width=1,height=1,scale=1,seed=73129,light=false,reduced=false,animation=null,previousTime=null;
let from=[],to=[],hand={x:0,y:0,strength:0};
const N=54000,TREES=6200,H=13800,TOTAL=N+H;
const clamp=x=>Math.max(0,Math.min(1,x));
function smooth(a,b,x){x=clamp((x-a)/(b-a));return clamp(x*x*x*(x*(x*6-15)+10));}
function ease(x){x=clamp(x);let t=x;for(let i=0;i<5;i++){const q=1-t,f=3*q*q*t*.22+3*q*t*t*.24+t*t*t-x,d=3*q*q*.22+6*q*t*.02+3*t*t*.76;t=clamp(t-f/Math.max(d,.001));}return 3*(1-t)*t*t+t*t*t;}
function random(){seed=(Math.imul(seed,1664525)+1013904223)|0;return(seed>>>0)/4294967296;}
const seeds=new Float32Array(TOTAL*4),ta=new Float32Array(TOTAL*4),tb=new Float32Array(TOTAL*4);
// Fixed random volume coordinates; all flock deformation and projection stay on the GPU.
for(let i=0;i<TOTAL;i++){
 const k=i*4;
 if(i<N){
  // A sphere with a concentrated interior and an airy outer population.
  const u=(random()+random()+random()-1.5)/1.5,theta=random()*Math.PI*2,r=Math.pow(random(),.95),cross=Math.sqrt(1-u*u)*r;
  seeds[k]=(u+1)*.5;seeds[k+1]=Math.cos(theta)*cross;seeds[k+2]=Math.sin(theta)*cross;seeds[k+3]=random();
 }else if(i<N+TREES){
  const x=random(),crown=.009+.012*Math.pow(.5+.5*Math.sin(x*91.3+Math.sin(x*23.)*2.),2.)+.008*Math.pow(.5+.5*Math.sin(x*223.),5.);
  const bank=.012*Math.exp(-x*x*8.)+.016*Math.exp(-(1-x)*(1-x)*16.);
  seeds[k]=x;seeds[k+1]=.784-Math.pow(random(),1.8)*(crown+bank);seeds[k+2]=random();seeds[k+3]=random();
 }else{
  seeds[k]=random();seeds[k+1]=random();seeds[k+2]=random();seeds[k+3]=random();
 }
}
// Longitude ordering keeps the inherited dashboard registration flowing in one direction.
{
 const order=new Uint32Array(N),sorted=new Float32Array(N*4);
 for(let i=0;i<N;i++)order[i]=i;
 order.sort((i,j)=>seeds[i*4]-seeds[j*4]);
 for(let i=0;i<N;i++){const k=i*4,j=order[i]*4;sorted[k]=seeds[j];sorted[k+1]=seeds[j+1];sorted[k+2]=seeds[j+2];sorted[k+3]=seeds[j+3];}
 seeds.set(sorted);
}
const vertex=`#version 300 es
precision highp float;
layout(location=0) in vec4 a;
layout(location=1) in vec4 targetA;
layout(location=2) in vec4 targetB;
uniform float time,morph,layoutMix,swoop,arrive,exitAmount,alpha,pixelRatio,lightTheme,horizon,tick,handoff,aspect;
uniform vec4 predator;
uniform vec4 impulse;
out vec4 color;
out vec3 wing;
const float PI=3.14159265;
// A thick, twisting body: its cross section banks through the camera and compresses into folds.
vec3 body(float u,float v,float w,float t){
 float breath=.5+.5*sin(t*.21-.6);
 float bend=u*2.3-t*.28;
 float fold=u*3.9-t*.21;
 float curl=.5+.5*sin(t*.16+.8);
 float taper=pow(max(.001,1.-u*u),.48);
 float dense=.73+.27*cos(u*4.6-t*.31);
 float bank=u*(1.3+curl*1.3)+t*.10;
 float cv=v*cos(bank)-w*sin(bank),cw=v*sin(bank)+w*cos(bank);
 float x=u*(1.69-.24*breath)+.16*sin(bend)*taper;
 float y=.17*sin(bend)+(.08+.08*curl)*sin(fold)*taper;
 float z=.57*cos(u*3.2+t*.19)+.2*sin(fold);
 x+=cv*.19*sin(fold);
 y+=cv*(.38+.22*breath)*dense;
 z+=cw*(.45+.30*curl)*dense;
 // Long waves travel through the interior, preserving nearest-neighbour coherence.
 y+=.018*sin(u*12.+cv*2.6-t*.63)*taper;
 z+=.028*sin(u*7.+cv*1.8+t*.41)*taper;
 float yaw=.26*sin(t*.12),cy=cos(yaw),sy=sin(yaw);
 return vec3(x*cy+z*sy,y,z*cy-x*sy);
}
vec3 project(vec3 p){
 float depth=3.65+p.z;
 return vec3(.52+p.x*1.02/depth,.445-p.y*.90*clamp(aspect,1.10,1.65)/depth,depth);
}
void main(){
 float t=time*.40,u=a.x*2.-1.;
 vec3 p3=body(u,a.y,a.z,t);
 vec3 projected=project(p3);
 vec2 p=projected.xy;
 vec2 d=vec2((p.x-predator.x)*aspect,p.y-predator.y);
 float dist=length(d),proximity=pow(1.-smoothstep(0.,.12,dist),1.25);
 // A distant threat bends one coherent current; the softened centre never splits it.
 vec2 bank=d/sqrt(dot(d,d)+.0016);
 vec2 tangent=vec2(-bank.y,bank.x);
 float threat=predator.z*(.65+predator.w*.15);
 vec2 avoid=(bank*.004+tangent*.002)*proximity*threat;
 vec2 hit=vec2((p.x-impulse.x)*aspect,p.y-impulse.y);
 float ring=exp(-pow((length(hit)-(.018+min(impulse.w,2.5)*.032))/.032,2.));
 avoid+=hit/sqrt(dot(hit,hit)+.0009)*ring*impulse.z*.0015;
 p+=avoid/vec2(aspect,1.);
 p.y+=tick*.0018*sin(u*6.);
 p+=vec2(swoop*(.11+.04*sin(a.x*PI)),swoop*(.14+.025*cos(u*4.)));
 p.x+=(1.-arrive)*(.75+.23*a.x);p.y+=(1.-arrive)*(.14*sin(a.x*6.)-.1);
 vec4 target=mix(targetA,targetB,layoutMix);
 float localMorph=clamp(morph+(1.-morph)*morph*.11*sin(a.x*PI),0.,1.);
 p=mix(p,target.xy,localMorph);
 p.x+=exitAmount*(1.24+a.x*.22);p.y=mix(p.y,.72,exitAmount*.65);
 float depth=clamp((4.5-projected.z)/1.85,0.,1.);
 float radius=length(vec2(a.y,a.z));
 float core=1.-smoothstep(.25,.95,radius);
 float size=mix((2.2+depth*1.7)*(0.8+a.w*.35),1.35+target.z*.3,localMorph);
 float opacity=mix(.34+core*.32+depth*.16,.20+target.z*.74,localMorph);
 vec3 bird=mix(vec3(.027,.043,.061),vec3(.055,.075,.089),lightTheme);
 // Distance lifts the ink into the atmosphere; overlapping near birds make the dark cores.
 bird=mix(bird,vec3(.25,.30,.34),(1.-depth)*.28);
 vec3 ink=mix(vec3(.73,.73,.69),vec3(.20,.22,.21),lightTheme);
 color=vec4(mix(bird,ink,localMorph),opacity*alpha*mix(1.,smoothstep(handoff-.002,handoff+.002,target.w),smoothstep(.9,1.,localMorph)));
 vec3 next=project(body(u+.008,a.y,a.z,t+.028));
 vec2 heading=(next.xy-projected.xy)*vec2(aspect,1.);
 float angle=atan(heading.y,heading.x)+.12*sin(u*17.+t);
 wing=vec3(angle,(.2+.8*sin(time*10.5+a.w*93.))* (1.-localMorph),1.-localMorph);
 if(gl_VertexID>=54000&&gl_VertexID<60200){
  p=a.xy;size=1.05+a.z*1.2;
  vec3 tree=mix(vec3(.045,.078,.094),vec3(.13,.18,.20),lightTheme);
  color=vec4(tree,(.42+a.w*.45)*horizon*alpha);wing=vec3(0.);
 }else if(gl_VertexID>=60200){
  float yy=a.y*a.y;
  p=vec2(a.x,.789+yy*.23);
  p.x+=sin(a.y*111.+time*.2)*.0014*yy;
  p.y+=sin(a.x*43.+time*.25+a.w*5.)*.0007*yy;
  float glimmer=exp(-pow((a.x-.679)/(.018+yy*.22),2.));
  float ripple=.45+.55*pow(.5+.5*sin(a.y*217.+a.x*12.+time*.24),3.);
  vec3 water=mix(vec3(.47,.53,.54),vec3(.54,.61,.63),lightTheme);
  water=mix(water,vec3(.87,.74,.61),glimmer*.63);
  color=vec4(water,(.04+glimmer*.19)*ripple*horizon*alpha);
  size=.7+yy*1.5;wing=vec3(0.,0.,-1.-yy*1.6);
 }
 gl_Position=vec4(p*vec2(2.,-2.)+vec2(-1.,1.),0.,1.);
 gl_PointSize=max(1.,size*pixelRatio);
}`;
const fragment=`#version 300 es
precision highp float;
in vec4 color;
in vec3 wing;
out vec4 outColor;
void main(){
 vec2 p=gl_PointCoord-.5;
 float c=cos(wing.x),s=sin(wing.x);
 vec2 q=vec2(p.x*c-p.y*s,p.x*s+p.y*c);
 float aa=max(fwidth(q.x),.055);
 float wings=abs(q.y-(abs(q.x)*(.24+wing.y*.52)-.09));
 float feather=(1.-smoothstep(.055,.055+aa,wings))*(1.-smoothstep(.32,.47,abs(q.x)));
 float body=(1.-smoothstep(.045,.045+aa,abs(q.x)))*(1.-smoothstep(.15,.29,abs(q.y)));
 float bird=max(feather,body);
 float dotShape=1.-smoothstep(.28,.5,length(p));
 if(wing.z<0.)dotShape=(1.-smoothstep(.03,.19,abs(p.y)))*(1.-smoothstep(.26,.5,abs(p.x)));
 float shape=mix(dotShape,bird,max(0.,wing.z));
 outColor=vec4(color.rgb,color.a*shape);
}`;

// Rasterize the original CSS sky layers offscreen; no DOM surface or second GL context.
const skyVertex=`#version 300 es
precision highp float;
out vec2 uv;
void main(){
 vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));
 uv=vec2(p.x,1.-p.y);gl_Position=vec4(p*2.-1.,0.,1.);
}`;
const skyFragment=`#version 300 es
precision highp float;
in vec2 uv;
uniform sampler2D image;
uniform float opacity,cut,flock;
out vec4 outColor;
void main(){
 if(uv.x<cut)discard;
 vec4 pixel=texture(image,vec2(uv.x,mix(uv.y,1.-uv.y,flock)));
 outColor=vec4(pixel.rgb*opacity,pixel.a*opacity);
}`;
function paintSky(){
 const sky=document.createElement('canvas');sky.width=canvas.width;sky.height=canvas.height;
 const c=sky.getContext('2d');c.scale(scale,scale);
 const stops=light?
  [[0,'#899cae'],[.30,'#adb9c0'],[.49,'#c5c6c4'],[.65,'#d3c4b8'],[.77,'#e4ccb0'],[.783,'#c2bcb0'],[.79,'#94a6a7'],[1,'#718e9b']]:
  [[0,'#152334'],[.26,'#344455'],[.48,'#65707b'],[.65,'#a2948e'],[.77,'#d1b49c'],[.783,'#a59f95'],[.79,'#647478'],[1,'#334b56']];
 const gradient=c.createLinearGradient(0,0,0,height);
 for(const [at,color] of stops)gradient.addColorStop(at,color);
 c.fillStyle=gradient;c.fillRect(0,0,width,height);
 function ellipse(ctx,x,y,rx,ry,stops){
  ctx.save();ctx.translate(x,y);ctx.scale(rx,ry);
  const g=ctx.createRadialGradient(0,0,0,0,0,1);
  for(const [at,color] of stops)g.addColorStop(at,color);
  ctx.fillStyle=g;ctx.fillRect(-2,-4,4,8);ctx.restore();
 }
 ellipse(c,width*.68,height*.77,width*(light?.36:.34),height*(light?.26:.24),light?
  [[0,'rgba(245,221,187,.64)'],[.8,'rgba(245,221,187,0)'],[1,'rgba(245,221,187,0)']]:
  [[0,'rgba(241,198,160,.38)'],[.66,'rgba(208,170,148,.08)'],[1,'rgba(208,170,148,0)']]);
 // Isolate the sun and both CSS box shadows so their group has opacity .65.
 const sun=document.createElement('canvas'),r=Math.max(7,Math.min(17,width*.0065))*.5,pad=200;
 sun.width=sun.height=Math.ceil(pad*2*scale);
 const s=sun.getContext('2d');s.scale(scale,scale);
 for(const [blur,spread,color] of [[100,45,'rgba(229,183,150,.05)'],[24,9,'rgba(242,202,166,.16)']]){
  s.shadowColor=color;s.shadowBlur=blur*scale;s.shadowOffsetX=pad*4*scale;
  s.beginPath();s.arc(pad-pad*4,pad,r+spread,0,Math.PI*2);s.fill();
 }
 s.shadowColor='transparent';s.shadowBlur=0;s.shadowOffsetX=0;
 s.fillStyle='#f6d6b2';s.beginPath();s.arc(pad,pad,r,0,Math.PI*2);s.fill();
 c.globalAlpha=.65;c.drawImage(sun,width*.672+r-pad,height*.763+r-pad,pad*2,pad*2);c.globalAlpha=1;
 // #sky:after layers: horizon sheen below the farthest-corner vignette.
 const after=document.createElement('canvas');after.width=sky.width;after.height=sky.height;
 const ac=after.getContext('2d');ac.scale(scale,scale);
 const sheen=ac.createLinearGradient(0,0,0,height);
 sheen.addColorStop(.769,'rgba(174,171,159,0)');sheen.addColorStop(.781,'rgba(174,171,159,.16)');sheen.addColorStop(.795,'rgba(174,171,159,0)');
 ac.fillStyle=sheen;ac.fillRect(0,0,width,height);
 ellipse(ac,width*.57,height*.59,width*.57*Math.SQRT2,height*.59*Math.SQRT2,
  [[0,'rgba(9,20,32,0)'],[.29,'rgba(9,20,32,0)'],[1,'rgba(9,20,32,.3)']]);
 c.globalAlpha=light?.55:1;c.drawImage(after,0,0,width,height);c.globalAlpha=1;
 gl.bindTexture(gl.TEXTURE_2D,skyTexture);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,sky);
}
// The prototype's mask/outline/interior sampling now reads only real card geometry.
function makeTargets(rects,array){
 rects=rects.filter(r=>r.width>0&&r.height>0);
 if(!rects.length){for(let i=0;i<N;i++){const k=i*4;array[k]=array[k+1]=-2;array[k+2]=0;array[k+3]=.999;}return;}
 const mask=EpochThemeGPU.ink(rects,width,height,light),image=mask.getContext('2d').getImageData(0,0,mask.width,mask.height),inkPixels=[];
 for(let y=0;y<image.height;y++)for(let x=0;x<image.width;x++){
  const k=(y*image.width+x)*4;
  if(image.data[k+3]>160&&(light?image.data[k]<200:image.data[k]>80))inkPixels.push(y*image.width+x);
 }
 let area=0,perimeter=0;
 for(let j=0;j<rects.length;j++){const r=rects[j];area+=r.width*r.height;perimeter+=2*(r.width+r.height);}
 const points=new Float32Array(N*4),order=new Uint32Array(N);seed=64733;
 for(let i=0;i<N;i++){
  const k=i*4,kind=random();let x,y,tone;
  if(kind<.32&&inkPixels.length){
   const pixel=inkPixels[Math.floor(random()*inkPixels.length)];
   x=(pixel%image.width+random())/image.width*width;y=(Math.floor(pixel/image.width)+random())/image.height*height;tone=.72;
  }else if(kind<.70){
   let length=random()*perimeter,r=rects[0];
   for(let j=0;j<rects.length;j++){r=rects[j];const p=2*(r.width+r.height);if(length<p)break;length-=p;}
   const w=r.width,h=r.height;
   if(length<w){x=length;y=0;}else if(length<w+h){x=w;y=length-w;}else if(length<2*w+h){x=2*w+h-length;y=h;}else{x=0;y=2*(w+h)-length;}
   const radius=Math.max(0,Math.min(r.radius??12,w*.5,h*.5));
   const cx=Math.max(radius,Math.min(w-radius,x)),cy=Math.max(radius,Math.min(h-radius,y)),dx=x-cx,dy=y-cy,len=Math.hypot(dx,dy);
   if(len>radius){x=cx+dx/len*radius;y=cy+dy/len*radius;}
   x+=r.x;y+=r.y;tone=.72;
  }else{
   let choice=random()*area,r=rects[0];for(let j=0;j<rects.length;j++){r=rects[j];choice-=r.width*r.height;if(choice<=0)break;}
   const inset=Math.min(15,r.width*.5,r.height*.5);
   x=r.x+inset+random()*Math.max(0,r.width-inset*2);y=r.y+inset+random()*Math.max(0,r.height-inset*2);tone=.04;
  }
  let owner=rects[0];for(let j=0;j<rects.length;j++){const r=rects[j];if(x>=r.x-1&&x<=r.x+r.width+1&&y>=r.y-1&&y<=r.y+r.height+1){owner=r;break;}}
  points[k]=x/width;points[k+1]=y/height;points[k+2]=tone;points[k+3]=Math.max(.001,Math.min(.999,(y-owner.y)/owner.height));order[i]=i;
 }
 order.sort((a,b)=>points[a*4]-points[b*4]);
 for(let i=0;i<N;i++){const k=i*4,j=order[i]*4;array[k]=points[j];array[k+1]=points[j+1];array[k+2]=points[j+2];array[k+3]=points[j+3];}
}
function uploadTargets(){
 if(!gl)return;
 makeTargets(from,ta);makeTargets(to,tb);gl.bindVertexArray(vao);
 gl.bindBuffer(gl.ARRAY_BUFFER,targetA);gl.bufferData(gl.ARRAY_BUFFER,ta,gl.STATIC_DRAW);gl.enableVertexAttribArray(1);gl.vertexAttribPointer(1,4,gl.FLOAT,false,0,0);
 gl.bindBuffer(gl.ARRAY_BUFFER,targetB);gl.bufferData(gl.ARRAY_BUFFER,tb,gl.STATIC_DRAW);gl.enableVertexAttribArray(2);gl.vertexAttribPointer(2,4,gl.FLOAT,false,0,0);
}
// V5's low-pass and half-strength shader coefficients, driven by host pointer input.
let pointerX=.5,pointerY=.5,pointerAimX=.5,pointerAimY=.5,pointerEnergy=0,pointerAimEnergy=0,pointerSpeed=0,pointerAimSpeed=0;
let lastHand=null,pointerChanged=false,pointerQuiet=0,pointerElapsed=0;
function resetReaction(){pointerEnergy=pointerAimEnergy=pointerSpeed=pointerAimSpeed=0;pointerChanged=false;lastHand=null;}
function react(dt){
 if(reduced){resetReaction();return;}
 pointerElapsed+=dt;
 if(pointerChanged){
  pointerAimX=hand.x/width;pointerAimY=hand.y/height;
  pointerAimSpeed=lastHand?Math.min(1,Math.hypot(pointerAimX-lastHand.x,pointerAimY-lastHand.y)/Math.max(.008,pointerElapsed)*.18):0;
  if(pointerEnergy<.01){pointerX=pointerAimX;pointerY=pointerAimY;}
  lastHand={x:pointerAimX,y:pointerAimY};pointerElapsed=0;pointerQuiet=0;pointerChanged=false;
 }
 pointerQuiet+=dt;pointerAimEnergy=hand.strength;
 if(!hand.strength||pointerQuiet>.12){pointerAimEnergy*=Math.exp(-pointerQuiet*1.6);pointerAimSpeed*=Math.exp(-dt*3.);}
 const follow=1-Math.exp(-dt*3.2),relax=1-Math.exp(-dt*1.8);
 pointerX+=(pointerAimX-pointerX)*follow;pointerY+=(pointerAimY-pointerY)*follow;
 pointerEnergy+=(pointerAimEnergy-pointerEnergy)*relax;pointerSpeed+=(pointerAimSpeed-pointerSpeed)*follow;
}

function render(f){
 const source=f.from,destination=f.to,moment=animation?.name,z=f.active?clamp(f.t):1;
 let skyAlpha=0,morph=0,layout=0,swoop=0,arrive=1,exit=0,art=0,horizon=0,skyCut=0,handoff=0;
 // The host supplies normalized progress and owns duration, HTML and crossfades.
 if(reduced){skyAlpha=1;art=1;horizon=1;}
 else if(!f.active||z===1){if(destination==='home'){skyAlpha=1;art=1;horizon=1;}}
 else if(moment==='launch'||moment==='frompage'&&destination==='home'){
  skyAlpha=smooth(0,.56,z);arrive=ease(smooth(0,.94,z));art=smooth(.02,.28,z);horizon=smooth(.12,.84,z);
 }else if(moment==='open'){
  swoop=Math.sin(Math.PI*smooth(0,.70,z))*.8;
  morph=ease(smooth(.12,.69,z));skyAlpha=1-smooth(.36,.74,z);horizon=1-smooth(.04,.44,z);
  const resolve=smooth(.86,.98,z);handoff=resolve;art=1;layout=1;
 }else if(moment==='home'){
  const release=1-smooth(0,.20,z);
  handoff=release;morph=1-ease(smooth(.12,.84,z));swoop=Math.sin(Math.PI*smooth(.1,.85,z))*.38;
  skyAlpha=smooth(.09,.76,z);art=smooth(0,.16,z);horizon=smooth(.34,.94,z);
 }else if(moment==='switch'){
  const release=1-smooth(0,.18,z),resolve=smooth(.86,.995,z);
  layout=z<.46?0:1;
  morph=z<.46?1-ease(smooth(.08,.43,z)):ease(smooth(.48,.77,z));
  swoop=Math.sin(Math.PI*smooth(.1,.83,z))*.28;skyAlpha=smooth(.12,.36,z)*(1-smooth(.55,.80,z))*.76;
  handoff=z<.46?release:resolve;art=smooth(0,.12,z);
 }else if(moment==='frompage'){
  skyAlpha=smooth(0,.32,z)*(1-smooth(.43,.79,z));
  arrive=ease(smooth(0,.32,z));swoop=Math.sin(Math.PI*smooth(.05,.73,z))*.44;
  morph=ease(smooth(.25,.73,z));const resolve=smooth(.86,.995,z);
  handoff=resolve;art=smooth(.01,.19,z);layout=1;
 }else if(moment==='topage'){
  exit=ease(z);skyCut=exit;
  if(source==='home'){skyAlpha=1;horizon=1-smooth(0,.6,z);}
  else{morph=1-ease(smooth(0,.64,z));}
  art=(source==='home'?1:smooth(0,.12,z))*(1-smooth(.28,.95,z));
 }
 const dt=previousTime===null?0:Math.max(0,Math.min(f.time-previousTime,.05));previousTime=f.time;react(dt);
 const tick=reduced?0:Math.sin(clamp(f.tickAge/.64)*Math.PI);
 gl.bindFramebuffer(gl.FRAMEBUFFER,null);gl.blendFunc(gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
 gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
 if(skyAlpha*f.art>.0001){
  gl.useProgram(skyProgram);gl.bindVertexArray(skyVAO);gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,skyTexture);
  gl.uniform1f(skyLocations.flock,0);gl.uniform1i(skyLocations.image,0);gl.uniform1f(skyLocations.opacity,skyAlpha*f.art);gl.uniform1f(skyLocations.cut,skyCut);gl.drawArrays(gl.TRIANGLES,0,3);
 }
 if(art*f.art>.0001){
  // The prototype blends birds into transparency before the browser places them over the sky.
  gl.bindFramebuffer(gl.FRAMEBUFFER,flockTarget);gl.clear(gl.COLOR_BUFFER_BIT);gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);
  gl.useProgram(program);gl.bindVertexArray(vao);
  gl.uniform1f(locations.time,reduced?12:f.time+12);gl.uniform1f(locations.morph,morph);gl.uniform1f(locations.layoutMix,layout);
  gl.uniform1f(locations.swoop,swoop);gl.uniform1f(locations.arrive,arrive);gl.uniform1f(locations.exitAmount,exit);gl.uniform1f(locations.alpha,art*f.art);
  gl.uniform1f(locations.pixelRatio,scale);gl.uniform1f(locations.lightTheme,light?1:0);gl.uniform1f(locations.horizon,horizon);gl.uniform1f(locations.tick,tick);gl.uniform1f(locations.handoff,handoff);
  gl.uniform1f(locations.aspect,width/height);
  gl.uniform4f(locations.predator,pointerX,pointerY,pointerEnergy,pointerSpeed);
  // The host has no click channel; only its gentle pointer input is used.
  gl.uniform4f(locations.impulse,.5,.5,0,10);
  gl.drawArrays(gl.POINTS,0,TOTAL);
  gl.bindFramebuffer(gl.FRAMEBUFFER,null);gl.blendFunc(gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
  gl.useProgram(skyProgram);gl.bindVertexArray(skyVAO);gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,flockTexture);
  gl.uniform1i(skyLocations.image,0);gl.uniform1f(skyLocations.opacity,1);gl.uniform1f(skyLocations.cut,0);gl.uniform1f(skyLocations.flock,1);gl.drawArrays(gl.TRIANGLES,0,3);
 }
}
return {
 mount(options){
  canvas=options.canvas;gpu=EpochThemeGPU.device(canvas,{premultipliedAlpha:true});gl=gpu.gl;
  program=gpu.program(vertex,fragment);gl.useProgram(program);
  vao=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(vao);
  const buffer=gpu.own('Buffer',gl.createBuffer());gl.bindBuffer(gl.ARRAY_BUFFER,buffer);gl.bufferData(gl.ARRAY_BUFFER,seeds,gl.STATIC_DRAW);gl.enableVertexAttribArray(0);gl.vertexAttribPointer(0,4,gl.FLOAT,false,0,0);
  targetA=gpu.own('Buffer',gl.createBuffer());targetB=gpu.own('Buffer',gl.createBuffer());locations={};
  for(const name of ['time','morph','layoutMix','swoop','arrive','exitAmount','alpha','pixelRatio','lightTheme','horizon','tick','handoff','aspect','predator','impulse'])locations[name]=gl.getUniformLocation(program,name);
  skyProgram=gpu.program(skyVertex,skyFragment);skyVAO=gpu.own('VertexArray',gl.createVertexArray());skyTexture=gpu.texture();skyLocations={};
  for(const name of ['image','opacity','cut','flock'])skyLocations[name]=gl.getUniformLocation(skyProgram,name);
  flockTexture=gpu.texture();flockTarget=gpu.own('Framebuffer',gl.createFramebuffer());
  gl.disable(gl.DEPTH_TEST);gl.enable(gl.BLEND);gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);previousTime=null;
 },
 resize(size){width=size.width;height=size.height;scale=size.ratio;gl.viewport(0,0,canvas.width,canvas.height);
  gl.bindTexture(gl.TEXTURE_2D,flockTexture);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,canvas.width,canvas.height,0,gl.RGBA,gl.UNSIGNED_BYTE,null);
  gl.bindFramebuffer(gl.FRAMEBUFFER,flockTarget);gl.framebufferTexture2D(gl.FRAMEBUFFER,gl.COLOR_ATTACHMENT0,gl.TEXTURE_2D,flockTexture,0);
  if(gl.checkFramebufferStatus(gl.FRAMEBUFFER)!==gl.FRAMEBUFFER_COMPLETE)throw Error('Incomplete flock layer');
  gl.bindFramebuffer(gl.FRAMEBUFFER,null);paintSky();uploadTargets();},
 theme(value){const next=value==='light';if(next!==light){light=next;if(gl){paintSky();uploadTargets();}}},
 moment(name,source,target,durations){animation={name,duration:durations[name]};from=source.rects||[];to=target.rects||[];uploadTargets();},
 frame(f){if(gl)render(f);},
 pointer(value){if(value.x!==hand.x||value.y!==hand.y)pointerChanged=true;hand=value;},
 reducedMotion(value){reduced=value;if(value)resetReaction();},
 dispose(){gpu?.dispose();gpu=gl=canvas=flockTarget=flockTexture=null;previousTime=null;resetReaction();}
};
};
})();
