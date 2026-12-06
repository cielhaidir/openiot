// Host unit test for OpenIoTUtil.h: g++ -std=c++17 -I../src util_test.cpp && ./a.out
#include <cassert>
#include <cstdio>
#include "OpenIoTUtil.h"

static int lines(OpenIoTLineBuf& b, const char* s, char out[][210]) {
  int k = 0;
  for (; *s; s++)
    if (b.put((uint8_t)*s)) {
      strcpy(out[k++], b.buf);
      b.clear();
    }
  return k;
}

int main() {
  {
    OpenIoTLineBuf b;
    char out[8][210];
    assert(lines(b, "abc\r\nde", out) == 1 && strcmp(out[0], "abc") == 0);
    assert(lines(b, "f\n", out) == 1 && strcmp(out[0], "def") == 0);
    char big[260];
    memset(big, 'x', 250);
    big[250] = 0;
    assert(lines(b, big, out) == 1 && strlen(out[0]) == 200);  // long line split
    assert(b.n == 50);  // remainder waits for the newline
    b.clear();
    OpenIoTRate r;
    int ok = 0;
    for (int i = 0; i < 100; i++) ok += r.allow(1000, 20, 40);  // same ms: burst only
    assert(ok == 40);
    assert(r.allow(1100, 20, 40) && r.allow(1100, 20, 40) && !r.allow(1100, 20, 40));  // 0.1 s * 20/s = 2
  }
  assert(openiot_token_valid("dabc123.SeCrEt9"));
  assert(!openiot_token_valid("nodot"));
  assert(!openiot_token_valid(".secret"));
  assert(!openiot_token_valid("id."));
  assert(!openiot_token_valid("a.b.c"));
  assert(!openiot_token_valid("id.se<cret"));

  char b[64];
  openiot_html_escape(b, sizeof(b), "<a href=\"x\">'&'</a>");
  assert(strcmp(b, "&lt;a href=&quot;x&quot;&gt;&#39;&amp;&#39;&lt;/a&gt;") == 0);
  char tiny[6];
  openiot_html_escape(tiny, sizeof(tiny), "<<<<");
  assert(strcmp(tiny, "&lt;") == 0);  // never splits an entity, always terminated

  char d[4];
  assert(!openiot_copy(d, sizeof(d), "abcdef") && strcmp(d, "abc") == 0);
  assert(openiot_copy(d, sizeof(d), "ab") && strcmp(d, "ab") == 0);

  OpenIoTConfig c;
  memset(&c, 0, sizeof(c));
  strcpy(c.ssid, "Home");
  strcpy(c.token, "dabc.secret");
  strcpy(c.host, "mqtt.example.com");
  c.port = 8883;
  assert(!openiot_cfg_valid(c));  // not sealed
  openiot_cfg_seal(c);
  assert(openiot_cfg_valid(c));
  c.port = 1;  // tamper
  assert(!openiot_cfg_valid(c));
  c.port = 8883;
  assert(openiot_cfg_valid(c));
  c.token[0] = 0;  // token optional (set in code)
  openiot_cfg_seal(c);
  assert(openiot_cfg_valid(c));
  strcpy(c.token, "bad token");
  openiot_cfg_seal(c);
  assert(!openiot_cfg_valid(c));
  memset(&c, 0xFF, sizeof(c));  // erased flash
  assert(!openiot_cfg_valid(c));
  // OTA command parsing
  OpenIoTOTACmd o;
  const char* sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  char good[400];
  snprintf(good, sizeof(good), "https://iot.example.com/api/fw/1.2.ab|123456|%s|1.0.1", sha);
  assert(openiot_parse_ota(good, strlen(good), o));
  assert(o.size == 123456 && strcmp(o.version, "1.0.1") == 0 && strcmp(o.sha256, sha) == 0);
  assert(strcmp(o.url, "https://iot.example.com/api/fw/1.2.ab") == 0);
  char nover[400];
  snprintf(nover, sizeof(nover), "https://h/x|9|%s", sha);
  assert(openiot_parse_ota(nover, strlen(nover), o) && o.version[0] == 0);
  char bad[400];
  snprintf(bad, sizeof(bad), "http://h/x|9|%s|v", sha);  // plain http refused
  assert(!openiot_parse_ota(bad, strlen(bad), o));
  snprintf(bad, sizeof(bad), "https://h/x|0|%s|v", sha);  // zero size
  assert(!openiot_parse_ota(bad, strlen(bad), o));
  snprintf(bad, sizeof(bad), "https://h/x|12a|%s|v", sha);  // non-digit size
  assert(!openiot_parse_ota(bad, strlen(bad), o));
  assert(!openiot_parse_ota("https://h/x|9|abc|v", 19, o));  // short hash
  snprintf(bad, sizeof(bad), "https://h/x|9|%.63sZ|v", sha);  // non-hex
  assert(!openiot_parse_ota(bad, strlen(bad), o));
  // payload is not NUL-terminated on the wire: parse only len bytes
  char wire[420];
  snprintf(wire, sizeof(wire), "%sGARBAGE", good);
  assert(openiot_parse_ota(wire, strlen(good), o) && strcmp(o.version, "1.0.1") == 0);

  char host[32];
  uint16_t port;
  const char* path;
  assert(openiot_split_url("https://iot.example.com/api/fw/x", host, sizeof(host), port, path));
  assert(strcmp(host, "iot.example.com") == 0 && port == 443 && strcmp(path, "/api/fw/x") == 0);
  assert(openiot_split_url("https://h:8443/p", host, sizeof(host), port, path) && port == 8443 && strcmp(path, "/p") == 0);
  assert(openiot_split_url("https://h", host, sizeof(host), port, path) && strcmp(path, "/") == 0);
  assert(!openiot_split_url("https://h:99999/p", host, sizeof(host), port, path));
  assert(!openiot_split_url("https://:443/p", host, sizeof(host), port, path));
  assert(!openiot_split_url("ftp://h/p", host, sizeof(host), port, path));

  puts("util_test: ALL PASS");
}
