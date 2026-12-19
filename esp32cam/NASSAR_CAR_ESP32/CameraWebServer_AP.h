/*
 * CameraWebServer_AP.h — إعداد الكاميرا وشبكة Wi-Fi الخاصة بالروبوت
 */

#ifndef _CameraWebServer_AP_H
#define _CameraWebServer_AP_H
#include "esp_camera.h"
#include <WiFi.h>

// ════════════════════════════════════════════════════════════════
//  كلمة سر شبكة الروبوت (Wi-Fi)
//   • من 8 إلى 63 حرفًا (إنجليزية وأرقام). غيّرها كما تشاء.
//   • اتركها فارغة "" لتصبح الشبكة مفتوحة بلا كلمة سر (غير مستحسن).
//   • بعد أي تغيير: على الهاتف اختر «نسيان الشبكة» (Forget) ثم اتصل من جديد بالكلمة الجديدة.
// ════════════════════════════════════════════════════════════════
#define AP_PASSWORD "change-this-password"
static_assert(sizeof(AP_PASSWORD) == 1 || (sizeof(AP_PASSWORD) >= 9 && sizeof(AP_PASSWORD) <= 64),
              "AP_PASSWORD must be empty or 8..63 characters");

class CameraWebServer_AP
{

public:
  void CameraWebServer_AP_Init(void);

private:
  const char *ssid = "YAYA_SENO";    // اسم شبكة Wi-Fi للروبوت كما هو (بلا رقم اللوحة)
  const char *password = AP_PASSWORD;
};

#endif
