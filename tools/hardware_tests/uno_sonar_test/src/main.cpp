// Temporary test for the robot's UNO (motors kept off, EEPROM untouched).
// Phase A: ultrasonic ping only. Phase B: same ping right after 120 ms of MPU6050 reads every 4 ms.
#include <Arduino.h>
#include <Wire.h>

static const uint8_t TRIG = 13, ECHO = 12;

static unsigned long ping() {
  digitalWrite(TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  return pulseIn(ECHO, HIGH, 40000UL);           // echo length in us, 0 = no echo
}

static void mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(0x68); Wire.write(reg); Wire.write(val); Wire.endTransmission();
}

static int16_t mpuGz() {
  Wire.beginTransmission(0x68); Wire.write(0x47);
  if (Wire.endTransmission() != 0) return -32768;
  if (Wire.requestFrom((uint8_t)0x68, (uint8_t)2) != 2) return -32767;
  uint8_t h = Wire.read(), l = Wire.read();
  return (int16_t)(((uint16_t)h << 8) | l);
}

void setup() {
  pinMode(3, OUTPUT); digitalWrite(3, LOW);      // TB6612 STBY low: motors off
  pinMode(5, OUTPUT); digitalWrite(5, LOW);
  pinMode(6, OUTPUT); digitalWrite(6, LOW);
  pinMode(TRIG, OUTPUT); digitalWrite(TRIG, LOW);
  pinMode(ECHO, INPUT);
  Serial.begin(9600);
  Wire.begin();
  Wire.setClock(100000);
}

void loop() {
  static uint16_t n = 0;
  bool phaseB = ((n / 8) % 2) == 1;
  int16_t gz = 0;
  if (phaseB) {
    if ((n % 8) == 0) { mpuWrite(0x6B, 0x01); mpuWrite(0x1A, 0x03); mpuWrite(0x1B, 0x10); }
    for (uint8_t i = 0; i < 30; i++) { gz = mpuGz(); delay(4); }
  } else {
    delay(120);
  }
  unsigned long us = ping();
  Serial.print(phaseB ? F("B") : F("A"));
  Serial.print(F(" echo_us=")); Serial.print(us);
  Serial.print(F(" cm=")); Serial.print(us / 58);
  if (phaseB) { Serial.print(F(" gz=")); Serial.print(gz); }
  Serial.println();
  n++;
}
