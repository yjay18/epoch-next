/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

CARS['retro'] = { // 80s boxy estate: upright square rear, tall corner lights, chrome bumper, roof rack
  label: 'Retro', width: .15, aspect: .92, lights: [[-.42, .4], [.42, .4]],
  path(g, X, Y) {
    const box = (x0, y0, x1, y1) => g.rect(X(x0), Y(y1), X(x1) - X(x0), Y(y0) - Y(y1)); // same winding as the body, so overlaps stay filled
    g.beginPath(); // body traced clockwise on screen: roof, right side, bottom, left side
    g.moveTo(X(-.4), Y(.86)); g.lineTo(X(.4), Y(.86)); g.quadraticCurveTo(X(.46), Y(.86), X(.46), Y(.8));
    g.lineTo(X(.48), Y(.54)); g.lineTo(X(.5), Y(.52)); g.lineTo(X(.5), Y(.14)); g.lineTo(X(-.5), Y(.14));
    g.lineTo(X(-.5), Y(.52)); g.lineTo(X(-.48), Y(.54)); g.lineTo(X(-.46), Y(.8)); g.quadraticCurveTo(X(-.46), Y(.86), X(-.4), Y(.86));
    g.closePath();
    box(-.55, .08, .55, .2); // chrome bumper, a touch wider than the body
    box(-.46, 0, -.3, .12); box(.3, 0, .46, .12); // tyres
    box(-.58, .54, -.46, .62); box(.46, .54, .58, .62); // door mirrors
    box(-.44, .82, -.34, .97); box(.34, .82, .44, .97); box(-.52, .93, .52, 1); // roof rack: two feet and a crossbar, with road showing beneath
  },
  tone(fx, fy, edge, { night: n, brake }) {
    const ax = Math.abs(fx), k = n ? .5 : 1;
    if (fy > .865) return [n && edge ? .25 : .02]; // rack stays a dark bar against the bright road
    if (ax > .35 && ax < .52 && fy > .21 && fy < .5) { // tall corner light blocks
      if (fy > .35) return [1, true];
      if (fy > .3) return [.04]; // divider
      return [.45 + brake * .55, brake > .3]; // lower section joins in on the brake
    }
    if (fy > .07 && fy < .21 && ax < .56) return [(.55 + (fy - .08) * 2.6) * k + brake * .12]; // chrome, brightest along its top
    if (ax < .14 && fy > .24 && fy < .33) return [n ? .45 : .34]; // number plate
    if (ax < .33 && fy > .57 && fy < .76) { // upright rear glass holding a little sky, framed by dark pillars
      if (Math.abs(fx + .14 - (fy - .66) * .8) < .05 || Math.abs(fx + .02 - (fy - .66) * .8) < .025) return [.55 * k]; // twin glints
      return [(.16 + (fy - .57) * .5) * (n ? .9 : 1)];
    }
    if (edge) return [(fy < .08 ? .42 : .62) * k];
    return [.02];
  },
};
