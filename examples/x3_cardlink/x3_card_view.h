// ============================================================================
//  X3 CARDLINK — what the X3 draws for a DEAD Card on DEAD OS 1.2.5 (CardLink 4, cardlink4.h).
//  Pure drawing on the bound framebuffer (scim_gfx.h): no radio, no hardware, so the
//  The stage card copies the DEAD Card's own: T / RNG / ELEV / WIND, the highlighted target's T cell inverted, every
//  target visible (up to 12 rows — no paging on a display with no touch). PORTRAIT or LANDSCAPE (scim_gfx.h gfx_rot):
//  everything here is drawn in logical x,y from gfx_w() / gfx_h().
//  The settings pages are here too, so the PC draws the same pages the unit shows.
// ============================================================================
#pragma once
#include "scim_gfx.h"
#include "fonts/FreeMonoBold24pt7b.h"
#include "fonts/FreeMonoBold18pt7b.h"
#include "fonts/FreeMonoBold12pt7b.h"
#include "fonts/FreeMono9pt7b.h"
#include "cardlink4.h"
#include "tsp_skull_x3.h"         // the 10SP skull (alpha = shape): the faint brand behind every page, as the DEAD Card

#define F_HUGE  (&FreeMonoBold24pt7b)
#define F_BIG   (&FreeMonoBold18pt7b)
#define F_MED   (&FreeMonoBold12pt7b)
#define F_SMALL (&FreeMono9pt7b)

// ---- tunables: one place for the geometry -----------------------------------------------------------------
static const int XV_PW = 792, XV_PH = 528;         // the panel itself (landscape)
struct XvLay {
  int W, H;
  int hdr, hdr2;                                   // header baselines (hdr2 = 0: one header line)
  int rule, colBase, rowsTop, rowsBot, footBase;
  int cxT, cxRng, cxElev, cxWind;
  int rowMax;                                      // a row never grows past this
  bool port;
};
static XvLay xv_lay() {
  XvLay L; L.W = gfx_w(); L.H = gfx_h(); L.port = L.H > L.W;
  if (!L.port) { L.hdr = 40; L.hdr2 = 0;  L.rule = 56; L.colBase = 80;  L.rowsTop = 90;  L.rowsBot = 498;      L.footBase = 518;
                 L.cxT = 70; L.cxRng = 232; L.cxElev = 452; L.cxWind = 664; L.rowMax = 96; }
  else         { L.hdr = 40; L.hdr2 = 82; L.rule = 98; L.colBase = 124; L.rowsTop = 134; L.rowsBot = L.H - 30; L.footBase = L.H - 10;
                 L.cxT = 46; L.cxRng = 140; L.cxElev = 280; L.cxWind = 434; L.rowMax = 160; }
  return L;
}
static int xv_cap(const GFXfont *f) { return f == F_HUGE ? 30 : f == F_BIG ? 22 : f == F_MED ? 16 : 11; }   // capital height

static void xv_tenths(char *b, size_t n, int v) {                      // "2.7", exactly as the DEAD Card printed it
  const int a = v < 0 ? -v : v;
  snprintf(b, n, "%s%d.%d", v < 0 ? "-" : "", a / 10, a % 10);
}
static void xv_wind(char *b, size_t n, int v) {                        // "R0.5" / "L0.6" / "0.0"
  if (v == 0) { snprintf(b, n, "0.0"); return; }
  const int a = v < 0 ? -v : v;
  snprintf(b, n, "%c%d.%d", v > 0 ? 'R' : 'L', a / 10, a % 10);
}
// The wind line in the header, built from the card's numbers the way the DEAD Card prints it: the effective wind
// when the direction is measured from the target ("EFF 7.0R"), the call itself when it is a compass direction or
// off target 1 ("8 @ 105").
static void xv_windline(char *b, size_t n, const Cl4Card *c) {
  if ((c->mode & CL4M_REF_MASK) == CL4M_REF_TGT) {
    const int e = c->eff_x10, a = e < 0 ? -e : e;
    if (e == 0) snprintf(b, n, "EFF 0.0"); else snprintf(b, n, "EFF %d.%d%c", a / 10, a % 10, e > 0 ? 'R' : 'L');
  } else {
    const int s = c->wind_spd_x10;
    if (s % 10) snprintf(b, n, "%d.%d @ %03d", s / 10, s % 10, (int)c->wind_dir);
    else        snprintf(b, n, "%d @ %03d", s / 10, (int)c->wind_dir);
  }
}
static void xv_name(char *out, size_t n, const char *in) {             // a 12-byte field is not always NUL terminated
  size_t k = 0;
  for (; k < CL4_NAME && k + 1 < n && in[k] >= 32 && in[k] <= 126; k++) out[k] = in[k];
  out[k] = 0;
}

// Centred text that wraps at word gaps to `maxw`. Returns the next line's baseline.
static int xv_wrap(const GFXfont *f, const char *s, int cx, int y, int maxw, int lh) {
  char line[100]; line[0] = 0;
  const char *p = s;
  while (*p) {
    char word[48]; int wl = 0;
    while (*p && *p != ' ' && wl < 47) word[wl++] = *p++;
    word[wl] = 0;
    while (*p == ' ') p++;
    char trial[100]; snprintf(trial, sizeof(trial), line[0] ? "%s %s" : "%s%s", line, word);
    if (line[0] && gfx_text_w(f, trial) > maxw) { gfx_text_center(f, line, cx, y, true); y += lh; snprintf(line, sizeof(line), "%s", word); }
    else snprintf(line, sizeof(line), "%s", trial);
  }
  if (line[0]) { gfx_text_center(f, line, cx, y, true); y += lh; }
  return y;
}

// ---- the faint background, copied from the DEAD Card ----
// e-ink is 1-bit, so "faint" = ONE dot per source pixel spread over the 2x footprint (reads as light grey).
// On a TEAMMATE's card the skull gives way to TEAM repeated on a slant: "this is not your dope" from any corner.
static const int   XV_TWM_SCALE = 2, XV_TWM_DOTS = 3;
static const float XV_TWM_ANGLE = -28.0f, XV_TWM_SLIDE = 0.37f;
static const int   XV_TWM_TW = 336, XV_TWM_TH = 112;
static uint8_t xv_twm_tile[(XV_TWM_TW / 8) * XV_TWM_TH];
static bool    xv_twm_ready = false;
static void xv_watermark(bool team) {
  if (!team) {
    const int sc = 2, x0 = gfx_w() / 2 - (TSP_SKULL_W * sc) / 2, y0 = (gfx_h() - TSP_SKULL_H * sc) / 2;
    for (int y = 0; y < TSP_SKULL_H; y++)
      for (int x = 0; x < TSP_SKULL_W; x++)
        if (pgm_read_byte(&tsp_skull_map[((y * TSP_SKULL_W) + x) * 4 + 3]) > 96) gfx_px(x0 + x * sc, y0 + y * sc, true);
    return;
  }
  if (!xv_twm_ready) {                               // one upright TEAM tile, drawn with the same renderer into a scratch buffer
    uint8_t *fb = g_fb; const uint16_t w = g_fbw, h = g_fbh; const uint8_t r = g_rot;
    memset(xv_twm_tile, 0xFF, sizeof(xv_twm_tile));
    gfx_bind(xv_twm_tile, XV_TWM_TW, XV_TWM_TH); g_rot = 0;
    gfx_text(F_HUGE, "TEAM", 8, XV_TWM_TH - 30, true, XV_TWM_SCALE);
    gfx_bind(fb, w, h); g_rot = r;
    xv_twm_ready = true;
  }
  const int W = gfx_w(), H = gfx_h();
  const float c = cosf(XV_TWM_ANGLE * 0.017453292f), sn = sinf(XV_TWM_ANGLE * 0.017453292f);
  for (int y = 0; y < H; y += XV_TWM_DOTS)
    for (int x = 0; x < W; x += XV_TWM_DOTS) {
      const float u = x * c + y * sn, v = -x * sn + y * c;
      const int row = (int)floorf(v / XV_TWM_TH);
      const int ty = (int)(v - row * XV_TWM_TH);
      int tx = (int)fmodf(u + row * XV_TWM_TW * XV_TWM_SLIDE, (float)XV_TWM_TW); if (tx < 0) tx += XV_TWM_TW;
      if (ty < 0 || ty >= XV_TWM_TH) continue;
      if (!(xv_twm_tile[ty * (XV_TWM_TW / 8) + (tx >> 3)] & (0x80 >> (tx & 7)))) gfx_px(x, y, true);
    }
}

// THE SKULL ALONE: the card was cleared (hold CONNECT). Solid, centred, nothing else: no number left to misread.
static void xv_skull() {
  const int sc = 2, x0 = gfx_w() / 2 - (TSP_SKULL_W * sc) / 2, y0 = (gfx_h() - TSP_SKULL_H * sc) / 2;
  for (int y = 0; y < TSP_SKULL_H; y++)
    for (int x = 0; x < TSP_SKULL_W; x++)
      if (pgm_read_byte(&tsp_skull_map[((y * TSP_SKULL_W) + x) * 4 + 3]) > 96) gfx_fill_rect(x0 + x * sc, y0 + y * sc, sc, sc, true);
}

// A message screen (not paired, pairing, waiting). A title and up to two notes, centred, wrapped to the glass.
static void xv_message(const char *l1, const char *l2, const char *l3) {
  const int W = gfx_w(), H = gfx_h(), maxw = W - 28;
  xv_watermark(false);
  const GFXfont *ft = gfx_text_w(F_HUGE, l1) <= maxw ? F_HUGE : F_BIG;
  int y = H * 5 / 12;
  gfx_text_center(ft, l1, W / 2, y, true);
  y += 70;
  if (l2 && l2[0]) y = xv_wrap(F_MED, l2, W / 2, y, maxw, 36);
  if (l3 && l3[0]) y = xv_wrap(F_MED, l3, W / 2, y, maxw, 36);
}

// The battery, top-right (same icon and place as the X3's own build).
static void xv_battery(int pct) {
  if (pct < 0) return;
  const int bw = 34, bh = 16, by = 5, bx = gfx_w() - 12 - bw;
  gfx_rect(bx, by, bw, bh, 2, true);
  gfx_fill_rect(bx + bw, by + 4, 3, bh - 8, true);
  const int fw = (int)((bw - 6) * (pct / 100.0f) + 0.5f);
  if (fw > 0) gfx_fill_rect(bx + 3, by + 3, fw, bh - 6, true);
}

// DARK: white on black. Done to the finished picture, so every page gets it the same way. Call LAST.
static void xv_finish(bool dark) {
  if (!dark || !g_fb) return;
  const uint32_t n = (uint32_t)g_fbwb * g_fbh;
  for (uint32_t i = 0; i < n; i++) g_fb[i] = (uint8_t)~g_fb[i];
}

// The stage card. `stale_s` > 0 = seconds since the DEAD Card that sent it was last heard (shown in the footer).
// ⭐ CORRECTIONS: `base` = the ORIGINAL call for this set of targets. Any elevation, wind hold or
// wind line that no longer reads as it did in the original call is drawn INVERTED, so the shooter can see it was
// changed. It stays inverted for as long as it differs; put back to the original value, it reads normal again.
// ⭐ PAGES: "Max targets on one page is 6." A card with more shows 1-6, then 7-12; `page` picks
// which. The header still counts the whole card, a PAGE 1/2 tag says where you are, and that tag goes INVERTED when
// a correction is sitting on the page you are NOT looking at.
static const int XV_PAGE_ROWS = 6;
static int xv_pages(int n) { return n > XV_PAGE_ROWS ? (n + XV_PAGE_ROWS - 1) / XV_PAGE_ROWS : 1; }
static bool xv_changed(const Cl4Target &t, const Cl4Target &o) {
  return t.elev_x10 != o.elev_x10 || t.wind_x10 != o.wind_x10 || t.wind2_x10 != o.wind2_x10 || ((t.flags ^ o.flags) & (CL4T_NOWIND | CL4T_MOVER));
}
static void xv_card(const Cl4Card *c, int stale_s, const Cl4Card *base = nullptr, int page = 0) {
  const XvLay L = xv_lay();
  if (base && base->n != c->n) base = nullptr;
  char b[40], nm[CL4_NAME + 1];
  const int n = c->n > CL4_MAXT ? CL4_MAXT : c->n;
  const int pages = xv_pages(n);
  if (page < 0 || page >= pages) page = 0;
  const int first = page * XV_PAGE_ROWS;                                 // the rows on THIS page: first .. first + cnt - 1
  const int cnt = pages > 1 ? ((n - first) < XV_PAGE_ROWS ? (n - first) : XV_PAGE_ROWS) : n;
  xv_watermark(false);
  // ---- header: how many + order, whose dope, the wind line ----
  { char ord[5]; memcpy(ord, c->order, 4); ord[4] = 0;
    snprintf(b, sizeof(b), "%dT", n);
    gfx_text(F_BIG, b, 14, L.hdr, true);
    int x = 14 + gfx_text_w(F_BIG, b) + 16;
    // ⛔ THE ORDER IS IN THE SAME FACE AS THE WIND LINE. Portrait has no room for TARGET beside it,
    // so there TARGET drops to the second line, after whose dope it is.
    if (ord[0]) { gfx_text(F_BIG, ord, x, L.hdr, true); x += gfx_text_w(F_BIG, ord) + 16; }
    if (!L.port && (c->mode & CL4M_TARGET)) { gfx_text(F_MED, "TARGET", x, L.hdr, true); x += gfx_text_w(F_MED, "TARGET") + 16; }
    xv_name(nm, sizeof(nm), c->who);
    int x2 = 14;                                     // portrait: the second line's pen
    if (nm[0]) {                                     // WHOSE DOPE: inverted, so it cannot be missed on a shared gun line
      const int w = gfx_text_w(F_MED, nm) + 16;
      const int bx = L.port ? 14 : x, bl = L.port ? L.hdr2 : L.hdr;      // portrait: its own line under the count
      gfx_fill_rect(bx, bl - 24, w, 32, true);
      gfx_text(F_MED, nm, bx + 8, bl, false);
      x2 = 14 + w + 16;
    }
    if (L.port && (c->mode & CL4M_TARGET)) gfx_text(F_MED, "TARGET", x2, L.hdr2, true);
    if (pages > 1) {                                 // where you are; inverted = a correction is on the other page
      bool other = false;
      if (base) for (int i = 0; i < n; i++) if ((i < first || i >= first + cnt) && xv_changed(c->t[i], base->t[i])) other = true;
      char pg[16]; snprintf(pg, sizeof(pg), "PAGE %d/%d", page + 1, pages);
      if (L.port) {                                  // portrait: second header line, hard right
        const int w = gfx_text_w(F_MED, pg) + 16, px = L.W - 14 - w;
        if (other) gfx_fill_rect(px, L.hdr2 - 24, w, 32, true);
        gfx_text(F_MED, pg, px + 8, L.hdr2, !other);
      } else {                                       // landscape: the middle of the footer
        const int w = gfx_text_w(F_SMALL, pg) + 16, px = L.W / 2 - w / 2;
        if (other) gfx_fill_rect(px, L.footBase - 15, w, 21, true);
        gfx_text(F_SMALL, pg, px + 8, L.footBase, !other);
      }
    }
    char wl[24]; xv_windline(wl, sizeof(wl), c);
    const char *nm = wl;                                // (shadows the name buffer for the rest of this block)
    const int xr = L.W - 12 - 34 - 20;               // stops clear of the battery
    const GFXfont *fw = (L.port && xr - gfx_text_w(F_BIG, nm) < x + 4) ? F_MED : F_BIG;   // a long wind line beside a long count: step down, never collide
    char wl0[24]; if (base) xv_windline(wl0, sizeof(wl0), base);
    const bool chg = base && strcmp(wl, wl0) != 0;      // the wind call itself was changed
    if (chg) { const int w = gfx_text_w(fw, nm) + 16; gfx_fill_rect(xr - w + 8, L.hdr - 30, w, 40, true); }
    gfx_text_right(fw, nm, xr, L.hdr, !chg);
  }
  gfx_hline(10, L.rule, L.W - 20, true);
  // ---- rows: type follows the height each row gets ----
  if (n == 0) gfx_text_center(F_BIG, L.port ? "NO TARGETS" : "NO TARGETS ON THE CARD", L.W / 2, (L.rowsTop + L.rowsBot) / 2, true);
  int rh = cnt ? (L.rowsBot - L.rowsTop) / cnt : L.rowMax;
  if (rh > L.rowMax) rh = L.rowMax;
  const GFXfont *fSide = (rh >= 56) ? F_BIG : F_MED;                   // T# and range
  const GFXfont *fHero = (rh >= 44) ? F_HUGE : F_BIG;                  // elevation and wind
  // ⛔ DOUBLE SIZE ONLY WHEN BOTH NUMBERS FIT, MEASURED. The row may be tall enough, but "12.5" beside "R12.5" at
  // double size is wider than the glass has: the first render ran ELEV into WIND at five targets. So the widest
  // elevation and the widest wind on THIS card are measured; if they fit with a gap they go double, wind hard right
  // and elevation beside it. Otherwise single size on the fixed centres. Portrait is narrower, so it also tries the
  // middle face doubled before giving up.
  int heroSc = 1, cxE = L.cxElev, cxW = L.cxWind;
  { bool mover = false; int wr = 0;
    for (int i = 0; i < n; i++) { if (c->t[i].flags & CL4T_MOVER) mover = true;     // a mover's two holds are set small: keep the whole card single-size
      snprintf(b, sizeof(b), "%u", (unsigned)c->t[i].range); const int w = gfx_text_w(fSide, b); if (w > wr) wr = w; }
    struct Cand { const GFXfont *f; int minRh; };
    const Cand cand[2] = { { F_HUGE, 76 }, { F_BIG, 64 } };
    const int right = L.W - 14, gap = L.port ? 22 : 44;
    const int left = L.port ? L.cxRng + wr / 2 + 14 : L.cxRng + 78;     // clear of the range column
    for (int k = 0; k < (L.port ? 2 : 1) && !mover && n > 0; k++) {
      if (rh < cand[k].minRh) continue;
      int we = 0, ww = 0;
      for (int i = 0; i < n; i++) { const Cl4Target &t = c->t[i];
        xv_tenths(b, sizeof(b), t.elev_x10); { const int w = gfx_text_w(cand[k].f, b, 2); if (w > we) we = w; }
        if (t.flags & CL4T_NOWIND) snprintf(b, sizeof(b), "--"); else xv_wind(b, sizeof(b), t.wind_x10);
        { const int w = gfx_text_w(cand[k].f, b, 2); if (w > ww) ww = w; } }
      if (right - ww - gap - we >= left) { fHero = cand[k].f; heroSc = 2; cxW = right - ww / 2; cxE = right - ww - gap - we / 2; break; }
    }
  }
  gfx_text_center(F_MED, "T",    L.cxT,   L.colBase, true);
  gfx_text_center(F_MED, (c->units & CL4U_METERS) ? "M" : "YD", L.cxRng, L.colBase, true);   // the card's own range unit
  // The elevation column says its unit, and says when a HOLD OVER is already taken off every number in it: a held
  // number must not be read as a dialled one. Steps down a face rather than touch the columns either side.
  { char eh[24]; const char *u = (c->units & CL4U_MOA) ? "MOA" : "MRAD";
    if (c->mode & CL4M_HOLDOVER) { const int hv = c->hold_x100 < 0 ? -c->hold_x100 : c->hold_x100; snprintf(eh, sizeof(eh), "%s HOLD %d.%d", u, hv / 100, (hv % 100) / 10); }
    else snprintf(eh, sizeof(eh), "%s", u);
    const int room = 2 * ((cxW - gfx_text_w(F_MED, "WIND") / 2 - 12) - cxE);
    gfx_text_center(gfx_text_w(F_MED, eh) <= room ? F_MED : F_SMALL, eh, cxE, L.colBase, true); }
  gfx_text_center(F_MED, "WIND", cxW,     L.colBase, true);
  const int capHero = xv_cap(fHero) * heroSc, capSide = xv_cap(fSide);
  for (int i = first; i < first + cnt; i++) {
    const Cl4Target &t = c->t[i];
    const int y = L.rowsTop + (i - first) * rh, mid = y + rh / 2;
    const int blHero = mid + capHero / 2, blSide = mid + capSide / 2;
    snprintf(b, sizeof(b), "%s%d", (t.flags & CL4T_MOVER) ? "M" : "T", i + 1);
    if (i == c->sel) {
      const int hw = gfx_text_w(fSide, "T12") + 20;
      gfx_fill_rect(L.cxT - hw / 2, y + 3, hw, rh - 6, true);
      gfx_text_center(fSide, b, L.cxT, blSide, false);
    } else gfx_text_center(fSide, b, L.cxT, blSide, true);
    snprintf(b, sizeof(b), "%u", (unsigned)t.range);
    gfx_text_center(fSide, b, L.cxRng, blSide, true);
    const bool chE = base && t.elev_x10 != base->t[i].elev_x10;
    const bool chW = base && (t.wind_x10 != base->t[i].wind_x10 || t.wind2_x10 != base->t[i].wind2_x10 ||
                              ((t.flags ^ base->t[i].flags) & (CL4T_NOWIND | CL4T_MOVER)));
    const bool inkW = !chW;                           // a changed cell: black box, white numbers
    xv_tenths(b, sizeof(b), t.elev_x10);
    const int boxPad = heroSc == 2 ? 6 : 16;          // double-size numbers sit close together: a tighter box, or it touches its neighbour
    if (chE) { const int w = gfx_text_w(fHero, b, heroSc) + boxPad; gfx_fill_rect(cxE - w / 2, y + 3, w, rh - 6, true); }
    gfx_text_center(fHero, b, cxE, blHero, !chE, heroSc);
    if (t.flags & CL4T_NOWIND) {
      if (chW) { const int w = gfx_text_w(fHero, "--", heroSc) + boxPad; gfx_fill_rect(cxW - w / 2, y + 3, w, rh - 6, true); }
      gfx_text_center(fHero, "--", cxW, blHero, inkW, heroSc);
    } else if (t.flags & CL4T_MOVER) {
      // A mover carries two holds: target travelling RIGHT (arrow right), travelling LEFT (arrow left).
      char w1[12], w2[12]; xv_wind(w1, sizeof(w1), t.wind_x10); xv_wind(w2, sizeof(w2), t.wind2_x10);
      if (L.port) {                                   // portrait: one over the other, as the DEAD Card's portrait card
        const GFXfont *f = (rh >= 76) ? F_BIG : F_MED; const int cap = xv_cap(f), ah = cap / 2, aw = ah * 3 / 2 + 8;
        const int wA = gfx_text_w(f, w1), wB = gfx_text_w(f, w2), wT = aw + (wA > wB ? wA : wB), x0 = cxW - wT / 2;
        const int bl1 = mid - 4, bl2 = mid + 4 + cap;
        if (chW) gfx_fill_rect(x0 - 8, y + 3, wT + 16, rh - 6, true);
        gfx_fill_tri(x0, bl1 - cap / 2 - ah, x0, bl1 - cap / 2 + ah, x0 + ah * 3 / 2, bl1 - cap / 2, inkW);
        gfx_text(f, w1, x0 + aw, bl1, inkW);
        gfx_fill_tri(x0 + ah * 3 / 2, bl2 - cap / 2 - ah, x0 + ah * 3 / 2, bl2 - cap / 2 + ah, x0, bl2 - cap / 2, inkW);
        gfx_text(f, w2, x0 + aw, bl2, inkW);
      } else {                                        // landscape: side by side in the row's side face, so both fit on a 34 px row
        const GFXfont *f = fSide; const int ah = (f == F_BIG) ? 9 : 7, bl = blSide, ay = bl - capSide / 2;
        const int wA = gfx_text_w(f, w1), wB = gfx_text_w(f, w2), gap = 22, aw = ah * 3 / 2 + 6;
        int x = cxW - (aw + wA + gap + aw + wB) / 2;
        if (chW) gfx_fill_rect(x - 8, y + 3, aw + wA + gap + aw + wB + 16, rh - 6, true);
        gfx_fill_tri(x, ay - ah, x, ay + ah, x + ah * 3 / 2, ay, inkW);                 x += aw;
        gfx_text(f, w1, x, bl, inkW);                                                    x += wA + gap;
        gfx_fill_tri(x + ah * 3 / 2, ay - ah, x + ah * 3 / 2, ay + ah, x, ay, inkW);    x += aw;
        gfx_text(f, w2, x, bl, inkW);
      }
    } else {
      xv_wind(b, sizeof(b), t.wind_x10);
      if (chW) { const int w = gfx_text_w(fHero, b, heroSc) + boxPad; gfx_fill_rect(cxW - w / 2, y + 3, w, rh - 6, true); }
      gfx_text_center(fHero, b, cxW, blHero, inkW, heroSc);
      if (t.flags & CL4T_TRIM) { const int uw = gfx_text_w(fHero, b, heroSc); gfx_fill_rect(cxW - uw / 2, blHero + 5, uw, 3, inkW); }
    }
    if (i < first + cnt - 1) gfx_hline(16, y + rh - 1, L.W - 32, true);
  }
  // ---- footer: which DEAD Card sent it, and how fresh it is ----
  gfx_hline(10, L.rowsBot + 4, L.W - 20, true);
  xv_name(nm, sizeof(nm), c->from);
  snprintf(b, sizeof(b), "FROM %s", nm[0] ? nm : "DEAD CARD");
  gfx_text(F_SMALL, b, 14, L.footBase, true);
  if (stale_s > 0) {
    if (stale_s < 120) snprintf(b, sizeof(b), "NOT HEARD FOR %d S", stale_s); else snprintf(b, sizeof(b), "NOT HEARD FOR %d MIN", stale_s / 60);
    gfx_text_right(F_SMALL, b, L.W - 14, L.footBase, true);
  }
}

// ============================ SETTINGS PAGES (no touch: CYCLE moves, GO selects) ============================
// The settings this display keeps. The sketch owns the values; these pages only print them.
struct XvSet { uint8_t portrait, flip, dark, off; };                    // off = index into XV_OFF_MIN
// SLEEP = THE DEAD CARD'S OWN CHOICES AND NAME: NEVER / 10 / 20 / 30 MIN, default 20.
static const int XV_OFF_N = 4, XV_OFF_DEFAULT = 2;
static const int XV_OFF_MIN[XV_OFF_N] = { 0, 10, 20, 30 };              // minutes with no DEAD Card heard and no key, then it switches off; 0 = NEVER
struct XvRow { const char *label; const char *value; };
static const int XV_MENU_TOP = 68, XV_MENU_RH = 64;

// One page: a title, rows (the highlighted one inverted, sel < 0 = nothing to pick), the two key lines at the foot.
static void xv_menu(const char *title, const XvRow *r, int n, int sel) {
  const int W = gfx_w(), H = gfx_h();
  xv_watermark(false);
  gfx_text(F_BIG, title, 14, 40, true);
  gfx_hline(10, 56, W - 20, true);
  for (int i = 0; i < n; i++) {
    const int y = XV_MENU_TOP + i * XV_MENU_RH, bl = y + XV_MENU_RH / 2 + 11;
    const bool on = (i == sel);
    if (on) gfx_fill_rect(8, y + 2, W - 16, XV_MENU_RH - 4, true);
    gfx_text(F_BIG, r[i].label, 24, bl, !on);
    if (r[i].value && r[i].value[0]) {
      const int room = W - 24 - (24 + gfx_text_w(F_BIG, r[i].label) + 24);
      const GFXfont *f = gfx_text_w(F_BIG, r[i].value) <= room ? F_BIG : F_MED;
      gfx_text_right(f, r[i].value, W - 24, f == F_BIG ? bl : bl - 3, !on);
    }
    if (!on && i != sel - 1) gfx_hline(16, y + XV_MENU_RH - 1, W - 32, true);
  }
  gfx_text_center(F_SMALL, sel >= 0 ? "CYCLE = NEXT     GO = SELECT" : "", W / 2, H - 34, true);
  gfx_text_center(F_SMALL, "HOLD CONNECT = BACK", W / 2, H - 14, true);
}
static const int XV_SET_ROWS = 3;                                       // DISPLAY, CONNECTIONS, ABOUT
static void xv_page_settings(int sel) {
  const XvRow r[XV_SET_ROWS] = { { "DISPLAY", "" }, { "CONNECTIONS", "" }, { "ABOUT", "" } };
  xv_menu("SETTINGS", r, XV_SET_ROWS, sel);
}
static const int XV_DISP_ROWS = 4;                                      // VIEW, FLIP, DARK, AUTO OFF
static void xv_page_display(const XvSet &s, int sel) {
  char off[16]; { const int m = XV_OFF_MIN[s.off < XV_OFF_N ? s.off : XV_OFF_DEFAULT]; if (m) snprintf(off, sizeof(off), "%d MIN", m); else snprintf(off, sizeof(off), "NEVER"); }
  const XvRow r[XV_DISP_ROWS] = { { "VIEW", s.portrait ? "PORTRAIT" : "LANDSCAPE" }, { "FLIP", s.flip ? "ON" : "OFF" },
                                  { "DARK", s.dark ? "ON" : "OFF" }, { "SLEEP", off } };
  xv_menu("DISPLAY", r, XV_DISP_ROWS, sel);
}
// CONNECTIONS: a row per paired DEAD Card (nothing to do on those), then PAIR, then FORGET ALL (GO twice).
static int xv_conn_rows(int nPaired) { return nPaired + 2; }
static void xv_page_connections(const char names[][CL4_NAME + 1], int nPaired, int sel, bool confirm) {
  XvRow r[4]; int k = 0;
  for (int i = 0; i < nPaired && i < 2; i++) { r[k].label = names[i]; r[k].value = "PAIRED"; k++; }
  r[k].label = "PAIR"; r[k].value = "A DEAD CARD"; k++;
  r[k].label = "FORGET ALL"; r[k].value = confirm ? "GO AGAIN" : ""; k++;
  xv_menu("CONNECTIONS", r, k, sel);
}
static void xv_page_about(const char *me, const char *fw, int batt, const char *mac) {
  char bt[12]; if (batt >= 0) snprintf(bt, sizeof(bt), "%d%%", batt); else snprintf(bt, sizeof(bt), "--");
  const XvRow r[5] = { { "CARDLINK 4", "X3 DISPLAY" }, { "NAME", me }, { "FW", fw }, { "ID", mac }, { "BATTERY", bt } };
  xv_menu("ABOUT", r, 5, -1);
}
