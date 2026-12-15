/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// One lifecycle/timeline for every built-in home design.
(() => {
  'use strict';
  const registry = window.EpochThemeRegistry;
  const motionMedia = matchMedia('(prefers-reduced-motion: reduce)');
  const options = new URLSearchParams(location.search);
  const still = options.get('motion') === 'still';
  const lookMedia = matchMedia('(prefers-color-scheme: light)');
  const durations = Object.freeze({ launch: 1.3, open: 1.75, home: 1.55, switch: .92, frompage: 1.7, topage: .36 });
  const smooth = p => { p = Math.max(0, Math.min(1, p)); return p * p * p * (p * (p * 6 - 15) + 10); };
  const stage = document.createElement('div');
  stage.className = 'dotted-stage';
  stage.setAttribute('aria-hidden', 'true');
  document.body.prepend(stage);

  let canvas, design, config = {}, animation = null, raf = 0, previous = 0, elapsed = 0, idle = 0, minute = '', tickAt = -99, quality = 1, slowFrames = 0, reduced = motionMedia.matches;
  let scene = { time: '', date: '', weather: null };
  let pointer = { x: 0, y: 0, strength: 0 }, pointerAt = -99, mountedKey = '';
  let rest = 0, ticker = 0, disposed = false;
  const content = document.querySelector('main'), home = document.querySelector('.dotted-home');

  function metadata() { return registry.designs.find(d => d.id === config.current); }
  function placeClock() {
    const info = metadata();
    document.documentElement.dataset.dottedDesign = info?.id || '';
    if (!home || !info) return;
    const c = info.clock;
    home.hidden = !!c.hidden;
    for (const [key, value] of Object.entries({
      left: c.left,
      top: c.top,
      size: c.size,
      weight: c.weight ?? 350,
      spacing: c.spacing ?? '-.065em',
      line: c.line ?? 1,
      transform: c.transform ?? 'none',
      'date-gap': c.dateGap ?? '18px',
      'date-size': c.dateSize ?? '12px',
      'date-font': c.dateMono ? 'ui-monospace,SFMono-Regular,Menlo,monospace' : 'inherit',
    })) {
      home.style.setProperty('--dotted-clock-' + key, String(value ?? '0px'));
    }
  }
  function timing() { return metadata()?.durations || durations; }
  function hosted() { return registry.bundles.some(b => b.id === config.theme && b.designs?.length); }
  function available() { return !disposed && hosted() && config.visible && !document.hidden; }
  function release() {
    clearTimeout(rest);
    clearTimeout(ticker);
    rest = ticker = 0;
    cancelAnimationFrame(raf);
    raf = 0;
    previous = 0;
    design?.dispose();
    design = null;
    mountedKey = '';
    canvas?.remove();
    canvas = null;
  }
  function resize() {
    if (!canvas) return;
    const width = innerWidth, height = innerHeight;
    const ratio = Math.min(devicePixelRatio || 1, 1.5, Math.sqrt(4200000 / Math.max(1, width * height))) * quality;
    canvas.width = Math.max(1, Math.round(width * ratio));
    canvas.height = Math.max(1, Math.round(height * ratio));
    design?.resize({ width, height, ratio });
  }
  function mount() {
    if (!available()) { release(); return false; }
    const id = config.current, shape = config.shape || 1, key = id + ':' + shape;
    if (design && mountedKey === key) return true;
    release();
    canvas = document.createElement('canvas');
    canvas.className = 'dotted-art';
    stage.append(canvas);
    design = window.EpochDesigns[id]?.();
    if (!design || registry.lifecycle.some(method => typeof design[method] !== 'function'))
      throw Error('Invalid Dotted design contract');
    design.mount({ canvas, shape });
    resize();
    mountedKey = key;
    design.theme(config.look || 'dark');
    design.reducedMotion(reduced);
    if (animation) design.moment(animation.name, animation.from, animation.to, timing());
    return true;
  }
  function render(now, paced = false) {
    raf = 0;
    if (!available()) { release(); return; }
    // A renderer without display vsync may provide thousands of callbacks per
    // second. Do not queue more graphics work than a display can present.
    if (previous && now - previous < 15) {
      rest = setTimeout(() => {
        rest = 0;
        if (available()) raf = requestAnimationFrame(render);
      }, Math.ceil(15 - (now - previous)));
      return;
    }
    if (!mount()) return;
    const dt = previous ? Math.min(.1, (now - previous) / 1000) : 0;
    previous = now;
    elapsed += dt;
    if (!reduced) idle += dt;
    // Deliberately spaced ambient draws must not make the quality scaler
    // interpret a quiet page as a GPU struggling to meet the refresh rate.
    if (!paced && dt > .021 && !reduced) slowFrames++; else slowFrames = Math.max(0, slowFrames - 1);
    if (slowFrames > 90 && quality > .5) { quality = Math.max(.5, quality * .8); slowFrames = 0; resize(); }
    const a = animation, duration = a ? (reduced ? .32 : timing()[a.name]) : 1;
    const t = Math.min(1, elapsed / duration), active = !!a && t < 1;
    const from = a?.from.state || 'home', to = a?.to.state || 'home';
    let art = 1, clockOpacity = 1;
    if (active) {
      if (reduced) {
        const q = smooth(t);
        art = (from === 'home' ? 1 - q : 0) + (to === 'home' ? q : 0);
        clockOpacity = art;
      } else {
        art = a.name === 'launch' ? smooth(t / .2) : 1;
        clockOpacity = to === 'home' ? smooth((t - .65) / .35) : 1 - smooth(t / .18);
      }
    }
    if (content && content.style.opacity !== String(clockOpacity)) content.style.opacity = String(clockOpacity);
    if (stage.hidden) stage.hidden = false;
    design.pointer(reduced ? { x: 0, y: 0, strength: 0 } : { ...pointer, strength: pointer.strength * Math.exp(-Math.max(0, idle - pointerAt - .3) * 3) });
    design.frame({ time: idle, tickAge: idle - tickAt, t, active, from, to, art, scene, frozen: false });
    if (animation && !active) animation = null;
    if (active || (!reduced && (idle - pointerAt < 1.5 || idle - tickAt < .8))) {
      raf = requestAnimationFrame(render);
    } else if (!reduced) {
      // Sleep between ambient frames. Transitions, minute pulses and input can
      // interrupt immediately. Derive time from frame timestamps, not frame count.
      rest = setTimeout(() => {
        rest = 0;
        if (available()) raf = requestAnimationFrame(time => render(time, true));
      }, 42);
    }
  }
  function wake() {
    if (!available()) return;
    clearTimeout(rest);
    rest = 0;
    if (!raf) raf = requestAnimationFrame(render);
  }
  function clock() {
    clearTimeout(ticker);
    if (!available()) return;
    ticker = setTimeout(clock, 60000 - Date.now() % 60000 + 4);
    const now = new Date(), key = now.toDateString() + ':' + now.getHours() + ':' + now.getMinutes();
    if (key === minute) return;
    minute = key;
    tickAt = idle;
    const time = now.toLocaleTimeString('en-GB', { hour: '2-digit', minute: '2-digit', hourCycle: 'h23' });
    const date = now.toLocaleDateString('en-GB', { weekday: 'short', month: 'short', day: 'numeric' }).replace(/,/g, '');
    scene = { time, date, weather: null };
    for (const el of document.querySelectorAll('[data-dotted-clock]')) el.textContent = time;
    for (const el of document.querySelectorAll('[data-dotted-date]')) el.textContent = date;
    wake();
  }
  function play(name, from, to) {
    if (!registry.moments.includes(name) || !available()) return;
    animation = { name, from: { ...from, rects: [] }, to: { ...to, rects: [] } };
    previous = 0;
    elapsed = 0;
    design?.moment(name, animation.from, animation.to, timing());
    wake();
  }
  function configure(value) {
    config = { ...config, ...value };
    reduced = still || motionMedia.matches;
    document.documentElement.dataset.dottedMotion = reduced ? 'crossfade' : 'morph';
    document.documentElement.dataset.homeTheme = config.theme;
    document.documentElement.dataset.themeHost = String(hosted());
    if (config.look) document.documentElement.dataset.dottedLook = config.look;
    if (!available()) {
      animation = null;
      release();
      stage.hidden = true;
      if (content) content.style.opacity = '';
      return;
    }
    mount();
    design?.theme(config.look || 'dark');
    design?.reducedMotion(reduced);
    placeClock();
    minute = '';
    clock();
    wake();
  }

  window.EpochThemeHost = {
    configure,
    play,
    settle() { animation = null; elapsed = 0; if (content) content.style.opacity = ''; wake(); },
    status: () => ({ design: config.current, shape: config.shape, active: animation?.name || null, reduced, mounted: !!design, quality }),
    dispose() { disposed = true; release(); }
  };

  motionMedia.addEventListener('change', () => {
    reduced = still || motionMedia.matches;
    document.documentElement.dataset.dottedMotion = reduced ? 'crossfade' : 'morph';
    design?.reducedMotion(reduced);
    pointer.strength = 0;
    wake();
  });
  lookMedia.addEventListener('change', () => configure({ look: lookMedia.matches ? 'light' : 'dark' }));
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) {
      animation = null;
      release();
      if (content) content.style.opacity = '';
    } else {
      placeClock();
      minute = '';
      clock();
      wake();
    }
  });
  addEventListener('resize', () => { resize(); wake(); });
  addEventListener('pointermove', event => {
    if (reduced || event.pointerType === 'touch') return;
    pointer = { x: event.clientX, y: event.clientY, strength: .6 };
    pointerAt = idle;
    wake();
  }, { passive: true });
  addEventListener('pointerleave', () => { pointer.strength = 0; });
  addEventListener('pagehide', () => window.EpochThemeHost.dispose());
  addEventListener('pageshow', event => { if (event.persisted) { disposed = false; configure({}); } });

  const requested = options.get('design');
  const initial = registry.designs.some(d => d.id === requested) ? requested : document.documentElement.dataset.dottedDesign;
  if (initial && registry.designs.some(d => d.id === initial)) {
    const shape = initial === 'kinetic' && /^[1-5]$/.test(options.get('shape')) ? Number(options.get('shape')) : 1;
    configure({ theme: 'dotted', current: initial, shape, visible: true, look: lookMedia.matches ? 'light' : 'dark' });
    if (!still) play('launch', { state: 'blank' }, { state: 'home' });
  }
})();
