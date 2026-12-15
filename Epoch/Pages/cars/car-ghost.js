/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

CARS['ghost'] = (() => {
  // upper outline: a domed cabin rising out of a wide, rounded body; shared by path and tone so the glow hugs the shape
  const top = fx => {
    const a = Math.abs(fx);
    return Math.max(.52 * Math.sqrt(Math.max(0, 1 - (a / .535) ** 6)), a < .37 ? .52 + .45 * Math.sqrt(1 - (a / .37) ** 3) : 0);
  };
  const LX = .4, LY = .37;
  return {
    label: 'Ghost',
    width: .16,
    aspect: .62,
    lights: [[-LX, LY], [LX, LY]],
    path(g, X, Y) {
      g.beginPath();
      g.moveTo(X(-.47), Y(.03)); g.lineTo(X(.47), Y(.03));
      g.quadraticCurveTo(X(.53), Y(.03), X(.53), Y(.12));
      for (let f = .53; f >= -.53; f -= .01) g.lineTo(X(f), Y(Math.max(.12, top(f))));
      g.quadraticCurveTo(X(-.53), Y(.03), X(-.47), Y(.03));
      g.closePath();
    },
    tone(fx, fy, _edge, { night, brake, T }) {
      const lx = Math.abs(fx) - LX, ly = fy - LY;
      if ((lx / .09) ** 2 + (ly / .042) ** 2 < 1) return [1, true];
      // backlight: falls from the upper outline, only where it faces the sky (roof, shoulder deck), with a slow shimmer
      const s = top(fx), up = 1 / Math.hypot(1, (top(fx + .02) - top(fx - .02)) / .04 * .62);
      const glow = (night ? .38 : .7) * up ** 3 * Math.exp(-Math.max(0, s - fy) / .16) * (1 + .06 * Math.sin(T * .4 + fx * 5));
      const d = Math.hypot(lx / 1.3, ly * .62) / .045; // distance in dots, stretched to match the wide light
      const halo = (.4 + .4 * brake) * Math.exp(-Math.max(0, d - 1) / (1.2 + .5 * brake));
      const glass = Math.abs(fx) < .3 && fy > .6 && fy < s - .06
        ? (night ? .1 : .2) * Math.exp(-(((fx + (fy - .76) * .9 + .04) / .05) ** 2)) : 0;
      return [Math.min(.95, .03 + glow + halo + glass), halo > .6];
    },
  };
})();
