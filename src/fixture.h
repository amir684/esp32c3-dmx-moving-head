#pragma once
#include <stdint.h>

// Channel map of "Mini Moving Head Little Star Beam" — 13 channel mode.
// Indices are 0-based offsets from the fixture's DMX start address.
enum FixtureCh : uint8_t {
  CH_PAN = 0,       // 0-255 -> 0-360 deg
  CH_TILT,          // 0-255 -> 0-180 deg
  CH_SPEED,         // XY speed: 0 = fastest, 255 = slowest
  CH_DIMMER,        // master dimmer
  CH_STROBE,        // 0-9 off, 10-255 slow->fast
  CH_RED,
  CH_GREEN,
  CH_BLUE,
  CH_WHITE,
  CH_LASER_RED,
  CH_LASER_GREEN,
  CH_YELLOW_STROBE, // 0-9 off, 10-255 = 1..20 Hz
  CH_MACRO,         // 0-49 none, 50 auto1, 100 auto2, 150 sound1, 200 sound2, 251+ reset
  FIXTURE_CHANNELS
};

// Macro values (middle of each range)
#define MACRO_NONE    0
#define MACRO_AUTO1   75
#define MACRO_AUTO2   125
#define MACRO_SOUND1  175
#define MACRO_SOUND2  225
#define MACRO_RESET   255
