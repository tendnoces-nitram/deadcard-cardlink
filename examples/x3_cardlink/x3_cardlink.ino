// ============================================================================
//  X3 CARDLINK - an XTEINK X3 as a STAGE CARD DISPLAY for a DEAD Card on DEAD OS 1.2.5 or later.
//
//  WHAT IT DOES: shows the stage card a paired DEAD Card sends over Wi-Fi (ESP-NOW, CardLink 4).
//  It can be paired with TWO DEAD Cards; the card whose contents changed most recently is the one shown.
//  ⛔ THE DEAD CARD OWNS THE CARD. This unit never solves anything; it prints what it was sent.
//  ⛔ THE MOST RECENT CARD WINS. "Recent" = the card whose CONTENTS last changed. Both DEAD Cards
//  repeat their card every few seconds as a heartbeat; a repeat with nothing new in it never takes the screen back.
//
//  KEYS (no touch on an X3; names = the print on the case):
//    POWER = off.   Hold LINK 2 s on the card = pair with a DEAD Card (30 s window).
//    HOLD CONNECT (0.8 s): with a card on the glass = CLEAR IT to the skull; from the skull = SETTINGS;
//    in settings = BACK. (Asked for as a LINK + CONNECT chord; those two keys cannot be read together - see loop().) (a card left up after the link drops reads as current when it is old.)
//    ⛔ A CLEARED card stays cleared until the DEAD Card sends a card whose CONTENTS differ. A repeat never brings it back.
//    On the card: ANY FACE KEY (CYCLE, GO, +, -) = NEXT PAGE (6 targets a page).   In settings: CYCLE = next row, GO = select / change.   DISPLAY (view, flip, dark, sleep), CONNECTIONS, ABOUT.
//    ⛔ + and - do NOTHING, on purpose: the DEAD Card has the control, this only shows.
//  PORTRAIT is the default, FACE KEYS AT THE TOP. FLIP turns either view upside down.
//
//  ⛔ X3 RULES THIS SKETCH OBEYS:
//    - NO Serial output anywhere: a plugged-in X3 with nothing reading its USB port stalls on a print.
//    - Build needs -DFREEINK_DEVICE_X3=1 and FlashMode=dio, FlashFreq=40 (it boot-loops otherwise).
//    - No Bluetooth in this sketch at all, so Wi-Fi never has to share the radio.
//
//  The drawing lives in x3_card_view.h.
// ============================================================================
#include <Arduino.h>
#include <Wire.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "esp_sleep.h"
#include "driver/gpio.h"
#include "esp_mac.h"
#include <FreeInkDisplay.h>
#include <InputManager.h>
#include "x3_card_view.h"        // scim_gfx.h + fonts + cardlink4.h + the screens
#if __has_include("build_tag.h")
  #include "build_tag.h"         // the build name shown on the ABOUT page
#endif
#ifndef FW_BUILD_TAG
  #define FW_BUILD_TAG "untagged"
#endif

// ---- tunables --------------------------------------------------------------------------------------------
static const uint32_t HOLD_MS      = 2000;     // hold LINK this long = pair
static const uint32_t BACK_MS      = 800;      // hold CONNECT this long = clear the card / settings / back
static const uint32_t PAIR_MS      = 30000;    // pairing window
static const uint32_t SETTLE_MS    = 400;      // a burst of card changes becomes ONE repaint
static const uint32_t STALE_MS     = 30000;    // the DEAD Card heartbeats every 5 s: this long silent = say so
// (auto off = DISPLAY > AUTO OFF, XV_OFF_MIN in x3_card_view.h: nothing heard and no key for that long = switch off)
static const int      DEGHOST_BUDGET = 30;     // fast refreshes between full ones
static const int      MAX_HOSTS    = 2;        // the shooter's DEAD Card and a teammate's
#define BQ_ADDR    0x55
#define BQ_I2C_SDA 20
#define BQ_I2C_SCL 0

using freeink::FreeInkDisplay;
static FreeInkDisplay display(8, 10, 21, 4, 5, 6);   // sclk mosi cs dc rst busy (XTEINK_X3 profile)
static InputManager input;
static Preferences  g_prefs;

// ---- the DEAD Cards this display listens to --------------------------------------------------------------
struct Host { uint8_t mac[6]; char name[CL4_NAME]; };
static Host g_host[MAX_HOSTS];
static int  g_host_n = 0;
// what each one last sent (loop() side)
static Cl4Card g_card[MAX_HOSTS];
static bool       g_have[MAX_HOSTS]   = { false, false };
// THE ORIGINAL CALL for the targets now on each card: what a later card is compared with, so a correction shows
// inverted (x3_card_view.h xv_card). Replaced whenever the SET of targets changes (how many, a range, whose dope).
static Cl4Card g_base[MAX_HOSTS];
static bool       g_base_ok[MAX_HOSTS] = { false, false };
static int        g_pg[MAX_HOSTS] = { 0, 0 };         // which page of that card is up (6 targets a page): CYCLE turns it
static uint32_t   g_rx_ms[MAX_HOSTS]  = { 0, 0 };      // last packet of any kind
static uint32_t   g_chg_ms[MAX_HOSTS] = { 0, 0 };      // last time its card's CONTENTS changed
// handed over from the Wi-Fi task
static portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
static Cl4Card   g_in[MAX_HOSTS];
static volatile bool g_in_new[MAX_HOSTS] = { false, false };
static volatile bool g_in_bye[MAX_HOSTS] = { false, false };
static volatile bool g_in_any[MAX_HOSTS] = { false, false };
static volatile bool g_adopt = false;                   // a DEAD Card said "you are adopted"
static uint8_t g_adopt_mac[6]; static char g_adopt_name[CL4_NAME];
static volatile bool g_pair_mode = false;
static uint32_t g_pair_until = 0;

static char g_me[CL4_NAME] = "X3";                   // this display's name on the DEAD Card's list
static int  g_batt_pct = -1;
static bool g_dirty = true, g_want_full = true;
static uint32_t g_settle_at = 0, g_last_key_ms = 0, g_push_ms = 0;
static int  g_fast_count = 0, g_shown_host = -1, g_shown_stale = -1;

// ---- settings pages --------------------------------------------------------------------------------------
enum { P_MAIN = 0, P_SET, P_DISP, P_CONN, P_ABOUT };
static uint8_t g_page = P_MAIN;
static int     g_sel = 0;
static bool    g_confirm = false;                       // FORGET ALL: the first GO arms it, the second does it
static bool    g_cleared = false;                       // the chord cleared the card: skull only, until a card with new contents
static XvSet   g_set = { 1, 0, 0, XV_OFF_DEFAULT };     // portrait, not flipped, not dark, SLEEP 20 MIN (the DEAD Card's default)
static void set_load() {
  g_prefs.begin("x3cl4", true);
  g_set.portrait = g_prefs.getUChar("port", 1) ? 1 : 0;
  g_set.flip     = g_prefs.getUChar("flip", 0) ? 1 : 0;
  g_set.dark     = g_prefs.getUChar("dark", 0) ? 1 : 0;
  g_set.off      = g_prefs.getUChar("slp", XV_OFF_DEFAULT); if (g_set.off >= XV_OFF_N) g_set.off = XV_OFF_DEFAULT;   // new key: the choices changed
  g_prefs.end();
}
static void set_save() {
  g_prefs.begin("x3cl4", false);
  g_prefs.putUChar("port", g_set.portrait); g_prefs.putUChar("flip", g_set.flip);
  g_prefs.putUChar("dark", g_set.dark);     g_prefs.putUChar("slp", g_set.off);
  g_prefs.end();
}
// Bind the glass the way it is being held. Portrait = the face keys at the TOP (the landscape right edge is up).
static void glass_bind() {
  gfx_bind(display.getFrameBuffer(), display.getDisplayWidth(), display.getDisplayHeight());
  gfx_rot(g_set.portrait ? (g_set.flip ? 1 : 3) : (g_set.flip ? 2 : 0));
}
static int page_rows() {
  return g_page == P_SET ? XV_SET_ROWS : g_page == P_DISP ? XV_DISP_ROWS : g_page == P_CONN ? xv_conn_rows(g_host_n) : 0;
}

static void hosts_load() {
  g_prefs.begin("x3cl4", true);
  const size_t len = g_prefs.getBytesLength("hosts");
  if (len > 0 && len <= sizeof(g_host) && len % sizeof(Host) == 0) { g_prefs.getBytes("hosts", g_host, len); g_host_n = (int)(len / sizeof(Host)); }
  g_prefs.end();
}
static void hosts_save() {
  g_prefs.begin("x3cl4", false);
  if (g_host_n > 0) g_prefs.putBytes("hosts", g_host, g_host_n * sizeof(Host)); else g_prefs.remove("hosts");
  g_prefs.end();
}
static int host_index(const uint8_t *mac) {
  for (int i = 0; i < g_host_n; i++) if (memcmp(g_host[i].mac, mac, 6) == 0) return i;
  return -1;
}
static void peer_add(const uint8_t *mac) {
  esp_now_peer_info_t p; memset(&p, 0, sizeof(p));
  memcpy(p.peer_addr, mac, 6); p.channel = 0; p.encrypt = false;
  if (esp_now_add_peer(&p) != ESP_OK) esp_now_mod_peer(&p);
}

// ---- radio: RUNS IN THE Wi-Fi TASK. Copy and flag only — never draw, never touch NVS here. --------------------
static void on_rx(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!info || len < (int)sizeof(Cl4Hdr)) return;
  Cl4Hdr h; memcpy(&h, data, sizeof(h));
  if (h.magic != CL4_MAGIC || h.ver != CL4_VER) return;           // a v2 DEAD Card (or anything else) is ignored
  const uint8_t *src = info->src_addr;
  if (h.kind == CL4_PAIR_OFFER) {                                        // a DEAD Card has its pairing window open
    if ((!g_pair_mode && host_index(src) < 0) || len != (int)sizeof(Cl4Pair)) return;   // a DEAD Card we already belong to is always answered
    Cl4Pair r; memset(&r, 0, sizeof(r));
    r.h.magic = CL4_MAGIC; r.h.ver = CL4_VER; r.h.kind = CL4_PAIR_REQ;
    memcpy(r.name, g_me, CL4_NAME);
    peer_add(src);
    esp_now_send(src, (const uint8_t *)&r, sizeof(r));                  // "list me"; nothing is adopted until its ACK
    return;
  }
  if (h.kind == CL4_PAIR_ACK) {                                          // the shooter tapped us on that DEAD Card
    if ((!g_pair_mode && host_index(src) < 0) || len != (int)sizeof(Cl4Pair)) return;
    Cl4Pair a; memcpy(&a, data, sizeof(a));
    portENTER_CRITICAL(&g_mux);
    memcpy(g_adopt_mac, src, 6); memcpy(g_adopt_name, a.name, CL4_NAME);
    portEXIT_CRITICAL(&g_mux);
    g_adopt = true;
    return;
  }
  const int i = host_index(src);
  if (i < 0) return;                                                    // ⛔ cards only from a DEAD Card we were paired with
  g_in_any[i] = true;
  if (h.kind == CL4_BYE) { g_in_bye[i] = true; return; }
  if (h.kind != CL4_CARD || len != (int)sizeof(Cl4Card)) return;
  portENTER_CRITICAL(&g_mux);
  memcpy(&g_in[i], data, sizeof(Cl4Card));
  portEXIT_CRITICAL(&g_mux);
  g_in_new[i] = true;
}
static void radio_begin() {
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(CL4_CHANNEL, WIFI_SECOND_CHAN_NONE);
  WiFi.disconnect();
  if (esp_now_init() != ESP_OK) return;
  esp_now_register_recv_cb(on_rx);
  static const uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
  peer_add(BCAST);
  for (int i = 0; i < g_host_n; i++) peer_add(g_host[i].mac);
}

// ---- battery (BQ27220) -----------------------------------------------------------------------
static bool bq_read16(uint8_t reg, uint16_t *out) {
  Wire.beginTransmission(BQ_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)BQ_ADDR, 2) != 2) return false;
  const uint8_t lo = Wire.read(), hi = Wire.read();
  *out = (uint16_t)lo | ((uint16_t)hi << 8);
  return true;
}
static void battery_read() { uint16_t v; if (bq_read16(0x2C, &v) && v <= 100) g_batt_pct = (int)v; }

// ---- which card is on the glass --------------------------------------------------------------------------
// The one whose contents changed most recently. -1 = nothing to show yet.
static int shown_host() {
  int best = -1;
  for (int i = 0; i < g_host_n; i++) if (g_have[i] && (best < 0 || (int32_t)(g_chg_ms[i] - g_chg_ms[best]) > 0)) best = i;
  return best;
}
// Seconds since that DEAD Card was heard, in the steps the footer shows (0 = fresh). Coarse on purpose: every step
// is a repaint, and e-paper should not repaint to count seconds.
static int stale_step(int h) {
  if (h < 0) return 0;
  const uint32_t age = millis() - g_rx_ms[h];
  if (age < STALE_MS) return 0;
  if (age < 60000UL) return 30;
  return (int)(age / 60000UL) * 60;
}
static bool same_card(const Cl4Card &a, const Cl4Card &b) {       // everything except the sequence number
  Cl4Card x = a, y = b; x.seq = 0; y.seq = 0;
  return memcmp(&x, &y, sizeof(Cl4Card)) == 0;
}

static bool same_targets(const Cl4Card &a, const Cl4Card &b) {    // the same stage: same shooter, same targets in the same order
  if (a.n != b.n || memcmp(a.who, b.who, CL4_NAME) != 0) return false;
  for (int i = 0; i < a.n && i < CL4_MAXT; i++) if (a.t[i].range != b.t[i].range) return false;
  return true;
}

static void render() {
  glass_bind();
  display.clearScreen(0xFF);
  char l2[64], l3[64];
  if (!g_pair_mode && g_page != P_MAIN) {
    if (g_page == P_SET) xv_page_settings(g_sel);
    else if (g_page == P_DISP) xv_page_display(g_set, g_sel);
    else if (g_page == P_CONN) {
      char nm[2][CL4_NAME + 1]; for (int i = 0; i < g_host_n && i < 2; i++) xv_name(nm[i], sizeof(nm[i]), g_host[i].name);
      xv_page_connections(nm, g_host_n, g_sel, g_confirm);
    } else {
      uint8_t m[6]; esp_read_mac(m, ESP_MAC_WIFI_STA); char id[20]; snprintf(id, sizeof(id), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
      xv_page_about(g_me, FW_BUILD_TAG, g_batt_pct, id);
    }
  } else if (g_pair_mode) {
    const int left = (int)(((int32_t)(g_pair_until - millis())) / 1000);
    snprintf(l3, sizeof(l3), "Tap %s in the list. %d s left", g_me, left < 0 ? 0 : left);
    xv_message("PAIRING", "On the DEAD Card: SETTINGS > CONNECTIONS", l3);
  } else if (g_host_n == 0) {
    xv_message("HOLD LINK TO PAIR", "Hold the LINK key for 2 seconds.", "");
  } else {
    const int h = shown_host();
    if (h >= 0 && g_cleared) xv_skull();
    else if (h < 0) {
      char a[CL4_NAME + 1], b[CL4_NAME + 1]; xv_name(a, sizeof(a), g_host[0].name);
      if (g_host_n > 1) { xv_name(b, sizeof(b), g_host[1].name); snprintf(l2, sizeof(l2), "PAIRED TO %s AND %s", a, b); }
      else snprintf(l2, sizeof(l2), "PAIRED TO %s", a);
      xv_message("READY", l2, "");                      // switched on, paired, listening
    } else xv_card(&g_card[h], stale_step(h), g_base_ok[h] ? &g_base[h] : nullptr, g_pg[h]);
    g_shown_host = h; g_shown_stale = stale_step(h);
  }
  xv_battery(g_batt_pct);
  xv_finish(g_set.dark);
}
static void push_poll() {                               // push only when the panel is free
  if (!g_dirty) return;
  if (millis() - g_push_ms < 120) return;               // BUSY takes a beat to assert after a refresh starts
  if (display.refreshBusy()) return;
  render();
  const bool full = g_want_full || (++g_fast_count >= DEGHOST_BUDGET);
  if (full) g_fast_count = 0;
  display.displayBufferAsync(full ? FreeInkDisplay::FULL_REFRESH : FreeInkDisplay::FAST_REFRESH);
  g_push_ms = millis(); g_dirty = false; g_want_full = false;
}

// ---- power off: the resting screen, then deep sleep ----------------------------------------------------
static void power_off(const char *why) {
  while (display.refreshBusy()) delay(5);
  glass_bind();
  display.clearScreen(0xFF);
  const int h = shown_host();
  if (h >= 0 && !g_cleared) xv_card(&g_card[h], 0, g_base_ok[h] ? &g_base[h] : nullptr, g_pg[h]);     // the last card stays readable with the unit off (unless it was cleared)...
  else xv_message("X3 DISPLAY", "CARDLINK 4", FW_BUILD_TAG);
  { const int W = gfx_w(), H = gfx_h();                 // ...under a bar that says it is OFF
    gfx_fill_rect(0, H - 34, W, 34, true);
    char b[80]; snprintf(b, sizeof(b), "OFF - %s", why);
    gfx_text_center(F_SMALL, b, W / 2, H - 12, false); }
  battery_read(); xv_battery(g_batt_pct);
  xv_finish(g_set.dark);
  display.displayBuffer(FreeInkDisplay::FULL_REFRESH, true);
  display.deepSleep();
  esp_now_deinit(); WiFi.mode(WIFI_OFF);
  while (digitalRead(3) == LOW) delay(10);              // RAW pin: wait for release or it wakes at once
  delay(250);
  gpio_deep_sleep_hold_en();
  gpio_hold_en(GPIO_NUM_13);                            // hold the C3 flash-WP pad through deep sleep
  esp_deep_sleep_enable_gpio_wakeup(1ULL << 3, ESP_GPIO_WAKEUP_GPIO_LOW);
  esp_deep_sleep_start();                               // wake = reboot
}

static void adopt_service() {                           // loop(): a DEAD Card adopted us — remember it
  if (!g_adopt) return;
  uint8_t mac[6]; char nm[CL4_NAME];
  portENTER_CRITICAL(&g_mux); memcpy(mac, g_adopt_mac, 6); memcpy(nm, g_adopt_name, CL4_NAME); portEXIT_CRITICAL(&g_mux);
  g_adopt = false;
  int i = host_index(mac);
  if (i < 0) {
    if (g_host_n < MAX_HOSTS) i = g_host_n++;
    else i = ((int32_t)(g_rx_ms[0] - g_rx_ms[1]) <= 0) ? 0 : 1;          // both slots taken: the one heard longest ago goes
    g_have[i] = false; g_base_ok[i] = false; g_rx_ms[i] = millis(); g_chg_ms[i] = 0;
  }
  memcpy(g_host[i].mac, mac, 6); memcpy(g_host[i].name, nm, CL4_NAME);
  hosts_save(); peer_add(mac);
  g_pair_mode = false; g_dirty = true; g_want_full = true;
}
static void rx_service() {                              // loop(): take what the Wi-Fi task left
  for (int i = 0; i < g_host_n; i++) {
    if (g_in_any[i]) { g_in_any[i] = false; g_rx_ms[i] = millis(); }
    if (g_in_bye[i]) { g_in_bye[i] = false; }           // that DEAD Card switched off: its card stays until another changes
    if (!g_in_new[i]) continue;
    Cl4Card c;
    portENTER_CRITICAL(&g_mux); memcpy(&c, &g_in[i], sizeof(c)); portEXIT_CRITICAL(&g_mux);
    g_in_new[i] = false;
    if (c.n > CL4_MAXT) continue;                    // not a card we can draw
    if (g_have[i] && same_card(c, g_card[i])) continue; // a heartbeat: nothing new, and it does NOT take the screen
    // THE PAGE FOLLOWS THE DEAD CARD: a new set of targets starts on page 1, and when the highlighted target MOVES the
    // page that holds it comes up. A correction alone never turns the page (the PAGE tag inverts instead).
    { const bool fresh = !g_base_ok[i] || !same_targets(c, g_base[i]);
      if (fresh) { g_base[i] = c; g_base_ok[i] = true; g_pg[i] = 0; }   // a new set of targets = a new original call
      if ((fresh || !g_have[i] || c.sel != g_card[i].sel) && c.sel < c.n) g_pg[i] = c.sel / XV_PAGE_ROWS; }
    g_card[i] = c; g_have[i] = true; g_chg_ms[i] = millis();
    g_cleared = false;                                  // new contents: the card comes back
    g_settle_at = millis() + SETTLE_MS;                 // repaint once the burst settles
  }
}

void setup() {
  display.setDisplayX3();                               // Xteink X3 (UC8253 792x528)
  display.begin();
  display.skipInitialResync();
  input.begin();
  Wire.begin(BQ_I2C_SDA, BQ_I2C_SCL, 400000);
  battery_read();
  { uint8_t mac[6]; esp_read_mac(mac, ESP_MAC_WIFI_STA); snprintf(g_me, sizeof(g_me), "X3-%02X%02X", mac[4], mac[5]); }
  hosts_load();
  set_load();
  radio_begin();
  g_last_key_ms = millis();
  for (int i = 0; i < MAX_HOSTS; i++) g_rx_ms[i] = millis();
  render();
  display.displayBuffer(FreeInkDisplay::FULL_REFRESH);  // boot = one blocking full refresh
  g_dirty = false; g_want_full = false;
}

void loop() {
  input.update();
  static uint32_t tLink = 0, tConn = 0; static bool fLink = false, fConn = false;
  if (input.wasPressed(InputManager::BTN_POWER)) power_off("SWITCHED OFF");
  if (input.wasPressed(InputManager::BTN_DOWN)) { tLink = millis(); fLink = false; g_last_key_ms = millis(); }   // LINK (top edge)
  if (input.wasPressed(InputManager::BTN_UP))   { tConn = millis(); fConn = false; g_last_key_ms = millis(); }   // CONNECT (bottom edge)
  // HOLD CONNECT = CLEAR / SETTINGS / BACK.
  // ⛔ NOT A TWO-KEY CHORD: LINK and CONNECT share ONE wire to
  // the chip (FreeInk InputManager ADC ladder 2: CONNECT alone reads ~2242, LINK alone ~5, BOTH together ~5), so
  // "both pressed" is electrically the same as LINK alone. The first build's chord never fired; holding both just
  // held LINK and opened the pairing window.
  if (input.isPressed(InputManager::BTN_UP) && !fConn && tConn && millis() - tConn > BACK_MS) {
    fConn = true;
    if (g_pair_mode) g_pair_mode = false;             // BACK out of the pairing window
    else if (g_page == P_MAIN && g_host_n > 0 && shown_host() >= 0 && !g_cleared) g_cleared = true;   // card up: clear it to the skull
    else if (g_page == P_MAIN) { g_page = P_SET; g_sel = 0; }                                            // skull (or no card): SETTINGS
    else if (g_page == P_SET) g_page = P_MAIN;
    else { g_sel = g_page - P_DISP; g_page = P_SET; } // back to SETTINGS, on the row you came from
    g_confirm = false; g_dirty = true; g_want_full = (g_page == P_MAIN);
    g_last_key_ms = millis();
  }
  if (g_page == P_MAIN && input.isPressed(InputManager::BTN_DOWN) && !fLink && tLink && millis() - tLink > HOLD_MS) {
    fLink = true; g_pair_mode = true; g_pair_until = millis() + PAIR_MS; g_dirty = true; g_want_full = true;
  }
  // ON THE CARD: next page (only when the card has more than 6 targets).
  // ⭐ EVERY FACE KEY turns the page ("make all face buttons change between pages. I want it to be easy to hit").
  if (g_page == P_MAIN && !g_pair_mode && (input.wasPressed(InputManager::BTN_CONFIRM) || input.wasPressed(InputManager::BTN_BACK) ||
                                           input.wasPressed(InputManager::BTN_LEFT) || input.wasPressed(InputManager::BTN_RIGHT))) {
    const int h = shown_host();
    if (h >= 0 && !g_cleared && xv_pages(g_card[h].n) > 1) { g_pg[h] = (g_pg[h] + 1) % xv_pages(g_card[h].n); g_dirty = true; }
    g_last_key_ms = millis();
  }
  // Settings: CYCLE = next row, GO = select / change. + and - are not read anywhere: the DEAD Card has the control.
  if (g_page != P_MAIN && !g_pair_mode) {
    const int rows = page_rows();
    if (input.wasPressed(InputManager::BTN_CONFIRM) && rows > 0) { g_sel = (g_sel + 1) % rows; g_confirm = false; g_dirty = true; g_last_key_ms = millis(); }
    if (input.wasPressed(InputManager::BTN_BACK)) {
      g_last_key_ms = millis();
      if (g_page == P_SET) { g_page = P_DISP + g_sel; g_sel = 0; g_dirty = true; }
      else if (g_page == P_DISP) {
        if (g_sel == 0) g_set.portrait ^= 1; else if (g_sel == 1) g_set.flip ^= 1; else if (g_sel == 2) g_set.dark ^= 1;
        else g_set.off = (uint8_t)((g_set.off + 1) % XV_OFF_N);
        set_save(); g_dirty = true; g_want_full = (g_sel < 3);          // the picture turned or inverted: a clean repaint
      } else if (g_page == P_CONN) {
        if (g_sel == g_host_n) { g_page = P_MAIN; g_pair_mode = true; g_pair_until = millis() + PAIR_MS; g_dirty = true; g_want_full = true; }
        else if (g_sel == g_host_n + 1) {
          if (!g_confirm) { g_confirm = true; g_dirty = true; }
          else {
            for (int i = 0; i < g_host_n; i++) esp_now_del_peer(g_host[i].mac);
            g_host_n = 0; g_have[0] = g_have[1] = false; g_base_ok[0] = g_base_ok[1] = false; hosts_save();
            g_confirm = false; g_sel = 0; g_dirty = true; g_want_full = true;
          }
        }
      }
    }
  }
  if (g_pair_mode) {
    static int shownLeft = -1;
    const int left = (int)(((int32_t)(g_pair_until - millis())) / 1000);
    if (left <= 0) { g_pair_mode = false; g_dirty = true; g_want_full = true; }
    else if (left / 10 != shownLeft) { shownLeft = left / 10; g_dirty = true; }      // the countdown, in 10 s steps
  }
  adopt_service();
  rx_service();
  if (g_settle_at && (int32_t)(millis() - g_settle_at) >= 0) {
    g_settle_at = 0;
    if (shown_host() != g_shown_host) g_want_full = true;                             // a different DEAD Card took the screen: clean repaint
    g_dirty = true;
  }
  { const int h = shown_host(); if (!g_pair_mode && h >= 0 && stale_step(h) != g_shown_stale) g_dirty = true; }
  static uint32_t battAt = 0;
  if (millis() - battAt > 30000UL) { battAt = millis(); const int was = g_batt_pct; battery_read(); if (g_batt_pct / 10 != was / 10) g_dirty = true; }
  // Nothing heard from any DEAD Card and no key for ten minutes: switch off, leaving the last card on the glass.
  { uint32_t last = g_last_key_ms;
    for (int i = 0; i < g_host_n; i++) if ((int32_t)(g_rx_ms[i] - last) > 0) last = g_rx_ms[i];
    const int mins = XV_OFF_MIN[g_set.off < XV_OFF_N ? g_set.off : XV_OFF_DEFAULT];
    if (mins > 0 && !g_pair_mode && millis() - last > (uint32_t)mins * 60000UL) power_off("NO DEAD CARD HEARD"); }
  push_poll();
  delay(5);
}
