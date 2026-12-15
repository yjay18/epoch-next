/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/*
 * Paradox V — Fractal Cathedral. All the stone and glass is implicit geometry.
 * The water is the threshold of a second, inverted copy of the building.
 */
(() => {
  'use strict';

  // Boundaries are expressed in the 360-beat score. Faster reviews keep every cue.
  const chapters = ['dawn', 'nave', 'vault', 'rose', 'crossing', 'mirror', 'capital', 'night'];
  const boundaries = [0, 39, 101, 141, 171, 210, 253, 303, 360];
  function cue(beat, duration) {
    const position = Math.max(0, Math.min(360, 360 * beat / duration));
    let index = 0;
    while (index < chapters.length - 1 && position >= boundaries[index + 1]) index++;
    return { index, name: chapters[index], progress: (position - boundaries[index]) / (boundaries[index + 1] - boundaries[index]) };
  }

  if (typeof module !== 'undefined' && module.exports) module.exports = { chapters, cue };
  if (typeof EpochViz === 'undefined') return;


  const { clamp, lerp } = EpochViz.util;
  const smooth = (p) => { const x = clamp(p); return x * x * (3 - 2 * x); };
  const shared = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform vec2 uRes;
uniform vec3 uEye, uForward, uRight, uUp, uSun, uAir;
uniform vec4 uMusic;
uniform float uLens, uShift, uTime, uNight, uDive, uRose, uPower, uFocus, uGrowth, uRoseLift, uRoseRadius, uRoseGear, uPortalMove, uPhrase, uKickAge, uWheelPhase;
uniform int uWorld;
const float PI = 3.14159265, TAU = 6.28318531, FAR = 96.;
const float BAY = 6., PIER = 4.65, SPRING = 12.2;
const float CROSS_HEIGHT = 10.40, CROSS_BRANCH = 8.20;
float sq(float a) { return a*a; }
float repeat(float x, float period) { return x-period*floor(x/period+.5); }
float hash(vec2 p) {
  vec3 q=fract(vec3(p.xyx)*.1031);
  q+=dot(q,q.yzx+33.33);
  return fract((q.x+q.y)*q.z);
}
float noise(vec2 p) {
  vec2 i=floor(p), f=fract(p);
  f=f*f*(3.-2.*f);
  return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);
}
float arch(vec2 p, float w, float h) {
  // A pair of intersecting circular arcs, tangent to the jambs at the spring line.
  vec2 q=vec2(abs(p.x)+w*.46,max(p.y,0.)*(w*1.385/h));
  return (length(q)-w*1.46)*min(1.,h/(w*1.385));
}
float box(vec3 p, vec3 b) {
  vec3 q=abs(p)-b;
  return max(q.x,max(q.y,q.z));
}
vec2 nearest(vec2 a,vec2 b) { return a.x<b.x?a:b; }
vec3 lensOffset(vec2 uv) {
  vec2 q=(uv-.5)*vec2(uRes.x/uRes.y,1.);
  return q.x*uRight+q.y*uUp;
}
vec3 ray(vec2 uv) {
  return normalize(uForward+uLens*(lensOffset(uv)+uShift*uUp));
}
float surfaceT(vec3 origin,vec3 rd) {
  float t=-origin.y/(rd.y+1e-8);
  return t>0.?t:1e4;
}
vec2 ripple(vec2 p,float eyeZ) {
  vec2 q=p-vec2(0.,eyeZ+7.);
  float radius=length(q);
  float r=radius-12.*uKickAge;
  float waves=sin(r*9.)*exp(-abs(r)*1.6-radius*.087)*uMusic.x*.006;
  float swell=sin(radius*10.4-uTime*4.6)*exp(-radius*.26)*uDive*.0033;
  return vec2(sin(p.y*4.5+p.x*.9+uTime*1.1),cos(p.y*5.2+uTime*.93))*.00047
    +(waves+swell)*q/max(.25,radius);
}
vec3 path(vec3 origin,vec3 rd,float t,float water,vec2 bend) {
  vec3 p=origin+rd*t;
  p.xz+=bend*max(0.,t-water);
  p.y=abs(p.y);
  return p;
}

bool portalCamera(vec2 uv, inout vec3 origin, inout vec3 direction) {
  if(uWorld!=2 || direction.z<=.015) return false;
  float contact=(28.92-origin.z)/direction.z;
  vec3 at=origin+direction*contact;
  float opening=max(arch(vec2(at.x,at.y-4.92),.472,.847),4.12-at.y);
  if(contact<=0. || opening>=-.012) return false;
  // As the niche fills the screen the entrance rays become the night
  // chapter's opening camera. They continue through the same scaled world.
  vec3 closeRay=normalize(vec3(at.x*.88,.12+(at.y-4.63)*.90,1.));
  vec2 q=(uv-.5)*vec2(uRes.x/uRes.y,1.);
  float pitch=.065;
  vec3 forward=normalize(vec3(0.,pitch,1.));
  vec3 up=vec3(0.,forward.z,-forward.y);
  vec3 fullRay=normalize(forward+1.32*(q.x*vec3(1.,0.,0.)+(q.y+.10)*up));
  direction=normalize(mix(closeRay,fullRay,smoothstep(.22,.88,uPortalMove)));
  origin=mix(vec3(at.x*1.697,.94,26.8),vec3(0.,1.33,55.),uPortalMove);
  return true;
}
`;

  const sceneFS = shared + `
uniform vec3 uTint, uGlassTint;
uniform int uSteps;
uniform float uDoor;

vec2 sector(vec2 p, float n) {
  float a=atan(p.y,p.x);
  float b=repeat(a,TAU/n);
  return length(p)*vec2(cos(b),sin(b));
}
float border(float d,float depth,float width) {
  return max(abs(d)-width,depth);
}
float roundRib(float a,float b,float radius) {
  return length(vec2(a,b))-radius;
}
float mould(float d,float z) {
  // A roll and two slim fillets around each stone ring.
  return min(length(vec2(d,z))-.12,
    min(length(vec2(d-.16,z-.018))-.068,length(vec2(d+.16,z-.018))-.054));
}
float foil(vec2 p,float r) {
  vec2 q=sector(p,5.);
  return min(abs(length(q-vec2(r*.60,0.))-r*.45),abs(length(p)-r*1.11));
}
float column(vec3 p,float spring) {
  vec2 q=p.xz;
  float r=length(q);
  float body=max(r-.332,p.y-spring);
  if(r<.91) {
    vec2 ab=abs(q);
    vec2 major=ab.x>ab.y?ab:ab.yx;
    float member=length(major-vec2(.50,0.))-.174;
    float diagonal=length(ab-vec2(.329,.329))-.173;
    float fillet=length(major-vec2(.47,.217))-.074;
    body=max(min(body,min(min(member,diagonal),fillet)),p.y-spring);
    float baseR=.65-.100*smoothstep(.10,.56,p.y)+.018*cos(p.y*30.);
    float oct=max(major.x,.7071*(ab.x+ab.y));
    if(p.y<.65) body=min(body,max(oct-baseR,p.y-.57));
    float cap=p.y-spring;
    float rim=.61+max(0.,cap)*.18+.014*cos(cap*33.);
    body=min(body,max(abs(cap-.06)-.23,oct-rim));
  }
  return body;
}

vec2 rosePattern(vec2 q,float radius) {
  vec2 p=q/radius;
  float r=length(p);
  vec2 fan=sector(p,8.);
  float a=length(fan-vec2(.686,0.));
  vec2 gap=sector(vec2(.92388*p.x+.38268*p.y,-.38268*p.x+.92388*p.y),8.)-vec2(.831,0.);
  vec2 mid=sector(vec2(.92388*p.x+.38268*p.y,-.38268*p.x+.92388*p.y),8.)-vec2(.466,0.);
  float g=length(gap), m=length(mid);
  vec2 flower=p/.340;
  float ring=abs(r-.953)-.030;
  if (r<.350) ring=min(ring,abs(r-.340)-.019);
  else if (a<.264) {
    flower=(fan-vec2(.686,0.))/.245;
    ring=min(ring,abs(a-.245)-.018);
  } else if (g<.116) {
    flower=gap/.105;
    ring=min(ring,abs(g-.105)-.009);
  } else if (m<.104) {
    flower=mid/.086;
    ring=min(ring,abs(m-.086)-.008);
  } else {
    return vec2(min(ring,min(min(abs(a-.245)-.018,abs(g-.105)-.009),abs(m-.086)-.008))*radius,.18);
  }
  float f=length(flower);
  vec2 blade=sector(flower,f>.43?16.:8.);
  float petal=abs(length(vec2((blade.x-.53)*.64,blade.y*2.75))-.247);
  float bud=abs(length(sector(blade-vec2(.802,0.),5.)-vec2(.084,0.))-.061);
  float spoke=max(max(.155-f,f-.92),abs(blade.y)-.018);
  float line=min(min(petal*.67-.008,bud-.018),min(spoke,abs(f-.153)-.024));
  float scale=r<.350?.340:a<.264?.245:g<.116?.105:.086;
  return vec2(min(ring,line*scale)*radius, f);
}

vec2 arcade(vec3 p) {
  float x=abs(p.x), z=repeat(p.z,BAY), h=p.y;
  float along=abs(z), openingZ=repeat(z-3.,BAY);
  float colX=x-PIER;
  float pierBound=max(abs(colX),along)-.86;
  vec2 res=vec2(60.,1.);

  // The middle wall is cut by a full arcade, triforium and clerestory.
  float face=abs(colX)-.20;
  float low=arch(vec2(openingZ,h-4.45),2.64,3.66);
  float high=arch(vec2(openingZ,h-11.66),1.15,1.36);
  float trif=arch(vec2(repeat(z,1.20),h-8.94),.39,.46);
  float wall=max(max(face,h-13.42),max(-low,max(-max(high,10.64-h),-max(trif,8.49-h))));
  res=vec2(wall,1.);
  float frame=max(abs(colX)-.40,abs(low)-.22);
  res=nearest(res,vec2(frame,2.));
  if(abs(low)<.72 && abs(colX)<1.07) {
    res=nearest(res,vec2(mould(low-.064,abs(colX)-.49),2.));
    res=nearest(res,vec2(mould(low-.21,abs(colX)-.33),2.));
  }
  if(h>4.1 && h<8.4 && low<.15 && abs(colX)<.94) {
    float dz=abs(p.z-uEye.z);
    float lod=1.-smoothstep(17.,52.,dz);
    vec2 q=vec2(openingZ,h);
    vec2 fork=vec2(abs(q.x)-1.27,q.y-5.72);
    float child=arch(fork,1.25,1.59);
    float rib=max(roundRib(child,colX*.69,.075),5.68-q.y);
    float node=length(vec3(abs(q.x)*.80,q.y-5.72,colX*.66))-.138;
    float pendant=max(length(vec3(q.x*.90,(q.y-5.64)*.57,colX*.69))-.102,q.y-5.73);
    vec2 flower=q-vec2(0.,7.50);
    float rosette=roundRib(foil(flower,.407),colX*.83,.066);
    vec2 forklet=vec2(abs(fork.x)-.55,fork.y-.29);
    if(lod>.015) {
      float tip=arch(forklet,.56,.67+.22*uGrowth);
      float bud=foil(fork-vec2(0.,1.02),.192);
      float inside=max(roundRib(tip,colX*.78,.020+.035*uGrowth*lod),5.96-q.y);
      float crux=roundRib(bud,colX*.78,.039*lod);
      float living=max(min(inside,crux),child+.012);
      rib=min(rib,living+.025*(1.-uGrowth));
    }
    res=nearest(res,vec2(max(min(min(rosette,rib),min(node,pendant)),low+.015),3.));
  }
  // Slim lancets and a quatrefoil set into the clerestory.
  if (h>8.85 && res.x>-.06) {
    float upper=max(high,10.64-h);
    float pane=max(upper,abs(colX)-.047);
    float pair=arch(vec2(abs(openingZ)-.54,h-11.49),.505,.87);
    float mullion=max(abs(openingZ)-.046,h-12.40);
    float lancets=abs(pair)-.043;
    float crown=foil(vec2(openingZ,h-12.51),.272)-.026;
    float sash=max(max(upper,min(min(mullion,crown),lancets)),abs(colX)-.18);
    res=nearest(res,vec2(pane,4.));
    res=nearest(res,vec2(sash,3.));
    float bands=min(abs(h-8.31)-.065,min(abs(h-9.52)-.072,abs(h-10.38)-.041));
    res=nearest(res,vec2(max(abs(colX)-.43,bands),2.));
    res=nearest(res,vec2(border(upper,abs(colX)-.37,.112),2.));
  }

  if(pierBound<res.x && h<13.2) res=nearest(res,vec2(column(vec3(colX,h,z),4.45),2.));
  // Engaged shafts continue up to the spring of the high vault.
  float shaft=min(length(vec2(colX+.29,z))-.18,
    length(vec2(colX+.24,abs(z)-.23))-.10);
  shaft=max(max(shaft,h-12.75),3.88-h);
  res=nearest(res,vec2(shaft,2.));

  if (res.x>max(11.04-h,x-PIER-.8)) {
    float vault=arch(vec2(x,h-SPRING),PIER,5.75);
    float yOnly=SPRING-h;
    float skin=max(max(abs(vault-.16)-.14,yOnly-.03),x-PIER-.20);
    res=nearest(res,vec2(skin,1.));
    float transverse=max(roundRib(vault+.035,along*.73,.135),yOnly);
    float ridge=max(x-.065,abs(h-17.90)-.085);
    // Ogives run from corner piers to the crown of the bay. The smaller
    // tiercerons split the span in projection and share its keystone.
    float zz=3.-along;
    float span=x/PIER;
    float diag=abs(zz-span*3.);
    float branch=abs(zz-3.*span*(.57+.43*span));
    float shortBranch=abs(zz-3.*span*(1.60-.60*span));
    float ribs=min(transverse,min(ridge,max(roundRib(vault+.11,diag*.76,.097),yOnly)));
    ribs=min(ribs,max(roundRib(vault+.056,min(branch,shortBranch)*.66,.054),yOnly));
    if(uGrowth>.05) {
      float fan=abs(zz-3.*span*(1.32-.32*span));
      float partner=abs(zz-3.*span*(.34+.66*span));
      float fade=1.-smoothstep(20.,52.,abs(p.z-uEye.z));
      float grow=.035*uGrowth*fade*abs(sin(span*PI));
      float lierne=max(roundRib(vault+.055,min(fan,partner),grow),yOnly+.32);
      ribs=min(ribs,lierne);
    }
    float boss=length(vec3(x*.9,h-17.65,zz))-.23;
    ribs=min(ribs,boss);
    if(uWorld==3 && max(x,abs(p.z-36.))<4.2) {
      vec2 q=vec2(p.x,(p.z-36.)*1.11);
      vec2 leaf=sector(q,8.);
      float r=length(q);
      float open=smoothstep(.22,1.,uGrowth);
      float shell=r-(3.14+1.04*open+.16*cos(uPhrase*6.28));
      float lierne=abs(length(vec2((leaf.x-1.66)*.81,leaf.y*1.61))-1.30)*.60;
      float tip=abs(leaf.y-.083*sq(leaf.x))*.89;
      float rib=min(abs(leaf.y),min(lierne,tip));
      vec2 petal=vec2(repeat(leaf.x-.12,.49),leaf.y-.16-.044*sq(leaf.x));
      float lace=abs(length(petal*vec2(.94,1.42))-.24);
      float finer=abs(length((petal-vec2(.14,.11))*vec2(1.02,1.57))-.148);
      float scallop=abs(length(vec2((leaf.x-2.42)*.74,(leaf.y-.46)*2.12))-.91);
      float fanTip=abs(length(leaf-vec2(3.50,1.37))-1.51);
      float spur=abs(length(leaf-vec2(2.94,1.36))-1.30);
      float branchLace=min(scallop,min(fanTip,spur+.026*(1.-open)));
      float wire=min(rib,min(foil(q,.61+.23*open)-.014,min(branchLace,lace+.026*(1.-open))));
      wire=min(wire,finer+.041*(1.-smoothstep(.51,1.,uGrowth)));
      float canopy=roundRib(vault+.19,wire,.043);
      ribs=min(ribs,max(canopy,shell));
    }
    res=nearest(res,vec2(ribs,3.));
  }

  if(res.x>5.12-x) {
    vec2 q=vec2(openingZ,h-5.43);
    float cut=max(arch(q,.72,1.18),3.54-h);
    float exterior=max(max(abs(x-8.22)-.24,h-8.65),-cut);
    res=nearest(res,vec2(exterior,1.));
    res=nearest(res,vec2(max(cut,abs(x-8.22)-.04),4.));
    float frameOuter=border(cut,abs(x-7.99)-.16,.104);
    float mullion=max(max(cut,abs(openingZ)-.04),abs(x-8.1)-.14);
    res=nearest(res,vec2(min(frameOuter,mullion),2.));
    vec2 side=vec2(x-6.38,h-5.80);
    float sideRoof=arch(side,1.88,2.44);
    float cover=max(max(abs(sideRoof-.16)-.15,5.75-h),abs(side.x)-2.00);
    res=nearest(res,vec2(cover,1.));
    float web=min(along,abs(3.-along-abs(side.x)*1.56));
    res=nearest(res,vec2(max(max(abs(sideRoof)-.072,web-.086),5.72-h),2.));
  }
  return res;
}

vec2 narthex(vec3 p) {
  float z=abs(p.z);
  float d=arch(vec2(p.x,p.y-4.75),2.88,5.02);
  float bound=max(z-.35,max(abs(p.x)-4.24,p.y-13.));
  float face=max(bound,-d);
  float ring=mould(d-.03,z-.37);
  float inner=mould(d+.25,z-.24);
  vec2 res=vec2(face,1.);
  res=nearest(res,vec2(min(ring,inner),2.));
  if(p.y>5.1 && p.y<10. && abs(p.x)<3.05 && z<1.6) {
    // The foils stay attached to the intrados; they don't extend to the floor.
    vec2 q=vec2(abs(p.x)+1.32,(p.y-4.75)*.794);
    float a=atan(q.y,q.x);
    float b=repeat(a,.211);
    vec2 m=length(q)*vec2(cos(b),sin(b))-vec2(4.01,0.);
    float cusp=abs(length(m)-.45);
    float dfoil=max(roundRib(cusp,z*.46,.060),d-.13);
    float pierce=abs(length(sector(m,3.)-vec2(.21,0.))-.091);
    dfoil=min(dfoil,max(roundRib(pierce,z*.55,.026),d+.15));
    res=nearest(res,vec2(dfoil,3.));
  }
  return res;
}

vec2 roseWall(vec3 p) {
  vec2 q=p.xy-vec2(0.,uRoseLift);
  float z=abs(p.z-uRose);
  float r=length(q);
  float high=step(uRose,20.);
  float blank=max(z-.43,max(abs(p.x)-PIER-.15,p.y-16.7));
  float lancet=arch(vec2(p.x,p.y-7.5),4.21,6.47);
  float lower=arch(vec2(p.x,p.y-2.85),2.97,1.60);
  blank=max(blank,uRoseRadius-.02-r);
  if(high>.5) blank=max(blank,-lower);
  vec2 res=vec2(blank,1.);
  float casing=min(mould(lancet,z-.48),min(mould(r-uRoseRadius+.04,z-.51),mould(r-uRoseRadius-.15,z-.47)));
  if(high>.5) casing=min(casing,mould(lower-.025,z-.49));
  res=nearest(res,vec2(casing,2.));
  // A continuously bounded pane eliminates intermittent hits at the narrow
  // radial grooves. Its carved leads are shaded in glass() at the same plane.
  res=nearest(res,vec2(max(r-uRoseRadius,z-.14),5.));
  return res;
}

vec2 crossing(vec3 p) {
  // The open cloister turns 90 degrees on its transept. Side branches repeat
  // the same plan at .38 scale and attach to their parent at the next bay.
  vec2 xz=abs(p.xz);
  vec2 q=vec2(min(xz.x,xz.y),max(xz.x,xz.y));
  float h=p.y*(7.15/CROSS_HEIGHT);
  float depth=1.;
  float d=80., fine=80.;
  for(int i=0;i<4;i++) {
    float side=abs(q.x-3.25*depth);
    float z=repeat(q.y-3.25*depth,4.5*depth);
    float a=arch(vec2(z,h-4.1*depth),1.94*depth,2.58*depth);
    float coping=abs(h-7.15*depth);
    float wall=max(max(side-.20*depth,h-7.2*depth),max(-a,3.02*depth-q.y));
    float extent=i==0?0.:q.y-13.25*depth;
    d=min(d,max(wall,extent));
    fine=min(fine,max(max(border(a,side-.29*depth,.078*depth),3.10*depth-q.y),extent));
    fine=min(fine,max(max(max(side-.30*depth,coping-.115*depth),3.15*depth-q.y),extent));
    vec2 node=vec2(side,abs(z)-2.25*depth);
    float pier=length(node)-.36*depth;
    d=min(d,max(max(max(pier,h-7.32*depth),3.0*depth-q.y),extent));
    float finial=max(max(abs(node.x),abs(node.y))-.46*depth,abs(h-7.31*depth)-.18*depth);
    fine=min(fine,max(max(finial,2.92*depth-q.y),extent));
    float rib=arch(vec2(q.x,h-4.18*depth),3.15*depth,3.31*depth);
    float guide=min(abs(abs(z)-1.96*depth),abs(abs(z)-q.x*.47));
    float spacing=repeat(q.y-3.1*depth,9.*depth);
    float growth=smoothstep(.30,.96,uGrowth);
    float extra=abs(abs(z)-q.x*(.72+.11*growth));
    float lierne=roundRib(rib+.051*depth,extra*.72,.066*depth*growth);
    float vaulting=max(min(roundRib(rib,guide*.64,.098*depth),lierne+.058*depth*(1.-growth)),
      abs(spacing)-2.62*depth);
    fine=min(fine,max(max(vaulting,3.03*depth-q.y),extent));
    vec2 center=q/depth;
    vec2 tracery=sector(center,8.);
    float fillet=min(abs(tracery.y),abs(length(vec2((tracery.x-1.66)*.71,tracery.y*1.6))-1.02));
    float lantern=max(fillet*depth-.054*depth,
      max(abs(h-7.18*depth)-.073*depth,max(center.x,center.y)*depth-3.15*depth));
    fine=min(fine,lantern);
    q=abs(q-vec2(CROSS_BRANCH)*depth);
    q=vec2(min(q.x,q.y),max(q.x,q.y));
    depth*=.38;
    if(min(d,fine)<h-8.0*depth) break;
  }
  vec2 architecture=nearest(vec2(d,1.),vec2(fine,3.));
  return nearest(architecture,vec2(h+.17,8.));
}

vec2 capital(vec3 p) {
  vec3 q=p-vec3(0.,5.04,30.);
  float taper=mix(.92,1.36,smoothstep(-1.03,1.00,q.y));
  vec2 corner=abs(q.xz);
  float face=max(corner.x,corner.y)*.86+min(corner.x,corner.y)*.36;
  float niche=arch(vec2(q.x,q.y+.12),.51,.91);
  float aperture=max(niche,-q.y-.94);
  float head=max(max(face-taper,abs(q.y)-1.04),-aperture);
  float plinth=max(face-1.41+.024*cos(q.y*43.),abs(q.y-1.08)-.23);
  float ledge=max(face-1.05+.028*cos(q.y*39.),abs(q.y+1.02)-.14);
  float stem=min(length(vec2(abs(q.x)-.44,abs(q.z)-.39))-.35,length(q.xz)-.70);
  stem=max(stem,q.y+.90);
  float neck=max(abs(q.y+1.31)-.22,stem-.085);
  vec2 res=vec2(min(min(head,plinth),min(ledge,min(stem,neck))),1.);
  if(q.y>-.99 && q.y<1.03) {
    float front=abs(q.z+(taper-abs(q.x)*.36)/.86);
    float rim=max(roundRib(niche-.030,front-.062,.048),-q.y-.96);
    float bead=max(roundRib(niche-.111,front-.029,.022),-q.y-.95);
    float outer=max(roundRib(niche-.184,front-.020,.053),-q.y-.95);
    vec2 leaf=vec2(abs(q.x),q.y);
    float stem=.635+.34*sq(leaf.y+.53);
    float branch=leaf.x-stem;
    float vine=roundRib(branch,front*.62,.038);
    vec2 blade=vec2(branch-.072,repeat(leaf.y+.079-branch*.57,.266));
    float petal=length(vec2(blade.x*.94,blade.y*1.72))-.106;
    float relief=.045+.084*exp(-sq(blade.y*16.))*smoothstep(-.105,.065,blade.x);
    float leafEdge=max(petal,front-relief);
    float rib=max(abs(blade.y)+.20*blade.x-.016,max(petal-.008,front-.135));
    vec2 twig=vec2(branch+.081,repeat(leaf.y-.025+branch*.85,.264));
    float blade2=length(twig*vec2(1.0,1.83))-.075;
    float petal2=max(blade2,front-(.045+.063*exp(-sq(twig.y*18.))));
    float spiralR=length(leaf-vec2(.967,.69));
    float spiralA=atan(leaf.y-.69,leaf.x-.967);
    float curl=roundRib(abs(spiralR-.105-.032*spiralA),front*.77,.039);
    float crock=length(vec3(abs(q.x)-.17,abs(q.y-.795)*.93,front*.84))-.094;
    float trefoil=roundRib(foil(q.xy-vec2(0.,.85),.116),front*.75,.034);
    float flour=min(min(vine,min(leafEdge,rib)),min(petal2,curl));
    res=nearest(res,vec2(min(min(rim,bead),min(min(outer,flour),min(trefoil,crock))),3.));
  }
  return res;
}

vec2 map(vec3 p) {
  if(uWorld==1) return crossing(p);
  vec2 a=arcade(p);
  if(uDoor>.5 && abs(p.z)-.88<a.x) a=nearest(a,narthex(p));
  if(uRose<500. && abs(p.z-uRose)-.9<a.x) a=nearest(a,roseWall(p));
  if(uWorld==2 && max(abs(p.x),abs(p.z-30.))-1.82<a.x) a=nearest(a,capital(p));
  return a;
}
vec2 field(vec3 p,bool miniature) {
  if(!miniature || uPortalMove>.95) return map(p);
  vec2 hit=arcade(p);
  if(abs(p.z-38.)-.88<hit.x) hit=nearest(hit,narthex(p-vec3(0.,0.,38.)));
  if(abs(p.z-47.2)-.59<hit.x) {
    vec2 inset=narthex((p-vec3(0.,0.,47.2))/.67);
    hit=nearest(hit,vec2(inset.x*.67,inset.y));
  }
  return hit;
}
vec3 normal(vec3 p,float e,bool miniature) {
  vec2 k=vec2(e,-e);
  return normalize(k.xyy*field(p+k.xyy,miniature).x+k.yyx*field(p+k.yyx,miniature).x+
    k.yxy*field(p+k.yxy,miniature).x+k.xxx*field(p+k.xxx,miniature).x);
}
float mortar(vec2 p,float scale,float width) {
  vec2 q=p*scale;
  q.x+=mod(floor(q.y),2.)*.5;
  vec2 e=abs(fract(q+.0)-.5);
  return smoothstep(.5-width,.5,max(e.x,e.y));
}
vec3 glass(vec3 p,float material, float t) {
  vec2 q=material>4.5?p.xy:vec2(repeat(p.z-3.,BAY),p.y);
  vec2 tile=vec2(q.x+.52*q.y,q.y-.52*q.x)*(material>4.5?4.8:1.75);
  vec2 cell=floor(tile);
  float h=hash(cell);
  float footprint=clamp(t*.007,.013,.43);
  float lead=smoothstep(.40-footprint,.43+footprint,max(abs(fract(tile.x)-.5),abs(fract(tile.y)-.5)));
  lead*=1.-smoothstep(26.,64.,t);
  vec3 amber=vec3(1.,.51,.13), cobalt=vec3(.11,.35,.85);
  vec3 ruby=vec3(.83,.12,.15), jade=vec3(.14,.66,.42);
  vec3 jewel=h<.17?ruby:h<.36?cobalt:h<.50?jade:amber;
  jewel=mix(jewel,(amber+cobalt)*.46,smoothstep(29.,74.,t));
  float body=.64+.24*noise(q*1.45)+.10*sin(q.x*4.+q.y*.7);
  if(material>4.5) {
    vec2 rose=p.xy-vec2(0.,uRoseLift);
    float turn=uRoseGear<0.?0.:repeat(uWheelPhase+.18+PI/8.,PI/4.)*(1.-smoothstep(.48,.97,uRoseGear));
    float cs=cos(turn), sn=sin(turn);
    vec2 roseData=rosePattern(mat2(cs,-sn,sn,cs)*rose,uRoseRadius);
    float field=smoothstep(-.022,.031+.023*footprint,roseData.x);
    float bevel=(1.-field)*exp(-abs(roseData.x+.019)*39.);
    float petal=roseData.y;
    float radial=length(rose)/uRoseRadius;
    jewel=mix(jewel,amber,.17+.39*(1.-smoothstep(.03,.83,petal)));
    if(radial>.91) jewel=mix(jewel,cobalt,.43);
    body*=(.73+.69*pow(max(0.,sin(petal*3.72)),.7))*(1.15+.77*uPower+uMusic.x*.32+uGrowth*.41);
    body*=.89+.10*cos(rose.x*.91+rose.y*.15)+.10*noise(rose*2.);
    vec3 ribs=vec3(.043,.017,.007)+vec3(.24,.100,.029)*bevel*(.63+.37*noise(rose*7.));
    vec3 mosaic=mix(ribs,jewel*body*(1.-lead*.84),field) * mix(vec3(1),uGlassTint,.24);
    if(uRoseGear>=0.) {
      vec2 wheel=rose/uRoseRadius;
      float phase=uWheelPhase+.18;
      float phaseCos=cos(phase), phaseSin=sin(phase);
      vec2 spoke=sector(mat2(phaseCos,-phaseSin,phaseSin,phaseCos)*wheel,4.);
      float angle=atan(wheel.y,wheel.x)-uWheelPhase;
      float carved=smoothstep(.20,.94,uRoseGear);
      float rim=1.-smoothstep(.043,.061,abs(radial-.830));
      float tooth=smoothstep(.24,.56,cos(angle*15.))*smoothstep(.845,.910,radial);
      float width=mix(.071,.030,carved);
      float rail=abs(spoke.y)-width-.017*sq(radial-.48);
      float arm=(1.-smoothstep(-.009,.008,rail))*smoothstep(.155,.232,radial);
      float lead=1.-smoothstep(.002,.027,abs(rail+.010));
      float features=max(max(rim,tooth*(1.-carved*.87)),arm);
      vec2 local=mat2(cs,-sn,sn,cs)*wheel;
      vec2 tip=sector(local,8.)-vec2(.597,0.);
      float lobe=abs(length(vec2(tip.x*.86,tip.y*1.48))-.205);
      float trefoil=foil(tip-vec2(.105,0.),.112);
      float foliate=(1.-smoothstep(.004,.022,min(lobe,trefoil)))*smoothstep(.075,.66,uRoseGear);
      float hub=(1.-smoothstep(.171,.237,radial))*(1.-carved*.88);
      float bearing=1.-smoothstep(.069,.103,radial);
      float lathe=pow(.5+.5*cos(radial*159.),2.);
      float turn=pow(.5+.5*cos(17.*radial+angle*.6),2.);
      vec3 brass=vec3(.39,.166,.057)*(.58+.42*turn)+vec3(.46,.238,.084)*lead*.58;
      vec3 limestone=vec3(.28,.136,.045)*(.71+.36*noise(wheel*36.));
      vec3 molding=mix(brass,limestone,carved);
      molding+=vec3(.42,.21,.066)*(lead*arm+exp(-abs(radial-.851)*143.)*rim)*(.53+.33*turn);
      vec2 hot=wheel-vec2(-.026,.041);
      vec3 rubyHub=vec3(.99,.009,.023)*(.22+.89*exp(-dot(hot,hot)*490.));
      rubyHub+=vec3(.90,.32,.40)*exp(-dot(hot,hot)*1850.);
      vec3 recess=vec3(.013,.010,.008)+jewel*(.035+.16*uRoseGear);
      recess+=vec3(.085,.12,.19)*hub*(.33+.67*lathe);
      float glazing=smoothstep(.08,.47,uRoseGear+.10*cos(angle*8.)-.16*radial);
      vec3 inlays=mosaic*mix(.24,.77,carved);
      vec3 glasswork=mix(recess,inlays,glazing*(1.-features*.91));
      glasswork=mix(glasswork,molding,features*(1.-smoothstep(.69,1.,uRoseGear)));
      glasswork+=vec3(.53,.252,.078)*foliate*(1.-carved*.58);
      mosaic=mix(glasswork,mosaic,smoothstep(.65,1.,uRoseGear));
      mosaic=mix(mosaic,rubyHub,bearing*(1.-smoothstep(.63,1.,uRoseGear)));
    }
    return mosaic;
  } else {
    jewel=mix(jewel,mix(amber,cobalt,.40+uNight*.43),.50);
    float borderGlow=smoothstep(.08,.52,abs(q.x))*.34+.66;
    jewel=mix(jewel,cobalt,.41*uNight);
    body*=(.23+.40*smoothstep(4.5,11.3,q.y))*(1.+.42*uNight)*borderGlow;
  }
  return mix(jewel,jewel*uGlassTint,.26)*body*(1.-lead*.84);
}
vec3 stone(vec3 p,vec3 n,float material,float t) {
  vec3 absN=abs(n);
  vec2 q=absN.x>.68?p.zy:absN.y>.68?p.xz:p.xy;
  float coarse=noise(q*.65+.6*material);
  float grain=noise(q*37.7);
  vec2 course=q*vec2(1.09,1.87);
  course.x+=mod(floor(course.y),2.)*.5;
  float block=hash(floor(course));
  float joints=mortar(q*vec2(.64,1.09),1.72,.034);
  float ledge=mortar(q*vec2(.64,1.09)-vec2(.015,.020),1.72,.022);
  if(material>=2.) {
    joints=.59*smoothstep(.460,.498,abs(fract(p.y*1.27)-.5));
    ledge=0.;
  }
  if(uWorld==2 && length(p.xz-vec2(0.,30.))<1.78) joints*=.14;
  float grainFade=1.-smoothstep(4.,38.,t);
  float blemish=.63+.28*coarse+(.16*grain+.12*block)*grainFade;
  vec3 limestone=mix(vec3(.37,.259,.157),vec3(.75,.557,.310),coarse*.78)*uTint;
  float sun=max(0.,dot(n,vec3(-.67,.59,-.45)));
  float narthexShade=uDoor>.5?mix(.13,1.,smoothstep(-.62,3.8,p.z)):1.;
  float archLocal=arch(vec2(repeat(p.z-3.,BAY),p.y-4.45),2.64,3.66);
  float crevice=mix(.72,1.,smoothstep(.055,.41,abs(archLocal+.088)));
  float springDark=exp(-abs(p.y-4.40)*8.)*(1.-smoothstep(.4,.96,abs(abs(p.x)-PIER)));
  crevice*=1.-.19*springDark;
  float window=repeat(p.z+.41*p.x-.24*p.y-5.,18.);
  float litBay=exp(-sq(window*.205));
  float caustic=exp(-sq((p.x+.85*(p.y-6.3)+.79)*.33));
  float poolBounce=litBay*exp(-p.y*.28);
  float nearShade=mix(.41,1.,smoothstep(3.,19.,t));
  float sky=max(0.,dot(n,vec3(.41,.70,.38)));
  float bounce=max(0.,dot(n,vec3(.68,-.47,.38)));
  float floorLight=exp(-p.y*.29);
  float alcove=1.-smoothstep(4.2,7.4,abs(p.x));
  float arcadeOcclusion=.57+.43*abs(n.x);
  float channel=litBay*(.61+.84*caustic);
  vec3 lit=vec3(.030,.050,.085)
    +uSun*sun*(.31*nearShade+.93*channel)*(1.-uNight*.46)*arcadeOcclusion
    +sky*mix(vec3(.16,.103,.057),vec3(.13,.25,.52),uNight)*(.31+.47*alcove)
    +bounce*mix(vec3(.065,.085,.12),vec3(.17,.33,.64),uNight)*(.32+.30*floorLight)
    +uSun*poolBounce*mix(.17,.18,uNight);
  vec3 aisle=vec3(.39,.54,.75);
  lit*=mix(aisle,vec3(1.),alcove);
  float trim=material==3.?1.:material==2.?.31:0.;
  float glint=pow(max(0.,sin(p.z*.63+p.y*.77-uTime*10.)),16.)*uMusic.y;
  float polished=pow(max(0.,dot(n,vec3(-.66,.35,-.67))),3.);
  vec3 gold=uSun*vec3(.88,.41,.13)*trim*polished*(.12+.48*channel+2.9*glint)*(1.-uNight*.63);
  vec3 c=(limestone*lit*blemish*(1.-.44*joints+.21*ledge)*crevice+gold)*narthexShade;
  if(uWorld==1) {
    vec3 incoming=vec3(-.53,.81,-.32);
    vec2 shadeAt=(p+incoming*max(0.,(CROSS_HEIGHT-p.y)/incoming.y)).xz;
    vec2 q=abs(shadeAt);
    float spine=abs(min(q.x,q.y)-3.25);
    float strut=abs(repeat(max(q.x,q.y)-3.25,4.50))*.52;
    float shadow=smoothstep(.055,.37,min(spine,max(strut-.07,spine-.89)));
    float rays=(.36+.64*exp(-max(0.,p.x+5.)*.044))*(.26+.74*shadow);
    float direct=max(0.,dot(n,incoming));
    float drop=smoothstep(.71,1.,uGrowth);
    float climb=smoothstep(.25,.68,uGrowth);
    float travel=p.x*.34+p.z*.23-uTime*.82;
    float glint=pow(.5+.5*cos(travel),12.)*(.20+.80*uMusic.y);
    vec3 gilded=uSun*vec3(.56,.36,.15)*direct*rays;
    float depthFill=exp(-max(0.,CROSS_HEIGHT-p.y)*.065);
    vec3 fill=vec3(.085,.044,.020)*depthFill*(.40+.60*shadow);
    c=c*(.25+.49*shadow)+fill+gilded*(.63+.32*climb+drop*(.30+glint));
    c+=vec3(.005,.013,.030)*(1.-direct);
  }
  if(uWorld==2 && length(p.xz-vec2(0.,30.))<1.7) {
    float rough=.64+.44*noise(q*22.)+.26*noise(q*85.);
    c=c*(.61+.43*rough)+uSun*vec3(.27,.151,.060)*sun*rough
      +vec3(.31,.144,.041)*trim*pow(sun,2.)*(.44+.56*rough);
  }
  if(uWorld==3 && p.y>12.2) {
    vec2 qv=vec2(p.x,(p.z-36.)*1.11);
    float r=length(qv);
    vec2 f=sector(qv,8.);
    float edge=abs(length(vec2((f.x-1.66)*.81,f.y*1.61))-1.30)*.60;
    float curve=abs(f.y-.083*sq(f.x));
    float open=smoothstep(.22,1.,uGrowth);
    float radiance=1.-smoothstep(1.74+open*.63,4.2+open*.74,r);
    float surround=exp(-r*r*.039)*smoothstep(10.3,17.4,p.y);
    vec2 seed=vec2(repeat(f.x-.12,.49),f.y-.16-.044*sq(f.x));
    float petal=abs(length(seed*vec2(.94,1.42))-.24);
    float lace=exp(-edge*49.)+exp(-curve*44.)+exp(-petal*61.);
    vec2 grainCell=vec2(f.x,abs(f.y))*.96;
    grainCell=abs(fract(grainCell*vec2(11.,13.)+vec2(.5*floor(grainCell.y*13.),0.))-.5);
    float pores=(1.-smoothstep(.16,.42,length(grainCell)))*(.37+.63*exp(-abs(f.y)*1.69));
    float line=exp(-abs(f.y)*34.);
    float release=smoothstep(.74,1.,uGrowth);
    c+=vec3(.55,.251,.080)*surround*(.23+.45*trim);
    c+=vec3(1.,.51,.145)*radiance*(.018+pores*.15+(.46+.21*release)*lace+.36*line);
    c+=vec3(.71,.34,.075)*release*exp(-sq(r-2.28-.30*sin(uTime*2.7))*3.8)*.10;
  }
  if(uNight>.01 && trim>.01) {
    float z=repeat(p.z,BAY), h=p.y;
    float arcadeAngle=atan(max(h-4.45,0.)*.998,abs(repeat(z-3.,BAY))+1.214);
    float archEdge=1.-smoothstep(.018,.074,abs(archLocal+.105));
    float spring=smoothstep(4.44,4.70,h);
    float base=exp(-abs(h-.347)*37.)*(1.-smoothstep(.62,.84,abs(z)));
    float band=exp(-abs(h-9.54)*55.)*smoothstep(.49,.90,abs(z));
    float archBead=pow(.5+.5*cos(arcadeAngle*127.),21.)*archEdge*spring;
    float plinthBead=pow(.5+.5*cos(atan(z,abs(p.x)-PIER)*15.),19.)*base;
    float galleryBead=pow(.5+.5*cos(p.z*24.),17.)*band;
    float ribBead=0.;
    if(h>12.2 && material==3.) {
      float arc=atan((h-SPRING)*1.12,abs(p.x)+2.14);
      float ridge=1.-smoothstep(.13,.34,abs(p.x));
      ribBead=.66*pow(.5+.5*cos(mix(arc*162.,p.z*28.,ridge)),24.);
    }
    float points=archBead+plinthBead+galleryBead+ribBead;
    float flicker=.88+.12*sin(uTime*4.1+floor(p.z*3.)+floor(h*8.));
    c+=vec3(2.6,.89,.24)*uNight*flicker*(points*1.08+.012*(archEdge*spring+base+band+ribBead));
  }
  return c;
}
void main() {
  vec3 rd=ray(v_uv);
  vec3 origin=uEye;
  bool miniNave=portalCamera(v_uv,origin,rd);
  float water=uWorld==1?1e4:surfaceT(origin,rd);
  vec2 bend=water<FAR?ripple((origin+water*rd).xz,origin.z):vec2(0);
  float depth=.07;
  vec2 hit=vec2(0.);
  bool found=false;

  // Nearby forms get subpixel termination, while the mist hides the coarser
  // far tracing. None of the samples or targets depends on a previous frame.
  for(int i=0;i<58;i++) {
    if(i>=uSteps || depth>FAR) break;
    vec3 p=path(origin,rd,depth,water,bend);
    hit=field(p,miniNave);
    if(hit.x<.006+depth*.00105) { found=true; break; }
    depth+=max(.012,hit.x*.94);
  }
  if(!found) depth=FAR;
  vec3 p=path(origin,rd,depth,water,bend);
  bool under=origin.y+rd.y*depth<0.;
  float farGlow=exp(-15.*dot(rd.xy,rd.xy));
  vec3 farLight=mix(vec3(.011,.031,.057),vec3(.018,.059,.127),uNight);
  vec3 horizon=uAir+farLight*farGlow;
  vec3 c=horizon;
  if(found) {
    float e=.004+.00058*depth;
    vec3 n=normal(p,e,miniNave);
    c=hit.y>3.5 && hit.y<6.?glass(p,hit.y,depth):stone(p,n,hit.y,depth);
    if(hit.y==8.) {
      vec2 q=p.xz;
      vec2 projected=abs(q+vec2(-.61,-.37)*CROSS_HEIGHT);
      float along=max(projected.x,projected.y);
      float across=min(projected.x,projected.y);
      float spine=abs(across-3.25);
      float strut=abs(repeat(along-3.25,4.5));
      float shadow=smoothstep(.18,.70,min(spine,max(strut-.13,across-3.25)));
      float floorGrain=.58+.42*noise(q*.16)-.10*mortar(q,1.07,.023);
      float aperture=exp(-across*.13)*(.53+.47*noise(q*.27));
      c=(vec3(.006,.021,.063)+vec3(.105,.058,.018)*shadow*aperture)*floorGrain;
    }
    float heightFog=exp(-min(p.y,abs(origin.y))*.12);
    float mist=1.-exp(-depth*(.011+.010*uMusic.w+.017*heightFog));
    vec3 haze=horizon;
    if(uWorld==1) {
      float below=CROSS_HEIGHT-p.y;
      float depthFog=smoothstep(1.9,10.5,below)*(.54+.46*smoothstep(18.,37.,depth));
      vec3 cobalt=vec3(.007,.027,.077);
      c=mix(c,c*.64+cobalt,depthFog);
    } else {
      c=mix(c,haze,mist);
      if(hit.y<4.) c=mix(c,haze,smoothstep(53.,FAR,depth));
    }
  }
  if(under) {
    vec3 deepWater=vec3(.005,.026,.038);
    if(uDive>.5) {
      float luminance=dot(c,vec3(.34,.52,.14));
      vec3 teal=mix(c*vec3(.17,1.19,1.64),luminance*vec3(.15,1.02,1.17),.64);
      c=mix(teal,deepWater,smoothstep(17.,88.,depth)*.51);
    } else {
      c*=vec3(.65,.75,.86);
    }
  }
  if(water<depth) {
    vec2 w=(origin+rd*water).xz;
    float tile=mortar(w,1.02,.022);
    float fres=pow(max(0.,1.-abs(rd.y)),3.);
    float r=length(w-vec2(0.,origin.z+7.));
    float wave=pow(.5+.5*cos(r*10.4-uTime*4.6),10.)*exp(-r*.34);
    float ring=r-12.*uKickAge;
    float pulse=pow(.5+.5*cos(ring*9.),8.)*exp(-abs(ring)*1.05-r*.098);
    vec3 pool=vec3(.004,.012,.020)*(1.-.42*tile)+vec3(.001,.011,.014)*uDive;
    float mirror=mix(.68,.985,fres);
    c=mix(pool,c,mix(mirror,.98,uDive));
    c=mix(c,horizon*vec3(.77,.85,.96),smoothstep(30.,93.,water)*(1.-uDive));
    c+=vec3(.29,.64,.65)*(wave*(.002+uDive*.16)+pulse*uMusic.x*(.061+.14*uDive));
  }
  if(miniNave) {
    float dwarf=1.-smoothstep(.24,.91,uPortalMove);
    float beam=exp(-sq((rd.x+.61*rd.y)*13.))*exp(-depth*.034);
    c=mix(c,vec3(.027,.073,.105),.15*dwarf)+uSun*.18*beam*dwarf;
    depth=mix(length(vec3(0.,5.04,28.92)-uEye),depth,smoothstep(.53,.96,uPortalMove));
  }
  if(uDive<.5 && uWorld!=1 && uWorld!=2 && uRose>500.) {
    float axis=exp(-sq(rd.x*7.9)-sq((rd.y+.012)*14.));
    float veil=smoothstep(25.,73.,depth)*axis;
    c=mix(c,horizon+mix(vec3(.020,.030,.037),vec3(.019,.052,.109),uNight),veil*.67);
  }
  if(uDive>.5) {
    float rippleLine=.0037*sin(rd.x*18.+uTime*1.02)+.0011*cos(rd.x*43.-uTime*.43);
    float edge=abs(rd.y+uEye.y*.078-rippleLine);
    float meniscus=.46*exp(-edge*620.)+.10*exp(-edge*156.);
    float presence=1.-smoothstep(.12,.64,abs(uEye.y));
    c+=vec3(.51,.77,.71)*meniscus*presence;
  }
  o=vec4(sqrt(clamp(c*.25,0.,1.)),min(depth/FAR,1.));
}`;

  const volumeFS = shared + `
uniform sampler2D uScene;
uniform float uDoorFlag;
float rayTube(vec3 origin,vec3 rd,float stop,float gate,float offset,float width) {
  // Closest approach in the two coordinates perpendicular to a slanted
  // cylinder. The interval weight clips the analytic Gaussian to the hit.
  float slope=.78+.10*sin(uTime*.20+uPhrase*3.);
  vec2 a=vec2((origin.x+slope*(origin.y-6.3)+.79+offset)/width,
    (origin.z+.41*origin.x-.24*origin.y-gate)/(.80+width*.48));
  vec2 v=vec2((rd.x+slope*rd.y)/width,(rd.z+.41*rd.x-.24*rd.y)/(.80+width*.48));
  float inv=1./max(.014,dot(v,v));
  float close=-dot(a,v)*inv;
  float sigma=min(2.82,sqrt(inv));
  float nearT=clamp(close,0.,stop);
  float clip=smoothstep(-1.6,.70,close/sigma)*smoothstep(-1.50,.72,(stop-close)/sigma);
  vec3 p=origin+rd*nearT;
  float visible=smoothstep(-7.6,-5.7,p.x)*(1.-smoothstep(4.5,7.5,p.x));
  return exp(-dot(a+v*nearT,a+v*nearT))*clip*sigma*exp(-nearT*.048)*visible;
}
void main() {
  vec3 rd=ray(v_uv), origin=uEye;
  portalCamera(v_uv,origin,rd);
  float depth=texture(uScene,v_uv).a*FAR;
  float stop=min(depth,80.);
  float period=18.;
  float first=floor((origin.z-9.)/period)*period+5.0;
  if(uDoorFlag>.5 && origin.z<2.) first=6.6;
  vec3 light=vec3(0);
  float water=surfaceT(origin,rd);
  // Continue the integration on the far side of the water plane.
  float build=smoothstep(.35,.76,uGrowth);
  float drop=smoothstep(.72,1.,uGrowth);
  vec3 warm=mix(uSun*vec3(1.,.83,.56),vec3(.21,.48,1.),uNight)
    *(.24+.14*uMusic.x+.087*build)*uPower;
  if(uDoorFlag>.5) warm*=1.53;
  warm*=1.+.79*uNight;
  bool submerged=origin.y<0.;
  vec3 nearOrigin=vec3(origin.x,abs(origin.y),origin.z);
  vec3 nearRay=vec3(rd.x,rd.y*(submerged?-1.:1.),rd.z);
  vec3 reflectionOrigin=origin+rd*min(stop,water);
  vec3 reflectionRay=vec3(rd.x,abs(rd.y),rd.z);
  vec3 teal=vec3(.029,.36,.48)*(1.+.52*uMusic.x);
  vec3 nearColor=submerged?mix(warm*vec3(.67,.75,.86),teal,uDive):warm;
  vec3 farColor=submerged?warm:mix(warm*vec3(.66,.75,.87),teal,uDive);
  for(int i=0;i<5;i++) {
    if(uWorld==1 || (uDoorFlag>.5 && origin.z<2. && i>0)) break;
    float gate=first+period*float(i);
    float key=rayTube(nearOrigin,nearRay,min(stop,water),gate,0.,.84+.21*build);
    float split=rayTube(nearOrigin,nearRay,min(stop,water),gate+1.5,.57,.30);
    float flare=0.;
    if(drop>.03) flare=rayTube(nearOrigin,nearRay,min(stop,water),gate-2.1-.41*sin(uTime*.6),-.40,.30);
    float spread=.24+.37*build;
    light+=nearColor*(key+spread*split+.42*drop*flare);
    if(water<stop) {
      float reflectTime=stop-water;
      float reflection=rayTube(reflectionOrigin,reflectionRay,reflectTime,gate,-.08,.91);
      light+=farColor*reflection*exp(-water*.025)*smoothstep(0.,2.8,reflectTime)*mix(.83,.73,uDive);
    }
  }
  if(uWorld==3 && uRose<500.) {
    // The crane crosses a shaft while the rose is still below the lens.
    float turn=smoothstep(.04,.16,uPhrase)*(1.-smoothstep(.35,.52,uPhrase));
    light*=1.-turn*.91;
  }
  if(uWorld==2) light*=mix(.39,1.,uPortalMove);
  float axis=exp(-19.*dot(rd.xy,rd.xy));
  float aerial=smoothstep(12.,70.,stop)*axis*(.042+.040*build+.046*drop);
  vec3 distanceLight=mix(uSun*vec3(.62,.66,.67),vec3(.19,.48,1.),uNight);
  light+=mix(distanceLight,teal,submerged?uDive:0.)*aerial;
  if(uRose<500. && rd.z>.025) {
    vec3 wheel=vec3(0.,uRoseLift,uRose);
    vec3 toRose=wheel-origin;
    vec3 cone=normalize(toRose);
    vec2 q=vec2(dot(rd-cone,uRight),dot(rd-cone,uUp));
    float size=uRoseRadius/max(2.,length(toRose));
    float r=length(q)/max(.21,size);
    float a=atan(q.y,q.x);
    float streaming=.54+.46*sin(r*16.+uTime*(1.+3.*drop)+a*2.);
    float spoke=pow(.5+.5*cos(a*8.+.06*sin(r*9.)),7.);
    float fine=pow(.5+.5*cos(a*24.-r*.14),11.);
    float spill=exp(-r*1.9)*(.067+spoke*(.087+.28*drop)+fine*.11*build+drop*.090*streaming)
      *smoothstep(.025,.66,rd.z)*smoothstep(.58,.98,dot(rd,cone));
    vec3 spectral=.49+.47*cos(a*3.+vec3(.0,1.31,2.52));
    vec3 prism=mix(vec3(1.,.51,.22),spectral,.38+.22*drop);
    float stops=1.-exp(-stop*.22);
    float retract=uRose<20.?smoothstep(.7,3.6,uRoseRadius)*mix(.21,1.,smoothstep(.32,1.,uRoseGear)):1.;
    light+=prism*spill*uPower*stops*retract;
  }
  if(uWorld==3) {
    vec3 crown=normalize(vec3(0.,17.65,36.)-origin);
    vec2 q=vec2(dot(rd-crown,uRight),dot(rd-crown,uUp));
    float r=length(q);
    float halo=exp(-r*r*7.6)*smoothstep(.20,.78,rd.y);
    float spokes=pow(.5+.5*cos(atan(q.y,q.x)*8.+r*.85),4.);
    float pulse=exp(-sq(r*2.-.72-.11*sin(uTime*2.7))*6.2);
    light+=vec3(1.,.52,.184)*(halo*(.015+.044*spokes+build*.043+drop*.057)+pulse*drop*spokes*.048);
  }
  if(uWorld==1) {
    vec2 q=v_uv-vec2(.12,.87);
    float sun=exp(-length(q*vec2(1.35,1.))*3.8);
    float gradient=q.y+q.x*.44;
    float beam=exp(-sq(gradient*8.2));
    float paired=exp(-sq((gradient-.15-.04*sin(uTime*.71))*13.));
    float lens=exp(-length(q)*1.48);
    light+=uSun*vec3(1.,.84,.58)*(sun*(.145+.050*build)+lens*(beam*(.041+.124*build)+drop*paired*.20));
  }
  // Quarter-res bloom samples the bright panes and gilding across a soft, wide kernel.
  vec2 delta=vec2(uRes.y/uRes.x,1.)*.017;
  vec3 halo=vec3(0);
  for(int j=0;j<6;j++) {
    float a=float(j)*TAU/6.+.42;
    vec2 d=vec2(cos(a),sin(a))*delta*(j<3?1.:2.8);
    vec3 sampleLight=texture(uScene,v_uv+d).rgb;
    halo+=max(sampleLight*sampleLight*4.-.48,0.);
  }
  light+=halo*(.017+.012*build+.021*drop);
  float spark=0.;
  for(int i=0;i<2;i++) {
    float plane=4.+float(i)*7.;
    vec2 p=(origin.xy+rd.xy*plane)*vec2(5.1,4.0);
    p+=vec2(uTime*.21,-uTime*.11)*(.5+float(i)*.23);
    vec2 tile=floor(p);
    float seed=hash(tile+float(i)*51.);
    vec2 q=fract(p)-vec2(.18+.64*seed,.2+.6*hash(tile+7.));
    float mote=exp(-dot(q,q)*(330.+float(i)*190.));
    spark+=step(.87,seed)*mote*step(plane,stop)*(.25+.75*sq(sin(uTime*2.7+seed*170.)));
  }
  light+=uSun*spark*min(.54,length(light))*(.21+1.15*uMusic.z);
  o=vec4(clamp(light*.65,0.,1.),min(depth/FAR,1.));
}`;

  const presentFS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform sampler2D uScene,uVolume;
uniform vec2 uSceneTexel,uVolumeTexel,uOut;
uniform float uFocus,uNight,uGlow,uPrintDepth;

vec3 grade(vec3 col) {
  col=max(col-vec3(.004,.004,.005),0.);
  vec3 film=col*(2.24*col+.022)/(col*(2.18*col+.44)+.139);
  return pow(clamp(film,0.,1.),vec3(.4545));
}
void main() {
  vec4 scene=texture(uScene,v_uv);
  vec2 q=(v_uv-.5)*vec2(uOut.x/uOut.y,1.);
  vec2 pos=v_uv/uVolumeTexel-.5;
  vec2 f=fract(pos), start=(floor(pos)+.5)*uVolumeTexel;
  // Bilateral reconstruction keeps shafts behind the masonry that stopped them.
  vec4 a=texture(uVolume,start);
  vec4 b=texture(uVolume,start+vec2(uVolumeTexel.x,0.));
  vec4 c=texture(uVolume,start+vec2(0.,uVolumeTexel.y));
  vec4 d=texture(uVolume,start+uVolumeTexel);
  vec4 w=vec4((1.-f.x)*(1.-f.y),f.x*(1.-f.y),(1.-f.x)*f.y,f.x*f.y);
  w*=1./(1.+24.*abs(vec4(a.a,b.a,c.a,d.a)-scene.a));
  vec3 volume=(a.rgb*w.x+b.rgb*w.y+c.rgb*w.z+d.rgb*w.w)/max(.001,dot(w,vec4(1)));
  ivec2 pixel=ivec2(v_uv/uSceneTexel);
  vec4 solid=texelFetch(uScene,pixel,0);
  vec3 ready=mix(scene.rgb,solid.rgb,smoothstep(.012,.065,abs(scene.a-solid.a))*.53);
  vec3 col=ready*ready*4.;
  if(uFocus>0.) {
    float radius=clamp(abs(scene.a*96.-uFocus)/(2.2+scene.a*6.),0.,1.)*5.9;
    if(radius>.6) {
      vec3 blur=scene.rgb*scene.rgb*2.;
      for(int i=0;i<8;i++) {
        float a=float(i)*.785398;
        vec2 shift=vec2(cos(a),sin(a))*uSceneTexel*radius;
        vec3 sampleColor=texture(uScene,v_uv+shift).rgb;
        blur+=sampleColor*sampleColor;
      }
      col=mix(col,blur*.4,smoothstep(.65,3.8,radius)*.88);
    }
  }
  vec3 glow=max(volume-.08,vec3(0.));
  col+=volume/.65+glow*glow*uGlow;
  float vignette=1.-.25*smoothstep(.28,1.09,length(q));
  col*=vignette*(1.-uNight*.10);
  o=vec4(grade(col),mix(1.,solid.a,uPrintDepth));
}`;

  // Eye and target are in architectural units. A pose also carries the lens,
  // roll, scene, water state, rose position, focus distance and doorway flag.
  function naveCamera(x,y,z,lens=1.32) {
    return [[x,y,z],[x*.33,y+.91,z+14],lens,0,0,0,600,0,0,.10];
  }

  function shot(index, p) {
    const S = smooth(p);
    switch (index) {
      case 0: {
        const eye=naveCamera(-.18*Math.sin(p*Math.PI),lerp(1.16,1.29,S),lerp(-17.,1.4,p));
        eye[8]=1;
        eye[9]=lerp(.074,.10,S);
        return eye;
      }
      case 1:
        return naveCamera(.38*Math.sin(p*Math.PI*2),1.29+.17*Math.sin(p*Math.PI),1.4+p*31.1);
      case 2: {
        const rise=smooth(p/.76);
        const swing=smooth((p-.25)/.75);
        const x=1.24*Math.sin(S*Math.PI*1.33);
        const y=lerp(1.29,8.62,S);
        const z=lerp(32.5,37.28,p)+.8*Math.sin(p*Math.PI);
        const toward=[x*.33,y+.91,z+14];
        const target=toward.map((v,i)=>lerp(v,[0,17.65,36][i],rise));
        return [[x,y,z],target,1.32+.14*rise,.35*swing,3,0,600,0,0,.10*(1.-rise)];
      }
      case 3: {
        const settle=smooth(p/.42);
        const dolly=smooth(p);
        const z=37.28+p*12.35;
        const y=lerp(8.62,1.52,settle)+.53*Math.sin(Math.PI*dolly);
        const x=lerp(1.24*Math.sin(Math.PI*1.33),.72*Math.sin(p*Math.PI*1.8),settle);
        const target=[x*.09,4.64,58].map((v,i)=>lerp([0,17.65,36][i],v,settle));
        return [[x,y,z],target,lerp(1.46,1.19,settle),.35*(1.-settle)-.045*Math.sin(p*Math.PI),3,0,58,0,0];
      }
      case 4: {
        const dive=smooth((p-.07)/.93);
        const eye=[lerp(-1.6,7.64,dive),lerp(33.7,9.12,p),lerp(-5.4,6.52,dive)];
        const target=[8.2*dive,.43,8.2*dive];
        const azimuth=Math.atan2(target[0]-eye[0],target[2]-eye[2]);
        return [eye,target,1.03,azimuth+.10*Math.sin(Math.PI*S),1,0,600,0,0];
      }
      case 5: {
        const z=lerp(6.6,29.4,p);
        const sinking=smooth((p-.05)/.91);
        const y=lerp(1.32,-2.46,sinking);
        const flip=Math.PI*smooth((p-.44)/.56);
        const x=.29*Math.sin(p*Math.PI);
        return [[x,y,z],[x*.19,y+lerp(1.68,-1.23,sinking),z+14.],1.29,flip,0,1,600,0,0];
      }
      case 6: {
        const z = lerp(23.6, 28.75, S);
        return [[lerp(-.81,0,S),lerp(5.50,4.68,S),z],[0,lerp(5.29,4.69,S),28.95+.15*S],
          .76+.26*S,-.026*(1-S),2,0,600,Math.max(.19,28.91-z+.74*Math.sin(p*8.1)),0];
      }
      default: {
        const eye=naveCamera(.27*Math.sin(p*2.*Math.PI),1.33+.13*S,55+p*25);
        eye[4]=4;
        return eye;
      }
    }
  }

  const sunlight = [[1,.70,.34],[1,.74,.43],[1,.72,.36],[1,.61,.26],[1,.75,.38],[1,.42,.18],[1,.74,.40],[.38,.67,1.]];
  const air = [[.004,.012,.024],[.005,.014,.028],[.005,.011,.022],[.021,.013,.016],[.006,.019,.050],[.016,.009,.014],[.006,.014,.027],[.003,.009,.023]];
  const normalize = (v) => { const l = Math.hypot(...v); return v.map((a) => a / l); };
  const cross = (a,b) => [a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]];
  const sceneBudget = { full: 1360, home: 786, mini: 312, tile: 185 };
  const displayFS = `#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 o;
uniform sampler2D uImage;
void main() { o=texture(uImage,v_uv); }`;

  (EpochViz._paradoxActs = EpochViz._paradoxActs || {}).act5 = {
    create(ctx) {
      const G = ctx.gl, gl = G.gl;
      function program(src) {
        const p = G.createFullscreenProgram(src), u = {};
        for(let i=0;i<gl.getProgramParameter(p,gl.ACTIVE_UNIFORMS);i++) {
          const { name } = gl.getActiveUniform(p,i);
          u[name] = gl.getUniformLocation(p,name);
        }
        return { p,u };
      }
      const base=program(sceneFS), fog=program(volumeFS), resolve=program(presentFS), display=program(displayFS);
      const scene=G.createTarget(2,2,{ type:'byte' });
      const volume=G.createTarget(2,2,{ type:'byte' });
      const image=G.createTarget(2,2,{ type:'byte' });
      let W=2,H=2, beat=0, posed=null, kick=0, kickAge=2, snare=0, hats=0, energy=0, growth=.36, lastCue=-1;
      const trace=[];
      return {
        resize(w,h) { W=w; H=h; },
        pose(spec) { posed=spec; },
        trace() { return trace.slice(); },
        get stats() { return { act: 5, beat: +beat.toFixed(2), chapter: chapters[lastCue] }; },
        isMorphing() { return false; },
        isReadyForExit() { return true; },
        prepareHandoff(kind,role) {
          if(role==='in') { beat=0; lastCue=-1; }
        },
        frame(audio,t,dt,opts={}) {
          const w=opts.outW||W, h=opts.outH||H, quality=ctx.quality || 'full';
          const bpm=clamp(audio.bpm||120,60,190);
          const duration=opts.durationBeats||(ctx.mode==='home'?480:360);
          if(!opts.handoff && !posed) beat+=dt*bpm/60;
          const state=cue(beat,duration);
          let index=posed ? Math.max(0,chapters.indexOf(posed.a)) : state.index;
          let progress=posed ? clamp(posed.p ?? (posed.at==null?.43:posed.at/16)) : state.progress;
          let camera=shot(index,progress);
          const portal=index===6?smooth((progress-.53)/.47):0;
          let night=index===7?1:index===6?smooth((progress-.69)/.31):0;
          let focus=camera[7]*(1-smooth((portal-.27)/.49));
          let roseLift=index===3?4.38:8.67, roseRadius=4.02, roseGear=-1;
          const handoff=opts.handoff;
          if(handoff?.kind==='4to5' && handoff.role==='in') {
            const p=handoff.p, pull=smooth((p-.43)/.57);
            index=3;
            const dawn=shot(0,0);
            const aim=dawn[1].map((v,i)=>lerp([0,8.67,12][i],v,pull));
            const eye=dawn[0].map((v,i)=>lerp([0,8.67,4.57][i],v,pull));
            const riseOut=smooth((p-.89)/.11);
            camera=[eye,aim,lerp(1.19,dawn[2],pull),0,0,0,p>.995?600:12,0,pull>.36?1:0,dawn[9]*pull];
            roseLift=8.67+riseOut*7.8;
            roseRadius=lerp(4.02,.08,riseOut);
            roseGear=smooth((p-.135)/.335);
            focus=0;
          }
          if(handoff?.kind==='5to6' && handoff.role==='out') {
            const pull=smooth(handoff.p/.38);
            camera=naveCamera(0,lerp(1.46,2.38,pull),lerp(80,76.8,pull),lerp(1.32,1.08,pull));
            camera[9]=.10*(1.-pull);
            night=1;
            focus=0;
          }
          if(!posed && !handoff && lastCue!==index) {
            if(trace.length) trace.at(-1).end=t;
            trace.push({ t, end:-1, kind:'cathedral-cue', a:chapters[lastCue]||chapters[index], b:chapters[index], held:false, beats:duration*(boundaries[index+1]-boundaries[index])/360 });
            if(trace.length>32) trace.shift();
            lastCue=index;
          }
          if(posed) {
            const attack=audio.section==='drop'?.82:audio.section==='build'?.56:.26;
            kick=attack; snare=attack*.56; hats=attack*.58; energy=attack*.69;
            kickAge=.24;
            growth=audio.section==='drop'?1:audio.section==='build'?.70:.28;
          } else {
            kick=audio.kick?.hit ? audio.kick.strength : kick*Math.exp(-dt*4.3);
            kickAge=audio.kick?.hit ? 0 : Math.min(2,kickAge+dt);
            snare=audio.snare?.hit ? audio.snare.strength : snare*Math.exp(-dt*5.5);
            hats=audio.hat?.hit ? audio.hat.strength : hats*Math.exp(-dt*3.9);
            energy=lerp(energy,.72*(audio.bass||0)+.28*(audio.level||0),1-Math.exp(-dt*2.5));
            growth=lerp(growth,audio.section==='drop'?1:audio.section==='build'?.70:.28,1-Math.exp(-dt*1.65));
          }
          const intensity=(ctx.intensity||1)*(ctx.mode==='home'?.7:1);
          const clock=posed ? (posed.at ?? 7)+t*.15 : t;
          const power=lerp(index===0?.98:index===3?1.23:index===5?1.18:index===7?1.09:1.01,.94,portal)
            +energy*intensity*.45+growth*growth*.39;
          const [eye,target,lens,roll,world,dive,rose,,door,shift=0]=camera;
          const large=w*h>3.2e6;
          const budget=sceneBudget[quality] || sceneBudget.full;
          // At UHD the draw-to-screen copy also has a cost. Keep the two
          // expensive lenses on their smaller budgets before reconstruction.
          const cap=index===4 ? (large?912:1152) : index===6 ? (large?1088:1216) : large?1144:budget;
          const compact=quality==='mini'||quality==='tile';
          const width=Math.max(2,Math.round(Math.min(compact?w*.76:w,budget,cap)));
          const height=Math.max(2,Math.round(h*width/w));
          scene.resize(width,height);
          const lightScale=compact?3:2;
          volume.resize(Math.ceil(width/lightScale),Math.ceil(height/lightScale));
          const resolveW=Math.min(w,large?1472:1664), resolveH=Math.max(2,Math.round(h*resolveW/w));
          const upsample=resolveW<w;
          if(upsample) image.resize(resolveW,resolveH);
          const forward=normalize(target.map((v,i)=>v-eye[i]));
          const right=normalize(world===3
            ? cross(forward,cross([1,0,0],forward))
            : cross([0,1,0],forward));
          const up=cross(forward,right);
          const cs=Math.cos(roll), sn=Math.sin(roll);
          const rx=right.map((v,i)=>v*cs+up[i]*sn), ux=up.map((v,i)=>v*cs-right[i]*sn);
          const palette=ctx.palette;
          const tint=palette.id==='dot'?[1,1,1]:palette.rgb[2].map((v)=>.64+.47*v/255);
          const glassTint=palette.id==='dot'?[1,1,1]:palette.rgb[1].map((v)=>.56+.67*v/255);

          gl.disable(gl.DEPTH_TEST);
          gl.disable(gl.BLEND);
          gl.disable(gl.CULL_FACE);
          gl.disable(gl.SCISSOR_TEST);
          gl.colorMask(true,true,true,true);
          function bind(tex,slot,location) {
            gl.activeTexture(gl.TEXTURE0+slot);
            gl.bindTexture(gl.TEXTURE_2D,tex);
            gl.uniform1i(location,slot);
          }
          const entrance=handoff?.kind==='4to5' ? smooth((handoff.p-.42)/.58) : 0;
          const roseCue=index===3&&!handoff?smooth(progress/.37):1;
          const sun=sunlight[index].map((v,i)=>lerp(lerp(lerp(sunlight[2][i],v,roseCue),sunlight[0][i],entrance),sunlight[7][i],portal));
          const haze=air[index].map((v,i)=>lerp(lerp(lerp(air[2][i],v,roseCue),air[0][i],entrance),air[7][i],portal));
          function common(u) {
            gl.uniform2f(u.uRes,w,h);
            gl.uniform3fv(u.uEye,eye); gl.uniform3fv(u.uForward,forward);
            gl.uniform3fv(u.uRight,rx); gl.uniform3fv(u.uUp,ux);
            gl.uniform3fv(u.uSun,sun); gl.uniform3fv(u.uAir,haze);
            gl.uniform4f(u.uMusic,kick*intensity,snare*intensity,hats*intensity,energy*intensity);
            gl.uniform1f(u.uLens,lens); gl.uniform1f(u.uShift,shift); gl.uniform1f(u.uTime,clock);
            gl.uniform1f(u.uRoseLift,roseLift); gl.uniform1f(u.uRoseRadius,roseRadius);
            gl.uniform1f(u.uRoseGear,roseGear);
            gl.uniform1f(u.uPortalMove,portal);
            gl.uniform1f(u.uNight,night); gl.uniform1f(u.uDive,dive);
            gl.uniform1f(u.uRose,rose); gl.uniform1f(u.uPower,power);
            gl.uniform1f(u.uGrowth,growth);
            gl.uniform1f(u.uPhrase,progress);
            gl.uniform1f(u.uKickAge,kickAge);
            gl.uniform1f(u.uWheelPhase,handoff?.wheelPhase ?? 0);
            gl.uniform1i(u.uWorld,world);
          }
          scene.bind();
          gl.useProgram(base.p);
          common(base.u);
          gl.uniform3fv(base.u.uTint,tint);
          gl.uniform3fv(base.u.uGlassTint,glassTint);
          gl.uniform1f(base.u.uDoor,door);
          gl.uniform1i(base.u.uSteps,quality==='tile'?31:quality==='mini'?37:large?46:index===4?50:58);
          G.drawFullscreen();

          volume.bind();
          gl.useProgram(fog.p);
          common(fog.u);
          gl.uniform1f(fog.u.uDoorFlag,index===0?1:0);
          bind(scene.texture,0,fog.u.uScene);
          G.drawFullscreen();

          gl.bindFramebuffer(gl.FRAMEBUFFER,upsample?image.fbo:opts.outFbo||null);
          gl.viewport(0,0,resolveW,resolveH);
          gl.useProgram(resolve.p);
          const u=resolve.u;
          bind(scene.texture,0,u.uScene);
          bind(volume.texture,1,u.uVolume);
          gl.uniform2f(u.uSceneTexel,1/width,1/height);
          gl.uniform2f(u.uVolumeTexel,1/volume.width,1/volume.height);
          gl.uniform2f(u.uOut,w,h);
          gl.uniform1f(u.uFocus,focus);
          gl.uniform1f(u.uNight,night);
          gl.uniform1f(u.uGlow,1.4+energy*1.75);
          gl.uniform1f(u.uPrintDepth,handoff?.kind==='5to6'?1:0);
          G.drawFullscreen();
          if(upsample) {
            gl.bindFramebuffer(gl.FRAMEBUFFER,opts.outFbo||null);
            gl.viewport(0,0,w,h);
            gl.useProgram(display.p);
            bind(image.texture,0,display.u.uImage);
            G.drawFullscreen();
          }
        },
        dispose() {
          scene.dispose(); volume.dispose(); image.dispose();
        },
      };
    },
  };
})();
