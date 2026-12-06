#include "OpenIoT.h"
#include "OpenIoTCA.h"

OpenIoT* OpenIoT::_instance = nullptr;

// Handlers registered by ON_WRITE run before the OpenIoT object may exist.
static OpenIoTHandler g_pending[OPENIOT_MAX_HANDLERS];

void openiot_register(uint8_t pin, OpenIoTHandler h) {
  if (pin < OPENIOT_MAX_HANDLERS) g_pending[pin] = h;
}
OpenIoTRegistrar::OpenIoTRegistrar(uint8_t pin, OpenIoTHandler h) { openiot_register(pin, h); }

static void _cb(char* topic, byte* payload, unsigned int len) {
  if (OpenIoT::_instance) OpenIoT::_instance->_dispatch(topic, payload, len);
}

OpenIoT::OpenIoT() : log(this), _port(1883), _mqtt(_plain) {
  _id[0] = _secret[0] = _host[0] = 0;
  memset(_handlers, 0, sizeof(_handlers));
  _instance = this;
}

void OpenIoT::config(const char* token, const char* host, uint16_t port) {
  const char* dot = strchr(token, '.');
  size_t n = dot ? (size_t)(dot - token) : strlen(token);
  if (n >= sizeof(_id)) n = sizeof(_id) - 1;
  memcpy(_id, token, n);
  _id[n] = 0;
  strncpy(_secret, dot ? dot + 1 : "", sizeof(_secret) - 1);
  strncpy(_host, host, sizeof(_host) - 1);
  _port = port;
  if (_port == 8883 && !_tlsConfigured) useTLS(OPENIOT_DEFAULT_CA);
  _mqtt.setClient(_tls ? (Client&)_secure : (Client&)_plain);
  _mqtt.setServer(_host, _port);
  _mqtt.setCallback(_cb);
  _mqtt.setBufferSize(512);
  _mqtt.setKeepAlive(30);
}

void OpenIoT::useTLS(const char* caCert) {
  _tls = true;
  _tlsConfigured = true;
#if defined(ESP8266)
  static BearSSL::X509List* ca = nullptr;
  if (ca) delete ca;
  ca = new BearSSL::X509List(caCert);
  _secure.setTrustAnchors(ca);
  _secure.setBufferSizes(4096, 512);  // TLS records from EMQX fit in 4 KB
#else
  _secure.setCACert(caCert);
#endif
  _mqtt.setClient(_secure);
}

void OpenIoT::useInsecureTLS() {
  _tls = true;
  _tlsConfigured = true;
  _timeSynced = true;  // no cert validity check needed
  _secure.setInsecure();
#if defined(ESP8266)
  _secure.setBufferSizes(4096, 512);
#endif
  _mqtt.setClient(_secure);
}

// Certificate validation needs a correct clock.
void OpenIoT::_syncTime() {
  if (_timeSynced || !_tls) return;
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  Serial.print(F("[OpenIoT] NTP"));
  uint32_t t0 = millis();
  while (time(nullptr) < 1700000000 && millis() - t0 < 10000) {
    delay(250);
    Serial.print('.');
  }
  _timeSynced = time(nullptr) >= 1700000000;
  Serial.println(_timeSynced ? F(" ok") : F(" failed"));
}

void OpenIoT::begin(const char* token, const char* ssid, const char* pass, const char* host, uint16_t port) {
  _ssid = ssid;
  _pass = pass;
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, pass);
  Serial.print(F("[OpenIoT] WiFi"));
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(300);
    Serial.print('.');
  }
  Serial.println(WiFi.status() == WL_CONNECTED ? F(" ok") : F(" timeout (will retry)"));
  config(token, host, port);
  _connect();
}

bool OpenIoT::_connect() {
  if (WiFi.status() != WL_CONNECTED) return false;
  _syncTime();
  char willTopic[64];
  snprintf(willTopic, sizeof(willTopic), "d/%s/status", _id);
  Serial.printf("[OpenIoT] connecting %s:%u as %s\n", _host, _port, _id);
  if (!_mqtt.connect(_id, _id, _secret, willTopic, 1, true, "0")) {
    Serial.printf("[OpenIoT] failed, state=%d\n", _mqtt.state());
    return false;
  }
  _mqtt.publish(willTopic, "1", true);
  char sub[64];
  snprintf(sub, sizeof(sub), "d/%s/down/+", _id);
  _mqtt.subscribe(sub, 1);  // retained values sync state on reconnect
  snprintf(sub, sizeof(sub), "d/%s/ota", _id);
  _mqtt.subscribe(sub, 1);
  if (!_fwVersion[0]) {
    // No setFirmwareVersion(): identify the build by its sketch MD5, so the
    // dashboard still shows which firmware runs and whether an OTA changed it.
    String md5 = ESP.getSketchMD5();
    snprintf(_fwVersion, sizeof(_fwVersion), "auto-%.8s", md5.c_str());
  }
  _otaStatus("online", "");  // reports running firmware version
  Serial.println(F("[OpenIoT] connected"));
  log._flushQueue();
  if (_mirror) {
    static bool first = true;
    char m[120];
    if (first) {
#if defined(ESP32)
      snprintf(m, sizeof(m), "[OpenIoT] boot: fw %s, reset reason %d, heap %u", _fwVersion, (int)esp_reset_reason(), (unsigned)ESP.getFreeHeap());
#else
      snprintf(m, sizeof(m), "[OpenIoT] boot: fw %s, reset %s, heap %u", _fwVersion, ESP.getResetReason().c_str(), (unsigned)ESP.getFreeHeap());
#endif
      first = false;
    } else {
      snprintf(m, sizeof(m), "[OpenIoT] reconnected (fw %s, RSSI %d dBm)", _fwVersion, (int)WiFi.RSSI());
    }
    _publishLog(m);
  }
  _backoff = 1000;
  if (_onConnected) _onConnected();
  return true;
}

void OpenIoT::run() {
  if (WiFi.status() != WL_CONNECTED) {
    if (_ssid && millis() - _lastTry > 10000) {
      _lastTry = millis();
      WiFi.disconnect();
      WiFi.begin(_ssid, _pass);
    }
    return;
  }
  if (!_id[0]) {  // no device token yet (begin(opt) without token)
    static bool warned = false;
    if (!warned) Serial.println(F("[OpenIoT] no device token: set opt.token in code or in the setup page"));
    warned = true;
    return;
  }
  if (!_mqtt.connected()) {
    if (millis() - _lastTry > _backoff) {
      _lastTry = millis();
      if (!_connect()) _backoff = min<uint32_t>(_backoff * 2, 30000);
    }
    return;
  }
  _mqtt.loop();
  if (_otaPending) {
    OpenIoTOTACmd cmd = *_otaPending;
    delete _otaPending;
    _otaPending = nullptr;
    _doOTA(cmd);  // reboots on success
  }
}

bool OpenIoT::connected() { return _mqtt.connected(); }

void OpenIoT::onWrite(uint8_t pin, OpenIoTHandler h) {
  if (pin < OPENIOT_MAX_HANDLERS) _handlers[pin] = h;
}

void OpenIoT::_dispatch(char* topic, byte* payload, unsigned int len) {
  char* p = strrchr(topic, '/');
  if (p && strcmp(p, "/ota") == 0) {
    // Queue it; the update runs from run(), outside the MQTT callback.
    OpenIoTOTACmd cmd;
    if (!openiot_parse_ota((const char*)payload, len, cmd)) {
      _otaStatus("error", "bad OTA command");
      return;
    }
    if (!_otaPending) _otaPending = new OpenIoTOTACmd(cmd);
    return;
  }
  // topic: d/<id>/down/V<n>
  if (!p || p[1] != 'V') return;
  int pin = atoi(p + 2);
  if (pin < 0 || pin >= OPENIOT_MAX_HANDLERS) return;
  OpenIoTHandler h = _handlers[pin] ? _handlers[pin] : g_pending[pin];
  if (!h) return;
  char buf[257];
  unsigned int n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
  memcpy(buf, payload, n);
  buf[n] = 0;
  OpenIoTParam param(buf);
  h(param);
}

void OpenIoT::write(uint8_t pin, const char* v) {
  if (!_mqtt.connected()) return;
  char t[64];
  snprintf(t, sizeof(t), "d/%s/up/V%u", _id, pin);
  _mqtt.publish(t, v);
}
void OpenIoT::write(uint8_t pin, int v) { char b[16]; snprintf(b, sizeof(b), "%d", v); write(pin, b); }
void OpenIoT::write(uint8_t pin, long v) { char b[24]; snprintf(b, sizeof(b), "%ld", v); write(pin, b); }
void OpenIoT::write(uint8_t pin, unsigned long v) { char b[24]; snprintf(b, sizeof(b), "%lu", v); write(pin, b); }
void OpenIoT::write(uint8_t pin, float v, uint8_t d) { char b[32]; dtostrf(v, 0, d, b); write(pin, b); }

// ---- online serial monitor ----
bool OpenIoT::_publishLog(const char* line) {
  if (!_id[0] || !_mqtt.connected()) return false;
  char t[64];
  snprintf(t, sizeof(t), "d/%s/log", _id);
  return _mqtt.publish(t, line);
}

void OpenIoTLog::_emit(const char* line) {
  if (!_rate.allow(millis(), 20, 40)) {
    _dropped++;
    return;
  }
  _flushQueue();
  if (_qn == 0 && _o->_publishLog(line)) return;
  // offline (or publish failed): keep the newest QN lines
  int idx = (_qh + _qn) % QN;
  if (_qn == QN) {
    _qh = (_qh + 1) % QN;
    _dropped++;
  } else {
    _qn++;
  }
  openiot_copy(_q[idx], sizeof(_q[idx]), line);
}

void OpenIoTLog::_flushQueue() {
  if (_dropped && _qn == 0) {
    char m[48];
    snprintf(m, sizeof(m), "[OpenIoT] %lu log lines dropped", (unsigned long)_dropped);
    if (_o->_publishLog(m)) _dropped = 0;
  }
  while (_qn > 0 && _o->_publishLog(_q[_qh])) {
    _qh = (_qh + 1) % QN;
    _qn--;
  }
}

size_t OpenIoTLog::write(uint8_t c) {
  Serial.write(c);
  if (_line.put(c)) {
    _emit(_line.buf);
    _line.clear();
  }
  return 1;
}

size_t OpenIoTLog::write(const uint8_t* b, size_t n) {
  for (size_t i = 0; i < n; i++) write(b[i]);
  return n;
}
