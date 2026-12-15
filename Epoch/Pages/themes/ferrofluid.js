/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Ferrofluid v4's approved flux field and weak magnet, driven by the Dotted host.
(() => {
'use strict';
window.EpochDesigns['ferrofluid'] = () => {
const prototypeDurations={launch:1.12,open:1.18,home:.86,switch:.96,frompage:1.14,topage:.32};
const STRIDE=12,WAKE_COUNT=8,BURST_COUNT=4;
let gpu,gl,canvas,program,buffer,vao,uniforms,restPoints,vertices;
let width=1,height=1,seed=0x14f32a1,count=0,fieldCount=0,light=false,reduced=false;
let from=[],to=[],animation=null,source='blank',destination='home',current=null;
let rest=1,a=0,b=0,ink=1,birth=1,swing=0,exit=0,life=0,previous=null;
let hand={x:0,y:0,strength:0},pointerX=0,pointerY=0,pointerVX=0,pointerVY=0,pointerStrength=0,strengthVelocity=0;
let wakeIndex=0,wakeAt=-1,wakeX=0,wakeY=0,wakeSpin=1,wakeActive=0;
const wakes=new Float32Array(WAKE_COUNT*4),bursts=new Float32Array(BURST_COUNT*4);
const clamp=v=>Math.max(0,Math.min(1,v));
// Quintic timing has zero velocity and acceleration at both ends; no spring overshoot.
function ease(t,lo,hi){const x=clamp((t-lo)/(hi-lo));return x*x*x*(x*(x*6-15)+10);}
function random(){seed^=seed<<13;seed^=seed>>>17;seed^=seed<<5;return (seed>>>0)/4294967296;}
function resetPointer(){
 pointerStrength=0;strengthVelocity=0;pointerVX=pointerVY=0;wakeActive=0;
 wakeIndex=0;wakeAt=-1;wakeX=pointerX;wakeY=pointerY;
 for(let i=0;i<WAKE_COUNT;i++)wakes[i*4+3]=-100;
 // The lifecycle has no click input; the prototype's click bursts stay inactive.
 for(let i=0;i<BURST_COUNT;i++)bursts[i*4+2]=-100;
}
resetPointer();
const vertex=`#version 300 es
 precision highp float;
 layout(location=0) in vec2 aRest;
 layout(location=1) in vec3 aA;
 layout(location=2) in vec3 aB;
 layout(location=3) in vec4 aDetail;
 uniform vec2 uResolution;
 uniform vec4 uMagnet,uWake[8],uBurst[4];
 uniform float uLight,uTime,uRest,uA,uB,uAlpha,uBirth,uSwing,uExit,uTick,uReactive,uWakeActive;
 out vec2 vLocal;
 flat out float vRound;
 out float vAlpha,vMetal,vOrange,vSpike;
 const float PI=3.14159265;
 vec2 perpendicular(vec2 v){return vec2(-v.y,v.x);}
 vec2 deform(vec2 p,float t){
  vec2 d0=p-vec2(-.205,-.075),d1=p-vec2(.205,.045),d2=p-vec2(-.015,.255);
  return p+vec2(sin(t*.53),cos(t*.39)-1.)*.010*exp(-dot(d0,d0)*9.)
          +vec2(cos(t*.41)-1.,sin(t*.47))*.013*exp(-dot(d1,d1)*9.)
          +vec2(sin(t*.35),sin(t*.31))*.009*exp(-dot(d2,d2)*13.);
 }
 vec2 field(vec2 p,vec2 pole,float charge){vec2 d=p-pole;return charge*d/pow(dot(d,d)+.00002,1.5);}
 // Compact support in CSS pixels: no distant scaling, and differentiate the bend along each line.
 void localPull(inout vec2 point,inout vec2 tangent,vec2 at,float radius,float gain){
  vec2 d=point-at;
  float r2=radius*radius,q=max(0.,1.-dot(d,d)/r2);
  if(q<=0.)return;
  float k=gain*q*q*q;
  tangent=tangent*(1.-k)+d*(6.*gain*q*q/r2)*dot(d,tangent);
  point-=d*k;
 }
 void wakeWarp(inout vec2 point,inout vec2 tangent,float gain){
  for(int i=0;i<8;i++){
   float age=uTime-uWake[i].w;
   if(age<0.||age>.42)continue;
   vec2 d=point-uWake[i].xy;
   float r2=46.*46.,q=max(0.,1.-dot(d,d)/r2);
   if(q<=0.)continue;
   float strength=uWake[i].z*.045*exp(-age*9.)*(1.-smoothstep(.24,.42,age))*gain;
   float angle=strength*q*q*q,c=cos(angle),s=sin(angle);
   mat2 turn=mat2(c,s,-s,c);
   vec2 p=turn*d;
   tangent=turn*tangent-perpendicular(p)*(6.*strength*q*q/r2)*dot(d,tangent);
   point=uWake[i].xy+p;
  }
 }
 void main(){
  float phase=aDetail.x,t=uTime*.22;
  float mobile=1.-step(800.,uResolution.x);
  float scale=min(uResolution.x*mix(.81,1.14,mobile),uResolution.y*mix(.82,.72,mobile));
  vec2 center=uResolution*vec2(mix(.654,.54,mobile),mix(.49,.62,mobile));
  float reactive=uReactive*uRest*uRest;
  vec2 point,dir;
  float len,thick,alpha,metal=.82+phase*.18,orange=0.,spike=0.;
   vec2 p=deform(aRest,t);
   vec2 pole0=deform(vec2(-.205,-.075),t),pole1=deform(vec2(.205,.045),t),pole2=deform(vec2(-.015,.255),t);
   vec2 f=field(p,pole0,1.)+field(p,pole1,-1.62)+field(p,pole2,.62);
   float angle=atan(f.y,f.x),theta=-.24+uSwing*.65;
   mat2 rot=mat2(cos(theta),sin(theta),-sin(theta),cos(theta));
   float radial=length(aRest-vec2(-.205,-.075));
   float appear=smoothstep(radial*.43,radial*.43+.43,uBirth);
   p+=vec2(cos(angle),sin(angle))*((1.-appear)*.025+sin(t*.62+phase*6.283)*.0014);
   vec2 rp=center+rot*p*scale;
   vec2 tangent=rot*normalize(f);
   if(uLight>.5 && (gl_InstanceID==1 || gl_InstanceID==2))rp=center+rot*(gl_InstanceID==1?pole1:pole2)*scale;
   if(gl_InstanceID==0)rp=center+rot*pole0*scale;
   // Anchor the pole neighbourhoods as well as the single orange pole marker.
   float anchored=smoothstep(.022,.065,length(aRest-vec2(-.205,-.075)))
                 *smoothstep(.022,.065,length(aRest-vec2(.205,.045)))
                 *smoothstep(.022,.065,length(aRest-vec2(-.015,.255)));
   float bristle=0.;
   if(reactive>.001&&anchored>.001){
    float gain=reactive*anchored,radius=clamp(min(uResolution.x,uResolution.y)*.085,58.,92.);
    vec2 toward=uMagnet.xy-rp;
    float near=max(0.,1.-dot(toward,toward)/(radius*radius*.13));
    bristle=near*near*near*uMagnet.z*gain;
    if(uMagnet.z>.001){
     localPull(rp,tangent,uMagnet.xy,radius,.095*uMagnet.z*gain);
     tangent=mix(tangent,toward/max(length(toward),1.),bristle*.12);
    }
    if(uWakeActive>.5)wakeWarp(rp,tangent,gain);
    for(int i=0;i<4;i++){
     float age=uTime-uBurst[i].z;
     if(age<0.||age>.34)continue;
     float twitch=sin(age*38.)*exp(-age*17.)*(1.-smoothstep(.22,.34,age));
     localPull(rp,tangent,uBurst[i].xy,48.,twitch*.12*gain);
    }
   }
   vec2 target=aA.xy*uA+aB.xy*uB;
   float m=1.-uRest,snap=smoothstep(phase*.085,1.,m);
   vec2 dest=m>.001?target/m:rp;
   point=mix(rp,dest,snap);
   dir=mix(normalize(tangent),vec2(cos(aA.z),sin(aA.z))*uA+vec2(cos(aB.z),sin(aB.z))*uB,snap);
   if(length(dir)<.15)dir=normalize(tangent);
   float pulse=sin(clamp(uTick-length(aRest-pole0)*.5,0.,1.)*PI);
   len=mix(aDetail.z*scale,2.3,snap);
   thick=mix(.82+phase*.54,.72,snap);
   len+=bristle*1.8;thick+=bristle*.12;spike=bristle*.28;
   if(gl_InstanceID==0){len=mix(7.,2.3,snap);thick=mix(7.,.72,snap);orange=uRest;}
   vRound=0.;
   if(uLight>.5){
    thick*=1.+.38*uRest;
    if(gl_InstanceID<3){
     float diameter=scale*(gl_InstanceID==1?.040:.058);
     len=mix(len,diameter,uRest);thick=mix(thick,diameter,uRest);vRound=uRest;
    }
   }
   point+=rot*vec2(uExit*uExit*(.8+phase*.16),uExit*(phase-.5)*.035)*scale;
   float margin=smoothstep(8.,75.,point.y)*smoothstep(8.,75.,uResolution.y-point.y)*smoothstep(8.,75.,uResolution.x-point.x);
   alpha=uAlpha*mix(aDetail.y*1.12,.64,snap)*appear*mix(margin,1.,snap);
   if(uLight>.5 && gl_InstanceID<3){alpha=mix(alpha,uAlpha*appear,uRest);dir=mix(dir,vec2(1.,0.),uRest);}
   metal+=pulse*.13;
  dir=normalize(dir);
  vec2 corner=vec2(float(gl_VertexID&1)*2.-1.,float((gl_VertexID>>1)&1)*2.-1.);
  vec2 local=corner*vec2(len*.5+1.,thick*.5+1.);
  point+=dir*local.x+perpendicular(dir)*local.y;
  gl_Position=vec4(point/uResolution*vec2(2.,-2.)+vec2(-1.,1.),0.,1.);
  vLocal=vec2(local.x/max(len*.5,.01),local.y/max(thick*.5,.01));
  vAlpha=alpha;vMetal=metal;vOrange=orange;vSpike=spike;
 }`;
const fragment=`#version 300 es
 precision highp float;
 uniform float uLight;
 in vec2 vLocal;
 flat in float vRound;
 in float vAlpha,vMetal,vOrange,vSpike;
 out vec4 color;
 void main(){
  vec2 q=abs(vLocal);
  float shape=mix(pow(q.x,4.)+q.y*q.y,max(q.x,q.y/max(.035,(1.-vLocal.x)*.5)),vSpike);
  if(vRound>0.)shape=mix(shape,dot(q,q),vRound);
  float aa=max(fwidth(shape),.08);
  float edge=1.-smoothstep(1.-aa,1.+aa,shape);
  if(edge<.005)discard;
  vec3 metal=mix(vec3(.87)*vMetal,vec3(.075),uLight);
  metal=mix(metal,vec3(1.,.353,.122),vOrange);
  color=vec4(metal,edge*vAlpha*mix(1.16,1.,max(uLight,vOrange)));
 }`;
// Trace Coulomb flux, not nested ellipses. Random spacing breaks lines into physical grains.
function makeField(){
 const points=[{x:-.205,y:-.075,phase:1,alpha:1,len:.005}];
 const poles=[[-.205,-.075,1],[.205,.045,-1.62],[-.015,.255,.62]];
 let fx=0,fy=0;
 function vector(x,y){fx=0;fy=0;for(let k=0;k<3;k++){const p=poles[k],dx=x-p[0],dy=y-p[1],r=dx*dx+dy*dy+.00002,m=p[2]/Math.pow(r,1.5);fx+=dx*m;fy+=dy*m;}const d=Math.hypot(fx,fy);fx/=d;fy/=d;}
 for(let pole=0;pole<3;pole+=2){
  const n=pole===0?164:102;
  for(let line=0;line<n;line++){
   const theta=(line+random()*.72)*Math.PI*2/n;
   let x=poles[pole][0]+Math.cos(theta)*.019,y=poles[pole][1]+Math.sin(theta)*.019;
   let spacing=random()*.008;
   const brightness=.37+random()*.5;
   for(let j=0;j<1100;j++){
    vector(x,y);const dx=fx,dy=fy;
    vector(x+dx*.0013,y+dy*.0013);x+=fx*.0026;y+=fy*.0026;spacing+=.0026;
    if(Math.hypot(x-.205,y-.045)<.018||Math.abs(x)>.77||Math.abs(y)>.64)break;
    if(spacing<.0054+random()*.0052)continue;
    spacing=0;
    const r=Math.hypot(x*.94,y*.94),edge=1-ease(r,.46,.72);
    if(edge<.02||random()<.09)continue;
    const jitter=(random()-.5)*.0029;
    points.push({x:x-fy*jitter,y:y+fx*jitter,phase:random(),alpha:brightness*edge,len:.0019+random()*.0029});
   }
  }
 }
 // Loose grains soften the boundary; coherent field direction is evaluated on the GPU.
 for(let i=0;i<1650;i++){
  const x=(random()-.5)*1.38,y=(random()-.5)*1.18,r=Math.hypot(x,y);
  if(r>.62||Math.hypot(x+.205,y+.075)<.025||Math.hypot(x-.205,y-.045)<.025)continue;
  points.push({x,y,phase:random(),alpha:(.12+random()*.23)*(1-ease(r,.36,.62)),len:.0017+random()*.0023});
 }
 return points;
}
function morton(x,y){x=(x*1023/width)|0;y=(y*1023/height)|0;let k=0;for(let i=0;i<10;i++)k|=((x>>i)&1)<<(i*2)|((y>>i)&1)<<(i*2+1);return k;}

function initGL(){
 program=gpu.program(vertex,fragment);gl.useProgram(program);
 uniforms={};for(const n of ['uResolution','uTime','uRest','uA','uB','uAlpha','uBirth','uSwing','uExit','uTick','uLight','uMagnet','uWake[0]','uBurst[0]','uReactive','uWakeActive'])uniforms[n]=gl.getUniformLocation(program,n);
 vao=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(vao);
 buffer=gpu.own('Buffer',gl.createBuffer());gl.bindBuffer(gl.ARRAY_BUFFER,buffer);
 const sizes=[2,3,3,4],offsets=[0,8,20,32];
 for(let i=0;i<4;i++){gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,sizes[i],gl.FLOAT,false,STRIDE*4,offsets[i]);gl.vertexAttribDivisor(i,1);}
 gl.enable(gl.BLEND);gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);
}
// Only card geometry enters the field; no owner text or page pixels are sampled.
function targetPoints(rects){
 const mask=EpochThemeGPU.ink(rects,width,height,light);
 const image=mask.getContext('2d').getImageData(0,0,mask.width,mask.height),data=image.data,points=[];
 function alpha(x,y){
  if(x<0||y<0||x>=width||y>=height)return 0;
  const px=Math.min(image.width-1,Math.floor(x*image.width/width));
  const py=Math.min(image.height-1,Math.floor(y*image.height/height));
  return data[(py*image.width+px)*4+3];
 }
 // The shared ink has filled cards; extract their outlines to retain the fine flux strokes.
 const reach=Math.max(2,width/image.width);
 for(let y=1;y<height-1;y+=2){for(let x=1;x<width-1;x+=2){
  if(alpha(x,y)<65)continue;
  const gx=alpha(x+reach,y)-alpha(x-reach,y),gy=alpha(x,y+reach)-alpha(x,y-reach);
  if(Math.abs(gx)+Math.abs(gy)<15)continue;
  points.push({x,y,angle:Math.atan2(gx,-gy),key:morton(x,y)});
 }}
 points.sort((x,y)=>x.key-y.key);return points;
}
function sample(){
 if(!gl)return;
 seed=0x14f32a1;if(!restPoints)restPoints=makeField();fieldCount=restPoints.length;count=fieldCount;
 const A=targetPoints(from),B=targetPoints(to);
 const scale=Math.min(width*(width<800?1.14:.81),height*(width<800?.72:.82));
 const cx=width*(width<800?.54:.654),cy=height*(width<800?.62:.49),c=Math.cos(-.24),s=Math.sin(-.24);
 const sorted=restPoints.slice(1).map(p=>({p,key:morton(cx+(c*p.x-s*p.y)*scale,cy+(s*p.x+c*p.y)*scale)}));
 sorted.sort((x,y)=>x.key-y.key);sorted.unshift({p:restPoints[0],key:0});
 vertices=new Float32Array(count*STRIDE);
 for(let i=0;i<fieldCount;i++){
  const p=sorted[i].p,ta=A[Math.floor(i*A.length/fieldCount)],tb=B[Math.floor(i*B.length/fieldCount)],o=i*STRIDE;
  vertices[o]=p.x;vertices[o+1]=p.y;
  vertices[o+2]=ta?ta.x:cx;vertices[o+3]=ta?ta.y:cy;vertices[o+4]=ta?ta.angle:0;
  vertices[o+5]=tb?tb.x:cx;vertices[o+6]=tb?tb.y:cy;vertices[o+7]=tb?tb.angle:0;
  vertices[o+8]=p.phase;vertices[o+9]=p.alpha;vertices[o+10]=p.len;vertices[o+11]=0;
 }
 gl.bindVertexArray(vao);gl.bindBuffer(gl.ARRAY_BUFFER,buffer);gl.bufferData(gl.ARRAY_BUFFER,vertices,gl.STATIC_DRAW);
}
function still(state){
 rest=1;a=b=0;ink=state==='home'?1:0;birth=1;swing=exit=0;
}
function compose(t){
 rest=1;a=b=0;ink=1;birth=1;swing=exit=0;
 let q,m;
 switch(current){
  case 'launch':
   birth=ease(t,.02,.92);ink=ease(t,0,.23);swing=(1-ease(t,0,1.02))*-.24;break;
  case 'open':
   m=ease(t,.16,1.04);rest=1-m;b=m;
   swing=Math.sin(ease(t,0,1.04)*Math.PI)*.58;
   ink=1-ease(t,1.09,1.18);break;
  case 'home':
   q=1-ease(t,.07,.76);rest=1-q;a=q;
   ink=ease(t,0,.10);swing=-Math.sin(ease(t,0,.80)*Math.PI)*.35;break;
  case 'switch':
   q=1-ease(t,.03,.42);m=ease(t,.38,.83);a=q;b=m;rest=Math.max(0,1-q-m);
   ink=ease(t,0,.075)*(1-ease(t,.90,.96));swing=Math.sin(ease(t,0,.86)*Math.PI)*1.08;break;
  case 'frompage':
   birth=ease(t,0,.41);ink=ease(t,0,.16);
   m=ease(t,.27,1.01);swing=(1-m)*-.36;
   if(destination==='dashboard'){rest=1-m;b=m;ink*=1-ease(t,1.06,1.14);}break;
  case 'topage':
   rest=source==='home'?1:0;a=source==='dashboard'?1:0;exit=ease(t,.015,.32);
   ink=(source==='home'?1:ease(t,0,.035))*(1-ease(t,.065,.29));break;
 }
}
function updatePointer(dt){
 if(reduced)return;
 if(hand.strength>0&&pointerStrength<.01){pointerX=hand.x;pointerY=hand.y;pointerVX=pointerVY=0;wakeX=pointerX;wakeY=pointerY;}
 const oldX=pointerX,oldY=pointerY,oldVX=pointerVX,oldVY=pointerVY;
 const follow=1-Math.exp(-dt*22),damping=1-Math.exp(-dt*12);
 pointerX+=(hand.x-pointerX)*follow;pointerY+=(hand.y-pointerY)*follow;
 const inverse=dt>.00001?1/dt:0;
 pointerVX+=((pointerX-oldX)*inverse-pointerVX)*damping;
 pointerVY+=((pointerY-oldY)*inverse-pointerVY)*damping;
 const target=clamp(hand.strength);
 // The host supplies visibility/decay; retain the prototype's critically damped weak magnet.
 const omega=20,offset=pointerStrength-target,c=strengthVelocity+omega*offset,decay=Math.exp(-omega*dt);
 pointerStrength=target+(offset+c*dt)*decay;
 strengthVelocity=(strengthVelocity-omega*c*dt)*decay;
 if(pointerStrength<.0001&&Math.abs(strengthVelocity)<.001){pointerStrength=0;strengthVelocity=0;}
 const speed=Math.hypot(pointerVX,pointerVY),turn=oldVX*pointerVY-oldVY*pointerVX;
 if(Math.abs(turn)>2000)wakeSpin=turn<0?-1:1;
 if(hand.strength>0&&pointerStrength>.08&&rest>.1&&speed>550&&life-wakeAt>.032&&Math.hypot(pointerX-wakeX,pointerY-wakeY)>18){
  const o=wakeIndex*4;
  wakes[o]=pointerX;wakes[o+1]=pointerY;wakes[o+2]=wakeSpin*Math.min(1,(speed-450)/1200);wakes[o+3]=life;
  wakeIndex=(wakeIndex+1)%WAKE_COUNT;wakeAt=life;wakeX=pointerX;wakeY=pointerY;
 }
 wakeActive=0;
 for(let i=0;i<WAKE_COUNT;i++)if(life-wakes[i*4+3]<.42){wakeActive=1;break;}
}
return {
 mount(options){
  canvas=options.canvas;gpu=EpochThemeGPU.device(canvas);gl=gpu.gl;initGL();previous=null;resetPointer();
 },
 resize(size){width=size.width;height=size.height;gl.viewport(0,0,canvas.width,canvas.height);sample();},
 theme(value){const next=value==='light';if(next!==light){light=next;sample();}},
 moment(name,fromState,toState,durations){
  from=fromState.rects||[];to=toState.rects||[];source=fromState.state;destination=toState.state;
  animation={name,duration:durations[name]};sample();
 },
 pointer(value){hand=value;},
 reducedMotion(value){reduced=value;if(reduced)resetPointer();},
 frame(f){
  if(!gl)return;
  const dt=previous===null?0:Math.max(0,Math.min(.05,f.time-previous));previous=f.time;life=f.time;
  current=!reduced&&f.active?animation?.name:null;
  if(current){
   // Fit the unchanged choreography to the host's moment duration.
   const elapsed=f.t*animation.duration;
   compose(elapsed*prototypeDurations[current]/animation.duration);
  }else still(reduced&&f.active&&(f.from==='home'||f.to==='home')?'home':f.to);
  updatePointer(dt);
  gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
  if(ink>.0001&&f.art>.0001){
   gl.useProgram(program);gl.bindVertexArray(vao);
   gl.uniform2f(uniforms.uResolution,width,height);gl.uniform1f(uniforms.uTime,reduced?0:life);
   gl.uniform1f(uniforms.uRest,rest);gl.uniform1f(uniforms.uA,a);gl.uniform1f(uniforms.uB,b);
   gl.uniform1f(uniforms.uAlpha,ink*f.art);gl.uniform1f(uniforms.uBirth,birth);gl.uniform1f(uniforms.uSwing,swing);gl.uniform1f(uniforms.uExit,exit);
   gl.uniform1f(uniforms.uTick,reduced?2:clamp(f.tickAge/.72)*2);gl.uniform1f(uniforms.uLight,light?1:0);
   gl.uniform4f(uniforms.uMagnet,pointerX,pointerY,pointerStrength,0);
   gl.uniform4fv(uniforms['uWake[0]'],wakes);gl.uniform4fv(uniforms['uBurst[0]'],bursts);
   gl.uniform1f(uniforms.uReactive,reduced?0:1);gl.uniform1f(uniforms.uWakeActive,wakeActive);
   gl.drawArraysInstanced(gl.TRIANGLE_STRIP,0,4,count);
  }
 },
 dispose(){gpu?.dispose();gpu=gl=canvas=program=buffer=vao=null;uniforms=null;vertices=null;previous=null;resetPointer();}
};
};
})();
