/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Flip-dot v3's approved disc mechanism and gallery wall, driven only by the Dotted host.
(() => {
'use strict';
window.EpochDesigns['flipdot'] = () => {
let gpu, gl, canvas, program, vao, textures, mapCanvas, map;
let uniforms = {}, width = 1, height = 1, light = false, reduced = false;
let source = { state: 'home', rects: [] }, target = source, animation = null;
let clockText = '', previousTime = null, tickActive = false, dirty = true, wasActive = false;
let hand = { x: -10000, y: -10000, strength: 0 }, pointerX = -10000, pointerY = -10000;
let brushX = -10000, brushY = -10000, brushTailX = -10000, brushTailY = -10000;
let pointerSpeed = 0, brushEnergy = 0, brushSpeed = 0, captureEdge = 0, revealEdge = 0;
const COLS = 128, ROWS = 56;
const startRect = new Float32Array(4), pageRect = new Float32Array(4), currentRect = new Float32Array(4);
const sourceRect = new Float32Array(4), targetRect = new Float32Array(4);
const ripples = new Float32Array(16);
for (let i = 0; i < 4; i++) ripples[i * 4 + 2] = -100;
function clamp(x){return Math.max(0,Math.min(1,x));}
function spring(x){x=clamp(x);return (1-(1+9*x)*Math.exp(-9*x))/.9987659019591332;}
function easeRange(t,a,b){return spring((t-a)/(b-a));}
function copyRect(to,from){for(let i=0;i<4;i++)to[i]=from[i];}
function mixRect(a,b,t){for(let i=0;i<4;i++)currentRect[i]=a[i]+(b[i]-a[i])*t;}
function shutter(value,rect){const columns=Math.floor(clamp(value)*COLS)/COLS;return rect[0]-24+(rect[2]+48)*columns;}
function rectFor(surface){
 if(surface.state==='home'||surface.state==='blank')return startRect;
 if(surface.state!=='dashboard'||!surface.rects?.length)return pageRect;
 let left=Infinity,top=Infinity,right=-Infinity,bottom=-Infinity;
 for(const r of surface.rects){left=Math.min(left,r.x);top=Math.min(top,r.y);right=Math.max(right,r.x+r.width);bottom=Math.max(bottom,r.y+r.height);}
 return [left-17,top-17,Math.max(1,right-left+34),Math.max(1,bottom-top+34)];
}
function startMap(){
 map.fillStyle='#181917';map.fillRect(0,0,COLS,ROWS);
 map.save();map.font='300 42px "Helvetica Neue",Arial,sans-serif';
 map.textAlign='center';map.textBaseline='middle';map.fillStyle='#eeeae2';
 map.fillText(clockText,COLS*.5,ROWS*.51,COLS*.88);map.restore();
 return map.getImageData(0,0,COLS,ROWS);
}
function surfaceMap(surface){
 if(surface.state==='home'||surface.state==='blank')return startMap();
 const rect=rectFor(surface);
 map.fillStyle='#20201e';map.fillRect(0,0,COLS,ROWS);
 // Only measured card geometry enters the raster; pages never supply pixels or text.
 const ink=window.EpochThemeGPU.ink(surface.state==='dashboard'?surface.rects:[],width,height,light);
 const sx=ink.width/width,sy=ink.height/height;
 map.drawImage(ink,rect[0]*sx,rect[1]*sy,rect[2]*sx,rect[3]*sy,0,0,COLS,ROWS);
 return map.getImageData(0,0,COLS,ROWS);
}
function upload(index,image){
 gl.activeTexture(gl.TEXTURE0+index);gl.bindTexture(gl.TEXTURE_2D,textures[index]);
 gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,COLS,ROWS,0,gl.RGBA,gl.UNSIGNED_BYTE,image.data);
}
function sample(){
 if(!gl)return;
 copyRect(sourceRect,rectFor(source));copyRect(targetRect,rectFor(target));
 upload(0,surfaceMap(source));upload(1,surfaceMap(target));dirty=false;
}
function resetBrush(){brushEnergy=0;brushSpeed=0;pointerSpeed=0;pointerX=pointerY=brushX=brushY=brushTailX=brushTailY=-10000;}
function updateBrush(delta){
 if(reduced){resetBrush();return;}
 const smoothing=1-Math.exp(-delta*15);
 brushTailX=brushX;brushTailY=brushY;
 if(hand.strength>0){
  if(pointerX===-10000){brushX=brushTailX=hand.x;brushY=brushTailY=hand.y;}
  else pointerSpeed=Math.min(1,Math.hypot(hand.x-pointerX,hand.y-pointerY)/Math.max(8,delta*1000)/2);
  pointerX=hand.x;pointerY=hand.y;
 }
 brushX+=(pointerX-brushX)*smoothing;brushY+=(pointerY-brushY)*smoothing;
 const energy=clamp(hand.strength);
 brushEnergy+=(energy-brushEnergy)*(1-Math.exp(-delta*(energy?12:3.5)));
 brushSpeed+=(pointerSpeed-brushSpeed)*smoothing;pointerSpeed*=Math.exp(-delta*5);
}
const vertex=`#version 300 es
precision highp float;
precision highp int;
uniform vec2 uViewport;
uniform vec4 uRect,uBrush,uRipples[4];
uniform vec2 uBrushTail;
uniform float uTime,uAppear,uFlip,uExit,uIdle,uCoverage,uTick,uGallery,uStill;
uniform int uBoard;
uniform sampler2D uMap0,uMap1;
out vec2 vLocal;
flat out vec2 vCell;
flat out float vAngle,vAlpha,vRadius,vChanged,vGallery,vAccent;
const float PI=3.14159265;
const vec2 QUAD[6]=vec2[6](vec2(-1,-1),vec2(1,-1),vec2(-1,1),vec2(-1,1),vec2(1,-1),vec2(1,1));
float settle(float x){x=clamp(x,0.,1.);return (1.-(1.+9.*x)*exp(-9.*x))/.9987659;}
vec2 project(vec2 p,float z){
 float yaw=-.18*uGallery,tilt=.16*uGallery;
 vec3 a=vec3(p.x*cos(yaw)+z*sin(yaw),p.y,-p.x*sin(yaw)+z*cos(yaw));
 a=vec3(a.x,a.y*cos(tilt)-a.z*sin(tilt),a.y*sin(tilt)+a.z*cos(tilt));
 float perspective=uViewport.x*2.3/(uViewport.x*2.3+a.z);
 vec2 pos=a.xy*perspective;
 float roll=-.018*uGallery;
 return uRect.xy+uRect.zw*.5+mat2(cos(roll),sin(roll),-sin(roll),cos(roll))*pos;
}
void main(){
 vec2 q=QUAD[gl_VertexID];vGallery=uGallery;
 if(uBoard==2){
  gl_Position=vec4(q,0.,1.);vLocal=q*.5+.5;
  vAlpha=1.;vAngle=0.;vCell=vec2(0);vRadius=1.;vChanged=0.;vAccent=0.;return;
 }
 if(uBoard==1){
  vec2 halfSize=uRect.zw*.5+64.;
  vec2 p=project(q*halfSize,0.);
  gl_Position=vec4(p/uViewport*vec2(2.,-2.)+vec2(-1.,1.),.5,1.);
  vLocal=q*halfSize;vAlpha=uCoverage;vAngle=0.;vCell=vec2(0);vRadius=1.;vChanged=0.;vAccent=0.;return;
 }
 float col=float(gl_InstanceID%128),row=float(gl_InstanceID/128);
 vCell=vec2((col+.5)/128.,(row+.5)/56.);
 float stagger=vCell.x*.29+vCell.y*.065+sin(row*1.71)*.009;
 float appear=settle((uAppear-stagger*.65)/.30);
 float flipping=settle((uFlip-stagger)/.40);
 float exiting=settle((uExit-stagger*.65)/.24);
 vec3 a=texture(uMap0,vCell).rgb,b=texture(uMap1,vCell).rgb;
 if(uTick>0.)flipping=length(a-b)>.1?settle((uTick-vCell.x*.12)/.37):0.;
 vChanged=step(.5,flipping);
 vec2 uv=(vCell-.5)*vec2(2.28,1.);
 float t=uTime*.46;
 float field=sin(uv.x*5.8+uv.y*4.3-t)*.73
  +sin(uv.y*7.2-uv.x*2.1+t*.71)*.49
  +cos(length(uv-vec2(sin(t*.21)*.45,cos(t*.16)*.24))*12.7-t*1.27)*.39;
 float flow=PI*smoothstep(-.045,.045,field);
 // Long, calm intervals let the time become a temporary shape in the field.
 float cycle=mod(uTime,22.);
 float clock=smoothstep(2.5,4.6,cycle)*(1.-smoothstep(7.3,9.7,cycle));
 clock=max(clock,uStill);
 if(uTick>0.)clock=max(clock,1.-smoothstep(.65,1.5,uTick));
 float ink=step(.5,mix(a.r,b.r,vChanged));
 float galleryAngle=mix(flow,(1.-ink)*PI,clock);
 vAccent=(1.-clock)*smoothstep(.80,.97,sin(uv.x*2.3-uv.y*3.1+t*.24))
  *(1.-smoothstep(.04,.19,abs(field-.18)));
 vec2 center=project((vCell-.5)*uRect.zw,0.);
 vec2 segment=uBrush.xy-uBrushTail;
 float along=clamp(dot(center-uBrushTail,segment)/max(dot(segment,segment),1.),0.,1.);
 float brushDistance=length(center-(uBrushTail+segment*along))/uRect.z;
 float response=exp(-brushDistance*brushDistance/ .00165)*uBrush.z;
 galleryAngle+=response*(1.8+uBrush.w*.9);
 for(int i=0;i<4;i++){
  float age=uTime-uRipples[i].z;
  float d=length(center-uRipples[i].xy)/uRect.z;
  float ring=(d-age*.23)/.026;
  galleryAngle+=exp(-ring*ring)*exp(-max(age,0.)*1.55)*uRipples[i].w*2.65;
 }
 vAngle=(1.-appear)*PI*.5+flipping*PI*2.+exiting*PI*.5+mix(0.,galleryAngle,uGallery);
 vAlpha=appear*(1.-exiting)*uCoverage;
 float pitch=min(uRect.z/128.,uRect.w/56.);
 vRadius=pitch*.431;
 vec2 p=project((vCell-.5)*uRect.zw+q*vRadius*1.23,3.3*uGallery);
 gl_Position=vec4(p/uViewport*vec2(2.,-2.)+vec2(-1.,1.),0.,1.);
 vLocal=q*1.23;
}`;
const fragment=`#version 300 es
precision highp float;
precision highp int;
uniform vec4 uRect;
uniform float uCapture,uReveal,uRasterScale,uOpacity,uLight;
uniform vec2 uViewport;
uniform int uBoard;
uniform sampler2D uMap0,uMap1;
in vec2 vLocal;
flat in vec2 vCell;
flat in float vAngle,vAlpha,vRadius,vChanged,vGallery,vAccent;
out vec4 frag;
float roundbox(vec2 p,vec2 b,float r){vec2 q=abs(p)-b+r;return min(max(q.x,q.y),0.)+length(max(q,0.))-r;}
void main(){
 if(uBoard==2){
  // The prototype's CSS farthest-corner elliptical gallery wall, in both Looks.
  vec2 center=vec2(.40,mix(.25,.22,uLight));
  vec2 uv=vec2(vLocal.x,1.-vLocal.y);
  float radius=length((uv-center)/(max(center,1.-center)*sqrt(2.)));
  float stop=mix(.45,.58,uLight);
  vec3 a=mix(vec3(40.,39.,35.),vec3(250.,249.,246.),uLight)/255.;
  vec3 b=mix(vec3(22.,22.,20.),vec3(233.,231.,225.),uLight)/255.;
  vec3 c=mix(vec3(12.,12.,11.),vec3(212.,209.,201.),uLight)/255.;
  vec3 wall=radius<stop?mix(a,b,clamp(radius/stop,0.,1.)):mix(b,c,clamp((radius-stop)/(1.-stop),0.,1.));
  frag=vec4(wall,uOpacity);return;
 }
 float screenX=gl_FragCoord.x/uRasterScale;
 if(vAlpha<.001||screenX>uCapture||screenX<uReveal)discard;
 if(uBoard==1){
  vec2 halfSize=uRect.zw*.5;
  float d=roundbox(vLocal,halfSize,3.);
  float aa=max(fwidth(d),.55);
  float panel=1.-smoothstep(-aa,aa,d);
  float shadowD=roundbox(vLocal-vec2(13.,22.)*vGallery,halfSize,5.);
  float shadow=exp(-max(shadowD,0.)*.065)*.39*(1.-panel);
  vec2 uv=vLocal/uRect.zw+.5;
  float pool=exp(-dot((uv-vec2(.28,.12))*vec2(1.3,1.6),(uv-vec2(.28,.12))*vec2(1.3,1.6))*2.);
  vec3 col=vec3(.055,.058,.055)+pool*.025+uLight*.095;
  float rim=smoothstep(-7.,-1.,d);
  float bevel=smoothstep(-3.,-.8,d);
  col=mix(col,vec3(.13,.135,.126),rim*.7);
  col+=bevel*.045*(.5-vLocal.y/uRect.w);
  vec2 seam=abs(fract(uv*vec2(8.,4.)+.5)-.5);
  float joint=1.-smoothstep(.0007,.0025,min(seam.x,seam.y));
  col*=1.-joint*.17*(1.-rim);
  frag=vec4(col,panel*vAlpha*uOpacity);
  if(panel<.001)frag=vec4(vec3(.015),shadow*vAlpha*uOpacity);
  return;
 }
 vec2 p=vLocal;
 float c=cos(vAngle),s=sin(vAngle),h=.075;
 float z=-1.e5;vec3 normal=vec3(0);float face=0.;
 if(abs(c)>.0001){
  float signC=sign(c),cz=(signC*h-s*p.y)/c;
  float ly=c*p.y-s*cz;
  if(p.x*p.x+ly*ly<=1.){z=cz;normal=vec3(0.,s,c)*signC;face=signC;}
 }
 if(abs(s)>.0001&&abs(p.x)<1.){
  float a=sqrt(max(0.,1.-p.x*p.x));
  float z1=(c*p.y-a)/s,lz1=s*p.y+c*z1;
  if(abs(lz1)<=h&&z1>z){z=z1;normal=vec3(p.x,c*a,-s*a);face=0.;}
  float z2=(c*p.y+a)/s,lz2=s*p.y+c*z2;
  if(abs(lz2)<=h&&z2>z){z=z2;normal=vec3(p.x,-c*a,s*a);face=0.;}
 }
 float socket=1.-smoothstep(1.04,1.17,length(p));
 float castShade=(1.-smoothstep(.69,1.12,length(p-vec2(.10,.16))))*.5;
 if(z<-1.e4){
  float axle=(1.-smoothstep(.025,.065,abs(p.y)))*(1.-smoothstep(1.07,1.21,abs(p.x)));
  vec3 base=mix(vec3(.025,.028,.025),vec3(.20,.21,.19),axle*.6);
  frag=vec4(base,(socket*.61+castShade*.25+axle*.5)*vAlpha*uOpacity);return;
 }
 vec3 a=texture(uMap0,vCell).rgb,b=texture(uMap1,vCell).rgb;
 vec3 material=mix(a,b,vChanged);
 vec3 ivory=vec3(.83,.814,.763),graphite=vec3(.105,.114,.106);
 vec3 orange=vec3(.94,.255,.075);
 vec3 front=mix(ivory,orange,vAccent*.92);
 material=mix(material,front,vGallery);
 vec3 col=face>.5?material:face<-.5?graphite+vec3(.11)*uLight:vec3(.24,.25,.224);
 vec3 lamp=normalize(vec3(-.36,-.60,1.));
 float light=.46+.54*max(0.,dot(normal,lamp));
 vec2 uv=(vCell-vec2(.22,.12))*vec2(1.25,1.15);
 float pool=.82+.18*exp(-dot(uv,uv)*1.8);
 col*=light*pool;
 float localR=length(vec2(p.x,c*p.y-s*z));
 float edge=smoothstep(.91,1.,localR);
 col*=1.-edge*.25;
 float glint=pow(max(0.,dot(normal,normalize(vec3(-.22,-.53,1.)))),26.);
 col+=glint*(face>.5?.035:.085);
 col+=edge*(.045+.10*uLight)*max(0.,-p.y);
 float aa=clamp(fwidth(localR),.008,.18);
 float coverage=face!=0.?1.-smoothstep(1.-aa,1.,localR):1.;
 frag=vec4(col,vAlpha*coverage*uOpacity);
}`;
function drawBoard(appear,flip,exit,idle,coverage,tick,time,gallery,opacity){
 gl.useProgram(program);gl.bindVertexArray(vao);
 gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
 gl.uniform2f(uniforms.uViewport,width,height);gl.uniform4fv(uniforms.uRect,currentRect);
 gl.uniform1f(uniforms.uOpacity,opacity);gl.uniform1f(uniforms.uLight,light?1:0);
 gl.uniform1i(uniforms.uBoard,2);gl.drawArrays(gl.TRIANGLES,0,6);
 if(coverage<.001)return;
 gl.uniform1f(uniforms.uGallery,gallery);gl.uniform1f(uniforms.uStill,reduced?1:0);
 gl.uniform4f(uniforms.uBrush,brushX,brushY,brushEnergy,brushSpeed);gl.uniform2f(uniforms.uBrushTail,brushTailX,brushTailY);
 gl.uniform4fv(uniforms['uRipples[0]'],ripples);
 gl.uniform1f(uniforms.uCapture,captureEdge);gl.uniform1f(uniforms.uReveal,revealEdge);gl.uniform1f(uniforms.uRasterScale,canvas.width/width);
 gl.uniform1f(uniforms.uTime,time);gl.uniform1f(uniforms.uAppear,appear);gl.uniform1f(uniforms.uFlip,flip);gl.uniform1f(uniforms.uExit,exit);gl.uniform1f(uniforms.uIdle,idle);gl.uniform1f(uniforms.uCoverage,coverage);gl.uniform1f(uniforms.uTick,tick);
 gl.uniform1i(uniforms.uBoard,1);gl.drawArrays(gl.TRIANGLES,0,6);
 gl.uniform1i(uniforms.uBoard,0);gl.drawArraysInstanced(gl.TRIANGLES,0,6,COLS*ROWS);
}
return {
 mount(options){
  canvas=options.canvas;gpu=window.EpochThemeGPU.device(canvas);gl=gpu.gl;
  program=gpu.program(vertex,fragment);gl.useProgram(program);
  vao=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(vao);
  uniforms={};for(const name of ['uViewport','uRect','uTime','uAppear','uFlip','uExit','uIdle','uCoverage','uBoard','uMap0','uMap1','uTick','uCapture','uReveal','uRasterScale','uGallery','uStill','uBrush','uBrushTail','uRipples[0]','uOpacity','uLight'])uniforms[name]=gl.getUniformLocation(program,name);
  textures=[gpu.texture(),gpu.texture()];
  for(let i=0;i<2;i++){
   gl.activeTexture(gl.TEXTURE0+i);gl.bindTexture(gl.TEXTURE_2D,textures[i]);
   gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.NEAREST);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.NEAREST);
  }
  gl.uniform1i(uniforms.uMap0,0);gl.uniform1i(uniforms.uMap1,1);
  gl.enable(gl.BLEND);gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);
  mapCanvas=document.createElement('canvas');mapCanvas.width=COLS;mapCanvas.height=ROWS;
  map=mapCanvas.getContext('2d',{willReadFrequently:true});dirty=true;previousTime=null;
 },
 resize(size){
  width=size.width;height=size.height;gl.viewport(0,0,canvas.width,canvas.height);
  const bw=Math.min(2300,width*.88,height*1.68),bh=bw*ROWS/COLS;
  startRect[0]=(width-bw)/2;startRect[1]=height*.49-bh/2;startRect[2]=bw;startRect[3]=bh;
  pageRect[0]=0;pageRect[1]=0;pageRect[2]=width;pageRect[3]=height;dirty=true;
 },
 theme(value){const next=value==='light';if(next!==light){light=next;dirty=true;}},
 moment(name,from,to,durations){animation={name,duration:durations[name]};source=from;target=to;tickActive=false;dirty=true;},
 pointer(value){hand=value;},
 reducedMotion(value){if(reduced!==value)dirty=true;reduced=value;if(reduced)resetBrush();},
 frame(f){
  if(!gl)return;
  const delta=previousTime===null?0:Math.max(0,Math.min(.05,f.time-previousTime));previousTime=f.time;
  updateBrush(delta);
  if(wasActive&&!f.active){dirty=true;tickActive=false;}wasActive=f.active;
  const next=f.scene?.time||'';
  if(next!==clockText){
   if(clockText&&next&&!f.active&&!reduced&&f.to==='home'&&!dirty){
    upload(0,startMap());clockText=next;upload(1,startMap());tickActive=true;
   }else{clockText=next;dirty=true;tickActive=false;}
  }
  if(dirty){
   if(!f.active&&f.to==='home'||reduced&&(f.from==='home'||f.to==='home')){
    const image=startMap();upload(0,image);upload(1,image);dirty=false;
   }else sample();
   tickActive=false;
  }
  captureEdge=width+48;revealEdge=-48;
  if(!f.active||reduced){
   const home=f.to==='home'||reduced&&f.from==='home';
   copyRect(currentRect,home?startRect:rectFor(target));
   const tick=tickActive&&!reduced?Math.max(.0001,f.tickAge):0;
   drawBoard(1,0,0,home&&!reduced?1:0,home?1:0,tick,reduced?0:f.time,home?1:0,f.art);
   if(tick>1.5){tickActive=false;const image=startMap();upload(0,image);upload(1,image);}
   return;
  }
  const p=clamp(f.t),name=animation?.name;
  let appear=1,flip=0,exit=0,coverage=1,idle=0,capture=1,reveal=0;
  if(name==='launch'){
   copyRect(currentRect,startRect);appear=easeRange(p,.05,.89)*.65;
   coverage=easeRange(p,0,.18);
  }else if(name==='open'){
   mixRect(sourceRect,targetRect,easeRange(p,.04,.67));
   flip=Math.max(0,(p-.04)*1.12);exit=Math.max(0,(p-.65)*1.30);
   reveal=easeRange(p,.72,1);
  }else if(name==='home'){
   capture=easeRange(p,0,.23);appear=1;
   mixRect(sourceRect,targetRect,easeRange(p,.19,.92));
   flip=Math.max(0,(p-.15)*1.25);
  }else if(name==='switch'){
   // The host can switch between differently sized real dashboard layouts.
   mixRect(sourceRect,targetRect,easeRange(p,.04,.67));capture=easeRange(p,0,.23);
   flip=Math.max(0,(p-.16)*1.35);exit=Math.max(0,(p-.65)*1.45);
   reveal=easeRange(p,.71,1);
  }else if(name==='frompage'){
   capture=easeRange(p,0,.29);appear=1;
   mixRect(sourceRect,targetRect,easeRange(p,.29,.82));
   flip=Math.max(0,(p-.18)*1.33);exit=Math.max(0,(p-.70)*1.56);
   reveal=easeRange(p,.77,1);
  }else if(name==='topage'){
   copyRect(currentRect,sourceRect);capture=easeRange(p,0,.20);
   exit=easeRange(p,.07,.90)*.51;reveal=easeRange(p,.12,1);
  }else copyRect(currentRect,rectFor(target));
  if(capture<1)captureEdge=shutter(capture,sourceRect);
  if(reveal>0)revealEdge=shutter(reveal,target.state==='page'?sourceRect:targetRect);
  const gallery=name==='launch'?1:name==='home'?easeRange(p,.19,.92):
   name==='frompage'&&target.state==='home'?easeRange(p,.29,.82):source.state==='home'?1-easeRange(p,.04,.67):0;
  drawBoard(appear,flip,exit,idle,coverage,0,f.time,gallery,f.art);
 },
 dispose(){gpu?.dispose();gpu=gl=canvas=program=vao=textures=map=mapCanvas=null;uniforms={};previousTime=null;tickActive=wasActive=false;dirty=true;resetBrush();}
};
};
})();
