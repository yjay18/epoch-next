/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Eclipse: a dark disc with a corona of dots on rings; one orange bead walks the limb and flares on the minute.
(() => {
'use strict';
window.EpochDesigns['eclipse'] = window.EpochThemeField({ speed: .8, glsl: `
const vec2 centre=vec2(.63,.47);
float order(vec2 uv){return clamp(length((uv-centre)*uSize/min(uSize.x,uSize.y))*1.25,0.,1.);}
vec3 art(vec2 uv,float e){
 float unit=min(uSize.x,uSize.y);
 vec2 p=(uv-centre)*uSize/unit,pc=p-uResp.xy*.012;
 float R=.165*(1.+e*.55);
 float r=length(pc),th=atan(pc.y,pc.x),r0=length(p);
 vec3 col=bg(),ink=inkc();
 float u=log(max(r,1e-4)/R)*13.,ring=floor(u);
 float v=th/6.2831853*96.+mod(ring,2.)*.5+ring*.137+uTime*.012*sin(ring*1.7);
 float n=fbm(vec2(cos(th)*1.7+u*.11,sin(th)*1.7-uTime*.05)+ring*.03);
 float I=pow(R/max(r,R),3.1)*(.10+2.2*n*n)*(1.+uResp.w*.25)*(1.+e*.6);
 I*=smoothstep(.012,.05,I);
 float dots=dotprint(vec2(v,u),clamp(sqrt(I)*.60,0.,.48))*step(R*1.02,r);
 col=mix(col,ink,dots*.92);
 float R0=R*.985;
 col=mix(col,mix(vec3(.012),vec3(.12,.125,.13),uLight),1.-smoothstep(R0-1.5/unit,R0+1.5/unit,r0));
 float ab=uTime*.03+.9;
 float bead=pow(max(cos(atan(p.y,p.x)-ab),0.),26.);
 float rim=exp(-pow((r0-R0)/.0055,2.));
 col=mix(col,orange,clamp(rim*(.22+.78*bead),0.,1.)*(1.-e));
 col=mix(col,orange,exp(-length(p-R0*vec2(cos(ab),sin(ab)))*34.)*(.55+.45*uResp.w)*(1.-e));
 return col;
}` });
})();
