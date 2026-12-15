/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Built-in theme bundles and the available Dotted designs.
(function(root) {
  'use strict';
  const dotted = Object.freeze([
    Object.freeze({ id: 'kinetic', name: 'Kinetic', shapes: ['Hammock', 'Wave', 'Ribbon', 'Globe', 'Ripple'],
      durations: Object.freeze({launch: 1.12, open: 1.44, home: 0.86, switch: 1, frompage: 1.16, topage: 0.36}),
      clock: Object.freeze({left: 'max(8vw,calc((100vw - 1328px)/2))', top: '18%', size: 'clamp(48px,4.2vw,82px)', weight: 330, spacing: '-.06em', dateGap: '18px'}),
    }),
    Object.freeze({ id: 'nebula', name: 'Nebula',
      durations: Object.freeze({launch: 1.3, open: 1.75, home: 1.55, switch: 0.92, frompage: 1.7, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '16.5%', size: 'clamp(44px,4.4vw,94px)', dateGap: '22px'}),
    }),
    Object.freeze({ id: 'pinscreen', name: 'Pinscreen',
      durations: Object.freeze({launch: 1.12, open: 1.28, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.36}),
      clock: Object.freeze({hidden: true}),
    }),
    Object.freeze({ id: 'mercury', name: 'Mercury',
      durations: Object.freeze({launch: 1.12, open: 1.12, home: 0.86, switch: 0.96, frompage: 1.12, topage: 0.34}),
      clock: Object.freeze({left: 'calc(50% + 32px)', top: '46.5%', transform: 'translateY(-50%)', size: 'clamp(44px,4.1vw,76px)', spacing: '-3.5px', line: 1.1}),
    }),
    Object.freeze({ id: 'orrery', name: 'Orrery',
      durations: Object.freeze({launch: 1.4, open: 1.72, home: 1.5, switch: 0.78, frompage: 2.48, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '21.5%', size: 'clamp(48px,4.15vw,96px)', weight: 330, dateGap: '20px', dateSize: '11px', dateMono: true}),
    }),
    Object.freeze({ id: 'ferrofluid', name: 'Ferrofluid',
      durations: Object.freeze({launch: 1.12, open: 1.18, home: 0.86, switch: 0.96, frompage: 1.14, topage: 0.32}),
      clock: Object.freeze({left: '9%', top: '42%', transform: 'translateY(-50%)', size: 'clamp(44px,4.2vw,88px)', weight: 300, line: 1.05, dateGap: '20px'}),
    }),
    Object.freeze({ id: 'weather', name: 'Weather',
      durations: Object.freeze({launch: 1.08, open: 1.28, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,8.5vw,218px)', top: '22vh', size: 'clamp(64px,6vw,152px)', spacing: '-.07em', line: 0.98, dateGap: '22px', dateSize: '15px'}),
    }),
    Object.freeze({ id: 'murmuration', name: 'Murmuration',
      durations: Object.freeze({launch: 1.1, open: 1.5, home: 0.85, switch: 0.95, frompage: 1.15, topage: 0.34}),
      clock: Object.freeze({left: '8%', top: '12%', size: 'clamp(54px,5.3vw,86px)', weight: 320, spacing: '-4px', dateGap: '20px', dateSize: '11px', dateMono: true}),
    }),
    Object.freeze({ id: 'terrain', name: 'Terrain',
      durations: Object.freeze({launch: 1.1, open: 1.45, home: 0.85, switch: 0.95, frompage: 1.15, topage: 0.34}),
      clock: Object.freeze({left: '8vw', top: '15.5vh', size: 'clamp(52px,5.2vw,88px)', line: 1.15, dateGap: '16px'}),
    }),
    Object.freeze({ id: 'moire', name: 'Moiré',
      durations: Object.freeze({launch: 1.1, open: 1.4, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '69.5%', size: 'clamp(48px,5.4vw,86px)', spacing: '-.055em'}),
    }),
    Object.freeze({ id: 'flipdot', name: 'Flip-dot',
      durations: Object.freeze({launch: 1.1, open: 1.44, home: 0.86, switch: 0.96, frompage: 1.16, topage: 0.36}),
      clock: Object.freeze({hidden: true}),
    }),
    Object.freeze({ id: 'tide', name: 'Tide',
      durations: Object.freeze({launch: 1.1, open: 1.4, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '14%', size: 'clamp(52px,5.2vw,92px)', weight: 320, spacing: '-.055em', dateGap: '18px'}),
    }),
    Object.freeze({ id: 'eclipse', name: 'Eclipse',
      durations: Object.freeze({launch: 1.1, open: 1.4, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '40%', transform: 'translateY(-50%)', size: 'clamp(46px,4.4vw,84px)', weight: 300, line: 1.05, dateGap: '20px', dateSize: '11px', dateMono: true}),
    }),
    Object.freeze({ id: 'pulsar', name: 'Pulsar',
      durations: Object.freeze({launch: 1.1, open: 1.4, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '20%', size: 'clamp(46px,4.2vw,80px)', weight: 330, spacing: '-.05em', dateGap: '18px', dateSize: '11px', dateMono: true}),
    }),
    Object.freeze({ id: 'bloom', name: 'Bloom',
      durations: Object.freeze({launch: 1.1, open: 1.4, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '44%', transform: 'translateY(-50%)', size: 'clamp(46px,4.4vw,86px)', weight: 300, line: 1.05, dateGap: '20px'}),
    }),
    Object.freeze({ id: 'contour', name: 'Contour',
      durations: Object.freeze({launch: 1.1, open: 1.4, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '17%', size: 'clamp(48px,4.8vw,88px)', weight: 330, spacing: '-.055em', dateGap: '18px', dateSize: '11px', dateMono: true}),
    }),
    Object.freeze({ id: 'lunar', name: 'Lunar',
      durations: Object.freeze({launch: 1.1, open: 1.4, home: 0.86, switch: 0.94, frompage: 1.16, topage: 0.34}),
      clock: Object.freeze({left: 'clamp(28px,7.5vw,192px)', top: '42%', transform: 'translateY(-50%)', size: 'clamp(48px,4.6vw,90px)', weight: 300, line: 1.05, dateGap: '20px'}),
    }),
  ]);
  const bundles = Object.freeze([{ id: 'dotted', name: 'Dotted', designs: dotted }]);
  const designs = Object.freeze(bundles.flatMap(bundle => bundle.designs || []));
  const moments = Object.freeze(['launch', 'open', 'home', 'switch', 'frompage', 'topage']);
  const lifecycle = Object.freeze(['mount', 'resize', 'theme', 'moment', 'frame', 'pointer', 'reducedMotion', 'dispose']);
  root.EpochThemeRegistry = { designs, bundles, moments, lifecycle };
})(globalThis);
