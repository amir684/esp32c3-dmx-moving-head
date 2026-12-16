// Master firmware (env:master): web app + effect engine for all fixtures,
// drives fixture 1 over its own DMX and the others over ESP-NOW.
#ifdef ROLE_MASTER
#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_random.h>
#include <Update.h>
#include <ArduinoOTA.h>
#include <math.h>

#include "config.h"
#include "fixture.h"
#include "link.h"
#include "dmx_out.h"
#include "web_ui.h"
#include "ota_util.h"
#include "master.h"
#include "audio.h"

ROLE_TAG_DEFINE("MASTER");

// ---------------- State ----------------
// base = what the user set per fixture. out = base + effect + blackout = what is sent.
static const uint8_t DEFAULT_BASE[FIXTURE_CHANNELS] = {
  128, 64, 0, 255, 0,   // pan, tilt, speed(fast), dimmer, strobe
  0, 0, 0, 0,           // R G B W
  0, 0, 0, 0            // laser R, laser G, yellow strobe, macro
};
static uint8_t base[MAX_FIXTURES][FIXTURE_CHANNELS];
static uint8_t out[MAX_FIXTURES][FIXTURE_CHANNELS];

enum Effect : uint8_t { FX_OFF, FX_CIRCLE, FX_FIG8, FX_SWEEP, FX_RAINBOW, FX_PARTY, FX_CHASE,
                        FX_BEAT_COLOR, FX_BEAT_FLASH, FX_BEAT_JUMP, FX_LEVEL, FX_COUNT };  // order = FX_NAMES
static volatile uint8_t fxId = FX_OFF;
static volatile uint8_t fxSpeed = 30;   // 1..100
static volatile uint8_t fxSize = 60;    // 0..127
static volatile uint8_t fxSpread = 0;   // 0..100: phase offset between fixtures (wave)
static volatile bool blackout = false;
static volatile bool musicSync = false;  // lock the regular effects to the music tempo
static volatile uint8_t micSens = 50;    // 1..100 beat sensitivity
static uint16_t dmxAddr = 1;

static volatile bool stateDirty = true;      // web app needs a push
volatile uint32_t stateVersion = 1;          // bumps on user-visible changes (MQTT, saving)
static volatile uint32_t changedAt = 0;
static uint32_t macroResetAt[MAX_FIXTURES] = {0};
static volatile uint32_t identifyMasterUntil = 0;
static uint32_t restartAt = 0;
static bool apMode = false;

static Preferences prefs;
static AsyncWebServer server(80);
static AsyncWebSocket ws("/ws");

// ---------------- Nodes (filled from beacons) ----------------
struct Node {
  bool used;
  uint8_t mac[6];
  uint8_t slot;
  int8_t rssi;
  uint8_t rxPerSec;
  uint32_t lastSeen;
  uint8_t ota;
  uint32_t ip;
  char fw[12];
};
static Node nodes[MAX_NODES];
static portMUX_TYPE nodeMux = portMUX_INITIALIZER_UNLOCKED;

// One queued command packet, broadcast a few times (broadcasts are unacked).
static uint8_t pendingBuf[250];
static size_t pendingLen = 0;
static volatile uint8_t pendingRepeats = 0;

static void queuePacket(const void* pkt, size_t len) {
  pendingRepeats = 0;
  memcpy(pendingBuf, pkt, len);
  pendingLen = len;
  pendingRepeats = 4;
}

static void queueCmd(uint8_t cmd, const uint8_t* mac, uint8_t arg) {
  CmdPkt c = {LINK_MAGIC, LINK_VERSION, PKT_CMD, cmd, {0}, arg};
  memcpy(c.target, mac, 6);
  queuePacket(&c, sizeof(c));
}

// Ask a node to join our network for a firmware update: home WiFi in STA mode,
// our own AP otherwise. Credentials are AES-GCM encrypted.
static void queueOta(const uint8_t* mac) {
  OtaCreds c = {};
  String ssid = apMode ? String(AP_SSID) : prefs.getString("ssid", "");
  String pass = apMode ? String(AP_PASS) : prefs.getString("pass", "");
  strncpy(c.ssid, ssid.c_str(), sizeof(c.ssid) - 1);
  strncpy(c.pass, pass.c_str(), sizeof(c.pass) - 1);
  OtaPkt o = {};
  o.magic = LINK_MAGIC; o.version = LINK_VERSION; o.type = PKT_OTA;
  memcpy(o.target, mac, 6);
  esp_fill_random(o.iv, sizeof(o.iv));
  bool ok = linkCrypt(true, o.iv, (const uint8_t*)&c, sizeof(c), o.ct, o.tag);
  memset(&c, 0, sizeof(c));
  if (ok) queuePacket(&o, sizeof(o));
}

static void onRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  if (len != sizeof(BeaconPkt) || data[0] != LINK_MAGIC || data[1] != LINK_VERSION || data[2] != PKT_BEACON) return;
  const BeaconPkt* b = (const BeaconPkt*)data;
  uint32_t now = millis();
  portENTER_CRITICAL(&nodeMux);
  int slot = -1, oldest = 0;
  for (int i = 0; i < MAX_NODES; i++) {
    if (nodes[i].used && !memcmp(nodes[i].mac, info->src_addr, 6)) { slot = i; break; }
    if (!nodes[i].used && slot == -1) slot = -2 - i;  // remember first free
    if (nodes[i].lastSeen < nodes[oldest].lastSeen) oldest = i;
  }
  if (slot <= -2) slot = -2 - slot;
  else if (slot < 0) slot = oldest;
  Node& n = nodes[slot];
  n.used = true;
  memcpy(n.mac, info->src_addr, 6);
  n.slot = b->slot;
  n.rssi = b->rssi;
  n.rxPerSec = b->rxPerSec;
  n.lastSeen = now ? now : 1;
  n.ota = b->ota;
  n.ip = b->ip;
  memcpy(n.fw, b->fw, sizeof(n.fw));
  n.fw[sizeof(n.fw) - 1] = 0;
  portEXIT_CRITICAL(&nodeMux);
  stateDirty = true;
}

// ---------------- Helpers ----------------
static uint8_t clamp8(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

static void markChanged() {
  stateDirty = true;
  stateVersion = stateVersion + 1;
  changedAt = millis();
}

// ---------------- Persisted look (restored after a power cut) ----------------
struct __attribute__((packed)) SavedState {
  uint8_t ver;
  uint8_t base[MAX_FIXTURES][FIXTURE_CHANNELS];
  uint8_t fxId, fxSpeed, fxSize, fxSpread, blackout;
  uint8_t musicSync, micSens;  // added in v2
};
#define SAVED_STATE_VER 2
#define SAVED_V1_SIZE   (offsetof(SavedState, musicSync))
#define SAVE_DELAY_MS   3000   // write 3 s after the last change: limits flash wear

static void saveState() {
  SavedState s;
  s.ver = SAVED_STATE_VER;
  memcpy(s.base, base, sizeof(s.base));
  for (int f = 0; f < MAX_FIXTURES; f++)
    if (s.base[f][CH_MACRO] >= 251) s.base[f][CH_MACRO] = 0;  // never come back up in "reset"
  s.fxId = fxId; s.fxSpeed = fxSpeed; s.fxSize = fxSize; s.fxSpread = fxSpread; s.blackout = blackout;
  s.musicSync = musicSync; s.micSens = micSens;
  prefs.putBytes("state", &s, sizeof(s));
}

static void loadState() {
  SavedState s;
  size_t n = prefs.getBytes("state", &s, sizeof(s));
  bool v1 = n == SAVED_V1_SIZE && s.ver == 1;  // saved by firmware 1.4
  if (!v1 && (n != sizeof(s) || s.ver != SAVED_STATE_VER)) return;
  if (!v1) {
    musicSync = s.musicSync;
    micSens = constrain(s.micSens, 1, 100);
  }
  memcpy(base, s.base, sizeof(base));
  fxId = s.fxId < FX_COUNT ? s.fxId : FX_OFF;
  fxSpeed = constrain(s.fxSpeed, 1, 100);
  fxSize = min<uint8_t>(s.fxSize, 127);
  fxSpread = min<uint8_t>(s.fxSpread, 100);
  blackout = s.blackout;
  Serial.println("Restored last state");
}

static void setAddress(uint16_t a) {
  if (a < 1) a = 1;
  if (a > DMX_SLOTS - FIXTURE_CHANNELS + 1) a = DMX_SLOTS - FIXTURE_CHANNELS + 1;
  if (a == dmxAddr) return;
  uint8_t zeros[FIXTURE_CHANNELS] = {0};
  DmxOut::setRange(dmxAddr, zeros, FIXTURE_CHANNELS);
  dmxAddr = a;
  prefs.putUShort("addr", dmxAddr);
}

// ---------------- Effects ----------------
// The four LED colours are separate emitters that don't blend, so colour
// effects only ever light one pure colour at a time.
// Music state, updated once per frame in computeOutput().
static uint32_t beatStep = 0;   // +1 per detected beat
static float beatPulse = 0;     // 1 right on a beat, decays to 0 in ~0.5 s
static float musicLevel = 0;    // 0..1
static bool tempoLocked = false;  // music sync on and a steady BPM is known

static void ensureColor(uint8_t* o) {
  if (!o[CH_RED] && !o[CH_GREEN] && !o[CH_BLUE] && !o[CH_WHITE]) o[CH_WHITE] = 255;
}

static void computeSlot(int i, float phase, float colorPos) {
  const uint8_t* b = base[i];
  uint8_t* o = out[i];
  memcpy(o, b, FIXTURE_CHANNELS);

  float spread = fxSpread / 100.0f;
  float ph = phase + i * spread * (PI / 2);       // up to 90 deg between neighbours
  float cp = fmodf(colorPos + i * spread, 4.0f);  // up to one colour step between neighbours
  float sz = fxSize;
  // With Wave > 0 the beat effects take turns instead of all hitting together.
  int beatIdx = beatStep + (fxSpread ? i : 0);

  bool moves = false;
  int colorMode = 0;  // 0 none, 1 fade, 2 hard steps (time), 3 one step per beat
  switch (fxId) {
    case FX_CIRCLE:
      o[CH_PAN]  = clamp8(b[CH_PAN]  + sz * cosf(ph));
      o[CH_TILT] = clamp8(b[CH_TILT] + sz * sinf(ph));
      moves = true; break;
    case FX_FIG8:
      o[CH_PAN]  = clamp8(b[CH_PAN]  + sz * sinf(ph));
      o[CH_TILT] = clamp8(b[CH_TILT] + sz * 0.5f * sinf(2 * ph));
      moves = true; break;
    case FX_SWEEP:
      o[CH_PAN] = clamp8(b[CH_PAN] + sz * sinf(ph));
      moves = true; break;
    case FX_RAINBOW:  // "Color fade" in the UI
      colorMode = 1; break;
    case FX_PARTY:
      o[CH_PAN]  = clamp8(b[CH_PAN]  + sz * cosf(ph));
      o[CH_TILT] = clamp8(b[CH_TILT] + sz * sinf(1.5f * ph));
      moves = true; colorMode = 2; break;
    case FX_CHASE:
      colorMode = 2; break;
    case FX_BEAT_COLOR:  // next colour on every beat
      colorMode = 3; break;
    case FX_BEAT_FLASH: {  // chosen colour flashes on the beat
      ensureColor(o);
      bool mine = !fxSpread || (beatStep % MAX_FIXTURES) == (uint32_t)i;
      o[CH_DIMMER] = (uint8_t)(b[CH_DIMMER] * (mine ? 0.06f + 0.94f * beatPulse : 0.06f));
      break;
    }
    case FX_BEAT_JUMP: {  // jump between 4 corners around the set position, new colour each beat
      int k = beatIdx % 4;
      o[CH_PAN]  = clamp8(b[CH_PAN]  + ((k == 0 || k == 3) ? sz : -sz));
      o[CH_TILT] = clamp8(b[CH_TILT] + (k < 2 ? sz : -sz) * 0.5f);
      moves = true; colorMode = 3; break;
    }
    case FX_LEVEL: {  // brightness follows the loudness; with Wave: a 4-fixture VU meter
      ensureColor(o);
      float v = fxSpread ? (musicLevel * MAX_FIXTURES - i) : musicLevel;
      v = v < 0 ? 0 : (v > 1 ? 1 : v);
      o[CH_DIMMER] = (uint8_t)(b[CH_DIMMER] * v);
      break;
    }
    default: break;
  }
  if (colorMode == 2 && tempoLocked) colorMode = 3;  // music sync: colour steps land on the beat
  if (colorMode) {
    int idx = colorMode == 3 ? beatIdx % 4 : (int)cp;  // 0=R 1=G 2=B 3=W
    float frac = cp - (int)cp;
    o[CH_RED] = o[CH_GREEN] = o[CH_BLUE] = o[CH_WHITE] = 0;
    o[CH_RED + idx] = colorMode == 1 ? (uint8_t)(255 * sinf(PI * frac)) : 255;
  }
  if (moves) o[CH_SPEED] = 0;  // let the head follow our curve

  if (blackout) {
    o[CH_DIMMER] = o[CH_STROBE] = 0;
    o[CH_RED] = o[CH_GREEN] = o[CH_BLUE] = o[CH_WHITE] = 0;
    o[CH_LASER_RED] = o[CH_LASER_GREEN] = o[CH_YELLOW_STROBE] = 0;
    o[CH_MACRO] = 0;
  }
}

static void computeOutput(float dt) {
  static float phase = 0, colorPos = 0;
  static uint32_t seenBeats = 0;
  uint32_t now = millis();

  // Music
  uint32_t nb = Audio::beats();
  bool newBeat = nb != seenBeats;
  if (newBeat) { beatStep += nb - seenBeats; seenBeats = nb; }
  uint32_t lb = Audio::lastBeatMs();
  beatPulse = lb ? expf(-(float)(now - lb) / 160.0f) : 0;
  musicLevel = Audio::level() / 100.0f;
  uint16_t bpm = Audio::bpm();
  tempoLocked = musicSync && bpm;

  float hz = 0.02f + (fxSpeed - 1) * (0.98f / 99.0f);  // 0.02..1 Hz
  float colorRate = hz * 4;                            // colours per second
  if (tempoLocked) {
    // One movement cycle per 8 / 4 / 2 beats depending on FX speed; one colour per beat.
    float beatsPerCycle = fxSpeed > 66 ? 2 : (fxSpeed > 33 ? 4 : 8);
    hz = bpm / 60.0f / beatsPerCycle;
    colorRate = bpm / 60.0f;
    if (newBeat) {  // pull the phase onto the beat grid so moves stay on the music
      float q = 2 * PI / beatsPerCycle;
      phase += (roundf(phase / q) * q - phase) * 0.5f;
      colorPos += (roundf(colorPos - 0.5f) + 0.5f - colorPos) * 0.5f;  // fade peaks on the beat
    }
  }
  phase = fmodf(phase + dt * hz * 2 * PI + 2 * PI, 2 * PI);
  colorPos = fmodf(colorPos + dt * colorRate + 4.0f, 4.0f);
  for (int i = 0; i < MAX_FIXTURES; i++) computeSlot(i, phase, colorPos);

  if ((int32_t)(identifyMasterUntil - now) > 0) {
    uint8_t* o = out[0];
    memset(&o[CH_STROBE], 0, FIXTURE_CHANNELS - CH_STROBE);
    o[CH_DIMMER] = 255;
    o[CH_WHITE] = (now / 150) % 2 ? 255 : 0;
  }
}

// ---------------- ESP-NOW ----------------
static void startEspNow() {
  if (esp_now_init() != ESP_OK) { Serial.println("esp_now_init failed"); return; }
  esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0;  // follow whatever channel the WiFi is on
  peer.ifidx = apMode ? WIFI_IF_AP : WIFI_IF_STA;
  peer.encrypt = false;
  esp_now_add_peer(&peer);
}

static void sendFrame() {
  static uint16_t seq = 0;
  FramePkt f;
  f.magic = LINK_MAGIC; f.version = LINK_VERSION; f.type = PKT_FRAME;
  f.wifiChannel = WiFi.channel();
  f.seq = seq++;
  f.dmxAddr = dmxAddr;
  memcpy(f.ch, out, sizeof(f.ch));
  esp_now_send(BROADCAST_MAC, (const uint8_t*)&f, sizeof(f));
  if (pendingRepeats) {
    pendingRepeats = pendingRepeats - 1;
    esp_now_send(BROADCAST_MAC, pendingBuf, pendingLen);
  }
}

// ---------------- WebSocket ----------------
static void appendArr(String& s, const uint8_t* a) {
  s += '[';
  for (int i = 0; i < FIXTURE_CHANNELS; i++) { if (i) s += ','; s += a[i]; }
  s += ']';
}

static String stateJson() {
  String s;
  s.reserve(1100);
  s = "{\"ch\":[";
  for (int f = 0; f < MAX_FIXTURES; f++) { if (f) s += ','; appendArr(s, base[f]); }
  s += "],\"out\":[";
  for (int f = 0; f < MAX_FIXTURES; f++) { if (f) s += ','; appendArr(s, out[f]); }
  s += "],\"fx\":";   s += fxId;
  s += ",\"fs\":";    s += fxSpeed;
  s += ",\"fz\":";    s += fxSize;
  s += ",\"sp\":";    s += fxSpread;
  s += ",\"bo\":";    s += blackout ? 1 : 0;
  s += ",\"ms\":";    s += musicSync ? 1 : 0;
  s += ",\"ss\":";    s += micSens;
  s += ",\"mic\":";   s += Audio::ok() ? 1 : 0;
  s += ",\"lv\":";    s += Audio::level();
  s += ",\"bpm\":";   s += Audio::bpm();
  s += ",\"bc\":";    s += Audio::beats();
  { float e, n, a, pk; Audio::debug(&e, &n, &a, &pk); char d[64];
    snprintf(d, sizeof(d), ",\"dbg\":[%.1f,%.1f,%.1f,%.1f]", e, n, a, pk); s += d; }
  s += ",\"addr\":";  s += dmxAddr;
  s += ",\"fps\":";   { static uint32_t lf = 0, lt = 0, fps = 0; uint32_t n = DmxOut::framesSent(), t = millis();
                        if (t - lt >= 1000) { fps = (n - lf) * 1000 / (t - lt); lf = n; lt = t; } s += fps; }
  s += ",\"net\":\""; s += apMode ? String("AP ") + WiFi.softAPIP().toString()
                                   : WiFi.SSID() + " " + WiFi.localIP().toString();
  s += "\",\"rssi\":"; s += apMode ? 0 : WiFi.RSSI();
  s += ",\"wch\":";   s += WiFi.channel();
  s += ",\"ver\":\"" FW_VERSION "\"";
  s += ",\"mq\":";    s += Mqtt::status();
  s += ",\"nodes\":[";
  uint32_t now = millis();
  bool first = true;
  portENTER_CRITICAL(&nodeMux);
  Node copy[MAX_NODES];
  memcpy(copy, nodes, sizeof(copy));
  portEXIT_CRITICAL(&nodeMux);
  for (int i = 0; i < MAX_NODES; i++) {
    const Node& n = copy[i];
    if (!n.used) continue;
    char mac[18];
    snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
             n.mac[0], n.mac[1], n.mac[2], n.mac[3], n.mac[4], n.mac[5]);
    if (!first) s += ',';
    first = false;
    s += "{\"i\":"; s += i;
    s += ",\"m\":\""; s += mac;
    s += "\",\"s\":"; s += n.slot;
    s += ",\"r\":"; s += n.rssi;
    s += ",\"q\":"; s += n.rxPerSec;
    s += ",\"a\":"; s += (now - n.lastSeen) / 1000;
    s += ",\"o\":"; s += n.ota;
    s += ",\"ip\":\""; s += n.ip ? IPAddress(n.ip).toString() : String("");
    s += "\",\"v\":\""; s += n.fw; s += '"';
    s += '}';
  }
  s += "]}";
  return s;
}

// Apply fn to every fixture whose bit is set in mask.
template <typename F> static void forMask(int mask, F fn) {
  for (int f = 0; f < MAX_FIXTURES; f++) if (mask & (1 << f)) fn(f);
}

// Called from the WebSocket task and the MQTT task.
void handleCommand(char* msg) {
  // c,mask,idx,val | p,mask,pan,tilt | e,id | fs,v | fz,v | sp,v | k,0/1 | a,addr
  // lon,mask,bri(-1 = keep) | col,mask,0..4 (off/R/G/B/W) | las,mask,0..3 (off/R/G/both)
  // as,node,slot | ota,node | id,node (-1 = master's own fixture)
  char* argv[4] = {nullptr};
  int argc = 0;
  char* save = nullptr;
  for (char* t = strtok_r(msg, ",", &save); t && argc < 4; t = strtok_r(nullptr, ",", &save)) argv[argc++] = t;
  if (!argc) return;
  const char* cmd = argv[0];
  int v1 = argc > 1 ? atoi(argv[1]) : 0;
  int v2 = argc > 2 ? atoi(argv[2]) : 0;
  int v3 = argc > 3 ? atoi(argv[3]) : 0;

  if (!strcmp(cmd, "c") && argc == 4 && v2 >= 0 && v2 < FIXTURE_CHANNELS) {
    forMask(v1, [&](int f) {
      base[f][v2] = clamp8(v3);
      if (v2 == CH_MACRO) macroResetAt[f] = (v3 >= 251) ? millis() + 3000 : 0;
    });
  } else if (!strcmp(cmd, "p") && argc == 4) {
    forMask(v1, [&](int f) { base[f][CH_PAN] = clamp8(v2); base[f][CH_TILT] = clamp8(v3); });
  } else if (!strcmp(cmd, "lon") && argc == 3) {  // light on (Home Assistant)
    forMask(v1, [&](int f) {
      uint8_t* b = base[f];
      if (v2 >= 0) b[CH_DIMMER] = clamp8(v2);
      else if (!b[CH_DIMMER]) b[CH_DIMMER] = 255;
      if (!b[CH_RED] && !b[CH_GREEN] && !b[CH_BLUE] && !b[CH_WHITE]) b[CH_WHITE] = 255;
    });
    blackout = false;
  } else if (!strcmp(cmd, "col") && argc == 3 && v2 >= 0 && v2 <= 4) {
    forMask(v1, [&](int f) {
      memset(&base[f][CH_RED], 0, 4);
      if (v2) base[f][CH_RED + v2 - 1] = 255;
    });
  } else if (!strcmp(cmd, "las") && argc == 3 && v2 >= 0 && v2 <= 3) {
    forMask(v1, [&](int f) {
      base[f][CH_LASER_RED] = (v2 & 1) ? 255 : 0;
      base[f][CH_LASER_GREEN] = (v2 & 2) ? 255 : 0;
    });
  } else if (!strcmp(cmd, "e") && argc > 1) {
    fxId = v1 < FX_COUNT ? v1 : FX_OFF;
  } else if (!strcmp(cmd, "fs") && argc > 1) {
    fxSpeed = constrain(v1, 1, 100);
  } else if (!strcmp(cmd, "fz") && argc > 1) {
    fxSize = constrain(v1, 0, 127);
  } else if (!strcmp(cmd, "sp") && argc > 1) {
    fxSpread = constrain(v1, 0, 100);
  } else if (!strcmp(cmd, "k") && argc > 1) {
    blackout = v1 != 0;
  } else if (!strcmp(cmd, "ms") && argc > 1) {
    musicSync = v1 != 0;
  } else if (!strcmp(cmd, "ss") && argc > 1) {
    micSens = constrain(v1, 1, 100);
    Audio::setSensitivity(micSens);
  } else if (!strcmp(cmd, "a") && argc > 1) {
    setAddress(v1);
  } else if (!strcmp(cmd, "as") && argc == 3 && v1 >= 0 && v1 < MAX_NODES && v2 >= 1 && v2 < MAX_FIXTURES) {
    if (!nodes[v1].used) return;
    nodes[v1].slot = v2;  // optimistic; the next beacon confirms
    queueCmd(CMD_ASSIGN, nodes[v1].mac, v2);
    stateDirty = true;
    return;
  } else if (!strcmp(cmd, "ota") && argc > 1 && v1 >= 0 && v1 < MAX_NODES && nodes[v1].used) {
    nodes[v1].ota = NODE_OTA_CONNECTING;  // optimistic; the next beacon confirms
    queueOta(nodes[v1].mac);
    stateDirty = true;
    return;
  } else if (!strcmp(cmd, "id") && argc > 1) {
    if (v1 < 0) identifyMasterUntil = millis() + 3000;
    else if (v1 < MAX_NODES && nodes[v1].used) queueCmd(CMD_IDENTIFY, nodes[v1].mac, 0);
    return;
  } else return;
  markChanged();
}

// State for Home Assistant: names instead of raw values. "all" mirrors fixture 1.
static void haFixture(String& s, const uint8_t* b) {
  bool anyColor = b[CH_RED] || b[CH_GREEN] || b[CH_BLUE] || b[CH_WHITE];
  int color = 0;
  for (int i = 0; i < 4 && !color; i++) if (b[CH_RED + i]) color = i + 1;
  int las = (b[CH_LASER_RED] ? 1 : 0) | (b[CH_LASER_GREEN] ? 2 : 0);
  uint8_t m = b[CH_MACRO];
  int prog = m < 50 ? 0 : m < 100 ? 1 : m < 150 ? 2 : m < 200 ? 3 : m < 250 ? 4 : 5;
  s += "{\"on\":";      s += (!blackout && b[CH_DIMMER] && anyColor) ? 1 : 0;
  s += ",\"bri\":";     s += b[CH_DIMMER];
  s += ",\"color\":\""; s += COLOR_NAMES[color];
  s += "\",\"las\":\""; s += LASER_NAMES[las];
  s += "\",\"prog\":\""; s += PROG_NAMES[prog];
  s += "\",\"pan\":";   s += b[CH_PAN];
  s += ",\"tilt\":";    s += b[CH_TILT];
  s += '}';
}

String haStateJson() {
  String s;
  s.reserve(700);
  s = "{\"all\":";
  haFixture(s, base[0]);
  s += ",\"f\":[";
  for (int f = 0; f < MAX_FIXTURES; f++) { if (f) s += ','; haFixture(s, base[f]); }
  s += "],\"fx\":\""; s += FX_NAMES[fxId < FX_NAME_COUNT ? fxId : 0];
  s += "\",\"fs\":";  s += fxSpeed;
  s += ",\"fz\":";    s += fxSize;
  s += ",\"sp\":";    s += fxSpread;
  s += ",\"bo\":\"";  s += blackout ? "ON" : "OFF";
  s += "\",\"ms\":\""; s += musicSync ? "ON" : "OFF";
  s += "\",\"ss\":";  s += micSens;
  s += '}';
  return s;
}

static void onWsEvent(AsyncWebSocket*, AsyncWebSocketClient* client, AwsEventType type,
                      void* arg, uint8_t* data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    client->text(stateJson());
  } else if (type == WS_EVT_DATA) {
    AwsFrameInfo* info = (AwsFrameInfo*)arg;
    if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT && len < 64) {
      char buf[64];
      memcpy(buf, data, len);
      buf[len] = 0;
      handleCommand(buf);
    }
  }
}

// ---------------- WiFi ----------------
static void startWifi() {
  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  WiFi.setHostname("dmx-master");

  if (ssid.length()) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);  // power save adds 100+ ms latency to WebSocket and ESP-NOW
    WiFi.begin(ssid.c_str(), pass.c_str());
    WiFi.setTxPower(WIFI_TX_POWER);
    Serial.printf("Connecting to %s", ssid.c_str());
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < STA_TIMEOUT_MS) {
      delay(250); Serial.print('.');
    }
    Serial.println();
    if (WiFi.status() == WL_CONNECTED) {
      // If the router later moves to another channel, the STA reconnects on the
      // new one; ESP-NOW broadcasts follow automatically and nodes rescan.
      WiFi.setAutoReconnect(true);
      Serial.printf("Connected. Open http://%s  or http://%s.local  (channel %d)\n",
                    WiFi.localIP().toString().c_str(), MDNS_NAME, WiFi.channel());
      return;
    }
    Serial.println("WiFi failed, starting AP");
    WiFi.disconnect(true);
  }
  apMode = true;
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  WiFi.softAP(AP_SSID, AP_PASS);
  WiFi.setTxPower(WIFI_TX_POWER);
  Serial.printf("AP \"%s\" pass \"%s\" -> http://%s  (channel %d)\n", AP_SSID, AP_PASS,
                WiFi.softAPIP().toString().c_str(), WiFi.channel());
}

// ---------------- Setup / loop ----------------
void setup() {
  KEEP_ROLE_TAG();
  Serial.begin(115200);
  Serial.printf("DMX master firmware %s\n", FW_VERSION);
  pinMode(PIN_STATUS_LED, OUTPUT);
  digitalWrite(PIN_STATUS_LED, HIGH);

  for (int f = 0; f < MAX_FIXTURES; f++) memcpy(base[f], DEFAULT_BASE, FIXTURE_CHANNELS);

  prefs.begin("dmx", false);
  dmxAddr = prefs.getUShort("addr", 1);
  loadState();  // come back up exactly as before the power cut

  DmxOut::begin();
  Audio::setSensitivity(micSens);
  Audio::begin();
  startWifi();
  startEspNow();
  MDNS.begin(MDNS_NAME);
  MDNS.addService("http", "tcp", 80);
  Mqtt::begin();

  ws.onEvent(onWsEvent);
  server.addHandler(&ws);
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* r) {
    r->send(200, "text/html", (const uint8_t*)INDEX_HTML, strlen(INDEX_HTML));
  });
  server.on("/wifi", HTTP_POST, [](AsyncWebServerRequest* r) {
    String ssid = r->hasParam("ssid", true) ? r->getParam("ssid", true)->value() : "";
    String pass = r->hasParam("pass", true) ? r->getParam("pass", true)->value() : "";
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    r->send(200, "text/html",
            "<meta name=viewport content='width=device-width'><body style='background:#111;color:#eee;font-family:sans-serif'>"
            "<h3>Saved. Rebooting...</h3><p>Join your home WiFi and open http://dmx.local "
            "(or the IP shown in the serial monitor). If it fails, the DMX-Master AP comes back.</p>");
    restartAt = millis() + 1500;
  });
  // MQTT broker settings. Empty password field = keep the saved one.
  server.on("/mqtt", HTTP_GET, [](AsyncWebServerRequest* r) {
    Preferences p;
    p.begin("mqtt", true);
    String j = "{\"host\":\"" + p.getString("host", "") + "\",\"port\":" + String(p.getUShort("port", 1883)) +
               ",\"user\":\"" + p.getString("user", "") + "\"}";
    p.end();
    r->send(200, "application/json", j);
  });
  server.on("/mqtt", HTTP_POST, [](AsyncWebServerRequest* r) {
    auto arg = [&](const char* k) { return r->hasParam(k, true) ? r->getParam(k, true)->value() : String(""); };
    Preferences p;
    p.begin("mqtt", false);
    p.putString("host", arg("host"));
    p.putUShort("port", arg("port").length() ? arg("port").toInt() : 1883);
    p.putString("user", arg("user"));
    if (arg("pass").length()) p.putString("pass", arg("pass"));
    if (!arg("host").length()) p.remove("pass");
    p.end();
    Mqtt::reconfigure();
    r->send(200, "text/plain", "OK");
  });

  // Firmware upload from the web app. Rejects images that aren't master builds.
  static RoleScan roleScan;
  static bool rejected = false;
  server.on("/update", HTTP_POST,
    [](AsyncWebServerRequest* r) {
      bool ok = !rejected && !Update.hasError();
      r->send(ok ? 200 : 400, "text/plain",
              ok ? "OK" : rejected ? "Not a master firmware (use .pio/build/master/firmware.bin)"
                                   : Update.errorString());
      if (ok) restartAt = millis() + 800;
    },
    [](AsyncWebServerRequest* r, const String& fn, size_t index, uint8_t* data, size_t len, bool final) {
      if (index == 0) {
        rejected = false;
        roleScan.begin("MASTER");
        Update.begin(UPDATE_SIZE_UNKNOWN);
      }
      roleScan.feed(data, len);
      if (Update.isRunning()) Update.write(data, len);
      if (final) {
        if (roleScan.found()) Update.end(true);
        else { rejected = true; Update.abort(); }
      }
    });

  // PlatformIO network upload: pio run -e master_ota -t upload
  ArduinoOTA.setHostname(MDNS_NAME);
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.setMdnsEnabled(false);  // MDNS already started above
  ArduinoOTA.begin();

  server.onNotFound([](AsyncWebServerRequest* r) { r->redirect("/"); });
  server.begin();
}

void loop() {
  static uint32_t lastFx = millis(), lastPush = 0;
  uint32_t now = millis();

  if (now - lastFx >= LINK_FRAME_MS) {  // 50 Hz: effects -> local DMX -> ESP-NOW
    float dt = (now - lastFx) / 1000.0f;
    lastFx = now;
    for (int f = 0; f < MAX_FIXTURES; f++) {
      if (macroResetAt[f] && (int32_t)(now - macroResetAt[f]) >= 0) {
        base[f][CH_MACRO] = 0; macroResetAt[f] = 0; markChanged();
      }
    }
    computeOutput(dt);
    DmxOut::setRange(dmxAddr, out[0], FIXTURE_CHANNELS);
    sendFrame();
  }

  // Push state: on change (max 20/s), while an effect runs (10/s), else once a second.
  uint32_t period = stateDirty ? 50 : ((fxId != FX_OFF || Audio::ok()) ? 100 : 1000);  // 10/s feeds the level meter
  if (now - lastPush >= period) {
    lastPush = now;
    stateDirty = false;
    if (ws.count()) ws.textAll(stateJson());
    ws.cleanupClients();
  }

  // LED: fast blink in AP mode, short heartbeat when on home WiFi.
  bool on = apMode ? (now % 200) < 100 : (now % 1000) < 50;
  digitalWrite(PIN_STATUS_LED, on ? LOW : HIGH);

  // Persist the look a few seconds after the last change.
  static uint32_t savedVersion = stateVersion;
  if (savedVersion != stateVersion && now - changedAt >= SAVE_DELAY_MS) {
    savedVersion = stateVersion;
    saveState();
  }

  Mqtt::loop();
  ArduinoOTA.handle();
  if (restartAt && (int32_t)(now - restartAt) >= 0) ESP.restart();
}
#endif
