/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Lunar: tonight's real moon phase as a halftone print, with maria, craters, earthshine and a slow libration.
(() => {
'use strict';
// Days since the new moon of 6 January 2000, 18:14 UTC, over the synodic month. Frozen frames print a fixed phase.
const phase = f => f.frozen ? .32 : (((Date.now() / 86400000 - 10962.7597) / 29.530588853) % 1 + 1) % 1;
window.EpochDesigns['lunar'] = window.EpochThemeField({ speed: .8, extra: phase, glsl: `
const vec2 centre=vec2(.64,.47);
float order(vec2 uv){return clamp(.5+(uv.x-centre.x)*1.6,0.,1.);}
float crater(vec2 p){
 vec2 i=floor(p),f=fract(p);float o=0.;
 for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++){
  vec2 g=vec2(float(x),float(y)),id=i+g;
  if(hash(id)<.55)continue;
  float d=length(g+vec2(hash(id+3.1),hash(id+7.7))*.6+.2-f)/(.12+.25*hash(id+1.3));
  o+=.35*exp(-pow((d-1.)/.12,2.))-.25*smoothstep(1.,.7,d);
 }
 return o;
}
vec3 art(vec2 uv,float e){
 float unit=min(uSize.x,uSize.y);
 vec2 p=(uv-centre)*uSize/unit;
 float R=.25*(1.+e*.25);
 vec3 col=bg(),ink=inkc();
 vec2 q=p/R;float rr=dot(q,q);
 if(rr<1.){
  vec3 n=vec3(q.x,-q.y,sqrt(1.-rr));
  float a=uParam.y*6.2831853;
  float lam=max(dot(n,normalize(vec3(sin(a),.12,-cos(a)))),0.);
  vec3 t=n;t.xz=rot(uResp.x*.10+sin(uTime*.02)*.03)*t.xz;t.yz=rot(uResp.y*.07)*t.yz;
  vec2 s=vec2(atan(t.x,t.z),asin(clamp(t.y,-1.,1.)));
  float alb=clamp(.78-.38*smoothstep(.42,.62,fbm(s*1.7+3.))+.22*(crater(s*5.)+.5*crater(s*11.+4.)),0.,1.);
  float b=clamp(pow(lam,.75)*alb+.085*alb,0.,1.);
  float tone=mix(b,1.-b,uLight);
  col=mix(col,ink,dotprint(rot(.26)*(uv*uSize)/mix(6.5,11.,e),sqrt(tone)*.60*(1.-.5*e))*.92);
  col=mix(col,ink,(1.-smoothstep(0.,.012,1.-sqrt(rr)))*.45*uLight);
 }else{
  vec2 sg=uv*uSize/26.,si=floor(sg);float sh=hash(si);
  vec2 sp=fract(sg)-.5-(vec2(hash(si+1.7),hash(si+9.2))-.5)*.7;
  float star=step(.86,sh)*(1.-smoothstep(.03,.07,length(sp)))*(.6+.4*sin(uTime*(.3+sh*1.3)+sh*40.));
  col=mix(col,ink,star*.7*(1.-uLight*.5)*(1.-e));
 }
 return mix(col,orange,(1.-smoothstep(.0045,.0065,length(p-vec2(.34,-.25))))*(1.-e));
}` });
})();
