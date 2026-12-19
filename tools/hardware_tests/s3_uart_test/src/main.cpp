// Hardware test for the camera board (ESP32-S3): the UART link to the Arduino exactly as the bridge opens it
// (Serial2, RX GPIO3, TX GPIO40). Every 2 s it pings NASSAR_CAR_V2 and prints everything the Arduino sends back.
// Set LINK_BAUD to the Arduino's SERIAL_BAUD (Config.h). Shield switch on Cam.
#include <Arduino.h>

#ifndef LINK_BAUD
#define LINK_BAUD 57600
#endif

void setup() {
  Serial.begin(115200);
  Serial2.setRxBufferSize(1024);
  Serial2.begin(LINK_BAUD, SERIAL_8N1, 3, 40);
  delay(1500);
  Serial.printf("[uart] Serial2 at %d baud, RX 3, TX 40\n", LINK_BAUD);
}

void loop() {
  static uint32_t t = 0, total = 0;
  while (Serial2.available()) { int c = Serial2.read(); total++; Serial.write((char)c); }
  if (millis() - t > 2000) {
    t = millis();
    Serial2.print("{\"H\":\"q\",\"N\":12,\"D1\":0}");
    Serial.printf("\n[uart] ping sent, bytes received so far %lu\n", (unsigned long)total);
  }
}
