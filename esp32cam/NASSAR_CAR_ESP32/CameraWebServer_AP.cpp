// CameraWebServer_AP.cpp — تشغيل الكاميرا وشبكة Wi-Fi الخاصة بالروبوت ثم خوادم الويب (app_httpd.cpp)
#include "CameraWebServer_AP.h"

// اختيار خريطة دبابيس الكاميرا: لوحة S3 تلقائيًا حين يُترجم البرنامج لشريحة S3 ، وإلا لوحة ESP32-WROVER القديمة
#if defined(CONFIG_IDF_TARGET_ESP32S3) && !defined(CAMERA_MODEL_YAYA_S3)
#define CAMERA_MODEL_YAYA_S3
#endif
#if !defined(CAMERA_MODEL_YAYA_S3)
#define CAMERA_MODEL_M5STACK_WIDE
#endif

#include "camera_pins.h"
#include "esp_system.h"

void startCameraServer();
void CameraWebServer_AP::CameraWebServer_AP_Init(void)
{
  camera_config_t config = {};   // كل الحقول صفر أولًا (الإصدارات الحديثة فيها حقول إضافية)
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
#if defined(CAMERA_MODEL_YAYA_S3)
  config.xclk_freq_hz = 20000000;   // OV5640 على لوحة S3 (جُرّب بالفحص)
#else
  config.xclk_freq_hz = 10000000;//20000000
#endif
  config.pixel_format = PIXFORMAT_JPEG;
  //init with high specs to pre-allocate larger buffers
  if (psramFound())
  {
    config.frame_size = FRAMESIZE_UXGA;
    config.jpeg_quality = 10;
    config.fb_count = 2;
  }
  else
  {
    config.frame_size = FRAMESIZE_SVGA;
    config.jpeg_quality = 12;
    config.fb_count = 1;
  }

  config.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  config.grab_mode = psramFound() ? CAMERA_GRAB_LATEST : CAMERA_GRAB_WHEN_EMPTY;   // آخر إطار دائمًا: بث أنعم

#if defined(CAMERA_MODEL_ESP_EYE)
  pinMode(13, INPUT_PULLUP);
  pinMode(14, INPUT_PULLUP);
#endif
  // camera init
  esp_err_t err = esp_camera_init(&config);
  bool cameraOk = (err == ESP_OK);
  if (!cameraOk)
  {
    // الكاميرا لا تعمل (شريطها مفكوك مثلًا): لا نتوقف كما في الأصل ، فيبقى التحكم بالروبوت يعمل بلا فيديو
    Serial.printf("Camera init failed with error 0x%x\r\n", err);
  }
  sensor_t *s = cameraOk ? esp_camera_sensor_get() : NULL;
  if (s)
  {
    s->set_framesize(s, FRAMESIZE_SVGA); // 800x600 إلى أن يختار التطبيق الجودة (/api/cam)
    s->set_vflip(s, 0);                  // بلا قلب رأسي ولا عكس أفقي
    s->set_hmirror(s, 0);
  }

  Serial.printf("[wifi] name: %s\n", ssid);

  // لا نقرأ إعدادات Wi-Fi قديمة من ذاكرة اللوحة (قد يتركها برنامج سابق بصيغة غير متوافقة) ولا نكتب فيها
  WiFi.persistent(false);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(ssid, password, 9);
  startCameraServer();

  Serial.print("Camera Ready! Use 'http://");
  Serial.print(WiFi.softAPIP());
  Serial.println("' to connect");
}
