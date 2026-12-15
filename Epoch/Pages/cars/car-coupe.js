/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

CARS['coupe'] = { // low fastback: haunches wider than the cabin, one light strip edge to edge
  label: 'Coupe', width: .17, aspect: .5, lights: [[-.48, .51], [.48, .51]],
  path(g, X, Y) {
    // right half from the bumper corner up to the roof crown as [cx, cy, x, y] curves; the left half mirrors it
    const S = [[.46, .12], [.55, .13, .555, .28], [.585, .38, .575, .5], [.565, .64, .45, .665], [.37, .67, .35, .71], [.31, .93, .17, .985], [.08, 1, 0, 1]];
    g.beginPath(); g.moveTo(X(-.46), Y(.12)); g.lineTo(X(.46), Y(.12));
    for (const [cx, cy, x, y] of S.slice(1)) g.quadraticCurveTo(X(cx), Y(cy), X(x), Y(y));
    for (let i = S.length - 1; i > 0; i--) { const p = S[i - 1]; g.quadraticCurveTo(X(-S[i][0]), Y(S[i][1]), X(-p[p.length - 2]), Y(p[p.length - 1])); }
    g.closePath();
    // tyres stop at the body line: overlapping would cancel out under the nonzero fill
    g.rect(X(.33), Y(.12), X(.52) - X(.33), Y(0) - Y(.12)); g.rect(X(-.52), Y(.12), X(-.33) - X(-.52), Y(0) - Y(.12));
  },
  tone(fx, fy, edge, { night: n, brake }) {
    const ax = Math.abs(fx), k = n ? .5 : 1;
    if (fy > .46 && fy < .56) return [ax > .4 ? 1 : .72 + brake * .28, true]; // the strip; its ends burn brightest
    if (brake > .05 && fy > .86 && fy < .97 && ax < .13) return [brake, brake > .4]; // high-mount stop light
    if (edge) return [k * (fy < .21 ? .3 : fy < .4 ? .5 : .66)]; // rim light, strongest over the haunches and roof
    if (Math.abs(fy - .51) < .13) return [.02 + brake * .45]; // bloom around the strip when braking
    if (fy > .72 && fy < .93 && ax < .26 - (fy - .71) * .62) return [k * (.14 + (fy - .72) * 1.4)]; // sloped glass catching more sky near the top
    if (fy > .22 && fy < .32 && Math.abs(ax - .15) < .06) return [k * .42]; // twin exhaust tips, kept above the bumper rim row
    return [.02];
  },
};
