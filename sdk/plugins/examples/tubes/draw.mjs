// Draws the numerals of this example and writes digits.h:  node draw.mjs
// Change the strokes, run it again and build the plugin. The shapes follow the wire numerals that
// lahirunirmalx drew for OpenOSC (GitHub #776).
import {writeFileSync} from "node:fs";

const Width = 32, Height = 60;                             // A cell of the atlas.
const Box = {x: 4.5, y: 4.5, width: 23, height: 51};       // The strokes' centre lines. The rest is for the glow.

// A numeral is a list of lines through points, 0..1 across the box and down it.
const arc = (cx, cy, rx, ry, from, to, steps = 40) => Array.from({length: steps + 1}, (_, i) => {
    const angle = (from + (to - from) * i / steps) * Math.PI / 180;
    return [cx + rx * Math.cos(angle), cy + ry * Math.sin(angle)];
});
const six = [arc(.5, .69, .5, .31, 0, 360), arc(1.02, .69, 1.02, .67, 180, 252)];
const numerals = [
    [arc(.5, .5, .5, .5, 0, 360)],
    [[[.26, .18], [.56, 0], [.56, 1]]],
    [[...arc(.5, .28, .5, .28, 195, 398), [0, 1], [1, 1]]],
    [[[.04, 0], [.96, 0], [.42, .4], ...arc(.5, .7, .5, .3, 260, 515)]],
    [[[.74, 1], [.74, 0], [0, .7], [1, .7]]],
    [[[.92, 0], [.14, 0], [.08, .44], ...arc(.5, .68, .5, .32, 220, 510)]],
    six,
    [[[0, 0], [1, 0], [.34, 1]]],
    [arc(.5, .24, .42, .24, 0, 360), arc(.5, .73, .5, .27, 0, 360)],
    six.map(line => line.map(([x, y]) => [1 - x, 1 - y])),
];

const segments = numeral => numeral.flatMap(line => {
    const points = line.map(([x, y]) => [Box.x + x * Box.width, Box.y + y * Box.height]);
    return points.slice(1).map((end, i) => [points[i], end]);
});
const distance = (x, y, lines) => Math.min(...lines.map(([[ax, ay], [bx, by]]) => {
    const dx = bx - ax, dy = by - ay;
    const t = Math.max(0, Math.min(1, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy || 1)));
    return Math.hypot(ax + t * dx - x, ay + t * dy - y);
}));

// A pixel of a numeral is one hexadecimal digit: 8..f the wire with its soft edge, 1..7 the glow around it.
const Wire = 1.4, Glow = 2.6;
const level = d => d < Wire + .5 ? 8 + Math.round(7 * Math.min(1, Wire + .5 - d)) : Math.max(0, Math.ceil(7 * (1 - (d - Wire - .5) / Glow)));
// All ten wires together, unlit and thinner: one digit from 0 to 3.
const Unlit = .8;
const faint = d => Math.round(3 * Math.max(0, Math.min(1, Unlit + .5 - d)));

const rows = (lines, pixel) => Array.from({length: Height}, (_, y) =>
    Array.from({length: Width}, (_, x) => pixel(distance(x + .5, y + .5, lines))));
const words = (row, base, size) => Array.from({length: Width / size}, (_, i) =>
    `0x${parseInt(row.slice(i * size, (i + 1) * size).map(v => v.toString(base)).join(""), base).toString(16).padStart(size * Math.log2(base) / 4, "0")}`).join(", ");
const table = (lines, pixel, base, size, indent) => rows(lines, pixel).map(row => `${indent}{${words(row, base, size)}},\n`).join("");

writeFileSync(new URL("digits.h", import.meta.url), `/* Written by draw.mjs. */
#include <stdint.h>

/* One hexadecimal digit is one pixel. */
static const uint16_t lit[${numerals.length}][${Height}][${Width / 4}] = {
${numerals.map((numeral, i) => `    { /* ${i} */\n${table(segments(numeral), level, 16, 4, "        ")}    },\n`).join("")}};

/* Two bits are one pixel. */
static const uint32_t unlit[${Height}][${Width / 16}] = {
${table(numerals.flatMap(segments), faint, 4, 16, "    ")}};
`);
