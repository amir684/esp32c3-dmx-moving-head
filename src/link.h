#pragma once
// ESP-NOW protocol between the master and the fixture nodes.
//
// Channel handling (no fixed channel in the router):
//  - The master sits on whatever channel its WiFi uses (router channel in STA
//    mode, AP channel otherwise) and broadcasts a FramePkt every 20 ms.
//  - A node that hears nothing for LINK_LOST_MS starts hopping channels 1..13
//    until frames arrive again, then stays there. So when the router moves to
//    another channel, the master follows it on reconnect and the nodes follow
//    the master within a few seconds.
#include <stdint.h>
#include "fixture.h"

#define LINK_MAGIC      0xD7
#define LINK_VERSION    2      // bump on any packet layout change
#define MAX_FIXTURES    4      // slot 0 = the master's own fixture
#define MAX_NODES       8      // nodes the master keeps track of

#define LINK_FRAME_MS   20     // master broadcast period (50 Hz)
#define LINK_LOST_MS    1000   // node: no frame for this long -> lasers off + start scanning
#define LINK_DARK_MS    5000   // node: no frame for this long -> fixture fully dark
#define LINK_HOP_MS     120    // node: dwell time per channel while scanning
#define LINK_BEACON_MS  1000   // node -> master status period

enum LinkType : uint8_t { PKT_FRAME = 1, PKT_BEACON = 2, PKT_CMD = 3, PKT_OTA = 4 };
// (prefixed: plain OTA_* names clash with ESP-IDF's ota_state_t)
enum NodeOtaState : uint8_t { NODE_OTA_IDLE = 0, NODE_OTA_CONNECTING, NODE_OTA_READY, NODE_OTA_FAILED };
enum LinkCmd  : uint8_t { CMD_ASSIGN = 1, CMD_IDENTIFY = 2 };

struct __attribute__((packed)) FramePkt {
  uint8_t  magic, version, type;   // PKT_FRAME
  uint8_t  wifiChannel;            // informational
  uint16_t seq;
  uint16_t dmxAddr;                // start address every fixture uses
  uint8_t  ch[MAX_FIXTURES][FIXTURE_CHANNELS];  // final output values per slot
};

struct __attribute__((packed)) BeaconPkt {
  uint8_t  magic, version, type;   // PKT_BEACON
  uint8_t  slot;                   // 1..MAX_FIXTURES-1
  int8_t   rssi;                   // of the master's frames
  uint8_t  rxPerSec;               // frames received in the last second
  uint32_t uptimeS;
  uint8_t  ota;                    // NodeOtaState
  uint32_t ip;                     // node's IP while in OTA mode, else 0
  char     fw[12];                 // FW_VERSION
};

// Broadcast (no peer management); the node with the matching MAC acts on it.
struct __attribute__((packed)) CmdPkt {
  uint8_t  magic, version, type;   // PKT_CMD
  uint8_t  cmd;
  uint8_t  target[6];
  uint8_t  arg;
};

// Tells one node to join a WiFi network for a firmware update. The credentials
// are AES-128-GCM encrypted with LINK_KEY (config.h), never sent in clear.
struct __attribute__((packed)) OtaCreds {
  char ssid[33];
  char pass[65];
};
struct __attribute__((packed)) OtaPkt {
  uint8_t  magic, version, type;   // PKT_OTA
  uint8_t  target[6];
  uint8_t  iv[12];
  uint8_t  ct[sizeof(OtaCreds)];
  uint8_t  tag[16];
};

static const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
