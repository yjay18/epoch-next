/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Mercury Dots II's approved 7 px liquid-metal lattice; the host owns HTML and time.
(() => {
'use strict';
window.EpochDesigns['mercury'] = () => {
 let gpu=null,gl=null,canvas,program,vao,coatVAO,buffer,uniforms={};
 let reduced=false,light=false,count=0,ratio=1,width=1,height=1,cx=1,cy=1,restY=1,dotR=1,maxR=1;
 let from=[],to=[],animation=null,lastTime=null;
 let mode=0,x=0,y=0,radius=0,inner=0,outer=0,amount=1,scatter=0,wobble=0;
 const timings={launch:1.12,open:1.12,home:.86,switch:.96,frompage:1.12,topage:.34};
 const hand={x:0,y:0,strength:0},spring={x:0,y:0,strength:0},velocity={x:0,y:0,strength:0};
 const clip=new Float32Array(4);
 const clamp=x=>Math.max(0,Math.min(1,x));
 const ease=x=>{x=clamp(x);return x*x*x*(x*(x*6-15)+10);};
 const out=x=>1-Math.pow(1-clamp(x),3);
 const into=x=>{x=clamp(x);return x*x*x;};
 const vertex=`#version 300 es
 precision highp float;
 layout(location=0) in vec2 aCell;
 layout(location=1) in vec2 aFrom;
 layout(location=2) in vec2 aTo;
 uniform vec4 uClip,uHand;
 uniform float uPass;
 out float vCoat;
 uniform vec2 uCSS,uOrigin;
 uniform float uRatio,uRadius,uInner,uOuter,uMode,uTime,uAmount,uScatter,uWobble,uTick;
 out vec3 vNormal;
 out float vAlpha,vOrange,vSize;
 float sat(float x){return clamp(x,0.,1.);}
 float hash(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}
 void main(){
  vCoat=0.;
  if(uPass>1.5){
   vec2 corner=vec2((gl_VertexID & 1)==0?-1.:1.,gl_VertexID<2?-1.:1.);
   gl_Position=vec4(corner,0.,1.);vCoat=1.;
   vNormal=vec3(0.,0.,1.);vAlpha=1.;vOrange=0.;vSize=1.;return;
  }
  vec2 pos=aCell, q=aCell-uOrigin;
  float len=length(q), size=0.;vAlpha=1.;vOrange=0.;vNormal=vec3(0.,0.,1.);
  if(uPass>.5){
   float a=step(uClip.x,len)*step(len,uClip.y)*aFrom.y;
   float b=step(uClip.z,len)*step(len,uClip.w)*aTo.y;
   vec2 ink=mix(aFrom,aTo,step(.001,b));
   size=7.*(.14+.34*ink.x);vAlpha=max(a,b);
  }else if(uMode<.5 || uMode>2.5){
   // The same registered lattice becomes the orange body, including arrival.
   float stretch=1.+uWobble*.12;
   vec2 local=q/vec2(stretch,1./stretch);
   float d=length(local)/max(.001,uRadius);
   if(d<1.){
    float z=sqrt(max(.0001,1.-d*d));
    vNormal=normalize(vec3(local.x/max(uRadius,.001),-local.y/max(uRadius,.001),z));
    vOrange=1.;size=7.*(.24+.215*pow(z,.45))*smoothstep(0.,.19,z);
    if(uMode>2.5 && uMode<3.5){
     float seed=hash(aCell), angle=seed*6.2831853;
     vec2 drift=vec2(cos(angle),sin(angle))*(100.+hash(aCell.yx)*min(uCSS.x,uCSS.y)*.47);
     pos+=drift*uScatter;
     size*=mix(.4,1.,1.-uScatter);vAlpha=mix(.12,1.,pow(1.-uScatter,2.));
    }
   }else if(uMode<.5 && uTick>=0. && uTick<.8){
    float t=uTick/.8, r=uRadius+8.+68.*(1.-pow(1.-t,3.));
    float ring=1.-smoothstep(1.5,5.,abs(len-r));
    size=1.8*ring;vAlpha=(1.-t)*.43;
   }else if(uMode<.5){
    vec2 mirror=vec2(uOrigin.x,uCSS.y*1.20-uOrigin.y);
    vec2 mq=(aCell-mirror)/vec2(uRadius*1.05,uRadius*.32);
    float reflection=exp(-dot(mq,mq)*1.5);
    size=1.4*reflection;vAlpha=reflection*.13;vOrange=1.;
   }
  }else{
   if(len<=uOuter+3.5 && len>=max(0.,uInner-3.5)){
    float band=max(1.,uOuter-uInner);
    float b=sat((uOuter-len)/band);
    float ridge=sin(b*3.14159265)*2.4;
    vec2 n=q/max(len,.001);vNormal=normalize(vec3(n.x*ridge,-n.y*ridge,1.));
    float edge=smoothstep(-3.5,3.5,uOuter-len);
    float back=uInner>0.?smoothstep(-3.5,12.,len-uInner):1.;
    size=7.*(.14+.34*exp(-b*2.4))*edge*back;
    vOrange=uAmount;
   }
  }
  if(uPass<.5){
   vec2 delta=(pos-uHand.xy)/uHand.z;
   float touch=pow(1.-smoothstep(0.,1.,length(delta)),2.)*uHand.w;
   pos+=(uHand.xy-pos)*touch*.045;
   size*=1.+touch*.12;
   vNormal=normalize(vNormal+vec3(-delta.x,delta.y,.3)*touch*.10);
  }
  vAlpha*=uAmount<0.?0.:1.;
  vSize=max(1.,size*2.*uRatio);gl_PointSize=vSize;
  gl_Position=vec4(pos/uCSS*vec2(2.,-2.)+vec2(-1.,1.),0.,1.);
  if(size<.18 || vAlpha<.003)gl_Position=vec4(3.,3.,0.,1.);
 }`;
 const fragment=`#version 300 es
 precision highp float;
 uniform float uLight,uRatio,uOpacity,uInner,uOuter;
 uniform vec2 uCSS,uOrigin;
 in float vCoat;
 in vec3 vNormal;
 in float vAlpha,vOrange,vSize;
 out vec4 frag;
 vec3 chrome(vec3 n){
  vec3 r=reflect(vec3(0.,0.,-1.),n);
  float softbox=exp(-pow((r.y-.43)*6.5,2.));
  float strip=exp(-pow((r.x+.54)*15.,2.));
  float ceiling=pow(max(0.,r.z*.4+r.y*.6),4.);
  float fresnel=pow(1.-max(n.z,0.),3.);
  vec3 c=vec3(.055,.062,.068)+softbox*vec3(.76,.78,.80)+ceiling*.3+strip*.32;
  c+=vec3(.15,.055,.018)*pow(max(0.,r.x),10.);
  c=mix(c,vec3(.72,.75,.78),fresnel*.68);
  return mix(c,c*.49+vec3(.025),uLight);
 }
 void main(){
  if(vCoat>.5){
   vec2 p=vec2(gl_FragCoord.x/uRatio,uCSS.y-gl_FragCoord.y/uRatio);
   float d=length(p-uOrigin);
   float cover=(1.-smoothstep(uOuter-.5,uOuter+.5,d));
   if(uInner>0.)cover*=smoothstep(uInner,uInner+1.,d);
   frag=vec4(mix(vec3(13.)/255.,vec3(244.,242.,238.)/255.,uLight),cover*uOpacity);return;
  }
  float d=length(gl_PointCoord-.5)*2.;
  float aa=max(.06,1.3/vSize);
  float alpha=(1.-smoothstep(1.-aa,1.,d))*vAlpha;
  if(alpha<.004)discard;
  vec3 n=normalize(vNormal);
  float diffuse=max(0.,dot(n,normalize(vec3(-.5,.7,1.))));
  float spec=pow(max(0.,dot(n,normalize(vec3(-.5,.7,1.8)))),32.);
  vec3 orange=vec3(1.,.353,.122)*(.58+.48*diffuse)+vec3(.37,.23,.12)*spec;
  frag=vec4(mix(chrome(n),orange,vOrange),alpha*uOpacity);
 }`;

 function sample(){
  if(!gl)return;
  const images=[from,to].map(rects=>{
   const ink=EpochThemeGPU.ink(rects,width,height,light);
   return ink.getContext('2d').getImageData(0,0,ink.width,ink.height);
  });
  const cols=Math.ceil(width/7),rows=Math.ceil(height/7),cells=new Float32Array(cols*rows*6);
  for(let row=0;row<rows;row++)for(let col=0;col<cols;col++){
   const k=(row*cols+col)*6,px=(col+.5)*7,py=(row+.5)*7;
   cells[k]=px;cells[k+1]=py;
   images.forEach((image,index)=>{
    const ix=Math.min(image.width-1,Math.floor(px/width*image.width));
    const iy=Math.min(image.height-1,Math.floor(py/height*image.height));
    const i=(iy*image.width+ix)*4;
    cells[k+2+index*2]=image.data[i]/255;cells[k+3+index*2]=image.data[i+3]/255;
   });
  }
  count=cols*rows;gl.bindVertexArray(vao);gl.bindBuffer(gl.ARRAY_BUFFER,buffer);gl.bufferData(gl.ARRAY_BUFFER,cells,gl.STATIC_DRAW);
 }
 function ring(r,band,orange=0){mode=1;x=cx;y=cy;inner=Math.max(0,r-band);outer=r;amount=orange;}
 function steady(state,time){
  mode=state==='home'?0:-1;
  if(state==='home'){radius=dotR*(1+(reduced?0:Math.sin(time*.65)*.004));y=restY+(reduced?0:Math.sin(time*.65)*.8);}
 }
 function relax(time,active){
  const dt=lastTime===null?0:Math.max(0,Math.min(.05,time-lastTime));lastTime=time;
  if(reduced){spring.strength=velocity.strength=0;return;}
  // Critically damped attraction, in CSS pixels, driven only by host frames.
  const omega=14,decay=Math.exp(-omega*dt);
  for(const key of ['x','y','strength']){
   const target=key==='strength'&&active?0:hand[key],delta=spring[key]-target;
   const c=velocity[key]+omega*delta;
   spring[key]=target+(delta+c*dt)*decay;velocity[key]=(velocity[key]-omega*c*dt)*decay;
  }
 }
 return {
  mount(options){
   canvas=options.canvas;gpu=EpochThemeGPU.device(canvas);gl=gpu.gl;
   program=gpu.program(vertex,fragment);gl.useProgram(program);
   vao=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(vao);
   buffer=gpu.own('Buffer',gl.createBuffer());gl.bindBuffer(gl.ARRAY_BUFFER,buffer);
   for(let i=0;i<3;i++){gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,2,gl.FLOAT,false,24,i*8);}
   coatVAO=gpu.own('VertexArray',gl.createVertexArray());
   gl.enable(gl.BLEND);gl.blendFuncSeparate(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA,gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
   uniforms={};for(const name of ['CSS','Origin','Ratio','Radius','Inner','Outer','Mode','Time','Amount','Scatter','Wobble','Tick','Light','Opacity','Pass','Clip','Hand'])uniforms[name]=gl.getUniformLocation(program,'u'+name);
  },
  resize(size){
   width=size.width;height=size.height;ratio=size.ratio;
   cx=width*(width<481?.28:width<801?.32:.405);restY=height*.465;cy=height*.6;
   dotR=Math.min(60,Math.max(31,width*.025));maxR=Math.hypot(Math.max(cx,width-cx),Math.max(cy,height-cy))+10;
   if(gl){gl.viewport(0,0,canvas.width,canvas.height);sample();}
  },
  theme(value){const next=value==='light';if(light!==next){light=next;sample();}},
  moment(name,source,target,durations){animation={name,duration:durations[name]};from=source.state==='dashboard'?source.rects||[]:[];to=target.state==='dashboard'?target.rects||[]:[];sample();},
  pointer(value){
   if(hand.strength===0&&spring.strength<.001){spring.x=value.x;spring.y=value.y;velocity.x=velocity.y=0;}
   hand.x=value.x;hand.y=value.y;hand.strength=value.strength;
  },
  reducedMotion(value){reduced=value;lastTime=null;if(value){hand.strength=spring.strength=velocity.strength=0;}},
  frame(f){
   if(!gl)return;
   relax(f.time,f.active);
   gl.useProgram(program);gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
   mode=0;x=cx;y=restY;radius=dotR;inner=outer=0;amount=1;scatter=wobble=0;
   clip.fill(-1);
   const name=animation?.name;
   // Normalized host progress stretches every original beat to the host's duration.
   const duration=timings[name]||animation?.duration||1,sec=clamp(f.t)*duration;
   if(reduced){
    mode=f.from==='home'||f.to==='home'?0:-1;
   }else if(!f.active){steady(f.to,f.time);}
   else if(name==='launch'||name==='frompage'&&f.to==='home'){
    const gather=ease(sec/.66);mode=3;scatter=1-gather;
    radius=dotR;amount=1;y=restY;
    wobble=sec>.62&&sec<.96?Math.sin((sec-.62)/.34*Math.PI*2)*(1-ease((sec-.62)/.34)):0;
   }else if(name==='open'||name==='switch'||name==='frompage'){
    const landing=name==='frompage'?.26:.23;
    if(sec<landing){
     mode=0;y=restY+(cy-restY)*into(sec/landing);radius=dotR*(1-.08*into(sec/landing));
     clip[0]=0;clip[1]=maxR+125;
    }else{
     const w=out((sec-landing)/(duration-landing));
     const r=dotR+(maxR+125-dotR)*w;
     const band=80+35*Math.sin(w*Math.PI);
     ring(r,band,1-ease((sec-landing)/.095));
     clip[0]=r;clip[1]=maxR+125;clip[2]=0;clip[3]=Math.max(0,r-band);
    }
   }else if(name==='home'){
    if(sec<.34){
     const hole=maxR*(1-ease(sec/.34));
     mode=2;x=cx;y=cy;inner=hole;outer=maxR;amount=0;
     clip[0]=0;clip[1]=hole;
    }else if(sec<.64){
     const r=dotR+(maxR-dotR)*(1-into((sec-.34)/.3));
     mode=2;x=cx;y=cy;inner=0;outer=r;amount=ease((sec-.52)/.12);
    }else{
     mode=0;radius=dotR;y=cy+(restY-cy)*out((sec-.64)/.22);
    }
   }else if(name==='topage'){
    if(f.from==='home'){
     mode=0;radius=dotR*(1-ease(sec/.34));
    }else{
     if(sec<.18){
      const r=dotR+(maxR-dotR)*(1-out(sec/.18));
      ring(r,Math.min(r,75),ease(sec/.18));
      clip[0]=0;clip[1]=Math.max(0,r-42);
     }else{mode=0;y=cy;radius=dotR*(1-ease((sec-.18)/.16));}
    }
   }
   if(mode<0||f.art<=0)return;
   gl.uniform2f(uniforms.CSS,width,height);gl.uniform1f(uniforms.Ratio,ratio);
   gl.uniform2f(uniforms.Origin,x,y);gl.uniform1f(uniforms.Radius,radius);gl.uniform1f(uniforms.Inner,inner);gl.uniform1f(uniforms.Outer,outer);
   gl.uniform1f(uniforms.Mode,mode);gl.uniform1f(uniforms.Time,reduced?0:f.time);gl.uniform1f(uniforms.Amount,amount);gl.uniform1f(uniforms.Scatter,scatter);
   gl.uniform1f(uniforms.Wobble,wobble);gl.uniform1f(uniforms.Tick,reduced||f.active?100:f.tickAge);gl.uniform1f(uniforms.Light,light?1:0);
   gl.uniform1f(uniforms.Opacity,f.art);gl.uniform4fv(uniforms.Clip,clip);
   gl.uniform4f(uniforms.Hand,spring.x,spring.y,Math.max(38,Math.min(74,dotR*1.3)),reduced?0:clamp(spring.strength));
   // Card ink is measured geometry only; the host fades in the real HTML.
   gl.bindVertexArray(vao);gl.uniform1f(uniforms.Pass,1);gl.drawArrays(gl.POINTS,0,count);
   if(mode===1||mode===2){gl.bindVertexArray(coatVAO);gl.uniform1f(uniforms.Pass,2);gl.drawArrays(gl.TRIANGLE_STRIP,0,4);}
   gl.bindVertexArray(vao);gl.uniform1f(uniforms.Pass,0);gl.drawArrays(gl.POINTS,0,count);
  },
  dispose(){gpu?.dispose();gpu=gl=null;lastTime=null;}
 };
};
})();
