// No WiFi or token in the code. On first boot the board opens a WiFi network
// "OpenIoT-XXXXXX": join it with your phone, the setup page opens
// automatically, enter your WiFi + device token, save. Settings are kept in
// flash. Hold the BOOT/FLASH button (GPIO0) during reset ~3 s to start over.
#include <OpenIoT.h>

#ifndef LED_BUILTIN
#define LED_BUILTIN 2
#endif

OpenIoT iot;

ON_WRITE(V2) { digitalWrite(LED_BUILTIN, param.asInt() ? HIGH : LOW); }

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  OpenIoTProvisionOptions opt;
  opt.resetPin = 0;  // BOOT button on most ESP32 / ESP8266 boards
  iot.setFirmwareVersion("1.0.0");
  iot.begin(opt);
}

void loop() {
  iot.run();
  static uint32_t last = 0;
  if (millis() - last > 5000) {
    last = millis();
    iot.write(V1, (unsigned long)(millis() / 1000));
  }
}
