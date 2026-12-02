// OTA firmware update over HTTPS, triggered via MQTT (d/<id>/ota).
#include "OpenIoT.h"
#include "OpenIoTOTACA.h"

#if defined(ESP8266)
#include <Updater.h>
#include <bearssl/bearssl_hash.h>
#else
#include <Update.h>
#include <mbedtls/sha256.h>
#endif

namespace {
struct Sha256 {
#if defined(ESP8266)
  br_sha256_context c;
  void begin() { br_sha256_init(&c); }
  void add(const uint8_t* d, size_t n) { br_sha256_update(&c, d, n); }
  void hex(char* out) {
    uint8_t h[32];
    br_sha256_out(&c, h);
    for (int i = 0; i < 32; i++) sprintf(out + i * 2, "%02x", h[i]);
  }
#else
  mbedtls_sha256_context c;
  void begin() {
    mbedtls_sha256_init(&c);
    mbedtls_sha256_starts(&c, 0);
  }
  void add(const uint8_t* d, size_t n) { mbedtls_sha256_update(&c, d, n); }
  void hex(char* out) {
    uint8_t h[32];
    mbedtls_sha256_finish(&c, h);
    mbedtls_sha256_free(&c);
    for (int i = 0; i < 32; i++) sprintf(out + i * 2, "%02x", h[i]);
  }
#endif
};
}  // namespace

void OpenIoT::_otaStatus(const char* state, const char* msg) {
  char t[64], p[160];
  snprintf(t, sizeof(t), "d/%s/ota/status", _id);
  snprintf(p, sizeof(p), "%s|%s|%s", state, _fwVersion, msg ? msg : "");
  _mqtt.publish(t, p);
  _mqtt.loop();
  Serial.printf("[OpenIoT] OTA %s %s\n", state, msg ? msg : "");
}

// Performs the update. Returns only on failure (success reboots).
void OpenIoT::_doOTA(const OpenIoTOTACmd& cmd) {
  if (!_otaEnabled) {
    _otaStatus("error", "OTA disabled in firmware");
    return;
  }
  char host[64];
  uint16_t port;
  const char* path;
  if (!openiot_split_url(cmd.url, host, sizeof(host), port, path)) {
    _otaStatus("error", "bad url");
    return;
  }
  _otaStatus("downloading", cmd.version);

  WiFiClientSecure tls;
#if defined(ESP8266)
  BearSSL::X509List cas(_otaCA ? _otaCA : OPENIOT_OTA_CA);
  tls.setTrustAnchors(&cas);
  tls.setX509Time(time(nullptr));
  tls.setBufferSizes(16384, 512);  // full TLS records from the CDN
#else
  tls.setCACert(_otaCA ? _otaCA : OPENIOT_OTA_CA);
#endif
  tls.setTimeout(15000);
  if (!tls.connect(host, port)) {
    _otaStatus("error", "TLS connect failed");
    return;
  }
  tls.printf("GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: OpenIoT-OTA\r\nConnection: close\r\n\r\n", path, host);

  // Status line + headers
  String line = tls.readStringUntil('\n');
  if (line.indexOf(" 200") < 0) {
    _otaStatus("error", "HTTP error");
    return;
  }
  long contentLen = -1;
  while (tls.connected() || tls.available()) {
    line = tls.readStringUntil('\n');
    line.trim();
    if (line.length() == 0) break;
    line.toLowerCase();
    if (line.startsWith("content-length:")) contentLen = line.substring(15).toInt();
  }
  if (contentLen != (long)cmd.size) {
    _otaStatus("error", "size mismatch");
    return;
  }
  if (!Update.begin(cmd.size)) {
    _otaStatus("error", "not enough space");
    return;
  }
  Sha256 sha;
  sha.begin();
  uint8_t buf[1024];
  uint32_t got = 0, lastReport = 0, lastData = millis();
  while (got < cmd.size) {
    int avail = tls.available();
    if (avail <= 0) {
      if (!tls.connected() || millis() - lastData > 20000) break;
      delay(2);
      continue;
    }
    int n = tls.read(buf, min((uint32_t)sizeof(buf), cmd.size - got));
    if (n <= 0) continue;
    lastData = millis();
    if (got == 0 && buf[0] != 0xE9) {
      Update.end(false);
      _otaStatus("error", "not an app image");
      return;
    }
    sha.add(buf, n);
    if (Update.write(buf, n) != (size_t)n) {
      Update.end(false);
      _otaStatus("error", "flash write failed");
      return;
    }
    got += n;
    if (got - lastReport > cmd.size / 10) {
      lastReport = got;
      char pct[24];
      snprintf(pct, sizeof(pct), "%u%%", (unsigned)(got * 100ULL / cmd.size));
      _otaStatus("downloading", pct);
    }
    _mqtt.loop();
    yield();
  }
  if (got != cmd.size) {
    Update.end(false);
    _otaStatus("error", "download incomplete");
    return;
  }
  char hex[65];
  sha.hex(hex);
  if (strcmp(hex, cmd.sha256) != 0) {
    Update.end(false);
    _otaStatus("error", "sha256 mismatch");
    return;
  }
  if (!Update.end(true)) {
    _otaStatus("error", "verify failed");
    return;
  }
  _otaStatus("ok", "rebooting");
  delay(500);
  _mqtt.disconnect();
  delay(100);
  ESP.restart();
}
