// Gas + temperature alarm with OpenIoT.
//
// No WiFi/token in code: first boot opens hotspot "OpenIoT-XXXXXX".
// Hold the button >= 5 s at any time to change WiFi (hotspot again);
// if nobody saves within 5 minutes it goes back to the old WiFi.
//
// Datastreams
//   Send (ESP32 -> dashboard):
//     V1 = temperature (°C)       every 5 s
//     V2 = gas ADC (0-4095)       every 5 s
//     V3 = alarm code             on change: 0 ok, 1 hot, 2 cold, 4 gas (summed)
//     V6 = silence status         1 = buzzer silenced, 0 = normal
//     V7 = active gas threshold
//   Receive (dashboard -> ESP32):
//     V4 = silence button         1 = silence 10 min, 0 = cancel
//     V5 = gas threshold          100..4000
#include <OpenIoT.h>
#include <Preferences.h>

// ---- pins (adjust) ----
const int PIN_GAS = 34;      // MQ-x analog out
const int PIN_TEMP = 35;     // LM35 analog out (replace readTemp() for DS18B20/DHT)
const int PIN_BUZZER = 25;
const int PIN_BTN = 0;       // BOOT button (LOW when pressed)
const int PIN_LED = 2;
const int BUZZER_ON = HIGH, BUZZER_OFF = LOW;

const float TEMP_HOT = 45.0, TEMP_COLD = 5.0;
const uint32_t SILENCE_MS = 10UL * 60 * 1000;
const uint32_t LONG_PRESS_MS = 5000;

OpenIoT iot;
Preferences prefs;

int gasThreshold = 1500;
uint32_t silenceUntil = 0;
int lastAlarm = -1, lastSilence = -1;

bool silenced() { return silenceUntil && (int32_t)(silenceUntil - millis()) > 0; }

float readTemp() {
  return analogReadMilliVolts(PIN_TEMP) / 10.0;  // LM35: 10 mV/°C
}

ON_WRITE(V4) {  // silence button
  silenceUntil = param.asInt() ? (millis() + SILENCE_MS) | 1 : 0;
}

ON_WRITE(V5) {  // gas threshold
  int t = param.asInt();
  if (t < 100 || t > 4000) return;
  gasThreshold = t;
  prefs.putInt("gasTh", t);
  iot.write(V7, gasThreshold);
}

void onConnected() {  // push current state after (re)connect
  iot.write(V7, gasThreshold);
  iot.write(V6, silenced() ? 1 : 0);
  lastAlarm = -1;
}

// Blink fast while the WiFi setup hotspot is open.
void portalBlink() {
  static uint32_t t = 0;
  if (millis() - t > 150) {
    t = millis();
    digitalWrite(PIN_LED, !digitalRead(PIN_LED));
  }
}

void checkButton() {
  static uint32_t btnPressStart = 0;
  static bool longPressDone = false;
  int btnState = digitalRead(PIN_BTN);
  if (btnState == LOW && btnPressStart == 0) {
    btnPressStart = millis();
    longPressDone = false;
  }
  if (btnState == HIGH) {
    btnPressStart = 0;
    return;
  }
  // Held >= 5 s
  if (!longPressDone && millis() - btnPressStart >= LONG_PRESS_MS) {
    longPressDone = true;
    digitalWrite(PIN_BUZZER, BUZZER_ON);  // long beep = OK
    delay(800);
    digitalWrite(PIN_BUZZER, BUZZER_OFF);
    Serial.println(">> Reset WiFi -> hotspot mode");
    iot.startConfigPortal();  // returns only if nobody saved within 5 min
    digitalWrite(PIN_LED, LOW);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, BUZZER_OFF);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BTN, INPUT_PULLUP);
  analogReadResolution(12);

  prefs.begin("alarm", false);
  gasThreshold = prefs.getInt("gasTh", gasThreshold);

  iot.setFirmwareVersion("1.0.0");
  iot.onConnected(onConnected);
  iot.onPortalLoop(portalBlink);
  OpenIoTProvisionOptions opt;  // first boot / WiFi gone -> hotspot
  // opt.token = "xxxx.yyyy";    // optional: token in code -> setup page asks WiFi only
  iot.begin(opt);
}

void loop() {
  iot.run();
  checkButton();

  static uint32_t lastSend = 0;
  static float temp = 0;
  static int gas = 0;
  if (millis() - lastSend >= 5000) {
    lastSend = millis();
    temp = readTemp();
    gas = analogRead(PIN_GAS);
    iot.write(V1, temp, 1);
    iot.write(V2, gas);
  }

  int alarm = (temp >= TEMP_HOT ? 1 : 0) | (temp <= TEMP_COLD ? 2 : 0) | (gas >= gasThreshold ? 4 : 0);
  if (alarm != lastAlarm) {
    lastAlarm = alarm;
    iot.write(V3, alarm);
    if (alarm == 0) silenceUntil = 0;  // clear silence when safe again
  }
  if (silenceUntil && !silenced()) silenceUntil = 0;
  int s = silenced() ? 1 : 0;
  if (s != lastSilence) {
    lastSilence = s;
    iot.write(V6, s);
  }

  // Buzzer: beep pattern while alarm and not silenced.
  bool beep = alarm && !s && (millis() / 300) % 2;
  digitalWrite(PIN_BUZZER, beep ? BUZZER_ON : BUZZER_OFF);
  digitalWrite(PIN_LED, alarm ? HIGH : LOW);
}
