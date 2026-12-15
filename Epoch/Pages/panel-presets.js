/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Shared owner-only panel picker. Symbols are dot data, never remote logo assets.
'use strict';
(() => {
  const masks = {
    whatsapp: ['..###..', '.#...#.', '#.#...#', '#.#.#.#', '#..##.#', '.#...#.', '#.###..'],
    linkedin: ['#......', '.......', '#.#.##.', '#.##..#', '#.#...#', '#.#...#', '#.#...#'],
    x: ['##....#', '.##..#.', '..###..', '...#...', '..###..', '.#..##.', '#....##'],
    instagram: ['.#####.', '#....##', '#..#..#', '#.#.#.#', '#..#..#', '#.....#', '.#####.'],
    messenger: ['..###..', '.#...#.', '#....##', '#.#.#.#', '##.#..#', '.#...#.', '#.###..']
  };
  const glyphs = {
    globe: ['..###..', '.#.#.#.', '#..#..#', '#######', '#..#..#', '.#.#.#.', '..###..'],
    star: ['...#...', '...#...', '#######', '.#####.', '..###..', '.##.##.', '.#...#.'],
    heart: ['.##.##.', '#######', '#######', '.#####.', '..###..', '...#...', '.......'],
    mail: ['.......', '#######', '##...##', '#.#.#.#', '#..#..#', '#.....#', '#######'],
    code: ['..#.#..', '.#...#.', '#.....#', '.#...#.', '..#.#..', '.......', '.......'],
    home: ['...#...', '..###..', '.#...#.', '#.....#', '.#.#.#.', '.#.#.#.', '.#####.'],
    music: ['...####', '...#..#', '...#..#', '...#.##', '.###.##', '.###...', '.##....']
  };
  Object.assign(masks, glyphs);
  function validIcon(icon) {
    if (!icon || typeof icon !== 'object' || Array.isArray(icon) || Object.keys(icon).some(k => !['kind', 'value'].includes(k)) || typeof icon.value !== 'string') return false;
    if (icon.kind === 'glyph') return Object.hasOwn(glyphs, icon.value);
    if (icon.kind === 'favicon') return icon.value.length <= 256 * 1024 && /^data:image\/(?:png|jpeg|webp);base64,[a-zA-Z0-9+/]+={0,2}$/.test(icon.value);
    if (icon.kind === 'emoji') return icon.value.length <= 32 && [...new Intl.Segmenter('en', { granularity: 'grapheme' }).segment(icon.value)].length === 1 && /[\p{Extended_Pictographic}\p{Regional_Indicator}\u20e3]/u.test(icon.value);
    return false;
  }
  function paintIcon(container, panel) {
    const icon = validIcon(panel.icon) ? panel.icon : null;
    // the colour reaches symbol()'s SVG markup, so only a plain hex passes (settings validate saved ones too)
    panel = { ...panel, color: /^#[0-9a-f]{6}$/i.test(panel.color || '') ? panel.color : '' };
    container.replaceChildren();
    container.style.color = panel.color || '';
    if (!icon || icon.kind === 'glyph') {
      container.innerHTML = symbol(icon?.value || presetFor(panel.url), panel.color);
    } else if (icon.kind === 'favicon' && !panel.color) {
      const img = document.createElement('img'); img.src = icon.value; img.alt = ''; img.width = img.height = 22; container.append(img);
    } else if (icon.kind === 'emoji' && !panel.color) {
      const span = document.createElement('span'); span.className = 'panel-emoji'; span.textContent = icon.value; container.append(span);
    } else {
      const mark = document.createElement('span'); mark.className = 'panel-icon-mask';
      let image = icon.value;
      if (icon.kind === 'emoji') {
        const canvas = document.createElement('canvas'); canvas.width = canvas.height = 64;
        const ctx = canvas.getContext('2d'); ctx.font = '48px system-ui'; ctx.textAlign = 'center'; ctx.textBaseline = 'middle'; ctx.fillText(icon.value, 32, 34); image = canvas.toDataURL('image/png');
      }
      mark.style.maskImage = `url("${image}")`; mark.style.backgroundColor = panel.color; container.append(mark);
    }
  }
  const mix = (a, b, t) => '#' + [0, 2, 4].map(i => Math.round(parseInt(a.slice(i, i + 2), 16) * (1 - t) + parseInt(b.slice(i, i + 2), 16) * t).toString(16).padStart(2, '0')).join('');
  const ink = (id, x, y) => id === 'instagram' ? (y > 6 ? mix('e1306c', 'ffb347', (y - 6) / 7) : mix('833ab4', 'e1306c', y / 7))
    : id === 'messenger' ? mix('0084ff', 'a033ff', (x + y) / 26) : { whatsapp: '#25D366', linkedin: '#0A66C2', x: 'fg' }[id] || 'fg';
  const dots = id => masks[id].flatMap((row, y) => [...row].flatMap((c, x) => c === '#' ? [[x * 2 + 1, y * 2 + 1, ink(id, x * 2 + 1, y * 2 + 1)]] : []));
  const presets = [
    { id: 'whatsapp', name: 'WhatsApp', url: 'https://web.whatsapp.com/' },
    { id: 'linkedin', name: 'LinkedIn', url: 'https://www.linkedin.com/messaging/' },
    { id: 'x', name: 'X', url: 'https://x.com/' },
    { id: 'instagram', name: 'Instagram', url: 'https://www.instagram.com/' },
    { id: 'messenger', name: 'Messenger', url: 'https://www.messenger.com/' }
  ];
  let replacements = {};
  const setSymbols = symbols => { replacements = symbols || {}; };
  function symbol(id, tint) {
    const data = replacements[id] || (masks[id] ? dots(id) : null);
    return data ? '<svg viewBox="0 0 14 14" aria-hidden="true">' + data.map(([x, y, color]) =>
      `<circle cx="${x}" cy="${y}" r=".8" fill="${tint || (color.startsWith('#') ? color : 'var(--' + color + ')')}"/>`).join('') + '</svg>' : '<svg viewBox="0 0 14 14" aria-hidden="true"><use href="#g-panel"/></svg>';
  }
  const host = raw => { try { return new URL(raw).hostname.replace(/^www\./, ''); } catch { return ''; } };
  const added = (panels, url) => panels.some(p => host(p.url) === host(url));
  function render(container, panels, add, locked = false) {
    container.replaceChildren(...presets.map(p => {
      const button = document.createElement('button'), name = document.createElement('span');
      const exists = added(panels, p.url);
      button.type = 'button'; button.className = 'panel-preset'; button.disabled = locked || exists;
      button.setAttribute('aria-label', p.name + (exists ? ' · Added' : '')); button.title = exists ? 'Added' : p.name;
      button.dataset.url = p.url;
      button.innerHTML = symbol(p.id);
      name.textContent = p.name; button.append(name);
      if (exists) { const status = document.createElement('small'); status.textContent = 'Added'; button.append(status); }
      button.onclick = () => add({ name: p.name, url: p.url }, true);
      return button;
    }));
  }
  const presetFor = url => presets.find(p => host(p.url) === host(url))?.id;
  function addMasks(data) {
    if (!data || typeof data !== 'object' || Array.isArray(data)) return;
    for (const [id, rows] of Object.entries(data)) if (/^[a-z][a-z0-9-]{0,31}$/.test(id) && !Object.hasOwn(masks, id) && Array.isArray(rows) && rows.length === 7 && rows.every(r => typeof r === 'string' && /^[#.]{7}$/.test(r))) masks[id] = [...rows];
  }
  const api = { addMasks, glyphs, validIcon, paintIcon, presets, added, render, dots, symbol, setSymbols, presetFor };
  if (typeof module === 'object') module.exports = api; else window.epochPanelPresets = api;
})();
