// ESP32: send temperature to V1 and control a relay from V2 (switch widget).
// Uses the on-chip temperature sensor so no extra library is needed; replace
// readTemp() with your DHT/DS18B20 code.
//
// Dashboard: Datastream V1 "Temperature" (C), widgets: gauge/chart on V1, switch on V2.
// Automation idea: "when V1 > 30 then set V2 = 1".
#if !defined(ESP32)
#error "This example is for ESP32 boards"
#endif
#include <OpenIoT.h>

#define TOKEN "YOUR_DEVICE_TOKEN"
#define WIFI_SSID "your-ssid"
#define WIFI_PASS "your-pass"
#define RELAY_PIN 26

OpenIoT iot;

ON_WRITE(V2) {
  digitalWrite(RELAY_PIN, param.asBool() ? HIGH : LOW);
  Serial.printf("relay %s\n", param.asBool() ? "ON" : "OFF");
}

float readTemp() {
#if SOC_TEMP_SENSOR_SUPPORTED
  return temperatureRead();  // chip temperature (C)
#else
  return 25.0 + (esp_random() % 100) / 20.0;  // demo value on chips without a sensor
#endif
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  iot.setFirmwareVersion("1.0.0");
  iot.begin(TOKEN, WIFI_SSID, WIFI_PASS);
}

void loop() {
  iot.run();
  static uint32_t last = 0;
  if (millis() - last > 10000) {
    last = millis();
    iot.write(V1, readTemp(), 1);
  }
}
