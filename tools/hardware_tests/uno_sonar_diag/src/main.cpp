// Hardware test for the robot's UNO: does the MPU6050 state affect the ultrasonic sensor (TRIG D13, ECHO D12)?
//   A: MPU6050 asleep (its power-on state)
//   B: MPU6050 awake (what NASSAR_CAR_V2 does at boot)
//   C: MPU6050 awake, INT pin set to active-low open-drain (released when idle)
// Motors stay off; EEPROM is not touched. Prints at 9600 baud.
#include <Arduino.h>
#include <Wire.h>

static const uint8_t MPU = 0x68;
static const uint8_t TRIG = 13, ECHO = 12;

static void mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU); Wire.write(reg); Wire.write(val); Wire.endTransmission();
}

static uint8_t mpuRead(uint8_t reg) {
  Wire.beginTransmission(MPU); Wire.write(reg);
  if (Wire.endTransmission() != 0) return 0xEE;
  if (Wire.requestFrom(MPU, (uint8_t)1) != 1) return 0xEF;
  return Wire.read();
}

static unsigned long ping() {
  digitalWrite(TRIG, LOW);  delayMicroseconds(4);
  digitalWrite(TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  return pulseIn(ECHO, HIGH, 40000UL);           // echo length in us, 0 = no echo
}

static void test(const __FlashStringHelper *label) {
  Serial.print(label);
  Serial.print(F(" echo_idle=")); Serial.print(digitalRead(ECHO));
  for (uint8_t i = 0; i < 3; i++) {
    unsigned long us = ping();
    Serial.print(F("  ")); Serial.print(us / 58); Serial.print(F("cm"));
    delay(60);
  }
  Serial.println();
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
#if defined(WIRE_HAS_TIMEOUT)
  Wire.setWireTimeout(3000, true);
#endif
  delay(300);
}

void loop() {
  Serial.println(F("=== SONAR DIAG ==="));
  Serial.print(F("MPU at start: PWR_MGMT_1=0x")); Serial.print(mpuRead(0x6B), HEX);
  Serial.print(F(" INT_PIN_CFG=0x")); Serial.println(mpuRead(0x37), HEX);
  mpuWrite(0x37, 0x00);                          // INT pin: default (active-high, push-pull)
  mpuWrite(0x6B, 0x40); delay(50);               // MPU asleep
  test(F("A mpu asleep          :"));
  mpuWrite(0x6B, 0x01); delay(50);               // MPU awake
  test(F("B mpu awake           :"));
  mpuWrite(0x37, 0xC0); delay(50);               // INT active-low + open-drain
  test(F("C awake, INT released :"));
  delay(1500);
}
