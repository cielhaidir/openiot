// Online serial monitor: everything printed with iot.log appears in the
// dashboard (device → Serial tab) live, from any phone or tablet, and is
// still printed to the USB Serial as usual.
#include <OpenIoT.h>

OpenIoT iot;

ON_WRITE(V2) {
  iot.log.printf("V2 from dashboard: %s\n", param.asStr());
}

void setup() {
  Serial.begin(115200);
  OpenIoTProvisionOptions opt;
  opt.resetPin = 0;
  iot.begin(opt);
  iot.log.println("setup done");
}

void loop() {
  iot.run();
  static uint32_t last = 0;
  if (millis() - last > 5000) {
    last = millis();
    unsigned long up = millis() / 1000;
    iot.write(V1, up);
    iot.log.printf("uptime %lus, heap %u, RSSI %d dBm\n", up, (unsigned)ESP.getFreeHeap(), (int)WiFi.RSSI());
  }
}
