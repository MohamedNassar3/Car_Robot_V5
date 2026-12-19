/*
 * bridge_glue.cpp — ربط منطق الجسر بعتاد الـESP32: UART2 نحو الأردوينو ، قفل FreeRTOS ، عدد المتصلين بالشبكة ، الـLED.
 * كل المنطق الفعلي في bridge_core.h (مُختبَر على الكمبيوتر) ؛ هنا لا شيء سوى توصيل الأسلاك.
 */
#include "bridge_glue.h"
#include "bridge_core.h"
#include "map_glue.h"
#include <WiFi.h>
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// ── أسلاك الأردوينو ──
#if defined(CONFIG_IDF_TARGET_ESP32S3)
// لوحة كاميرا ESP32-S3 (روبوت YAYA_SENO): الدبوسان اكتُشفا بالفحص على اللوحة نفسها
#define RXD2 3
#define TXD2 40
#define LED_PIN -1      // لا يوجد مؤشر LED معروف (الدبوس 13 في هذه اللوحة للكاميرا)
#else
// لوحة ESP32-WROVER القديمة (كما في البرنامج الأصلي للكيت)
#define RXD2 33
#define TXD2 4
#define LED_PIN 13
#endif
#define UNO_BAUD 57600  // يطابق SERIAL_BAUD في Config.h لبرنامج الأردوينو (كان 9600 حتى الإصدار 2.2)

namespace
{
class EspHal : public nb::BridgeHal
{
public:
    EspHal() : mtx_(NULL) {}
    void init() { mtx_ = xSemaphoreCreateMutex(); }

    uint32_t millis() override { return ::millis(); }
    int uartAvailable() override { return Serial2.available(); }
    int uartRead() override { return Serial2.read(); }
    int uartCanWrite() override { return Serial2.availableForWrite(); }
    void uartWrite(const char *b, size_t n) override { Serial2.write((const uint8_t *)b, n); }
    int stations() override { return (int)WiFi.softAPgetStationNum(); }
    int resetReason() override { return (int)esp_reset_reason(); }
    void uartReinit() override
    {
        Serial2.end();
        Serial2.setRxBufferSize(1024);
        Serial2.begin(UNO_BAUD, SERIAL_8N1, RXD2, TXD2);
    }
    void led(bool high) override
    {
#if LED_PIN >= 0
        digitalWrite(LED_PIN, high ? HIGH : LOW);
#else
        (void)high;
#endif
    }
    void lock() override
    {
        if (mtx_)
            xSemaphoreTake(mtx_, portMAX_DELAY);
    }
    void unlock() override
    {
        if (mtx_)
            xSemaphoreGive(mtx_);
    }

private:
    SemaphoreHandle_t mtx_;
};

EspHal g_hal;
nb::Bridge *g_bridge = NULL;

// كل إطار من الأردوينو يمرّ أيضًا على خريطة وضع التجنّب
void onUnoFrameTap(const char *f, uint8_t n, uint32_t nowMs, void *)
{
    mapOnFrame(f, n, nowMs);
}
} // namespace

void bridgeBegin()
{
    Serial2.setRxBufferSize(1024); // ~180ms من بيانات الأردوينو عند 57600 ، إن انشغلت اللوحة بالفيديو لحظة
    Serial2.begin(UNO_BAUD, SERIAL_8N1, RXD2, TXD2);
    g_hal.init();
    g_bridge = new nb::Bridge(g_hal);
    g_bridge->setTap(onUnoFrameTap, NULL);
}

void bridgeNetBegin()
{
#if LED_PIN >= 0
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, HIGH);
#endif
}

void bridgeLoop()
{
    if (!g_bridge)
        return;
    g_bridge->pump();
}

uint32_t bridgeStops()
{
    return g_bridge ? g_bridge->stops() : 0;
}

uint32_t bridgeRxBytes()
{
    return g_bridge ? g_bridge->rxBytes() : 0;
}

uint32_t bridgeReinits()
{
    return g_bridge ? g_bridge->reinits() : 0;
}

// فحص مباشر للربط (قبل أن يبدأ الجسر عمله): ping للأردوينو وننتظر {bt_pong}. يُطبع في الطرفية عند الإقلاع فقط
bool bridgeLinkCheck(uint32_t waitMs)
{
    while (Serial2.available())
        Serial2.read();
    Serial2.print("{\"H\":\"bt\",\"N\":12,\"D1\":0}");
    static const char key[] = "bt_pong"; // نبحث عنها داخل التدفق (قد تصل وسط إطارات الحالة)
    size_t k = 0;
    uint32_t t0 = millis();
    while (millis() - t0 < waitMs)
    {
        while (Serial2.available())
        {
            char c = (char)Serial2.read();
            k = (c == key[k]) ? k + 1 : (c == key[0] ? 1 : 0);
            if (key[k] == 0)
                return true;
        }
        delay(2);
    }
    return false;
}

size_t bridgeApi(const char *body, size_t bodyLen, uint32_t since, char *out, size_t outMax, bool viewer)
{
    if (!g_bridge)
        return 0;
    return g_bridge->api(body, bodyLen, since, out, outMax, viewer);
}
