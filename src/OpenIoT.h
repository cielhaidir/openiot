// OpenIoT Arduino library — ESP32 / ESP8266
// Topic scheme:
//   d/<id>/up/<Vn>    device -> cloud
//   d/<id>/down/<Vn>  cloud  -> device (retained)
//   d/<id>/status     "1"/"0" retained, LWT
#pragma once

#include <Arduino.h>
#if defined(ESP8266)
#include <ESP8266WiFi.h>
#elif defined(ESP32)
#include <WiFi.h>
#else
#error "OpenIoT supports ESP32 and ESP8266 only"
#endif
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <time.h>

#include "OpenIoTUtil.h"

#ifndef OPENIOT_DEFAULT_HOST
#define OPENIOT_DEFAULT_HOST "mqtt.saidhr.my.id"
#endif
#ifndef OPENIOT_DEFAULT_PORT
#define OPENIOT_DEFAULT_PORT 8883
#endif

#ifndef OPENIOT_MAX_HANDLERS
#define OPENIOT_MAX_HANDLERS 32
#endif

// Virtual pins V0..V255
enum : uint8_t {
  V0, V1, V2, V3, V4, V5, V6, V7, V8, V9, V10, V11, V12, V13, V14, V15,
  V16, V17, V18, V19, V20, V21, V22, V23, V24, V25, V26, V27, V28, V29, V30, V31
};

class OpenIoTParam {
 public:
  explicit OpenIoTParam(const char* s) : _s(s) {}
  const char* asStr() const { return _s; }
  String asString() const { return String(_s); }
  int asInt() const { return atoi(_s); }
  long asLong() const { return atol(_s); }
  float asFloat() const { return atof(_s); }
  double asDouble() const { return atof(_s); }
  bool asBool() const { return atoi(_s) != 0 || strcmp(_s, "true") == 0; }
 private:
  const char* _s;
};

typedef void (*OpenIoTHandler)(const OpenIoTParam& param);

class OpenIoT;

// Online serial monitor: prints to Serial AND to the dashboard (Serial tab).
//   iot.log.println("hello");  iot.log.printf("t=%.1f\n", t);
// Lines are sent when the newline arrives (max 200 chars), rate-limited
// (20 lines/s, burst 40) and buffered (8 lines) while offline.
class OpenIoTLog : public Print {
 public:
  explicit OpenIoTLog(OpenIoT* o) : _o(o) {}
  size_t write(uint8_t c) override;
  size_t write(const uint8_t* b, size_t n) override;
  using Print::write;
  void _flushQueue();
 private:
  OpenIoT* _o;
  OpenIoTLineBuf _line;
  OpenIoTRate _rate;
  static const int QN = 8;
  char _q[QN][201];
  int _qh = 0, _qn = 0;
  uint32_t _dropped = 0;
  void _emit(const char* line);
};

// Options for credential-less begin(): WiFi + token come from the setup portal.
struct OpenIoTProvisionOptions {
  const char* token = nullptr;        // device token in code (optional); a token typed in the setup page wins
  const char* apName = nullptr;       // default "OpenIoT-XXXXXX" (MAC suffix)
  const char* apPass = nullptr;       // >= 8 chars for WPA2, nullptr = open AP
  int resetPin = -1;                  // hold LOW at boot ~3 s to erase settings
  uint32_t wifiTimeoutMs = 20000;     // saved WiFi connect timeout before portal
  uint32_t portalTimeoutMs = 180000;  // portal timeout when saved WiFi fails, then reboot
};

class OpenIoT {
 public:
  OpenIoT();

  // token = "<deviceId>.<secret>" from the dashboard.
  void begin(const char* token, const char* ssid, const char* pass,
             const char* host = OPENIOT_DEFAULT_HOST, uint16_t port = OPENIOT_DEFAULT_PORT);
  // No hardcoded credentials: load WiFi + token from flash, or open a setup
  // portal (SoftAP + captive page) when nothing is saved / WiFi fails.
  void begin(const OpenIoTProvisionOptions& opt = OpenIoTProvisionOptions());
  // Open the setup portal now (e.g. from a button). Restarts after saving.
  bool startPortal(const char* apName = nullptr, const char* apPass = nullptr, uint32_t timeoutMs = 0);
  // Manual WiFi re-configuration (e.g. long-press a button): disconnects
  // cleanly, opens the hotspot "OpenIoT-XXXXXX" with a WiFi-only page
  // (scanned networks sorted by signal + rescan, password). Token/server stay. After Save the board restarts
  // with the new WiFi. If nobody saves within timeoutMs (default 5 min) the
  // board returns to the old WiFi and keeps running; returns false.
  // Blocks while the portal is open; use onPortalLoop() to blink a LED.
  bool startConfigPortal(uint32_t timeoutMs = 300000, const char* apName = nullptr, const char* apPass = nullptr);
  void onPortalLoop(void (*cb)()) { _portalLoop = cb; }
  void resetConfig();
  static bool loadConfig(OpenIoTConfig& c);
  static bool saveConfig(OpenIoTConfig& c);
  // Use when WiFi is managed by your own code.
  void config(const char* token, const char* host = OPENIOT_DEFAULT_HOST, uint16_t port = OPENIOT_DEFAULT_PORT);
  // TLS is automatic on port 8883 using the built-in Let's Encrypt root.
  // useTLS(myCA) to pin another CA; useInsecureTLS() skips verification (testing only).
  void useTLS(const char* caCert);
  void useInsecureTLS();

  void run();
  bool connected();

  void write(uint8_t pin, const char* v);
  void write(uint8_t pin, const String& v) { write(pin, v.c_str()); }
  void write(uint8_t pin, int v);
  void write(uint8_t pin, long v);
  void write(uint8_t pin, unsigned long v);
  void write(uint8_t pin, float v, uint8_t decimals = 2);
  void write(uint8_t pin, double v, uint8_t decimals = 2) { write(pin, (float)v, decimals); }
  void write(uint8_t pin, bool v) { write(pin, v ? 1 : 0); }

  void onWrite(uint8_t pin, OpenIoTHandler h);
  void onConnected(void (*cb)()) { _onConnected = cb; }

  const char* deviceId() const { return _id; }

  // Online serial monitor (dashboard → device → Serial tab).
  OpenIoTLog log;
  // Also copy the library's own messages ([OpenIoT] …) to the dashboard.
  // Your own Serial.print() calls are not captured: use iot.log instead.
  void mirrorSerial(bool on = true) { _mirror = on; }
  bool _publishLog(const char* line);

  // OTA: firmware version reported to the dashboard (e.g. "1.0.3").
  // Optional: shown on the dashboard. Without it the build is identified as
  // "auto-<first 8 chars of the sketch MD5>" (changes on every new build).
  void setFirmwareVersion(const char* v) { openiot_copy(_fwVersion, sizeof(_fwVersion), v); }
  // Allow/deny remote updates (default allowed). Custom CA bundle for the download host.
  void enableOTA(bool on) { _otaEnabled = on; }
  void setOTACA(const char* pem) { _otaCA = pem; }

  // internal
  void _dispatch(char* topic, byte* payload, unsigned int len);
  static OpenIoT* _instance;

 private:
  bool _connect();
  char _id[40];
  char _secret[64];
  char _host[64];
  uint16_t _port;
  const char* _ssid = nullptr;
  const char* _pass = nullptr;
  OpenIoTConfig _cfg;
  char _fwVersion[33] = "";
  bool _otaEnabled = true;
  const char* _otaCA = nullptr;
  OpenIoTOTACmd* _otaPending = nullptr;
  void _otaStatus(const char* state, const char* msg);
  void _doOTA(const OpenIoTOTACmd& cmd);
  bool _mirror = true;
  bool _provisioned = false;
  bool _tls = false;
  bool _tlsConfigured = false;
  bool _timeSynced = false;
  void _syncTime();
  WiFiClient _plain;
  WiFiClientSecure _secure;
  PubSubClient _mqtt;
  uint32_t _lastTry = 0;
  uint32_t _backoff = 1000;
  OpenIoTHandler _handlers[OPENIOT_MAX_HANDLERS];
  void (*_onConnected)() = nullptr;
  void (*_portalLoop)() = nullptr;
  const char* _codeToken = nullptr;
  bool _portal(const char* apName, const char* apPass, uint32_t timeoutMs, bool wifiOnly);
};

// Auto-registration of ON_WRITE handlers before setup()
struct OpenIoTRegistrar {
  OpenIoTRegistrar(uint8_t pin, OpenIoTHandler h);
};
void openiot_register(uint8_t pin, OpenIoTHandler h);

#define ON_WRITE(pin)                                                     \
  static void _openiot_h_##pin(const OpenIoTParam& param);                \
  static OpenIoTRegistrar _openiot_r_##pin(pin, _openiot_h_##pin);        \
  static void _openiot_h_##pin(const OpenIoTParam& param)
