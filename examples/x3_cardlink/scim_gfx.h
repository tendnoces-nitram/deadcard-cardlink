// Scimitar X3 — minimal 1bpp framebuffer text/shape renderer for the FreeInk framebuffer.
// Fonts = Adafruit-GFX-format (GFXfont/GFXglyph); glyph bitmaps blitted straight into the
// display's 1bpp buffer (bit 1 = white, MSB = leftmost pixel, matching UC8253-X3 RAM).
#pragma once
#include <Arduino.h>
#include "fonts/gfxfont.h"

static uint8_t *g_fb = nullptr;
static uint16_t g_fbw = 0, g_fbh = 0, g_fbwb = 0;

static inline void gfx_bind(uint8_t *fb, uint16_t w, uint16_t h) { g_fb = fb; g_fbw = w; g_fbh = h; g_fbwb = w / 8; }

// WHICH WAY UP. Everything is drawn in LOGICAL x,y; gfx_px turns it onto the panel.
//   0 = landscape   1 = portrait (the landscape RIGHT edge is at the bottom)   2 = landscape upside down   3 = portrait the other way
// ⛔ Draw with gfx_w() / gfx_h(), never the panel's own width and height.
static uint8_t g_rot = 0;
static inline void gfx_rot(uint8_t r) { g_rot = r & 3; }
static inline int gfx_w() { return (g_rot & 1) ? g_fbh : g_fbw; }
static inline int gfx_h() { return (g_rot & 1) ? g_fbw : g_fbh; }

static inline void gfx_px(int lx, int ly, bool black) {
  int x = lx, y = ly;
  if (g_rot == 1)      { x = ly;             y = g_fbh - 1 - lx; }
  else if (g_rot == 2) { x = g_fbw - 1 - lx; y = g_fbh - 1 - ly; }
  else if (g_rot == 3) { x = g_fbw - 1 - ly; y = lx; }
  if (!g_fb || x < 0 || y < 0 || x >= g_fbw || y >= g_fbh) return;
  uint8_t m = 0x80 >> (x & 7);
  uint32_t i = (uint32_t)y * g_fbwb + (x >> 3);
  if (black) g_fb[i] &= ~m; else g_fb[i] |= m;
}
static void gfx_fill_rect(int x, int y, int w, int h, bool black) {
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++) gfx_px(xx, yy, black);
}
static void gfx_rect(int x, int y, int w, int h, int t, bool black) {   // outline, thickness t
  gfx_fill_rect(x, y, w, t, black);
  gfx_fill_rect(x, y + h - t, w, t, black);
  gfx_fill_rect(x, y, t, h, black);
  gfx_fill_rect(x + w - t, y, t, h, black);
}
static void gfx_hline(int x, int y, int w, bool black) { gfx_fill_rect(x, y, w, 1, black); }

// Bresenham line (used by the wind compass pointer). w = stroke thickness (drawn as filled dots).
static void gfx_line(int x0, int y0, int x1, int y1, int w, bool black) {
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
  int r = w / 2;
  for (;;) {
    if (w <= 1) gfx_px(x0, y0, black); else gfx_fill_rect(x0 - r, y0 - r, w, w, black);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}
// Circle outline (midpoint), 8-way symmetry. For the compass ring / degree mark.
static void gfx_circle(int cx, int cy, int r, bool black) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    gfx_px(cx+x,cy+y,black); gfx_px(cx+y,cy+x,black); gfx_px(cx-y,cy+x,black); gfx_px(cx-x,cy+y,black);
    gfx_px(cx-x,cy-y,black); gfx_px(cx-y,cy-x,black); gfx_px(cx+y,cy-x,black); gfx_px(cx+x,cy-y,black);
    y++; if (err < 0) err += 2*y + 1; else { x--; err += 2*(y - x) + 1; }
  }
}
// Filled disc (solid dot).
static void gfx_fill_disc(int cx, int cy, int r, bool black) {
  for (int y = -r; y <= r; y++) {
    int w = (int)(sqrtf((float)(r * r - y * y)) + 0.5f);
    gfx_fill_rect(cx - w, cy + y, 2 * w + 1, 1, black);
  }
}
// Filled triangle (barycentric over the bounding box — fine for the small arrowhead). Any winding.
static void gfx_fill_tri(int ax, int ay, int bx, int by, int cx, int cy, bool black) {
  int minx = min(ax, min(bx, cx)), maxx = max(ax, max(bx, cx));
  int miny = min(ay, min(by, cy)), maxy = max(ay, max(by, cy));
  int d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
  if (d == 0) return;
  for (int y = miny; y <= maxy; y++)
    for (int x = minx; x <= maxx; x++) {
      float l0 = (float)((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / d;
      float l1 = (float)((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / d;
      float l2 = 1.0f - l0 - l1;
      if (l0 >= 0 && l1 >= 0 && l2 >= 0) gfx_px(x, y, black);
    }
}
// Degree ring (superscript °) at the top-right of a number. rad ~4 for 24pt text, ~7 for 48pt.
static void gfx_degree(int x, int capTopY, int rad, bool black) {
  gfx_circle(x + rad, capTopY + rad, rad, black);
  gfx_circle(x + rad, capTopY + rad, rad - 1, black);
  if (rad >= 6) gfx_circle(x + rad, capTopY + rad, rad - 2, black);   // thicker ring at big size
}

// Draw one glyph; returns x advance. Adafruit GFX semantics: (x,y) = cursor on the BASELINE.
// sc = integer pixel scale (1 = native; 2 = double-size for a genuinely-bigger hero number
// beyond the 24pt stock font ceiling — each source pixel becomes an sc x sc block).
static int gfx_glyph(const GFXfont *f, uint8_t c, int x, int y, bool black, int sc = 1) {
  if (c < pgm_read_byte(&f->first) || c > pgm_read_byte(&f->last)) return 0;
  GFXglyph *g = (GFXglyph *)pgm_read_ptr(&f->glyph) + (c - pgm_read_byte(&f->first));
  const uint8_t *bmp = (const uint8_t *)pgm_read_ptr(&f->bitmap);
  uint16_t bo = pgm_read_word(&g->bitmapOffset);
  uint8_t w = pgm_read_byte(&g->width), h = pgm_read_byte(&g->height);
  int8_t xo = (int8_t)pgm_read_byte(&g->xOffset), yo = (int8_t)pgm_read_byte(&g->yOffset);
  uint8_t bits = 0, bit = 0;
  for (uint8_t yy = 0; yy < h; yy++)
    for (uint8_t xx = 0; xx < w; xx++) {
      if (!(bit++ & 7)) bits = pgm_read_byte(&bmp[bo++]);
      if (bits & 0x80) {
        if (sc == 1) gfx_px(x + xo + xx, y + yo + yy, black);
        else         gfx_fill_rect(x + (xo + xx) * sc, y + (yo + yy) * sc, sc, sc, black);
      }
      bits <<= 1;
    }
  return (int8_t)pgm_read_byte(&g->xAdvance) * sc;
}
static void gfx_text(const GFXfont *f, const char *s, int x, int y, bool black, int sc = 1) {   // y = baseline
  while (*s) x += gfx_glyph(f, (uint8_t)*s++, x, y, black, sc);
}
static int gfx_text_w(const GFXfont *f, const char *s, int sc = 1) {
  int w = 0;
  while (*s) {
    uint8_t c = (uint8_t)*s++;
    if (c < pgm_read_byte(&f->first) || c > pgm_read_byte(&f->last)) continue;
    GFXglyph *g = (GFXglyph *)pgm_read_ptr(&f->glyph) + (c - pgm_read_byte(&f->first));
    w += (int8_t)pgm_read_byte(&g->xAdvance);
  }
  return w * sc;
}
static void gfx_text_center(const GFXfont *f, const char *s, int cx, int y, bool black, int sc = 1) {
  gfx_text(f, s, cx - gfx_text_w(f, s, sc) / 2, y, black, sc);
}
static void gfx_text_right(const GFXfont *f, const char *s, int xr, int y, bool black, int sc = 1) {
  gfx_text(f, s, xr - gfx_text_w(f, s, sc), y, black, sc);
}
// Vertical text along the landscape RIGHT edge, rotated so it reads left-to-right when the
// device is held PORTRAIT (landscape-right edge = portrait-bottom). x = baseline column
// (letter bottoms toward the edge), y = start (flows upward). If it reads upside-down on
// hardware, the transform signs flip — one-line fix.
static int gfx_glyph_v(const GFXfont *f, uint8_t c, int x, int y, bool black) {
  if (c < pgm_read_byte(&f->first) || c > pgm_read_byte(&f->last)) return 0;
  GFXglyph *g = (GFXglyph *)pgm_read_ptr(&f->glyph) + (c - pgm_read_byte(&f->first));
  const uint8_t *bmp = (const uint8_t *)pgm_read_ptr(&f->bitmap);
  uint16_t bo = pgm_read_word(&g->bitmapOffset);
  uint8_t w = pgm_read_byte(&g->width), h = pgm_read_byte(&g->height);
  int8_t xo = (int8_t)pgm_read_byte(&g->xOffset), yo = (int8_t)pgm_read_byte(&g->yOffset);
  uint8_t bits = 0, bit = 0;
  for (uint8_t yy = 0; yy < h; yy++)
    for (uint8_t xx = 0; xx < w; xx++) {
      if (!(bit++ & 7)) bits = pgm_read_byte(&bmp[bo++]);
      if (bits & 0x80) gfx_px(x + (yo + yy), y - (xo + xx), black);   // glyph-x -> screen -y (flows up), glyph-y -> screen +x (bottoms at edge)
      bits <<= 1;
    }
  return (int8_t)pgm_read_byte(&g->xAdvance);
}
static void gfx_text_v(const GFXfont *f, const char *s, int x, int y, bool black) {
  while (*s) y -= gfx_glyph_v(f, (uint8_t)*s++, x, y, black);
}
