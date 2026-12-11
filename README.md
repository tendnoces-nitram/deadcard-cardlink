# CardLink 4 — receiving a DEAD Card's stage card

DEAD OS 1.2.5 and later. Published 2026-11-30.

A DEAD Card can send its stage card to a display you build. The message is a mirror of the stage card: the same
targets, in the same order, with the same numbers the card is showing. Your display shows them however you like.

The exact layout is the header file `cardlink4.h` that ships beside this document. You can include it in your
own code unchanged.

## What you need to know first

- **Radio:** ESP-NOW on Wi-Fi channel 1. No encryption.
- **Direction:** the DEAD Card sends, your display listens. The only thing your display ever sends is a pairing
  request.
- **Nothing to work out.** Elevation and wind arrive already solved, as the tenths the card printed. Do not
  round, convert or recompute them.
- **Check every message.** Drop anything whose first two bytes are not `0x52 0x58` (magic `0x5852`,
  little-endian) or whose version byte is not `4`.
- All multi-byte numbers are little-endian. All structs are packed (no padding).

## Pairing

1. On the DEAD Card the shooter opens SETTINGS > CONNECTIONS and starts pairing. A 30 second window opens.
2. While the window is open the DEAD Card broadcasts a `PAIR_OFFER` once a second (to `FF:FF:FF:FF:FF:FF`).
   Its `name` is the DEAD Card's serial.
3. Your display answers the DEAD Card's address with a `PAIR_REQ`. Put your display's name in `name`
   (up to 11 printable characters).
4. Your display appears in the list on the DEAD Card. The shooter taps it.
5. The DEAD Card sends a `PAIR_ACK` (three times, 20 ms apart). Remember the sender's address: from now on,
   only show cards from that address.

A request sent outside an open window is ignored. A DEAD Card pairs with up to four displays.

## Messages

Every message starts with a 4-byte header:

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 2 | magic | `0x5852` |
| 2 | 1 | ver | `4` |
| 3 | 1 | kind | see below |

| kind | Name | From | Body |
|---|---|---|---|
| 1 | CARD | DEAD Card | the stage card, 156 bytes in all |
| 3 | AWAY | DEAD Card | header only: the shooter left the stage card, the DEAD Card is still on |
| 4 | BYE | DEAD Card | header only: the DEAD Card is switching off |
| 5 | PAIR_OFFER | DEAD Card | header + 12-byte name |
| 6 | PAIR_REQ | your display | header + 12-byte name |
| 7 | PAIR_ACK | DEAD Card | header + 12-byte name |

AWAY and BYE are each sent three times. A card is sent again every 5 seconds while the stage card is up, so a
display that misses one catches the next.

## The card (kind 1)

| Offset | Size | Field | Meaning |
|---|---|---|---|
| 0 | 4 | header | |
| 4 | 2 | seq | counts up with every card sent |
| 6 | 1 | n | number of targets that follow, 0 to 12 |
| 7 | 1 | sel | the highlighted target, 0-based; `0xFF` = none |
| 8 | 1 | units | bit 0: 1 = MOA, 0 = MRAD. bit 1: 1 = meters, 0 = yards |
| 9 | 1 | mode | bit 0: nudge scope, 1 = TARGET, 0 = GLOBAL. bit 1: a hold over is applied. bits 2-3: what the wind direction is measured from: 0 = the target, 1 = north, 2 = target 1 |
| 10 | 2 | hold_x100 | the hold over applied, hundredths of the angle unit; 0 = none |
| 12 | 2 | wind_spd_x10 | the wind call, mph × 10 |
| 14 | 2 | wind_dir | the wind call's FROM direction, degrees 0-359 |
| 16 | 2 | eff_x10 | effective crosswind on the highlighted target, mph × 10; positive = from the right |
| 18 | 2 | mover_x10 | the stage's mover speed, mph × 10 |
| 20 | 4 | order | the card's order as text: `N-F`, `F-N`, `ASL`; padded with zero bytes |
| 24 | 12 | who | the name of the data card in use; padded with zero bytes |
| 36 | 12 | from | the DEAD Card's serial; padded with zero bytes |
| 48 | 108 | t[12] | twelve target slots of 9 bytes; only the first `n` are filled |

Text fields are not guaranteed to end in a zero byte when they are full. Copy the fixed length and add your own
terminator.

### One target (9 bytes)

| Offset | Size | Field | Meaning |
|---|---|---|---|
| 0 | 2 | range | as the card shows it, in the card's range unit |
| 2 | 2 | elev_x10 | elevation in tenths, signed; negative = hold under |
| 4 | 2 | wind_x10 | wind hold in tenths, signed; positive = hold RIGHT, negative = hold LEFT |
| 6 | 2 | wind2_x10 | movers only: see below |
| 8 | 1 | flags | bit 0: MOVER. bit 1: NO WIND. bit 2: TRIM |

- **`t[0]` is T1.** The order is the card's own.
- **MOVER** (bit 0): `wind_x10` is the hold while the target travels to the RIGHT, `wind2_x10` while it travels
  to the LEFT. The DEAD Card draws these as a right arrow over a left arrow.
- **NO WIND** (bit 1): the card shows `--` for this target's wind. Ignore `wind_x10` and show `--` too.
- **TRIM** (bit 2): the shooter trimmed this target's wind by hand. The DEAD Card underlines it.
- **Hold over:** when mode bit 1 is set, every `elev_x10` already has the hold over taken off. Do not subtract it
  again.

## What to show when

- **A CARD arrives:** show it. It replaces whatever you were showing.
- **AWAY:** the shooter is off the stage card. Keep the last card on screen if you like; it may be out of date.
- **BYE:** the DEAD Card is off. Clear or sleep.
- **Nothing for 30 seconds:** treat the card you are showing as out of date and say so.

## A minimal receiver (ESP32, Arduino)

```cpp
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "cardlink4.h"

static uint8_t g_card_mac[6]; static bool g_paired = false;
static Cl4Card g_card; static volatile bool g_new = false;

static void on_rx(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len < (int)sizeof(Cl4Hdr)) return;
  Cl4Hdr h; memcpy(&h, data, sizeof(h));
  if (h.magic != CL4_MAGIC || h.ver != CL4_VER) return;
  if (h.kind == CL4_PAIR_OFFER && !g_paired && len == (int)sizeof(Cl4Pair)) {
    esp_now_peer_info_t peer = {}; memcpy(peer.peer_addr, info->src_addr, 6); esp_now_add_peer(&peer);
    Cl4Pair q = {}; q.h = { CL4_MAGIC, CL4_VER, CL4_PAIR_REQ }; strncpy(q.name, "MY DISPLAY", CL4_NAME - 1);
    esp_now_send(info->src_addr, (const uint8_t *)&q, sizeof(q));
  } else if (h.kind == CL4_PAIR_ACK) {
    memcpy(g_card_mac, info->src_addr, 6); g_paired = true;          // store this so it survives a restart
  } else if (h.kind == CL4_CARD && g_paired && !memcmp(info->src_addr, g_card_mac, 6) && len == (int)sizeof(Cl4Card)) {
    memcpy(&g_card, data, sizeof(g_card)); g_new = true;             // draw it from loop(), not here
  }
}

void setup() {
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(CL4_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_now_init();
  esp_now_register_recv_cb(on_rx);
}

void loop() {
  if (!g_new) return;
  g_new = false;
  for (int i = 0; i < g_card.n; i++) {
    const Cl4Target &t = g_card.t[i];
    Serial.printf("T%d  %u  elev %.1f  ", i + 1, t.range, t.elev_x10 / 10.0);
    if (t.flags & CL4T_NOWIND)     Serial.println("wind --");
    else if (t.flags & CL4T_MOVER) Serial.printf("wind %.1f / %.1f\n", t.wind_x10 / 10.0, t.wind2_x10 / 10.0);
    else                           Serial.printf("wind %.1f\n", t.wind_x10 / 10.0);
  }
}
```

That sketch is an illustration of the steps above. It has not been run against a DEAD Card.

## A working example: Watchy

`examples/watchy_relay` is a complete display for a Watchy V3 (ESP32-S3). It has been run against a DEAD Card on
DEAD OS 1.2.5. Use it as it is, or as a starting point for your own.

What it shows: one target at a time, elevation on top (white on black), wind below. A mover shows two holds, a
right arrow over a left arrow. `--` where the card has no wind. `HO` when a hold over is applied.

Buttons:

- Bottom left / bottom right: previous / next target
- Both right, tap: clean repaint
- Both right, hold 2 seconds: pair (forgets the DEAD Card it was paired with)
- Both left: sleep. The same squeeze wakes it.

A Watchy that has never been paired appears in the DEAD Card's CONNECTIONS list by itself while pairing is open.
A paired Watchy also answers the DEAD Card it already belongs to, so if the card forgets it, pairing it again
needs nothing pressed on the Watchy.

Switched on and paired, before any card has arrived, it reads **PAIRED TO** the DEAD Card's name, then **READY**
once its radio is listening.

To build it (Arduino IDE or arduino-cli):

- Board package: esp32 by Espressif, version 3.x
- Board: ESP32S3 Dev Module, with "USB CDC On Boot" enabled
- Libraries: GxEPD2, Adafruit GFX
- Watchy V3 only. Earlier Watchy boards use a different chip and different pins.

A sleeping Watchy is not visible on USB. Wake it (both left buttons) right before you upload.

## A working example: XTEINK X3

`examples/x3_cardlink` is a complete display for an XTEINK X3 (ESP32-C3, e-ink). It has been run against a DEAD
Card on DEAD OS 1.2.5. It replaces the X3's stock firmware.

What it shows: the whole stage card, six targets a page, with range, elevation and wind for each, and the wind
call on top. A mover shows two holds. `--` where the card has no wind. It can be paired with two DEAD Cards and
shows the card whose contents changed most recently.

Keys (the X3 has no touch):

- Hold LINK 2 seconds on the main screen: pair (a 30 second window)
- Any face key: next page
- Hold CONNECT 0.8 seconds: clear the card; from the cleared screen, open SETTINGS; in settings, back
- POWER: off

To pair: hold LINK on the X3, then on the DEAD Card open SETTINGS > CONNECTIONS and start pairing, and tap the X3
in the list. The X3 reads **READY** and **PAIRED TO** the DEAD Card's name.

To build it with arduino-cli, from `examples/x3_cardlink`:

```
arduino-cli compile --fqbn "esp32:esp32:esp32c3:CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,FlashMode=dio,FlashFreq=40" --libraries libraries --build-property "compiler.cpp.extra_flags=-DFREEINK_DEVICE_X3=1" --build-property "compiler.c.extra_flags=-DFREEINK_DEVICE_X3=1" .
arduino-cli upload -p <port> --fqbn "esp32:esp32:esp32c3:CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,FlashMode=dio,FlashFreq=40" .
```

- Board package: esp32 by Espressif, version 3.x (built with 3.3.10)
- Keep `FlashMode=dio,FlashFreq=40` and `-DFREEINK_DEVICE_X3=1`. Without them the X3 boot-loops.
- The screen and key libraries it needs are in `examples/x3_cardlink/libraries` (FreeInk, MIT licence).
- One library to install yourself: Adafruit GFX Library (`arduino-cli lib install "Adafruit GFX Library"`).
- An X3 is only visible on USB while it is awake. Press a key right before you upload. A first upload to a
  new X3 often fails once; run it again.
- After the upload, switch the X3 fully off and on.
- Do not open a serial monitor on the X3. The sketch prints nothing, and opening the port restarts it.

## Limits to know about

- The link is not encrypted and not authenticated. Anyone in radio range can read a card, and a device could
  pretend to be a DEAD Card. Only show cards from the address you paired with.
- A display cannot change anything on the DEAD Card.
- The format changes only with a new version number. A display must refuse versions it does not know.
