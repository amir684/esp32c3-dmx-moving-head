# ESP32-C3 DMX Moving Head Controller

Wireless control of up to four cheap 13-channel DMX moving heads ("Mini Moving Head Little Star Beam" and similar) from a phone. Each fixture gets an ESP32-C3 SuperMini and an RS485 module wired inside it. One board is the **master**: it serves the web app, runs the effects and listens to the music. The others are **nodes**. They get their DMX values from the master over ESP-NOW, so there are no DMX cables between the fixtures.

```
             phone / Home Assistant
                     │  WiFi (web app, WebSocket, MQTT)
          ┌──────────▼──────────┐
          │  MASTER (fixture 1) │── RS485 ──► fixture 1
          │  web app · effects  │
          │  INMP441 microphone │
          └──────────┬──────────┘
                     │  ESP-NOW broadcast, 50 frames/s
       ┌─────────────┼─────────────┐
       ▼             ▼             ▼
    NODE 2        NODE 3        NODE 4
  RS485 → fx 2  RS485 → fx 3  RS485 → fx 4
```

## Features

- **Full fixture control:** pan/tilt on an XY pad, move speed, dimmer, R/G/B/W, beam strobe, yellow strobe, red and green lasers, and the built-in auto/sound programs.
- **Multi-fixture control:** select All or any combination of fixtures 1–4. The XY pad shows the live position of every head.
- **Effects for all fixtures:** Circle, Figure 8, Pan sweep, Color fade, Party and Color chase. A **Wave** setting offsets the fixtures so the effect travels around the room.
- **Pure colours only:** the R/G/B/W emitters are separate LEDs that don't blend into a convincing mixed colour, so the colour buttons and effects only ever light one pure colour at a time.
- **Music reactive:** an INMP441 I2S microphone on the master detects beats and tempo.
  - ♪ effects: Beat color, Beat flash, Beat jump and Music level (a VU meter across 4 fixtures).
  - **Music sync** locks the regular effects to the song's BPM.
  - Background noise (a fan, an AC) is learned automatically and filtered out.
- **ESP-NOW without fixing the router channel:** nodes find the master's channel by themselves and follow it when the router changes channel.
- **Fail-safe nodes:** if the master goes silent for 1 s, a node turns off its lasers, strobes and programs. After 5 s it goes dark.
- **Last state restored after a power cut:** the look is saved to flash 3 s after the last change.
- **OTA updates:** for the master from PlatformIO or the web app, and for the nodes through the master.
- **Home Assistant:** MQTT auto-discovery creates lights, selects, numbers and switches for every fixture and for the effects.

## Hardware

Per fixture:

| Part | Notes |
|---|---|
| ESP32-C3 SuperMini | Cheap clones are fine; see the antenna note below |
| TTL→RS485 module with automatic flow control | The kind with only TXD/RXD and no DE/RE pin |
| 5 V supply for the ESP | From the fixture's internal supply if it has 5 V, or a small buck converter |

Master only:

| Part | Notes |
|---|---|
| INMP441 I2S microphone | Optional; without it the sound features stay idle |

### Wiring

**ESP32-C3 → RS485 module**

| ESP32-C3 | RS485 module |
|---|---|
| 3.3V | VCC |
| GND | GND |
| GPIO7 | TXD |
| — | RXD (not connected) |

**RS485 module → fixture DMX connector** (solder to the back of DMX IN or DMX OUT; they are in parallel inside the fixture)

| RS485 module | XLR pin | Signal |
|---|---|---|
| GND | 1 | Ground / shield |
| B− | 2 | Data− |
| A+ | 3 | Data+ |

On a 5-pin XLR, pins 1–3 are the same and pins 4–5 are unused. **The ESP, the module and the fixture must share GND.**

**INMP441 → master ESP32-C3**

| INMP441 | ESP32-C3 |
|---|---|
| VDD | 3.3V |
| GND | GND |
| L/R | GND (left channel) |
| SCK | GPIO4 |
| WS | GPIO5 |
| SD | GPIO6 |

Keep the microphone wires short, and keep the microphone out of a fan's airflow: wind on the capsule reads as bass.

**Pin notes**

- **GPIO21 is not used for DMX on purpose.** The ROM bootloader prints its boot log there, which would reach the DMX line on every reset.
- **GPIO8** is the onboard LED (active LOW):
  - short blink once a second: connected to home WiFi
  - fast blink: fallback AP mode
  - on a node, it shows the link status

### Fixture settings

Set every fixture to its **13-channel mode** and **DMX address 1**. Each fixture has its own wire from its own ESP, so they can all use the same address. You can change the start address for all of them in the web app.

## DMX channel map (13-channel mode)

| Ch | Function | Values |
|---|---|---|
| 1 | Pan | 0–255 → 0–360° |
| 2 | Tilt | 0–255 → 0–180° |
| 3 | Pan/tilt speed | 0 fastest … 255 slowest |
| 4 | Dimmer | 0–255 |
| 5 | Strobe | 0–9 off, 10–255 slow → fast |
| 6 | Red | 0–255 |
| 7 | Green | 0–255 |
| 8 | Blue | 0–255 |
| 9 | White | 0–255 |
| 10 | Red laser | 0–255 |
| 11 | Green laser | 0–255 |
| 12 | Yellow strobe | 0–9 off, 10–255 → 1–20 Hz |
| 13 | Programs | 0–49 DMX, 50 Auto 1, 100 Auto 2, 150 Sound 1, 200 Sound 2, 251+ reset |

If your fixture uses a different layout, edit [`src/fixture.h`](src/fixture.h).

## Building and flashing

The project uses [PlatformIO](https://platformio.org/) with the [pioarduino](https://github.com/pioarduino/platform-espressif32) platform (Arduino core 3.x / ESP-IDF 5.x).

### 1. Secrets

Passwords and the encryption key are kept out of the repository. Create your own copies:

```bash
cp include/secrets.example.h include/secrets.h
cp secrets.example.ini secrets.ini
```

Edit both files:

| Setting | File | Purpose |
|---|---|---|
| `AP_PASS` | `secrets.h` | Password of the master's fallback WiFi `DMX-Master` (min 8 characters) |
| `OTA_PASS` | `secrets.h` | Password for network firmware uploads |
| `LINK_KEY` | `secrets.h` | 16 random bytes. Encrypts the WiFi credentials the master sends to a node for an update. All boards must use the same key |
| `ota_auth` | `secrets.ini` | Same value as `OTA_PASS` |
| `master_host` | `secrets.ini` | `dmx.local`, or the master's IP if mDNS doesn't resolve on your PC (common on Windows) |

Both files are in `.gitignore`. Without them the project still builds, with placeholder values and a compiler warning.

### 2. Environments

| Environment | Use |
|---|---|
| `master` | Master firmware over USB |
| `node` | Node firmware over USB |
| `master_ota` | Master firmware over WiFi |
| `node_ota` | Node firmware over WiFi (see [Updating nodes](#updating-nodes)) |

The first flash of every board must be over USB:

```bash
pio run -e master -t upload     # the board in fixture 1
pio run -e node   -t upload     # each of the other boards
```

After that, the master can be updated over WiFi:

```bash
pio run -e master_ota -t upload
```

The master and the nodes must run the same link protocol version (`LINK_VERSION` in [`src/link.h`](src/link.h)). When it changes, update all boards.

## First-time setup

1. Power the master. It can't find a saved network, so it starts the access point **`DMX-Master`** (password = your `AP_PASS`).
2. Join it and open **http://192.168.4.1**.
3. In the **Network** card enter your home WiFi name and password, then tap **Save & reboot**.
4. The master joins your WiFi. Open **http://dmx.local** or its IP. The IP is printed in the serial monitor (`pio device monitor -e master`) and listed in your router as `dmx-master`.
   - Reserve that IP in your router (DHCP reservation) so it never changes.
   - If the master can't join the WiFi within 15 s, it falls back to the `DMX-Master` AP.
5. Power the nodes. Each one scans the WiFi channels until it hears the master and then appears in the **Fixtures** card.
6. In the Fixtures card give each node its fixture number (2, 3 or 4). Use **Identify** to see which is which: it flashes that fixture white for 3 s. Each node remembers its number.

## Using the web app

| Card | What it does |
|---|---|
| Header | Connection dot, **BLACKOUT**, and fixture selector (All / 1–4; green dot = online) |
| Position | XY pad for pan/tilt; the white knob is the set point and the coloured rings are each fixture's live position. Nudge buttons, center, move speed |
| Color | R/G/B/W toggles, All off, dimmer and per-colour sliders |
| Effects | Effect buttons; FX speed, FX size (movement amplitude) and Wave (offset between fixtures) |
| Sound | Level meter, beat indicator, BPM, Music sync and Sensitivity |
| Strobe / Lasers | Beam strobe, yellow strobe, red and green lasers |
| Built-in programs | The fixture's own auto and sound programs |
| Fixtures | Nodes with signal, frame rate and firmware version; slot assignment, Identify and Update |
| DMX out | Raw output values of the selected fixture and the DMX start address |
| Network | WiFi, MQTT broker settings and master firmware update |

Effects act on all fixtures. They are drawn around each fixture's own set position, colour and dimmer.

### Music

The master listens to the bass (below ~150 Hz) and counts a beat when the bass energy jumps clearly above both its recent average and the learned background noise.

| Effect | On every beat | With Wave > 0 |
|---|---|---|
| ♪ Beat color | Next pure colour | Fixtures take turns |
| ♪ Beat flash | Flash of the selected colour | A different fixture flashes each beat |
| ♪ Beat jump | Head jumps to the next corner around the set position, with a new colour | Fixtures move out of step |
| ♪ Music level | Brightness follows the loudness | The four fixtures form a VU meter |

- **Music sync** makes the regular effects follow the song: one movement cycle every 8, 4 or 2 beats (low, middle or high FX speed), and colour steps on the beat.
- **Sensitivity** (default 50) sets how far above the background noise a beat must be: 20 dB at 1, 13 dB at 50, 6 dB at 100.
  - It misses beats: raise it.
  - It flashes in silence: lower it.

The lasers are not part of the music effects.

## Updating nodes

Nodes have no WiFi connection in normal operation; they only listen to ESP-NOW. To update one:

1. In the **Fixtures** card tap **Update** on the node.
2. The master sends the node your WiFi credentials, encrypted with AES-128-GCM using `LINK_KEY`. When the master runs in AP mode, it sends its own AP credentials instead.
3. The node joins the network and shows **update ready · <IP>**.
4. Do one of the following:
   - tap **Flash…** and choose `.pio/build/node/firmware.bin`, or
   - set `upload_port` of `node_ota` to that IP (or `dmx-node-N.local`) and run `pio run -e node_ota -t upload`.
5. The node reboots into normal operation. If nothing is uploaded, it gives up after 10 minutes.

Each firmware image carries a role tag. The master rejects a node image and a node rejects a master image, so you can't flash the wrong one by mistake.

## Home Assistant (MQTT)

1. You need an MQTT broker, for example the Mosquitto add-on.
2. In the **Network** card enter the broker IP, port (1883), user and password, then **Save MQTT**.
3. The status shows **connected ✓** and a **DMX Lights** device appears in Home Assistant automatically.

MQTT works only when the master is on your home WiFi, not in AP mode.

**Entities**

| Entity | For All and Fixture 1–4 |
|---|---|
| `light` | On/off and brightness (dimmer). Turning on with no colour selected lights white; turning off sets the dimmer to 0 and keeps the colour; turning on clears blackout |
| `select` color | Off / Red / Green / Blue / White |
| `select` lasers | Off / Red / Green / Both |
| `select` program | DMX control / Auto 1 / Auto 2 / Sound 1 / Sound 2 / Reset |
| `number` pan, tilt | Fixtures 1–4 only |

Global entities: **Effect** (select), **Effect speed / size / wave** (numbers), **Music sync** (switch), **Mic sensitivity** (number), **Blackout** (switch).

**Topics**

| Topic | Content |
|---|---|
| `dmx/status` | `online` / `offline` (last will), retained |
| `dmx/state` | JSON state of all entities, retained |
| `dmx/<all\|f1..f4>/<light\|color\|lasers\|program\|pan\|tilt\|blackout>/set` | Fixture commands |
| `dmx/fx/<effect\|speed\|size\|wave\|music\|sensitivity>/set` | Effect commands |

Discovery is re-sent when Home Assistant restarts (`homeassistant/status` = `online`).

A smart plug or relay controlled by Home Assistant can power all four fixtures together. Because the master restores its last state, they come back exactly as they were.

## How it works

**DMX output** ([`src/dmx_out.cpp`](src/dmx_out.cpp))
- A FreeRTOS task sends a full 512-slot universe at about 40 frames/s on UART1, 250 kbaud 8N2.
- To make the break and mark-after-break, it briefly switches the UART to 83 333 baud and sends `0x00`. That gives a 108 µs break and a 24 µs MAB, with no bit-banging.

**Effects** ([`src/master.cpp`](src/master.cpp))
- `base` holds what the user set for each fixture.
- Every 20 ms the effect engine computes `out` = base + effect + blackout.
- The master writes `out[0]` to its own DMX and broadcasts all four rows over ESP-NOW.

**ESP-NOW link** ([`src/link.h`](src/link.h))
- **Master:** broadcasts on whatever channel its WiFi connection uses, and carries that channel in every frame.
- **Node, finding the master:** when a node hears nothing for 1 s, it hops through channels 1–13 every 120 ms until it hears a frame. It remembers the channel in NVS for the next boot.
- **Node, reporting back:** once a second it sends a unicast beacon to the master with its fixture number, RSSI, frame rate and firmware version.

**Audio** ([`src/audio.cpp`](src/audio.cpp))
- **Input:** 16 kHz I2S in a separate task.
- **Loudness:** RMS of each 16 ms block.
- **Bass:** decimated 4× and run through a 150 Hz biquad low-pass.
- **Beats:** an onset detector on the bass energy, with an adaptive noise floor.
- **BPM:** the median of recent beat intervals.

**Persistence**
- The look is saved to NVS 3 s after the last change.
- WiFi and MQTT settings are kept in NVS on the master only. They are never compiled into the firmware.

**MQTT** ([`src/mqtt_ha.cpp`](src/mqtt_ha.cpp)) uses ESP-IDF's `esp-mqtt` client in its own task, so a slow broker never stalls the 50 Hz frame loop.

## Troubleshooting

| Symptom | Try |
|---|---|
| Fixture doesn't react | Swap A and B. Then swap TXD/RXD on the module (labels vary). The module's TX LED should flicker constantly. Check the common GND and that the fixture is in 13-channel mode at the right address |
| Clone C3 won't join WiFi | The firmware already lowers TX power to 8.5 dBm (`WIFI_TX_POWER` in `config.h`), which fixes most clones. If it connects but the signal is weak, try `WIFI_POWER_11dBm` |
| `dmx.local` doesn't open | mDNS is unreliable on Windows. Use the IP and set it as `master_host` in `secrets.ini` |
| Node shows offline | Check that it runs the same `LINK_VERSION` as the master. A node needs a few seconds to scan the channels after the router changes channel |
| OTA upload ends with "connection forcibly closed" at 100 % | The board usually rebooted before replying. Check the version in the web app |
| Beats in silence | Move the mic away from fans and lower Sensitivity |
| Node update: "WiFi join failed" | The node couldn't join with the credentials the master holds. Check the WiFi signal at that fixture |

## Project layout

```
include/
  config.h              pins, timings, firmware version
  secrets.example.h     template for include/secrets.h (git-ignored)
src/
  master.cpp / .h       master: web server, effects, ESP-NOW sender, state
  node.cpp              node: ESP-NOW receiver, fail-safe, node OTA
  dmx_out.cpp / .h      DMX512 output task
  audio.cpp / .h        INMP441 level, beat and BPM detection
  mqtt_ha.cpp           MQTT and Home Assistant discovery
  link.h                ESP-NOW packet formats
  ota_util.h            AES-GCM helper and firmware role tag
  fixture.h             DMX channel map
  web_ui.h              the web app (HTML/CSS/JS in one string)
platformio.ini          environments
secrets.example.ini     template for secrets.ini (git-ignored)
```

## Safety

These fixtures contain lasers. Never aim them at eyes, keep them away from people's faces, and follow your local laws on laser use. The firmware turns the lasers off when a node loses the master, but that is not a substitute for careful aiming.
