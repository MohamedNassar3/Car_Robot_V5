// stream_glue.cpp — بث الفيديو لعدة مشاهدين (انظر stream_glue.h و stream_core.h)
#include "Arduino.h" // أولًا: انظر الملاحظة في أعلى app_httpd.cpp
#include "stream_glue.h"
#include "stream_core.h"
#include "face_glue.h"
#include "esp_camera.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace {

#define PART_BOUNDARY "123456789000000000000987654321"
const char CONTENT_TYPE[] = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
const char BOUNDARY[] = "\r\n--" PART_BOUNDARY "\r\n"; // قبل أول إطار وبعد كل إطار مباشرة: عندها يعرضه المتصفح بلا انتظار التالي

constexpr uint32_t REUSE_MS = 150;        // إطار التقطه مشاهد آخر يصلح لغيره إن كان أحدث من هذا
constexpr size_t GROW = 16 * 1024;        // هامش فوق حجم الإطار كي لا يُعاد الحجز مع كل إطار أكبر قليلًا
constexpr uint32_t STACK_BYTES = 4096;
constexpr UBaseType_t PRIO = tskIDLE_PRIORITY + 5; // كخيط خادم الفيديو نفسه

SemaphoreHandle_t g_cam = nullptr;        // قفل الكاميرا: ملتقط واحد في كل لحظة
ns::FrameHub<STREAM_MAX_VIEWERS> g_hub;
ns::Seats g_seats(STREAM_MAX_VIEWERS);
uint32_t g_sent = 0;

// الإطار التالي لهذا المشاهد: أحدث ما التقطه غيره ، وإلا يلتقط بنفسه وينشره. الخانة ممسوكة (release بعد الإرسال) ، أو -1
int nextFrame(uint32_t lastSeq)
{
    xSemaphoreTake(g_cam, portMAX_DELAY);
    int i = g_hub.reuse(lastSeq, millis(), REUSE_MS);
    if (i < 0)
    {
        camera_fb_t *fb = esp_camera_fb_get(); // ينتظر الإطار القادم من الكاميرا (بحدّ 4 ثوانٍ)
        if (!fb)
            Serial.println("[video] camera gave no frame");
        else if (fb->format == PIXFORMAT_JPEG && fb->len)
        {
            i = g_hub.beginWrite();
            if (i >= 0)
            {
                auto &s = g_hub.slot(i);
                if (s.cap < fb->len)
                {
                    heap_caps_free(s.buf);
                    s.cap = 0;
                    s.buf = (uint8_t *)heap_caps_malloc(fb->len + GROW, psramFound() ? MALLOC_CAP_SPIRAM : MALLOC_CAP_8BIT);
                    if (s.buf)
                        s.cap = fb->len + GROW;
                }
                if (s.buf)
                {
                    memcpy(s.buf, fb->buf, fb->len);
                    g_hub.publish(i, fb->len, millis());
                    faceOfferJpeg(s.buf, fb->len, fb->width, fb->height); // نسخة لذكاء الوجوه إن كان يعمل
                }
                else
                {
                    Serial.println("[video] no memory for a frame");
                    i = -1;
                }
            }
        }
        if (fb)
            esp_camera_fb_return(fb);
    }
    xSemaphoreGive(g_cam);
    return i;
}

void viewerTask(void *arg)
{
    httpd_req_t *req = (httpd_req_t *)arg;
    const httpd_handle_t server = req->handle;
    const bool app = req->user_ctx != nullptr; // يضعه streamHandler في نسخة الطلب
    const int fd = httpd_req_to_sockfd(req);
    Serial.printf("[video] %s joined (%d watching)\n", app ? "app" : "browser", g_seats.count());

    httpd_resp_set_type(req, CONTENT_TYPE);
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*"); // الصفحة على المنفذ 80 ترسم الفيديو في canvas للصور والتسجيل
    const uint32_t t0 = millis();
    uint32_t seq = 0, frames = 0;
    bool ok = httpd_resp_send_chunk(req, BOUNDARY, sizeof(BOUNDARY) - 1) == ESP_OK; // المعيار يطلب حدًّا قبل أول إطار أيضًا
    while (ok)
    {
        const int i = nextFrame(seq);
        if (i < 0)
            break; // الكاميرا متوقفة: نُنهي البث ، والصفحة تعيد الاتصال وحدها
        const auto &s = g_hub.slot(i);
        seq = s.seq;
        char head[64];
        const int n = snprintf(head, sizeof(head), "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n", (unsigned)s.len);
        ok = httpd_resp_send_chunk(req, head, n) == ESP_OK &&
             httpd_resp_send_chunk(req, (const char *)s.buf, s.len) == ESP_OK &&
             httpd_resp_send_chunk(req, BOUNDARY, sizeof(BOUNDARY) - 1) == ESP_OK;
        g_hub.release(i);
        if (!ok)
            break; // غادر المشاهد ، أو لم يستلم شيئًا خمس ثوانٍ
        frames++;
        __atomic_fetch_add(&g_sent, 1, __ATOMIC_RELAXED);
    }

    httpd_req_async_handler_complete(req);
    httpd_sess_trigger_close(server, fd); // هاتف ابتعد بلا وداع: لا يبقى مقبسه محجوزًا
    const uint32_t ms = millis() - t0;
    const int left = g_seats.leave(app);
    if (!left)
    {
        xSemaphoreTake(g_cam, portMAX_DELAY);
        if (!g_seats.count()) // لم يدخل أحد في هذه اللحظة
            while (uint8_t *b = g_hub.drop())
                heap_caps_free(b);
        xSemaphoreGive(g_cam);
    }
    Serial.printf("[video] %s left after %u s: %u frames, %.1f fps, stack left %u (%d watching)\n", app ? "app" : "browser", (unsigned)(ms / 1000),
                  (unsigned)frames, ms ? frames * 1000.0 / ms : 0.0, (unsigned)uxTaskGetStackHighWaterMark(nullptr), left);
    vTaskDelete(nullptr);
}

} // namespace

void streamBegin()
{
    if (!g_cam)
        g_cam = xSemaphoreCreateMutex();
    g_seats.limit(psramFound() ? STREAM_MAX_VIEWERS : 1); // بلا PSRAM لا مكان لأكثر من إطار
}

esp_err_t streamHandler(httpd_req_t *req, bool app)
{
    if (!g_cam || !g_seats.take(app))
    {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, "text/plain");
        httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
        httpd_resp_send(req, "video is busy: too many viewers", HTTPD_RESP_USE_STRLEN);
        return ESP_FAIL; // يُغلق الاتصال فيبقى المقبس حرًّا
    }
    httpd_req_t *copy = nullptr;
    if (httpd_req_async_handler_begin(req, &copy) == ESP_OK)
    {
        copy->user_ctx = app ? copy : nullptr;
        if (xTaskCreate(viewerTask, "video", STACK_BYTES, copy, PRIO, nullptr) == pdPASS)
            return ESP_OK;
        httpd_req_async_handler_complete(copy);
    }
    g_seats.leave(app);
    Serial.println("[video] no memory for a viewer");
    httpd_resp_send_500(req);
    return ESP_FAIL;
}

int streamViewers() { return g_seats.count(); }
uint32_t streamCaptured() { return g_hub.frames(); }
uint32_t streamSent() { return __atomic_load_n(&g_sent, __ATOMIC_RELAXED); }
