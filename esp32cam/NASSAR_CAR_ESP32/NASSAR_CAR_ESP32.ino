/*
 * NASSAR_CAR_ESP32 — برنامج لوحة الكاميرا في روبوت YAYA_SENO
 *
 * مبني على برنامج الكاميرا الأصلي للكيت ، ومعه:
 *   • جسر HTTP بين التطبيق والأردوينو لا يحجب loop() ، ويوقف القيادة بلطف إن سكت التطبيق (bridge_core.h)
 *   • التطبيق وحده يقود ، والمتصفح للمشاهدة (app_key.h) ، وبث الفيديو لعدة مشاهدين معًا (stream_core.h)
 *   • خريطة الغرفة في وضع التجنّب (map_core.h) ، والوجوه والأسماء على لوحة S3 (face_glue.cpp)
 *   • صور العائلة في ذاكرة اللوحة (LittleFS) ، وكلمة سر لشبكة Wi-Fi (CameraWebServer_AP.h)
 *
 * اللوحات (platformio.ini): ESP32-S3 في روبوت YAYA_SENO (esp32s3cam) ، وESP32-WROVER القديمة (esp32cam).
 * النواة: Arduino-ESP32 4.0.0. إعدادات Arduino IDE والشرح كله في README.md.
 */
#include "CameraWebServer_AP.h"
#include <WiFi.h>
#include "esp_camera.h"
#include "esp_system.h"
#include "bridge_glue.h"
#include "map_glue.h"
#include "stream_glue.h"

CameraWebServer_AP CameraWebServerAP;

// تشخيص: أحداث شبكة الروبوت تظهر في Serial Monitor (اتصال هاتف ، خروجه ، حصوله على عنوان)
static void onWifiEvent(arduino_event_id_t e, arduino_event_info_t info)
{
  switch (e)
  {
  case ARDUINO_EVENT_WIFI_AP_START:
    Serial.println("[wifi] network started");
    break;
  case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
    Serial.printf("[wifi] phone joined (AID %d)\n", info.wifi_ap_staconnected.aid);
    break;
  case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
  { // سبب الخروج (رموز 802.11): هل غادر الهاتف بنفسه أم انقطعت إشارته؟
    const int r = info.wifi_ap_stadisconnected.reason;
    const char *why = (r == 3 || r == 8) ? "the phone disconnected"           // AUTH_LEAVE / ASSOC_LEAVE
                      : (r == 2 || r == 4) ? "no signal from the phone"       // AUTH_EXPIRE / خمول
                      : (r == 15 || r == 16) ? "password handshake failed"    // 4-way / group key timeout
                      : "other";
    Serial.printf("[wifi] phone left (AID %d, reason %d: %s)\n", info.wifi_ap_stadisconnected.aid, r, why);
  }
    break;
  case ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED:
    Serial.println("[wifi] phone got an IP address");
    break;
  default:
    break;
  }
}

void setup()
{
  Serial.begin(9600);
#if defined(ARDUINO_USB_CDC_ON_BOOT) && ARDUINO_USB_CDC_ON_BOOT && defined(ARDUINO_USB_MODE) && ARDUINO_USB_MODE
  Serial.setTxTimeoutMs(0);                       // الطرفية عبر USB: لا ننتظر إن لم يكن الكمبيوتر يقرأ
#endif
  Serial.printf("[boot] reset reason %d, free heap %u, free psram %u\n",
                (int)esp_reset_reason(), (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  WiFi.onEvent(onWifiEvent);
  mapBegin();                                     // خريطة وضع التجنّب (قبل الجسر: الجسر يغذّيها من أول إطار)
  bridgeBegin();                                  // UART نحو الأردوينو + محرّك الجسر (قبل تشغيل خادم الويب)
  Serial.printf("[link] Arduino before camera/Wi-Fi: %s\n", bridgeLinkCheck(300) ? "answered" : "no answer");
  CameraWebServerAP.CameraWebServer_AP_Init();    // الكاميرا + شبكة Wi-Fi + خوادم HTTP
  bridgeNetBegin();                               // مؤشّر الـLED
  Serial.printf("[link] Arduino after camera/Wi-Fi: %s\n", bridgeLinkCheck(300) ? "answered" : "no answer");
  delay(100);
  Serial.println("NASSAR-CAR ESP32 ready");
}

void loop()
{
  bridgeLoop();
  // تشخيص كل 10 ثوانٍ (فقط حين تكون الطرفية مفتوحة): الهواتف المتصلة ، والذاكرة الحرة ، ومشاهدو الفيديو وسرعته
  static uint32_t lastDiag = 0, lastCap = 0, lastSent = 0;
  if ((uint32_t)(millis() - lastDiag) >= 10000)
  {
    lastDiag = millis();
    const uint32_t cap = streamCaptured(), sent = streamSent();
    if (Serial)
      Serial.printf("[status] phones %d, free heap %u, link stops %u, bytes from Arduino %u, uart restarts %u, "
                    "video viewers %d, frames captured %u sent %u\n",
                    (int)WiFi.softAPgetStationNum(), (unsigned)ESP.getFreeHeap(), (unsigned)bridgeStops(), (unsigned)bridgeRxBytes(),
                    (unsigned)bridgeReinits(), streamViewers(), (unsigned)(cap - lastCap), (unsigned)(sent - lastSent));
    lastCap = cap;
    lastSent = sent;
  }
  delay(1);
}
