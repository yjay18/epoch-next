/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Contour: a slow survey map. Dotted contour lines of a drifting height field, every fifth line solid, one orange.
(() => {
'use strict';
window.EpochDesigns['contour'] = window.EpochThemeField({ speed: .8, glsl: `
float order(vec2 uv){return clamp(fbm(uv*3.+2.)*1.5-.25,0.,1.);}
vec3 art(vec2 uv,float e){
 float unit=min(uSize.x,uSize.y);
 vec2 p=(uv-.5)*uSize/unit,pm=uResp.xy*.5*uSize/unit;
 float hill=.07*smoothstep(0.,.05,abs(uResp.x)+abs(uResp.y))*exp(-dot(p-pm,p-pm)*9.);
 float h=fbm(p*1.35+vec2(uTime*.012,-uTime*.008))+hill;
 float v=h*mix(15.,6.,e)+e*2.;
 float dl=abs(fract(v)-.5)/max(fwidth(v),1e-4);
 float idx=floor(v),major=step(mod(idx,5.),.5);
 float line=1.-smoothstep(.5+major*.6,1.5+major*.6,dl);
 float space=mix(.30,1.,smoothstep(.10,.55,uv.x+uv.y*.25));
 vec3 col=bg(),ink=inkc();
 col=mix(col,ink,dotprint(rot(.4)*(uv*uSize/9.),clamp(.5-h,0.,.4)*.55)*.16*space);
 col=mix(col,ink,line*mix(dotprint(uv*uSize/4.5,.36)*.8,1.,major)*.8*space);
 return mix(col,orange,line*step(abs(idx-8.),.5)*(1.-e)*space);
}` });
})();
