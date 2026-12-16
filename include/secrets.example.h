#pragma once
// Template. Copy this file to include/secrets.h and change every value.
// secrets.h is git-ignored, so your values never end up in the repository.

#define AP_PASS   "change-me-please"   // master's fallback WiFi AP "DMX-Master", min 8 chars
#define OTA_PASS  "change-me-please"   // network firmware upload; must match ota_auth in secrets.ini

// 16 random bytes. Encrypts the WiFi credentials the master sends to a node
// when it asks the node to join WiFi for a firmware update.
// Master and all nodes must be built with the same key.
#define LINK_KEY { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, \
                   0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F }
