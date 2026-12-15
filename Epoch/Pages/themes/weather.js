/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Weather v5's approved particle field, camera and daylight volume, driven by the theme host.
(() => {
'use strict';
window.EpochDesigns['weather'] = () => {
 let gpu,gl,canvas,program,buffer,uniforms,skyProgram,skyUniforms,pointVAO,dayTexture;
 let width=1,height=1,pixelRatio=1,dayWidth=0,dayHeight=0,light=false,reduced=false;
 let sourceRects=[],targetRects=[],animation=null,worldTime=0,lastTime=null;
 let weather=0,weatherFrom=0,weatherAt=-10,weatherReady=false;
 let artOpacity=1,shapeFrom=0,shapeTo=0,morph=0,bend=0,arrival=1,exit=0;
 let hand={x:0,y:0,strength:0},pointerX=.5,pointerY=.5,pointerStrength=0,pointerSpeed=0,velocityX=0,velocityY=0;
 let previousX=.5,previousY=.5,inputActive=false;
 const clamp=x=>Math.min(1,Math.max(0,x));
 const smooth=x=>{x=clamp(x);return x*x*(3-2*x);};
 const phase=(t,l,r)=>smooth((t-l)/(r-l));
 const ease=x=>{x=clamp(x);return x*x*x*(x*(x*6-15)+10);};
 let randomSeed=240491;
 function random(){randomSeed=(Math.imul(randomSeed,1664525)+1013904223)>>>0;return randomSeed/4294967296;}
 const count=32768,data=new Float32Array(count*10);
 for(let i=0;i<count;i++){
  const j=i*10;
  data[j]=random();data[j+1]=random();data[j+2]=random();data[j+3]=i/count;
  // The contract provides no page pixels or page layout: retain a neutral seed scatter.
  data[j+8]=data[j];data[j+9]=data[j+1];
 }
 const vs = `#version 300 es
 precision highp float;
 layout(location=0) in vec4 seed;
 layout(location=1) in vec2 studioTarget;
 layout(location=2) in vec2 workTarget;
 layout(location=3) in vec2 pageTarget;
 uniform vec2 resolution,velocity;
 uniform vec4 pointer;
 uniform vec3 impulse;
 uniform float time,ratio,opacity,source,target,morph,bend,arrival,exitAmount,weather,previousWeather,weatherMix,tick,lightTheme;
 out vec4 color;
 out vec3 sprite;
 const float PI=3.14159265359;
 float soft(float a,float b,float x){return smoothstep(a,b,x);}
 float hash(float n){return fract(sin(n*127.1+311.7)*43758.5453);}
 vec2 project(vec3 p){return vec2(.63+p.x/(p.z+3.5)*.94,.465+(.84-p.y)/(p.z+3.5)*.84);}
 // All depths, trails, reflections and rings are analytic; the seed buffer stays resident.
 vec3 field(float mode,out float alpha,out float size,out vec3 style){
  float x=seed.x,y=seed.y,z=seed.z,n=floor(seed.w*32768.);
  vec3 p;alpha=1.;size=1.8;style=vec3(0.,1.,0.);
  if(n<12288.){
   float gx=mod(n,192.)/191.,gz=floor(n/192.)/63.;
   float wx=(gx-.5)*12.8,wz=.12+gz*15.;
   float wave=sin(wx*2.3+wz*1.8-time*.42)*.012+sin(wz*2.7-time*.5+wx)*.01;
   float dist=length(vec2(wx+.8,wz-2.));
   if(tick>=0.&&tick<1.3)wave+=exp(-pow((dist-tick*2.8)*2.5,2.))*sin(dist*12.-tick*9.)*.075*(1.-tick/1.3);
   float light=exp(-wx*wx*.13)*(.4+.6*gz);
   p=vec3(wx,-.57+wave,wz);
   alpha=(.07+.34*light)*pow(max(0.,sin(gx*PI)),.7)*soft(0.,.04,gz)*(1.-soft(.78,1.,gz));
   size=.75+1.25*pow(1.-gz,2.);
   if(mode<.5){alpha*=.9+.3*sin(wx*8.+wz*12.+time*.4);}
   else if(mode<1.5){alpha*=.38;size*=.85;}
   else if(mode<2.5){alpha*=.65;size*=1.3;}
   else if(mode<3.5){p.y+=sin(wx*.8+wz*1.5-time*1.8)*.075;alpha*=1.25;}
   else if(mode<4.5){alpha*=.6;}
   else{alpha*=.13;}
  }else if(n<16384.){
   float angle=x*PI*2.,r=sqrt(y);
   p=vec3(cos(angle)*r*4.2,1.7+pow(1.-r,1.2)*.65+(z-.5)*.45,sin(angle)*r*2.+6.);
   p.x+=sin(time*.06+z*8.)*.2;
   alpha=(.045+.13*(1.-r))*(.3+.7*z);size=1.+z*1.1;
   if(mode<.5){p.y+=sin(p.x+time*.09)*.12;alpha*=.7;}
   else if(mode<1.5){
    float a=angle+time*.006;
    p=vec3(.9+cos(a)*r*1.5,1.65+sin(a)*r*1.5,5.8+z*.8);
    alpha=(.08+.32*pow(1.-r,2.))*(.35+.65*z);size=1.+z*1.8;style.x=1.;
   }else if(mode<2.5){alpha*=.1;}
   else if(mode<3.5){alpha=0.;}
   else if(mode<4.5){p.x+=sin(time*.07+y*8.)*.5;p.y+=sin(p.x*.7+time*.08)*.16;alpha*=1.6;}
   else{p=vec3((x-.5)*18.,.2+y*6.,z*13.);alpha=(.07+.55*pow(z,3.))*(.86+.14*sin(time*.17+x*29.));size=.75+3.5*pow(z,14.);alpha+=soft(.987,1.,z)*.35;style.x=step(.992,z);}
  }else if(n<24576.){
   float local=n-16384.;
   if(mode<.5){
    // Half the streaks are reflected below their own impact plane.
    float group=mod(local,4096.),reflection=step(4096.,local);
    float rx=hash(group+12.),ry=hash(group+512.),rz=hash(group+927.);
    float fall=fract(ry-time*(.3+rz*.22));
    float near=pow(1.-rz,3.);
    p=vec3((rx-.5)*12.+fall*.55,fall*4.8-.57,rz*11.+.15);
    alpha=(.16+.38*near)*soft(0.,.025,fall)*(1.-soft(.94,1.,fall));
    size=2.3+near*24.;style=vec3(2.,.055+near*.09,-.10);
    if(reflection>.5){p.y=-1.14-p.y;p.x+=sin(p.y*22.+time*.7)*.025;alpha*=.18;size*=1.35;style.y*=2.;}
   }else if(mode<1.5){
    p=vec3((x-.5)*12.+sin(time*.13+y*9.)*.4,y*4.-.3+sin(time*.17+x*8.)*.12,z*11.);
    alpha=.06+.25*pow(1.-z,2.);size=1.2+pow(1.-z,5.)*6.;style.x=1.;
   }else if(mode<2.5){
    float near=pow(1.-z,4.),fall=fract(y-time*(.018+z*.018));
    p=vec3((x-.5)*13.+sin(time*.22+z*16.+y*8.)*(.18+near*.35),fall*4.8-.57,z*12.);
    alpha=(.14+.52*near)*soft(0.,.045,fall)*(1.-soft(.96,1.,fall));
    size=1.1+near*13.;style=vec3(1.,1.,0.);
   }else if(mode<3.5){
    float group=floor(local/64.),tail=mod(local,64.)/63.;
    float rx=hash(group+17.),ry=hash(group+31.),rz=hash(group+97.);
    float gust=fract(rx+time*(.09+rz*.06)-tail*.28);
    p=vec3((gust-.5)*14.,-.15+ry*2.5+sin(gust*6.+ry*7.)*.38,rz*11.);
    alpha=(.14+.50*(1.-rz))*pow(sin(tail*PI),2.)*soft(0.,.1,gust)*(1.-soft(.85,1.,gust));
    size=.9+(1.-rz)*1.8;
   }else if(mode<4.5){
    p=vec3((x-.5)*13.+sin(time*.045+y*6.)*.6,.55+y*1.4+sin(x*6.+time*.05)*.2,z*11.);
    alpha=.035+z*.10;size=.9+z*1.4;
   }else{
    p=vec3((x-.5)*20.,-.2+y*7.5,z*16.);alpha=(.06+.68*pow(z,4.))*(.88+.12*sin(time*.21+x*31.));
    size=.55+pow(z,10.)*2.8;style.x=step(.97,z);
   }
  }else{
   float local=n-24576.;
   if(mode<.5){
    if(local<4096.){
     float group=floor(local/64.),angle=mod(local,64.)/64.*PI*2.;
     float rx=hash(group+16.),rz=hash(group+456.),age=fract(time*.49+hash(group+981.));
     float radius=.025+age*(.32+rz*.45);
     p=vec3((rx-.5)*10.+cos(angle)*radius,-.55+sin(age*PI)*.018,.3+rz*9.+sin(angle)*radius);
     alpha=.68*pow(1.-age,2.)*soft(0.,.07,age);size=.9+(1.-rz)*.65;
    }else{
     p=vec3((x-.5)*9.,-1.2-y*2.8,z*9.);
     alpha=.025+pow(1.-z,3.)*.08;size=3.+(1.-z)*8.;style=vec3(2.,.2,0.);
    }
   }else if(mode<1.5){
    p=vec3((x-.5)*12.+sin(time*.07+y*8.)*.5,-.35+y*4.,z*11.);
    alpha=.035+.13*z;size=.7+pow(1.-z,6.)*5.;style.x=1.;
   }else if(mode<2.5){
    p=vec3((x-.5)*13.+sin(time*.19+z*19.)*.3,fract(y-time*.014)*4.8-.57,z*13.);
    alpha=.07+.18*z;size=.8+pow(1.-z,5.)*5.;style.x=1.;
   }else if(mode<3.5){
    float group=floor(local/8.),tip=mod(local,8.)/7.;
    float gx=hash(group+37.),gz=hash(group+829.),wx=(gx-.5)*12.,wz=.1+gz*12.;
    float wind=sin(wz*1.4+wx*.8-time*1.7)*.5+.5;
    p=vec3(wx+tip*tip*(.12+wind*.28),-.57+tip*(.15+hash(group+97.)*.45),wz);
    alpha=(.14+.48*(1.-gz))*(.45+.55*tip)*pow(max(0.,sin(gx*PI)),.6);size=.8+(1.-gz)*.65;
   }else if(mode<4.5){
    p=vec3((x-.5)*12.,.65+y*1.3+sin(x*6.+time*.06)*.2,z*10.);alpha=.035+z*.06;size=1.+z;
   }else{
    p=vec3((x-.5)*22.,-.1+y*8.,z*18.);
    alpha=(.02+.25*z)*(.9+.1*sin(time*.12+y*31.));size=.55+z*.9;
   }
  }
  return p;
 }
 vec2 shape(float s,vec2 resting){if(s<.5)return resting;if(s<1.5)return studioTarget;if(s<2.5)return workTarget;return pageTarget;}
 void main(){
  float alpha,size;vec3 style;vec3 p=field(weather,alpha,size,style);
  if(weatherMix<1.&&previousWeather!=weather){float oldAlpha,oldSize;vec3 oldStyle;vec3 old=field(previousWeather,oldAlpha,oldSize,oldStyle);p=mix(old,p,weatherMix);alpha=mix(oldAlpha,alpha,weatherMix);size=mix(oldSize,size,weatherMix);style=mix(oldStyle,style,weatherMix);}
  vec2 rest=project(p);
  rest.x=.63+(rest.x-.63)*min(1.35,resolution.y/resolution.x*1.58);
  float aspect=resolution.x/resolution.y,n=floor(seed.w*32768.);
  vec2 delta=(rest-pointer.xy)*vec2(aspect,1.);
  float distance=length(delta),near=exp(-dot(delta,delta)*100.)*pointer.z;
  float depth=1./(1.+p.z*.22);
  float wet=weather<.5||weather>1.5&&weather<2.5?1.:0.;
  if(n>=16384.&&n<24576.&&wet>.5){
   float side=delta.x/sqrt(delta.x*delta.x+.0003);
   rest.x+=side*near*.045*depth;rest.y-=near*.035*depth;
   alpha*=1.-near*.78;
  }else if(weather>2.5&&weather<3.5){
   rest+=velocity*near*.028*depth;
   if(n>=24576.)rest.x+=near*.025*depth;
  }else{
   rest+=delta*near*.065*depth/vec2(aspect,1.);
   rest+=velocity*near*.006*depth;
  }
  rest+=(pointer.xy-vec2(.5))*pointer.z*.006*depth;
  vec2 clickDelta=(rest-impulse.xy)*vec2(aspect,1.);
  float clickDistance=length(clickDelta),age=impulse.z;
  float pulse=.5*exp(-pow((clickDistance-age*.21)*32.,2.))*exp(-age*1.7)*step(0.,age);
  if(age<4.){
   if(n<12288.||weather>2.5&&weather<3.5)rest+=clickDelta/max(.03,clickDistance)*pulse*.009/vec2(aspect,1.);
   else rest+=clickDelta/max(.03,clickDistance)*pulse*.014*depth/vec2(aspect,1.);
   alpha+=pulse*.22;
  }
  vec2 s=shape(source,rest),t=shape(target,rest);float q=morph;
  if(source<.5&&target>.5||source>.5&&target<.5)q=smoothstep(seed.z*.06,.94+seed.z*.06,morph);
  vec2 pos=mix(s,t,q);float arc=sin(q*PI);
  pos=mix(pos,rest,bend*arc*arc);pos.x+=arc*sin(seed.x*6.28)*.009;
  float material=source<.5&&target<.5?0.:(source<.5?q:(target<.5?1.-q:1.));material*=1.-bend*arc*arc;
  alpha=mix(alpha,.27+seed.z*.45,material);size=mix(size,1.15+seed.z*.95,material);style=mix(style,vec3(0.,1.,0.),material);
  float arrive=soft(seed.x*.22,seed.x*.22+.7,arrival);pos.y+=(1.-arrive)*(.12+seed.z*.18);alpha*=arrive;
  pos.x+=exitAmount*exitAmount*(.16+seed.z*.3);pos.y-=exitAmount*.018;alpha*=1.-exitAmount;
  if(lightTheme>.5){
   float atmosphere=1.-material;
   if(n>=16384.&&n<24576.)alpha*=mix(1.,1.45,atmosphere);
   if(n>=24576.&&weather<.5)alpha*=mix(1.,1.55,atmosphere);
  }
  vec3 ink=mix(vec3(.72,.77,.80),vec3(.19,.29,.37),lightTheme);
  float sun=mix(previousWeather>.5&&previousWeather<1.5?1.:0.,weather>.5&&weather<1.5?1.:0.,weatherMix);
  ink=mix(ink,mix(vec3(1.,.57,.31),vec3(.68,.29,.12),lightTheme),sun*(1.-material)*(1.-lightTheme));
  float pool=exp(-pow((rest.x-.67)*3.,2.));
  alpha*=mix(.52+.48*pool,1.,material);
  // The clock owns the quiet left-hand space.
  alpha*=mix(1.-.82*exp(-pow((rest.x-.14)*5.,2.)-pow((rest.y-.28)*5.,2.)),1.,material);
  color=vec4(ink,clamp(alpha*opacity,0.,1.));sprite=style;
  gl_Position=vec4(pos.x*2.-1.,1.-pos.y*2.,0.,1.);
  gl_PointSize=max(1.25,size*ratio*clamp(resolution.x/1440.,1.,1.6));
 }`;
 const fs = `#version 300 es
 precision highp float;
 in vec4 color;in vec3 sprite;out vec4 fragColor;
 void main(){
  vec2 q=(gl_PointCoord-.5)*2.;float a;
  if(sprite.x>1.5){
   float c=cos(sprite.z),s=sin(sprite.z);q=mat2(c,-s,s,c)*q;
   float x=q.x/max(.035,sprite.y);
   a=exp(-x*x*2.5)*pow(max(0.,1.-q.y*q.y),1.6);
  }else{
   float r=length(q);
   float sharp=1.-smoothstep(.48,1.,r);
   float bokeh=exp(-r*r*3.)*(1.-smoothstep(.72,1.,r));
   a=mix(sharp,bokeh,clamp(sprite.x,0.,1.));
  }
  a*=color.a;if(a<.002)discard;fragColor=vec4(color.rgb*a,a);
 }`;
 const skyVS=`#version 300 es
 void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));gl_Position=vec4(p*2.-1.,0.,1.);}`;
 const skyFS=`#version 300 es
 precision highp float;
 uniform vec2 resolution,velocity;
 uniform vec4 pointer;
 uniform float ratio,time,weather,previousWeather,weatherMix,lightTheme,sceneOpacity;
 uniform sampler2D daylight;
 out vec4 fragColor;
 float pool(vec2 p,vec2 center,vec2 scale){vec2 q=(p-center)*scale;return 1./(1.+dot(q,q)*dot(q,q));}
 vec3 dayMood(float mode,vec2 p){
  vec2 drift=vec2(sin(time*.018)*.004,cos(time*.012)*.0015);
  drift+=(pointer.xy-.5)*pointer.z*.002;
  vec3 sky=texture(daylight,clamp(p+drift,vec2(.001),vec2(.999))).rgb;
  float ground=smoothstep(.52,.65,p.y);
  float ripple=(sin(p.y*211.+time*.65)+sin(p.y*371.-time*.4))*.0009*ground;
  vec2 reflected=vec2(p.x+ripple,.55-abs(p.y-.55)*.74);
  vec3 mirror=texture(daylight,clamp(reflected+drift,vec2(.001),vec2(.999))).rgb;
  float puddle=pool(p,vec2(.66,.74),vec2(2.6,3.8));
  sky=mix(sky,mix(vec3(.80,.85,.88),mirror*.94, .65+.22*puddle),ground*.76);
  if(mode>.5&&mode<1.5){
   float sun=pool(p,vec2(.71,.28),vec2(4.8,6.8));
   sky=mix(sky,vec3(.99,.98,.94),sun*.68);
  }else if(mode>1.5&&mode<2.5){sky=mix(sky,vec3(.94,.97,.98),.24);}
  else if(mode>2.5&&mode<3.5){sky=mix(sky,vec3(.83,.88,.90),.12);}
  else if(mode>3.5&&mode<4.5){sky=mix(sky,vec3(.72,.79,.84),.17);}
  else if(mode>4.5){sky=mix(sky,vec3(.67,.75,.81),.32);}
  return sky;
 }
 vec3 mood(float mode,vec2 p){
  if(lightTheme>.5)return dayMood(mode,p);
  vec3 base=mix(vec3(.026,.031,.036),vec3(.946,.937,.916),lightTheme);
  float horizon=pool(p,vec2(.66,.55),vec2(2.8,23.));
  float ceiling=pool(p,vec2(.67,.29),vec2(3.5,6.));
  float reflection=pool(p,vec2(.66,.69),vec2(5.,6.));
  float vignette=pool(p,vec2(.64,.47),vec2(1.8,1.3));
  vec3 light=vec3(0.);
  if(mode<.5){
   light=vec3(.075,.085,.096)*ceiling+vec3(.045,.055,.063)*horizon;
   light+=vec3(.018,.026,.035)*reflection;
  }else if(mode<1.5){
   vec2 center=vec2(.71,.31)+(pointer.xy-.5)*pointer.z*.008;
   float halo=pool(p,center,vec2(3.6,4.9));
   float core=pool(p,center,vec2(10.,13.));
   float angle=atan((p.x-center.x)*1.6,center.y-p.y);
   float shafts=pow(.5+.5*sin(angle*13.+time*.025),8.)+pow(.5+.5*sin(angle*21.-time*.017),12.)*.3;
   float shaftFade=pool(p,vec2(.69,.52),vec2(4.,2.5))*smoothstep(.27,.65,p.y);
   light=vec3(.18,.085,.036)*halo+vec3(.13,.061,.024)*core;
   light+=vec3(.045,.027,.012)*shafts*shaftFade+vec3(.04,.023,.012)*reflection;
  }else if(mode<2.5){
   light=vec3(.085,.098,.108)*ceiling+vec3(.038,.047,.055)*horizon;
   light+=vec3(.025,.033,.043)*reflection;
  }else if(mode<3.5){
   float sweep=pool(p,vec2(.61,.46),vec2(2.1,12.));
   light=vec3(.07,.078,.075)*sweep+vec3(.035,.043,.044)*ceiling;
  }else if(mode<4.5){
   float cloud=pool(p,vec2(.65+sin(time*.045)*.025,.37),vec2(2.6,8.));
   light=vec3(.075,.079,.081)*cloud+vec3(.026,.033,.038)*horizon;
  }else{
   base=mix(vec3(.012,.018,.027),base,lightTheme);
   light=vec3(.014,.022,.038)*pool(p,vec2(.67,.31),vec2(2.,3.5));
   light+=vec3(.012,.016,.022)*horizon;
  }
  vec3 dark=base+light*vignette;
  vec3 pale=base-light*.65+vec3(.025)*horizon;
  if(mode>.5&&mode<1.5)pale=base+light.r*vec3(.18,-.24,-.62);
  return mix(dark,pale,lightTheme);
 }
 void main(){
  vec2 p=vec2(gl_FragCoord.x/(resolution.x*ratio),1.-gl_FragCoord.y/(resolution.y*ratio));
  vec3 ink=mood(weather,p);
  if(weatherMix<1.&&previousWeather!=weather)ink=mix(mood(previousWeather,p),ink,weatherMix);
  fragColor=vec4(ink*sceneOpacity,sceneOpacity);
 }`;
 function cloudNoise(x,y){
  const ix=Math.floor(x),iy=Math.floor(y);let fx=x-ix,fy=y-iy;
  fx=fx*fx*(3-2*fx);fy=fy*fy*(3-2*fy);
  const a=cloudHash(ix,iy),b=cloudHash(ix+1,iy),c=cloudHash(ix,iy+1),d=cloudHash(ix+1,iy+1);
  return a+(b-a)*fx+(c-a+(a-b-c+d)*fx)*fy;
 }
 function cloudHash(x,y){let n=Math.imul(x+71,374761393)+Math.imul(y+19,668265263);n=Math.imul(n^(n>>>13),1274126177);return ((n^(n>>>16))>>>0)/4294967295;}
 function bakeDaylight(){
  const scale=384/Math.max(width,height),w=Math.max(2,Math.round(width*scale)),h=Math.max(2,Math.round(height*scale));
  if(dayWidth===w&&dayHeight===h)return;
  dayWidth=w;dayHeight=h;
  const pixels=new Uint8Array(w*h*4);
  const aspect=width/height;
  for(let y=0;y<h;y++)for(let x=0;x<w;x++){
   const u=x/(w-1),v=y/(h-1),cx=(u-.5)*Math.min(1.8,aspect)*3.2+4.1,cy=v*5.2+1.7;
   const large=cloudNoise(cx,cy),medium=cloudNoise(cx*2.1+9,cy*2.1),fine=cloudNoise(cx*4.3,cy*4.3+11);
   const volume=large*.65+medium*.25+fine*.1;
   const bankCenter=.38+(cloudNoise(cx*.9,3.4)-.5)*.13;
   const bank=Math.exp(-(((v-bankCenter)/.13)**2))*(.45+volume*.55);
   const far=Math.exp(-(((v-.51)/.047)**2))*(.4+cloudNoise(cx*2,7.1)*.6);
   const ceiling=(1-smooth((v-.05)/.6))*(.025+volume*.052);
   const veil=Math.exp(-(((v-.53)/.09)**2))*.038;
   const lightWell=Math.exp(-(((u-.28)*1.8)**2+((v-.18)*2.8)**2))*.035;
   const shade=ceiling+bank*.145+far*.038-veil-lightWell;
   const ground=smooth((v-.56)/.35);
   const j=(y*w+x)*4;
   pixels[j]=Math.round((.941-shade-ground*.057)*255);
   pixels[j+1]=Math.round((.958-shade*.83-ground*.036)*255);
   pixels[j+2]=Math.round((.965-shade*.65-ground*.021)*255);pixels[j+3]=255;
  }
  if(gl){gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,dayTexture);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,w,h,0,gl.RGBA,gl.UNSIGNED_BYTE,pixels);}
 }

 function targets(rects,offset){
  const ink=EpochThemeGPU.ink(rects,width,height,light);
  const image=ink.getContext('2d').getImageData(0,0,ink.width,ink.height);
  for(let i=0;i<count;i++){
   const j=i*10,card=rects[i%rects.length];
   if(!card){data[j+offset]=data[j];data[j+offset+1]=data[j+1];continue;}
   let x=data[j],y=data[j+1];
   if(i%5===0){const edge=Math.floor(data[j+2]*4);if(edge===0)x=0;else if(edge===1)x=1;else if(edge===2)y=0;else y=1;}
   const inset=Math.min(1,card.width*.25,card.height*.25);
   const cw=card.width-inset*2,ch=card.height-inset*2,r=Math.min(card.radius??12,cw*.5,ch*.5);
   let px=x*cw,py=y*ch;
   const cx=px<r?r:px>cw-r?cw-r:px,cy=py<r?r:py>ch-r?ch-r:py;
   const dx=px-cx,dy=py-cy,distance=Math.hypot(dx,dy);
   if(distance>r){px=cx+dx*r/distance;py=cy+dy*r/distance;}
   let tx=card.x+inset+px,ty=card.y+inset+py;
   const ix=Math.max(0,Math.min(image.width-1,Math.floor(tx/width*image.width)));
   const iy=Math.max(0,Math.min(image.height-1,Math.floor(ty/height*image.height)));
   // Keep antialiased rounded-edge samples inside the host's measured card ink.
   if(!image.data[(iy*image.width+ix)*4+3]){tx+=(card.x+card.width*.5-tx)*.02;ty+=(card.y+card.height*.5-ty)*.02;}
   data[j+offset]=tx/width;data[j+offset+1]=ty/height;
  }
 }
 function sample(){
  if(!gl)return;
  targets(sourceRects,4);targets(targetRects,6);
  gl.bindBuffer(gl.ARRAY_BUFFER,buffer);gl.bufferSubData(gl.ARRAY_BUFFER,0,data);
 }
 function updateInput(dt){
  if(reduced){pointerStrength=pointerSpeed=velocityX=velocityY=0;inputActive=false;return;}
  const x=hand.x/width,y=hand.y/height,active=hand.strength>0;
  const follow=1-Math.exp(-dt*9),relax=1-Math.exp(-dt*4.5);
  let rawVelocityX=0,rawVelocityY=0;
  if(active){
   if(!inputActive){pointerX=x;pointerY=y;}
   else if(dt>0){rawVelocityX=Math.max(-2,Math.min(2,(x-previousX)/dt));rawVelocityY=Math.max(-2,Math.min(2,(y-previousY)/dt));}
   pointerX+=(x-pointerX)*follow;pointerY+=(y-pointerY)*follow;
  }
  // The host's gentle maximum is .6; v5 intentionally responds at half strength.
  const recent=clamp(hand.strength/.6);
  pointerStrength+=(recent*.5-pointerStrength)*relax;
  velocityX+=(rawVelocityX*recent-velocityX)*follow;velocityY+=(rawVelocityY*recent-velocityY)*follow;
  pointerSpeed+=(Math.min(2,Math.hypot(velocityX,velocityY))-pointerSpeed)*follow;
  previousX=x;previousY=y;inputActive=active;
 }
 function updateWeather(value){
  const next=({rain:0,sun:1,snow:2,wind:3,cloud:4,fog:4,moon:5})[value?.icon]??0;
  if(!weatherReady){weather=weatherFrom=next;weatherReady=true;}
  else if(next!==weather){weatherFrom=weather;weather=next;weatherAt=worldTime;}
 }
 function compose(f){
  artOpacity=0;arrival=1;exit=0;bend=0;morph=0;shapeFrom=shapeTo=0;
  if(reduced){artOpacity=1;return;}
  if(!f.active){artOpacity=f.to==='home'?1:0;return;}
  const p=clamp(f.t),name=animation?.name;
  const from=f.from==='dashboard'?1:f.from==='page'?3:0,to=f.to==='dashboard'?2:f.to==='page'?3:0;
  if(name==='launch'){
   arrival=ease(p);artOpacity=1;
  }else if(name==='open'){
   shapeTo=to;morph=ease((p-.06)/.78);artOpacity=1-phase(p,.86,1);
  }else if(name==='home'){
   shapeFrom=from;morph=ease((p-.04)/.88);artOpacity=phase(p,0,.16);
  }else if(name==='switch'){
   shapeFrom=from;shapeTo=to;morph=ease((p-.04)/.84);bend=1;artOpacity=phase(p,0,.13)*(1-phase(p,.88,1));
  }else if(name==='frompage'){
   shapeFrom=3;shapeTo=to;morph=ease((p-.04)/.84);bend=1;artOpacity=phase(p,0,.17)*(to===0?1:1-phase(p,.88,1));
  }else if(name==='topage'){
   shapeFrom=shapeTo=from;exit=ease(p);artOpacity=(from===0?1:phase(p,0,.12))*(1-phase(p,.46,1));
  }
 }
 return {
  mount(options){
   canvas=options.canvas;gpu=EpochThemeGPU.device(canvas,{premultipliedAlpha:true,depth:false,stencil:false,powerPreference:'high-performance'});gl=gpu.gl;dayWidth=dayHeight=0;
   program=gpu.program(vs,fs);skyProgram=gpu.program(skyVS,skyFS);dayTexture=gpu.texture();
   gl.useProgram(skyProgram);gl.uniform1i(gl.getUniformLocation(skyProgram,'daylight'),0);
   skyUniforms={};for(const name of ['resolution','ratio','time','weather','previousWeather','weatherMix','lightTheme','sceneOpacity','pointer'])skyUniforms[name]=gl.getUniformLocation(skyProgram,name);
   gl.useProgram(program);gl.enable(gl.BLEND);gl.blendFunc(gl.ONE,gl.ONE_MINUS_SRC_ALPHA);
   buffer=gpu.own('Buffer',gl.createBuffer());gl.bindBuffer(gl.ARRAY_BUFFER,buffer);gl.bufferData(gl.ARRAY_BUFFER,data,gl.DYNAMIC_DRAW);
   pointVAO=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(pointVAO);
   for(let i=0;i<4;i++){gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,i===0?4:2,gl.FLOAT,false,40,i===0?0:(i*8+8));}
   uniforms={};for(const name of ['resolution','time','ratio','opacity','source','target','morph','bend','arrival','exitAmount','weather','previousWeather','weatherMix','tick','lightTheme','pointer','velocity','impulse'])uniforms[name]=gl.getUniformLocation(program,name);
  },
  resize(size){
   width=size.width;height=size.height;pixelRatio=size.ratio;
   bakeDaylight();sample();gl.viewport(0,0,canvas.width,canvas.height);
  },
  theme(value){const next=value==='light';if(next!==light){light=next;sample();}},
  moment(name,from,to,durations){animation={name,duration:durations[name]};sourceRects=from.rects||[];targetRects=to.rects||[];sample();},
  pointer(value){hand=value;},
  reducedMotion(value){reduced=value;},
  frame(f){
   if(!gl)return;
   const dt=lastTime===null?0:Math.max(0,Math.min(.05,f.time-lastTime));lastTime=f.time;worldTime=f.time;
   updateWeather(f.scene?.weather);updateInput(dt);compose(f);
   artOpacity=Math.min(artOpacity,f.art);
   gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
   if(artOpacity<=.0001)return;
   const weatherBlend=reduced?1:smooth((worldTime-weatherAt)/.85);
   const name=animation?.name;
   const material=reduced?1:f.active?(name==='open'?1-morph:name==='home'||name==='frompage'&&f.to==='home'?morph:name==='switch'||name==='frompage'?Math.sin(morph*Math.PI)**2:name==='launch'?arrival:f.from==='home'?1:0):f.to==='home'?1:0;
   const renderTime=reduced||f.frozen?17.25:worldTime;
   gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,dayTexture);
   gl.useProgram(skyProgram);gl.bindVertexArray(null);
   gl.uniform2f(skyUniforms.resolution,width,height);gl.uniform1f(skyUniforms.ratio,pixelRatio);
   gl.uniform1f(skyUniforms.time,renderTime);gl.uniform1f(skyUniforms.weather,weather);gl.uniform1f(skyUniforms.previousWeather,weatherFrom);gl.uniform1f(skyUniforms.weatherMix,weatherBlend);
   gl.uniform1f(skyUniforms.lightTheme,light?1:0);gl.uniform1f(skyUniforms.sceneOpacity,artOpacity*material);
   gl.uniform4f(skyUniforms.pointer,pointerX,pointerY,pointerStrength,pointerSpeed);
   gl.drawArrays(gl.TRIANGLES,0,3);
   gl.useProgram(program);gl.bindVertexArray(pointVAO);
   gl.uniform2f(uniforms.resolution,width,height);gl.uniform1f(uniforms.ratio,pixelRatio);
   gl.uniform4f(uniforms.pointer,pointerX,pointerY,pointerStrength,pointerSpeed);
   gl.uniform2f(uniforms.velocity,velocityX,velocityY);
   // The host exposes pointer movement, with no click impulse channel.
   gl.uniform3f(uniforms.impulse,.5,.65,10);
   gl.uniform1f(uniforms.time,renderTime);gl.uniform1f(uniforms.opacity,artOpacity);gl.uniform1f(uniforms.source,shapeFrom);gl.uniform1f(uniforms.target,shapeTo);gl.uniform1f(uniforms.morph,morph);gl.uniform1f(uniforms.bend,bend);gl.uniform1f(uniforms.arrival,arrival);gl.uniform1f(uniforms.exitAmount,exit);gl.uniform1f(uniforms.weather,weather);gl.uniform1f(uniforms.previousWeather,weatherFrom);gl.uniform1f(uniforms.weatherMix,weatherBlend);gl.uniform1f(uniforms.tick,reduced?-10:f.tickAge);gl.uniform1f(uniforms.lightTheme,light?1:0);gl.drawArrays(gl.POINTS,0,count);

  },
  dispose(){gpu?.dispose();gpu=gl=canvas=program=buffer=skyProgram=pointVAO=dayTexture=null;uniforms=skyUniforms=null;lastTime=null;}
 };
};
})();
