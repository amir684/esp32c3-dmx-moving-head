// MQTT + Home Assistant auto-discovery for the master.
// Uses ESP-IDF's esp-mqtt client: it runs in its own task, so a slow or dead
// broker never blocks loop() (which must keep the ESP-NOW frames flowing).
//
// Topics (base "dmx"):
//   dmx/status                    online / offline (LWT), retained
//   dmx/state                     JSON for all entities, retained
//   dmx/<target>/<field>/set      commands; target = all | f1..f4 | fx
#ifdef ROLE_MASTER
#include "master.h"
#include <WiFi.h>
#include <Preferences.h>
#include "mqtt_client.h"
#include "config.h"

#define TOPIC_BASE  "dmx"
#define DISC_PREFIX "homeassistant"

namespace {
esp_mqtt_client_handle_t client = nullptr;
volatile int st = 0;
volatile bool needDiscovery = false, needState = false, reconfig = false;
String host, user, pass, devId;
uint16_t port = 1883;
uint32_t publishedVersion = 0;
uint32_t lastPub = 0;

int indexOf(const char* const* names, size_t n, const char* v) {
  for (size_t i = 0; i < n; i++) if (!strcasecmp(names[i], v)) return i;
  return -1;
}

// ---------- incoming commands ----------
void onCommand(const char* topic, const char* payload) {
  char t[64];
  strlcpy(t, topic, sizeof(t));
  char* save = nullptr;
  char* part[5] = {nullptr};
  int n = 0;
  for (char* p = strtok_r(t, "/", &save); p && n < 5; p = strtok_r(nullptr, "/", &save)) part[n++] = p;
  if (n != 4 || strcmp(part[0], TOPIC_BASE) || strcmp(part[3], "set")) return;
  const char* target = part[1];
  const char* field = part[2];

  int mask = 0;
  bool fx = !strcmp(target, "fx");
  if (!strcmp(target, "all")) mask = 0x0F;
  else if (target[0] == 'f' && target[1] >= '1' && target[1] <= '4' && !target[2]) mask = 1 << (target[1] - '1');
  else if (!fx) return;

  int num = (int)lroundf(atof(payload));
  char cmd[48];
  cmd[0] = 0;
  if (fx) {
    if (!strcmp(field, "effect")) {
      int i = indexOf(FX_NAMES, FX_NAME_COUNT, payload);
      if (i >= 0) snprintf(cmd, sizeof(cmd), "e,%d", i);
    } else if (!strcmp(field, "speed")) snprintf(cmd, sizeof(cmd), "fs,%d", num);
    else if (!strcmp(field, "size"))   snprintf(cmd, sizeof(cmd), "fz,%d", num);
    else if (!strcmp(field, "wave"))   snprintf(cmd, sizeof(cmd), "sp,%d", num);
    else if (!strcmp(field, "music"))  snprintf(cmd, sizeof(cmd), "ms,%d", !strcasecmp(payload, "ON") ? 1 : 0);
    else if (!strcmp(field, "sensitivity")) snprintf(cmd, sizeof(cmd), "ss,%d", num);
  } else if (!strcmp(field, "light")) {
    // template light: "on,<brightness or -1>" / "off"
    if (!strncmp(payload, "on", 2)) {
      const char* c = strchr(payload, ',');
      snprintf(cmd, sizeof(cmd), "lon,%d,%d", mask, c ? atoi(c + 1) : -1);
    } else {
      snprintf(cmd, sizeof(cmd), "c,%d,3,0", mask);  // dimmer to 0, colours kept
    }
  } else if (!strcmp(field, "color")) {
    int i = indexOf(COLOR_NAMES, 5, payload);
    if (i >= 0) snprintf(cmd, sizeof(cmd), "col,%d,%d", mask, i);
  } else if (!strcmp(field, "lasers")) {
    int i = indexOf(LASER_NAMES, 4, payload);
    if (i >= 0) snprintf(cmd, sizeof(cmd), "las,%d,%d", mask, i);
  } else if (!strcmp(field, "program")) {
    int i = indexOf(PROG_NAMES, PROG_NAME_COUNT, payload);
    if (i >= 0) snprintf(cmd, sizeof(cmd), "c,%d,12,%d", mask, PROG_VALUES[i]);
  } else if (!strcmp(field, "pan")) {
    snprintf(cmd, sizeof(cmd), "c,%d,0,%d", mask, num);
  } else if (!strcmp(field, "tilt")) {
    snprintf(cmd, sizeof(cmd), "c,%d,1,%d", mask, num);
  } else if (!strcmp(field, "blackout")) {
    snprintf(cmd, sizeof(cmd), "k,%d", !strcasecmp(payload, "ON") ? 1 : 0);
  }
  if (cmd[0]) handleCommand(cmd);
}

void onEvent(void*, esp_event_base_t, int32_t id, void* data) {
  esp_mqtt_event_handle_t e = (esp_mqtt_event_handle_t)data;
  switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
      st = 2;
      esp_mqtt_client_publish(client, TOPIC_BASE "/status", "online", 0, 1, 1);
      esp_mqtt_client_subscribe_single(client, TOPIC_BASE "/+/+/set", 0);
      esp_mqtt_client_subscribe_single(client, DISC_PREFIX "/status", 0);
      needDiscovery = needState = true;
      Serial.println("MQTT connected");
      break;
    case MQTT_EVENT_DISCONNECTED:
      if (st == 2) Serial.println("MQTT disconnected");
      st = 1;
      break;
    case MQTT_EVENT_DATA: {
      if (e->current_data_offset != 0 || e->data_len != e->total_data_len) break;  // no fragments
      if (e->topic_len >= 64 || e->data_len >= 64) break;
      char topic[64], payload[64];
      memcpy(topic, e->topic, e->topic_len);     topic[e->topic_len] = 0;
      memcpy(payload, e->data, e->data_len);     payload[e->data_len] = 0;
      if (!strcmp(topic, DISC_PREFIX "/status")) {
        if (!strcmp(payload, "online")) needDiscovery = needState = true;  // HA restarted
      } else {
        onCommand(topic, payload);
      }
      break;
    }
    default: break;
  }
}

// ---------- discovery ----------
String deviceJson() {
  return String("{\"identifiers\":[\"") + devId + "\"],\"name\":\"DMX Lights\",\"manufacturer\":\"DIY\","
         "\"model\":\"ESP32-C3 DMX master\",\"sw_version\":\"" FW_VERSION "\","
         "\"configuration_url\":\"http://" + WiFi.localIP().toString() + "\"}";
}

String options(const char* const* names, size_t n) {
  String s = "[";
  for (size_t i = 0; i < n; i++) { if (i) s += ','; s += '"'; s += names[i]; s += '"'; }
  return s + "]";
}

void entity(const char* comp, const String& obj, const String& name, const String& extra, const String& dev) {
  String topic = String(DISC_PREFIX "/") + comp + "/" + devId + "/" + obj + "/config";
  String p = "{\"name\":\"" + name + "\",\"unique_id\":\"" + devId + "_" + obj +
             "\",\"availability_topic\":\"" TOPIC_BASE "/status\",\"state_topic\":\"" TOPIC_BASE "/state\"," +
             extra + ",\"device\":" + dev + "}";
  esp_mqtt_client_enqueue(client, topic.c_str(), p.c_str(), p.length(), 1, 1, true);
}

void publishDiscovery() {
  String dev = deviceJson();
  for (int t = 0; t <= 4; t++) {
    String tgt = t ? "f" + String(t) : "all";
    String js = t ? "f[" + String(t - 1) + "]" : "all";       // path inside dmx/state
    String nm = t ? "Fixture " + String(t) : "All";
    String cmdBase = String("\"command_topic\":\"" TOPIC_BASE "/") + tgt + "/";

    entity("light", tgt + "_light", nm,
           "\"schema\":\"template\"," + cmdBase + "light/set\","
           "\"command_on_template\":\"on,{{ brightness | default(-1) }}\",\"command_off_template\":\"off\","
           "\"state_template\":\"{{ 'on' if value_json." + js + ".on else 'off' }}\","
           "\"brightness_template\":\"{{ value_json." + js + ".bri }}\"", dev);
    entity("select", tgt + "_color", nm + " color",
           cmdBase + "color/set\",\"options\":" + options(COLOR_NAMES, 5) +
           ",\"value_template\":\"{{ value_json." + js + ".color }}\",\"icon\":\"mdi:palette\"", dev);
    entity("select", tgt + "_lasers", nm + " lasers",
           cmdBase + "lasers/set\",\"options\":" + options(LASER_NAMES, 4) +
           ",\"value_template\":\"{{ value_json." + js + ".las }}\",\"icon\":\"mdi:laser-pointer\"", dev);
    entity("select", tgt + "_program", nm + " program",
           cmdBase + "program/set\",\"options\":" + options(PROG_NAMES, PROG_NAME_COUNT) +
           ",\"value_template\":\"{{ value_json." + js + ".prog }}\",\"icon\":\"mdi:play-box-multiple\"", dev);
    if (t) {
      entity("number", tgt + "_pan", nm + " pan",
             cmdBase + "pan/set\",\"min\":0,\"max\":255,\"mode\":\"slider\","
             "\"value_template\":\"{{ value_json." + js + ".pan }}\",\"icon\":\"mdi:pan-horizontal\"", dev);
      entity("number", tgt + "_tilt", nm + " tilt",
             cmdBase + "tilt/set\",\"min\":0,\"max\":255,\"mode\":\"slider\","
             "\"value_template\":\"{{ value_json." + js + ".tilt }}\",\"icon\":\"mdi:pan-vertical\"", dev);
    }
  }
  const String fxCmd = "\"command_topic\":\"" TOPIC_BASE "/fx/";
  entity("select", "effect", "Effect",
         fxCmd + "effect/set\",\"options\":" + options(FX_NAMES, FX_NAME_COUNT) +
         ",\"value_template\":\"{{ value_json.fx }}\",\"icon\":\"mdi:auto-fix\"", dev);
  entity("number", "fx_speed", "Effect speed",
         fxCmd + "speed/set\",\"min\":1,\"max\":100,\"mode\":\"slider\",\"value_template\":\"{{ value_json.fs }}\"", dev);
  entity("number", "fx_size", "Effect size",
         fxCmd + "size/set\",\"min\":0,\"max\":127,\"mode\":\"slider\",\"value_template\":\"{{ value_json.fz }}\"", dev);
  entity("number", "fx_wave", "Effect wave",
         fxCmd + "wave/set\",\"min\":0,\"max\":100,\"mode\":\"slider\",\"value_template\":\"{{ value_json.sp }}\"", dev);
  entity("switch", "music_sync", "Music sync",
         fxCmd + "music/set\",\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
         "\"state_on\":\"ON\",\"state_off\":\"OFF\",\"value_template\":\"{{ value_json.ms }}\",\"icon\":\"mdi:music\"", dev);
  entity("number", "mic_sens", "Mic sensitivity",
         fxCmd + "sensitivity/set\",\"min\":1,\"max\":100,\"mode\":\"slider\",\"value_template\":\"{{ value_json.ss }}\","
         "\"icon\":\"mdi:microphone\"", dev);
  entity("switch", "blackout", "Blackout",
         "\"command_topic\":\"" TOPIC_BASE "/all/blackout/set\",\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
         "\"state_on\":\"ON\",\"state_off\":\"OFF\",\"value_template\":\"{{ value_json.bo }}\",\"icon\":\"mdi:lightbulb-off\"", dev);
}

void start() {
  if (client) {
    esp_mqtt_client_stop(client);
    esp_mqtt_client_destroy(client);
    client = nullptr;
  }
  Preferences p;
  p.begin("mqtt", true);
  host = p.getString("host", "");
  port = p.getUShort("port", 1883);
  user = p.getString("user", "");
  pass = p.getString("pass", "");
  p.end();
  if (!host.length() || WiFi.getMode() != WIFI_STA) { st = 0; return; }  // no broker in AP mode

  esp_mqtt_client_config_t cfg = {};
  cfg.broker.address.hostname = host.c_str();
  cfg.broker.address.port = port;
  cfg.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
  cfg.credentials.client_id = devId.c_str();
  if (user.length()) cfg.credentials.username = user.c_str();
  if (pass.length()) cfg.credentials.authentication.password = pass.c_str();
  cfg.session.last_will.topic = TOPIC_BASE "/status";
  cfg.session.last_will.msg = "offline";
  cfg.session.last_will.retain = 1;
  cfg.session.last_will.qos = 1;
  cfg.buffer.size = 1024;
  cfg.buffer.out_size = 1536;  // discovery configs are ~700 bytes
  client = esp_mqtt_client_init(&cfg);
  if (!client) { st = 0; return; }
  esp_mqtt_client_register_event(client, MQTT_EVENT_ANY, onEvent, nullptr);
  esp_mqtt_client_start(client);
  st = 1;
  Serial.printf("MQTT connecting to %s:%u\n", host.c_str(), port);
}
}  // namespace

namespace Mqtt {

void begin() {
  uint8_t mac[6];
  WiFi.macAddress(mac);
  char id[20];
  snprintf(id, sizeof(id), "dmx_%02x%02x%02x", mac[3], mac[4], mac[5]);
  devId = id;
  start();
}

void reconfigure() { reconfig = true; }

void loop() {
  if (reconfig) { reconfig = false; start(); }
  if (st != 2) return;
  if (needDiscovery) { needDiscovery = false; publishDiscovery(); }
  uint32_t now = millis();
  uint32_t v = stateVersion;
  if ((needState || v != publishedVersion) && now - lastPub >= 300) {
    needState = false;
    publishedVersion = v;
    lastPub = now;
    String s = haStateJson();
    esp_mqtt_client_enqueue(client, TOPIC_BASE "/state", s.c_str(), s.length(), 0, 1, true);
  }
}

int status() { return st; }

}  // namespace Mqtt
#endif
