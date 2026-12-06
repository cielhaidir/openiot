# OpenIoT Arduino library

Connect **ESP32** and **ESP8266** boards to an OpenIoT dashboard with Blynk-style
virtual pins. Send sensor values, react to switches/sliders, and update firmware
over the air, all over MQTT with TLS.

```cpp
#include <OpenIoT.h>
OpenIoT iot;

ON_WRITE(V2) { digitalWrite(LED_BUILTIN, param.asInt()); }   // dashboard -> board

void setup() {
  iot.begin("DEVICE_TOKEN", "wifi-ssid", "wifi-pass");
}

void loop() {
  iot.run();
  iot.write(V1, analogRead(A0));                              // board -> dashboard
  delay(5000);
}
```

## Features
- **Virtual pins** `V0`…`V31`: `write(Vn, value)` for int/long/float/bool/string, and `ON_WRITE(Vn)` handlers with `param.asInt() / asFloat() / asStr() / asBool()`.
- **TLS by default** (port 8883) with a bundled Let's Encrypt root. NTP is synced before the handshake so the certificate can be checked.
- **Reliable**: reconnects with backoff, reports online/offline (MQTT last will), and replays the last dashboard value of each pin on reconnect.
- **WiFi setup portal**: `iot.begin()` with no arguments. On first boot the board opens a WiFi network `OpenIoT-XXXXXX` with a setup page (WiFi list, password; device token optional). After **Save** the board tests the WiFi first and shows *Connected* or the reason it failed (e.g. *WiFi not found* / *wrong password*) instead of restarting blindly. Settings are kept in flash and protected by a CRC.
- **OTA updates** from the dashboard: the image is downloaded over HTTPS and its size, SHA-256 and image header are checked before the board reboots.
- **Online serial monitor**: print with `iot.log` and the lines appear live in the dashboard (device → **Serial**) on any phone or tablet, while still going to the USB serial. Boot info and OTA progress are sent automatically.

## Installation
1. Arduino IDE → **Library Manager** → search **OpenIoT** → Install. This also installs **PubSubClient**.
   Updates appear in the Library Manager automatically.
   (Manual alternative: download the latest [release zip](https://github.com/cielhaidir/openiot/releases) → *Sketch → Include Library → Add .ZIP Library*.)
2. Install the board package: *esp32* by Espressif (2.x / 3.x) or *esp8266* by ESP8266 Community (3.x).

## Getting started
1. Create an account on your OpenIoT server and click **Add device**. Copy the **device token** (`<id>.<secret>`).
2. Open **File → Examples → OpenIoT**:
   - **Basic**: token and WiFi in the sketch.
   - **Provisioning**: nothing in the sketch. Join `OpenIoT-XXXXXX` from your phone and fill in the form. Hold the BOOT button (GPIO0) for 3 s during reset to start over.
3. Upload, then open the device in the dashboard. It turns **online** and values appear live.

## API
| Call | Description |
|---|---|
| `begin(token, ssid, pass[, host, port])` | Connect with credentials in code. Default server `mqtt.saidhr.my.id:8883`. |
| `begin()` / `begin(OpenIoTProvisionOptions)` | Load WiFi (+ token) from flash, or open the setup portal. Options: `token` (put the device token in code so the setup page only asks for WiFi), `apName`, `apPass`, `resetPin`, `wifiTimeoutMs`, `portalTimeoutMs`. |
| `config(token[, host, port])` | Use when your sketch manages WiFi itself. |
| `run()` | Call often from `loop()`. |
| `write(Vn, value)` | Send a value to the dashboard. |
| `ON_WRITE(Vn) { … }` / `onWrite(Vn, fn)` | Handle values from the dashboard. |
| `log.println(...)` / `log.printf(...)` | Print to USB Serial **and** the dashboard Serial tab (complete lines, max 200 chars, ~20 lines/s; the last 8 lines are kept while offline). |
| `mirrorSerial(false)` | Stop sending the library's own boot/OTA messages to the dashboard. |
| `connected()` | MQTT session is up. |
| `onConnected(fn)` | Callback after each (re)connect. |
| `setFirmwareVersion("1.0.1")` | Version shown in the dashboard; bump it for every OTA build. |
| `enableOTA(false)` | Refuse remote updates. |
| `startPortal()` / `resetConfig()` | Open the setup portal now / erase saved settings. |
| `startConfigPortal(timeoutMs = 300000)` | Manual WiFi change (e.g. long-press a button): opens hotspot `OpenIoT-XXXXXX` with a WiFi-only page: scanned networks sorted by signal (lock = password), *Scan again*, password. Token/server are kept. Save → restart on the new WiFi. No save within the timeout → back to the old WiFi (returns `false`). |
| `onPortalLoop(cb)` | Called repeatedly while the portal is open (blink a LED). |
| `useTLS(caPem)` / `useInsecureTLS()` | Pin your own CA / skip verification (testing only). |
| `setOTACA(pem)` | CA bundle for the OTA download host. |

Self-hosting a server? Pass your broker host to `begin()` or define `OPENIOT_DEFAULT_HOST` / `OPENIOT_DEFAULT_PORT` before including the header.

## Online serial monitor
```cpp
iot.log.println("pump on");
iot.log.printf("t=%.1f C, h=%d %%\n", t, h);
```
Open the device in the dashboard → **Serial**. Only text printed with `iot.log` is sent; plain `Serial.print` stays on the cable.

## OTA updates
Easiest: write the code in the dashboard (device → **Code**) and press **Build & Upload**; the server compiles it and updates the board.

From the Arduino IDE instead:
1. Use **Sketch → Export Compiled Binary**.
2. In the dashboard open the device → **Firmware** → upload the `.ino.bin` with a version → **Deploy**.
3. The board downloads the image over HTTPS, checks it, flashes it and reboots, and the dashboard shows the new version.

Use a partition scheme with OTA space. The ESP32 default works. On ESP8266 the sketch must be under half of the free flash.

## Resource use
Measured with the Basic example: **ESP8266** (NodeMCU) about 37% of flash; **ESP32** about 77% of the default 1.3 MB app partition, 14% RAM.

## License
MIT. See [LICENSE](LICENSE).

## Releasing (maintainers)
1. Bump `version=` in `library.properties` (e.g. `0.3.3`).
2. Commit, then tag with the same version and push: `git tag 0.3.3 && git push origin main 0.3.3`.
3. CI lints, compiles the examples for ESP32 + ESP8266 and creates the GitHub release.
   The Arduino Library Manager picks up the new tag within about an hour.
