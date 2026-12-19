// Temporary probe for the robot's ESP32-S3 camera board.
// 1) Tries the common ESP32-S3 camera pin map and reports the sensor and a frame size.
// 2) Finds the UART pins wired to the Arduino UNO (running NASSAR_CAR_V2):
//    for each candidate TX pin it bit-bangs {"H":"p","N":12,"D1":0} at 9600 baud and watches
//    every other candidate pin for the reply edges; then confirms with a real UART read of {p_pong}.
// Output goes to the USB CDC console (115200). The report repeats so it can be read at any time.
#include <Arduino.h>
#include "esp_camera.h"

// Common ESP32-S3 camera map (ESP32-S3-EYE / most S3 camera boards with a 24-pin FPC)
static const int CAM_PINS[16] = {-1, -1, 15, 4, 5, 16, 17, 18, 12, 10, 8, 9, 11, 6, 7, 13};
//                               pwdn reset xclk sda scl d7 d6 d5 d4 d3 d2 d1 d0 vsync href pclk

// Pins never touched: flash/PSRAM 26-37, USB 19-20.
static const int CANDIDATES[] = {43, 44, 1, 2, 3, 14, 21, 38, 39, 40, 41, 42, 47, 48, 45, 46, 0};
static const int NCAND = sizeof(CANDIDATES) / sizeof(CANDIDATES[0]);

static String camReport, uartReport;
static bool camOk = false;
static int foundRx = -1, foundTx = -1;

static bool isCamPin(int p) {
  if (!camOk) return false;
  for (int i = 0; i < 16; i++) if (CAM_PINS[i] == p) return true;
  return false;
}

static void probeCamera() {
  camera_config_t c = {};
  c.pin_pwdn = CAM_PINS[0];  c.pin_reset = CAM_PINS[1]; c.pin_xclk = CAM_PINS[2];
  c.pin_sscb_sda = CAM_PINS[3]; c.pin_sscb_scl = CAM_PINS[4];
  c.pin_d7 = CAM_PINS[5]; c.pin_d6 = CAM_PINS[6]; c.pin_d5 = CAM_PINS[7]; c.pin_d4 = CAM_PINS[8];
  c.pin_d3 = CAM_PINS[9]; c.pin_d2 = CAM_PINS[10]; c.pin_d1 = CAM_PINS[11]; c.pin_d0 = CAM_PINS[12];
  c.pin_vsync = CAM_PINS[13]; c.pin_href = CAM_PINS[14]; c.pin_pclk = CAM_PINS[15];
  c.xclk_freq_hz = 20000000;
  c.ledc_timer = LEDC_TIMER_0;
  c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = FRAMESIZE_QVGA;
  c.jpeg_quality = 12;
  c.fb_count = 1;
  c.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  c.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  esp_err_t e = esp_camera_init(&c);
  camReport = "CAMERA map S3-EYE: init=0x" + String(e, HEX);
  if (e == ESP_OK) {
    camOk = true;
    sensor_t *s = esp_camera_sensor_get();
    camReport += " PID=0x" + String(s ? s->id.PID : 0, HEX);
    camera_fb_t *fb = esp_camera_fb_get();
    camReport += " frame=" + String(fb ? (int)fb->len : -1) + " bytes";
    if (fb) esp_camera_fb_return(fb);
  }
  camReport += " psram=" + String(psramFound() ? "yes" : "no");
}

// Bit-bang one 8N1 byte at 9600 baud on pin p (idle high).
static void txByte(int p, uint8_t b) {
  const uint32_t bit = 104;
  digitalWrite(p, LOW); delayMicroseconds(bit);
  for (int i = 0; i < 8; i++) { digitalWrite(p, (b >> i) & 1); delayMicroseconds(bit); }
  digitalWrite(p, HIGH); delayMicroseconds(bit);
}

static void probeUart() {
  const char *ping = "{\"H\":\"p\",\"N\":12,\"D1\":0}";
  uartReport = "";
  for (int t = 0; t < NCAND && foundTx < 0; t++) {
    int tx = CANDIDATES[t];
    if (isCamPin(tx)) continue;
    for (int k = 0; k < NCAND; k++) if (!isCamPin(CANDIDATES[k])) pinMode(CANDIDATES[k], INPUT);
    pinMode(tx, OUTPUT); digitalWrite(tx, HIGH); delay(20);
    noInterrupts();
    for (const char *q = ping; *q; q++) txByte(tx, (uint8_t)*q);
    interrupts();
    int last[NCAND], edges[NCAND];
    for (int k = 0; k < NCAND; k++) { last[k] = digitalRead(CANDIDATES[k]); edges[k] = 0; }
    uint32_t t0 = millis();
    while (millis() - t0 < 250) {
      for (int k = 0; k < NCAND; k++) {
        int p = CANDIDATES[k];
        if (p == tx || isCamPin(p)) continue;
        int v = digitalRead(p);
        if (v != last[k]) { edges[k]++; last[k] = v; }
      }
    }
    pinMode(tx, INPUT);
    int best = -1, bestEdges = 0;
    for (int k = 0; k < NCAND; k++) if (edges[k] > bestEdges) { bestEdges = edges[k]; best = CANDIDATES[k]; }
    if (bestEdges >= 10) { foundTx = tx; foundRx = best; uartReport += "edges: tx=" + String(tx) + " -> rx=" + String(best) + " (" + String(bestEdges) + " edges)\n"; }
  }
  if (foundTx < 0) { uartReport += "UART: no reply from the Arduino on any candidate pin\n"; return; }
  // Confirm with the hardware UART
  Serial1.begin(9600, SERIAL_8N1, foundRx, foundTx);
  delay(50);
  while (Serial1.available()) Serial1.read();
  Serial1.print(ping);
  String r; uint32_t t0 = millis();
  while (millis() - t0 < 400) { while (Serial1.available()) r += (char)Serial1.read(); }
  uartReport += "UART confirm: RX=" + String(foundRx) + " TX=" + String(foundTx) + " reply=[" + r + "]\n";
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  probeCamera();
  probeUart();
}

void loop() {
  Serial.println("==== S3 PROBE REPORT ====");
  Serial.println(camReport);
  Serial.print(uartReport);
  Serial.println("=========================");
  delay(2000);
}
