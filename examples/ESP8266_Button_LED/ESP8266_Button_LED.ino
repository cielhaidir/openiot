// ESP8266 (NodeMCU / Wemos D1 mini): the FLASH button sends 1/0 to V3 and
// the on-board LED follows V2 from the dashboard. WiFi + token come from the
// setup portal (no credentials in code).
//
// Dashboard: widgets "led" on V3, "switch" on V2.
#if !defined(ESP8266)
#error "This example is for ESP8266 boards"
#endif
#include <OpenIoT.h>

#define BUTTON_PIN 0  // FLASH button, active LOW (also erases settings if held at boot)

OpenIoT iot;

ON_WRITE(V2) {
  digitalWrite(LED_BUILTIN, param.asBool() ? LOW : HIGH);  // on-board LED is active LOW
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, HIGH);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  OpenIoTProvisionOptions opt;
  opt.resetPin = BUTTON_PIN;
  iot.setFirmwareVersion("1.0.0");
  iot.begin(opt);
}

void loop() {
  iot.run();
  static int last = -1;
  int pressed = digitalRead(BUTTON_PIN) == LOW;
  if (pressed != last) {  // send only on change
    last = pressed;
    iot.write(V3, pressed);
    delay(30);  // debounce
  }
}
