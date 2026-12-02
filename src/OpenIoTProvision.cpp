// WiFi provisioning: config storage in flash + SoftAP captive portal.
#include "OpenIoT.h"

#include <DNSServer.h>
#include <EEPROM.h>
#if defined(ESP8266)
#include <ESP8266WebServer.h>
typedef ESP8266WebServer OpenIoTWebServer;
#else
#include <WebServer.h>
typedef WebServer OpenIoTWebServer;
#endif

#define CFG_EEPROM_SIZE 512

// ---------- storage ----------

bool OpenIoT::loadConfig(OpenIoTConfig& c) {
  EEPROM.begin(CFG_EEPROM_SIZE);
  EEPROM.get(0, c);
  EEPROM.end();
  return openiot_cfg_valid(c);
}

bool OpenIoT::saveConfig(OpenIoTConfig& c) {
  openiot_cfg_seal(c);
  EEPROM.begin(CFG_EEPROM_SIZE);
  EEPROM.put(0, c);
  bool ok = EEPROM.commit();
  EEPROM.end();
  return ok;
}

void OpenIoT::resetConfig() {
  EEPROM.begin(CFG_EEPROM_SIZE);
  for (int i = 0; i < (int)sizeof(OpenIoTConfig); i++) EEPROM.write(i, 0);
  EEPROM.commit();
  EEPROM.end();
  Serial.println(F("[OpenIoT] config erased"));
}

// ---------- portal ----------

static const char PAGE_HEAD[] PROGMEM =
    "<!doctype html><html><head><meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Device setup</title><style>body{font-family:sans-serif;background:#0b1020;color:#e6e9f2;max-width:420px;margin:auto;padding:16px}"
    "input,select,button{width:100%;padding:10px;margin:6px 0 12px;border-radius:8px;border:1px solid #26304f;background:#141a2e;color:#e6e9f2;box-sizing:border-box}"
    "button{background:#22c55e;color:#04120a;font-weight:700;border:0}label{font-size:13px;color:#8a93ad}.e{color:#ef4444}.m{color:#8a93ad;font-size:13px}a{color:#60a5fa}"
    ".n{display:flex;align-items:center;gap:8px;padding:10px;margin:4px 0;border:1px solid #26304f;border-radius:8px;background:#141a2e;color:#e6e9f2;font-size:15px}"
    ".n input{width:auto;margin:0}.n span{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.n i{font-style:normal;font-size:11px;color:#22c55e}</style></head><body>";

static void appendNetworks(String& h, const char* current) {
  char esc[200];
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    h += F("<p class=m>Scanning WiFi&hellip; <a href=/>refresh</a></p>");
    return;
  }
  // Sort by signal (strongest first), skip duplicates/hidden.
  int idx[30];
  int m = 0;
  for (int i = 0; i < n && m < 30; i++) {
    String ss = WiFi.SSID(i);
    if (!ss.length()) continue;
    bool dup = false;
    for (int j = 0; j < m; j++)
      if (WiFi.SSID(idx[j]) == ss) { dup = true; break; }
    if (!dup) idx[m++] = i;
  }
  for (int a = 0; a < m; a++)
    for (int b = a + 1; b < m; b++)
      if (WiFi.RSSI(idx[b]) > WiFi.RSSI(idx[a])) { int t = idx[a]; idx[a] = idx[b]; idx[b] = t; }
  if (m == 0) {
    h += F("<p class=m>No WiFi found. <a href=/rescan>Scan again</a></p>");
  }
  for (int k = 0; k < m; k++) {
    int i = idx[k];
    int rssi = WiFi.RSSI(i);
    const char* bars = rssi > -55 ? "&#9679;&#9679;&#9679;&#9679;" : rssi > -67 ? "&#9679;&#9679;&#9679;&#9675;" : rssi > -78 ? "&#9679;&#9679;&#9675;&#9675;" : "&#9679;&#9675;&#9675;&#9675;";
#if defined(ESP8266)
    bool open = WiFi.encryptionType(i) == ENC_TYPE_NONE;
#else
    bool open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
#endif
    openiot_html_escape(esc, sizeof(esc), WiFi.SSID(i).c_str());
    h += F("<label class=n><input type=radio name=pick value=\"");
    h += esc;
    h += F("\" onclick=\"document.getElementById('s').value=this.value\"");
    if (current && WiFi.SSID(i) == current) h += F(" checked");
    h += F("><span>");
    h += esc;
    h += F("</span><i>");
    if (!open) h += F("&#128274; ");
    h += bars;
    h += F("</i></label>");
  }
  h += F("<p><a href=/rescan>&#8635; Scan again</a></p>");
}

static void sendForm(OpenIoTWebServer& srv, const OpenIoTConfig& cur, const char* err, const char* apName, bool wifiOnly) {
  String h;
  h.reserve(4096);
  h += FPSTR(PAGE_HEAD);
  char esc[200];
  h += F("<h2>");
  h += wifiOnly ? F("Change WiFi") : F("Device setup");
  h += F("</h2><p class=m>");
  openiot_html_escape(esc, sizeof(esc), apName);
  h += esc;
  h += F("</p>");
  if (err && *err) {
    h += F("<p class=e>");
    openiot_html_escape(esc, sizeof(esc), err);
    h += esc;
    h += F("</p>");
  }
  h += F("<form method=post action=/save><label>Choose WiFi</label>");
  appendNetworks(h, cur.ssid);
  h += F("<label>WiFi name</label><input id=s name=ssid required maxlength=32 value=\"");
  openiot_html_escape(esc, sizeof(esc), cur.ssid);
  h += esc;
  h += F("\"><label>WiFi password</label><input name=pass type=password maxlength=64 placeholder='leave empty for open WiFi'>");
  if (!wifiOnly) {
    h += F("<label>Device token</label><input name=token required maxlength=111 placeholder='xxxx.yyyy' value=\"");
    openiot_html_escape(esc, sizeof(esc), cur.token);
    h += esc;
    h += F("\"><label>Server</label><input name=host maxlength=63 value=\"");
    openiot_html_escape(esc, sizeof(esc), cur.host);
    h += esc;
    h += F("\"><label>Port</label><input name=port type=number min=1 max=65535 value=\"");
    h += String(cur.port);
    h += F("\">");
  }
  h += F("<button>Save &amp; connect</button></form></body></html>");
  srv.send(200, "text/html", h);
}

bool OpenIoT::startPortal(const char* apName, const char* apPass, uint32_t timeoutMs) {
  return _portal(apName, apPass, timeoutMs, false);
}

bool OpenIoT::_portal(const char* apName, const char* apPass, uint32_t timeoutMs, bool wifiOnly) {
  char autoName[32];
  if (!apName || !*apName) {
    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(autoName, sizeof(autoName), "OpenIoT-%02X%02X%02X", mac[3], mac[4], mac[5]);
    apName = autoName;
  }
  OpenIoTConfig cur;
  if (!loadConfig(cur)) {
    memset(&cur, 0, sizeof(cur));
    openiot_copy(cur.host, sizeof(cur.host), OPENIOT_DEFAULT_HOST);
    cur.port = OPENIOT_DEFAULT_PORT;
  }
  cur.pass[0] = 0;  // never echo the saved password

  WiFi.disconnect();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(apName, (apPass && strlen(apPass) >= 8) ? apPass : nullptr);
  delay(200);
  IPAddress ip = WiFi.softAPIP();
  WiFi.scanNetworks(true);  // async; page shows "Scanning…" until done
  Serial.printf("[OpenIoT] setup portal: join WiFi \"%s\" then open http://%s\n", apName, ip.toString().c_str());

  DNSServer dns;
  dns.start(53, "*", ip);
  OpenIoTWebServer srv(80);
  bool saved = false;
  String err;

  bool keepCreds = wifiOnly && openiot_token_valid(cur.token);
  srv.on("/", HTTP_GET, [&]() { sendForm(srv, cur, err.c_str(), apName, keepCreds); });
  srv.on("/rescan", HTTP_GET, [&]() {
    WiFi.scanDelete();
    WiFi.scanNetworks(true);
    srv.sendHeader("Location", "/", true);
    srv.send(302, "text/plain", "");
  });
  srv.on("/save", HTTP_POST, [&]() {
    OpenIoTConfig c;
    memset(&c, 0, sizeof(c));
    bool fit = openiot_copy(c.ssid, sizeof(c.ssid), srv.arg("ssid").c_str()) &
               openiot_copy(c.pass, sizeof(c.pass), srv.arg("pass").c_str());
    if (keepCreds) {
      memcpy(c.token, cur.token, sizeof(c.token));
      memcpy(c.host, cur.host, sizeof(c.host));
      c.port = cur.port;
    } else {
      fit = fit & openiot_copy(c.token, sizeof(c.token), srv.arg("token").c_str());
      String host = srv.arg("host");
      host.trim();
      openiot_copy(c.host, sizeof(c.host), host.length() ? host.c_str() : OPENIOT_DEFAULT_HOST);
      long port = srv.arg("port").toInt();
      c.port = (port > 0 && port < 65536) ? (uint16_t)port : OPENIOT_DEFAULT_PORT;
    }
    if (!fit || !c.ssid[0] || !openiot_token_valid(c.token)) {
      err = F("Invalid input: check WiFi name and token (format id.secret).");
      if (!keepCreds) memcpy(&cur, &c, sizeof(c));
      cur.pass[0] = 0;
      sendForm(srv, cur, err.c_str(), apName, keepCreds);
      return;
    }
    if (!saveConfig(c)) {
      err = F("Could not save to flash.");
      sendForm(srv, cur, err.c_str(), apName, keepCreds);
      return;
    }
    String h = FPSTR(PAGE_HEAD);
    h += F("<h2>Saved</h2><p>The device restarts and connects to your WiFi. You can close this page.</p></body></html>");
    srv.send(200, "text/html", h);
    saved = true;
  });
  // Captive-portal probes (Android/iOS/Windows) -> redirect to the form.
  srv.onNotFound([&]() {
    srv.sendHeader("Location", String("http://") + ip.toString() + "/", true);
    srv.send(302, "text/plain", "");
  });
  srv.begin();

  uint32_t t0 = millis();
  while (!saved && (timeoutMs == 0 || millis() - t0 < timeoutMs)) {
    dns.processNextRequest();
    srv.handleClient();
    if (_portalLoop) _portalLoop();
    delay(5);
    yield();
  }
  delay(800);  // let the response flush
  srv.stop();
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  if (saved) {
    Serial.println(F("[OpenIoT] config saved, restarting"));
    delay(200);
    ESP.restart();
  }
  return saved;
}

bool OpenIoT::startConfigPortal(uint32_t timeoutMs, const char* apName, const char* apPass) {
  Serial.println(F("[OpenIoT] manual WiFi setup requested"));
  if (_mqtt.connected()) {
    _mqtt.disconnect();  // broker publishes "offline" (LWT not needed)
  }
  bool saved = _portal(apName, apPass, timeoutMs, true);  // WiFi only; restarts on save
  // Timed out: go back to the saved WiFi; run() reconnects MQTT.
  Serial.println(F("[OpenIoT] setup portal closed without changes, reconnecting"));
  OpenIoTConfig c;
  if (loadConfig(c) && c.ssid[0]) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(c.ssid, c.pass);
  } else if (_ssid && _ssid[0]) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(_ssid, _pass);
  }
  return saved;
}

// ---------- begin() without credentials ----------

void OpenIoT::begin(const OpenIoTProvisionOptions& opt) {
  _provisioned = true;
  if (opt.resetPin >= 0) {
    pinMode(opt.resetPin, INPUT_PULLUP);
    delay(50);
    // Hold the button LOW for ~3 s at boot to erase settings.
    uint32_t t0 = millis();
    while (digitalRead(opt.resetPin) == LOW && millis() - t0 < 3000) delay(20);
    if (millis() - t0 >= 3000) resetConfig();
  }
  if (!loadConfig(_cfg)) {
    Serial.println(F("[OpenIoT] not configured"));
    startPortal(opt.apName, opt.apPass, 0);  // restarts on success
    return;
  }
  _ssid = _cfg.ssid;
  _pass = _cfg.pass;
  WiFi.mode(WIFI_STA);
  WiFi.begin(_cfg.ssid, _cfg.pass);
  Serial.printf("[OpenIoT] WiFi \"%s\"", _cfg.ssid);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < opt.wifiTimeoutMs) {
    delay(300);
    Serial.print('.');
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println(F(" failed -> setup portal"));
    // Portal times out so a temporary router outage doesn't strand the device.
    if (!startPortal(opt.apName, opt.apPass, opt.portalTimeoutMs)) ESP.restart();
    return;
  }
  Serial.println(F(" ok"));
  config(_cfg.token, _cfg.host, _cfg.port);
  _connect();
}
