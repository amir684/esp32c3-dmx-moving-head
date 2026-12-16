// INMP441 -> level + beat detection (master only).
//
// 16 kHz, 24-bit samples in 32-bit I2S slots. Per 16 ms block:
//  - full-band RMS -> loudness meter
//  - bass energy (4x decimated, 150 Hz low-pass) compared with its own running
//    average: a sudden jump well above the average = a beat (kick drum / bass).
// The C3 has no FPU, so the per-sample work is kept to a handful of float ops.
#ifdef ROLE_MASTER
#include "audio.h"
#include <math.h>
#include "driver/i2s_std.h"
#include "config.h"

namespace {
constexpr uint32_t RATE = 16000;
constexpr int BLOCK = 256;            // samples per block = 16 ms
constexpr int DECIM = 4;              // bass path runs at 4 kHz
constexpr uint32_t MIN_BEAT_MS = 280; // ~214 BPM max
constexpr float BEAT_RATIO = 2.0f;    // +3 dB above the last ~0.5 s = a hit
// Background noise (fan, AC) is learned from the 1-second average of the bass
// energy: it drops at once to any quieter second and rises only ~1 dB/minute,
// so a song does not teach it the music as "noise". Noise like a fan peaks
// about 11 dB above its own average, so a beat must clear noise + margin,
// where the margin comes from the Sensitivity setting.
constexpr float NOISE_START_DB = -40; // no beats until the first quiet second
constexpr float NOISE_MAX_DB = -45;   // never learn something louder than this as noise

i2s_chan_handle_t rx = nullptr;
volatile bool micOk = false;
volatile uint8_t lvl = 0;
volatile uint32_t beatCount = 0, beatAt = 0;
volatile uint16_t curBpm = 0;
volatile float marginDb = 13;         // beat must be this far above the noise (from Sensitivity)
volatile float dbgE = 0, dbgNoise = 0, dbgAvg = 0, dbgPeak = 0;

// RBJ biquad low-pass, 150 Hz @ 4 kHz, Q 0.707
float b0, b1, b2, a1, a2;
void initFilter() {
  float w = 2 * PI * 150.0f / (RATE / DECIM), c = cosf(w), al = sinf(w) / (2 * 0.707f);
  float a0 = 1 + al;
  b0 = (1 - c) / 2 / a0; b1 = (1 - c) / a0; b2 = b0;
  a1 = -2 * c / a0;      a2 = (1 - al) / a0;
}

// Median of the last beat intervals -> BPM, folded into a danceable 80..170.
uint32_t intervals[8];
int nInt = 0, posInt = 0;
void addInterval(uint32_t ms) {
  if (ms > 1500) { nInt = 0; return; }  // a gap: start over
  intervals[posInt] = ms;
  posInt = (posInt + 1) % 8;
  if (nInt < 8) nInt++;
  if (nInt < 4) return;
  uint32_t s[8];
  memcpy(s, intervals, sizeof(s));
  for (int i = 1; i < nInt; i++)
    for (int j = i; j > 0 && s[j] < s[j - 1]; j--) { uint32_t t = s[j]; s[j] = s[j - 1]; s[j - 1] = t; }
  float b = 60000.0f / s[nInt / 2];
  while (b < 80) b *= 2;
  while (b > 170) b /= 2;
  curBpm = (uint16_t)(b + 0.5f);
}

void task(void*) {
  static int32_t buf[BLOCK];
  float dc = 0, z1 = 0, z2 = 0, acc = 0;
  float avg = 0, prevE = 0, smooth = 0, prevRaw = 0;
  float noiseDb = NOISE_START_DB, secSum = 0;
  int secN = 0;
  int dn = 0;
  uint32_t silentBlocks = 0;

  for (;;) {
    size_t got = 0;
    if (i2s_channel_read(rx, buf, sizeof(buf), &got, 1000) != ESP_OK || !got) { micOk = false; continue; }
    int n = got / sizeof(int32_t);

    float sumSq = 0, bassSq = 0;
    int bassN = 0;
    int32_t first = buf[0];
    bool allSame = true;
    for (int i = 0; i < n; i++) {
      int32_t raw = buf[i];
      if (raw != first) allSame = false;
      float x = (float)(raw >> 8) * (1.0f / 8388608.0f);
      dc += (x - dc) * 0.0005f;          // remove the INMP441 DC offset
      float y = x - dc;
      sumSq += y * y;
      acc += y;
      if (++dn == DECIM) {
        float d = acc * (1.0f / DECIM);
        acc = 0; dn = 0;
        float o = b0 * d + z1;           // transposed direct form II
        z1 = b1 * d - a1 * o + z2;
        z2 = b2 * d - a2 * o;
        bassSq += o * o;
        bassN++;
      }
    }
    // An unconnected SD line reads as a constant (0 or -1).
    silentBlocks = allSame ? silentBlocks + 1 : 0;
    micOk = silentBlocks < 30;

    // Loudness meter: -70..-20 dBFS -> 0..100, fast attack, slow release.
    float db = 10 * log10f(sumSq / n + 1e-12f);
    float l = (db + 70) * 2;
    l = l < 0 ? 0 : (l > 100 ? 100 : l);
    smooth = l > smooth ? l : smooth * 0.92f + l * 0.08f;
    lvl = micOk ? (uint8_t)smooth : 0;

    // Beat: bass energy jumps above its running average and well above the noise.
    // Two blocks are averaged: filtered noise alone is very jumpy per 16 ms block.
    float raw = bassN ? bassSq / bassN : 0;
    float e = (raw + prevRaw) * 0.5f;
    prevRaw = raw;
    secSum += e;
    if (++secN == 62) {  // ~1 s
      float m = 10 * log10f(secSum / secN + 1e-15f);
      noiseDb = m < noiseDb ? m : noiseDb + 1.0f / 60;
      if (noiseDb > NOISE_MAX_DB) noiseDb = NOISE_MAX_DB;
      secSum = 0; secN = 0;
    }
    float gate = powf(10, (noiseDb + marginDb) / 10);
    dbgE = e; dbgNoise = gate; dbgAvg = avg; if (e > dbgPeak) dbgPeak = e;
    uint32_t now = millis();
    if (micOk && e > gate && e > avg * BEAT_RATIO && e > prevE && now - beatAt >= MIN_BEAT_MS) {
      if (beatAt) addInterval(now - beatAt);
      beatAt = now;
      beatCount = beatCount + 1;
    }
    avg = avg * 0.97f + e * 0.03f;       // ~0.5 s memory
    prevE = e;
    if (curBpm && now - beatAt > 2500) { curBpm = 0; nInt = 0; }
  }
}
}  // namespace

namespace Audio {

void begin() {
  initFilter();
  i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  cc.dma_desc_num = 4;
  cc.dma_frame_num = BLOCK;
  if (i2s_new_channel(&cc, nullptr, &rx) != ESP_OK) { Serial.println("Mic: I2S channel failed"); return; }

  i2s_std_config_t sc = {};
  sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE);
  sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
  sc.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;  // L/R pin tied to GND
  sc.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  sc.gpio_cfg.bclk = (gpio_num_t)PIN_MIC_SCK;
  sc.gpio_cfg.ws   = (gpio_num_t)PIN_MIC_WS;
  sc.gpio_cfg.dout = I2S_GPIO_UNUSED;
  sc.gpio_cfg.din  = (gpio_num_t)PIN_MIC_SD;
  if (i2s_channel_init_std_mode(rx, &sc) != ESP_OK || i2s_channel_enable(rx) != ESP_OK) {
    Serial.println("Mic: I2S init failed");
    return;
  }
  // Below the DMX task (5), above loop() (1).
  xTaskCreate(task, "audio", 4096, nullptr, 3, nullptr);
  Serial.println("Mic: INMP441 started");
}

bool     ok()         { return micOk; }
uint8_t  level()      { return lvl; }
uint32_t beats()      { return beatCount; }
uint32_t lastBeatMs() { return beatAt; }
uint16_t bpm()        { return curBpm; }
// dB of bass energy now / beat gate (noise + margin) / running avg / peak since last call
void debug(float* e, float* n, float* a, float* pk) {
  auto db = [](float v) { return 10 * log10f(v + 1e-15f); };
  *e = db(dbgE); *n = db(dbgNoise); *a = db(dbgAvg); *pk = db(dbgPeak); dbgPeak = 0;
}

// 1 -> beat must be 20 dB over the background noise, 50 -> 13 dB, 100 -> 6 dB
void setSensitivity(uint8_t s) {
  if (s < 1) s = 1;
  if (s > 100) s = 100;
  marginDb = 20 - s * 0.14f;
}

}  // namespace Audio
#endif
