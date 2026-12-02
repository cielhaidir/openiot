// OpenIoT basic example: send a sensor value on V1, control the LED from V2.
#include <OpenIoT.h>

#define TOKEN "YOUR_DEVICE_TOKEN"   // from the dashboard
#define WIFI_SSID "your-ssid"
#define WIFI_PASS "your-pass"

#ifndef LED_BUILTIN
#define LED_BUILTIN 2
#endif

OpenIoT iot;

ON_WRITE(V2) {
  digitalWrite(LED_BUILTIN, param.asInt() ? HIGH : LOW);
  Serial.printf("V2 = %s\n", param.asStr());
}

ON_WRITE(V3) {  // slider
  Serial.printf("V3 = %d\n", param.asInt());
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  iot.setFirmwareVersion("1.0.0");  // shown on the dashboard; bump per OTA build
  iot.begin(TOKEN, WIFI_SSID, WIFI_PASS);  // TLS to mqtt.saidhr.my.id:8883
}

void loop() {
  iot.run();
  static uint32_t last = 0;
  if (millis() - last > 5000) {
    last = millis();
    iot.write(V1, analogRead(A0));
    iot.write(V0, (unsigned long)(millis() / 1000));  // uptime
  }
}
