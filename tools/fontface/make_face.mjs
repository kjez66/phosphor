#!/usr/bin/env node
// Makes the font clock face (Settings > Clock face) from a TrueType or OpenType font: the time's digits, the alarm
// time's digits and a small set of capitals for the date and alarm labels, sampled from the font's outlines into 4-bit
// coverage (16 levels, so the board can blend the edges), plus the face's colors.
//
//   cd tools/fontface && npm install && cd ../..
//   node tools/fontface/make_face.mjs path/to/font.ttf --name "MY FONT"
//
// Writes firmware/src/boards/touch349/gadget/FontFaceData.h. That file is not in git (fonts are often licensed for
// personal use only); without it the firmware builds as before and the clock face setting offers only the theme.
//
// Colors (RGB hex): --bg, --top, --mid, --low (the digits' gradient, top to bottom), --glow (a thin ring round the
// digits, the rules), --dim (what is off). The defaults are a dark teal palette. --big, --alarm and --text set the
// cap height in pixels of the three sizes. --lower draws the letters with the font's lower-case glyphs (see glyphFor).
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import opentype from 'opentype.js';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
const OUT = path.join(ROOT, 'firmware/src/boards/touch349/gadget/FontFaceData.h');

const args = process.argv.slice(2);
const opt = { name: 'FONT', bg: '#000203', top: '#01c4bb', mid: '#00a7a3', low: '#017d83', glow: '#00424e', dim: '#00606d',
              big: 96, alarm: 30, text: 15, lower: false };
const FLAGS = new Set(['lower']);  // options without a value
let fontPath = null;
for (let i = 0; i < args.length; i++) {
  if (!args[i].startsWith('--')) fontPath = args[i];
  else if (FLAGS.has(args[i].slice(2))) opt[args[i].slice(2)] = true;
  else opt[args[i].slice(2)] = args[++i];
}
if (!fontPath) {
  console.error('usage: node tools/fontface/make_face.mjs font.ttf [--name NAME] [--bg #rrggbb ...]');
  process.exit(1);
}
const font = opentype.loadSync(fontPath);
const name = String(opt.name).toUpperCase().replace(/[^A-Z0-9 .\-]/g, '').slice(0, 16) || 'FONT';

// Letters the font may lack, drawn with their base letter instead.
const FALLBACK = { 'Ğ': 'G', 'İ': 'I', 'Ş': 'S', 'Ç': 'C', 'Ö': 'O', 'Ü': 'U', '°': 'O' };
const has = (ch) => font.charToGlyph(ch).index !== 0 || ch === ' ';
// The face shows capitals. With --lower, a letter is drawn with the font's lower-case glyph when it has one: some
// display fonts put their plain alphabet there and logos or swashes on the capitals.
const lowerOf = (c) => (/^[A-ZÇÖÜ]$/.test(c) ? c.toLowerCase() : null);
const glyphFor = (ch) => {
  const tries = [];
  for (const c of [ch, FALLBACK[ch]].filter(Boolean)) {
    if (opt.lower && lowerOf(c)) tries.push(lowerOf(c));
    tries.push(c);
  }
  return font.charToGlyph(tries.find(has) || ch);
};
const CAP = font.charToGlyph('0').getBoundingBox().y2;  // the digits' height sets the scale

// Outline edges of a glyph in font units (y up), curves cut into short lines.
function edges(glyph) {
  const E = [];
  let sx = 0, sy = 0, cx = 0, cy = 0;
  const line = (x0, y0, x1, y1) => { if (y0 !== y1) E.push([x0, y0, x1, y1]); };
  for (const c of glyph.path.commands) {
    if (c.type === 'M') { sx = cx = c.x; sy = cy = c.y; }
    else if (c.type === 'L') { line(cx, cy, c.x, c.y); cx = c.x; cy = c.y; }
    else if (c.type === 'Q' || c.type === 'C') {
      let px = cx, py = cy;
      for (let i = 1; i <= 16; i++) {
        const t = i / 16, u = 1 - t;
        const x = c.type === 'Q' ? u * u * cx + 2 * u * t * c.x1 + t * t * c.x
                                 : u * u * u * cx + 3 * u * u * t * c.x1 + 3 * u * t * t * c.x2 + t * t * t * c.x;
        const y = c.type === 'Q' ? u * u * cy + 2 * u * t * c.y1 + t * t * c.y
                                 : u * u * u * cy + 3 * u * u * t * c.y1 + 3 * u * t * t * c.y2 + t * t * t * c.y;
        line(px, py, x, y);
        px = x; py = y;
      }
      cx = c.x; cy = c.y;
    } else if (c.type === 'Z') { line(cx, cy, sx, sy); cx = sx; cy = sy; }
  }
  return E;
}
function inside(E, x, y) {  // nonzero winding
  let w = 0;
  for (const [x0, y0, x1, y1] of E)
    if ((y0 <= y) !== (y1 <= y) && x0 + (y - y0) * (x1 - x0) / (y1 - y0) > x) w += y1 > y0 ? 1 : -1;
  return w !== 0;
}

// One size: every glyph of `chars` in a common box (the tallest and deepest of them), cap height `cap` px.
function makeFont(id, chars, cap) {
  const s = cap / CAP;
  const list = [...new Set(chars)];
  let top = -Infinity, bottom = Infinity;
  for (const ch of list) {
    if (ch === ' ') continue;
    const bb = glyphFor(ch).getBoundingBox();
    top = Math.max(top, bb.y2);
    bottom = Math.min(bottom, bb.y1);
  }
  const h = Math.ceil((top - bottom) * s);
  const glyphs = [], data = [];
  for (const ch of list) {
    const g = glyphFor(ch), adv = Math.round(g.advanceWidth * s);
    if (ch === ' ' || !g.path.commands.length) {
      glyphs.push({ cp: ch.codePointAt(0), x: 0, w: 0, adv, off: data.length });
      continue;
    }
    const bb = g.getBoundingBox(), E = edges(g);
    const x0 = Math.floor(bb.x1 * s), w = Math.max(1, Math.ceil(bb.x2 * s) - x0);
    const off = data.length;
    for (let r = 0; r < h; r++) {
      const row = [];
      for (let c = 0; c < w; c++) {
        let n = 0;
        for (let j = 0; j < 4; j++)
          for (let i = 0; i < 4; i++)
            if (inside(E, (x0 + c + (i + 0.5) / 4) / s, top - (r + (j + 0.5) / 4) / s)) n++;
        row.push(Math.round(n * 15 / 16));
      }
      if (w & 1) row.push(0);
      for (let c = 0; c < row.length; c += 2) data.push(row[c] << 4 | row[c + 1]);
    }
    glyphs.push({ cp: ch.codePointAt(0), x: x0, w, adv, off });
  }
  glyphs.sort((a, b) => a.cp - b.cp);
  return { id, h, glyphs, data };
}

const hex565 = (h) => {
  const m = /^#?([0-9a-f]{6})$/i.exec(h);
  if (!m) throw new Error(`not a color: ${h}`);
  const v = parseInt(m[1], 16), r = v >> 16, g = (v >> 8) & 255, b = v & 255;
  return '0x' + ((r >> 3) << 11 | (g >> 2) << 5 | b >> 3).toString(16).padStart(4, '0');
};

const fonts = [
  makeFont('BIG', '0123456789:', Number(opt.big)),
  makeFont('ALARM', '0123456789:-', Number(opt.alarm)),
  makeFont('TEXT', ' !%+-./0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZÇĞİÖŞÜ', Number(opt.text)),
];

const out = [
  `// Generated by tools/fontface/make_face.mjs from ${path.basename(fontPath)}. Do not edit; not in git.`,
  '#pragma once',
  `#define FONT_FACE_NAME "${name}"`,
  'namespace font_face {',
];
let total = 0;
for (const f of fonts) {
  out.push(`static const uint8_t ${f.id}_DATA[] = {`);
  for (let i = 0; i < f.data.length; i += 24)
    out.push('  ' + f.data.slice(i, i + 24).map((v) => '0x' + v.toString(16).padStart(2, '0')).join(',') + ',');
  if (!f.data.length) out.push('  0,');
  out.push('};', `static const Glyph ${f.id}_GLYPHS[] = {`);
  for (const g of f.glyphs) out.push(`  { 0x${g.cp.toString(16).padStart(4, '0')}, ${g.x}, ${g.w}, ${g.adv}, ${g.off} },`);
  out.push('};', `static const Font ${f.id} = { ${f.h}, ${f.glyphs.length}, ${f.id}_GLYPHS, ${f.id}_DATA };`);
  total += f.data.length + f.glyphs.length * 10;
}
out.push(`constexpr uint16_t BG = ${hex565(opt.bg)}, TOP = ${hex565(opt.top)}, MID = ${hex565(opt.mid)}, BOTTOM = ${hex565(opt.low)},`,
         `                   GLOW = ${hex565(opt.glow)}, DIM = ${hex565(opt.dim)};`,
         '}  // namespace font_face', '');
fs.writeFileSync(OUT, out.join('\n'));
const missing = [...'ÇĞİÖŞÜ'].filter((c) => !has(c));
console.log(`${path.relative(ROOT, OUT)}: "${name}", ${fonts.map((f) => `${f.id} ${f.h} px`).join(', ')}, ${(total / 1024).toFixed(1)} KB`);
if (missing.length) console.log(`drawn with their base letter (not in the font): ${missing.join(' ')}`);
