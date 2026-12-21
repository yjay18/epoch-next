/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Pinscreen renders the pin field, raking light and choreography, driven by the theme host.
(() => {
  'use strict';
  window.EpochDesigns['pinscreen'] = () => {
  const GPU = window.EpochThemeGPU;
  const durations={launch:1.12,open:1.28,home:.86,switch:.94,frompage:1.16,topage:.36};
  const kinds={launch:1,open:2,home:3,switch:4,frompage:5,topage:6};
  let gpu,gl,canvas,program,vao,pinBuffer,clockBuffer,touchBuffer,clockMask,clockCtx;
  let reduced=false,light=false,width=1,height=1,ratio=1,count=0;
  let originX=0,originY=0,farthest=1,clockText='',reliefClockText='';
  let pinData,clockData,touchData,touchVelocity,lastTime=null;
  let from={state:'home',rects:[]},to={state:'home',rects:[]},animation=null;
  let hand={x:0,y:0,strength:0};
  const bounds=new Float32Array(4),u={},reliefBuffers=[];
  const clamp=x=>Math.max(0,Math.min(1,x));
  const smooth=x=>{x=clamp(x);return x*x*x*(x*(x*6-15)+10);};
  const common=`
    uniform highp vec2 viewport,origin;
    uniform highp float kind,at,time,light,pass,pixelRatio,farthest,source,tick,opacity,homeTarget;
    float s(float a,float b,float v){float x=clamp((v-a)/(b-a),0.,1.);return x*x*x*(x*(x*6.-15.)+10.);}
    float q(float x){return exp(-x*x);}
    float coverageAt(vec2 p){
      if(kind==2.)return s(mix(-2.,viewport.x+2.,s(.91,1.28,at))-1.,mix(-2.,viewport.x+2.,s(.91,1.28,at))+1.,p.x);
      if(kind==3.){float r=mix(farthest+4.,-4.,s(0.,.18,at));return s(r-1.,r+1.,length(p-origin));}
      if(kind==4.){
        float cover=mix(viewport.x+2.,-2.,s(0.,.12,at));
        float print=mix(viewport.x+2.,-2.,s(.64,.94,at));
        return s(cover-1.,cover+1.,p.x)*(1.-s(print-1.,print+1.,p.x));
      }
      if(kind==5.){
        float cover=mix(-2.,viewport.y+2.,s(0.,.24,at));
        if(homeTarget>.5)return 1.-s(cover-1.,cover+1.,p.y);
        float print=mix(-2.,viewport.x+2.,s(.84,1.16,at));
        return (1.-s(cover-1.,cover+1.,p.y))*s(print-1.,print+1.,p.x);
      }
      if(kind==6.){
        float cover=mix(-2.,viewport.y+2.,s(0.,.08,at));
        float print=mix(viewport.y+2.,-2.,s(.14,.36,at));
        return (source==0.?1.:1.-s(cover-1.,cover+1.,p.y))*(1.-s(print-1.,print+1.,p.y));
      }
      return 1.;
    }
    float sweepAt(){
      if(kind==2.)return s(.20,.35,at)*(1.-s(.97,1.16,at));
      if(kind==4.)return s(.08,.20,at)*(1.-s(.65,.85,at));
      if(kind==5.)return s(.27,.43,at)*(1.-s(.91,1.10,at));
      return 0.;
    }
    float lampAt(){return kind==4.?mix(viewport.x*1.4,-viewport.x*.4,s(.12,.73,at)):mix(-viewport.x*.45,viewport.x*1.5,s(.24,kind==5.?.95:1.02,at));}
  `;
    const vs=`#version 300 es
    precision highp float;
    layout(location=0) in vec2 corner;
    layout(location=1) in vec4 pin;
    layout(location=2) in vec4 reliefA;
    layout(location=3) in vec4 reliefB;
    layout(location=4) in vec4 reliefPage;
    layout(location=5) in vec4 oldClock;
    layout(location=6) in vec3 depression;
    uniform vec4 bounds;
    ${common}
    out vec2 local,world,castAxis,lightAxis;
    out float radius,z,shaftLength,edge,illumination,grain,energy;
    void main(){
      float dn=clamp(length(pin.xy-origin)/farthest,0.,1.);
      float cw=1.,aw=0.,bw=0.,pw=0.,ring=0.;
      energy=kind==1.?.1+.9*s(0.,.34,at):1.;
      if(kind==1.)cw=s(.34+dn*.06,1.06,at);
      if(kind==2.){
        float d=length(pin.xy-origin),front=s(.015,.71,at)*(farthest+130.);
        float passed=s(d-52.,d+65.,front);
        cw=(1.-passed)*(1.-s(.28,.68,at));aw=passed*s(.07,.40,at);
        ring=(-9.*q((d-front-28.)/28.)+18.*q((d-front+23.)/39.))*s(0.,.09,at)*(1.-s(.63,.78,at));
      }
      if(kind==3.){
        float retreat=1.-s(.06+(1.-dn)*.18,.31+(1.-dn)*.18,at);
        if(source==2.)bw=retreat;else aw=retreat;
        cw=s(.43+dn*.06,.85,at);
        ring=-3.*q((dn-(1.-s(.06,.50,at)))/.10)*s(0.,.1,at)*(1.-s(.48,.62,at));
      }
      if(kind==4.){
        cw=0.;float shift=s(.12+(1.-pin.x/viewport.x)*.18,.43+(1.-pin.x/viewport.x)*.18,at);
        float old=1.-s(0.,.52,shift),fresh=s(.40,1.,shift);
        aw=source==2.?fresh:old;bw=source==2.?old:fresh;
        ring=-3.*sin(shift*3.14159265);
      }
      if(kind==5.){cw=0.;pw=1.-s(.15+dn*.08,.42+dn*.08,at);aw=s(.28+dn*.10,.69+dn*.10,at);ring=3.*q((dn-s(.22,.64,at))/.08)*s(.18,.30,at)*(1.-s(.65,.76,at));}
      if(kind==6.){
        float sink=1.-s(.01+dn*.035,.23,at);
        cw=source==0.?sink:0.;aw=source==1.?sink:0.;bw=source==2.?sink:0.;
        ring=-2.*q((dn-(1.-s(.02,.23,at)))/.12)*s(0.,.05,at)*(1.-s(.19,.26,at));
      }
      if(kind==5.&&homeTarget>.5){cw=aw;aw=0.;}
      float changed=oldClock.w;
      float clockHeight=mix(oldClock.x*(1.-s(0.,.24,tick)),pin.z*s(.22,.58,tick),s(.22,.24,tick));
      float digit=mix(pin.z,clockHeight,changed);
      vec2 clockSlope=oldClock.yz;
      vec2 gradient=reliefA.yz*aw+reliefB.yz*bw+reliefPage.yz*pw+clockSlope*cw-depression.yz;
      float breathing=(sin(pin.x*.003+pin.y*.002-time*.26)*.20+sin(pin.y*.004-time*.18)*.12)*cw;
      z=max(.3,2.3+breathing+digit*29.*cw+reliefA.x*aw+reliefB.x*bw+reliefPage.x*pw+ring-depression.x);
      float sweep=sweepAt(),lamp=lampAt();
      lightAxis=normalize(mix(vec2(-.72,-.86),vec2((lamp-pin.x)/viewport.x*1.3,-.87),sweep));
      vec3 normal=normalize(vec3(-gradient*.95,1.));
      float diffuse=max(0.,dot(normal,normalize(vec3(lightAxis*.87,.48))));
      illumination=(.30+diffuse*.53+digit*cw*.16+sweep*q((pin.x-lamp)/(viewport.x*.24))*.34)*energy;
      grain=pin.w;
      float ex=min(pin.x-bounds.x,bounds.z-pin.x),ey=min(pin.y-bounds.y,bounds.w-pin.y);
      edge=s(0.,62.,ex)*s(0.,62.,ey);radius=1.52+pin.w*.12;
      if(pass<-.5){world=(corner*.5+.5)*viewport;local=corner;radius=0.;z=0.;shaftLength=0.;edge=1.;castAxis=vec2(0.,1.);gl_Position=vec4(corner.x,-corner.y,0.,1.);return;}
      vec2 head=pin.xy+vec2(-.19,-.35)*z,centre=head,extent=vec2(radius+1.1);
      castAxis=vec2(0.,1.);shaftLength=0.;
      if(pass<.5){
        // Bounded grazing projection, with a contact core and softer distant end.
        vec2 end=head-lightAxis*z*1.03,vector=end-pin.xy;
        shaftLength=length(vector);castAxis=vector/max(.001,shaftLength);centre=(pin.xy+end)*.5;
        extent=vec2(radius+1.8+z*.025,shaftLength*.5+radius+2.+z*.025);
      }else if(pass<1.5){
        vec2 vector=head-pin.xy;shaftLength=length(vector);castAxis=vector/max(.001,shaftLength);centre=(pin.xy+head)*.5;extent=vec2(radius,shaftLength*.5+radius);
      }
      local=corner*extent;vec2 offset=local;
      if(pass<1.5)offset=vec2(castAxis.y,-castAxis.x)*local.x+castAxis*local.y;
      world=centre+offset;gl_Position=vec4(world.x/viewport.x*2.-1.,1.-world.y/viewport.y*2.,0.,1.);
    }`;
    const fs=`#version 300 es
    precision highp float;
    ${common}
    in vec2 local,world,castAxis,lightAxis;
    in float radius,z,shaftLength,edge,illumination,grain,energy;
    out vec4 color;
    void main(){
      float coverage=coverageAt(world);
      if(coverage<=0.)discard;
      if(pass<-.5){
        vec2 p=world/viewport;float pool=exp(-length((p-vec2(.25,.26))*vec2(1.1,1.3))*2.2);
        float beam=q((world.x-lampAt())/(viewport.x*.24))*sweepAt();
        vec3 dark=vec3(.025,.028,.031)+(pool*.020+beam*.023)*energy;
        vec3 paper=vec3(.893,.881,.855)+pool*.035+beam*.018;
        color=vec4(mix(dark,paper,light),coverage*opacity);return;
      }
      float a=0.;vec3 rgb=vec3(0.);
      if(pass<.5){
        float d=length(vec2(local.x,max(abs(local.y)-shaftLength*.5,0.)));
        float along=clamp(local.y/max(shaftLength,.01)+.5,0.,1.);
        float softness=.32+z*.011*along;
        a=(1.-smoothstep(radius*.65,radius+softness*2.1,d))*(.50+min(z/95.,.30))*(1.-along*.24)*energy;
        rgb=mix(vec3(.002),vec3(.34,.325,.30),light);
      }else if(pass<1.5){
        float d=length(vec2(local.x,max(abs(local.y)-shaftLength*.5,0.)));
        a=(1.-smoothstep(radius-.65,radius+.35,d))*s(.1,1.5,z);
        float side=.10+.16*(local.x/radius*.5+.5);rgb=mix(vec3(side),vec3(.68+side*.6),light)*(.35+.65*energy);
      }else{
        float d=length(local)/radius,aa=.7/(radius*pixelRatio);a=1.-smoothstep(1.-aa,1.+aa,d);
        vec2 n=local/radius;float bevel=sqrt(max(0.,1.-dot(n,n))),raking=dot(n,lightAxis);
        vec2 highlight=lightAxis*.52;float spec=exp(-dot(n-highlight,n-highlight)*37.);
        float tone=.13+illumination*.55+bevel*.10+raking*.08+grain*.018;
        vec3 metal=(vec3(tone*.97,tone,tone*1.025)+spec*.21)*(.28+.72*energy);
        vec3 chalk=vec3(.73,.725,.71)+illumination*.25+bevel*.035+raking*.024+spec*.025;
        rgb=mix(metal,chalk,light);
      }
      color=vec4(rgb,a*edge*coverage*opacity);
    }`;

  function initialize(){
    program=gpu.program(vs,fs);gl.useProgram(program);
    for(const name of ['viewport','origin','bounds','kind','at','time','light','pass','pixelRatio','farthest','source','tick','opacity','homeTarget'])u[name]=gl.getUniformLocation(program,name);
    vao=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(vao);
    const quad=gpu.own('Buffer',gl.createBuffer());gl.bindBuffer(gl.ARRAY_BUFFER,quad);gl.bufferData(gl.ARRAY_BUFFER,new Float32Array([-1,-1,1,-1,-1,1,-1,1,1,-1,1,1]),gl.STATIC_DRAW);
    gl.enableVertexAttribArray(0);gl.vertexAttribPointer(0,2,gl.FLOAT,false,0,0);
    pinBuffer=gpu.own('Buffer',gl.createBuffer());clockBuffer=gpu.own('Buffer',gl.createBuffer());touchBuffer=gpu.own('Buffer',gl.createBuffer());
    gl.enable(gl.BLEND);gl.blendFuncSeparate(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA,gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
  }
  function attribute(location,buffer,data){
    gl.bindBuffer(gl.ARRAY_BUFFER,buffer);gl.bufferData(gl.ARRAY_BUFFER,data,gl.STATIC_DRAW);
    gl.enableVertexAttribArray(location);gl.vertexAttribPointer(location,4,gl.FLOAT,false,0,0);gl.vertexAttribDivisor(location,1);
  }
  function distance(x,y,r){
    const radius=Math.min(r.radius??12,r.width*.5,r.height*.5);
    const dx=Math.abs(x-r.x-r.width*.5)-(r.width*.5-radius),dy=Math.abs(y-r.y-r.height*.5)-(r.height*.5-radius);
    return Math.hypot(Math.max(dx,0),Math.max(dy,0))+Math.min(Math.max(dx,dy),0)-radius;
  }
  function buildRelief(rects,index){
    const ink=GPU.ink(rects,width,height,light),image=ink.getContext('2d').getImageData(0,0,ink.width,ink.height);
    function sample(x,y){
      const ix=Math.max(0,Math.min(image.width-1,Math.round(x/width*image.width))),iy=Math.max(0,Math.min(image.height-1,Math.round(y/height*image.height)));
      return image.data[(iy*image.width+ix)*4+3]/255;
    }
    // The mock text relief is replaced by the measured cards, with the original softened shoulders.
    function h(x,y){let d=10000;for(let k=0;k<rects.length;k++)d=Math.min(d,distance(x,y,rects[k]));return (1-smooth((d+5)/11))*24+sample(x,y)*11;}
    const data=new Float32Array(count*4);
    for(let n=0;n<count;n++){const k=n*4,x=pinData[k],y=pinData[k+1];data[k]=h(x,y);data[k+1]=(h(x+3,y)-h(x-3,y))/6;data[k+2]=(h(x,y+3)-h(x,y-3))/6;data[k+3]=sample(x,y);}
    const buffer=reliefBuffers[index]||(reliefBuffers[index]=gpu.own('Buffer',gl.createBuffer()));attribute(index+2,buffer,data);
  }
  function sampleReliefs(){
    if(!gl||!pinData)return;
    gl.bindVertexArray(vao);
    const sourceRects=from.state==='dashboard'?from.rects||[]:[],targetRects=to.state==='dashboard'?to.rects||[]:[];
    buildRelief(['open','frompage'].includes(animation?.name)?targetRects:sourceRects,0);
    buildRelief(targetRects,1);
    // No outgoing web-page pixels or content enter this design.
    buildRelief([],2);
  }
  function rebuildClock(initial=false){
    if(!gl)return;
    clockMask.width=width;clockMask.height=height;
    clockCtx.fillStyle='#fff';clockCtx.textAlign='center';clockCtx.textBaseline='middle';
    const fontSize=Math.min(width*.228,336,height*.32);
    clockCtx.font='450 '+fontSize+'px -apple-system,BlinkMacSystemFont,sans-serif';clockCtx.fillText(clockText,width*.5,height*.514);
    const pixels=clockCtx.getImageData(0,0,width,height).data;
    const textWidth=clockCtx.measureText(clockText).width, textLeft=(width-textWidth)/2;
    const digitLeft=new Float32Array(clockText.length),digitRight=new Float32Array(clockText.length);
    for(let i=0;i<clockText.length;i++){
      digitLeft[i]=textLeft+clockCtx.measureText(clockText.slice(0,i)).width-3;
      digitRight[i]=textLeft+clockCtx.measureText(clockText.slice(0,i+1)).width+3;
    }
    function sample(x,y){return pixels[(Math.max(0,Math.min(height-1,Math.round(y)))*width+Math.max(0,Math.min(width-1,Math.round(x))))*4+3]/255;}
    for(let n=0;n<count;n++){
      const k=n*4,x=pinData[k],y=pinData[k+1],current=sample(x,y);
      let changed=!initial&&clockText.length!==reliefClockText.length;
      if(!initial)for(let d=0;d<clockText.length;d++)if(clockText[d]!==reliefClockText[d]&&x>=digitLeft[d]&&x<=digitRight[d])changed=true;
      clockData[k+3]=changed?1:0;
      clockData[k]=initial?current:pinData[k+2];clockData[k+1]=(sample(x+3,y)-sample(x-3,y))*29/6;clockData[k+2]=(sample(x,y+3)-sample(x,y-3))*29/6;pinData[k+2]=current;
    }
    gl.bindVertexArray(vao);attribute(1,pinBuffer,pinData);attribute(5,clockBuffer,clockData);reliefClockText=clockText;
  }
  function rebuild(){
    if(!gl)return;
    originX=width/2;originY=height/2;
    gl.viewport(0,0,canvas.width,canvas.height);gl.bindVertexArray(vao);
    const step=5.2,fieldW=Math.max(step,Math.min(width-24,1780)),fieldH=Math.max(step,Math.min(height*.83,1020));
    const cols=Math.max(1,Math.floor(fieldW/step)),rows=Math.max(1,Math.floor(fieldH/step));
    const left=(width-(cols-1)*step)/2,top=(height-(rows-1)*step)/2;count=cols*rows;
    bounds[0]=left;bounds[1]=top;bounds[2]=width-left;bounds[3]=height-top;
    farthest=Math.hypot(width/2,height/2);
    pinData=new Float32Array(count*4);clockData=new Float32Array(count*4);let seed=41;
    for(let j=0,n=0;j<rows;j++)for(let i=0;i<cols;i++,n++){const k=n*4;seed=(Math.imul(seed,1664525)+1013904223)|0;pinData[k]=left+i*step;pinData[k+1]=top+j*step;pinData[k+3]=(seed>>>0)/4294967296;}
    touchData=new Float32Array(count*3);touchVelocity=new Float32Array(count*3);
    gl.bindBuffer(gl.ARRAY_BUFFER,touchBuffer);gl.bufferData(gl.ARRAY_BUFFER,touchData,gl.DYNAMIC_DRAW);
    gl.enableVertexAttribArray(6);gl.vertexAttribPointer(6,3,gl.FLOAT,false,0,0);gl.vertexAttribDivisor(6,1);
    rebuildClock(true);sampleReliefs();lastTime=null;
  }
  function relaxPins(time){
    const dt=lastTime===null?0:Math.max(0,Math.min(.05,time-lastTime));lastTime=time;
    if(reduced){touchData.fill(0);touchVelocity.fill(0);}
    else if(dt>0){
      const radius=Math.max(40,Math.min(68,width*.055)),r2=radius*radius,strength=clamp(hand.strength)*2.4;
      // Exact critically damped spring: local pins press in, then relax without a timer.
      const omega=16,decay=Math.exp(-omega*dt);
      for(let n=0;n<count;n++){
        const k=n*4,j=n*3,dx=pinData[k]-hand.x,dy=pinData[k+1]-hand.y;
        const falloff=Math.max(0,1-(dx*dx+dy*dy)/r2);
        for(let axis=0;axis<3;axis++){
          const target=axis===0?strength*falloff*falloff:-strength*4*falloff*(axis===1?dx:dy)/r2;
          const index=j+axis,delta=touchData[index]-target,v=touchVelocity[index],c=v+omega*delta;
          touchData[index]=target+(delta+c*dt)*decay;touchVelocity[index]=(v-omega*c*dt)*decay;
        }
      }
    }
    gl.bindBuffer(gl.ARRAY_BUFFER,touchBuffer);gl.bufferSubData(gl.ARRAY_BUFFER,0,touchData);
  }
  return {
    mount(options){
      canvas=options.canvas;gpu=GPU.device(canvas,{depth:false,stencil:false,premultipliedAlpha:true,powerPreference:'high-performance'});gl=gpu.gl;
      clockMask=document.createElement('canvas');clockCtx=clockMask.getContext('2d',{willReadFrequently:true});
      initialize();
    },
    resize(size){width=Math.max(1,size.width);height=Math.max(1,size.height);ratio=size.ratio;rebuild();},
    theme(value){const next=value==='light';if(next!==light){light=next;sampleReliefs();}},
    moment(name,source,target,hostDurations){
      animation={name,duration:hostDurations[name]};from=source;to=target;sampleReliefs();
    },
    pointer(value){hand=value;},
    reducedMotion(value){reduced=value;if(value){hand={x:0,y:0,strength:0};touchData?.fill(0);touchVelocity?.fill(0);}lastTime=null;},
    frame(f){
      if(!gl||!pinData)return;
      gl.useProgram(program);gl.bindVertexArray(vao);gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
      const nextClock=f.scene?.time||'';
      if(nextClock!==clockText){const initial=!clockText;clockText=nextClock;rebuildClock(initial);}
      relaxPins(f.time);
      if(f.art<=0||(!f.active&&f.to!=='home'))return;
      const name=animation?.name;
      const kind=f.active&&!reduced?(kinds[name]||0):0;
      // Map the host's duration onto the animation timeline; all relative beats stay intact.
      const hostAt=f.t*(animation?.duration||1),at=hostAt*(durations[name]||1)/(animation?.duration||1);
      gl.uniform2f(u.viewport,width,height);gl.uniform2f(u.origin,originX,originY);gl.uniform4fv(u.bounds,bounds);
      gl.uniform1f(u.kind,kind);gl.uniform1f(u.at,at);gl.uniform1f(u.time,reduced||f.frozen?0:f.time);
      gl.uniform1f(u.light,light?1:0);gl.uniform1f(u.pixelRatio,ratio);gl.uniform1f(u.farthest,farthest);
      gl.uniform1f(u.source,from.state==='home'?0:from.state==='dashboard'?1:3);
      gl.uniform1f(u.homeTarget,to.state==='home'?1:0);gl.uniform1f(u.tick,reduced?1:f.tickAge);gl.uniform1f(u.opacity,f.art);
      gl.uniform1f(u.pass,-1);gl.drawArrays(gl.TRIANGLES,0,6);
      gl.uniform1f(u.pass,0);gl.drawArraysInstanced(gl.TRIANGLES,0,6,count);
      gl.uniform1f(u.pass,1);gl.drawArraysInstanced(gl.TRIANGLES,0,6,count);
      gl.uniform1f(u.pass,2);gl.drawArraysInstanced(gl.TRIANGLES,0,6,count);
    },
    dispose(){
      gpu?.dispose();gpu=gl=canvas=program=vao=pinBuffer=clockBuffer=touchBuffer=clockMask=clockCtx=null;
      pinData=clockData=touchData=touchVelocity=null;reliefBuffers.length=0;lastTime=null;
    }
  };
  };
})();
