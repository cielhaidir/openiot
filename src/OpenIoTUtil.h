// Pure helpers (no Arduino deps) so they can be unit-tested on the host.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define OPENIOT_CFG_MAGIC 0x4F494F31u  // "OIO1"

struct OpenIoTConfig {
  uint32_t magic;
  char ssid[33];
  char pass[65];
  char token[112];
  char host[64];
  uint16_t port;
  uint16_t crc;
};

static inline uint16_t openiot_crc16(const uint8_t* d, size_t n) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)d[i] << 8;
    for (int b = 0; b < 8; b++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
  }
  return c;
}

static inline uint16_t openiot_cfg_crc(const OpenIoTConfig& c) {
  return openiot_crc16((const uint8_t*)&c, offsetof(OpenIoTConfig, crc));
}

static inline void openiot_cfg_seal(OpenIoTConfig& c) {
  c.magic = OPENIOT_CFG_MAGIC;
  c.ssid[sizeof(c.ssid) - 1] = c.pass[sizeof(c.pass) - 1] = 0;
  c.token[sizeof(c.token) - 1] = c.host[sizeof(c.host) - 1] = 0;
  c.crc = openiot_cfg_crc(c);
}

// Token format "<deviceId>.<secret>", id/secret alphanumeric.
static inline bool openiot_token_valid(const char* t) {
  const char* dot = strchr(t, '.');
  if (!dot || dot == t || !dot[1]) return false;
  for (const char* p = t; *p; p++) {
    char ch = *p;
    bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.';
    if (!ok) return false;
  }
  return strchr(dot + 1, '.') == nullptr;
}

static inline bool openiot_cfg_valid(const OpenIoTConfig& c) {
  return c.magic == OPENIOT_CFG_MAGIC && c.crc == openiot_cfg_crc(c) && c.ssid[0] && memchr(c.ssid, 0, sizeof(c.ssid)) &&
         memchr(c.token, 0, sizeof(c.token)) && memchr(c.host, 0, sizeof(c.host)) && memchr(c.pass, 0, sizeof(c.pass)) &&
         (!c.token[0] || openiot_token_valid(c.token)) && c.host[0] && c.port;  // token optional (may be set in code)
}

// Copy with truncation; always NUL-terminates. Returns false if truncated.
static inline bool openiot_copy(char* dst, size_t cap, const char* src) {
  size_t n = strlen(src);
  bool fit = n < cap;
  if (!fit) n = cap - 1;
  memcpy(dst, src, n);
  dst[n] = 0;
  return fit;
}

// OTA command payload: "<url>|<size>|<sha256hex>|<version>"
struct OpenIoTOTACmd {
  char url[200];
  uint32_t size;
  char sha256[65];
  char version[33];
};

static inline bool openiot_parse_ota(const char* p, size_t len, OpenIoTOTACmd& o) {
  memset(&o, 0, sizeof(o));
  const char* end = p + len;
  const char* f[4];
  size_t fl[4];
  int n = 0;
  const char* s = p;
  for (const char* c = p; c <= end && n < 4; c++) {
    if (c == end || *c == '|') {
      f[n] = s;
      fl[n] = (size_t)(c - s);
      n++;
      s = c + 1;
    }
  }
  if (n < 3) return false;
  if (fl[0] == 0 || fl[0] >= sizeof(o.url) || strncmp(f[0], "https://", 8) != 0) return false;
  memcpy(o.url, f[0], fl[0]);
  uint32_t sz = 0;
  if (fl[1] == 0 || fl[1] > 8) return false;
  for (size_t i = 0; i < fl[1]; i++) {
    if (f[1][i] < '0' || f[1][i] > '9') return false;
    sz = sz * 10 + (uint32_t)(f[1][i] - '0');
  }
  if (sz == 0) return false;
  o.size = sz;
  if (fl[2] != 64) return false;
  for (size_t i = 0; i < 64; i++) {
    char ch = f[2][i];
    if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) return false;
    o.sha256[i] = ch;
  }
  if (n == 4) {
    size_t vl = fl[3] < sizeof(o.version) ? fl[3] : sizeof(o.version) - 1;
    memcpy(o.version, f[3], vl);
  }
  return true;
}

// Split "https://host[:port]/path" into parts. Returns false on bad input.
static inline bool openiot_split_url(const char* url, char* host, size_t hcap, uint16_t& port, const char*& path) {
  if (strncmp(url, "https://", 8) != 0) return false;
  const char* h = url + 8;
  const char* slash = strchr(h, '/');
  const char* hend = slash ? slash : h + strlen(h);
  const char* colon = (const char*)memchr(h, ':', (size_t)(hend - h));
  port = 443;
  const char* hostEnd = colon ? colon : hend;
  size_t hl = (size_t)(hostEnd - h);
  if (hl == 0 || hl >= hcap) return false;
  memcpy(host, h, hl);
  host[hl] = 0;
  if (colon) {
    uint32_t pv = 0;
    for (const char* c = colon + 1; c < hend; c++) {
      if (*c < '0' || *c > '9') return false;
      pv = pv * 10 + (uint32_t)(*c - '0');
      if (pv > 65535) return false;
    }
    if (pv == 0) return false;
    port = (uint16_t)pv;
  }
  path = slash ? slash : "/";
  return true;
}

// HTML-escape src into dst (cap bytes). Returns bytes written (excluding NUL).
static inline size_t openiot_html_escape(char* dst, size_t cap, const char* src) {
  size_t o = 0;
  for (; *src && o + 1 < cap; src++) {
    const char* rep = nullptr;
    switch (*src) {
      case '&': rep = "&amp;"; break;
      case '<': rep = "&lt;"; break;
      case '>': rep = "&gt;"; break;
      case '"': rep = "&quot;"; break;
      case '\'': rep = "&#39;"; break;
    }
    if (rep) {
      size_t l = strlen(rep);
      if (o + l + 1 > cap) break;
      memcpy(dst + o, rep, l);
      o += l;
    } else {
      dst[o++] = *src;
    }
  }
  dst[o] = 0;
  return o;
}

// Line buffer for the online serial monitor: collects printed bytes and
// returns complete lines (or a full buffer) for publishing.
struct OpenIoTLineBuf {
  char buf[201];
  size_t n = 0;
  // Feed one byte; returns true when buf holds a line ready to send
  // (NUL-terminated, without the newline). Call clear() after sending.
  bool put(uint8_t c) {
    if (c == '\r') return false;
    if (c == '\n') {
      buf[n] = 0;
      return true;
    }
    buf[n++] = (char)c;
    if (n >= sizeof(buf) - 1) {
      buf[n] = 0;
      return true;
    }
    return false;
  }
  void clear() { n = 0; }
};

// Simple token bucket: allow `rate` events per second with a burst of `burst`.
struct OpenIoTRate {
  uint32_t last = 0;
  float tokens = 0;
  bool allow(uint32_t nowMs, float rate, float burst) {
    if (last == 0) tokens = burst;
    else tokens += (float)(nowMs - last) * rate / 1000.0f;
    if (tokens > burst) tokens = burst;
    last = nowMs ? nowMs : 1;
    if (tokens < 1.0f) return false;
    tokens -= 1.0f;
    return true;
  }
};
