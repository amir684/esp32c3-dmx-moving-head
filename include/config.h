#pragma once

// Passwords and the link key live in include/secrets.h (git-ignored).
// Copy include/secrets.example.h to include/secrets.h and change the values.
#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "include/secrets.h missing: building with the placeholder values from secrets.example.h"
#include "secrets.example.h"
#endif

// ---------- Pins (ESP32-C3 Super Mini) ----------
// DMX goes out on UART1 TX. GPIO21 is avoided on purpose: the ROM bootloader
// prints its boot log on GPIO21 (UART0 TX), which would hit the DMX line.
#define PIN_DMX_TX      7     // -> RS485 module TXD
#define PIN_STATUS_LED  8     // onboard blue LED, active LOW
// INMP441 microphone (master only). L/R pin to GND = left channel.
#define PIN_MIC_SCK     4
#define PIN_MIC_WS      5
#define PIN_MIC_SD      6

// ---------- DMX ----------
#define DMX_UART        UART_NUM_1
#define DMX_SLOTS       512   // full universe; cheap fixtures are happiest with it

// ---------- WiFi ----------
#define AP_SSID         "DMX-Master"
#define MDNS_NAME       "dmx"        // http://dmx.local
#define STA_TIMEOUT_MS  15000
// Chinese C3 SuperMini clones have a badly matched antenna: at full power the
// RF stage distorts and WiFi often fails to connect. 8.5 dBm is the known fix.
// If the signal is weak and the board connects fine, try WIFI_POWER_11dBm.
#define WIFI_TX_POWER   WIFI_POWER_8_5dBm

// ---------- Firmware / OTA ----------
#define FW_VERSION      "1.5.2"
#define NODE_OTA_TIMEOUT_MS (10UL * 60 * 1000)  // node leaves update mode after 10 min
