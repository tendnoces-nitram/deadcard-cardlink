// ============================================================================
//  WATCHY RELAY — gun-mounted display for a DEAD Card (CardLink 4, DEAD OS 1.2.5)
//
//  WHAT IT IS: a glanceable mirror of the DEAD Card's stage card, one target at a time.
//
//  ⛔ THE ONE ARCHITECTURAL RULE: **THE DEAD CARD OWNS THE CARD. THIS UNIT NEVER COMPUTES, ROUNDS OR CONVERTS
//  ANYTHING.** Elevation and wind arrive as the tenths the DEAD Card printed and are drawn as they arrive.
//
//  CARDLINK 4 (2026-11-30): the layout is `cardlink4.h`, copied UNCHANGED from x4pro_base. The DEAD Card sends,
//  this unit listens; the only thing it ever sends is a pairing request. The wind nudge the v1 build sent from
//  the top buttons is GONE — a 1.2.5 DEAD Card does not hear it.
//
//  BUTTONS:
//    BOTTOM-left / BOTTOM-right = previous / next target
//    both RIGHT, tap            = clean repaint
//    both RIGHT, hold 2 s       = pairing (forgets the old DEAD Card first)
//    both LEFT                  = sleep; the same squeeze wakes it
//    TOP-left / TOP-right       = nothing (they only keep the unit awake)
//
//  SLEEP FOLLOWS THE DEAD CARD:
//    BYE  -> sleep now.   AWAY -> keep the last card (6 min backstop).
//    live card, 30 s of silence (the card repeats every 5 s) -> sleep.
//
//  RADIO: ESP-NOW on CL4_CHANNEL, no encryption.
// ============================================================================
#include <esp_now.h>
#include <esp_wifi.h>
#include <WiFi.h>
#include <SPI.h>
#include <Preferences.h>
#include <GxEPD2_BW.h>
#include <Fonts/FreeMonoBold24pt7b.h>
#include <Fonts/FreeMonoBold18pt7b.h>
#include <Fonts/FreeMonoBold12pt7b.h>
#include <Fonts/FreeMono9pt7b.h>
#include <esp_sleep.h>
#include <driver/rtc_io.h>
#include "tsp_skull.h"
#include "build_tag.h"
#include "cardlink4.h"

// ── Tunables ────────────────────────────────────────────────────────────────
#define CL_NAME        "WATCHY"                        // what the DEAD Card lists while pairing (<= 11 chars)
static const uint32_t SETTLE_MS    = 400;              // a flurry of cards costs ONE repaint
static const uint32_t LINK_DEAD_MS = 6UL * 60UL * 1000UL;   // backstop: no packet and no button for this long
static const uint32_t LIVE_NET_MS  = 30UL * 1000UL;    // a LIVE card gone silent this long = the DEAD Card died
static const uint32_t PAIR_HOLD_MS = 2000;
static const uint32_t PAIR_WIN_MS  = 30000;

// ── Hardware (Watchy V3) ────────────────────────────────────────────────────
#define PIN_CS   33
#define PIN_DC   34
#define PIN_RST  35
#define PIN_BUSY 36
#define PIN_SCK  47
#define PIN_MISO 46
#define PIN_MOSI 48
#define VIB      17
#define BTN_PLUS  0   // top-right    (⚠️ strap pin: never a wake pin)
#define BTN_MINUS 6   // top-left
#define BTN_BACK  7   // bottom-left
#define BTN_FWD   8   // bottom-right
#define WAKE_MASK ((1ULL<<BTN_MINUS)|(1ULL<<BTN_BACK))

GxEPD2_BW<GxEPD2_154_D67, GxEPD2_154_D67::HEIGHT> display(
  GxEPD2_154_D67(PIN_CS, PIN_DC, PIN_RST, PIN_BUSY));

static const uint8_t BCAST[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};

// ── State ───────────────────────────────────────────────────────────────────
static Cl4Card   g_card;                  // last card received
static bool      g_have = false;          // has a card arrived since boot?
static uint32_t  g_last_rx = 0;
static bool      g_dirty = true, g_full = true;
static uint32_t  g_settle_at = 0;
static uint32_t  g_age_shown = 0;         // the age value currently ON the glass
static int       g_partials = 0;
// WHICH TARGET THIS UNIT IS LOOKING AT. Local, not the DEAD Card's highlight: whoever holds the rifle wins, and
// a card arriving must never yank the display to a different target under the shooter's eyes.
static int       g_view = 0;

// ---- Pairing. g_host is the DEAD Card that adopted us. Only its cards are ever shown.
static uint8_t   g_host[6] = {0};
static bool      g_have_host = false;
static bool      g_pair_mode = false;
static volatile bool g_need_save = false;  // set in the WiFi task, written to NVS from loop()
static uint32_t  g_pair_until = 0;
// WHAT IS ACTUALLY ON THE GLASS. Repaint IF AND ONLY IF what you would see is different: a redraw of identical
// numbers is a 1-2 s flash for nothing, and a stale number that is NOT redrawn is a wrong hold.
struct __attribute__((packed)) Shown { bool valid; uint8_t n, units, mode, flags; uint16_t range; int16_t elev, wind, wind2, eff; bool effOn; };
static Shown g_shown = {};
static Preferences g_prefs;
// THE DEAD CARD'S NAME (its serial), shown as PAIRED TO <name>. It arrives in the pairing ACK; a unit paired before
// this existed learns it from the first card (`from`). Kept beside the address so it is there at switch-on.
static char      g_host_name[CL4_NAME + 1] = "";
static char      g_name_in[CL4_NAME + 1] = "";      // written in the WiFi task, taken in loop()
static volatile bool g_name_new = false;
static bool      g_radio_ok = false;                // the radio is up and listening: the READY line
static void name_clean(char *dst, const char *src) {            // a 12-byte field is not always NUL terminated
  int k = 0;
  for (; k < CL4_NAME && src[k] >= 32 && src[k] <= 126; k++) dst[k] = src[k];
  dst[k] = 0;
}

static void host_load() {
  g_prefs.begin("cardlink", true);
  if (g_prefs.getBytesLength("host") == 6) { g_prefs.getBytes("host", g_host, 6); g_have_host = true; }
  { char nm[CL4_NAME + 1] = ""; g_prefs.getString("hname", nm, sizeof(nm)); name_clean(g_host_name, nm); }
  g_prefs.end();
}
static void host_save() { g_prefs.begin("cardlink", false); g_prefs.putBytes("host", g_host, 6); g_prefs.end(); }
static void host_forget() {
  g_have_host = false; memset(g_host, 0, 6); g_have = false; g_host_name[0] = 0;
  g_prefs.begin("cardlink", false); g_prefs.remove("host"); g_prefs.remove("hname"); g_prefs.end();
}

// ---- Sleep follows the DEAD Card.
static uint32_t       g_net_ref = 0;      // last packet or button press
static volatile bool  g_away    = false;  // set by AWAY, cleared by the next CARD
static volatile bool  g_bye     = false;  // set by BYE in the WiFi task; acted on in loop()
static uint32_t       g_awake_until = 0;
static bool           g_wait_release = true;   // a wake press is still held when setup() ends

static Shown shown_of(const Cl4Card &c, int view) {
  Shown s = {};
  s.valid = true; s.n = c.n; s.units = c.units; s.mode = c.mode & CL4M_HOLDOVER;
  if (c.n) {
    const int i = (view < c.n) ? view : 0;
    s.range = c.t[i].range; s.elev = c.t[i].elev_x10; s.wind = c.t[i].wind_x10; s.wind2 = c.t[i].wind2_x10;
    s.flags = c.t[i].flags; s.effOn = (c.sel == i); s.eff = s.effOn ? c.eff_x10 : 0;
  }
  return s;
}
static bool card_changes_display(const Cl4Card &c) {
  if (!g_shown.valid) return true;
  const Shown s = shown_of(c, g_view < c.n ? g_view : (c.n ? c.n - 1 : 0));
  return memcmp(&s, &g_shown, sizeof(s)) != 0;
}

// ── ESP-NOW ─────────────────────────────────────────────────────────────────
// RUNS IN THE WiFi TASK: flags and copies only. Sleeping and drawing are e-paper refreshes and happen in loop().
static void on_rx(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!info || len < (int)sizeof(Cl4Hdr)) return;
  Cl4Hdr h; memcpy(&h, data, sizeof(h));
  // Exactly our protocol at exactly our version. A mis-parsed packet here becomes a wrong number on a gun.
  if (h.magic != CL4_MAGIC || h.ver != CL4_VER) return;

  // An OFFER only arrives while the DEAD Card's pairing window is open. Answer it when the shooter put THIS unit
  // in pairing too, or when it has never been paired (a new unit shows up in the list with no button press).
  // A paired unit never offers itself to ANOTHER DEAD Card on its own (a neighbour's, mid-match) - but it ALWAYS
  // answers the DEAD Card it already belongs to. Otherwise, when the card forgot the display, the display still
  // held the card, and neither could find the other again without the pairing hold.
  if (h.kind == CL4_PAIR_OFFER) {
    if (len != (int)sizeof(Cl4Pair)) return;
    if (!g_pair_mode && g_have_host && memcmp(info->src_addr, g_host, 6) != 0) return;   // our OWN card is always answered
    if (!esp_now_is_peer_exist(info->src_addr)) {
      esp_now_peer_info_t peer; memset(&peer, 0, sizeof(peer));
      memcpy(peer.peer_addr, info->src_addr, 6); peer.channel = 0; peer.encrypt = false;
      esp_now_add_peer(&peer);
    }
    Cl4Pair q; memset(&q, 0, sizeof(q));
    q.h.magic = CL4_MAGIC; q.h.ver = CL4_VER; q.h.kind = CL4_PAIR_REQ;
    strncpy(q.name, CL_NAME, CL4_NAME - 1);
    esp_now_send(info->src_addr, (const uint8_t *)&q, sizeof(q));
    return;
  }
  // ADOPTED: the shooter tapped us on the DEAD Card. Only accepted while we were asking.
  if (h.kind == CL4_PAIR_ACK) {
    if (len != (int)sizeof(Cl4Pair)) return;
    if (!g_pair_mode && g_have_host && memcmp(info->src_addr, g_host, 6) != 0) return;   // our OWN card is always answered
    { Cl4Pair a; memcpy(&a, data, sizeof(a)); name_clean(g_name_in, a.name); g_name_new = true; }
    memcpy(g_host, info->src_addr, 6); g_have_host = true; g_need_save = true;
    g_pair_mode = false; g_dirty = true; g_full = true;
    g_net_ref = millis(); g_awake_until = g_net_ref + LINK_DEAD_MS;
    return;
  }

  // EVERYTHING ELSE ONLY FROM OUR DEAD CARD. On a crowded line a neighbour's card must never land here.
  if (!g_have_host || memcmp(info->src_addr, g_host, 6) != 0) return;

  if (h.kind == CL4_BYE)  { g_bye = true; return; }
  if (h.kind == CL4_AWAY) { g_away = true; g_net_ref = millis(); g_awake_until = g_net_ref + LINK_DEAD_MS; return; }
  if (h.kind != CL4_CARD || len != (int)sizeof(Cl4Card)) return;
  Cl4Card c; memcpy(&c, data, sizeof(c));
  if (c.n > CL4_MAXT) return;
  if (!g_host_name[0] && !g_name_new) { name_clean(g_name_in, c.from); g_name_new = (g_name_in[0] != 0); }   // paired before names were kept
  const bool changes = card_changes_display(c);
  g_card = c; g_have = true; g_last_rx = millis();
  g_away = false; g_net_ref = g_last_rx;
  if (g_view >= g_card.n) g_view = g_card.n ? g_card.n - 1 : 0;   // a shrinking card must not strand the view
  if (changes) g_settle_at = g_last_rx + SETTLE_MS;
  g_awake_until = g_last_rx + LINK_DEAD_MS;
}

// ── Render ──────────────────────────────────────────────────────────────────
static int mono_width(const GFXfont *f, uint8_t sz, const char *t) {
  // EXACT, not estimated. These are FreeMono* faces — every glyph shares one xAdvance — so the width is
  // simply chars x advance x size. getTextBounds under-reported at double size, which let a value through
  // that did not fit; with wrap on, the overflow WRAPPED the last digit onto the next line.
  const GFXglyph *g = (const GFXglyph *)pgm_read_ptr(&f->glyph);
  const uint8_t first = pgm_read_byte(&f->first), last = pgm_read_byte(&f->last);
  int w = 0;
  for (const char *c = t; *c; c++) {
    const uint8_t ch = (uint8_t)*c;
    if (ch < first || ch > last) continue;
    w += (int)pgm_read_byte(&g[ch - first].xAdvance);
  }
  return w * (int)sz;
}

// AS LARGE AS WILL FIT. A number that silently loses a digit is WORSE than a smaller one: 0.8 and 0 are both
// plausible holds, so an overflow is a wrong reading, not an ugly one. Returns the drawn x; *wOut = width.
static int draw_biggest(const char *t, int baseline, int *wOut) {
  struct Opt { const GFXfont *f; uint8_t sz; };
  static const Opt OPTS[] = { {&FreeMonoBold24pt7b, 2}, {&FreeMonoBold18pt7b, 2},
                              {&FreeMonoBold24pt7b, 1}, {&FreeMonoBold18pt7b, 1} };
  const int N = sizeof(OPTS)/sizeof(OPTS[0]);
  for (int k = 0; k < N; k++) {
    const int w = mono_width(OPTS[k].f, OPTS[k].sz, t);
    if (w <= 190 || k == N - 1) {
      display.setFont(OPTS[k].f);
      display.setTextSize(OPTS[k].sz);
      display.setTextWrap(false);          // ⛔ never wrap a hold onto a second line
      int x = (200 - w) / 2;
      if (x < 2) x = 2;
      display.setCursor(x, baseline);
      display.print(t);
      display.setTextSize(1);
      if (wOut) *wOut = w;
      return x;
    }
  }
  return 0;
}

// A hold in tenths, as the DEAD Card prints it: + = hold RIGHT, - = hold LEFT.
static void fmt_hold(char *b, size_t n, int16_t x10) {
  if (x10 == 0) snprintf(b, n, "0.0");
  else          snprintf(b, n, "%c%d.%d", x10 > 0 ? 'R' : 'L', abs(x10) / 10, abs(x10) % 10);
}
static void fmt_tenths(char *b, size_t n, int16_t x10) {
  snprintf(b, n, "%s%d.%d", x10 < 0 ? "-" : "", abs(x10) / 10, abs(x10) % 10);
}
static void text_center(const GFXfont *f, const char *t, int y) {
  display.setFont(f); display.setTextSize(1); display.setTextWrap(false);
  display.setCursor((200 - mono_width(f, 1, t)) / 2, y); display.print(t);
}

static void render() {
  display.fillScreen(GxEPD_WHITE);
  display.setTextColor(GxEPD_BLACK);
  char b[24];

  if (g_pair_mode) {
    text_center(&FreeMonoBold18pt7b, "PAIRING", 80);
    text_center(&FreeMono9pt7b, "ON THE DEAD CARD:", 120);
    text_center(&FreeMono9pt7b, "CONNECTIONS", 142);
    text_center(&FreeMono9pt7b, "TAP " CL_NAME, 164);
    return;
  }
  if (!g_have_host) {
    text_center(&FreeMonoBold12pt7b, "NOT PAIRED", 70);
    text_center(&FreeMono9pt7b, "ON THE DEAD CARD:", 110);
    text_center(&FreeMono9pt7b, "CONNECTIONS", 132);
    text_center(&FreeMono9pt7b, "TAP " CL_NAME, 154);
    return;
  }
  if (!g_have) {
    // SWITCHED ON AND NO CARD YET: PAIRED TO <name>, then READY once the radio is up and listening for that
    // DEAD Card, so the shooter can see at switch-on that the display is ready.
    text_center(&FreeMonoBold12pt7b, "PAIRED TO", 44);
    { const char *nm = g_host_name[0] ? g_host_name : "DEAD CARD";
      text_center(mono_width(&FreeMonoBold18pt7b, 1, nm) <= 190 ? &FreeMonoBold18pt7b : &FreeMonoBold12pt7b, nm, 88); }
    if (g_radio_ok) {
      display.fillRect(0, 122, 200, 62, GxEPD_BLACK);
      display.setTextColor(GxEPD_WHITE);
      text_center(&FreeMonoBold24pt7b, "READY", 166);
      display.setTextColor(GxEPD_BLACK);
    }
    return;
  }
  if (g_card.n == 0) {
    text_center(&FreeMonoBold12pt7b, "NO TARGETS", 105);
    return;
  }

  const int i = (g_view < g_card.n) ? g_view : 0;
  const Cl4Target &t = g_card.t[i];

  // ---- ELEVATION: inverted band, top. The band IS the label. ----
  display.fillRect(0, 0, 200, 110, GxEPD_BLACK);
  display.setTextColor(GxEPD_WHITE);
  display.setFont(&FreeMono9pt7b);
  snprintf(b, sizeof(b), "T%d/%d", i + 1, g_card.n);
  display.setCursor(8, 20); display.print(b);
  // A hold over is already taken off the elevation: say so, or a dialled number and a held one look the same.
  if (g_card.mode & CL4M_HOLDOVER) { display.setCursor(88, 20); display.print("HO"); }
  snprintf(b, sizeof(b), "%u%c", (unsigned)t.range, (g_card.units & CL4U_METERS) ? 'M' : 'Y');
  display.setCursor(192 - mono_width(&FreeMono9pt7b, 1, b), 20); display.print(b);
  fmt_tenths(b, sizeof(b), t.elev_x10);
  draw_biggest(b, 96, nullptr);

  // ---- WIND: plain field, below ----
  display.setTextColor(GxEPD_BLACK);
  if (t.flags & CL4T_NOWIND) {
    draw_biggest("--", 172, nullptr);
  } else if (t.flags & CL4T_MOVER) {
    // A MOVER HAS TWO HOLDS, drawn as the DEAD Card draws them: right arrow over left arrow.
    // Top = while the target travels RIGHT (wind_x10), bottom = while it travels LEFT (wind2_x10).
    display.setFont(&FreeMonoBold18pt7b); display.setTextSize(1); display.setTextWrap(false);
    fmt_hold(b, sizeof(b), t.wind_x10);
    display.fillTriangle(22, 114, 22, 138, 42, 126, GxEPD_BLACK);            // ▶
    display.setCursor(60, 138); display.print(b);
    fmt_hold(b, sizeof(b), t.wind2_x10);
    display.fillTriangle(42, 146, 42, 170, 22, 158, GxEPD_BLACK);            // ◀
    display.setCursor(60, 170); display.print(b);
  } else {
    fmt_hold(b, sizeof(b), t.wind_x10);
    int w = 0; const int x = draw_biggest(b, 170, &w);
    if (t.flags & CL4T_TRIM) display.fillRect(x, 174, w, 3, GxEPD_BLACK);    // trimmed by hand: underlined, as on the card
  }

  // ---- one bottom line: the wind behind the hold, and how old the card is ----
  display.drawLine(0, 180, 200, 180, GxEPD_BLACK);
  display.setFont(&FreeMono9pt7b);
  // eff_x10 belongs to the DEAD Card's HIGHLIGHTED target only; shown only when that is the target on screen.
  if (g_card.sel == i) {
    const int e = g_card.eff_x10;
    if (e == 0) snprintf(b, sizeof(b), "EFF 0");
    else        snprintf(b, sizeof(b), "EFF %d.%d%c", abs(e) / 10, abs(e) % 10, e > 0 ? 'R' : 'L');
    display.setCursor(6, 196); display.print(b);
  }
  // Age in seconds. e-paper holds its last image at zero power, so a DEAD link looks exactly like a live one —
  // this number is the only thing separating current numbers from a stale card.
  { const uint32_t age = (millis() - g_last_rx) / 1000;
    snprintf(b, sizeof(b), "%us", (unsigned)(age > 999 ? 999 : age));
    display.setCursor(194 - mono_width(&FreeMono9pt7b, 1, b), 196); display.print(b); }
}

static void show(bool full) {
  if (full) { display.setFullWindow(); g_partials = 0; }
  else      { display.setPartialWindow(0, 0, 200, 200); g_partials++; }
  display.firstPage(); do { render(); } while (display.nextPage());
}

// ── Buttons ─────────────────────────────────────────────────────────────────
static bool pressed(int p) { return digitalRead(p) == LOW; }

void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);          // CDC writes must never block the loop
  pinMode(VIB, OUTPUT); digitalWrite(VIB, LOW);
  pinMode(BTN_PLUS, INPUT_PULLUP); pinMode(BTN_MINUS, INPUT_PULLUP);
  pinMode(BTN_BACK, INPUT_PULLUP);  pinMode(BTN_FWD, INPUT_PULLUP);

  host_load();                       // which DEAD Card owns us — before the first paint, which depends on it

  // ⛔ BOTH LINES ARE LOAD-BEARING. Watchy V3 does NOT use the default SPI pins: without an explicit SPI.begin()
  // the panel never answers, init() blocks on BUSY, and the unit sits there with the PREVIOUS firmware's image
  // on the glass. The explicit 20 MHz also matters (1 MHz made refreshes crawl).
  SPI.begin(PIN_SCK, PIN_MISO, PIN_MOSI, PIN_CS);
  display.epd2.selectSPI(SPI, SPISettings(20000000, MSBFIRST, SPI_MODE0));
  display.init(0, true, 2, true);
  display.setRotation(0);
  show(true); g_dirty = false; g_full = false;

  WiFi.mode(WIFI_STA);
  // ⛔ SAME CHANNEL AS THE DEAD CARD. Neither end joins an access point, so nothing else makes them agree.
  esp_wifi_set_channel(CL4_CHANNEL, WIFI_SECOND_CHAN_NONE);
  WiFi.disconnect();
  if (esp_now_init() != ESP_OK) { Serial.println("[relay] esp_now_init FAILED"); return; }
  esp_now_register_recv_cb(on_rx);
  { esp_now_peer_info_t peer; memset(&peer, 0, sizeof(peer));
    memcpy(peer.peer_addr, BCAST, 6); peer.channel = 0; peer.encrypt = false;
    esp_now_add_peer(&peer); }
  g_radio_ok = true; g_dirty = true;                 // listening: the READY line goes up (one partial repaint)
  uint8_t m[6]; WiFi.macAddress(m);
  Serial.printf("[relay] up. CardLink %d  FW %s  MAC %02X:%02X:%02X:%02X:%02X:%02X  paired=%d\n", CL4_VER,
                FW_BUILD_TAG, m[0],m[1],m[2],m[3],m[4],m[5], (int)g_have_host);
}

// SLEEP: squeeze BOTH LEFT buttons. Wake is the same squeeze (WAKE_MASK).
static void go_sleep() {
  display.setFullWindow();
  display.firstPage();
  // THE SKULL, NOTHING ELSE. e-paper holds this at zero power for days.
  do { display.fillScreen(GxEPD_WHITE);
       const int sx = (200 - TSP_SKULL_W) / 2, sy = (200 - TSP_SKULL_H) / 2;
       for (int yy = 0; yy < TSP_SKULL_H; yy++)
         for (int xx = 0; xx < TSP_SKULL_W; xx++)
           if (tsp_skull_map[((yy * TSP_SKULL_W) + xx) * 4 + 3] >= 110)
             display.drawPixel(sx + xx, sy + yy, GxEPD_BLACK);
  } while (display.nextPage());
  display.hibernate();
  rtc_gpio_pullup_en((gpio_num_t)BTN_MINUS); rtc_gpio_pulldown_dis((gpio_num_t)BTN_MINUS);
  rtc_gpio_pullup_en((gpio_num_t)BTN_BACK);  rtc_gpio_pulldown_dis((gpio_num_t)BTN_BACK);
  esp_sleep_enable_ext1_wakeup(WAKE_MASK, ESP_EXT1_WAKEUP_ANY_LOW);
  esp_deep_sleep_start();
}

void loop() {
  static uint32_t lastBtn = 0;
  static uint32_t bothRightFrom = 0;      // when the both-RIGHT squeeze began (0 = not held)
  const uint32_t now = millis();
  if (g_awake_until == 0) g_awake_until = now + LINK_DEAD_MS;

  const bool minus = pressed(BTN_MINUS), plus = pressed(BTN_PLUS);
  const bool back = pressed(BTN_BACK), fwd = pressed(BTN_FWD);
  const bool any = minus || plus || back || fwd;
  const bool bothLeft = minus && back, bothRight = plus && fwd;
  if (any) { g_awake_until = now + LINK_DEAD_MS; g_net_ref = now; }   // someone using it is not a forgotten unit

  if (g_wait_release) {
    if (!any) { g_wait_release = false; bothRightFrom = 0; }
  } else if (bothRight) {
    // CHORDS FIRST, so neither can fire a single-button action on the way past.
    if (!bothRightFrom) bothRightFrom = now;
    else if (now - bothRightFrom > PAIR_HOLD_MS) {
      // HOLD = PAIRING. Deliberately awkward: a display that re-pairs itself mid-match would start showing
      // someone else's holds. Re-pairing starts by dropping the old DEAD Card.
      if (g_have_host) host_forget();
      g_pair_mode = true; g_pair_until = now + PAIR_WIN_MS;
      bothRightFrom = 0; g_wait_release = true; lastBtn = now;
      g_dirty = true; g_full = true;
      digitalWrite(VIB, HIGH); delay(40); digitalWrite(VIB, LOW);
    }
  } else if (bothRightFrom) {
    // Released before the hold time: a clean repaint (unchanged). Wait for both keys up so the second key
    // coming off does not step the target.
    bothRightFrom = 0; lastBtn = now; g_wait_release = true; g_full = true; g_dirty = true;
  } else if (now - lastBtn > 180) {
    if (bothLeft) { lastBtn = now; go_sleep(); }
    // ⛔ A TARGET CHANGE TAKES A FULL REFRESH: it rewrites the whole face, and a full-screen delta done as a
    // partial update is the worst case for e-paper residue.
    else if (back && !minus && g_have && g_card.n) {                     // BOTTOM-left = previous
      lastBtn = now; g_view = (g_view + g_card.n - 1) % g_card.n; g_dirty = true; g_full = true; }
    else if (fwd && !plus && g_have && g_card.n) {                       // BOTTOM-right = next
      lastBtn = now; g_view = (g_view + 1) % g_card.n; g_dirty = true; g_full = true; }
    // TOP keys alone: nothing. The wind nudge they used to send is not part of CardLink 4.
  }

  if (g_name_new) {                                                      // the DEAD Card's name, out of the WiFi task
    g_name_new = false; memcpy(g_host_name, g_name_in, sizeof(g_host_name));
    g_prefs.begin("cardlink", false); g_prefs.putString("hname", g_host_name); g_prefs.end();
    if (!g_have) { g_dirty = true; }
  }
  if (g_need_save) { g_need_save = false; host_save(); }                 // NVS write, out of the WiFi task
  if (g_pair_mode && now > g_pair_until) { g_pair_mode = false; g_dirty = true; g_full = true; }
  if (g_bye) { g_bye = false; go_sleep(); }                              // the DEAD Card switched off -> so do we
  if (g_have && !g_away && !g_pair_mode && g_net_ref && now - g_net_ref > LIVE_NET_MS) { go_sleep(); }   // live card went silent
  if (g_awake_until && now > g_awake_until) { go_sleep(); }              // 6-min backstop (on deck, AWAY, unpaired)

  if (g_settle_at && now >= g_settle_at) { g_settle_at = 0; g_dirty = true; }

  // ⛔ NO PER-SECOND TICK (a page cycle every second was the flashing). The age redraws after 10 s, then every
  // 30 s at most.
  { const uint32_t age = (millis() - g_last_rx) / 1000;
    if (g_have && age >= 10 && age - g_age_shown >= 30) { g_age_shown = age; g_dirty = true; } }

  if (g_dirty) {
    g_dirty = false;
    g_age_shown = (millis() - g_last_rx) / 1000;
    if (g_have) g_shown = shown_of(g_card, g_view);
    else        g_shown.valid = false;
    show(g_full || g_partials > 8);                 // periodic full clears accumulated residue
    g_full = false;
  }
  delay(10);
}
