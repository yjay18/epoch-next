/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Pulsar: stacked ridgelines drawn in dots, nearer lines hiding farther ones; one line runs orange.
(() => {
'use strict';
window.EpochDesigns['pulsar'] = window.EpochThemeField({ speed: .8, glsl: `
const vec2 origin=vec2(.38,.17),span=vec2(.52,.66);
const float lines=40.;
float order(vec2 uv){return clamp((uv.y-origin.y)/span.y,0.,1.);}
float ridge(float x,float i){
 float env=exp(-pow((x-.5-uResp.x*.05)/.21,2.));
 float n=vnoise(vec2(x*9.+i*7.31,i*.37+uTime*.11))*.65+vnoise(vec2(x*23.-i*3.1,i*1.7-uTime*.17))*.35;
 return env*pow(n,1.7)+.010*vnoise(vec2(x*40.,i*5.+uTime*.3));
}
vec3 art(vec2 uv,float e){
 vec3 col=bg(),ink=inkc();
 float x=(uv.x-origin.x)/span.x;
 if(x<0.||x>1.)return col;
 float gap=span.y/lines,amp=gap*(9.+e*10.)*(1.+uResp.w*.18);
 float i0=floor((uv.y-origin.y)/gap);
 float pitch=5./(uSize.x*span.x),xc=(floor(x/pitch)+.5)*pitch;
 float edge=smoothstep(0.,.04,x)*smoothstep(1.,.96,x);
 float lift=2./uSize.y;
 for(int k=10;k>=0;k--){
  float i=i0+float(k);
  if(i<0.||i>=lines)continue;
  float base=origin.y+i*gap;
  if(uv.y<base-amp*ridge(x,i)-lift)continue;
  vec2 dp=(uv-vec2(origin.x+xc*span.x,base-amp*ridge(xc,i)))*uSize;
  float a=1.-smoothstep(1.3,2.5,length(dp));
  vec3 c=mix(ink,orange,step(abs(i-26.),.5)*(1.-e));
  return mix(col,c,a*edge*mix(.55,1.,i/lines)*(1.-e*.35));
 }
 return col;
}` });
})();
