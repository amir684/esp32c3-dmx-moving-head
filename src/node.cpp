// Fixture node firmware (env:node): receives frames from the master over
// ESP-NOW and drives its own fixture over DMX. Normally no WiFi network; for a
// firmware update the master tells it to join WiFi, and it then serves /update
// and ArduinoOTA until flashed (or NODE_OTA_TIMEOUT_MS passes).
#ifdef ROLE_NODE
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include <WebServer.h>
#include <Update.h>
#include <ArduinoOTA.h>

#include "config.h"
#include "fixture.h"
#include "link.h"
#include "dmx_out.h"
#include "ota_util.h"

ROLE_TAG_DEFINE("NODE");

static Preferences prefs;
static uint8_t mySlot = 1;          // 1..MAX_FIXTURES-1, set from the master's UI
static uint8_t myMac[6];
static uint8_t curChannel = 1;
static uint8_t savedChannel = 0;
static uint32_t nextHop = 0;        // millis() of the next channel hop while unlinked

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t rxCh[FIXTURE_CHANNELS];  // latest values for our slot
static uint8_t masterMac[6];
static volatile bool haveMaster = false;
static volatile uint16_t rxAddr = 1;
static volatile uint32_t lastRx = 0, rxCount = 0;
static volatile int8_t lastRssi = 0;
static volatile uint32_t identifyUntil = 0;
static volatile uint8_t pendingSlot = 0;   // NVS write happens in loop, not in the WiFi task

// ---- OTA ----
static OtaPkt otaPkt;
static volatile bool otaPending = false;   // packet waiting to be decrypted in loop
static NodeOtaState otaState = NODE_OTA_IDLE;
static uint32_t otaSince = 0;
static WebServer* web = nullptr;
static RoleScan roleScan;
static bool uploadRejected = false;

// Runs in the WiFi task: copy and get out.
static void onRecv(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
  if (len < 3 || data[0] != LINK_MAGIC || data[1] != LINK_VERSION) return;
  uint32_t now = millis();
  if (data[2] == PKT_FRAME && len == sizeof(FramePkt)) {
    const FramePkt* f = (const FramePkt*)data;
    portENTER_CRITICAL(&mux);
    memcpy(rxCh, f->ch[mySlot], FIXTURE_CHANNELS);
    memcpy(masterMac, info->src_addr, 6);
    portEXIT_CRITICAL(&mux);
    rxAddr = f->dmxAddr;
    haveMaster = true;
    lastRssi = info->rx_ctrl->rssi;
    lastRx = now ? now : 1;
    rxCount = rxCount + 1;
  } else if (data[2] == PKT_CMD && len == sizeof(CmdPkt)) {
    const CmdPkt* c = (const CmdPkt*)data;
    if (memcmp(c->target, myMac, 6)) return;
    if (c->cmd == CMD_ASSIGN && c->arg >= 1 && c->arg < MAX_FIXTURES) pendingSlot = c->arg;
    else if (c->cmd == CMD_IDENTIFY) identifyUntil = now + 3000;
  } else if (data[2] == PKT_OTA && len == sizeof(OtaPkt)) {
    const OtaPkt* o = (const OtaPkt*)data;
    if (memcmp(o->target, myMac, 6) || otaPending) return;
    memcpy(&otaPkt, o, sizeof(otaPkt));
    otaPending = true;
  }
}

static void sendBeacon(uint8_t rxPerSec) {
  uint8_t mac[6];
  portENTER_CRITICAL(&mux);
  memcpy(mac, masterMac, 6);
  portEXIT_CRITICAL(&mux);
  if (!esp_now_is_peer_exist(mac)) {   // master MAC differs between its STA and AP mode
    esp_now_peer_info_t peer = {};
    memcpy(peer.peer_addr, mac, 6);
    peer.channel = 0;                  // = current channel
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    esp_now_add_peer(&peer);
  }
  BeaconPkt b = {};
  b.magic = LINK_MAGIC; b.version = LINK_VERSION; b.type = PKT_BEACON;
  b.slot = mySlot;
  b.rssi = lastRssi;
  b.rxPerSec = rxPerSec;
  b.uptimeS = millis() / 1000;
  b.ota = otaState;
  b.ip = otaState == NODE_OTA_READY ? (uint32_t)WiFi.localIP() : 0;
  strncpy(b.fw, FW_VERSION, sizeof(b.fw) - 1);
  esp_now_send(mac, (const uint8_t*)&b, sizeof(b));
}

// ---------------- OTA ----------------
static void cors() {
  web->sendHeader("Access-Control-Allow-Origin", "*");
  web->sendHeader("Access-Control-Allow-Methods", "POST, OPTIONS");
  web->sendHeader("Access-Control-Allow-Headers", "*");
}

static void startOtaServer() {
  web = new WebServer(80);
  web->on("/", HTTP_GET, [] {
    web->send(200, "text/html",
      "<meta name=viewport content='width=device-width'><body style='background:#111;color:#eee;font-family:sans-serif'>"
      "<h3>DMX node " FW_VERSION "</h3><form method=post action=/update enctype=multipart/form-data>"
      "<input type=file name=firmware accept=.bin> <button>Flash</button></form>");
  });
  web->on("/update", HTTP_OPTIONS, [] { cors(); web->send(204); });
  web->on("/update", HTTP_POST,
    [] {  // after the upload finished
      cors();
      bool ok = !uploadRejected && !Update.hasError();
      web->send(ok ? 200 : 400, "text/plain",
                ok ? "OK" : uploadRejected ? "Not a node firmware (use .pio/build/node/firmware.bin)"
                                           : Update.errorString());
      if (ok) { delay(500); ESP.restart(); }
    },
    [] {  // upload chunks
      HTTPUpload& u = web->upload();
      if (u.status == UPLOAD_FILE_START) {
        uploadRejected = false;
        roleScan.begin("NODE");
        Update.begin(UPDATE_SIZE_UNKNOWN);
      } else if (u.status == UPLOAD_FILE_WRITE) {
        roleScan.feed(u.buf, u.currentSize);
        Update.write(u.buf, u.currentSize);
      } else if (u.status == UPLOAD_FILE_END) {
        if (roleScan.found()) Update.end(true);
        else { uploadRejected = true; Update.abort(); }
      } else if (u.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
      }
    });
  web->begin();

  char host[16];
  snprintf(host, sizeof(host), "dmx-node-%d", mySlot + 1);
  ArduinoOTA.setHostname(host);
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.begin();
  Serial.printf("Update mode: http://%s  (or %s.local for PlatformIO)\n",
                WiFi.localIP().toString().c_str(), host);
}

static void handleOta(uint32_t now) {
  if (otaPending) {
    OtaCreds c;
    bool ok = linkCrypt(false, otaPkt.iv, otaPkt.ct, sizeof(c), (uint8_t*)&c, otaPkt.tag);
    otaPending = false;
    if (!ok) { Serial.println("OTA request failed to decrypt (LINK_KEY mismatch?)"); otaState = NODE_OTA_FAILED; return; }
    if (otaState == NODE_OTA_CONNECTING || otaState == NODE_OTA_READY) return;
    c.ssid[sizeof(c.ssid) - 1] = 0;
    c.pass[sizeof(c.pass) - 1] = 0;
    Serial.printf("Update requested, joining %s\n", c.ssid);
    WiFi.begin(c.ssid, c.pass);
    memset(&c, 0, sizeof(c));
    otaState = NODE_OTA_CONNECTING;
    otaSince = now;
  }
  if (otaState == NODE_OTA_CONNECTING) {
    if (WiFi.status() == WL_CONNECTED) {
      startOtaServer();
      otaState = NODE_OTA_READY;
      otaSince = now;
    } else if (now - otaSince > 20000) {
      Serial.println("Could not join WiFi, back to normal");
      WiFi.disconnect();
      otaState = NODE_OTA_FAILED;
    }
  } else if (otaState == NODE_OTA_READY) {
    web->handleClient();
    ArduinoOTA.handle();
    if (now - otaSince > NODE_OTA_TIMEOUT_MS || WiFi.status() != WL_CONNECTED) ESP.restart();
  }
}

void setup() {
  KEEP_ROLE_TAG();
  Serial.begin(115200);
  pinMode(PIN_STATUS_LED, OUTPUT);
  digitalWrite(PIN_STATUS_LED, HIGH);

  prefs.begin("node", false);
  mySlot = prefs.getUChar("slot", 1);
  if (mySlot < 1 || mySlot >= MAX_FIXTURES) mySlot = 1;
  savedChannel = curChannel = prefs.getUChar("chan", 1);
  if (curChannel < 1 || curChannel > 13) curChannel = 1;

  DmxOut::begin();

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  WiFi.setSleep(false);
  WiFi.setTxPower(WIFI_TX_POWER);
  esp_wifi_set_channel(curChannel, WIFI_SECOND_CHAN_NONE);
  WiFi.macAddress(myMac);

  if (esp_now_init() != ESP_OK) {
    Serial.println("esp_now_init failed");
    return;
  }
  esp_now_register_recv_cb(onRecv);
  nextHop = millis() + 600;  // listen on the remembered channel a bit longer first
  Serial.printf("Firmware %s\n", FW_VERSION);
  Serial.printf("Node %02X:%02X:%02X:%02X:%02X:%02X  fixture %d  start channel %d\n",
                myMac[0], myMac[1], myMac[2], myMac[3], myMac[4], myMac[5], mySlot + 1, curChannel);
}

void loop() {
  static uint32_t lastOut = 0, lastBeacon = 0, lastCount = 0;
  static uint16_t outAddr = 1;
  static bool wasLinked = false;
  uint32_t now = millis();
  uint32_t rx = lastRx;
  uint32_t age = rx ? now - rx : UINT32_MAX;
  bool linked = age < LINK_LOST_MS;

  if (pendingSlot) {
    mySlot = pendingSlot;
    pendingSlot = 0;
    prefs.putUChar("slot", mySlot);
    Serial.printf("Assigned to fixture %d\n", mySlot + 1);
  }

  handleOta(now);
  bool onWifi = otaState == NODE_OTA_CONNECTING || otaState == NODE_OTA_READY;  // STA owns the channel then

  // ---- channel follow: hop 1..13 until the master's frames show up ----
  if (!linked && !onWifi && (int32_t)(now - nextHop) >= 0) {
    nextHop = now + LINK_HOP_MS;
    curChannel = curChannel % 13 + 1;
    esp_wifi_set_channel(curChannel, WIFI_SECOND_CHAN_NONE);
  }
  if (linked && !wasLinked) {
    Serial.printf("Linked on channel %d\n", curChannel);
    if (curChannel != savedChannel) { savedChannel = curChannel; prefs.putUChar("chan", curChannel); }
  }
  if (!linked && wasLinked) Serial.println("Link lost, scanning channels");
  wasLinked = linked;

  // ---- DMX output ----
  if (now - lastOut >= LINK_FRAME_MS) {
    lastOut = now;
    uint8_t out[FIXTURE_CHANNELS];
    portENTER_CRITICAL(&mux);
    memcpy(out, rxCh, sizeof(out));
    portEXIT_CRITICAL(&mux);

    if (age >= LINK_DARK_MS) {
      memset(out, 0, sizeof(out));   // long silence: everything off
    } else if (!linked) {             // short dropout: hold the look, kill the risky parts
      out[CH_LASER_RED] = out[CH_LASER_GREEN] = 0;
      out[CH_STROBE] = out[CH_YELLOW_STROBE] = out[CH_MACRO] = 0;
    }
    if ((int32_t)(identifyUntil - now) > 0) {  // flash white so you can see which one it is
      memset(&out[CH_STROBE], 0, FIXTURE_CHANNELS - CH_STROBE);
      out[CH_DIMMER] = 255;
      out[CH_WHITE] = (now / 150) % 2 ? 255 : 0;
    }

    uint16_t addr = rxAddr;
    if (addr != outAddr) {
      uint8_t zeros[FIXTURE_CHANNELS] = {0};
      DmxOut::setRange(outAddr, zeros, FIXTURE_CHANNELS);
      outAddr = addr;
    }
    DmxOut::setRange(outAddr, out, FIXTURE_CHANNELS);
  }

  // ---- status beacon to the master ----
  if (now - lastBeacon >= LINK_BEACON_MS) {
    uint32_t n = rxCount;
    uint8_t perSec = min<uint32_t>(255, (n - lastCount) * 1000 / (now - lastBeacon));
    lastCount = n;
    lastBeacon = now;
    if (linked && haveMaster) sendBeacon(perSec);
  }

  // LED: fast blink while searching, heartbeat when linked, solid while identifying / in update mode.
  bool on;
  if ((int32_t)(identifyUntil - now) > 0 || otaState == NODE_OTA_READY) on = true;
  else if (!linked) on = (now % 200) < 100;
  else on = (now % 1000) < 50;
  digitalWrite(PIN_STATUS_LED, on ? LOW : HIGH);
}
#endif
