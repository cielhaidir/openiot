// OTA firmware update over HTTPS, triggered via MQTT (d/<id>/ota).
#include "OpenIoT.h"
#include "OpenIoTOTACA.h"

#if defined(ESP8266)
#include <Updater.h>
#else
#include <Update.h>
#endif

namespace {
// Small portable SHA-256 (FIPS 180-4). Independent of the core's crypto
// headers, which differ between ESP8266 / ESP32 core 2.x / 3.x / 4.x.
struct Sha256 {
  uint32_t h[8];
  uint8_t buf[64];
  uint64_t len;
  size_t n;
  static uint32_t ror(uint32_t x, int r) { return (x >> r) | (x << (32 - r)); }
  void block(const uint8_t* p) {
    static const uint32_t K[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
      uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (int i = 0; i < 64; i++) {
      uint32_t t1 = k + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
  }
  void begin() {
    static const uint32_t H0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h, H0, sizeof(h));
    len = 0;
    n = 0;
  }
  void add(const uint8_t* d, size_t sz) {
    len += sz;
    while (sz) {
      size_t c = 64 - n < sz ? 64 - n : sz;
      memcpy(buf + n, d, c);
      n += c; d += c; sz -= c;
      if (n == 64) { block(buf); n = 0; }
    }
  }
  void hex(char* out) {
    uint64_t bits = len * 8;
    uint8_t pad = 0x80;
    add(&pad, 1);
    pad = 0;
    while (n != 56) add(&pad, 1);
    uint8_t L[8];
    for (int i = 0; i < 8; i++) L[i] = bits >> (56 - 8 * i);
    add(L, 8);
    for (int i = 0; i < 32; i++) sprintf(out + i * 2, "%02x", (unsigned)((h[i / 4] >> (24 - 8 * (i % 4))) & 0xff));
  }
};
}  // namespace

void OpenIoT::_otaStatus(const char* state, const char* msg) {
  char t[64], p[160];
  snprintf(t, sizeof(t), "d/%s/ota/status", _id);
  snprintf(p, sizeof(p), "%s|%s|%s", state, _fwVersion, msg ? msg : "");
  _mqtt.publish(t, p);
  _mqtt.loop();
  Serial.printf("[OpenIoT] OTA %s %s\n", state, msg ? msg : "");
  if (_mirror && strcmp(state, "online") != 0) {
    char m[160];
    snprintf(m, sizeof(m), "[OpenIoT] OTA %s %s", state, msg ? msg : "");
    _publishLog(m);
    _mqtt.loop();
  }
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
