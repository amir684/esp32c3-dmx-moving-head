#pragma once
// INMP441 microphone on the master: music level and beat detection.
// Runs in its own FreeRTOS task; all getters are safe to call from anywhere.
#include <Arduino.h>

namespace Audio {
  void     begin();
  bool     ok();                     // mic delivers real samples
  uint8_t  level();                  // 0..100, smoothed loudness
  uint32_t beats();                  // increments on every detected beat
  uint32_t lastBeatMs();             // millis() of the last beat
  uint16_t bpm();                    // 0 = no steady beat right now
  void     setSensitivity(uint8_t s);  // 1..100, higher = more beats
  void     debug(float* e, float* noise, float* avg, float* peak);  // dB, for tuning
}
