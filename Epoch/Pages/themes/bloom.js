/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Bloom: a sunflower head of dots on the golden angle. The angle drifts by a hair, so the spirals keep re-forming.
(() => {
'use strict';
window.EpochDesigns['bloom'] = window.EpochThemeField({ speed: .8, glsl: `
const vec2 centre=vec2(.63,.48);
float order(vec2 uv){return clamp(length((uv-centre)*uSize/min(uSize.x,uSize.y))*1.3,0.,1.);}
vec3 art(vec2 uv,float e){
 float unit=min(uSize.x,uSize.y);
 vec2 p=rot(uTime*.012)*((uv-centre-uResp.xy*.006)*uSize/unit);
 float sc=.0125*(1.+e*1.4);
 float g=2.39996323+sin(uTime*.021)*.0009+uResp.x*.0005;
 float n0=dot(p,p)/(sc*sc);
 const float count=900.;
 float W=min(30.,.95*sqrt(n0)+2.);
 float lo=max(1.,floor(n0-W)),hi=min(count,ceil(n0+W));
 float best=0.,hot=0.,aa=1.2/unit;
 for(float n=lo;n<=hi;n+=1.){
  float s=sqrt(n),a=n*g;
  float d=length(p-sc*s*vec2(cos(a),sin(a)));
  float wave=.5+.5*sin(s*.9-uTime*.6);
  float ripple=exp(-pow((s-uParam.x*14.)/2.5,2.))*step(uParam.x,3.);
  float rad=sc*(.22+.20*wave+.20*ripple)*(1.-.6*e)*smoothstep(count,count*.72,n);
  float m=1.-smoothstep(rad-aa,rad+aa,d);
  best=max(best,m);
  if(mod(n,34.)<.5)hot=max(hot,m);
 }
 vec3 col=mix(bg(),inkc(),best*.9);
 return mix(col,orange,hot*(1.-e));
}` });
})();
