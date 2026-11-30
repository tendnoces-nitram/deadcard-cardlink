// ============================================================================
//  CARDLINK 4 — what a DEAD Card sends to a paired display (DEAD OS 1.2.5).
//
//  This file IS the published format: docs/CARDLINK.md describes it in words, and a display's own code can include
//  this header unchanged.
//
//  THE IDEA: a card message is a mirror of the stage card. Everything in a card message is
//  something the DEAD Card has already worked out and is already showing on its own stage card. A display never
//  solves anything and never rounds anything: elevation and wind arrive as the tenths the DEAD Card printed.
//
//  Transport: ESP-NOW, Wi-Fi channel CL4_CHANNEL, no encryption. A card goes only to displays the shooter paired
//  (unicast to each); the pairing offer is the one broadcast.
//
//  ⛔ Change anything in here and CL4_VER goes up. A display that mis-reads a stale layout would show a WRONG HOLD;
//  a display must drop every message whose magic or version is not exactly these.
// ============================================================================
#pragma once
#include <stdint.h>

#define CL4_MAGIC    0x5852u           // the two bytes 'R','X' on the wire (little-endian)
#define CL4_VER      4
#define CL4_MAXT     12                // a stage card holds up to twelve targets
#define CL4_NAME     12
#define CL4_CHANNEL  1

// Message kinds.
enum : uint8_t {
  CL4_CARD       = 1,                  // DEAD Card -> display: the stage card (Cl4Card)
  CL4_AWAY       = 3,                  // DEAD Card -> display: I left the stage card but I am still on (header only)
  CL4_BYE        = 4,                  // DEAD Card -> display: I am switching off (header only)
  CL4_PAIR_OFFER = 5,                  // DEAD Card -> broadcast: a pairing window is open (Cl4Pair, name = the DEAD Card's)
  CL4_PAIR_REQ   = 6,                  // display -> DEAD Card: list me (Cl4Pair, name = the display's)
  CL4_PAIR_ACK   = 7                   // DEAD Card -> display: you are paired (Cl4Pair, name = the DEAD Card's)
};

// Per-target flags.
enum : uint8_t {
  CL4T_MOVER  = 1,                     // a mover: wind_x10 is the hold while it travels RIGHT, wind2_x10 while it travels LEFT
  CL4T_NOWIND = 2,                     // no wind hold exists for this target (the card prints "--"): ignore wind_x10
  CL4T_TRIM   = 4                      // this target's wind was trimmed by hand on the card (the card underlines it)
};

// Card mode bits.
enum : uint8_t {
  CL4M_TARGET   = 0x01,                // the card's nudge scope is TARGET (clear = GLOBAL)
  CL4M_HOLDOVER = 0x02,                // a hold over is applied: every elev_x10 already has hold_x100 taken off
  CL4M_REF_MASK = 0x0C,                // what wind_dir is measured from:
  CL4M_REF_TGT  = 0x00,                //   the target (12 o'clock = downrange)
  CL4M_REF_N    = 0x04,                //   north (a compass direction, magnetic)
  CL4M_REF_T1   = 0x08                 //   target 1's azimuth
};

// Units bits. Nothing is ever converted: these only say what the numbers already are.
enum : uint8_t {
  CL4U_MOA    = 0x01,                  // elevation and wind are MOA (clear = MRAD)
  CL4U_METERS = 0x02                   // ranges are meters (clear = yards)
};

struct __attribute__((packed)) Cl4Hdr { uint16_t magic; uint8_t ver; uint8_t kind; };            // 4 bytes

struct __attribute__((packed)) Cl4Target {                                                         // 9 bytes
  uint16_t range;                      // as the card shows it, in the card's range unit
  int16_t  elev_x10;                   // tenths, as printed; negative = hold under
  int16_t  wind_x10;                   // tenths, as printed; + = hold RIGHT, - = hold LEFT
  int16_t  wind2_x10;                  // movers only (see CL4T_MOVER)
  uint8_t  flags;                      // CL4T_*
};

struct __attribute__((packed)) Cl4Card {                                                           // 156 bytes
  Cl4Hdr   h;
  uint16_t seq;                        // counts up with every card sent; says nothing about whether the card changed
  uint8_t  n;                          // how many targets follow (0..12), in the card's own order: t[0] is T1
  uint8_t  sel;                        // the highlighted target, 0-based (0xFF = none)
  uint8_t  units;                      // CL4U_*
  uint8_t  mode;                       // CL4M_*
  int16_t  hold_x100;                  // the hold over applied, hundredths of the angle unit (0 = none)
  uint16_t wind_spd_x10;               // the wind call: mph x 10
  uint16_t wind_dir;                   // the wind call: FROM, degrees 0..359, measured from the reference in mode
  int16_t  eff_x10;                    // effective crosswind on the highlighted target, mph x 10; + = from the right
  uint16_t mover_x10;                  // the stage's mover speed, mph x 10
  char     order[4];                   // the card's order as it prints it: "N-F", "F-N", "ASL" ... NUL padded
  char     who[CL4_NAME];              // the data card in use (its name), NUL padded
  char     from[CL4_NAME];             // the DEAD Card that sent this (its serial), NUL padded
  Cl4Target t[CL4_MAXT];
};

struct __attribute__((packed)) Cl4Pair { Cl4Hdr h; char name[CL4_NAME]; };                        // 16 bytes
