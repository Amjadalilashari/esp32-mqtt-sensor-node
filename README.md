# esp32-mqtt-sensor-node

[![CI](https://github.com/Amjadalilashari/esp32-mqtt-sensor-node/actions/workflows/ci.yml/badge.svg)](https://github.com/Amjadalilashari/esp32-mqtt-sensor-node/actions/workflows/ci.yml)

Firmware for a small ESP32 sensor node. It reads temperature and humidity from an SHT3x and one analog input, publishes them over MQTT, and serves its own status and setup page. It's written in C++ on the Arduino core for ESP32 (ESP-IDF and FreeRTOS underneath) and built with PlatformIO.

![Overview page](docs/overview-light.png)

*The screenshots come from `tools/preview_ui.py`, which serves the same page from the PC with sample data. On the device, the page is served from flash at the node's IP address.*

## What it does

- **Separate FreeRTOS tasks:**
  - sensing runs on core 1, on a fixed period that doesn't drift with sampling time;
  - Wi-Fi and MQTT run on core 0;
  - the web server runs in the Arduino loop.

  They share state through a mutex and pass readings through a queue.
- **Readings are kept when the broker is unreachable.** They wait in a 256-entry outbox and go out in order when the connection returns. If the outbox fills up, the oldest readings are dropped and counted.
- **Reconnects use exponential backoff with jitter,** for both Wi-Fi and MQTT. Many nodes that lost the broker together don't all reconnect in the same second.
- **The MQTT connection carries a status:** the last will (`offline`) and a retained `online`, plus a retained `info` message with firmware version, IP, MAC and reset reason.
- **Commands arrive over MQTT** on `<base>/<node>/cmd`, and each one is acknowledged on `cmd/ack`:
  - `{"cmd":"interval","seconds":60}`
  - `{"cmd":"publish"}`
  - `{"cmd":"identify"}` (blinks the LED)
  - `{"cmd":"reboot"}`
  - `{"cmd":"ota","url":"https://…"}`
- **Home Assistant MQTT discovery,** so the sensors appear in Home Assistant without any YAML. It can be switched off in the settings.
- **The SHT3x driver is written from the datasheet.** It uses single-shot measurements and checks the CRC-8 on every word. A missing sensor is reported as `null`, never as 0 °C.
- **OTA updates, two ways:**
  - upload a `.bin` on the web page;
  - send an `ota` command with an HTTPS URL. The node checks the server against a CA you provide and refuses plain HTTP.

  Two app partitions mean a failed update leaves the old firmware bootable.
- **Battery mode** (`sleep_s` > 0): the node wakes up, takes one reading, publishes and goes back to deep sleep. If the broker can't be reached, the reading waits in RTC memory and goes out with the next successful wake-up. Hold BOOT while resetting to stay awake for setup.
- **Setup mode on first boot:** with no Wi-Fi configured, the node opens its own access point. The password is derived from its MAC and printed on the serial console. You set it up at http://192.168.4.1.
- **A task watchdog** covers the sensor and network tasks.
- **Settings are stored in NVS** with a version byte. A firmware with a different settings layout starts from defaults instead of reading garbage. Passwords are never sent back to the browser.

| Settings | Dark theme |
|---|---|
| ![Settings page](docs/settings-light.png) | ![Overview, dark theme](docs/overview-dark.png) |

## Hardware

| ESP32 DevKit | Connect to |
|---|---|
| GPIO21 (SDA), GPIO22 (SCL) | SHT30/SHT31 breakout, address 0x44 |
| GPIO34 | analog input, 0 to ~3.1 V (11 dB attenuation, eFuse-calibrated) |
| GPIO2 | on-board LED: solid = MQTT connected, slow blink = not connected, fast blink = identify |
| GPIO0 | BOOT button: hold at reset to skip battery mode |

GPIO34 is on ADC1, which keeps working while Wi-Fi is on; ADC2 doesn't.

## Build and flash

```
pio run -t upload          # build and flash
pio device monitor         # serial log at 115200
```

The web page lives in `web/` as normal HTML, CSS and JS. Before each build, `tools/embed_web.py` gzips it into `include/web_assets.h`. The whole page is about 10 kB in flash, with no CDN and no internet needed. To work on the page without flashing, run `python tools/preview_ui.py` and open http://localhost:8095.

For `mqtts://` brokers and for OTA over MQTT, paste the CA certificate into `include/ca_cert.h`. With no CA there, the node refuses TLS connections rather than making unchecked ones.

## MQTT

With the default base topic `nodes`:

| Topic | Content |
|---|---|
| `nodes/node-3fa2c1/status` | `online` / `offline` (retained, last will) |
| `nodes/node-3fa2c1/info` | `{"fw":"1.0.0","ip":"…","mac":"…","reset":1}` (retained) |
| `nodes/node-3fa2c1/telemetry` | `{"ts":1765600000,"uptime":7200,"temp":22.51,"rh":45.6,"analog_mv":1637,"rssi":-58}` |
| `nodes/node-3fa2c1/cmd` | commands in, as above |
| `nodes/node-3fa2c1/cmd/ack` | `{"id":"…","ok":true,"detail":"interval saved"}` |

`ts` is `null` until SNTP has set the clock, so readings taken before that aren't stamped with 1970.

## Code layout

| Path | Content |
|---|---|
| `src/main.cpp` | Setup, sensor task, battery mode, LED |
| `src/net.cpp` | Wi-Fi and MQTT, outbox, commands, Home Assistant discovery, OTA |
| `src/web.cpp` | HTTP API and firmware upload |
| `src/sensors.cpp` | SHT3x driver and ADC |
| `lib/core/` | Portable C++: config validation, command parsing, telemetry format, ring buffer, backoff, SHT3x CRC |
| `web/` | The page served by the node |

Anything that can be tested away from the chip lives in `lib/core` and is unit-tested on the PC.

## Tests

```
pio test -e native
```

The tests cover:
- the SHT3x CRC against the datasheet example;
- the ring buffer dropping the oldest entry;
- backoff doubling, capping and jitter bounds;
- `null` (not 0) for a missing sensor;
- MQTT URI parsing;
- settings validation, which is all-or-nothing and keeps a stored password when the form leaves it empty;
- passwords never appearing in the settings JSON;
- command parsing, including refusing OTA over plain HTTP.

CI runs these tests and builds the ESP32 firmware on every push. The `firmware.bin` is kept as a download.

## Status and limits

The firmware builds cleanly for the ESP32 and the core logic is unit-tested. I haven't run this exact build on a board with an SHT3x yet; I'll add photos and a capture of a real MQTT session when I have. The web page has no login, so keep the node on a network you trust.

## License

MIT
