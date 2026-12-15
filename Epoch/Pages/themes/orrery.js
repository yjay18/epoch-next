/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Orrery IV's approved geometry, camera and choreography, driven exclusively by the Dotted host.
(() => {
'use strict';
window.EpochDesigns['orrery'] = () => {
 let gpu,gl,canvas,light=false,reduced=false,current=null,previous=null,tickAge=99;
 const TAU=Math.PI*2,clamp=x=>Math.max(0,Math.min(1,x));
 const ease=x=>{x=clamp(x);return x*x*x*(x*(x*6-15)+10)};
 const range=(x,a,b)=>clamp((x-a)/(b-a)),mix=(a,b,t)=>a+(b-a)*t;
 const bg=new Float32Array(3),ink=new Float32Array(3);
 let width=1,height=1,dpr=1,radius=1,cx=0,cy=0,px=0,py=0,pr=1,state='start';
 let artOpacity=1,orbitOpacity=1,arrival=1,zoom=1,pan=0,resolve=0,sphereOpacity=0,artRotation=0,gate=1;
 let textureName='dashboard',topDown=0,alignment=0,unfold=0,spin=0,extension=1,ignition=1;
 let transferMode=0,reveal=0,sweep=0,folioShrink=0,folioIngress=0;
 // The host supplies up to 64 real cards; the six original tracks retain their approved geometry.
 const cardRects={dashboard:new Float32Array(256),dashboardB:new Float32Array(256),page:new Float32Array(256)};
 const cardCounts={dashboard:0,dashboardB:0,page:0},textureSlots={};
 let sourceRects=[],targetRects=[];
 const bodies=new Float64Array([
  0,0,0,.103,0,0,0,
  .21,2.7,.026,.035,0,0,0,
  .36,4.75,.020,.052,0,0,0,
  .53,5.9,.016,.072,0,0,0,
  .73,.9,.012,.091,0,0,0,
  .96,3.4,.008,.098,0,0,0,
  1.20,2.35,.006,.050,0,0,0,
  .73,.9,.012,.015,.127,2.0,.12,
  .73,.9,.012,.010,.185,4.4,.066,
  .36,4.75,.020,.011,.079,.3,.11,
  1.20,2.35,.006,.013,.092,4.8,.08
 ]);
 const bodyScreen=new Float32Array(44),hoverLevels=new Float32Array(11);
 let poseTilt=.40,poseRotation=-.44,leanX=0,leanY=0,leanSpeed=0;
 let hand={x:0,y:0,strength:0},pointerX=0,pointerY=0,pointerSpeed=0;
 let pointerPixelX=0,pointerPixelY=0,hovered=-1,clickAge=10,kick=0,kickVelocity=0;
 let pointProgram,transferProgram,pointVAO,triVAO,pointCount=0,pu,tu,pointData;
 function blank(){topDown=alignment=unfold=spin=0;extension=ignition=1;transferMode=reveal=sweep=folioShrink=folioIngress=0;artOpacity=1;orbitOpacity=1;arrival=1;zoom=1;pan=0;resolve=0;sphereOpacity=0;artRotation=0;gate=1}
 function rest(name){blank();state=name;if(name!=='start')artOpacity=0}
 function theme(value){light=value==='light';bg.set(light?[244/255,242/255,238/255]:[13/255,13/255,13/255]);ink.set(light?[.13,.125,.115]:[.88,.87,.84]);snapshots()}
 // Original normalized beat windows; host durations own the navigation deadline.
 function openBeat(p,name){
  textureName=name;topDown=ease(range(p,.025,.43));spin=1.08*ease(range(p,0,.38));
  alignment=ease(range(p,.20,.49));unfold=ease(range(p,.40,.79));
  orbitOpacity=1-ease(range(p,.77,.96));
  sphereOpacity=ease(range(p,.55,.73))*(1-ease(range(p,.925,1)));
  reveal=ease(range(p,.54,.88));resolve=ease(range(p,.83,.965));
 }
 function sample(m,t){
  blank();const p=clamp(t/m.duration);state=m.source;textureName=m.target==='dashboardB'?'dashboardB':'dashboard';
  switch(m.name){
   case 'launch':
    ignition=ease(range(p,0,.26));arrival=ease(range(p,0,.88));
    extension=ease(range(p,.10,.93));spin=-1.85*(1-ease(range(p,.08,.96)));break;
   case 'open':openBeat(p,m.target);break;
   case 'home':openBeat(1-p,m.source);break;
   case 'switch':
    transferMode=1;textureName=m.source;sweep=ease(range(p,.08,.92));
    orbitOpacity=0;sphereOpacity=1-ease(range(p,.88,1));reveal=1;
    resolve=1-ease(range(p,0,.19))+ease(range(p,.77,.96));break;
   case 'frompage':
    // No page pixels cross the contract: the folio carries neutral geometry-only ink.
    if(p<.31){
     transferMode=2;textureName='page';sphereOpacity=1-ease(range(p,.285,.31));
     folioShrink=ease(range(p,0,.215));folioIngress=ease(range(p,.195,.305));
     orbitOpacity=ease(range(p,.08,.245));
    }else if(m.target!=='start')openBeat(range(p,.31,1),m.target);
    break;
   // The host fades retained outgoing art and starts the real page immediately.
   case 'topage':if(m.source!=='start')artOpacity=0;break;
  }
 }
 function projectTarget(time){
  poseTilt=mix(.40+.007*Math.sin(time*.022)+leanY*.055+leanSpeed*.009,1,topDown);
  poseRotation=(-.44+artRotation+.006*Math.sin(time*.018)+leanX*.045+kick*.018)*(1-topDown);
  const c=Math.cos(poseRotation),s=Math.sin(poseRotation),zscale=Math.sqrt(1-poseTilt*poseTilt);
  for(let i=0;i<11;i++){
   const j=i*7,k=i*4;
   let angle=bodies[j+1]+time*bodies[j+2]+spin*(.65+bodies[j]*.35);
   angle-=Math.atan2(Math.sin(angle),Math.cos(angle))*alignment;
   let x=bodies[j]*Math.cos(angle)*extension,y=bodies[j]*Math.sin(angle)*extension;
   if(bodies[j+4]){const a=bodies[j+5]+time*bodies[j+6];x+=Math.cos(a)*bodies[j+4];y+=Math.sin(a)*bodies[j+4]}
   const z=y*zscale,f=1/(1+z*.24);y*=poseTilt;
   bodyScreen[k]=(x*c-y*s)*f;bodyScreen[k+1]=(x*s+y*c)*f;bodyScreen[k+2]=bodies[j+3]*f;bodyScreen[k+3]=z;
   if(i>0&&i<7&&unfold>0&&cardCounts[textureName]>0){const cards=cardRects[textureName],card=Math.min(i-1,cardCounts[textureName]-1)*4;bodyScreen[k]=mix(bodyScreen[k],(cards[card]+cards[card+2]*.5-cx)/radius,unfold);bodyScreen[k+1]=mix(bodyScreen[k+1],(cards[card+1]+cards[card+3]*.5-cy)/radius,unfold)}
  }
  px=bodyScreen[16]*radius;py=bodyScreen[17]*radius;pr=bodyScreen[18]*radius;
 }
 function react(dt){
  if(reduced){leanX=leanY=leanSpeed=kick=kickVelocity=0;clickAge=10;hovered=-1;hoverLevels.fill(0);return}
  const awake=hand.strength>0&&state==='start'&&!current;
  const rest=awake?hand.strength:0;
  if(awake&&dt>0)pointerSpeed=Math.max(pointerSpeed,Math.min(1.5,Math.hypot(hand.x-pointerPixelX,hand.y-pointerPixelY)/Math.max(8,dt*1000)*.35));
  pointerX=(hand.x/width-.5)*2;pointerY=(hand.y/height-.5)*2;
  pointerPixelX=hand.x;pointerPixelY=hand.y;
  const follow=1-Math.exp(-dt*4.8);
  leanX+=(pointerX*rest-leanX)*follow;leanY+=(pointerY*rest-leanY)*follow;
  leanSpeed+=(pointerSpeed*rest-leanSpeed)*(1-Math.exp(-dt*3));
  pointerSpeed*=Math.exp(-dt*5);clickAge+=dt;
  kickVelocity+=(-72*kick-17*kickVelocity)*dt;kick+=kickVelocity*dt;
  hovered=-1;
  if(awake){let best=1.6;for(let i=1;i<7;i++){
   const k=i*4,dx=(pointerPixelX-cx-bodyScreen[k]*radius)/(bodyScreen[k+2]*radius),dy=(pointerPixelY-cy-bodyScreen[k+1]*radius)/(bodyScreen[k+2]*radius),d=dx*dx+dy*dy;
   if(d<best){best=d;hovered=i}
  }}
  for(let i=0;i<11;i++)hoverLevels[i]+=((i===hovered?rest:0)-hoverLevels[i])*(1-Math.exp(-dt*7));
 }
 function uniforms(p,names){const out={};for(const n of names)out[n]=gl.getUniformLocation(p,n);return out}
 function geometry(){
  const data=[];let seed=71022;const random=()=>{seed=(Math.imul(seed,1664525)+1013904223)>>>0;return seed/4294967296};
  // orbit / local normal / radius, opacity, moon radius, moon phase / moon speed / body index.
  function put(r,a,s,k,x,y,z,d,size,alpha,mr=0,ma=0,ms=0,id=-1){data.push(r,a,s,k,x,y,z,d,size,alpha,mr,ma,ms,id)}
  for(let i=1;i<7;i++){
   const j=i*7,r=bodies[j],n=Math.round(1800*r);
   for(let k=0;k<n;k++)put(r,k/n*TAU,0,0,0,0,0,k%15===0?1.05:.72,0,k%15===0?.46:.24,0,0,0,i);
   // Minute subdivisions, with a second row only at the hour indices.
   for(let k=0;k<240;k++){
    const a=k/240*TAU,major=k%20===0;
    put(r+.009,a,0,0,0,0,0,major?1.03:.63,0,major?.42:.16,0,0,0,i);
    if(major)for(let t=1;t<5;t++)put(r+.009+t*.0027,a,0,0,0,0,0,.67,0,.23,0,0,0,i);
   }
  }
  function sphere(id){
   const j=id*7,size=bodies[j+3],pitch=.0026;
   for(let y=-size;y<=size;y+=pitch)for(let x=-size;x<=size;x+=pitch){
    const xx=x+(random()-.5)*pitch*.20,yy=y+(random()-.5)*pitch*.20,rr=(xx*xx+yy*yy)/(size*size);
    if(rr>.997)continue;
    put(bodies[j],bodies[j+1],bodies[j+2],id===0?2:1,xx/size,yy/size,Math.sqrt(1-rr),1.34+random()*.18,size,id===0?0:.98,bodies[j+4],bodies[j+5],bodies[j+6],id);
   }
  }
  // Original solar lattice's integrated coverage: pi/4 * (1.43/(670*.0026))^2 * .65.
  for(let i=0;i<11;i++)sphere(i);
  put(0,0,0,5,0,0,1,1,bodies[3],.34,0,0,0,0);
  // Sparse orange dust falls off continuously from the solar limb.
  for(let i=0;i<7400;i++){
   const a=random()*TAU,r=.105+Math.pow(random(),1.9)*.135;
   put(0,0,0,2,Math.cos(a),Math.sin(a),0,.54+random()*.53,r,Math.exp(-(r-.105)*27)*.30);
  }
  for(let i=7;i<11;i++){
   const j=i*7;
   for(let k=0;k<280;k++)put(bodies[j],bodies[j+1],bodies[j+2],0,0,0,0,.64,0,.19,bodies[j+4],k/280*TAU,0,i);
  }
  // Nested annuli and a narrow Cassini division; every mark belongs to the ring plane.
  const ringAngle=-.24,rc=Math.cos(ringAngle),rs=Math.sin(ringAngle);
  for(let band=0;band<31;band++){
   if(band===13||band===14)continue;
   const r=.110+band*.0021,n=Math.round(r*2600);
   for(let k=0;k<n;k++){
    const a=(k+.35*(band%2))/n*TAU,x=Math.cos(a),y=Math.sin(a)*.37;
    put(.96,3.4,.008,4,x*rc-y*rs,x*rs+y*rc,Math.sin(a)*.929,.86+random()*.18,r,(band<13?.62:.43)*( .82+random()*.18),0,0,0,5);
   }
  }
  // Independent subpixel stars, with no screen-space grid or bright constellation lines.
  for(let i=0;i<1750;i++){
   const x=random(),y=random(),edge=Math.min(x,1-x,y,1-y);
   put(x,y,0,3,0,0,0,random()<.035?1.02:.46+random()*.22,0,(.07+random()*.17)*Math.min(1,edge*12));
  }
  pointData=new Float32Array(data);pointCount=data.length/14;
 }
 function initGL(){
  geometry();
  pointProgram=gpu.program(`#version 300 es
precision highp float;
layout(location=0) in vec4 a_orbit;
layout(location=1) in vec4 a_local;
layout(location=2) in vec4 a_detail;
layout(location=3) in float a_moonSpeed;
layout(location=4) in float a_body;
uniform vec3 u_ink;
uniform vec2 u_size,u_center,u_target,u_pose;
uniform vec4 u_bodies[11];
uniform float u_hover[11];
uniform vec2 u_pulse;
uniform float u_radius,u_dpr,u_time,u_zoom,u_pan,u_opacity,u_arrival,u_gate,u_tick,u_transfer;
uniform vec4 u_mechanism,u_cards[64];
uniform float u_spin,u_extension,u_ignition,u_cardCount;
vec2 track(float a,vec4 card){
 float r=min(14.,min(card.z,card.w)*.2),w=card.z-2.*r,h=card.w-2.*r,arc=1.570796327*r;
 float d=fract(a/6.283185307+1.)*(2.*w+2.*h+4.*arc);vec2 p;
 if(d<w)p=vec2(r+d,0.);
 else if((d-=w)<arc){float t=d/r-1.570796327;p=vec2(card.z-r,r)+r*vec2(cos(t),sin(t));}
 else if((d-=arc)<h)p=vec2(card.z,r+d);
 else if((d-=h)<arc){float t=d/r;p=vec2(card.z-r,card.w-r)+r*vec2(cos(t),sin(t));}
 else if((d-=arc)<w)p=vec2(card.z-r-d,card.w);
 else if((d-=w)<arc){float t=d/r+1.570796327;p=vec2(r,card.w-r)+r*vec2(cos(t),sin(t));}
 else if((d-=arc)<h)p=vec2(0.,card.w-r-d);
 else{float t=(d-h)/r+3.141592654;p=vec2(r,r)+r*vec2(cos(t),sin(t));}
 return card.xy+p;
}
out float v_kind,v_alpha;
void main(){
 float kind=a_orbit.w,angle=a_orbit.y+u_time*a_orbit.z+u_spin*(.65+a_orbit.x*.35);
 if(kind!=0.||a_detail.z>0.)angle-=atan(sin(angle),cos(angle))*u_mechanism.y;
 float tilt=u_pose.x,rotation=u_pose.y;
 vec3 w=vec3(a_orbit.x*cos(angle),a_orbit.x*sin(angle)*tilt,a_orbit.x*sin(angle)*sqrt(max(0.,1.-tilt*tilt)))*u_extension;
 if(a_detail.z>0.){float a=a_detail.w+u_time*a_moonSpeed;w+=vec3(cos(a),sin(a)*tilt,sin(a)*sqrt(1.-tilt*tilt))*a_detail.z;}
 float c=cos(rotation),s=sin(rotation),perspective=1./(1.+w.z*.24);
 vec2 center=vec2(w.x*c-w.y*s,w.x*s+w.y*c)*perspective;
 vec2 pos=center+a_local.xy*a_detail.x*perspective;
 float depth=w.z;
 if(kind==1.||(kind==2.&&a_local.z>0.))depth-=a_local.z*a_detail.x;
 if(kind==4.)depth+=a_local.z*a_detail.x;
 if(kind==2.&&a_local.z==0.)pos*=1.+u_pulse.y*.025;
 if(kind==3.){pos=(a_orbit.xy*u_size-u_center)/u_radius;depth=10.;}
 float alpha=a_detail.y,diameter=a_local.w;
 if(kind==2. && a_local.z>0. && u_ink.r<.5)alpha=.94;
 float focus=a_body>=0.?u_hover[int(a_body)]:0.;
 if(kind==1.||(kind==2.&&a_local.z>0.)){
  vec3 normal=vec3(a_local.xy,a_local.z);
  vec3 lamp=kind==2.?normalize(vec3(-.25,-.3,1.)):normalize(vec3(-center,w.z*.85));
  float illumination=max(0.,dot(normal,lamp));
  float shade=kind==2.?.74+.26*normal.z:.045+.955*pow(illumination,.70);
  // On paper a planet prints its night side dark and keeps the sunlit side light grey, like the Lunar halftone.
  if(u_ink.r<.5&&kind==1.)shade=mix(.94,.30,pow(illumination,.70));
  alpha*=shade;
  diameter*=kind==2.?1.:u_ink.r<.5?mix(1.13,.55,sqrt(illumination)):.46+.67*sqrt(illumination);
  alpha=min(1.,alpha*(1.+focus*.7)+focus*.07);
 }
 // Opaque spherical silhouettes prevent a far orbit or ring showing through the dark hemisphere.
 for(int i=0;i<11;i++){
  if(float(i)==a_body&&(kind==1.||kind==2.||kind==5.))continue;
  vec4 body=u_bodies[i];vec2 d=pos-body.xy;float rr=body.z*body.z-dot(d,d);
  if(u_mechanism.z==0.&&rr>0.&&depth>body.w-sqrt(rr)+.0004){alpha=0.;break;}
 }
 float phase=fract(a_orbit.y/6.2831853+1.);
 float appear=smoothstep(phase*.52,phase*.52+.26,u_arrival);
 if(kind>0.)appear=smoothstep(.04+a_orbit.x*.18,.33+a_orbit.x*.28,u_arrival);
 if(kind==3.)appear=smoothstep(.0,.7,u_arrival);
 float retract=smoothstep(phase*.65,phase*.65+.35,u_gate);
 if(kind==0.){
  float tick=u_tick>0.?exp(-pow((phase-u_tick)*27.,2.))*.45:0.;
  float pulse=exp(-pow((a_orbit.x-u_pulse.x*.9)*10.,2.))*u_pulse.y*.22;
  // The selected track emerges gradually rather than switching to a solid line.
  alpha+=focus*.42+tick+pulse;diameter+=focus*.22;
  if(u_ink.r<.5){alpha=min(1.,alpha*2.1);diameter*=1.18;} // orbit ink reads as clearly on paper as the light marks do on black
 }
 if(a_body==4.&&kind==1.)alpha*=1.-u_transfer;
 float fold=u_mechanism.z;
 float cameraScale=mix(1.,min(1.,min(u_size.x*.39,u_size.y*.40)/(u_radius*1.20)),u_mechanism.x);
 pos*=cameraScale;
 if(kind==5.)diameter=2.*a_detail.x*670.;
 if(kind==2.||kind==5.)alpha*=u_ignition*(1.-smoothstep(.22,.67,fold));
 if(kind==3.)alpha*=1.-smoothstep(.10,.72,u_mechanism.x);
 if(kind==4.||a_detail.z>0.)alpha*=1.-smoothstep(.12,.65,fold);
 if(fold>0.&&u_cardCount>0.&&a_body>=1.&&a_body<=6.&&a_detail.z==0.&&kind!=4.){
  int id=min(int(a_body)-1,int(u_cardCount)-1);vec4 card=u_cards[id];
  vec2 target=kind==0.?track(a_orbit.y,card):card.xy+card.zw*(.5+a_local.xy*.46);
  pos=mix(pos,(target-u_center)/u_radius,fold);
  if(kind==1.)alpha*=1.-smoothstep(.48,.94,fold);
  if(a_body>u_cardCount)alpha*=1.-fold;
 }

 pos=(pos*u_radius-u_target*u_pan)*u_zoom+u_center;
 gl_Position=vec4(pos/u_size*vec2(2.,-2.)+vec2(-1.,1.),0.,1.);
 gl_PointSize=max(.65,diameter*u_radius/670.*perspective*u_dpr*min(u_zoom,7.)*cameraScale);
 v_alpha=alpha*u_opacity*appear*retract;v_kind=kind;
}`,`#version 300 es
precision highp float;
in float v_kind,v_alpha;
uniform vec3 u_ink;
out vec4 color;
void main(){
 if(v_alpha<.001)discard;
 float r=length(gl_PointCoord-.5)*2.;if(r>1.)discard;
 float alpha=(1.-smoothstep(.62,1.,r))*v_alpha;
 if(v_kind==5.){
  float z=sqrt(max(0.,1.-r*r));
  float grain=fract(sin(dot(gl_FragCoord.xy,vec2(12.9898,78.233)))*43758.5453);
  alpha=(1.-smoothstep(1.-fwidth(r),1.,r))*v_alpha*(.74+.26*z)*(.9+.2*grain);
 }
 if(u_ink.r<.5 && v_kind==2.)alpha=min(1.,alpha*1.9);
 if(u_ink.r<.5 && v_kind==5.)alpha*=.36;
 vec3 pigment=v_kind==2.||v_kind==5.?vec3(1.,.353,.122):u_ink;
 color=vec4(pigment*alpha,alpha);
}`);
  pointVAO=gpu.own('VertexArray',gl.createVertexArray());gl.bindVertexArray(pointVAO);const buffer=gpu.own('Buffer',gl.createBuffer());gl.bindBuffer(gl.ARRAY_BUFFER,buffer);gl.bufferData(gl.ARRAY_BUFFER,pointData,gl.STATIC_DRAW);
  for(let i=0;i<3;i++){gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,4,gl.FLOAT,false,56,i*16)}
  gl.enableVertexAttribArray(3);gl.vertexAttribPointer(3,1,gl.FLOAT,false,56,48);
  gl.enableVertexAttribArray(4);gl.vertexAttribPointer(4,1,gl.FLOAT,false,56,52);
  pu=uniforms(pointProgram,['u_size','u_center','u_target','u_radius','u_dpr','u_time','u_zoom','u_pan','u_opacity','u_arrival','u_pose','u_gate','u_tick','u_transfer','u_ink','u_bodies[0]','u_hover[0]','u_pulse','u_mechanism','u_spin','u_extension','u_ignition','u_cards[0]','u_cardCount']);
  transferProgram=gpu.program(`#version 300 es
precision highp float;
void main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));gl_Position=vec4(p*2.-1.,0.,1.);}`,`#version 300 es
precision highp float;
uniform vec2 u_size;
uniform float u_dpr,u_resolve,u_opacity,u_reveal,u_sweep,u_mode,u_folioRound,u_folioMix,u_cardCount;
uniform vec4 u_cards[64],u_folio;
uniform vec3 u_bg,u_ink;
uniform sampler2D u_dashboard,u_next;
out vec4 color;
vec2 rotate(vec2 p,float a){float c=cos(a),s=sin(a);return mat2(c,s,-s,c)*p;}
void main(){
 vec2 p=vec2(gl_FragCoord.x/u_dpr,u_size.y-gl_FragCoord.y/u_dpr);
 float pitch=6.,aa=.55/u_dpr,coverage=1.;vec2 samplePoint=p;
 vec2 cell=(floor(p/pitch)+.5)*pitch;
 vec3 exact,print;
 if(u_mode>1.5){
  vec2 q=(p-u_folio.xy)/u_folio.zw;
  float radius=min(u_folio.z,u_folio.w)*u_folioRound;
  vec2 box=abs(p-u_folio.xy)-u_folio.zw+radius;
  float sdf=length(max(box,0.))+min(max(box.x,box.y),0.)-radius;
  if(sdf>1.)discard;coverage=1.-smoothstep(-aa,aa,sdf);
  vec2 uv=q*.5+.5;exact=texture(u_dashboard,uv).rgb;
  vec2 grid=(floor((p-u_folio.xy)/2.4)+.5)*2.4;
  float z=sqrt(max(0.,1.-dot(q,q))),shade=.07+.93*max(0.,dot(normalize(vec3(-.55,-.4,1.)),vec3(q,z)));
  float dotMask=1.-smoothstep(.55,.95,length((p-u_folio.xy)-grid));
  vec3 pigment=mix(exact,u_ink*shade,u_folioMix);
  float alpha=coverage*mix(1.,dotMask*shade,u_folioRound)*u_opacity;
  color=vec4(pigment*alpha,alpha);return;
 }
 if(u_mode>.5){
  vec2 pivot=vec2(-.12*u_size.x,1.08*u_size.y);
  float angle=atan((p-pivot).y,(p-pivot).x);
  float first=atan(-1.08*u_size.y,.12*u_size.x),last=atan(-.08*u_size.y,1.12*u_size.x);
  float lead=mix(first-.12,last+.12,u_sweep);
  float front=1.-smoothstep(lead-.085,lead+.085,angle);
  float torque=sin(u_sweep*3.141592654)*.065;
  vec2 a=rotate(p-pivot,-torque*(1.-front))+pivot;
  vec2 b=rotate(p-pivot,torque*front)+pivot;
  vec2 ac=(floor(a/pitch)+.5)*pitch,bc=(floor(b/pitch)+.5)*pitch;
  vec3 ea=texture(u_dashboard,clamp(a/u_size,0.,1.)).rgb,eb=texture(u_next,clamp(b/u_size,0.,1.)).rgb;
  vec3 pa=texture(u_dashboard,clamp(ac/u_size,0.,1.)).rgb,pb=texture(u_next,clamp(bc/u_size,0.,1.)).rgb;
  exact=mix(ea,eb,front);print=mix(pa,pb,front);
 }else{
  exact=texture(u_dashboard,p/u_size).rgb;print=texture(u_dashboard,cell/u_size).rgb;
  float spread=0.;
  for(int i=0;i<64;i++){
   if(float(i)>=u_cardCount)break;
   vec4 card=u_cards[i];vec2 q=abs(cell-card.xy-card.zw*.5)/(card.zw*.5+vec2(18.));
   float local=length(q)*.54+float(i)*.025;
   spread=max(spread,1.-smoothstep(u_reveal*1.6-.15,u_reveal*1.6,local));
  }
  coverage=mix(spread,1.,smoothstep(.78,1.,u_reveal));
 }
 float density=clamp(length(print-u_bg)*1.4,.035,1.);
 float dotRadius=mix(pitch*(.12+.32*sqrt(density)),pitch*.86,clamp(u_resolve,0.,1.));
 float mask=1.-smoothstep(dotRadius-aa,dotRadius+aa,length(p-cell));
 vec3 pigment=mix(print,exact,smoothstep(.08,.72,u_resolve));
 float alpha=coverage*mask*u_opacity;color=vec4(pigment*alpha,alpha);
}`);
  tu=uniforms(transferProgram,['u_size','u_dpr','u_resolve','u_opacity','u_bg','u_ink','u_dashboard','u_next','u_cards[0]','u_cardCount','u_reveal','u_sweep','u_mode','u_folio','u_folioRound','u_folioMix']);triVAO=gpu.own('VertexArray',gl.createVertexArray());
  gl.enable(gl.BLEND);gl.blendFunc(gl.ONE,gl.ONE_MINUS_SRC_ALPHA);gl.disable(gl.DEPTH_TEST);
  for(const name of ['dashboard','dashboardB','page'])textureSlots[name]=gpu.texture();
 }
 function snapshot(name,rects){
  cardRects[name].fill(0);cardCounts[name]=Math.min(64,rects.length);
  for(let i=0;i<cardCounts[name];i++){const r=rects[i];cardRects[name].set([r.x,r.y,r.width,r.height],i*4)}
  const image=EpochThemeGPU.ink(rects,width,height,light),ctx=image.getContext('2d');
  // Fill only the shared geometry canvas, never read or capture owner content.
  ctx.globalCompositeOperation='destination-over';ctx.fillStyle=light?'#f4f2ee':'#0d0d0d';ctx.fillRect(0,0,width,height);ctx.globalCompositeOperation='source-over';
  gl.bindTexture(gl.TEXTURE_2D,textureSlots[name]);gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL,false);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA,gl.RGBA,gl.UNSIGNED_BYTE,image);
 }
 function snapshots(){if(!gl||!transferProgram)return;snapshot('dashboard',current?.name==='switch'?sourceRects:current?.name==='home'||current?.name==='topage'?sourceRects:targetRects);snapshot('dashboardB',targetRects);snapshot('page',[])}
 function draw(time,opacity){
  if(!gl||!pointProgram)return;gl.clearColor(0,0,0,0);gl.clear(gl.COLOR_BUFFER_BIT);
  if(artOpacity<=0||opacity<=0)return;
  projectTarget(time);
  const tick=!reduced&&tickAge>0&&tickAge<.65?clamp(tickAge/.65):0;
  if(orbitOpacity>.001){gl.useProgram(pointProgram);gl.bindVertexArray(pointVAO);gl.uniform2f(pu.u_size,width,height);gl.uniform2f(pu.u_center,mix(cx,width*.5,topDown),mix(cy,height*.5,topDown));gl.uniform2f(pu.u_target,px,py);gl.uniform1f(pu.u_radius,radius);gl.uniform1f(pu.u_dpr,dpr);gl.uniform1f(pu.u_time,time);gl.uniform1f(pu.u_zoom,zoom);gl.uniform1f(pu.u_pan,pan);gl.uniform1f(pu.u_opacity,orbitOpacity*opacity);gl.uniform1f(pu.u_arrival,arrival);gl.uniform2f(pu.u_pose,poseTilt,poseRotation);gl.uniform4fv(pu['u_bodies[0]'],bodyScreen);gl.uniform1fv(pu['u_hover[0]'],hoverLevels);gl.uniform2f(pu.u_pulse,clickAge,clickAge<3?Math.exp(-clickAge*2):0);gl.uniform1f(pu.u_gate,gate);gl.uniform1f(pu.u_tick,tick);gl.uniform1f(pu.u_transfer,transferMode===2?sphereOpacity:0);gl.uniform4f(pu.u_mechanism,topDown,alignment,unfold,0);gl.uniform1f(pu.u_spin,spin);gl.uniform1f(pu.u_extension,extension);gl.uniform1f(pu.u_ignition,ignition);gl.uniform4fv(pu['u_cards[0]'],cardRects[textureName]);gl.uniform1f(pu.u_cardCount,cardCounts[textureName]);gl.uniform3fv(pu.u_ink,ink);gl.drawArrays(gl.POINTS,0,pointCount)}
  if(sphereOpacity>.001){
   gl.useProgram(transferProgram);gl.bindVertexArray(triVAO);
   gl.activeTexture(gl.TEXTURE0);gl.bindTexture(gl.TEXTURE_2D,textureSlots[textureName]);gl.uniform1i(tu.u_dashboard,0);
   gl.activeTexture(gl.TEXTURE1);gl.bindTexture(gl.TEXTURE_2D,textureSlots[textureName==='dashboard'?'dashboardB':'dashboard']);gl.uniform1i(tu.u_next,1);
   gl.uniform2f(tu.u_size,width,height);gl.uniform1f(tu.u_dpr,dpr);gl.uniform1f(tu.u_resolve,resolve);gl.uniform1f(tu.u_opacity,sphereOpacity*opacity);
   gl.uniform3fv(tu.u_bg,bg);gl.uniform3fv(tu.u_ink,ink);gl.uniform4fv(tu['u_cards[0]'],cardRects[textureName]);gl.uniform1f(tu.u_cardCount,cardCounts[textureName]);
   gl.uniform1f(tu.u_reveal,reveal);gl.uniform1f(tu.u_sweep,sweep);gl.uniform1f(tu.u_mode,transferMode);
   if(transferMode===2){
    const targetX=cx+px,targetY=cy+py,approachX=targetX+radius*.38,approachY=targetY-radius*.44;
    const x=mix(width*.5,mix(approachX,targetX,folioIngress),folioShrink),y=mix(height*.5,mix(approachY,targetY,folioIngress)-Math.sin(folioIngress*Math.PI)*radius*.10,folioShrink);
    gl.uniform4f(tu.u_folio,x,y,mix(width*.5,pr,folioShrink),mix(height*.5,pr,folioShrink));gl.uniform1f(tu.u_folioRound,folioShrink);gl.uniform1f(tu.u_folioMix,folioIngress);
   }
   gl.drawArrays(gl.TRIANGLES,0,3);
  }
 }
 const localState=value=>value==='home'?'start':value;
 return {
  mount(options){canvas=options.canvas;gpu=EpochThemeGPU.device(canvas,{premultipliedAlpha:true,depth:false,stencil:false});gl=gpu.gl;initGL();theme(light?'light':'dark')},
  resize(size){width=size.width;height=size.height;dpr=size.ratio;radius=Math.min(width*(width<850?.48:.41),height*.67);cx=width*(width<850?.54:.58);cy=height*(width<520?.61:.55);if(gl)gl.viewport(0,0,canvas.width,canvas.height);snapshots()},
  theme,
  moment(name,from,to,durations){
   const source=localState(from.state),target=name==='switch'?'dashboardB':localState(to.state);
   const epoch=current?.name===name&&current.source===source&&current.target===target?current.epoch:null;
   current={name,source,target,duration:durations[name],epoch};sourceRects=from.rects||[];targetRects=to.rects||[];snapshots();
  },
  pointer(value){hand=value},
  reducedMotion(value){reduced=value;if(value)previous=null},
  frame(f){
   if(!gl)return;
   const time=reduced?12:f.time+12,dt=previous===null?0:Math.max(0,Math.min(.05,time-previous));previous=time;tickAge=f.tickAge;
   if(f.active&&current&&!reduced){if(current.epoch===null)current.epoch=time-f.t*current.duration;sample(current,f.t*current.duration)}
   else{if(!f.active)current=null;rest(localState(reduced&&f.active?(f.to==='home'?f.to:f.from):f.to))}
   react(dt);draw(current&&!reduced?current.epoch:time,f.art);
  },
  dispose(){gpu?.dispose();gpu=gl=canvas=null;current=null;previous=null;pointProgram=transferProgram=pointVAO=triVAO=null;for(const name of Object.keys(textureSlots))delete textureSlots[name]}
 };
};
})();
