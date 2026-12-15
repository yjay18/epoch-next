/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Epoch Browser visualizer artwork, adapted for the native Epoch Next page.
/* Paradox IV — Impossible clockwork. Macro horology photography, with a gimballed movement and a jeweled escapement. */
(() => {
  'use strict';
  const TAU = 2 * Math.PI;
  const { sin, cos, PI, abs, max, min, sqrt, hypot, atan2, exp, pow, floor } = Math;
  const clamp = (x, a = 0, b = 1) => (x < a ? a : x > b ? b : x);
  const mix = (a, b, x) => a + (b - a) * x;
  const ease = (x) => { x = clamp(x); return x * x * (3 - 2 * x); };
  const ease5 = (x) => { x = clamp(x); return x * x * x * (x * (x * 6 - 15) + 10); };

  const chapters = ['orrery', 'sapphire', 'winding', 'train', 'escapement', 'tourbillon', 'exploded', 'reassembly', 'odd-train', 'dial', 'moonphase', 'meridians', 'return'];

  // Watch editions (linear F0 / albedo tints):
  // [gold/primary metal, steel/secondary metal, blued steel, ruby/jewel, copper/pallet, dial guilloche, slate bg, lume]
  const editions = {
    epoch: {
      gold: [0.91, 0.63, 0.30],
      steel: [0.76, 0.79, 0.84],
      blue: [0.035, 0.115, 0.52],
      ruby: [0.68, 0.001, 0.032],
      copper: [0.94, 0.33, 0.10],
      dial: [0.85, 0.79, 0.68],
      ivory: [0.91, 0.86, 0.75],
      bg: [0.0026, 0.0043, 0.0084],
      lume: 0.0,
    },
    mono: {
      gold: [0.74, 0.77, 0.82],
      steel: [0.88, 0.90, 0.94],
      blue: [0.12, 0.14, 0.18],
      ruby: [0.018, 0.020, 0.028],
      copper: [0.34, 0.36, 0.40],
      dial: [0.78, 0.79, 0.82],
      ivory: [0.88, 0.88, 0.90],
      bg: [0.0045, 0.0052, 0.0072],
      lume: 0.0,
    },
    ember: {
      gold: [0.94, 0.46, 0.31],
      steel: [0.80, 0.70, 0.65],
      blue: [0.18, 0.055, 0.12],
      ruby: [0.68, 0.004, 0.007],
      copper: [0.94, 0.28, 0.09],
      dial: [0.82, 0.70, 0.60],
      ivory: [0.90, 0.83, 0.73],
      bg: [0.009, 0.005, 0.004],
      lume: 0.0,
    },
    ice: {
      gold: [0.78, 0.85, 0.95],
      steel: [0.90, 0.94, 1.00],
      blue: [0.03, 0.17, 0.64],
      ruby: [0.006, 0.065, 0.78],
      copper: [0.34, 0.58, 0.88],
      dial: [0.82, 0.87, 0.94],
      ivory: [0.89, 0.93, 0.98],
      bg: [0.004, 0.007, 0.014],
      lume: 0.0,
    },
    neon: {
      gold: [0.20, 0.22, 0.28],
      steel: [0.50, 0.56, 0.66],
      blue: [0.025, 0.36, 0.52],
      ruby: [0.02, 0.80, 0.48],
      copper: [0.90, 0.10, 0.48],
      dial: [0.10, 0.12, 0.17],
      ivory: [0.18, 0.21, 0.27],
      bg: [0.004, 0.003, 0.010],
      lume: 1.0,
    },
  };

  // Dimensions are world units. The renderer and drawing both consume these mounts.
  const MODULE = 0.063;
  const PRESSURE = 25 * PI / 180;
  const TEETH = [34, 24, 20, 17, 16, 15, 22];
  const CASE_R = 3.38;
  const DRAFT_SIZE = 4.94;
  const toothAngle = (n) => TAU / n;
  const pitchRadius = (n) => MODULE * n / 2;
  const involute = (a) => Math.tan(a) - a;
  const point = (r, a) => [r * cos(a), r * sin(a)];

  // True 25° involute flanks and standard addendum/dedendum, with cut backlash.
  // The maximum section of each wheel is both the rendered outline and the test polygon.
  function toothProfile(n) {
    const pitch = pitchRadius(n);
    const base = pitch * cos(PRESSURE);
    const tip = pitch + MODULE;
    const root = pitch - 1.28 * MODULE;
    const step = toothAngle(n);
    const flank = (r) => step * 0.224 + involute(PRESSURE) - involute(Math.acos(clamp(base / r, 0, 1)));
    const from = max(root, base);
    const one = [[root, -step * 0.5], [root, -step * 0.38]];
    if (from > root) one.push([root, -flank(from) - step * 0.01]);
    for (let k = 0; k <= 6; k++) {
      const r = mix(from, tip, k / 6);
      one.push([r, -flank(r)]);
    }
    one.push([tip, 0]);
    for (let k = 6; k >= 0; k--) {
      const r = mix(from, tip, k / 6);
      one.push([r, flank(r)]);
    }
    if (from > root) one.push([root, flank(from) + step * 0.01]);
    one.push([root, step * 0.38]);
    return Array.from({ length: n }, (_, i) => one.map(([r, a]) => point(r, i * step + a))).flat();
  }

  function clubProfile() {
    const n = 15, step = toothAngle(n);
    const pitch = pitchRadius(n), tip = pitch + MODULE;
    return Array.from({ length: n }, (_, i) => [
      [pitch - 0.072, -0.5], [pitch - 0.072, -0.31], [pitch - 0.02, -0.19],
      [tip - 0.008, -0.23], [tip, -0.15], [tip, 0.045],
      [tip - 0.016, 0.15], [pitch - 0.042, 0.08], [pitch - 0.072, 0.33],
    ].map(([r, a]) => point(r, (i + a) * step))).flat();
  }

  const profiles = new Map(TEETH.map((n) => [n, n === 15 ? clubProfile() : toothProfile(n)]));
  const boreFor = (n) => n >= 26 ? 0.097 : 0.077;

  function gearChain(first, counts, headings) {
    const chain = [];
    counts.forEach((n, i) => {
      const prev = chain[i - 1];
      if (!prev) {
        chain.push({ n, x: first[0], y: first[1], phase: first[2], sign: 1 });
        return;
      }
      const heading = headings[i - 1];
      const reach = pitchRadius(prev.n) + pitchRadius(n);
      // A tooth at the line of centers on one wheel faces a gap on the other.
      const offset = (heading - prev.phase) / toothAngle(prev.n);
      chain.push({
        n, x: prev.x + reach * cos(heading), y: prev.y + reach * sin(heading),
        phase: heading + PI - (0.5 - offset) * toothAngle(n), sign: -prev.sign,
      });
    });
    return chain;
  }

  const train = gearChain([-1.69, 0.83, 0.3], [34, 24, 20, 17, 16], [0.46, -0.83, -2.13, -2.66]);
  const cageCenter = [1.73, -1.16];
  const escapeCenter = [-0.29, -0.025];
  const escapeWheel = { n: 15, x: escapeCenter[0], y: escapeCenter[1], phase: 0.15, sign: -1 };
  const cageBalance = [0.29, 0.14];
  const orbitCenter = train[3];
  const orbitRadii = [1.06, 1.78, 2.45];
  const bridgeAnchors = [[-2.57, -0.13], [-0.91, 2.42], [2.28, 1.27], [0.27, -2.42], [-1.60, -1.96]];
  const dialMarks = Array.from({ length: 60 }, (_, i) => {
    const a = i * TAU / 60;
    const [x, y] = point(i % 5 === 0 ? 2.74 : 2.88, a);
    return { a, x, y };
  });

  // The hero view closes the projected pentagon. Three wheels share the lower
  // train and two share the upper train, so only adjacent wheels on one deck mesh.
  const oddY = 9.0, oddN = 22;
  const oddRadius = pitchRadius(oddN) / sin(PI / 5);
  const oddSites = Array.from({ length: 5 }, (_, i) => point(oddRadius, PI / 2 + i * TAU / 5));
  function oddChain(indices, phase) {
    const first = oddSites[indices[0]];
    const headings = indices.slice(1).map((i) => {
      const [x0, y0] = oddSites[i - 1], [x, y] = oddSites[i];
      return atan2(y - y0, x - x0);
    });
    return gearChain([first[0], oddY + first[1], phase], indices.map(() => oddN), headings);
  }
  const oddTrain = oddChain([0, 1, 2], 0);
  const oddRear = oddChain([3, 4], 0.18);

  function tickTravel(beat) {
    const beatNumber = floor(beat);
    return beatNumber + ease((beat - beatNumber) / 0.21);
  }
  const wheelAngle = (wheel, beat) => wheel.phase + wheel.sign * tickTravel(beat) * toothAngle(wheel.n);

  // Every part is emitted once in its physical layer. Positive layer coefficients move toward
  // the lens during an explosion. Traversing the dial and the side exhibits is camera motion.
  function movementLayout({ beat = 0, explode = 0, reveal = 1 } = {}) {
    const parts = [];
    function part(id, shape, material, x, y, lo, hi, data = {}) {
      parts.push({ id, shape, material, x, y, lo, hi, ...data });
    }
    const washer = (id, material, x, y, lo, hi, r, ri = 0, data) =>
      part(id, ri ? 'ring' : 'disc', material, x, y, lo, hi, { r, ri, ...data });
    const stone = (id, material, x, y, lo, hi, r, flip = false) =>
      part(id, 'gem', material, x, y, lo, hi, { r, flip });
    const bar = (id, material, x, y, lo, hi, length, width, angle, data) =>
      part(id, 'bar', material, x, y, lo, hi, { length, width, angle, ...data });
    const strut = (id, material, x, y, endX, endY, lo, hi, width, from = 0, to = 0) => {
      const a = atan2(endY - y, endX - x);
      const length = hypot(endX - x, endY - y);
      const mid = (length + from - to) / 2;
      bar(id, material, x + mid * cos(a), y + mid * sin(a), lo, hi, length - from - to, width, a);
    };
    const wheel = (id, def, x, y, lo, hi, angle, material = 'gold') =>
      part(id, 'gear', material, x, y, lo, hi, { n: def.n, angle, r: pitchRadius(def.n) + MODULE, ri: boreFor(def.n) });

    const caseZ = -0.58 - explode * 0.73;
    const trainZ = -0.26 - explode * 0.15;
    const bridgeZ = -0.025 + explode * 0.34;
    const orbZ = 0.34 + explode * 0.60;
    const draftBeat = beat * ease((reveal - 0.25) / 0.63);
    const rear = -1.02 - 1.03 * explode;

    washer('mainplate', 'perlage', 0, 0, caseZ - 0.12, caseZ, 3.093);
    washer('caseband', 'steel', 0, 0, -0.85 - explode * 0.9, 0.027 - explode * 0.9, CASE_R, 3.232, { brush: 3 });
    washer('case-flange', 'gold', 0, 0, -0.20 - explode * 0.85, 0.054 - explode * 0.85, 3.227, 3.102);
    washer('case-fluting', 'chapter', 0, 0, 0.061 - explode * 0.85, 0.115 - explode * 0.85, 3.378, 3.068);

    train.forEach((g, i) => {
      const id = 'train-' + i;
      const [ax, ay] = bridgeAnchors[i];
      wheel(id, g, g.x, g.y, trainZ, trainZ + 0.125, wheelAngle(g, draftBeat), i === 1 ? 'copper' : 'gold');
      washer(id + '-arbor', 'steel', g.x, g.y, caseZ, bridgeZ + 0.19, 0.059);
      washer(id + '-pivot', 'geneva', g.x, g.y, bridgeZ, bridgeZ + 0.15, 0.245, 0.162);
      washer(id + '-chaton', 'gold', g.x, g.y, bridgeZ + 0.09, bridgeZ + 0.18, 0.156, 0.110);
      washer(id + '-bearing', 'ruby', g.x, g.y, bridgeZ + 0.103, bridgeZ + 0.186, 0.106, 0.064);
      washer(id + '-post', 'steel', ax, ay, caseZ, bridgeZ, 0.125);
      washer(id + '-bridge-end', 'geneva', ax, ay, bridgeZ, bridgeZ + 0.15, 0.19, 0.064);
      strut(id + '-cock', i % 2 ? 'glass' : 'geneva', g.x, g.y, ax, ay, bridgeZ + 0.01, bridgeZ + 0.135, 0.205, 0.246, 0.191);
      washer(id + '-screw', 'blue', ax, ay, bridgeZ + 0.151, bridgeZ + 0.208, 0.121, 0, { screw: true, angle: i * 0.7 });
    });

    const barrel = train[0];
    washer('barrel-back', 'steel', barrel.x, barrel.y, trainZ - 0.176, trainZ - 0.151, 0.746, 0.071);
    washer('barrel-drum', 'copper', barrel.x, barrel.y, trainZ - 0.150, trainZ - 0.011, 0.747, 0.655);
    part('mainspring', 'spring', 'blue', barrel.x, barrel.y, trainZ - 0.104, trainZ - 0.023, {
      r: 0.643, ri: 0.163, angle: -draftBeat * 0.12,
    });

    // A flying cage carries its neighboring escapement and oscillating balance around one arbor.
    const [cx, cy] = cageCenter;
    const cageZ = trainZ + 0.15;
    const cageA = draftBeat * TAU / 4;
    const cagePoint = ([x, y]) => [cx + x * cos(cageA) - y * sin(cageA), cy + x * sin(cageA) + y * cos(cageA)];
    const [ex, ey] = cagePoint(escapeCenter);
    const [bx, by] = cagePoint(cageBalance);
    washer('cage-bed', 'geneva', cx, cy, caseZ + 0.015, caseZ + 0.14, 0.96, 0.81);
    washer('cage-arbor', 'steel', cx, cy, caseZ, cageZ - 0.079, 0.096);
    washer('cage-floor', 'ruthenium', cx, cy, cageZ - 0.077, cageZ - 0.015, 0.82);
    washer('tourbillon-thrust', 'glass', cx, cy, cageZ + 0.316, cageZ + 0.372, 0.86, 0.757);
    washer('cage-upper', 'gold', cx, cy, cageZ + 0.268, cageZ + 0.31, 0.855, 0.746);
    wheel('escape-wheel', escapeWheel, ex, ey, cageZ + 0.027, cageZ + 0.105, cageA + wheelAngle(escapeWheel, draftBeat), 'copper');
    washer('escape-arbor', 'steel', ex, ey, cageZ - 0.015, cageZ + 0.167, 0.052);
    washer('balance-arbor', 'steel', bx, by, cageZ - 0.015, cageZ + 0.25, 0.059);
    const balanceA = cageA + 1.08 * sin(draftBeat * PI);
    washer('balance-rim', 'gold', bx, by, cageZ + 0.147, cageZ + 0.217, 0.42, 0.322);
    washer('balance-collet', 'blue', bx, by, cageZ + 0.147, cageZ + 0.217, 0.122, 0.067);
    for (let i = 0; i < 3; i++) {
      const a = balanceA + i * TAU / 3;
      const [dx, dy] = point(0.221, a);
      bar('balance-spoke-' + i, 'gold', bx + dx, by + dy, cageZ + 0.149, cageZ + 0.210, 0.192, 0.048, a);
      const [nx, ny] = point(0.372, a + PI / 3);
      washer('balance-weight-' + i, 'blue', bx + nx, by + ny, cageZ + 0.218, cageZ + 0.248, 0.041, 0, { screw: true });
    }
    part('hairspring', 'spring', 'blue', bx, by, cageZ + 0.253, cageZ + 0.275, { r: 0.29, ri: 0.076, angle: balanceA });
    const [px, py] = cagePoint([-0.04, -0.52]);
    const forkA = cageA + PI * 0.07 + 0.23 * sin(PI * draftBeat);
    bar('pallet-fork', 'steel', px, py, cageZ + 0.11, cageZ + 0.155, 0.32, 0.082, forkA);
    for (const [i, offset] of [-0.115, 0.115].entries()) {
      stone('pallet-stone-' + i, 'ruby', px + offset * cos(forkA), py + offset * sin(forkA), cageZ + 0.156, cageZ + 0.202, 0.042);
    }
    for (let i = 0; i < 3; i++) {
      const a = i * TAU / 3 + 0.21 + cageA;
      const [x, y] = point(0.789, a);
      washer('cage-column-' + i, 'steel', cx + x, cy + y, cageZ - 0.014, cageZ + 0.265, 0.033);
      washer('cage-screw-' + i, 'blue', cx + x, cy + y, cageZ + 0.373, cageZ + 0.42, 0.049, 0, { screw: true });
    }

    // Concentric cannon tubes and rotating planet carriers at three different heights.
    const [ox, oy] = [orbitCenter.x, orbitCenter.y];
    orbitRadii.forEach((r, i) => {
      const z = orbZ + i * 0.305 + explode * i * 0.32;
      const angle = 0.35 + i * 2.13 + draftBeat * [0.082, -0.052, 0.036][i];
      const sleeve = 0.153 - i * 0.043;
      washer('orrery-sleeve-' + i, i === 1 ? 'steel' : 'gold', ox, oy, bridgeZ + 0.194, z + 0.053, sleeve, sleeve - 0.034);
      washer('orrery-track-' + i, i === 2 ? 'chapter' : 'gold', ox, oy, z + 0.018, z + 0.056, r, r - (i === 2 ? 0.083 : 0.036));
      const [x, y] = point(r - 0.15, angle);
      strut('orrery-arm-' + i, i === 1 ? 'steel' : 'gold', ox, oy, ox + x, oy + y, z - 0.032, z + 0.014, 0.08, sleeve + 0.002, 0);
      washer('planet-seat-' + i, 'gold', ox + x, oy + y, z + 0.058, z + 0.075, 0.116);
      stone('planet-' + i, ['ivory', 'aventurine', 'ruby'][i], ox + x, oy + y, z + 0.075, z + 0.22, 0.094);
    });
    stone('orrery-sun', 'ruby', ox, oy, orbZ + 0.674 + explode * 0.64, orbZ + 0.827 + explode * 0.64, 0.121);

    // Three nested spherical envelopes let the meridians turn on independent axes.
    // The graduation plates and their rivets share the orientation of the middle meridian.
    const gimbalZ = 0.07 + 0.12 * explode;
    const spread = 1 + 0.17 * explode;
    const swing = ease((reveal - 0.59) / 0.41);
    const mounts = [
      rot3(swing * (0.60 + 0.16 * sin(draftBeat * 0.045)), swing * (-0.42 + 0.21 * sin(draftBeat * 0.023)), 0.34),
      rot3(swing * (-0.47 + 0.27 * sin(draftBeat * 0.053)), swing * (0.32 + 0.19 * cos(draftBeat * 0.039)), -0.18 + draftBeat * 0.021),
      rot3(swing * (0.13 + 0.38 * cos(draftBeat * 0.034)), swing * (-0.31 + 0.23 * sin(draftBeat * 0.050)), -0.38),
    ];
    const meridian = (id, shape, material, mount, r, ri, base, top, data = {}) => {
      part(id, shape, material, 0, 0, base, top, { r: r * spread, ri: ri * spread, gimbal: mount,
        rotation: mounts[mount], originZ: gimbalZ, ...data });
    };
    meridian('meridian-inner', 'ring', 'polished', 0, 3.92, 3.64, -0.083, 0.083);
    meridian('meridian-inner-inlay', 'ring', 'steel', 0, 3.675, 3.64, 0.085, 0.107);
    meridian('meridian-equator', 'ring', 'polished', 1, 4.19, 4.02, -0.084, 0.085);
    for (const [i, angle] of [0, PI].entries()) {
      meridian('meridian-scale-rim-' + i, 'arc', 'polished', 1, 4.52, 4.195, -0.040, 0.065, { angle });
      meridian('meridian-ivory-' + i, 'arc', 'ivoryArc', 1, 4.485, 4.211, 0.068, 0.105, { angle });
    }
    for (const [i, angle] of [1.32, 2.69, 4.44, 5.87].entries()) {
      meridian('meridian-chaton-' + i, 'ring', 'polished', 0, 0.128, 0.092, 0.114, 0.191, { angle, offset: 3.79 * spread });
      meridian('meridian-ruby-' + i, 'gem', 'ruby', 0, 0.089, 0, 0.115, 0.228, { angle, offset: 3.79 * spread });
    }
    meridian('meridian-outer', 'ring', 'polished', 2, 4.80, 4.57, -0.102, 0.102);
    meridian('meridian-outer-flute', 'ring', 'chapter', 2, 4.79, 4.725, 0.105, 0.128);
    washer('sapphire-crystal', 'crystal', 0, 0, 1.193 + 1.30 * explode, 1.229 + 1.30 * explode, 3.06);

    // Reverse face. Front and back geometry keep independent, non-overlapping axial envelopes.
    washer('dial-face', 'dial', 0, 0, rear - 0.10, rear + 0.012, 3.040, 0, { flip: true });
    washer('dial-bezel', 'gold', 0, 0, rear - 0.23, rear + 0.038, 3.348, 3.076);
    washer('dial-minute-track', 'chapter', 0, 0, rear - 0.151, rear - 0.102, 3.065, 2.99, { flip: true });
    for (const [i, mark] of dialMarks.entries()) {
      const major = i % 5 === 0;
      bar('index-' + i, major ? 'gold' : 'steel', mark.x, mark.y, rear - 0.153, rear - 0.103,
        major ? 0.235 : 0.073, major ? 0.083 : 0.029, mark.a);
    }
    for (const x of [-1.36, 1.36]) {
      washer('register-' + x, 'ivory', x, 0.45, rear - 0.167, rear - 0.103, 0.61, 0, { flip: true });
      washer('register-rim-' + x, 'blue', x, 0.45, rear - 0.191, rear - 0.104, 0.642, 0.615);
      bar('register-hand-' + x, 'blue', x, 0.45, rear - 0.220, rear - 0.172, 0.71, 0.048, draftBeat * x * 0.09);
    }
    washer('moon-bezel', 'gold', 0, -1.44, rear - 0.192, rear - 0.105, 0.783, 0.735);
    washer('moonphase', 'moon', 0, -1.44, rear - 0.167, rear - 0.104, 0.73, 0, { flip: true, angle: draftBeat * 0.022 });
    for (let i = 0; i < 3; i++) {
      const angle = -draftBeat * [0.005, 0.06, 0.29][i] + [1.91, -0.53, 0.16][i];
      const length = [1.67, 2.42, 2.68][i];
      const [x, y] = point(length * 0.42, angle);
      const z = rear - 0.27 - i * 0.057;
      bar('hand-' + i, i === 2 ? 'gold' : 'blue', x, y, z - 0.036, z, length, [0.102, 0.075, 0.035][i], angle);
    }
    stone('dial-hand-cap', 'ruby', 0, 0, rear - 0.522, rear - 0.434, 0.128, true);

    // Two separately driven decks form the impossible gear loop from the designated angle.
    washer('odd-base', 'perlage', 0, oddY, -0.91, -0.77, 2.38);
    washer('odd-frame', 'chapter', 0, oddY, -0.72, -0.59, 2.49, 2.39);
    const oddBridgeZ = -0.268 + explode * 0.42;
    for (const [i, wheel] of oddRear.entries()) {
      const heading = atan2(wheel.y - oddY, wheel.x);
      const [x, y] = point(2.16, heading);
      washer('odd-stepped-pillar-' + i, 'steel', x, oddY + y, -0.77, oddBridgeZ, 0.093);
      strut('odd-deck-cock-' + i, 'glass', x, oddY + y, wheel.x, wheel.y,
        oddBridgeZ, oddBridgeZ + 0.075, 0.162, 0, 0.095);
      washer('odd-deck-end-' + i, 'steel', wheel.x, wheel.y, oddBridgeZ, oddBridgeZ + 0.075, 0.095);
    }
    for (const [deck, group] of [[0, oddTrain], [1, oddRear]]) {
      const z = -0.47 + deck * 0.56 + explode * deck * 0.42;
      group.forEach((g, i) => {
        const id = 'odd-' + deck + '-' + i;
        wheel(id, g, g.x, g.y, z, z + 0.132, wheelAngle(g, draftBeat), deck === 0 ? 'gold' : 'steel');
        washer(id + '-arbor', 'blue', g.x, g.y, deck ? oddBridgeZ + 0.076 : -0.77, z + 0.22, 0.047);
        washer(id + '-chaton', 'gold', g.x, g.y, z + 0.145, z + 0.219, 0.128, 0.071);
        washer(id + '-jewel', 'ruby', g.x, g.y, z + 0.150, z + 0.214, 0.067, 0.052);
      });
    }

    return { parts };
  }

  // The drafting plate reads the very same front-face footprints as the renderer.
  // The outlines deliberately omit buried hardware and retain fine compass pitch circles.
  function patentStudy(beat = 0) {
    const { parts } = movementLayout({ beat, reveal: 0 });
    return parts.filter((p) => p.id === 'case-fluting' || p.id === 'meridian-inner' || p.id === 'meridian-outer' || p.shape === 'gear' && p.y < 4 ||
      /^(orrery-track|orrery-arm|planet-seat|cage-upper|train-\d-(pivot|cock|bridge-end))/.test(p.id));
  }

  const INSTANCE_VS = `
    layout(location=0) in vec3 aPos;
    layout(location=1) in vec3 aNorm;
    layout(location=2) in vec2 aAttr;
    layout(location=3) in mat3 aRot;
    layout(location=6) in vec3 aCenter;
    layout(location=7) in vec3 aScale;
    layout(location=8) in vec3 aColor;
    layout(location=9) in vec3 aMaterial;
    vec3 profilePosition() {
      vec3 p = aPos;
      if (aMaterial.z >= 0.0) {
        float r = length(p.xy);
        p.xy *= mix(aMaterial.z, 1.0, clamp((r - 0.5) * 2.0, 0.0, 1.0)) / max(r, 1e-4);
      }
      return p;
    }`;
  const SHADOW_VS = `#version 300 es
    ${INSTANCE_VS}
    uniform mat4 uLightVP;
    void main() {
      gl_Position = uLightVP * vec4(aCenter + aRot * (profilePosition() * aScale), 1.0);
    }`;
  const SHADOW_FS = `#version 300 es
    precision highp float;
    void main() {}`;
  const SCENE_VS = `#version 300 es
    ${INSTANCE_VS}
    uniform mat4 uVP, uLightVP;
    uniform vec3 uCamPos, uCamFwd;
    out vec3 vLocal, vWorld, vNorm;
    out vec4 vShadow;
    out float vBevel, vAO, vViewZ;
    flat out mat3 uRot;
    flat out vec3 uColor;
    flat out vec2 vMaterial;
    void main() {
      vLocal = profilePosition();
      vec3 w = aCenter + aRot * (vLocal * aScale);
      vWorld = w;
      vec3 invS = 1.0 / max(abs(aScale), vec3(1e-4));
      vNorm = aRot * (aNorm * mix(invS, vec3(1.0), aAttr.x));
      vBevel = aAttr.x;
      vAO = aAttr.y;
      vViewZ = dot(w - uCamPos, uCamFwd);
      vShadow = uLightVP * vec4(w, 1.0);
      uRot = aRot;
      uColor = aColor;
      vMaterial = aMaterial.xy;
      gl_Position = uVP * vec4(w, 1.0);
    }`;

  const SCENE_FS = `#version 300 es
    precision highp float;
    precision highp sampler2DShadow;
    in vec3 vLocal, vWorld, vNorm;
    in vec4 vShadow;
    in float vBevel, vAO, vViewZ;
    out vec4 pixel;

    uniform sampler2DShadow uShadowMap;
    uniform vec2 uShadowTexel;
    uniform int uShadowPcf;
    flat in mat3 uRot;
    flat in vec3 uColor;
    flat in vec2 vMaterial;
    #define uMat vMaterial.x
    #define uBrush vMaterial.y
    uniform vec3 uCamPos, uAccent, uKeyDir;
    uniform float uCamDist, uKick, uSnare, uBreakAmt, uDim, uLume, uTime;
    uniform vec3 uSpotCenter;
    uniform float uSpotRadius;

    // Analytic soft-edged rectangular studio softbox in reflection space
    float rectLight(vec3 R, vec3 center, vec3 upHint, vec2 halfSize, float rough) {
      vec3 L = normalize(center);
      float d = dot(R, L);
      if (d < -0.25) return 0.0;
      vec3 right = normalize(cross(upHint, L));
      vec3 up = cross(L, right);
      vec2 p = vec2(dot(R, right), dot(R, up)) / max(d + 0.35, 0.25);
      vec2 s = halfSize + vec2(rough * 0.55);
      vec2 q = abs(p) - s;
      float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0);
      float edge = 0.045 + rough * 0.52;
      float mask = 1.0 - smoothstep(-edge * 0.45, edge, dist);
      // Energy-preserving falloff when blurred
      float norm = (halfSize.x * halfSize.y) / max((halfSize.x + rough * 0.42) * (halfSize.y + rough * 0.42), 0.008);
      return mask * mix(1.0, norm, 0.62) * smoothstep(-0.15, 0.35, d);
    }

    // Real dark-field luxury horology studio light tent:
    // Dark black flag directly behind camera (so flat front metal stays rich dark antique gold!),
    // flanked by off-axis softboxes & narrow strip lights that carve long anisotropic sheens
    // and razor-bright 45-degree chamfer lines!
    vec3 studioEnv(vec3 R, float rough) {
      // Deep obsidian studio surround with subtle warm dark-bronze floor bounce
      vec3 env = mix(vec3(0.011, 0.009, 0.007), vec3(0.007, 0.009, 0.014), clamp(R.y * 0.5 + 0.5, 0.0, 1.0));
      // Main overhead-left warm rectangular softbox (angled off-axis for high dark/gold contrast!)
      float keyBox = rectLight(R, vec3(-0.63, 0.68, 0.37), vec3(0.0, 1.0, 0.0), vec2(0.32, 0.14), rough);
      env += vec3(3.30, 2.64, 1.83) * keyBox;
      // Right vertical razor-crisp strip light (long bright golden-white rim streak on rings & bevels)
      float rightStrip = rectLight(R, vec3(0.82, 0.10, 0.47), vec3(0.0, 1.0, 0.0), vec2(0.068, 0.48), rough);
      env += vec3(1.06, 1.79, 3.48) * rightStrip;
      // Lower-left warm champagne kicker (illuminates lower armillary arcs & inner central gears)
      float lowKick = rectLight(R, vec3(-0.74, -0.58, 0.34), vec3(0.0, 1.0, 0.0), vec2(0.24, 0.10), rough);
      env += vec3(1.85, 1.38, 0.82) * lowKick;
      // Lower-right subtle warm counter-strip (sculpts bottom-right ring bevels)
      float lowRight = rectLight(R, vec3(0.58, -0.70, 0.42), vec3(0.0, 1.0, 0.0), vec2(0.18, 0.08), rough);
      env += vec3(1.45, 1.15, 0.76) * lowRight;
      // Overhead-back hair/edge strip light (blazing thin top chamfers)
      float topStrip = rectLight(R, vec3(0.06, 0.93, -0.28), vec3(0.0, 0.0, 1.0), vec2(0.42, 0.065), rough);
      env += vec3(2.65, 2.25, 1.80) * topStrip;
      // Tight off-axis pinpoint studio highlight (diamond glint on cabochon domes & chamfers)
      float pin = rectLight(R, vec3(-0.42, 0.56, 0.71), vec3(0.0, 1.0, 0.0), vec2(0.032, 0.032), rough * 0.55);
      env += vec3(3.8, 3.55, 3.15) * pin;
      return env;
    }

    // GGX specular microfacet distribution
    float ggxD(float NoH, float a) {
      float a2 = a * a;
      float d = NoH * NoH * (a2 - 1.0) + 1.0;
      return a2 / (3.14159265 * d * d + 1e-5);
    }

    float evalShadow(vec3 N) {
      if (uShadowPcf <= 0) return 1.0;
      vec3 sc = vShadow.xyz / vShadow.w * 0.5 + 0.5;
      if (sc.x <= 0.01 || sc.x >= 0.99 || sc.y <= 0.01 || sc.y >= 0.99 || sc.z >= 0.995) return 1.0;
      float ndl = max(dot(N, uKeyDir), 0.0);
      sc.z -= 0.0014 + 0.0028 * (1.0 - ndl);
      if (uShadowPcf == 1) return texture(uShadowMap, sc);
      vec2 t = uShadowTexel * 1.35;
      return (texture(uShadowMap, vec3(sc.xy + vec2(-0.58, -1.10) * t, sc.z)) +
              texture(uShadowMap, vec3(sc.xy + vec2( 1.10, -0.58) * t, sc.z)) +
              texture(uShadowMap, vec3(sc.xy + vec2( 0.58,  1.10) * t, sc.z)) +
              texture(uShadowMap, vec3(sc.xy + vec2(-1.10,  0.58) * t, sc.z))) * 0.25;
    }

    float hash21(vec2 p) {
      p = fract(p * vec2(234.34, 435.345));
      p += dot(p, p + 34.23);
      return fract(p.x * p.y);
    }

    void main() {
      vec3 N = normalize(vNorm);
      vec3 V = normalize(uCamPos - vWorld);
      if (dot(N, V) < -0.15) N = -N;
      float NoV = max(dot(N, V), 0.005);
      float NoL = max(dot(N, uKeyDir), 0.0);
      float shadow = evalShadow(N);
      float depthNorm = clamp((vViewZ - (uCamDist - 3.6)) / 7.2, 0.02, 0.98);
      // Parts further back fall darker (studio macro light inverse-square falloff)
      float depthFalloff = clamp(1.16 - (vViewZ - (uCamDist - 1.3)) * 0.145, 0.34, 1.18);

      // Break spotlight mask: intimate warm pool around ONE balance wheel, everything else deep dark
      float spotMask = 1.0;
      if (uBreakAmt > 0.001) {
        float dSpot = length(vWorld.xy - uSpotCenter.xy) / max(uSpotRadius, 0.2);
        float zSpot = smoothstep(1.6, 0.30, abs(vWorld.z - uSpotCenter.z));
        float pool = exp(-dSpot * dSpot * 2.25) * (0.30 + 0.70 * zSpot);
        spotMask = mix(1.0, 0.015 + 1.18 * pool, uBreakAmt);
      }

      // Perlage is laid down row by row with a rotating abrasive head. Overlapping
      // rosettes carry soft tangential highlights and fine concentric scoring.
      if (uMat > 8.5 && uMat < 9.5) {
        vec2 st = vWorld.xy * 3.95;
        vec3 h = normalize(V + uKeyDir);
        float finish = 0.16;
        float polish = 0.0;
        for (int i = 0; i <= 1; i++) {
          float row = floor(st.y) + float(i);
          float xx = st.x + mod(row, 2.0) * 0.5;
          for (int j = 0; j <= 1; j++) {
            vec2 uv = vec2(xx - floor(xx) - float(j), st.y - row);
            float r = length(uv);
            float grain = cos(r * 144.0 + 1.15 * sin(r * 41.0)) * exp(-pow(fwidth(r) * 80.0, 2.0));
            float edge = 1.0 - smoothstep(0.58, 0.695, r);
            vec3 relief = normalize(N + vec3(uv * (0.25 + grain * 0.16), 0.0));
            float lobe = pow(max(dot(h, relief), 0.0), 16.0);
            float brightRim = exp(-pow((r - 0.62) * 19.0, 2.0)) * grain * 0.22;
            finish = mix(finish, 0.21 + 0.26 * lobe + 0.14 * grain + brightRim, edge * 0.88);
            polish = mix(polish, lobe * (0.68 + grain * 0.32), edge * 0.79);
          }
        }
        vec3 base = vec3(0.044, 0.049, 0.055) + uColor * 0.028;
        vec3 col = base * (0.90 + finish * 1.18) + vec3(0.078, 0.067, 0.053) * polish;
        pixel = vec4(col * depthFalloff * (0.42 + 0.58 * shadow) * uDim * spotMask, depthNorm);
        return;
      }

      if (uMat > 9.5 && uMat < 10.5) {
        vec2 p = vLocal.xy;
        vec2 tile = p * 11.0, cell = floor(tile);
        float pointLight = hash21(cell);
        float star = step(0.68, pointLight) * smoothstep(0.105, 0.012, length(fract(tile) - vec2(pointLight, hash21(cell + 17.0))));
        vec3 enamel = vec3(0.007, 0.017, 0.042) + uColor * 0.078 + vec3(0.9, 0.70, 0.41) * star * 1.3;
        vec2 m = (p - vec2(0.0, 0.055)) / 0.61;
        float moon = 1.0 - smoothstep(0.981, 1.012, length(m));
        float phase = uTime * 0.13 + 0.75;
        float relief = sqrt(max(1.0 - dot(m, m), 0.0));
        float terminator = dot(vec2(m.x, relief), vec2(sin(phase), cos(phase)));
        float crescent = smoothstep(-0.085, 0.15, terminator);
        float sphere = clamp(dot(vec3(m, relief), vec3(-0.38, 0.42, 0.77)), 0.0, 1.0);
        float grain = hash21(floor(m * 132.0)) * 0.15;
        for (int k = 0; k < 8; k++) {
          float i = float(k) + 1.0;
          vec2 spot = (vec2(hash21(vec2(i, 2.0)), hash21(vec2(i, 9.0))) - 0.5) * 1.52;
          float d = length(m - spot);
          float radius = 0.032 + hash21(vec2(i, 7.0)) * 0.097;
          grain -= (1.0 - smoothstep(radius * 0.34, radius, d)) * (0.33 + 0.15 * hash21(vec2(i, 8.0)));
          grain += exp(-abs(d - radius * 0.89) * 130.0) * (0.05 + 0.07 * sphere);
        }
        vec3 maria = vec3(0.47, 0.40, 0.28) * (0.22 + 0.84 * sphere + grain);
        vec3 silver = mix(vec3(0.021, 0.028, 0.046) + maria * 0.24, maria, crescent);
        pixel = vec4(mix(enamel, silver, moon) * depthFalloff * uDim * spotMask, depthNorm);
        return;
      }

      if (uMat > 10.5 && uMat < 11.5) {
        float a = atan(vLocal.y, vLocal.x) / 6.2831853;
        float tally = abs(fract(a * 96.0 + 0.5) - 0.5);
        float tick = 1.0 - smoothstep(0.09, 0.09 + max(0.025, fwidth(a * 96.0)), tally);
        float r = length(vLocal.xy);
        float dial = smoothstep(0.91, 0.934, r) * (1.0 - smoothstep(0.97, 0.99, r));
        vec3 col = mix(vec3(0.030, 0.043, 0.057), uColor * 0.66 + 0.09, max(vBevel * 0.83, tick * dial));
        vec3 spec = studioEnv(reflect(-V, N), 0.16) * (0.13 + vBevel * 0.53);
        pixel = vec4((col * (0.45 + 0.55 * NoL) + spec) * uDim * depthFalloff * spotMask, depthNorm);
        return;
      }

      if (uMat > 11.5) {
        float rim = pow(1.0 - NoV, 3.1);
        vec3 refl = studioEnv(reflect(-V, N), 0.048);
        float reflection = dot(refl, vec3(0.28, 0.56, 0.16));
        float thinFilm = 0.5 + 0.5 * sin(NoV * 27.0 + vLocal.x * 2.0);
        vec3 film = mix(vec3(0.21, 0.39, 0.82), vec3(0.51, 0.27, 0.68), thinFilm);
        pixel = vec4(film * (0.18 + reflection) + refl * 0.24,
          clamp(vBevel * 0.21 + rim * 0.26 + reflection * (0.075 + uBrush * 0.215), 0.0, 0.34));
        return;
      }

      // Smoked sapphire bridges.
      if (uMat > 3.5 && uMat < 4.5) {
        vec3 R = reflect(-V, N);
        float fres = pow(1.0 - NoV, 4.2);
        vec3 envSharp = studioEnv(R, mix(0.14, 0.042, fres));
        vec3 envSoft = envSharp * vec3(0.52, 0.70, 1.00);
        // Deep smoky charcoal-bronze crystal (gears & hairspring clearly visible through!)
        vec3 body = uColor * 0.022 + vec3(0.010, 0.012, 0.016);
        vec3 refl = mix(envSoft * 0.09, envSharp * 0.28, fres) + vBevel * envSharp * 0.22;
        // Smooth razor-thin champagne-silver bevel rim (no shadow-map aliasing on thin crystal bevel!)
        vec3 edgeRim = mix(vec3(0.36, 0.40, 0.48), uAccent, 0.40) * (fres * 0.16 + vBevel * 0.13);
        vec3 col = (body + refl + edgeRim) * depthFalloff * uDim * spotMask;
          float alpha = clamp(0.45 + fres * 0.34 + vBevel * 0.12, 0.40, 0.78);
        pixel = vec4(col, alpha);
        return;
      }

      // -------------------------------- Material 3: Glossy Pigeon-Blood Ruby / Gemstone Cabochon
      if (uMat > 2.5 && uMat < 3.5) {
        vec3 R = reflect(-V, N);
        float fres = 0.065 + 0.935 * pow(1.0 - NoV, 5.0);
        // Tiny razor-sharp white diamond specular glint on smooth polished dome
        vec3 surfRefl = studioEnv(R, 0.018) * fres * 0.40;
        vec3 H = normalize(V + uKeyDir);
        float specDot = min(ggxD(max(dot(N, H), 0.0), 0.022) * 0.12, 3.2) * shadow;
        // Deep pigeon-blood translucent ruby: dark wine-burgundy perimeter + glowing crimson internal caustic!
        vec3 refractDir = refract(-V, N, 0.56);
        float caustic = pow(max(dot(refractDir, -uKeyDir), 0.0), 5.6);
        float domeDepth = pow(clamp(NoV, 0.0, 1.0), 1.75);
        vec3 deepCore = uColor * (0.032 + 0.095 * domeDepth);
        vec3 innerFire = uColor * (0.055 + 0.85 * caustic) * (0.52 + 0.48 * shadow) * (0.28 + 0.72 * domeDepth);
        innerFire += uColor * (uKick * 0.34 + uLume * 0.95) * (0.40 + 0.60 * domeDepth);
        vec3 col = (deepCore + innerFire + surfRefl + vec3(1.0, 0.96, 0.95) * specDot) * depthFalloff * uDim * spotMask;
          pixel = vec4(col, depthNorm);
        return;
      }

      // -------------------------------- Material 5: Ivory Graduated Arc / Sub-Dial / Enamel Cover
      if (uMat > 4.5 && uMat < 5.5) {
        float r = length(vLocal.xy);
        float ang = atan(vLocal.y, vLocal.x);
        // Analytic radial graduations on the front face (z > 0, not bevel)
        float ink = 0.0;
        if (vLocal.z > 0.0 && vBevel < 0.5) {
          if (uBrush < 0.5) {
            float span = 1.01;
            float u = (ang + span) / (2.0 * span);
            if (u > 0.015 && u < 0.985) {
              float Nticks = 100.0;
              float idx = u * Nticks;
              float nearest = floor(idx + 0.5);
              float distA = abs(idx - nearest);
              float fw = max(fwidth(idx), 0.012);
              bool isMajor = mod(nearest + 0.1, 10.0) < 0.5;
              bool isMed = mod(nearest + 0.1, 5.0) < 0.5;
              float tickW = isMajor ? 0.145 : isMed ? 0.105 : 0.075;
              float lineMask = 1.0 - smoothstep(tickW - fw * 0.55, tickW + fw * 0.75, distA);
              // Crisp dark graduations radiating outward from inner arc radius (r=0.736)
              float tickLen = isMajor ? 0.038 : isMed ? 0.026 : 0.015;
              float rInner = 0.951;
              float radMask = smoothstep(rInner - 0.0035, rInner + 0.0035, r) *
                              (1.0 - smoothstep(rInner + tickLen - 0.0035, rInner + tickLen + 0.0035, r));
              float track = 1.0 - smoothstep(0.0022, 0.0052, abs(r - rInner));
              ink = max(lineMask * radMask, track * 0.72);
            }
          } else if (uBrush < 1.5) {
            // Full 360-degree crisp sub-dial track (24 radial ticks)
            float idx = (ang / 6.2831853 + 0.5) * 24.0;
            float nearest = floor(idx + 0.5);
            float distA = abs(idx - nearest);
            float fw = max(fwidth(idx), 0.02);
            bool isMajor = mod(nearest + 0.1, 6.0) < 0.5;
            float tickW = isMajor ? 0.11 : 0.065;
            float lineMask = 1.0 - smoothstep(tickW - fw * 0.5, tickW + fw * 0.7, distA);
            float rIn = isMajor ? 0.68 : 0.77;
            float radMask = smoothstep(rIn - 0.01, rIn + 0.01, r) * (1.0 - smoothstep(0.91, 0.93, r));
            float ringTrack = 1.0 - smoothstep(0.008, 0.020, abs(r - 0.92));
            ink = max(lineMask * radMask, ringTrack * 0.65);
          }
        }
        vec3 baseCol = mix(uColor, uLume > 0.5 ? uAccent * 1.4 : vec3(0.028, 0.024, 0.022), ink);
        vec3 R = reflect(-V, N);
        float fres = 0.04 + 0.96 * pow(1.0 - NoV, 5.0);
        float diff = 0.16 + 0.84 * NoL * (0.28 + 0.72 * shadow);
        vec3 spec = studioEnv(R, mix(0.28, 0.08, vBevel)) * fres * (0.35 + 0.65 * shadow);
        vec3 col = (baseCol * diff * 0.70 * vAO + spec * 0.34) * depthFalloff * uDim * spotMask;
        if (uLume > 0.5 && ink > 0.3) col += uAccent * ink * 0.55 * uDim;
          pixel = vec4(col, depthNorm);
        return;
      }

      // -------------------------------- Material 6: Engine-Turned Guilloché Enamel Dial
      if (uMat > 5.5 && uMat < 6.5) {
        float r = length(vLocal.xy);
        float ang = atan(vLocal.y, vLocal.x);
        // Museum-grade silky Breguet flinqué / rose-engine guilloché (fine radial flutes + subtle concentric waves)
        float inCenter = 1.0 - smoothstep(0.71, 0.735, r);
        float radialWave = sin(ang * 72.0 + sin(r * 31.0) * 1.36);
        float fineRing = sin(r * 280.0);
        float fwA = clamp(fwidth(ang) * 90.0, 0.0, 4.0);
        float fwR = clamp(fwidth(r) * 240.0, 0.0, 4.0);
        float aaA = exp(-0.5 * fwA * fwA);
        float aaR = exp(-0.5 * fwR * fwR);
        vec3 T = normalize(uRot * vec3(-vLocal.y, vLocal.x, 1e-4));
        vec3 B = normalize(cross(N, T));
        // Delicate rose-engine normal relief (silky satin luster without coarse polka dots!)
        N = normalize(N + (T * cos(ang * 96.0 + sin(r * 26.0) * 0.65) * 0.052 * aaA + B * cos(r * 280.0) * 0.026 * aaR) * inCenter);
        N = normalize(N + T * sin(ang * 120.0) * 0.024 * (1.0 - inCenter) * aaA);

        // Analytic chapter ring (r in [0.74, 0.94]): railway minute track + 12 bold applied gold batons
        float ink = 0.0;
        if (vLocal.z > 0.0 && vBevel < 0.5) {
          float rail1 = 1.0 - smoothstep(0.0028, 0.0065, abs(r - 0.925));
          float rail2 = 1.0 - smoothstep(0.0028, 0.0065, abs(r - 0.875));
          float railInner = 1.0 - smoothstep(0.0028, 0.0065, abs(r - 0.735));
          float mIdx = (ang / 6.2831853 + 0.5) * 60.0;
          float mDist = abs(mIdx - floor(mIdx + 0.5));
          float fwM = max(fwidth(mIdx), 0.015);
          float mTick = (1.0 - smoothstep(0.08 - fwM, 0.08 + fwM, mDist)) *
                        smoothstep(0.872, 0.878, r) * (1.0 - smoothstep(0.922, 0.928, r));
          ink = max(max(rail1, rail2), max(mTick, railInner * 0.75));
        }

        vec3 R = reflect(-V, N);
        float NoL2 = max(dot(N, uKeyDir), 0.0);
        float fres = 0.05 + 0.95 * pow(1.0 - max(dot(N, V), 0.01), 5.0);
        vec3 baseCol = uColor * (0.96 + 0.052 * radialWave * inCenter * aaA + 0.032 * fineRing * inCenter * aaR);
        baseCol = mix(baseCol, uLume > 0.5 ? vec3(0.45, 0.55, 0.65) : vec3(0.045, 0.055, 0.085), ink * 0.88);
        vec3 envG = studioEnv(R, 0.24);
        vec3 enamel = baseCol * (0.18 + 0.74 * NoL2 * (0.24 + 0.76 * shadow)) * 0.68 +
                      mix(vec3(0.20), baseCol, 0.65) * envG * (0.18 + 0.34 * fres) * (0.35 + 0.65 * shadow);
        vec3 col = enamel * vAO * depthFalloff * uDim * spotMask;
        pixel = vec4(col, depthNorm);
        return;
      }

      // -------------------------------- Material 7: Aventurine Moon-Phase Disc
      if (uMat > 6.5 && uMat < 7.5) {
        vec2 p = vLocal.xy;
        vec3 R = reflect(-V, N);
        float fres = 0.06 + 0.94 * pow(1.0 - NoV, 5.0);
        vec3 sky = (vec3(0.014, 0.036, 0.145) + uColor * 0.36) * (0.65 + 0.40 * NoL);
        vec2 gUv = p * 9.5;
        vec2 cid = floor(gUv);
        vec2 fl = fract(gUv) - 0.5;
        float rnd = hash21(cid);
        vec2 sp = vec2(hash21(cid + 7.1), hash21(cid + 19.3)) - 0.5;
        float sd = length(fl - sp * 0.62);
        float star = step(0.36, rnd) * smoothstep(0.11, 0.018, sd) * (0.75 + 0.55 * sin(uTime * 2.5 + rnd * 30.0));
        vec3 col = sky + uAccent * star * 2.4;
        col += studioEnv(R, 0.045) * fres * 0.52;
        col *= depthFalloff * uDim * spotMask;
          pixel = vec4(col, depthNorm);
        return;
      }

      // -------------------------------- Materials 0, 1, 2, 8: Brushed & Chamfered Conductors
      vec3 Tlocal;
      float grainCoord;
      float grainFreq;
      float stripeMod = 0.0;
      if (uBrush > 0.5 && uBrush < 1.5) {
        // Straight Côtes de Genève (Geneva stripes) on bridges & cocks
        Tlocal = vec3(0.0, 1.0, 0.0);
        grainCoord = vLocal.x;
        grainFreq = 460.0;
        float stripe = fract(vLocal.x * 7.0 + vLocal.y * 0.06 + 0.5);
        stripeMod = (stripe - 0.5) * 0.39;
        grainCoord += sin(vLocal.y * 12.0) * 0.016;
      } else {
        // Ultra-fine silky circular satin brushing around Z axis (matches luxury watch rings & wheels!)
        float rad = length(vLocal.xy);
        Tlocal = rad > 1e-4 ? vec3(-vLocal.y / rad, vLocal.x / rad, 0.0) : vec3(1.0, 0.0, 0.0);
        grainCoord = rad;
        grainFreq = 760.0;
      }

      vec3 Tw = uRot * Tlocal;
      vec3 T = Tw - N * dot(Tw, N);
      float tLen = length(T);
      T = tLen > 1e-4 ? T / tLen : normalize(cross(N, abs(N.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0)));
      vec3 B = normalize(cross(N, T));

      // Shimmer-free silky micro-lathed satin hairlines (analytic fwidth AA!)
      float fw = fwidth(grainCoord);
      float aa1 = exp(-pow(fw * grainFreq * 0.62, 2.0));
      float aa2 = exp(-pow(fw * grainFreq * 1.48, 2.0));
      float groove = sin(grainCoord * grainFreq) * aa1 * 0.58 +
                     sin(grainCoord * grainFreq * 1.93 + 1.7) * aa2 * 0.42;
      float brushMask = 1.0 - vBevel;

      vec3 Nsurf = normalize(N + B * (groove * 0.068 + stripeMod) * brushMask);
      float NoVs = max(dot(Nsurf, V), 0.005);

      float darkSteel = step(4.5, uBrush);
      vec3 F0 = mix(uColor, uColor * vec3(0.18, 0.22, 0.30), darkSteel);
      vec3 F = F0 + (vec3(1.0) - F0) * pow(1.0 - NoVs, 5.0);

      // Strong anisotropic tangential stretch so rings & gears display long sweeping golden sheens!
      float anisoAmt = (uMat > 1.5 && uMat < 2.5) ? 0.24 : 0.62;
      vec3 bentN = normalize(Nsurf - T * dot(T, V) * (anisoAmt * 0.48 * brushMask));
      vec3 R = reflect(-V, bentN);
      vec3 Rsharp = reflect(-V, N);

      float baseRough = (uMat > 1.5 && uMat < 2.5) ? 0.12 : (uMat > 0.5 && uMat < 1.5) ? 0.17 : 0.20;
      float polished = step(3.5, uBrush) * (1.0 - darkSteel);
      float rough = mix(baseRough * (1.0 - 0.63 * polished), 0.025, vBevel);

      vec3 envRefl;
      if (vBevel > 0.5) {
        envRefl = studioEnv(Rsharp, 0.030);
      } else {
        float spread = anisoAmt * (0.44 - 0.32 * polished);
        vec3 R1 = normalize(R + B * spread);
        envRefl = studioEnv(R, rough) * 0.66 + studioEnv(R1, rough + 0.12) * 0.34;
      }

      vec3 H = normalize(V + uKeyDir);
      float NoH = max(dot(vBevel > 0.5 ? N : Nsurf, H), 0.0);
      float specAlpha = mix(baseRough * 0.85, 0.038, vBevel);
      float D = ggxD(NoH, specAlpha);
      float directSpec = min(D * 0.12, 1.68) * max(dot(Nsurf, uKeyDir), 0.0) * shadow;

      // Conductors have near-ZERO diffuse (~1.6%): rich deep dark bronze in shadow, luminous brushed streaks!
      vec3 diffuse = F0 * (0.053 + 0.086 * NoL) * (0.36 + 0.64 * shadow);
      if (uBrush > 0.5 && uBrush < 1.5) {
        float lines = sin(vLocal.x * 32.0) * 0.5 + 0.5;
        diffuse *= 0.72 + 0.52 * lines;
      }
      float occ = vAO * (0.20 + 0.80 * shadow);
      vec3 spec = F * envRefl * occ + F * vec3(1.12, 1.02, 0.88) * directSpec;

      // Silky micro-brushed striations across circular & Geneva surfaces
      spec *= 1.0 + groove * 0.20 * brushMask;
      // The passing strip crosses the face in world space, catching polished metal first.
      float sweepPosition = dot(vWorld.xy, vec2(0.83, 0.56)) - sin(uTime * 1.05) * 4.9;
      float sweep = exp(-sweepPosition * sweepPosition * 3.6);
      float silver = (0.14 + 0.46 * vBevel + 0.30 * polished) * (0.29 + 0.71 * NoL);
      float rake = pow(max(dot(Rsharp, normalize(vec3(0.65, -0.52, 0.56))), 0.0), 11.0);
      spec += F * vec3(1.70, 1.24, 0.76) * sweep * min(uKick, 1.0) * silver;
      spec += vec3(0.26, 0.44, 0.89) * rake * (0.14 + 0.40 * vBevel);

      // Mirror-polished chamfer: crisp razor-thin bright line along every wheel, ring & bridge edge!
      if (vBevel > 0.5) {
        float edgeFres = pow(1.0 - NoV, 1.9);
        vec3 edgeGlint = mix(F0, vec3(1.0, 0.96, 0.86), 0.62 + 0.38 * edgeFres);
        spec += edgeGlint * (envRefl * 0.58 + directSpec * 0.95) * (0.45 + 0.55 * shadow);
        spec += edgeGlint * (0.12 + 0.18 * uKick) * edgeFres * (0.42 + 0.58 * shadow);
      }

      // Snare traveling ripple along cathedral gong wire (uBrush > 1.5 signals gong wire)
      if (uBrush > 1.5 && uBrush < 3.5 && uSnare > 0.01) {
        float gongAng = atan(vLocal.y, vLocal.x);
        float ripple = pow(0.5 + 0.5 * cos(gongAng * 4.0 - uTime * 28.0), 4.0) * uSnare;
        spec += mix(uAccent, vec3(1.0, 0.94, 0.80), 0.5) * ripple * 1.45;
      }

      if (uMat > 1.5 && uMat < 2.5) {
        spec += uColor * (0.14 + 0.31 * pow(1.0 - NoVs, 2.5)) * (0.4 + 0.6 * shadow);
      }

      if (uLume > 0.5 && vBevel > 0.5) {
        spec += uAccent * (0.14 + 0.22 * uKick) * pow(1.0 - NoV, 2.0);
      }

      vec3 col = (diffuse + spec) * depthFalloff * uDim * spotMask;
      pixel = vec4(col, depthNorm);
    }`;

  const BACKDROP_FS = `#version 300 es
    precision highp float;
    in vec2 v_uv;
    uniform vec3 uBg;
    uniform float uBreakAmt;
    out vec4 pixel;
    void main() {
      vec2 uv = (v_uv - 0.5) * vec2(1.77, 1.0);
      float r2 = dot(uv, uv);
      // Deep studio slate with subtle soft center falloff
      vec3 col = uBg * (0.42 + 0.88 * exp(-r2 * 2.2)) * mix(1.0, 0.55, uBreakAmt);
      // Very far background depth = 0.96 so DoF keeps slate smoothly soft
      pixel = vec4(col, 0.96);
    }`;

  const BLOOM_EXTRACT_FS = `#version 300 es
    precision highp float;
    in vec2 v_uv;
    uniform sampler2D uScene;
    uniform vec2 uTexel;
    uniform float uThresh;
    out vec4 pixel;
    void main() {
      vec3 s = (
        texture(uScene, v_uv + vec2(-0.5, -0.5) * uTexel).rgb +
        texture(uScene, v_uv + vec2( 0.5, -0.5) * uTexel).rgb +
        texture(uScene, v_uv + vec2(-0.5,  0.5) * uTexel).rgb +
        texture(uScene, v_uv + vec2( 0.5,  0.5) * uTexel).rgb
      ) * 0.25;
      float luma = dot(s, vec3(0.2126, 0.7152, 0.0722));
      float knee = smoothstep(uThresh, uThresh + 0.75, luma);
      pixel = vec4(s * knee * min(1.0, 2.2 / max(luma, 1.0)), 1.0);
    }`;

  const BLOOM_BLUR_FS = `#version 300 es
    precision highp float;
    in vec2 v_uv;
    uniform sampler2D uSrc;
    uniform vec2 uStep;
    out vec4 pixel;
    void main() {
      vec3 c = texture(uSrc, v_uv).rgb * 0.227027;
      c += (texture(uSrc, v_uv + uStep * 1.384615).rgb + texture(uSrc, v_uv - uStep * 1.384615).rgb) * 0.316216;
      c += (texture(uSrc, v_uv + uStep * 3.230769).rgb + texture(uSrc, v_uv - uStep * 3.230769).rgb) * 0.070270;
      pixel = vec4(c, 1.0);
    }`;

  const POST_FS = `#version 300 es
    precision highp float;
    in vec2 v_uv;
    uniform sampler2D uScene, uBloom;
    uniform vec2 uTexel;
    uniform float uFocus, uDofStrength, uExposure, uBloomAmt, uTime;
    out vec4 pixel;

    vec3 aces(vec3 x) {
      return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
    }
    void main() {
      vec4 center = texture(uScene, v_uv);
      float coc = clamp((abs(center.a - uFocus) - 0.027) * uDofStrength, 0.0, 1.0);
      vec3 col = center.rgb;
      if (coc > 0.03) {
        float maxRad = coc * 5.2;
        // Fast skip on open studio slate where no nearby geometry can bokeh-bleed in
        bool skipBg = false;
        if (center.a > 0.94) {
          vec2 probe = uTexel * maxRad;
          float minA = min(
            min(texture(uScene, v_uv + vec2(probe.x, 0.0)).a, texture(uScene, v_uv - vec2(probe.x, 0.0)).a),
            min(texture(uScene, v_uv + vec2(0.0, probe.y)).a, texture(uScene, v_uv - vec2(0.0, probe.y)).a)
          );
          if (minA > 0.94) skipBg = true;
        }
        if (!skipBg) {
          // 8-tap Vogel golden-angle bokeh disc for creamy macro DoF at 4K <10ms
          vec3 acc = center.rgb;
          float wSum = 1.0;
          for (int i = 1; i <= 8; i++) {
            float fi = float(i);
            float r = sqrt(fi / 8.0) * maxRad;
            float a = fi * 2.39996323;
            vec2 off = vec2(cos(a), sin(a)) * uTexel * r;
            vec4 s = texture(uScene, v_uv + off);
            float sCoc = clamp((abs(s.a - uFocus) - 0.04) * uDofStrength, 0.0, 1.0);
            float w = (s.a < center.a - 0.04) ? sCoc : max(sCoc, coc * 0.65);
            w = max(w, 0.12);
            acc += s.rgb * w;
            wSum += w;
          }
          col = mix(center.rgb, acc / wSum, smoothstep(0.03, 0.25, coc));
        }
      }
      // Subtle optical bloom on specular glints only
      vec3 bloom = texture(uBloom, v_uv).rgb;
      col += bloom * uBloomAmt;

      vec2 vp = (v_uv - 0.5) * vec2(1.45, 1.0);
      float vig = clamp(1.0 - dot(vp, vp) * 0.34, 0.58, 1.02);
      col = pow(aces(col * vig * uExposure), vec3(1.0 / 2.2));

      // Ultra-fine film grain (deterministic per pixel, subtle motion)
      float g = fract(sin(dot(gl_FragCoord.xy + floor(uTime * 24.0) * 0.17, vec2(12.9898, 78.233))) * 43758.5453);
      col += (g - 0.5) * 0.012;
      pixel = vec4(clamp(col, 0.0, 1.0), 1.0);
    }`;

  function rot3(x, y, z) {
    const cx = cos(x), sx = sin(x), cy = cos(y), sy = sin(y), cz = cos(z), sz = sin(z);
    // Column-major mat3 = Rz * Ry * Rx
    return [
      cy * cz, cy * sz, -sy,
      sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy,
      cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy,
    ];
  }

  function mul3(a, b) {
    const o = new Array(9);
    for (let c = 0; c < 3; c++) {
      for (let r = 0; r < 3; r++) {
        o[c * 3 + r] = a[r] * b[c * 3] + a[r + 3] * b[c * 3 + 1] + a[r + 6] * b[c * 3 + 2];
      }
    }
    return o;
  }

  function mul3v(m, v) {
    return [
      m[0] * v[0] + m[3] * v[1] + m[6] * v[2],
      m[1] * v[0] + m[4] * v[1] + m[7] * v[2],
      m[2] * v[0] + m[5] * v[1] + m[8] * v[2],
    ];
  }

  function mul4(a, b) {
    const o = new Float32Array(16);
    for (let c = 0; c < 4; c++) {
      for (let r = 0; r < 4; r++) {
        o[c * 4 + r] =
          a[r] * b[c * 4] +
          a[r + 4] * b[c * 4 + 1] +
          a[r + 8] * b[c * 4 + 2] +
          a[r + 12] * b[c * 4 + 3];
      }
    }
    return o;
  }

  function mat4Ortho(l, r, b, t, n, f) {
    return new Float32Array([
      2 / (r - l), 0, 0, 0,
      0, 2 / (t - b), 0, 0,
      0, 0, -2 / (f - n), 0,
      -(r + l) / (r - l), -(t + b) / (t - b), -(f + n) / (f - n), 1,
    ]);
  }

  function mat4LookAt(eye, target, up) {
    let zx = eye[0] - target[0], zy = eye[1] - target[1], zz = eye[2] - target[2];
    let len = hypot(zx, zy, zz) || 1;
    zx /= len; zy /= len; zz /= len;
    let xx = up[1] * zz - up[2] * zy, xy = up[2] * zx - up[0] * zz, xz = up[0] * zy - up[1] * zx;
    len = hypot(xx, xy, xz) || 1;
    xx /= len; xy /= len; xz /= len;
    const yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
    return new Float32Array([
      xx, yx, zx, 0,
      xy, yy, zy, 0,
      xz, yz, zz, 0,
      -(xx * eye[0] + xy * eye[1] + xz * eye[2]),
      -(yx * eye[0] + yy * eye[1] + yz * eye[2]),
      -(zx * eye[0] + zy * eye[1] + zz * eye[2]),
      1,
    ]);
  }

  function norm3(v) {
    const l = hypot(v[0], v[1], v[2]) || 1;
    return [v[0] / l, v[1] / l, v[2] / l];
  }

  // ---------------------------------------------------------------- Procedural Horology Meshes
  function buildMeshes(G) {
    const gl = G.gl;
    let data = [];

    function pushV(p, n, bevel, ao) {
      data.push(p[0], p[1], p[2], n[0], n[1], n[2], bevel, ao);
    }

    function triSmooth(a, na, b, nb, c, nc, bevel, ao = 1.0) {
      pushV(a, na, bevel, ao);
      pushV(b, nb, bevel, ao);
      pushV(c, nc, bevel, ao);
    }

    function quadSmooth(a, na, b, nb, c, nc, d, nd, bevel, ao = 1.0) {
      triSmooth(a, na, b, nb, c, nc, bevel, ao);
      triSmooth(a, na, c, nc, d, nd, bevel, ao);
    }

    function triFlat(a, b, c, bevel, ao = 1.0) {
      const ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
      const vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
      const n = norm3([uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx]);
      triSmooth(a, n, b, n, c, n, bevel, ao);
    }

    function quadFlat(a, b, c, d, bevel, ao = 1.0) {
      triFlat(a, b, c, bevel, ao);
      triFlat(a, c, d, bevel, ao);
    }

    const polar = (r, a, z = 0) => [r * cos(a), r * sin(a), z];

    // Smooth-normal chamfered swept band (closed or open arc) with mirror-polished 45° bevels
    function band(outer, inner, depth, bevelFrac = 0.14, closed = true, sharpOuter = false) {
      const n = outer.length;
      const outDir = new Array(n);
      for (let i = 0; i < n; i++) {
        const dx = outer[i][0] - inner[i][0];
        const dy = outer[i][1] - inner[i][1];
        const l = hypot(dx, dy) || 1;
        outDir[i] = [dx / l, dy / l];
      }
      const cross = (i) => {
        const a = outer[i], b = inner[i];
        const z0 = a[2] || 0;
        const pt = (r, z) => [mix(a[0], b[0], r), mix(a[1], b[1], r), z0 + z];
        const bz = depth * 0.66;
        return [
          pt(bevelFrac, depth),        // 0: outer front face edge
          pt(1 - bevelFrac, depth),    // 1: inner front face edge
          pt(1, bz),                   // 2: inner front bevel edge
          pt(1, -bz),                  // 3: inner back bevel edge
          pt(1 - bevelFrac, -depth),   // 4: inner back face edge
          pt(bevelFrac, -depth),       // 5: outer back face edge
          pt(0, -bz),                  // 6: outer back bevel edge
          pt(0, bz),                   // 7: outer front bevel edge
        ];
      };
      const pts = Array.from({ length: n }, (_, i) => cross(i));
      const count = closed ? n : n - 1;
      const S = 0.70710678;

      for (let i = 0; i < count; i++) {
        const j = (i + 1) % n;
        const A = pts[i], B = pts[j];
        const oi = outDir[i], oj = outDir[j];
        // For toothed gear outer contours, compute sharp edge normal per segment
        let eox = oi[0], eoy = oi[1];
        if (sharpOuter) {
          const tx = outer[j][0] - outer[i][0], ty = outer[j][1] - outer[i][1];
          const tl = hypot(tx, ty) || 1;
          // Outward perpendicular for CCW contour is (ty, -tx)
          eox = ty / tl; eoy = -tx / tl;
        }
        const nFront = [0, 0, 1], nBack = [0, 0, -1];
        const nInI = [-oi[0], -oi[1], 0], nInJ = [-oj[0], -oj[1], 0];
        const nInBFI = [-oi[0] * S, -oi[1] * S, S], nInBFJ = [-oj[0] * S, -oj[1] * S, S];
        const nInBBI = [-oi[0] * S, -oi[1] * S, -S], nInBBJ = [-oj[0] * S, -oj[1] * S, -S];

        const nOutI = sharpOuter ? [eox, eoy, 0] : [oi[0], oi[1], 0];
        const nOutJ = sharpOuter ? [eox, eoy, 0] : [oj[0], oj[1], 0];
        const nOutBFI = sharpOuter ? [eox * S, eoy * S, S] : [oi[0] * S, oi[1] * S, S];
        const nOutBFJ = sharpOuter ? [eox * S, eoy * S, S] : [oj[0] * S, oj[1] * S, S];
        const nOutBBI = sharpOuter ? [eox * S, eoy * S, -S] : [oi[0] * S, oi[1] * S, -S];
        const nOutBBJ = sharpOuter ? [eox * S, eoy * S, -S] : [oj[0] * S, oj[1] * S, -S];

        // 0: Front face
        quadSmooth(A[0], nFront, B[0], nFront, B[1], nFront, A[1], nFront, 0, 1.0);
        // 1: Inner front bevel
        quadSmooth(A[1], nInBFI, B[1], nInBFJ, B[2], nInBFJ, A[2], nInBFI, 1, 0.94);
        // 2: Inner wall
        quadSmooth(A[2], nInI, B[2], nInJ, B[3], nInJ, A[3], nInI, 0, 0.68);
        // 3: Inner back bevel
        quadSmooth(A[3], nInBBI, B[3], nInBBJ, B[4], nInBBJ, A[4], nInBBI, 1, 0.80);
        // 4: Back face
        quadSmooth(A[4], nBack, B[4], nBack, B[5], nBack, A[5], nBack, 0, 0.86);
        // 5: Outer back bevel
        quadSmooth(A[5], nOutBBI, B[5], nOutBBJ, B[6], nOutBBJ, A[6], nOutBBI, 1, 0.88);
        // 6: Outer wall
        quadSmooth(A[6], nOutI, B[6], nOutJ, B[7], nOutJ, A[7], nOutI, 0, 0.84);
        // 7: Outer front bevel
        quadSmooth(A[7], nOutBFI, B[7], nOutBFJ, B[0], nOutBFJ, A[0], nOutBFI, 1, 1.0);

        if (!closed && i === 0) {
          const capN = norm3([-(B[0][0] - A[0][0]), -(B[0][1] - A[0][1]), 0]);
          for (let k = 1; k < 7; k++) triSmooth(A[0], capN, A[k + 1], capN, A[k], capN, 1, 0.92);
        }
        if (!closed && j === n - 1) {
          const capN = norm3([B[0][0] - A[0][0], B[0][1] - A[0][1], 0]);
          for (let k = 1; k < 7; k++) triSmooth(B[0], capN, B[k], capN, B[k + 1], capN, 1, 0.92);
        }
      }
    }

    function ring(ro, ri, depth, start = 0, arc = TAU, segs = 160, bev = 0.14) {
      const closed = arc >= TAU - 1e-4;
      const steps = Array.from({ length: segs + (closed ? 0 : 1) }, (_, i) => start + (arc * i) / segs);
      band(steps.map((a) => polar(ro, a)), steps.map((a) => polar(ri, a)), depth, bev, closed, false);
    }

    // Solid chamfered disc / plate with smooth perimeter bevel
    function disc(r, depth, segs = 96, bevFrac = 0.045) {
      const rIn = r * (1 - bevFrac);
      const bz = depth * 0.62;
      const S = 0.70710678;
      for (let i = 0; i < segs; i++) {
        const a0 = (i * TAU) / segs, a1 = ((i + 1) * TAU) / segs;
        const c0 = cos(a0), s0 = sin(a0), c1 = cos(a1), s1 = sin(a1);
        const pf0 = [rIn * c0, rIn * s0, depth], pf1 = [rIn * c1, rIn * s1, depth];
        const pb0 = [rIn * c0, rIn * s0, -depth], pb1 = [rIn * c1, rIn * s1, -depth];
        const wf0 = [r * c0, r * s0, bz], wf1 = [r * c1, r * s1, bz];
        const wb0 = [r * c0, r * s0, -bz], wb1 = [r * c1, r * s1, -bz];
        const nF = [0, 0, 1], nB = [0, 0, -1];
        const nW0 = [c0, s0, 0], nW1 = [c1, s1, 0];
        const nBF0 = [c0 * S, s0 * S, S], nBF1 = [c1 * S, s1 * S, S];
        const nBB0 = [c0 * S, s0 * S, -S], nBB1 = [c1 * S, s1 * S, -S];
        // Front & back cap
        triSmooth([0, 0, depth], nF, pf0, nF, pf1, nF, 0, 1.0);
        triSmooth([0, 0, -depth], nB, pb1, nB, pb0, nB, 0, 0.85);
        // Chamfers + rim wall
        quadSmooth(wf0, nBF0, wf1, nBF1, pf1, nBF1, pf0, nBF0, 1, 1.0);
        quadSmooth(wb0, nW0, wb1, nW1, wf1, nW1, wf0, nW0, 0, 0.84);
        quadSmooth(pb0, nBB0, pb1, nBB1, wb1, nBB1, wb0, nBB0, 1, 0.88);
      }
    }

    // Bevelled rectangular strut/bar centered at (x, y, z), rotated by angle
    function bevelBar(x, y, w, len, angle, depth, z = 0, bev = 0.16, ao = 1.0) {
      const ca = cos(angle), sa = sin(angle);
      const hw = w * 0.5, hl = len * 0.5;
      const bw = min(hw * bev * 2.2, depth * 0.65), bz = depth * 0.66;
      const toW = (lx, ly, lz) => [x + lx * ca - ly * sa, y + lx * sa + ly * ca, z + lz];
      const outer = [
        toW(-hl, -hw, 0), toW(hl, -hw, 0), toW(hl, hw, 0), toW(-hl, hw, 0),
      ];
      const inner = [
        toW(-hl + bw, -hw + bw, 0), toW(hl - bw, -hw + bw, 0),
        toW(hl - bw, hw - bw, 0), toW(-hl + bw, hw - bw, 0),
      ];
      const S = 0.70710678;
      // Front & back flat faces
      quadSmooth(
        [inner[0][0], inner[0][1], z + depth], [0, 0, 1],
        [inner[1][0], inner[1][1], z + depth], [0, 0, 1],
        [inner[2][0], inner[2][1], z + depth], [0, 0, 1],
        [inner[3][0], inner[3][1], z + depth], [0, 0, 1],
        0, ao
      );
      quadSmooth(
        [inner[3][0], inner[3][1], z - depth], [0, 0, -1],
        [inner[2][0], inner[2][1], z - depth], [0, 0, -1],
        [inner[1][0], inner[1][1], z - depth], [0, 0, -1],
        [inner[0][0], inner[0][1], z - depth], [0, 0, -1],
        0, ao * 0.85
      );
      // 4 sides with crisp 45° chamfers
      const sideNormals = [
        [sa, -ca, 0], [ca, sa, 0], [-sa, ca, 0], [-ca, -sa, 0],
      ];
      for (let i = 0; i < 4; i++) {
        const j = (i + 1) % 4;
        const sn = sideNormals[i];
        const nbF = [sn[0] * S, sn[1] * S, S];
        const nbB = [sn[0] * S, sn[1] * S, -S];
        const oi = outer[i], oj = outer[j], ii = inner[i], ij = inner[j];
        quadSmooth(
          [oi[0], oi[1], z + bz], nbF, [oj[0], oj[1], z + bz], nbF,
          [ij[0], ij[1], z + depth], nbF, [ii[0], ii[1], z + depth], nbF, 1, ao
        );
        quadSmooth(
          [oi[0], oi[1], z - bz], sn, [oj[0], oj[1], z - bz], sn,
          [oj[0], oj[1], z + bz], sn, [oi[0], oi[1], z + bz], sn, 0, ao * 0.82
        );
        quadSmooth(
          [ii[0], ii[1], z - depth], nbB, [ij[0], ij[1], z - depth], nbB,
          [oj[0], oj[1], z - bz], nbB, [oi[0], oi[1], z - bz], nbB, 1, ao * 0.86
        );
      }
    }

    // Tapered bevelled spoke from r0 to r1 along angle
    function spoke(r0, r1, w0, w1, angle, depth, z = 0) {
      const ca = cos(angle), sa = sin(angle);
      const toW = (lx, ly, lz) => [lx * ca - ly * sa, lx * sa + ly * ca, z + lz];
      const hw0 = w0 * 0.5, hw1 = w1 * 0.5;
      const bw = min(w1 * 0.24, depth * 0.62), bz = depth * 0.65;
      const O = [toW(r0, -hw0, 0), toW(r1, -hw1, 0), toW(r1, hw1, 0), toW(r0, hw0, 0)];
      const I = [toW(r0 + bw, -hw0 + bw, 0), toW(r1 - bw, -hw1 + bw, 0), toW(r1 - bw, hw1 - bw, 0), toW(r0 + bw, hw0 - bw, 0)];
      quadFlat([I[0][0], I[0][1], z + depth], [I[1][0], I[1][1], z + depth], [I[2][0], I[2][1], z + depth], [I[3][0], I[3][1], z + depth], 0, 0.94);
      quadFlat([I[3][0], I[3][1], z - depth], [I[2][0], I[2][1], z - depth], [I[1][0], I[1][1], z - depth], [I[0][0], I[0][1], z - depth], 0, 0.82);
      for (let i = 0; i < 4; i++) {
        const j = (i + 1) % 4;
        quadFlat([O[i][0], O[i][1], z + bz], [O[j][0], O[j][1], z + bz], [I[j][0], I[j][1], z + depth], [I[i][0], I[i][1], z + depth], 1, 0.96);
        quadFlat([O[i][0], O[i][1], z - bz], [O[j][0], O[j][1], z - bz], [O[j][0], O[j][1], z + bz], [O[i][0], O[i][1], z + bz], 0, 0.78);
        quadFlat([I[i][0], I[i][1], z - depth], [I[j][0], I[j][1], z - depth], [O[j][0], O[j][1], z - bz], [O[i][0], O[i][1], z - bz], 1, 0.84);
      }
    }

    function upload() {
      const buffer = G.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
      gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(data), gl.STATIC_DRAW);
      const mesh = { buffer, count: data.length / 8 };
      data = [];
      return mesh;
    }

    function buildCabochon() {
      const segs = 36, rings = 10;
      for (let r = 0; r < rings; r++) {
        const t0 = (r * PI * 0.5) / rings;
        const t1 = ((r + 1) * PI * 0.5) / rings;
        const sr0 = cos(t0), z0 = sin(t0) * 0.56;
        const sr1 = cos(t1), z1 = sin(t1) * 0.56;
        for (let i = 0; i < segs; i++) {
          const a0 = (i * TAU) / segs, a1 = ((i + 1) * TAU) / segs;
          const p00 = [sr0 * cos(a0), sr0 * sin(a0), z0];
          const p10 = [sr0 * cos(a1), sr0 * sin(a1), z0];
          const p11 = [sr1 * cos(a1), sr1 * sin(a1), z1];
          const p01 = [sr1 * cos(a0), sr1 * sin(a0), z1];
          const n00 = norm3([sr0 * cos(a0), sr0 * sin(a0), sin(t0) / 0.56]);
          const n10 = norm3([sr0 * cos(a1), sr0 * sin(a1), sin(t0) / 0.56]);
          const n11 = norm3([sr1 * cos(a1), sr1 * sin(a1), sin(t1) / 0.56]);
          const n01 = norm3([sr1 * cos(a0), sr1 * sin(a0), sin(t1) / 0.56]);
          if (r < rings - 1) {
            quadSmooth(p00, n00, p10, n10, p11, n11, p01, n01, 0, 1.0);
          } else {
            triSmooth(p00, n00, p10, n10, [0, 0, 0.56], [0, 0, 1], 0, 1.0);
          }
        }
      }
      return upload();
    }

    const meshes = {};
    ring(1, 0.5, 0.5, 0, TAU, 120, 0.13);
    meshes.ring = upload();
    ring(1, 0.5, 0.5, -1.01, 2.02, 48, 0.075);
    meshes.arc = upload();
    disc(1, 0.5, 120, 0.035);
    meshes.disc = upload();
    bevelBar(0, 0, 1, 1, 0, 0.5, 0, 0.065);
    meshes.bar = upload();
    meshes.gem = buildCabochon();
    // Two recessed slots around the center are modeled in the head, not painted.
    ring(1, 0.15, 0.5, 0.09, PI - 0.18, 30, 0.14);
    ring(1, 0.15, 0.5, PI + 0.09, PI - 0.18, 30, 0.14);
    disc(0.98, 0.15, 40, 0.035);
    meshes.screw = upload();

    const turns = 7, segments = 210;
    const spiral = (i, offset) => {
      const t = i / segments;
      return polar(mix(0.088, 0.281, t) + offset, t * TAU * turns);
    };
    const steps = Array.from({ length: segments + 1 }, (_, i) => i);
    band(steps.map((i) => spiral(i, 0.006)), steps.map((i) => spiral(i, -0.006)), 0.5, 0.16, false);
    meshes.spring = upload();

    for (const [n, outer] of profiles) {
      const pitch = pitchRadius(n);
      const rim = pitch * 0.77;
      const hub = pitch * 0.255;
      const angles = outer.map(([x, y]) => atan2(y, x));
      band(outer, angles.map((a) => polar(rim, a)), 0.5, 0.075, true, true);
      ring(hub, boreFor(n), 0.435, 0, TAU, 48, 0.10);
      const spokes = n < 20 ? 4 : 5;
      for (let i = 0; i < spokes; i++) {
        const a = i * TAU / spokes + 0.18;
        // The narrow scarf joint is inside the single wheel blank.
        spoke(hub - 0.012, rim + 0.014, pitch * 0.122, pitch * 0.23, a, 0.37);
      }
      meshes['gear' + n] = upload();
    }

    return meshes;
  }

  const actCameras = {
    orrery: { target: [0, -0.07, 0.12], pitch: 0.16, yaw: -0.24, size: 4.94, focus: 0.08 },
    sapphire: { target: [-0.08, 0.02, 0.28], pitch: 0.37, yaw: -0.45, size: 3.73, focus: 1.07 },
    winding: { target: [-1.59, 0.81, -0.17], pitch: 0.38, yaw: -0.39, size: 1.15, focus: -0.18 },
    train: { target: [-0.79, 0.53, -0.03], pitch: 0.54, yaw: -0.29, size: 1.65, focus: -0.13 },
    escapement: { target: [1.77, -1.20, 0.02], pitch: 0.19, yaw: -0.36, size: 0.74, focus: 0.06 },
    tourbillon: { target: [1.45, -1.08, 0.14], pitch: 0.53, yaw: 0.31, size: 1.36, focus: 0.08 },
    exploded: { target: [0, 0.03, 0.50], pitch: 0.53, yaw: 0.55, size: 5.26, focus: 0.15 },
    reassembly: { target: [-0.27, 0.03, -0.05], pitch: 0.61, yaw: 0.12, size: 3.08, focus: -0.25 },
    'odd-train': { target: [0, oddY, -0.10], pitch: 0, yaw: 0, size: 2.67, focus: 0.09 },
    dial: { target: [0.02, 0.03, -0.91], pitch: -0.10, yaw: PI + 0.085, size: 3.56, focus: 0.15 },
    moonphase: { target: [0.07, -1.23, -1.15], pitch: 0.25, yaw: PI - 0.32, size: 1.19, focus: 0.15 },
    meridians: { target: [0.01, 0.05, 0.11], pitch: 0.43, yaw: -0.48, size: 5.15, focus: 0.28 },
    return: { target: [1.73, -1.16, 0.06], pitch: 0.28, yaw: 0.13, size: 1.05, focus: 0.04 },
  };

  function cameraMix(a, b, p) {
    return {
      target: a.target.map((v, i) => mix(v, b.target[i], p)),
      pitch: mix(a.pitch, b.pitch, p),
      yaw: a.yaw + atan2(sin(b.yaw - a.yaw), cos(b.yaw - a.yaw)) * p,
      size: mix(a.size, b.size, p),
      focus: mix(a.focus, b.focus, p),
    };
  }

  const score = chapters.map((id, i) => [id, [0, 18, 43, 69, 95, 119, 146, 174, 202, 231, 256, 282, 325][i]]);
  const reviewScore = [['orrery', 0], ['winding', 40], ['tourbillon', 100], ['exploded', 160], ['meridians', 216], ['return', 282]];
  const materials = {
    gold: [0, 'gold'], steel: [1, 'steel'], blue: [2, 'blue'], ruby: [3, 'ruby'],
    glass: [4, 'steel'], ivory: [5, 'ivory', 1], dial: [6, 'dial'], aventurine: [7, 'blue'],
    copper: [8, 'copper'], perlage: [9, 'blue'], geneva: [1, 'steel', 1], moon: [10, 'blue'],
    chapter: [11, 'gold'], ivoryArc: [5, 'ivory'], polished: [0, 'gold', 4], crystal: [12, 'steel'], ruthenium: [1, 'steel', 5],
  };
  const draftCam = { target: [0, 0, 0], pitch: 0, yaw: 0, size: DRAFT_SIZE, focus: 0 };
  const barrelCamera = actCameras.winding;
  const draftHalfScale = (asp) => max(1, 1.6 / asp);

  if (typeof module !== 'undefined' && module.exports) {
    module.exports = { movementLayout, patentStudy, profiles, pitchRadius, toothAngle, train, oddTrain, oddRear, escapeWheel, wheelAngle, chapters };
  }
  if (typeof EpochViz === 'undefined') return;

  EpochViz._paradoxMovement = { patentStudy, profiles, pitchRadius, DRAFT_SIZE };

  (EpochViz._paradoxActs = EpochViz._paradoxActs || {}).act4 = {
    create(ctx) {
      const G = ctx.gl, gl = G.gl;
      const meshes = buildMeshes(G);
      function program(vs, fs, names) {
        const p = vs ? G.createProgram(vs, fs) : G.createFullscreenProgram(fs);
        const u = Object.fromEntries(names.split(' ').map((name) => [name, gl.getUniformLocation(p, name)]));
        return { p, u };
      }

      const scene = program(SCENE_VS, SCENE_FS,
        'uVP uLightVP uCamPos uCamFwd uCamDist uShadowMap uShadowTexel uShadowPcf uAccent uKeyDir uKick uSnare uBreakAmt uDim uLume uTime uSpotCenter uSpotRadius');
      const shadows = program(SHADOW_VS, SHADOW_FS, 'uLightVP');
      const backdrop = program(null, BACKDROP_FS, 'uBg uBreakAmt');
      const extract = program(null, BLOOM_EXTRACT_FS, 'uScene uTexel uThresh');
      const blur = program(null, BLOOM_BLUR_FS, 'uSrc uStep');
      const post = program(null, POST_FS, 'uScene uBloom uTexel uFocus uDofStrength uExposure uBloomAmt uTime');

      const sceneTarget = G.createTarget(2, 2, { type: 'half' });
      const bloomA = G.createTarget(2, 2, { type: 'half' });
      const bloomB = G.createTarget(2, 2, { type: 'half' });
      // Shared depth renderbuffer for EpochVizGL implementations whose colour target lacks one.
      const sceneDepth = G.createRenderbuffer();
      const depthTex = G.createTexture();
      const shadowFbo = G.createFramebuffer();
      let shadowSize = 0, renderW = 0, renderH = 0;

      function targets(w, h, keySize) {
        if (w !== renderW || h !== renderH) {
          sceneTarget.resize(w, h);
          sceneTarget.bind();
          gl.bindRenderbuffer(gl.RENDERBUFFER, sceneDepth);
          gl.renderbufferStorage(gl.RENDERBUFFER, gl.DEPTH_COMPONENT24, w, h);
          gl.framebufferRenderbuffer(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.RENDERBUFFER, sceneDepth);
          gl.bindRenderbuffer(gl.RENDERBUFFER, null);
          bloomA.resize(max(2, w >> 2), max(2, h >> 2));
          bloomB.resize(max(2, w >> 2), max(2, h >> 2));
          renderW = w; renderH = h;
        }
        if (shadowSize === keySize || !keySize) return;
        shadowSize = keySize;
        gl.bindTexture(gl.TEXTURE_2D, depthTex);
        gl.texImage2D(gl.TEXTURE_2D, 0, gl.DEPTH_COMPONENT24, keySize, keySize, 0, gl.DEPTH_COMPONENT, gl.UNSIGNED_INT, null);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_MODE, gl.COMPARE_REF_TO_TEXTURE);
        gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_COMPARE_FUNC, gl.LEQUAL);
        gl.bindFramebuffer(gl.FRAMEBUFFER, shadowFbo);
        gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.TEXTURE_2D, depthTex, 0);
        gl.drawBuffers([gl.NONE]);
        gl.readBuffer(gl.NONE);
        gl.bindFramebuffer(gl.FRAMEBUFFER, null);
        gl.bindTexture(gl.TEXTURE_2D, null);
      }

      // 21 floats per part: orientation, world origin, scale, material and local ring profile.
      const stride = 21, itemCap = 240;
      const batches = new Map();
      for (const [key, mesh] of Object.entries(meshes)) {
        for (const glass of [false, true]) {
          if (glass && key !== 'ring' && key !== 'bar' && key !== 'disc') continue;
          const vao = G.createVertexArray();
          const buffer = G.createBuffer();
          gl.bindVertexArray(vao);
          gl.bindBuffer(gl.ARRAY_BUFFER, mesh.buffer);
          for (const [location, size, offset] of [[0, 3, 0], [1, 3, 3], [2, 2, 6]]) {
            gl.enableVertexAttribArray(location);
            gl.vertexAttribPointer(location, size, gl.FLOAT, false, 32, offset * 4);
          }
          gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
          gl.bufferData(gl.ARRAY_BUFFER, itemCap * stride * 4, gl.DYNAMIC_DRAW);
          for (const [location, size, offset] of [[3, 3, 0], [4, 3, 3], [5, 3, 6], [6, 3, 9], [7, 3, 12], [8, 3, 15], [9, 3, 18]]) {
            gl.enableVertexAttribArray(location);
            gl.vertexAttribPointer(location, size, gl.FLOAT, false, stride * 4, offset * 4);
            gl.vertexAttribDivisor(location, 1);
          }
          batches.set(key + (glass ? ':glass' : ''), { vao, buffer, data: new Float32Array(itemCap * stride), mesh, glass, count: 0 });
        }
      }
      gl.bindVertexArray(null);

      function collect(layout, ed, camera, mini, crystal, stage) {
        for (const b of batches.values()) b.count = 0;
        for (const part of layout.parts) {
          const { id, shape, material, x, y, lo, hi, angle = 0, flip = false } = part;
          if (id.startsWith('odd-') ? !stage.odd : !stage.watch) continue;
          if (material === 'crystal' && (mini || crystal < 0.01)) continue;
          if (abs(y - camera.target[1]) > camera.size * 1.8 + 1.8) continue;
          if (mini && (id.startsWith('index-') && Number(id.slice(6)) % 5 !== 0 || id.startsWith('balance-weight'))) continue;
          const z = (lo + hi) / 2;
          const height = hi - lo;
          let center, scale, rot, key;
          // The silhouettes lift along their existing arbors into the macro camera.
          center = [x, y, z];
          rot = rot3(flip ? PI : 0, 0, angle);
          key = part.screw ? 'screw' : shape === 'gear' ? 'gear' + part.n : shape;
          if (shape === 'gem') {
            center[2] = flip ? hi : lo;
            scale = [part.r, part.r, height / 0.56];
          } else if (shape === 'bar') scale = [part.length, part.width, height];
          else if (shape === 'gear') scale = [1, 1, height];
          else if (shape === 'spring') scale = [part.r / 0.287, part.r / 0.287, height];
          else scale = [part.r, part.r, height];
          if (part.rotation) {
            const radius = part.offset || 0;
            center = mul3v(part.rotation, [radius * cos(angle), radius * sin(angle), center[2]]);
            center[2] += part.originZ;
            rot = mul3(part.rotation, rot);
          }
          const [mat, colour, brush] = materials[material];
          const batch = batches.get(key + (material === 'glass' || material === 'crystal' ? ':glass' : ''));
          const dst = batch.data, offset = batch.count++ * stride;
          dst.set(rot, offset);
          dst.set(center, offset + 9);
          dst.set(scale, offset + 12);
          dst.set(ed[colour], offset + 15);
          dst[offset + 18] = mat;
          dst[offset + 19] = material === 'crystal' ? crystal : part.brush || brush || 0;
          dst[offset + 20] = shape === 'ring' || shape === 'arc' ? part.ri / part.r : -1;
        }
        for (const batch of batches.values()) {
          if (!batch.count) continue;
          gl.bindBuffer(gl.ARRAY_BUFFER, batch.buffer);
          gl.bufferSubData(gl.ARRAY_BUFFER, 0, batch.data, 0, batch.count * stride);
        }
      }

      function draws(glass) {
        for (const batch of batches.values()) {
          if (batch.glass !== glass || !batch.count) continue;
          gl.bindVertexArray(batch.vao);
          gl.drawArraysInstanced(gl.TRIANGLES, 0, batch.mesh.count, batch.count);
        }
      }

      let W = 2, H = 2, pose = null, current = 'orrery', next = null, passage = 0;
      let startBeat = 0, entered = 0, lastPhase, beatBase = 0, beat = 0, dropBeat = -100;
      let kick = 0, snare = 0, dark = 0, wind = 0, lastPrepared = '', exitWheelBeat;
      const history = [];
      function startMorph(b, t, kind, duration = 7) {
        next = { a: current, b, started: beat, duration, kind };
        const item = { a: current, b, kind, t, end: -1, beats: next.duration, held: false };
        history.push(item);
        if (history.length > 64) history.shift();
      }

      return {
        get stats() { return { rw: renderW, rh: renderH }; },
        resize(w, h) { W = w; H = h; },
        pose(spec) { pose = spec; },
        trace() { return history.slice(); },
        getMorphs() { return history.slice(); },
        isMorphing() { return Boolean(pose?.b || next); },
        isReadyForExit(kind) { return !next && (kind !== '4to5' || current === 'return' || current === 'escapement'); },
        prepareHandoff(kind, role) {
          if ((kind === '3to4' && role === 'in') || (kind === '4to5' && role === 'out')) {
            current = kind === '3to4' ? 'orrery' : 'return';
            next = null;
            if (kind === '3to4') { startBeat = entered = beat; passage = 0; lastPrepared = ''; }
            exitWheelBeat = undefined;
          }
        },

        frame(audio, t, dt, opts = {}) {
          const home = ctx.mode === 'home', mini = ctx.mode === 'mini' || ctx.quality === 'tile';
          const outW = opts.outW || W, outH = opts.outH || H, asp = outW / outH;
          const renderScale = min(1, (mini ? 360 : home ? 1050 : 1664) / outW, (mini ? 236 : home ? 740 : 975) / outH);
          const w = max(2, Math.round(outW * renderScale)), h = max(2, Math.round(outH * renderScale));
          const useShadows = ctx.settings?.shadows !== false && !mini;
          targets(w, h, useShadows ? (home ? 704 : 1536) : 0);

          const phase = audio.barPhase ?? ((t * (audio.bpm || 120) / 240) % 1);
          const barEdge = lastPhase != null && phase < lastPhase - 0.55;
          if (barEdge) beatBase += 4;
          lastPhase = phase;
          beat = max(beat, beatBase + phase * 4);
          if (audio.drop && !pose) dropBeat = beat;
          const shade = audio.section === 'break' ? 0.47 : 0;
          if (pose) {
            const shotBeat = (pose.at || 0) * (audio.bpm || 120) / 60;
            const attack = audio.section === 'drop' ? 0.84 : audio.section === 'build' ? 0.47 : 0.29;
            kick = attack * exp(-(shotBeat % 1) * 7);
            snare = attack * 0.45 * exp(-((shotBeat + 1) % 2) * 5);
            dark = shade;
          } else {
            kick = audio.kick?.hit ? audio.kick.strength || 0.8 : kick * exp(-dt * 13);
            snare = audio.snare?.hit ? audio.snare.strength || 0.7 : snare * exp(-dt * 10);
            dark = mix(dark, shade, 1 - exp(-dt * 2.3));
          }

          wind = mix(wind, audio.section === 'build' ? 1 : 0, 1 - exp(-dt * 0.86));
          const ho = opts.handoff;
          const in34 = ho?.kind === '3to4' && ho.role === 'in' ? ho.p : -1;
          const out45 = ho?.kind === '4to5' && ho.role === 'out' ? ho.p : -1;
          if (!pose && in34 < 0 && out45 < 0) {
            if (next && beat >= next.started + next.duration) {
              current = next.b; next = null; entered = beat; history.at(-1).end = t;
            }
            const duration = opts.durationBeats || 360;
            const cues = duration <= 142 ? reviewScore : score;
            const cueBeat = max(0, beat - startBeat - 12) / duration * 360;
            if (opts.prepareExit === '4to5') {
              if (lastPrepared !== '4to5' && !next && current !== 'return') startMorph('return', t, 'rack-focus', min(7, duration * 0.11));
              if (!next || next.b === 'return') lastPrepared = '4to5';
            } else if (!next && !opts.suppressMorph && barEdge) {
              let cue = passage;
              while (cue + 1 < cues.length && cues[cue + 1][1] <= cueBeat) cue++;
              if (cue !== passage) {
                passage = cue;
                const id = cues[cue][0];
                const kind = id === 'exploded' ? 'explode' : id === 'reassembly' ? 'reassembly'
                  : id === 'dial' ? 'flip' : id === 'odd-train' || current === 'odd-train' ? 'roll' : 'rack-focus';
                if (id !== current) startMorph(id, t, kind, min(8, duration * 0.075));
              }
            }
          }

          const rawA = pose?.a || current;
          const a = actCameras[rawA] ? rawA : 'orrery';
          const b = pose ? pose.b : next?.b;
          const kind = pose ? pose.tr : next?.kind;
          const p = clamp(pose ? pose.p ?? 0 : next ? (beat - next.started) / next.duration : 0);
          const slide = ease5(p);
          const lBeat = pose?.at == null ? max(0, beat - startBeat) : pose.at * (audio.bpm || 120) / 60;
          const dropAge = max(0, beat - dropBeat);
          const actualDrop = !pose && dropAge < 16 ? sin(PI * pow(clamp(dropAge / 16), 0.63)) : 0;
          const poseDrop = pose && audio.section === 'drop' ? 0.64 : 0;
          const assembly = b ? mix(a === 'exploded' ? 0.85 : 0, b === 'exploded' ? 0.85 : 0, slide)
            : a === 'exploded' ? 0.62 + 0.33 * sin(lBeat * 0.16) ** 2 : 0;
          const explode = in34 < 0 && out45 < 0
            ? max(actualDrop, poseDrop, assembly, kind === 'spring' || pose?.tr === 'explode' ? sin(PI * p) : 0) : 0;
          const ed = editions[ctx.palette.id] || editions.epoch;

          const drift = max(0, lBeat) * 0.072;
          const cameraAt = (id) => {
            const base = actCameras[id];
            const close = clamp((3.72 - base.size) / 2.55);
            const place = base.target.map((v, i) => v + [0.16, 0.14, 0.12][i] * sin(drift * (1.0 + i * 0.17) + i) * (0.50 + close * 0.50));
            const offset = 0.5 + 0.5 * sin(drift * 0.8);
            const shot = {
              target: place,
              yaw: base.yaw + sin(drift + 0.57) * (0.16 + close * 0.16),
              pitch: base.pitch + cos(drift * 0.82) * (0.098 + close * 0.09),
              size: base.size * (1.055 - 0.12 * offset),
              focus: base.focus + sin(drift * 1.55) * (0.19 + close * 0.35),
            };
            if (id === 'odd-train') {
              const view = ease((pose ? lBeat - 12 : beat - entered - 2) / 15);
              shot.yaw = view * 0.72;
              shot.pitch = view * 0.29;
              shot.target = base.target;
            }
            if (id === 'train') {
              const run = 0.5 + 0.5 * sin(drift * 1.25);
              shot.target[0] += 1.14 * run - 0.38;
              shot.target[1] -= 0.72 * run - 0.30;
            }
            return shot;
          };
          let camera = cameraAt(a);
          if (b && actCameras[b]) {
            const incoming = cameraAt(b);
            camera = cameraMix(camera, incoming, slide);
            if (abs(actCameras[a].target[1] - actCameras[b].target[1]) > 4) {
              const gallery = sin(PI * p) ** 2;
              camera.size += 2.25 * gallery;
              camera.target[0] += 0.64 * gallery;
              camera.pitch += 0.21 * gallery;
            }
          }
          camera.yaw += explode * 0.17;
          camera.pitch += explode * 0.13;
          camera.size *= (home ? 1.055 : 1) * (1 + explode * 0.10);
          camera.focus += explode * 0.22;
          if (pose?.showBarrel || pose?.tension > 0) {
            camera = cameraMix(camera, barrelCamera, pose.showBarrel ? 1 : pose.tension);
          }
          if (a === 'orrery' && !b && out45 < 0) camera.pitch += wind * 0.16;

          if (in34 >= 0) camera = cameraMix(draftCam, camera, ease5((in34 - 0.73) / 0.27));
          let wheelBeat = lBeat;
          if (out45 >= 0) {
            exitWheelBeat ??= Math.floor(lBeat / 4) * 4 + 3;
            wheelBeat = mix(lBeat, exitWheelBeat, ease5(out45 / 0.14));
            const tick = wheelBeat * TAU / 4;
            const x = cageCenter[0] + escapeCenter[0] * cos(tick) - escapeCenter[1] * sin(tick);
            const y = cageCenter[1] + escapeCenter[0] * sin(tick) + escapeCenter[1] * cos(tick);
            const wheelView = { target: [x, y, -0.02], pitch: 0, yaw: 0,
              size: 0.59 / draftHalfScale(asp), focus: 0.02 };
            camera = cameraMix(camera, wheelView, ease5(out45 / 0.12));
          }

          const orient = rot3(camera.pitch, camera.yaw, 0);
          const front = mul3v(orient, [0, 0, 1]);
          const distance = 15;
          const eye = camera.target.map((v, i) => v + front[i] * distance);
          const up = mul3v(orient, [0, 1, 0]);
          const view = mat4LookAt(eye, camera.target, up);
          const size = camera.size * draftHalfScale(asp);
          const projection = mat4Ortho(-size * asp, size * asp, -size, size, 1, 34);
          const vp = mul4(projection, view);
          const side = cos(camera.yaw) < -0.12 ? -1 : 1;
          const light = norm3([-0.61, 0.48, side * 0.58]);
          const lightAt = camera.target.map((v, i) => v + light[i] * 13);
          const lightSpan = max(2.5, camera.size * 1.26);
          const shadowOrtho = mat4Ortho(-lightSpan, lightSpan, -lightSpan, lightSpan, 3, 25);
          const lightVP = mul4(shadowOrtho, mat4LookAt(lightAt, camera.target, [0, 1, 0]));
          const openingLift = in34 < 0 ? 0 : 0.25 * sin(PI * ease((in34 - 0.70) / 0.30));
          const layout = movementLayout({ beat: wheelBeat, explode: explode + openingLift, reveal: in34 < 0 ? 1 : in34 });
          const coating = (id) => id === 'sapphire' ? 1 : id === 'orrery' || id === 'meridians' ? 0.27 : 0;
          const crystal = out45 >= 0 ? 0 : mix(coating(a), b ? coating(b) : coating(a), slide);
          const odd = a === 'odd-train' || b === 'odd-train';
          collect(layout, ed, camera, mini, crystal, {
            odd, watch: a !== 'odd-train' || Boolean(b),
          });

          gl.disable(gl.BLEND);
          gl.disable(gl.CULL_FACE);
          gl.depthMask(true);
          gl.depthFunc(gl.LEQUAL);
          gl.clearDepth(1);
          if (useShadows) {
            gl.bindFramebuffer(gl.FRAMEBUFFER, shadowFbo);
            gl.viewport(0, 0, shadowSize, shadowSize);
            gl.enable(gl.DEPTH_TEST);
            gl.clear(gl.DEPTH_BUFFER_BIT);
            gl.useProgram(shadows.p);
            gl.uniformMatrix4fv(shadows.u.uLightVP, false, lightVP);
            draws(false);
          }

          sceneTarget.bind();
          gl.clear(gl.DEPTH_BUFFER_BIT);
          gl.disable(gl.DEPTH_TEST);
          gl.useProgram(backdrop.p);
          let u = backdrop.u;
          gl.uniform3fv(u.uBg, ed.bg);
          gl.uniform1f(u.uBreakAmt, dark);
          G.drawFullscreen();

          gl.useProgram(scene.p);
          u = scene.u;
          gl.uniformMatrix4fv(u.uVP, false, vp);
          gl.uniformMatrix4fv(u.uLightVP, false, lightVP);
          gl.uniform3fv(u.uCamPos, eye);
          gl.uniform3fv(u.uCamFwd, front.map((x) => -x));
          gl.uniform1f(u.uCamDist, distance);
          gl.uniform3fv(u.uAccent, ed.gold);
          gl.uniform3fv(u.uKeyDir, light);
          gl.uniform1f(u.uKick, kick);
          gl.uniform1f(u.uSnare, snare);
          gl.uniform1f(u.uBreakAmt, dark);
          gl.uniform1f(u.uDim, home ? 0.79 : 1.07);
          gl.uniform1f(u.uLume, ed.lume);
          gl.uniform1f(u.uTime, t % 1000);
          gl.uniform3fv(u.uSpotCenter, camera.target);
          gl.uniform1f(u.uSpotRadius, camera.size);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, useShadows ? depthTex : null);
          gl.uniform1i(u.uShadowMap, 0);
          gl.uniform2f(u.uShadowTexel, 1 / max(1, shadowSize), 1 / max(1, shadowSize));
          gl.uniform1i(u.uShadowPcf, useShadows ? (camera.size < 2.2 ? 2 : 1) : 0);
          gl.enable(gl.DEPTH_TEST);
          draws(false);
          gl.enable(gl.BLEND);
          gl.blendFuncSeparate(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA, gl.ZERO, gl.ONE);
          gl.depthMask(false);
          draws(true);
          gl.disable(gl.BLEND);
          gl.disable(gl.DEPTH_TEST);
          gl.depthMask(true);
          gl.bindVertexArray(null);

          if (!mini) {
            bloomA.bind();
            gl.useProgram(extract.p);
            gl.activeTexture(gl.TEXTURE0);
            gl.bindTexture(gl.TEXTURE_2D, sceneTarget.texture);
            gl.uniform1i(extract.u.uScene, 0);
            gl.uniform2f(extract.u.uTexel, 1 / w, 1 / h);
            gl.uniform1f(extract.u.uThresh, 1.15);
            G.drawFullscreen();
            bloomB.bind();
            gl.useProgram(blur.p);
            gl.bindTexture(gl.TEXTURE_2D, bloomA.texture);
            gl.uniform1i(blur.u.uSrc, 0);
            gl.uniform2f(blur.u.uStep, 1 / bloomA.width, 0);
            G.drawFullscreen();
            bloomA.bind();
            gl.bindTexture(gl.TEXTURE_2D, bloomB.texture);
            gl.uniform2f(blur.u.uStep, 0, 1 / bloomA.height);
            G.drawFullscreen();
          }

          gl.bindFramebuffer(gl.FRAMEBUFFER, opts.outFbo || null);
          gl.viewport(0, 0, outW, outH);
          gl.useProgram(post.p);
          u = post.u;
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, sceneTarget.texture);
          gl.uniform1i(u.uScene, 0);
          gl.activeTexture(gl.TEXTURE1);
          gl.bindTexture(gl.TEXTURE_2D, bloomA.texture);
          gl.uniform1i(u.uBloom, 1);
          gl.uniform2f(u.uTexel, 1 / w, 1 / h);
          gl.uniform1f(u.uFocus, 0.5 - camera.focus / 7.2);
          gl.uniform1f(u.uDofStrength, mini || in34 >= 0 ? 0 : (camera.size < 2 ? 3.7 : 1.48));
          const backlight = out45 < 0 ? 0 : ease5((out45 - 0.05) / 0.33);
          gl.uniform1f(u.uExposure, 1.08 + 0.04 * kick + 0.35 * backlight);
          gl.uniform1f(u.uBloomAmt, mini ? 0 : 0.17 + kick * 0.08 + 0.17 * backlight);
          gl.uniform1f(u.uTime, t % 1000);
          G.drawFullscreen();
          gl.bindTexture(gl.TEXTURE_2D, null);
          gl.activeTexture(gl.TEXTURE0);
          gl.bindTexture(gl.TEXTURE_2D, null);
          if (out45 >= 0) return wheelBeat * TAU / 4 + wheelAngle(escapeWheel, wheelBeat);
        },

        dispose() {
          sceneTarget.dispose();
          bloomA.dispose();
          bloomB.dispose();
        },
      };
    },
  };
})();
