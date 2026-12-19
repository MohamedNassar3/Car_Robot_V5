// Temporary I2C scanner for the robot's UNO.
// Keeps the motor driver disabled, scans the I2C bus, and reads the ID register of the
// two motion sensors this robot can have: MPU6050 (0x68/0x69, reg 0x75 -> 0x68)
// and QMI8658C (0x6B/0x6A, reg 0x00 -> 0x05). Does not touch EEPROM.
#include <Arduino.h>
#include <Wire.h>

static void probeId(uint8_t addr, uint8_t reg) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission() != 0) return;
  if (Wire.requestFrom(addr, (uint8_t)1) != 1) return;
  uint8_t v = Wire.read();
  Serial.print(F("ID 0x")); Serial.print(addr, HEX);
  Serial.print(F(" reg 0x")); Serial.print(reg, HEX);
  Serial.print(F(" = 0x")); Serial.println(v, HEX);
}

void setup() {
  pinMode(3, OUTPUT); digitalWrite(3, LOW);   // TB6612 STBY low: motors off
  pinMode(5, OUTPUT); digitalWrite(5, LOW);   // PWMA
  pinMode(6, OUTPUT); digitalWrite(6, LOW);   // PWMB
  Serial.begin(9600);
  Wire.begin();
  Wire.setClock(100000);
#if defined(WIRE_HAS_TIMEOUT)
  Wire.setWireTimeout(3000, true);
#endif
}

void loop() {
  Serial.print(F("SCAN:"));
  uint8_t n = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { Serial.print(F(" 0x")); Serial.print(a, HEX); n++; }
  }
  Serial.print(F("  count=")); Serial.println(n);
  probeId(0x68, 0x75);
  probeId(0x69, 0x75);
  probeId(0x6B, 0x00);
  probeId(0x6A, 0x00);
  Serial.println(F("--"));
  delay(1000);
}
