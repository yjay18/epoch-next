/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Tide: a dot-matrix sea in perspective. Swells travel through dot size; a low orange sun sets on the horizon.
(() => {
'use strict';
window.EpochDesigns['tide'] = window.EpochThemeField({ speed: .8, glsl: `
float order(vec2 uv){return 1.-uv.y;}
vec3 art(vec2 uv,float e){
 float unit=min(uSize.x,uSize.y),asp=uSize.x/uSize.y;
 float h=.43+uResp.y*.010-e*.12;
 vec3 col=bg(),ink=inkc();
 vec2 sun=vec2(.70+uResp.x*.008,h);
 float sd=length((uv-sun)*uSize/unit);
 if(uv.y<h){
  float glow=exp(-sd*6.5)*.5;glow*=smoothstep(.03,.14,glow)*(1.-e);
  col=mix(col,ink,dotprint(rot(.26)*(uv*uSize/7.),sqrt(glow)*.5)*.55);
  col=mix(col,orange,(1.-smoothstep(.050,.053,sd))*(1.-e));
 }else{
  float d=uv.y-h,z=1./d;
  vec2 q=vec2((uv.x-.5)*asp*z*18.+uResp.x*1.5,z*11.+uTime*.55);
  float sw=sin(q.x*.50+q.y*.85+uTime*.50)*.50+sin(q.x*-.29+q.y*1.60+uTime*.33)*.30+sin(q.y*.36-uTime*.21+q.x*.11)*.35;
  sw*=1.+e*1.6;
  vec2 cell=q;cell.x+=step(1.,mod(floor(q.y),2.))*.5;
  float fw=max(fwidth(q.x),fwidth(q.y));
  float fade=(1.-smoothstep(.20,.52,fw))*smoothstep(0.,.02,d);
  float fog=exp(-z*.10);
  float dots=dotprint(cell,clamp(.25+.16*sw,.05,.47))*fade;
  col=mix(col,ink,dots*(.30+.70*fog)*(.62+.28*sw)*.9);
  col=mix(col,ink,(1.-fade)*smoothstep(0.,.02,d)*.014*smoothstep(0.,.10,d)*(1.+2.*exp(-pow((uv.x-sun.x)*asp*2.2,2.))));
  float glint=exp(-pow((uv.x-sun.x)*asp*(2.6+z*1.2),2.))*(.30+.70*smoothstep(-.2,.6,sw))*(1.-e);
  col=mix(col,orange,dots*glint*.9);
 }
 col=mix(col,ink,(1.-smoothstep(0.,1.5/uSize.y,abs(uv.y-h)))*.30*(1.-e));
 return col;
}` });
})();
