/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Terrain v4's approved survey, atmosphere and choreography, driven by the theme host.
(() => {
'use strict';
window.EpochDesigns['terrain'] = () => {
let gpu,gl,canvas,light=false,reduced=false,width=1,height=1,pixelRatio=1,idleTime=0;
let sourceRects=[],targetRects=[],animation=null,previousTime=null,hand={x:0,y:0,strength:0};
const frame={morph:0,alpha:1,arrival:1,layout:0,glide:0,sweep:0,tick:0,fold:0,exit:0};
const clamp = x => Math.max(0,Math.min(1,x));
const smooth = x => {x=clamp(x);return x*x*(3-2*x);};
const range = (x,a,b) => smooth((x-a)/(b-a));
// Quintic ease has zero velocity and acceleration at both ends: no spring overshoot.
const ease = x => {x=clamp(x);return x*x*x*(x*(x*6-15)+10);};
const out = x => 1-Math.pow(1-clamp(x),4);
let pointerX=0,pointerY=0,pointerTargetX=0,pointerTargetY=0,pointerEnergy=0,pointerTargetEnergy=0,pointerSpeed=0;
let pointerVX=0,pointerVY=0,pointerVelocity=0,pointerLastX=0,pointerLastY=0,pointerLastTime=0;
let clickX=0,clickY=0,clickAge=10,rippleX=0,rippleY=0,rippleAge=10,rippleStrength=0;
let pickX=0,pickZ=0,pointerInside=false,pointerSeeded=false;
let cameraX=-8,cameraY=29,cameraZ=-33,viewCo=1,viewSi=0,viewCt=1,viewSt=0,extent=1;
function resetPointer(){
 pointerEnergy=0;pointerTargetEnergy=0;pointerVelocity=0;pointerVX=0;pointerVY=0;pointerSpeed=0;
 clickAge=10;rippleAge=10;rippleStrength=0;pointerInside=false;pointerSeeded=false;pointerLastTime=0;
}
// Invert the survey camera and intersect the first visible height-field crossing.
function pickGround(x,y){
 const vx=x*width/height/1.82,vy=(y+.035)/1.82;
 const f=vy*viewSt+viewCt,dx=vx*viewCo+f*viewSi,dy=vy*viewCt-viewSt,dz=-vx*viewSi+f*viewCo;
 let previous=1;
 for(let d=1;d<280;d+=.8){
  const wx=cameraX+dx*d,wz=cameraZ+dz*d;
  const bx=Math.abs(wx)<=66?wx:Math.sign(wx)*(66+(Math.abs(wx)-66)/extent);
  if(wz<FRONT||wz>FRONT+WORLD_Z||Math.abs(bx)>WORLD_X*.5){previous=d;continue;}
  if(cameraY+dy*d<=heightAt(bx,wz)){
   let lo=previous,hi=d;
   for(let k=0;k<9;k++){
    const mid=(lo+hi)*.5,mx=cameraX+dx*mid,mz=cameraZ+dz*mid;
    const baseX=Math.abs(mx)<=66?mx:Math.sign(mx)*(66+(Math.abs(mx)-66)/extent);
    if(cameraY+dy*mid>heightAt(baseX,mz))lo=mid;else hi=mid;
   }
   pickX=cameraX+dx*(lo+hi)*.5;pickZ=cameraZ+dz*(lo+hi)*.5;return true;
  }previous=d;
 }return false;
}
// Host strength replaces event/leave scheduling; retain v4's half-strength swell and springs.
function updatePointer(dt){
 clickAge+=dt;rippleAge+=dt;
 if(reduced||frame.alpha<.01||frame.morph>.5||hand.strength<=.0001){pointerTargetEnergy=0;pointerInside=false;}
 else {
  const moved=!pointerInside||hand.x!==pointerLastX||hand.y!==pointerLastY;
  let speed=0;
  if(moved){
   const ms=Math.max(16,(idleTime-pointerLastTime)*1000);
   speed=pointerInside?Math.min(1,Math.hypot(hand.x-pointerLastX,hand.y-pointerLastY)/ms*.35):0;
   pointerLastX=hand.x;pointerLastY=hand.y;pointerLastTime=idleTime;
  }
  pointerInside=true;
  if(pickGround(hand.x/width*2-1,1-hand.y/height*2)){
   pointerTargetX=pickX;pointerTargetY=pickZ;
   pointerTargetEnergy=(.36+speed*.14)*clamp(hand.strength/.6);
   if(!pointerSeeded||pointerEnergy<.002){pointerX=pickX;pointerY=pickZ;pointerVX=0;pointerVY=0;pointerSeeded=true;}
   pointerSpeed=Math.max(pointerSpeed,speed);
   if(speed>.45&&rippleAge>=4){rippleX=pickX;rippleY=pickZ;rippleAge=0;rippleStrength=speed*.5;}
  }else pointerTargetEnergy=0;
 }
 const omega=10,decay=Math.exp(-omega*dt),dx=pointerX-pointerTargetX,dy=pointerY-pointerTargetY;
 const tx=(pointerVX+omega*dx)*dt,ty=(pointerVY+omega*dy)*dt;
 pointerX=pointerTargetX+(dx+tx)*decay;pointerY=pointerTargetY+(dy+ty)*decay;
 pointerVX=(pointerVX-omega*tx)*decay;pointerVY=(pointerVY-omega*ty)*decay;
 const w=pointerTargetEnergy>pointerEnergy?12:5,d=pointerEnergy-pointerTargetEnergy,tmp=(pointerVelocity+w*d)*dt,e=Math.exp(-w*dt);
 pointerEnergy=pointerTargetEnergy+(d+tmp)*e;pointerVelocity=(pointerVelocity-w*tmp)*e;
 pointerSpeed*=Math.exp(-dt*2.5);
}
function rest(state){
 frame.morph=0;frame.alpha=state==='home'?1:0;frame.arrival=1;frame.layout=0;
 frame.glide=0;frame.fold=0;frame.sweep=0;frame.exit=0;
}
// The host owns HTML reveals and total durations; p is its normalized moment progress.
function sample(name,p,from,to){
 frame.alpha=1;frame.arrival=1;frame.glide=0;frame.fold=0;frame.sweep=p;frame.exit=0;
 if(name==='launch'){
  frame.morph=0;frame.arrival=out(p);frame.alpha=range(p,0,.24);frame.glide=(1-ease(p))*.25;frame.layout=0;
 }else if(name==='open'){
  const f=ease((p-.08)/.72);frame.morph=f;frame.glide=ease(p);frame.layout=1;frame.alpha=1-range(p,.70,1);
 }else if(name==='home'){
  const r=1-p;frame.morph=ease((r-.03)/.78);frame.layout=0;frame.glide=1-ease(p);frame.alpha=range(p,0,.20);
 }else if(name==='switch'){
  frame.layout=ease((p-.17)/.66);
  frame.morph=1-.30*Math.sin(Math.PI*p)*Math.sin(Math.PI*p);frame.fold=Math.sin(Math.PI*p);frame.glide=.3;frame.alpha=range(p,0,.24)*(1-range(p,.72,1));
 }else if(name==='frompage'){
  frame.arrival=out(p/.46);frame.morph=.20+.80*ease((p-.19)/.67);frame.layout=1;frame.glide=ease(p);frame.alpha=range(p,0,.20)*(1-range(p,.76,1));
  // A page-to-home arrival has no card destination; keep the same rising survey.
  if(to==='home'){frame.morph=0;frame.glide=(1-ease(p))*.25;frame.alpha=range(p,0,.20);}
 }else if(name==='topage'){
  if(from==='page'){frame.alpha=0;return;}
  const isStart=from==='home';
  frame.morph=isStart?.14*out(p):1-.07*out(p);
  frame.layout=0;frame.alpha=(isStart?1:range(p,0,.20)*.65)*(1-ease(p));frame.sweep=p;frame.exit=ease(p);frame.glide=out(p)*.7;
 }
}
// Geometry, normals, rock texture, terrain shadows and contour segments are baked once.
// The frame loop only changes scalar uniforms and submits existing buffers.
let program,vao,uniforms,skyProgram,skyUniforms,skyVAO,lineVAO,indexBuffer;
let indexCount=0,lineCount=0,vertexBuffer,terrainBuffer,lineUV,lineData;
let fogProgram,fogUniforms,heightTexture,ringProgram,ringUniforms;
const NX=769,NY=513,COUNT=NX*NY;
const data=new Float32Array(COUNT*6),terrain=new Float32Array(COUNT*8);
const heights=new Float32Array(COUNT);
const WORLD_X=384,WORLD_Z=290,FRONT=-70;
// Dense original survey in the centre; sparse skirts extend below and beyond the camera.
function worldX(u){const s=u*2-1,a=Math.abs(s);return Math.sign(s)*(a<=.82?a*66/.82:66+(a-.82)*126/.18);}
function worldZ(v){const q=1-v;return q<.16?-70+q*62/.16:q<.86?-8+(q-.16)*150/.70:142+(q-.86)*78/.14;}
function gridX(x){const a=Math.abs(x);return .5+Math.sign(x)*(a<=66?a*.82/66:.82+(a-66)*.18/126)*.5;}
function gridY(z){return 1-(z<-8?(z+70)*.16/62:z<142?.16+(z+8)*.70/150:.86+(z-142)*.14/78);}
function hash(x,y){let n=Math.imul(x,374761393)+Math.imul(y,668265263);n=Math.imul(n^(n>>>13),1274126177);return ((n^(n>>>16))>>>0)/4294967295;}
function noise(x,y){
  const ix=Math.floor(x),iy=Math.floor(y),fx=x-ix,fy=y-iy;
  const a=fx*fx*(3-2*fx),b=fy*fy*(3-2*fy);
  return (hash(ix,iy)*(1-a)+hash(ix+1,iy)*a)*(1-b)+(hash(ix,iy+1)*(1-a)+hash(ix+1,iy+1)*a)*b;
}
function mountain(x,z){
  const wx=x+(noise(x*.042+21,z*.042+13)-.5)*9;
  const wz=z+(noise(x*.038-6,z*.038+17)-.5)*8;
  const valley=2+Math.sin(wz*.038)*7+wz*.055;
  const left=valley-24-5*Math.sin(wz*.062);
  const right=valley+23+4*Math.sin(wz*.071+1.5);
  const l=(25+8*Math.sin(wz*.077+1.0)+5*(noise(wz*.11,11)-.5))*Math.exp(-Math.pow(Math.abs(wx-left)/16,1.45));
  const r=(28+8*Math.sin(wz*.065-1.0)+6*(noise(wz*.09,36)-.5))*Math.exp(-Math.pow(Math.abs(wx-right)/16,1.5));
  const back=30*Math.exp(-Math.pow((wx+8)/23,2)-Math.pow((wz-112)/30,2));
  const shape=Math.max(l,r,back);
  let detail=0,amp=5.2,f=.105,weight=1;
  for(let k=0;k<6;k++){
    const ridge=1-Math.abs(noise(wx*f+31,wz*f+7)*2-1);
    detail+=(ridge*ridge-.55)*amp*weight;
    weight=.5+.5*ridge;f*=2.09;amp*=.48;
  }
  const floor=1.0+noise(x*.10,z*.10)*.6;
  return floor+Math.max(0,shape+detail*Math.min(1,shape*.12));
}
for(let y=0;y<NY;y++)for(let x=0;x<NX;x++){
  const i=y*NX+x,u=x/(NX-1),v=y/(NY-1),wx=worldX(u),wz=worldZ(v);
  data[i*6]=u;data[i*6+1]=v;heights[i]=mountain(wx,wz);
}
function heightAt(x,z){
  const gx=Math.max(0,Math.min(NX-1.001,gridX(x)*(NX-1)));
  const gy=Math.max(0,Math.min(NY-1.001,gridY(z)*(NY-1)));
  const ix=Math.floor(gx),iy=Math.floor(gy),fx=gx-ix,fy=gy-iy,i=iy*NX+ix;
  return (heights[i]*(1-fx)+heights[i+1]*fx)*(1-fy)+(heights[i+NX]*(1-fx)+heights[i+NX+1]*fx)*fy;
}
for(let y=0;y<NY;y++)for(let x=0;x<NX;x++){
  const i=y*NX+x,j=i*8,wx=worldX(x/(NX-1)),wz=worldZ(y/(NY-1)),h=heights[i];
  const dx=(heights[y*NX+Math.max(0,x-1)]-heights[y*NX+Math.min(NX-1,x+1)])/(worldX(Math.min(NX-1,x+1)/(NX-1))-worldX(Math.max(0,x-1)/(NX-1)));
  const dz=(heights[Math.min(NY-1,y+1)*NX+x]-heights[Math.max(0,y-1)*NX+x])/(worldZ(Math.max(0,y-1)/(NY-1))-worldZ(Math.min(NY-1,y+1)/(NY-1)));
  const len=Math.hypot(dx,1,dz);
  let shadow=1;
  for(let k=1;k<=16;k++){
    const d=k*2.2;
    const obstruction=heightAt(wx+d*.78,wz+d*.62)-(h+d*.29);
    shadow=Math.min(shadow,Math.max(.10,1-obstruction/(.65+d*.065)));
    if(shadow<=.10)break;
  }
  terrain[j]=wx;terrain[j+1]=h;terrain[j+2]=wz;
  terrain[j+3]=dx/len;terrain[j+4]=1/len;terrain[j+5]=dz/len;
  terrain[j+6]=shadow;terrain[j+7]=noise(wx*2.3+59,wz*2.3-29);
}
const groundGLSL=`
uniform vec4 uPointer,uClick,uRipple;
uniform float uExtent;
float deform(vec2 p){
 float lift=0.0;
 if(uPointer.z>.0001){vec2 d=p-uPointer.xy;lift=exp(-dot(d,d)/100.0)*uPointer.z*2.6;}
 if(uRipple.w>.0001){
  float r=length(p-uRipple.xy)-uRipple.z*11.0;
  lift+=sin(r*1.15)*exp(-r*r/18.0)*exp(-uRipple.z*.85)*uRipple.w*.48*(1.0-smoothstep(3.0,4.0,uRipple.z));
 }
 if(uClick.w>.0001){
  float c=length(p-uClick.xy)-uClick.z*17.0;
  lift+=exp(-c*c/3.8)*exp(-uClick.z*.85)*uClick.w*.85*(1.0-smoothstep(2.2,3.0,uClick.z));
 }
 return lift;
}
float extendX(float x){return sign(x)*(min(abs(x),66.0)+max(abs(x)-66.0,0.0)*uExtent);}
vec2 heightUV(vec2 p){
 float x=abs(p.x),z=p.y;
 x=x<=66.0?x:66.0+(x-66.0)/uExtent;
 float u=.5+sign(p.x)*(x<=66.0?x*.82/66.0:.82+(x-66.0)*.18/126.0)*.5;
 float q=z<-8.0?(z+70.0)*.16/62.0:z<142.0?.16+(z+8.0)*.70/150.0:.86+(z-142.0)*.14/78.0;
 return vec2(u,1.0-q);
}
float extinction(float depth,float z){return (1.0-smoothstep(100.0,190.0,depth))*(1.0-smoothstep(145.0,195.0,z))*smoothstep(-70.0,-50.0,z);}
`;
const vertexSource=`#version 300 es
precision highp float;
layout(location=0) in vec2 aUV;
layout(location=1) in vec2 aA;
layout(location=2) in vec2 aB;
layout(location=3) in vec3 aTerrain;
layout(location=4) in vec3 aNormal;
layout(location=5) in vec2 aMatter;
uniform vec2 uResolution;
uniform vec4 uCamera,uView;
${groundGLSL}
uniform float uPixel,uTime,uMorph,uAlpha,uArrival,uLayout,uGlide,uTick,uFold,uSweep,uExit;
uniform highp int uLight,uPass;
out vec4 vColor;
void main(){
 float morph=uMorph;
 vec3 p=aTerrain;
 p.x=extendX(p.x);
 float lift=deform(p.xz)*(1.0-morph);
 p.y+=lift;
 float arrival=smoothstep(aUV.y*.30,aUV.y*.30+.64,uArrival);
 p.y-=pow(1.0-arrival,2.0)*7.0;
 vec3 rel=p-uCamera.xyz;
 float vx=rel.x*uView.x-rel.z*uView.y;
 float forward=rel.x*uView.y+rel.z*uView.x;
 float vy=rel.y*uView.z+forward*uView.w;
 float depth=forward*uView.z-rel.y*uView.w;
 float safeDepth=max(1.0,depth);
 float aspect=uResolution.x/uResolution.y;
 vec2 survey=vec2(vx*1.82/(safeDepth*aspect),vy*1.82/safeDepth-.035);
 vec2 target=mix(aA,aB,uLayout);
 // No dashboard target is supplied for a home-to-page exit.
 if(target.x< -2.0)target=survey;
 target.y+=sin(aUV.x*3.141593)*sin(aUV.y*3.141593)*uFold*.10*sin(aUV.x*6.283185+uLayout*2.0);
 float localMorph=clamp(morph+(aUV.y-.5)*.13*sin(morph*3.141593),0.0,1.0);
 vec2 pos=mix(survey,target,localMorph);
 pos.y-=(1.0-arrival)*.12+uExit*(.07+.07*aUV.x);
 float w=mix(safeDepth,40.0,localMorph);
 float ndcZ=mix(1.008368-2.008368/safeDepth,.95,localMorph);
 gl_Position=vec4(pos*w,(ndcZ-(uPass==0?0.0:.00014))*w,w);
 if(uPass==2){
  // Clip contour segments in homogeneous space instead of flattening near endpoints.
  gl_Position=mix(vec4(vx*1.82/aspect,vy*1.82-.035*depth,1.008368*depth-2.008368,depth),vec4(target*40.0,38.0,40.0),localMorph);
  gl_Position.y-=((1.0-arrival)*.12+uExit*(.07+.07*aUV.x))*gl_Position.w;
  gl_Position.z-=.00014*gl_Position.w;
 }
 float nearWeight=clamp(50.0/depth,.30,1.0);
 gl_PointSize=mix(clamp(1.30+nearWeight*.65,.9,2.0),1.13,morph)*uPixel;
 if(uPass==0){vColor=vec4(0.0);return;}
 vec2 fingerDelta=p.xz-uPointer.xy;
 float swell=uPointer.z>.0001?exp(-dot(fingerDelta,fingerDelta)/100.0)*uPointer.z*2.6*(1.0-morph):0.0;
 vec3 normal=normalize(aNormal+vec3(swell*fingerDelta.x/50.0,0.0,swell*fingerDelta.y/50.0)*aNormal.y);
 vec3 sun=normalize(vec3(.78,.29,.62));
 float diffuse=max(dot(normal,sun),0.0)*aMatter.x;
 float snow=smoothstep(13.0,31.0,p.y)*smoothstep(.45,.90,normal.y);
 float rock=(.19+diffuse*.61)*( .74+aMatter.y*.34)+snow*.19;
 vec3 view=normalize(uCamera.xyz-p);
 float rim=pow(1.0-max(dot(normal,view),0.0),3.0)*smoothstep(.08,.60,dot(normal,sun))*aMatter.x;
 rock+=rim*.40;
 float pulse=uClick.w>.0001?exp(-pow((length(p.xz-uClick.xy)-uClick.z*17.0)/1.9,2.0))*exp(-uClick.z*.85)*uClick.w*(1.0-smoothstep(2.2,3.0,uClick.z)):0.0;
 float minute=exp(-pow((aTerrain.z-uTick*160.0)/3.0,2.0))*(1.0-uTick)*step(.001,uTick);
 rock+=pulse*.09+minute*.14;
 // Fog follows elevation: low shelves remain suspended between the ridges.
 float distanceFog=1.0-exp(-max(depth-18.0,0.0)*.009);
 float shelf=exp(-pow((p.y-4.3-sin(p.x*.07+p.z*.035+uTime*.018)*1.25)/3.2,2.0));
 float valleyFog=shelf*(.30+.34*smoothstep(25.0,115.0,depth));
 float fog=clamp(distanceFog+valleyFog*(1.0-distanceFog),0.0,.90);
 vec3 fogInk=uLight==1?vec3(.956,.949,.931):vec3(.19,.205,.212);
 vec3 ink=uLight==1?vec3(.30-rock*.26):vec3(rock*.93,rock*.96,rock);
 ink=mix(ink,fogInk,uLight==1?fog*smoothstep(12.,80.,depth):fog);
 // Atmospheric extinction reaches zero well before any outer boundary can enter view.
 float edge=extinction(depth,p.z)*smoothstep(0.0,.045,aUV.x)*(1.0-smoothstep(.955,1.0,aUV.x));
 float alpha=arrival*uAlpha*mix(edge,.70,morph);
 ink=mix(ink,uLight==1?vec3(.30):vec3(.55),morph);
 if(uPass==2){
  ink=vec3(1.0,.353,.122);
  alpha*=clamp(swell/2.6+pulse,0.0,1.0)*.40*(1.0-morph)*(1.0-fog*.75)*(.7+diffuse*.3+pulse*.2);
 }
 alpha*=smoothstep(uExit*1.3-.30,uExit*1.3+.0001,aUV.y);
 vColor=vec4(ink,alpha);
 // Leave endpoints in place: relocating just one endpoint stretches a line across the screen.
 if(depth<1.1)vColor.a=0.0;
}`;
const fragmentSource=`#version 300 es
precision highp float;
in vec4 vColor;
uniform highp int uPass;
out vec4 color;
void main(){
 if(uPass==0){color=vec4(0.0);return;}
 float coverage=1.0;
 if(vColor.a<.001)discard;
 if(uPass==1){float radius=length(gl_PointCoord-.5);if(radius>.5)discard;coverage=1.0-smoothstep(.27,.50,radius);}
 color=vec4(vColor.rgb,vColor.a*coverage);
}`;
const skyVertex=`#version 300 es
precision highp float;
out vec2 vUV;
void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);vUV=p;gl_Position=vec4(p*2.0-1.0,0.99999,1.0);}`;
const skyFragment=`#version 300 es
precision highp float;
in vec2 vUV;
uniform float uAlpha,uTime,uAspect;
uniform highp int uLight;
out vec4 color;
void main(){
 vec2 uv=vUV;
 vec2 d=(uv-vec2(.78,.80))*vec2(uAspect,1.0);
 float glow=exp(-dot(d,d)*5.0);
 float horizon=exp(-pow((uv.y-.52)/.24,2.0));
 float veil=sin(uv.x*5.0+sin(uv.x*11.0)*.5+uv.y*21.0+uTime*.012)*.5+.5;
 float haze=exp(-pow((uv.y-.47-veil*.035)/.10,2.0));
 vec3 ink=mix(vec3(.035,.040,.043),vec3(.080,.086,.090),horizon);
 ink+=vec3(.075,.078,.079)*glow+vec3(.014,.017,.018)*haze;
 float sun=exp(-dot(d,d)*16000.0);
 ink+=vec3(.58,.58,.55)*sun;
 float vignette=1.0-.26*smoothstep(.35,.95,length((uv-.5)*vec2(1.0,.85)));
 ink*=vignette;
 if(uLight==1){ink=mix(vec3(.956,.949,.931),vec3(.83,.60,.37),1.-smoothstep(.007,.009,length(d)));}
 color=vec4(ink,uAlpha);
}`;
const fogVertex=`#version 300 es
precision highp float;
uniform vec4 uCamera,uView;
uniform float uAspect,uExtent;
out vec3 vWorld;
void main(){
 int k=gl_VertexID;
 vec2 corner=vec2(k==1||k==2||k==4?1.0:0.0,k>=2&&k<=4?1.0:0.0);
 vWorld=vec3((corner.x-.5)*(132.0+252.0*uExtent),2.8+float(gl_InstanceID)*1.7,corner.y*290.0-70.0);
 vec3 r=vWorld-uCamera.xyz;
 float x=r.x*uView.x-r.z*uView.y;
 float f=r.x*uView.y+r.z*uView.x;
 float y=r.y*uView.z+f*uView.w;
 float z=f*uView.z-r.y*uView.w;
 gl_Position=vec4(x*1.82/uAspect,y*1.82-.035*z,1.008368*z-2.008368,z);
}`;
const fogFragment=`#version 300 es
precision highp float;
in vec3 vWorld;
uniform sampler2D uHeights;
${groundGLSL}
uniform vec2 uResolution;
uniform float uAlpha,uTime;
uniform highp int uLight;
out vec4 color;
float hash(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
float noise(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+vec2(1)),f.x),f.y);}
void main(){
 vec2 uv=heightUV(vWorld.xz);
 float ground=texture(uHeights,uv).r+deform(vWorld.xz);
 float bank=smoothstep(.0,2.7,vWorld.y-ground);
 vec2 drift=vec2(uTime*.009,-uTime*.005);
 float cloud=noise(vWorld.xz*.072+drift)*.65+noise(vWorld.xz*.19-drift*.5)*.35;
 float density=smoothstep(.20,.80,cloud)*bank;
 density*=smoothstep(-30.0,18.0,vWorld.z)*(1.0-smoothstep(110.0,185.0,vWorld.z));
 density*=smoothstep(.0,.12,uv.x)*(1.0-smoothstep(.88,1.0,uv.x));
 float alpha=density*.24*uAlpha;
 vec3 ink=uLight==1?vec3(.83,.835,.82):vec3(.29,.315,.325);
 color=vec4(ink,alpha);
}`;
const ringVertex=`#version 300 es
precision highp float;
uniform vec4 uCamera,uView;
uniform float uAspect,uAlpha,uArrival;
uniform sampler2D uHeights;
${groundGLSL}
out float vAlpha;
float groundHeight(vec2 p){
 vec2 size=vec2(textureSize(uHeights,0)),g=clamp(heightUV(p),vec2(0),vec2(1))*(size-1.0);
 ivec2 i=ivec2(min(floor(g),size-2.0));vec2 f=g-vec2(i);
 return mix(mix(texelFetch(uHeights,i,0).r,texelFetch(uHeights,i+ivec2(1,0),0).r,f.x),mix(texelFetch(uHeights,i+ivec2(0,1),0).r,texelFetch(uHeights,i+ivec2(1,1),0).r,f.x),f.y);
}
void main(){
 float ring=float(gl_InstanceID==2?4:gl_InstanceID),angle=float(gl_VertexID)*6.28318530718/256.0;
 bool seismic=gl_InstanceID==2;
 float radius=seismic?uClick.z*17.0:3.1+ring*2.15;
 vec2 centre=seismic?uClick.xy:uPointer.xy;
 // Small variations keep the rings in the language of the baked topographic survey.
 radius*=1.0+.025*sin(angle*3.0+ring*.6)+.016*cos(angle*5.0-ring);
 vec2 xz=centre+vec2(cos(angle),sin(angle))*radius;
 float v=heightUV(xz).y,arrival=smoothstep(v*.30,v*.30+.64,uArrival);
 vec3 p=vec3(xz.x,groundHeight(xz)+deform(xz)+.025-pow(1.0-arrival,2.0)*7.0,xz.y);
 vec3 rel=p-uCamera.xyz;
 float x=rel.x*uView.x-rel.z*uView.y,f=rel.x*uView.y+rel.z*uView.x;
 float y=rel.y*uView.z+f*uView.w,z=f*uView.z-rel.y*uView.w;
 gl_Position=vec4(x*1.82/uAspect,y*1.82-.035*z,(1.008368-.00024)*z-2.008368,z);
 float strength=seismic?exp(-uClick.z*1.1)*uClick.w*(1.0-smoothstep(2.2,3.0,uClick.z)):uPointer.z*(.46-ring*.055);
 vAlpha=uAlpha*arrival*strength*extinction(z,p.z)*smoothstep(1.0,4.0,z);
}`;
const ringFragment=`#version 300 es
precision highp float;
in float vAlpha;
out vec4 color;
void main(){if(vAlpha<.002)discard;color=vec4(1.0,.353,.122,vAlpha);}`;
function attributes(uvBuffer,reliefBuffer){
 gl.bindBuffer(gl.ARRAY_BUFFER,uvBuffer);
 for(let i=0;i<3;i++){gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,2,gl.FLOAT,false,24,i*8);}
 gl.bindBuffer(gl.ARRAY_BUFFER,reliefBuffer);
 gl.enableVertexAttribArray(3);gl.vertexAttribPointer(3,3,gl.FLOAT,false,32,0);
 gl.enableVertexAttribArray(4);gl.vertexAttribPointer(4,3,gl.FLOAT,false,32,12);
 gl.enableVertexAttribArray(5);gl.vertexAttribPointer(5,2,gl.FLOAT,false,32,24);
}
const contourData=[],contourTerrain=[];
function contourVertex(a,b,level){
 const q=(level-heights[a])/(heights[b]-heights[a]);
 for(let k=0;k<6;k++)contourData.push(data[a*6+k]+(data[b*6+k]-data[a*6+k])*q);
 for(let k=0;k<8;k++)contourTerrain.push(terrain[a*8+k]+(terrain[b*8+k]-terrain[a*8+k])*q);
}
function contourTriangle(a,b,c,level){
 let first=-1,second=-1,third=-1,fourth=-1;
 if((heights[a]<level)!==(heights[b]<level)){first=a;second=b;}
 if((heights[b]<level)!==(heights[c]<level)){if(first<0){first=b;second=c;}else{third=b;fourth=c;}}
 if((heights[c]<level)!==(heights[a]<level)){if(first<0){first=c;second=a;}else{third=c;fourth=a;}}
 if(third>=0){contourVertex(first,second,level);contourVertex(third,fourth,level);}
}
function targetPoints(list,offset){
 const rects=list.filter(r=>r.width>0&&r.height>0);
 const ink=EpochThemeGPU.ink(rects,width,height,light);
 const image=ink.getContext('2d').getImageData(0,0,ink.width,ink.height);
 let total=0;for(const r of rects)total+=r.width*r.height;
 if(!total){for(let i=0;i<COUNT;i++){data[i*6+offset]=-3;data[i*6+offset+1]=-3;}return;}
 let base=0;
 for(let k=0;k<rects.length;k++){
  const r=rects[k],n=Math.min(COUNT-base,k===rects.length-1?COUNT-base:Math.round(COUNT*r.width*r.height/total));
  const cols=Math.max(2,Math.round(Math.sqrt(n*r.width/r.height))),rows=Math.ceil(n/cols);
  for(let j=0;j<n;j++){
   const yy=((Math.floor(j/cols)+.5)/rows)*r.height;
   const rr=Math.min(r.radius||12,r.width*.5,r.height*.5),dy=yy<rr?rr-yy:yy>r.height-rr?yy-(r.height-rr):0;
   const inset=dy?rr-Math.sqrt(Math.max(0,rr*rr-dy*dy)):0;
   const xx=inset+(j%cols+.5)/cols*(r.width-2*inset),index=(base+j)*6+offset;
   const px=r.x+xx,py=r.y+yy;
   const ix=Math.floor(px/width*image.width),iy=Math.floor(py/height*image.height);
   const visible=ix>=0&&iy>=0&&ix<image.width&&iy<image.height&&image.data[(iy*image.width+ix)*4+3]>0;
   data[index]=visible?px/width*2-1:3;data[index+1]=visible?1-py/height*2:3;
  }base+=n;
 }
}
function sampleTargets(){
 if(!gl)return;
 targetPoints(sourceRects,2);targetPoints(targetRects,4);
 gl.bindBuffer(gl.ARRAY_BUFFER,vertexBuffer);gl.bufferData(gl.ARRAY_BUFFER,data,gl.STATIC_DRAW);
 if(lineData){
  for(let j=0;j<lineData.length;j+=6){
   const i=(Math.round(lineData[j+1]*(NY-1))*NX+Math.round(lineData[j]*(NX-1)))*6;
   for(let k=2;k<6;k++)lineData[j+k]=data[i+k];
  }
  gl.bindBuffer(gl.ARRAY_BUFFER,lineUV);gl.bufferData(gl.ARRAY_BUFFER,lineData,gl.STATIC_DRAW);
 }
}
function mount(options){
 canvas=options.canvas;gpu=EpochThemeGPU.device(canvas);gl=gpu.gl;
 program=gpu.program(vertexSource,fragmentSource);skyProgram=gpu.program(skyVertex,skyFragment);fogProgram=gpu.program(fogVertex,fogFragment);ringProgram=gpu.program(ringVertex,ringFragment);
 vao=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(vao);
 vertexBuffer=gpu.own('Buffer',gl.createBuffer());terrainBuffer=gpu.own('Buffer',gl.createBuffer());
 gl.bindBuffer(gl.ARRAY_BUFFER,terrainBuffer);gl.bufferData(gl.ARRAY_BUFFER,terrain,gl.STATIC_DRAW);
 attributes(vertexBuffer,terrainBuffer);
 const indices=new Uint32Array((NX-1)*(NY-1)/4*6);let n=0;
 for(let y=0;y<NY-2;y+=2)for(let x=0;x<NX-2;x+=2){
  const a=y*NX+x,b=a+2,c=a+NX*2,d=c+2;
  indices[n++]=a;indices[n++]=b;indices[n++]=c;indices[n++]=b;indices[n++]=d;indices[n++]=c;
 }
 indexCount=n;indexBuffer=gpu.own('Buffer',gl.createBuffer());gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER,indexBuffer);gl.bufferData(gl.ELEMENT_ARRAY_BUFFER,indices,gl.STATIC_DRAW);
 for(let level=4.8;level<34;level+=4.8)for(let y=0;y<NY-2;y+=2)for(let x=0;x<NX-2;x+=2){
  const a=y*NX+x,b=a+2,c=a+NX*2,d=c+2;
  contourTriangle(a,b,c,level);contourTriangle(b,d,c,level);
 }
 lineCount=contourData.length/6;
 lineVAO=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(lineVAO);
 lineUV=gpu.own('Buffer',gl.createBuffer());const lineRelief=gpu.own('Buffer',gl.createBuffer());lineData=new Float32Array(contourData);
 gl.bindBuffer(gl.ARRAY_BUFFER,lineUV);gl.bufferData(gl.ARRAY_BUFFER,lineData,gl.STATIC_DRAW);
 gl.bindBuffer(gl.ARRAY_BUFFER,lineRelief);gl.bufferData(gl.ARRAY_BUFFER,new Float32Array(contourTerrain),gl.STATIC_DRAW);
 attributes(lineUV,lineRelief);contourData.length=0;contourTerrain.length=0;
 uniforms={};for(const name of ['Resolution','Pixel','Time','Morph','Alpha','Arrival','Layout','Glide','Light','Tick','Fold','Sweep','Exit','Camera','View','Pointer','Click','Ripple','Extent','Pass'])uniforms[name]=gl.getUniformLocation(program,'u'+name);
 skyUniforms={};for(const name of ['Alpha','Time','Light','Aspect'])skyUniforms[name]=gl.getUniformLocation(skyProgram,'u'+name);
 fogUniforms={};for(const name of ['Camera','View','Aspect','Alpha','Time','Light','Heights','Resolution','Pointer','Click','Ripple','Extent'])fogUniforms[name]=gl.getUniformLocation(fogProgram,'u'+name);
 ringUniforms={};for(const name of ['Camera','View','Aspect','Alpha','Arrival','Heights','Pointer','Click','Ripple','Extent'])ringUniforms[name]=gl.getUniformLocation(ringProgram,'u'+name);
 heightTexture=gpu.own('Texture',gl.createTexture());gl.bindTexture(gl.TEXTURE_2D,heightTexture);
 gl.texImage2D(gl.TEXTURE_2D,0,gl.R32F,NX,NY,0,gl.RED,gl.FLOAT,heights);
 gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.NEAREST);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MAG_FILTER,gl.NEAREST);
 gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE);gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE);
 skyVAO=gpu.own('VertexArray',gl.createVertexArray());
 gl.enable(gl.BLEND);gl.blendFuncSeparate(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA,gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
 gl.clearColor(0,0,0,0);gl.clearDepth(1);
}
function paint(){
 const t=reduced?0:idleTime;
 const yaw=.065+Math.sin(t*.022)*.028,tilt=.260+Math.sin(t*.019)*.012+frame.glide*.035;
 const cx=-8+Math.sin(t*.025)*2.0,cy=29+Math.sin(t*.023)*.55,cz=-33+Math.sin(t*.017)*3.5+frame.glide*4;
 const co=Math.cos(yaw),si=Math.sin(yaw),ct=Math.cos(tilt),st=Math.sin(tilt);
 cameraX=cx;cameraY=cy;cameraZ=cz;viewCo=co;viewSi=si;viewCt=ct;viewSt=st;
 if(gl){
  gl.depthMask(true);gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);
  if(frame.alpha<=.0001)return;
  const ambience=frame.alpha*(1-smooth(frame.morph));
  gl.disable(gl.DEPTH_TEST);gl.depthMask(false);
  gl.useProgram(skyProgram);gl.bindVertexArray(skyVAO);
  gl.uniform1f(skyUniforms.Alpha,ambience);gl.uniform1f(skyUniforms.Time,t);gl.uniform1i(skyUniforms.Light,light?1:0);gl.uniform1f(skyUniforms.Aspect,width/height);gl.drawArrays(gl.TRIANGLES,0,3);
  gl.useProgram(program);gl.bindVertexArray(vao);
  gl.uniform2f(uniforms.Resolution,width,height);gl.uniform1f(uniforms.Pixel,pixelRatio);gl.uniform1f(uniforms.Time,t);
  gl.uniform1f(uniforms.Morph,frame.morph);gl.uniform1f(uniforms.Alpha,frame.alpha);gl.uniform1f(uniforms.Arrival,frame.arrival);gl.uniform1f(uniforms.Layout,frame.layout);
  gl.uniform1f(uniforms.Glide,frame.glide);gl.uniform1i(uniforms.Light,light?1:0);gl.uniform1f(uniforms.Tick,frame.tick);gl.uniform1f(uniforms.Fold,frame.fold);gl.uniform1f(uniforms.Sweep,frame.sweep);gl.uniform1f(uniforms.Exit,frame.exit);
  gl.uniform4f(uniforms.Camera,cx,cy,cz,0);gl.uniform4f(uniforms.View,co,si,ct,st);
  gl.uniform4f(uniforms.Pointer,pointerX,pointerY,pointerEnergy,pointerSpeed);gl.uniform4f(uniforms.Click,clickX,clickY,clickAge,clickAge<3?.5:0);
  gl.uniform4f(uniforms.Ripple,rippleX,rippleY,rippleAge,rippleAge<4?rippleStrength:0);gl.uniform1f(uniforms.Extent,extent);
  gl.enable(gl.DEPTH_TEST);gl.depthFunc(gl.LEQUAL);
  if(frame.morph<.98){
   gl.depthMask(true);gl.colorMask(false,false,false,false);gl.uniform1i(uniforms.Pass,0);gl.drawElements(gl.TRIANGLES,indexCount,gl.UNSIGNED_INT,0);gl.colorMask(true,true,true,true);
  }
  gl.depthMask(false);gl.uniform1i(uniforms.Pass,1);gl.drawArrays(gl.POINTS,0,COUNT);
  if(frame.morph<.98&&(pointerEnergy>.001||clickAge<3)){gl.bindVertexArray(lineVAO);gl.uniform1i(uniforms.Pass,2);gl.drawArrays(gl.LINES,0,lineCount);}
  if(ambience>.001&&(pointerEnergy>.001||clickAge<3)){
   gl.useProgram(ringProgram);gl.bindVertexArray(skyVAO);
   gl.uniform4f(ringUniforms.Camera,cx,cy,cz,0);gl.uniform4f(ringUniforms.View,co,si,ct,st);
   gl.uniform1f(ringUniforms.Arrival,frame.arrival);gl.uniform1f(ringUniforms.Aspect,width/height);gl.uniform1f(ringUniforms.Alpha,ambience*(1-frame.morph));
   gl.uniform4f(ringUniforms.Pointer,pointerX,pointerY,pointerEnergy,pointerSpeed);gl.uniform4f(ringUniforms.Click,clickX,clickY,clickAge,clickAge<3?.5:0);
   gl.uniform4f(ringUniforms.Ripple,rippleX,rippleY,rippleAge,rippleAge<4?rippleStrength:0);gl.uniform1f(ringUniforms.Extent,extent);gl.uniform1i(ringUniforms.Heights,0);
   gl.drawArraysInstanced(gl.LINE_LOOP,0,256,3);
  }
  if(ambience>.001){
   gl.useProgram(fogProgram);gl.bindVertexArray(skyVAO);
   gl.uniform4f(fogUniforms.Camera,cx,cy,cz,0);gl.uniform4f(fogUniforms.View,co,si,ct,st);gl.uniform1f(fogUniforms.Aspect,width/height);
   gl.uniform1f(fogUniforms.Alpha,ambience);gl.uniform1f(fogUniforms.Time,t);gl.uniform1i(fogUniforms.Light,light?1:0);
   gl.uniform1i(fogUniforms.Heights,0);gl.uniform2f(fogUniforms.Resolution,canvas.width,canvas.height);gl.uniform4f(fogUniforms.Pointer,pointerX,pointerY,pointerEnergy,pointerSpeed);
   gl.uniform4f(fogUniforms.Click,clickX,clickY,clickAge,clickAge<3?.5:0);gl.uniform4f(fogUniforms.Ripple,rippleX,rippleY,rippleAge,rippleAge<4?rippleStrength:0);gl.uniform1f(fogUniforms.Extent,extent);
   gl.drawArraysInstanced(gl.TRIANGLES,0,6,3);
  }

 }
}
return {
 mount,
 resize(size){
  width=size.width;height=size.height;pixelRatio=size.ratio;
  extent=Math.max(1,(height>0?width/height:1)*1.15);
  resetPointer();sampleTargets();gl.viewport(0,0,canvas.width,canvas.height);
 },
 theme(value){const next=value==='light';if(light!==next){light=next;sampleTargets();}},
 moment(name,from,to,durations){
  animation={name,duration:durations[name]};sourceRects=from.rects||[];targetRects=to.rects||[];sampleTargets();
 },
 pointer(value){hand=value;},
 reducedMotion(value){reduced=value;if(reduced)resetPointer();},
 frame(f){
  if(!gl)return;
  idleTime=reduced?0:f.time;
  const dt=previousTime===null?0:Math.max(0,Math.min(idleTime-previousTime,.06));previousTime=idleTime;
  rest(reduced?'home':f.active?f.from:f.to);
  if(f.active&&!reduced&&animation)sample(animation.name,clamp(f.t),f.from,f.to);
  frame.tick=!reduced&&f.tickAge<1.3?f.tickAge/1.3:0;
  frame.alpha*=f.art;
  if(!reduced)updatePointer(dt);
  paint();
 },
 dispose(){gpu?.dispose();gpu=gl=canvas=null;previousTime=null;resetPointer();}
};
};
})();
