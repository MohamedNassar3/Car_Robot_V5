// Hardware test for the robot's UNO: which pins is the ultrasonic sensor (HC-SR04) wired to?
// For each candidate trigger pin it sends one 10 us pulse, then watches every other candidate pin for 35 ms.
// A real echo is a HIGH pulse of 0.1 to 30 ms that starts within a few ms of the trigger.
// Motor driver pins (3, 5, 6, 7, 8), the LED pin (4) and the serial pins (0, 1) are never touched.
#include <Arduino.h>

static const uint8_t CAND[] = {2, 9, 10, 11, 12, 13, A0, A1, A2, A3, A4, A5};
static const uint8_t N = sizeof(CAND);

static void pinName(uint8_t p) {
  if (p >= A0) { Serial.print('A'); Serial.print(p - A0); }
  else { Serial.print('D'); Serial.print(p); }
}

void setup() {
  pinMode(3, OUTPUT); digitalWrite(3, LOW);      // TB6612 STBY low: motors off
  pinMode(5, OUTPUT); digitalWrite(5, LOW);
  pinMode(6, OUTPUT); digitalWrite(6, LOW);
  Serial.begin(9600);
  delay(300);
}

void loop() {
  Serial.println(F("=== SONAR PIN SCAN ==="));
  for (uint8_t k = 0; k < N; k++) pinMode(CAND[k], INPUT);
  Serial.print(F("idle levels:"));
  for (uint8_t k = 0; k < N; k++) { Serial.print(' '); pinName(CAND[k]); Serial.print('='); Serial.print(digitalRead(CAND[k])); }
  Serial.println();

  bool any = false;
  for (uint8_t t = 0; t < N; t++) {
    uint8_t trig = CAND[t];
    for (uint8_t rep = 0; rep < 2; rep++) {
      for (uint8_t k = 0; k < N; k++) pinMode(CAND[k], INPUT);
      pinMode(trig, OUTPUT); digitalWrite(trig, LOW);
      delay(3);
      uint8_t last[N]; uint32_t rise[N], fall[N];
      for (uint8_t k = 0; k < N; k++) { last[k] = digitalRead(CAND[k]); rise[k] = 0; fall[k] = 0; }
      digitalWrite(trig, HIGH); delayMicroseconds(10); digitalWrite(trig, LOW);
      uint32_t t0 = micros();
      while (micros() - t0 < 35000UL) {
        for (uint8_t k = 0; k < N; k++) {
          if (k == t) continue;
          uint8_t v = digitalRead(CAND[k]);
          if (v != last[k]) {
            uint32_t now = micros() - t0;
            if (v && !rise[k]) rise[k] = now;
            else if (!v && rise[k] && !fall[k]) fall[k] = now;
            last[k] = v;
          }
        }
      }
      pinMode(trig, INPUT);
      for (uint8_t k = 0; k < N; k++) {
        if (k == t || !rise[k] || !fall[k]) continue;
        uint32_t len = fall[k] - rise[k];
        if (len < 100 || len > 30000) continue;
        any = true;
        Serial.print(F("ECHO: trig ")); pinName(trig);
        Serial.print(F(" -> echo ")); pinName(CAND[k]);
        Serial.print(F("  starts after ")); Serial.print(rise[k]);
        Serial.print(F(" us, length ")); Serial.print(len);
        Serial.print(F(" us (~")); Serial.print(len / 58); Serial.println(F(" cm)"));
      }
      delay(60);
    }
  }
  if (!any) Serial.println(F("no echo on any pin pair"));
  delay(1500);
}
