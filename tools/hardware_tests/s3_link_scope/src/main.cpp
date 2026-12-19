// Hardware test for the camera board (ESP32-S3): a tiny "oscilloscope" on the UART line from the Arduino (GPIO3).
// Waits for the first edge, then records every edge for 60 ms with CPU-cycle timing (4 ns) and prints the
// LOW/HIGH pulse widths in microseconds. A clean 57600-baud signal is made of multiples of 17.4 us,
// 38400 of 26 us, 19200 of 52 us and 9600 of 104 us. Missing or shrunken short pulses mean the line is too slow.
// Make the Arduino talk by resetting it (open its USB port) with the shield switch on Cam.
// GPIO40 (to the Arduino) is held high, which is an idle UART line, so the Arduino sees nothing.
#include <Arduino.h>
#include "soc/gpio_reg.h"

static const int LINK_RX = 3, LINK_TX = 40;
static const int MAXE = 3000;
static uint32_t ts[MAXE];
static uint8_t lv[MAXE];

static inline int readRx() { return (REG_READ(GPIO_IN_REG) >> LINK_RX) & 1; }

void setup() {
  Serial.begin(115200);
  pinMode(LINK_RX, INPUT);
  pinMode(LINK_TX, OUTPUT);
  digitalWrite(LINK_TX, HIGH);
  delay(1500);
}

void loop() {
  Serial.printf("[scope] GPIO3 idle level %d, waiting up to 20 s for the Arduino to talk...\n", readRx());
  uint32_t t0 = millis();
  int cur = readRx();
  while (readRx() == cur) {
    if (millis() - t0 > 20000) { Serial.println("[scope] no edge in 20 s"); return; }
  }
  const uint32_t mhz = ESP.getCpuFreqMHz(), limit = mhz * 60000UL;   // 60 ms
  int n = 0;
  noInterrupts();
  const uint32_t c0 = ESP.getCycleCount();
  cur = readRx();
  ts[n] = 0; lv[n] = cur; n++;
  while (n < MAXE) {
    const uint32_t c = ESP.getCycleCount() - c0;
    if (c > limit) break;
    const int v = readRx();
    if (v != cur) { cur = v; ts[n] = c; lv[n] = v; n++; }
  }
  interrupts();

  float minL = 1e9, minH = 1e9;
  int shortL = 0;
  String seq;
  for (int i = 1; i < n; i++) {
    const float us = (ts[i] - ts[i - 1]) / (float)mhz;
    const int level = lv[i - 1];
    if (level == 0 && us < minL) minL = us;
    if (level == 1 && us < 2000 && us < minH) minH = us;
    if (level == 0 && us < 12) shortL++;
    if (i <= 90) { seq += (level ? 'H' : 'L'); seq += String(us, 1); seq += ' '; }
  }
  Serial.printf("[scope] %d edges in 60 ms; shortest LOW %.1f us, shortest HIGH %.1f us, LOWs under 12 us: %d\n",
                n - 1, minL, minH, shortL);
  Serial.printf("[scope] first pulses (us): %s\n", seq.c_str());
  Serial.println("[scope] expected bit time: 57600 = 17.4 us, 38400 = 26.0, 19200 = 52.1, 9600 = 104.2");
  delay(500);
}
