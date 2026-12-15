/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Explicit state-change motion; never observes DOM churn or holds up an action.
(() => {
 'use strict';
 const seen=new WeakSet(),moves=new WeakMap(),running=new Set();
 window.matchMedia?.('(prefers-reduced-motion: reduce)').addEventListener('change',e=>{if(e.matches)for(const motion of running)motion.cancel();});
 function time(token){const css=getComputedStyle(document.documentElement),raw=css.getPropertyValue(token);return (parseFloat(raw.match(/[\d.]+ms/)?.[0])||0)*(raw.includes('calc(')?Number(css.getPropertyValue('--motion-k')):1);}
 function animate(node,frames,token='--t-base',ease='--ease-out',delay=0){const duration=time(token);if(!node?.animate||!duration)return;const motion=node.animate(frames,{duration,delay,easing:getComputedStyle(document.documentElement).getPropertyValue(ease).trim(),fill:'backwards'});running.add(motion);motion.finished.catch(()=>{}).finally(()=>running.delete(motion));return motion;}
 function rows(list,once=true){if(!list?.children.length||once&&seen.has(list))return;seen.add(list);[...list.children].slice(0,8).forEach((row,i)=>animate(row,[{opacity:0,transform:'translateY(4px)'},{opacity:1,transform:'none'}],'--t-base','--ease-out',i*18*time('--t-base')/170));}
 function flip(cards,change){if(!time('--t-base'))return change();const before=cards.map(card=>card.getBoundingClientRect());cards.forEach(card=>moves.get(card)?.cancel());change();const after=cards.map(card=>card.getBoundingClientRect());cards.forEach((card,i)=>{const dx=before[i].left-after[i].left,dy=before[i].top-after[i].top;if(!dx&&!dy)return;const move=animate(card,[{translate:dx+'px '+dy+'px'},{translate:'0px 0px'}],'--t-base','--ease-std');if(move)moves.set(card,move);});}
 function crossfade(old,next){if(!old||!next||old.innerHTML===next.innerHTML||!time('--t-base'))return;const parent=next.parentElement;const ghost=old.cloneNode(true);ghost.classList.add('motion-previous');ghost.inert=true;ghost.setAttribute('aria-hidden','true');ghost.removeAttribute('id');ghost.querySelectorAll('[id]').forEach(n=>n.removeAttribute('id'));Object.assign(ghost.style,{position:'absolute',left:next.offsetLeft+'px',top:next.offsetTop+'px',width:next.offsetWidth+'px',pointerEvents:'none'});parent.append(ghost);const exit=animate(ghost,[{opacity:1,transform:'none'},{opacity:0,transform:'translateY(-4px)'}],'--t-quick','--ease-in');animate(next,[{opacity:0},{opacity:1}],'--t-base','--ease-out',time('--t-quick'));if(exit)exit.finished.catch(()=>{}).finally(()=>ghost.remove());else ghost.remove();}
 function pop(node){animate(node,[{transform:'scale(.85)'},{transform:'scale(1)'}],'--t-base','--ease-pop');}
 window.EpochPageMotion={time,animate,rows,flip,crossfade,pop};
})();
// A hidden window renders no frames, so its transitions would freeze mid-way: motion.css stills hidden documents.
{ const still = () => document.documentElement.classList.toggle('still', document.hidden); still(); document.addEventListener('visibilitychange', still); }
