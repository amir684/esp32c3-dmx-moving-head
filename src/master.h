#pragma once
// Interface between master.cpp (state, web app) and mqtt_ha.cpp (Home Assistant).
#include <Arduino.h>

// Names shown in the web app and in Home Assistant. Order = id used in commands.
static const char* const FX_NAMES[]     = {"Off", "Circle", "Figure 8", "Pan sweep", "Color fade", "Party", "Color chase",
                                           "Beat color", "Beat flash", "Beat jump", "Music level"};
static const char* const COLOR_NAMES[]  = {"Off", "Red", "Green", "Blue", "White"};
static const char* const LASER_NAMES[]  = {"Off", "Red", "Green", "Both"};
static const char* const PROG_NAMES[]   = {"DMX control", "Auto 1", "Auto 2", "Sound 1", "Sound 2", "Reset"};
static const uint8_t     PROG_VALUES[]  = {0, 75, 125, 175, 225, 255};
#define FX_NAME_COUNT    (sizeof(FX_NAMES) / sizeof(FX_NAMES[0]))
#define PROG_NAME_COUNT  (sizeof(PROG_NAMES) / sizeof(PROG_NAMES[0]))

// Text command, same syntax as the web app's WebSocket (see master.cpp).
// Thread-safe enough to call from the MQTT task.
void handleCommand(char* msg);

// Compact state for Home Assistant (names instead of raw DMX values).
String haStateJson();

// Increments on every user-visible state change.
extern volatile uint32_t stateVersion;

namespace Mqtt {
  void begin();             // reads settings from NVS and connects if a host is set
  void loop();              // publishes state changes (call from loop())
  void reconfigure();       // settings changed: reconnect
  int  status();            // 0 = not configured, 1 = connecting, 2 = connected
}
