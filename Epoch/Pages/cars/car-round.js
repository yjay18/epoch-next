/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

{
  const A = .88; // aspect; tone() scales fy by it so lights and windows come out round in pixels
  CARS.round = {
    label: 'Round', width: .15, aspect: A, lights: [[-.48, .38], [.48, .38]],
    path(g, X, Y) {
      g.beginPath(); // traced clockwise like rect(), so the tyres add to the body instead of cutting holes
      g.moveTo(X(-.5), Y(.12));
      g.quadraticCurveTo(X(-.6), Y(.13), X(-.6), Y(.3)); // left fender bulge
      g.quadraticCurveTo(X(-.6), Y(.53), X(-.47), Y(.55));
      g.quadraticCurveTo(X(-.44), Y(.56), X(-.44), Y(.62)); // step in where fender meets body
      g.bezierCurveTo(X(-.46), Y(.86), X(-.26), Y(1), X(0), Y(1)); // bubble roof
      g.bezierCurveTo(X(.26), Y(1), X(.46), Y(.86), X(.44), Y(.62));
      g.quadraticCurveTo(X(.44), Y(.56), X(.47), Y(.55));
      g.quadraticCurveTo(X(.6), Y(.53), X(.6), Y(.3));
      g.quadraticCurveTo(X(.6), Y(.13), X(.5), Y(.12));
      g.closePath();
      for (const s of [-1, 1]) g.rect(X(s * .44 - .1), Y(.14), X(.2) - X(0), Y(0) - Y(.14)); // tyres
    },
    tone(fx, fy, edge, { night: n, brake }) {
      const k = n ? .5 : 1, ax = Math.abs(fx), dl = Math.hypot(ax - .48, (fy - .38) * A);
      if (dl < .07 + brake * .025) return [1, true]; // round tail lights, swelling on the brake
      if (edge) return [(fy < .16 ? .24 : .62) * k]; // rim light; tyres and underside stay in shadow
      if (dl < .12 + brake * .02) return [.22 * k + brake * .55]; // chrome bezel glows on the brake
      if (Math.hypot((ax - .11) / .075, (fy - .8) / .085) < 1) return [(.2 + (fy - .72) * 2.2) * k]; // split oval window, sky brighter at the top
      if (fy > .17 && fy < .235 && ax < .5) return [.45 * k]; // bumper bar
      if (fy > .6 && fy < .67 && ax < .12) return [.22 * k]; // engine-lid louvres
      if (fy > .2 && Math.abs(Math.hypot(ax - .66, (fy - .2) * A) - .38) < .03) return [.2 * k]; // seam of the bolt-on fender
      return [.02];
    },
  };
}
