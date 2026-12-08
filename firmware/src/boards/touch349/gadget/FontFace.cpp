#ifdef BOARD_TOUCH349

#include "FontFace.h"
#include "Vfd.h"

namespace font_face {
// One glyph: x = its left edge from the pen (italics reach back), w = bitmap columns, adv = pen advance, off = its first
// byte in the font's data. The bitmap is h rows of 4-bit coverage, two pixels a byte (high nibble first), each row
// padded to a whole byte.
struct Glyph {
  uint16_t cp;
  int16_t x;
  uint8_t w, adv;
  uint32_t off;
};
struct Font {
  uint8_t h, n;
  const Glyph *glyphs;
  const uint8_t *data;
};
}  // namespace font_face

#if __has_include("FontFaceData.h")
#include "FontFaceData.h"
#define HAVE_FONT_FACE 1
#endif

#ifndef HAVE_FONT_FACE

bool FontFace_Available() { return false; }
const char *FontFace_Name() { return ""; }
void FontFace_Draw(const ClockFace &) {}

#else

using namespace font_face;

bool FontFace_Available() { return true; }
const char *FontFace_Name() { return FONT_FACE_NAME; }

namespace {

uint16_t mix(uint16_t a, uint16_t b, int k)  // k 0..255: from a to b
{
  int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t)(((ar + (br - ar) * k / 255) << 11) | ((ag + (bg - ag) * k / 255) << 5) | (ab + (bb - ab) * k / 255));
}

uint32_t nextCp(const char *&s)
{
  uint8_t c = *s++;
  if (c < 128) return c;
  int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
  uint32_t cp = c & (0x3f >> n);
  while (n-- && *s) cp = (cp << 6) | (*s++ & 0x3f);
  return cp;
}

const Glyph *find(const Font &f, uint32_t cp)
{
  // capitals only: a-z, and the Turkish ç ö ü ğ ş ı of the long weekday names
  if (cp >= 'a' && cp <= 'z') cp -= 32;
  else if (cp == 0xe7 || cp == 0xf6 || cp == 0xfc) cp -= 32;  // ç ö ü
  else if (cp == 0x11f || cp == 0x15f) cp -= 1;                // ğ ş
  else if (cp == 0x131) cp = 'I';                              // ı
  for (int i = 0; i < f.n; i++)
    if (f.glyphs[i].cp == cp) return &f.glyphs[i];
  return nullptr;
}

// Blends one glyph into the canvas with its pen at x, its box's top at y. color(row) gives the ink of each row.
template <typename Ink>
void glyph(const Font &f, const Glyph &g, int x, int y, Ink color)
{
  uint16_t *cv = vfd::canvas();
  const int stride = (g.w + 1) / 2;
  for (int r = 0; r < f.h; r++) {
    int py = y + r;
    if ((unsigned)py >= (unsigned)vfd::H) continue;
    const uint8_t *row = f.data + g.off + r * stride;
    uint16_t ink = color(r);
    for (int c = 0; c < g.w; c++) {
      int a = (row[c >> 1] >> (c & 1 ? 0 : 4)) & 15;
      int px = x + g.x + c;
      if (!a || (unsigned)px >= (unsigned)vfd::W) continue;
      uint16_t &d = cv[py * vfd::W + px];
      d = a == 15 ? ink : mix(d, ink, a * 17);
    }
  }
}

// A line of text in f, all glyphs in one color; returns the width.
int text(const Font &f, const char *s, int x, int y, uint16_t color, bool draw = true)
{
  int pen = x;
  const Glyph *space = find(f, ' ');
  while (*s) {
    const Glyph *g = find(f, nextCp(s));
    if (!g) g = space;
    if (!g) continue;
    if (draw) glyph(f, *g, pen, y, [color](int) { return color; });
    pen += g->adv;
  }
  return pen - x;
}

// Digits in fixed cells (the time does not shift as it changes), each glyph centered in its cell; returns the width.
int digits(const Font &f, const char *s, int x, int y, uint16_t (*color)(int row), bool glow, bool draw = true)
{
  int cell = 0;
  for (char d = '0'; d <= '9'; d++)
    if (const Glyph *g = find(f, d)) cell = max(cell, (int)g->adv);
  int pen = x;
  for (const char *p = s; *p; p++) {
    const Glyph *g = find(f, (uint8_t)*p);
    int w = *p == ':' && g ? g->adv : cell;
    if (g && draw) {
      int gx = pen + (w - g->adv) / 2;
      if (glow) {  // a thin ring: the glyph in the glow color, 2 px round, under the glyph itself
        static const int8_t RING[][2] = { { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 }, { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } };
        for (const auto &o : RING) glyph(f, *g, gx + o[0], y + o[1], [](int) { return GLOW; });
      }
      glyph(f, *g, gx, y, color);
    }
    pen += w;
  }
  return pen - x;
}

// The big digits' ink: TOP down to MID at half height, then down to BOTTOM.
uint16_t bigInk(int row)
{
  int t = row * 255 / max(1, BIG.h - 1);
  return t < 128 ? mix(TOP, MID, t * 2) : mix(MID, BOTTOM, (t - 128) * 2);
}

uint16_t topInk(int) { return TOP; }
uint16_t dimInk(int) { return DIM; }

const char *const BELL[] = { "...#...", "..###..", ".#####.", ".#####.", ".#####.", "#######", "...#..." };
const char *const BOLT[] = { "..##", ".##.", "####", ".##.", "##.." };

}  // namespace

void FontFace_Draw(const ClockFace &f)
{
  vfd::clear(BG);
  // The time, left, in the room the other faces give it; a seconds bar under it.
  const int TX = 12, TY = 22;
  int tw = digits(BIG, f.time.c_str(), TX, TY, bigInk, true, false);
  digits(BIG, f.time.c_str(), TX, TY, bigInk, true);
  int by = TY + BIG.h + 10;
  vfd::rect(TX, by, tw, 2, GLOW);
  vfd::rect(TX, by, tw * (f.second + 1) / 60, 2, MID);

  // Under the bar: 12-hour period, battery, a newer release.
  int x = TX, ly = by + 8;
  if (f.period != "24H") x += text(TEXT, f.period.c_str(), x, ly, DIM) + 16;
  if (f.battery >= 0) {
    String b = String(constrain(f.battery, 0, 100)) + "%";
    x += text(TEXT, b.c_str(), x, ly, f.battery <= 15 ? TOP : DIM) + 6;
    if (f.charging) vfd::sprite(BOLT, 5, x, ly + 4, 2, MID);
    x += 22;
  }
  if (f.update.length()) text(TEXT, f.update.c_str(), x, ly, MID);

  // The right column, as on the other faces: day, date, a rule, the bell and the alarm's days, the alarm time.
  const int RX = 488;
  vfd::rect(RX - 14, 18, 1, 136, GLOW);
  text(TEXT, f.weekday.c_str(), RX, 12, TOP);
  text(TEXT, f.calendar_date.c_str(), RX, 40, MID);
  vfd::rect(RX, 74, 140, 1, GLOW);
  vfd::sprite(BELL, 7, 492, 94, 2, f.alarm_lit ? TOP : DIM);
  String head = f.ringing ? f.alarm : f.alarm_days;  // "WAKE UP!" while it rings
  text(TEXT, head.c_str(), 512, 90, f.alarm_lit ? TOP : DIM);
  digits(ALARM, f.alarm_time.c_str(), RX, 124, f.alarm_on ? topInk : dimInk, false);
}

#endif  // HAVE_FONT_FACE
#endif  // BOARD_TOUCH349
