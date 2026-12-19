// Copyright 2015-2016 Espressif Systems (Shanghai) PTE LTD
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
// Arduino.h أولًا: من النواة 4.0 (ESP-IDF 6) يجرّ esp_http_server.h مكتبة الشبكة lwip التي تعرّف INADDR_NONE كماكرو ،
// فإن جاء بعدها IPAddress.h (من Arduino.h) تعارض الاسمان وفشلت الترجمة. بهذا الترتيب يعمل مع كل الأنوية.
#include "Arduino.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_camera.h"
#include "img_converters.h"
#include "camera_index.h"
#include "stream_glue.h"  // بث الفيديو لعدة مشاهدين معًا (إضافة)
#include "bridge_glue.h"  // جسر HTTP ← الأردوينو (إضافة)
#include "app_page.h"     // صفحة تطبيق التحكم مضغوطة (إضافة)
#include "map_glue.h"     // خريطة الغرفة في وضع التجنّب (إضافة)
#include "face_glue.h"    // ذكاء الوجوه: كشف الوجوه والتعرّف على العائلة (إضافة ، لوحة S3)
#include "app_key.h"      // مفتاح التطبيق: التطبيق يقود والمتصفح يشاهد (إضافة)
#include "CameraWebServer_AP.h" // AP_PASSWORD (منه يُشتق مفتاح التطبيق)

static httpd_handle_t stream_httpd = NULL; // المنفذ 81: الفيديو
static httpd_handle_t camera_httpd = NULL; // المنفذ 80: الصفحة وواجهتها

// التقاط صورة واحدة: GET /capture
static esp_err_t capture_handler(httpd_req_t *req)
{
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb || fb->format != PIXFORMAT_JPEG)
    {
        if (fb)
            esp_camera_fb_return(fb);
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    esp_err_t res = httpd_resp_send(req, (const char *)fb->buf, fb->len);
    esp_camera_fb_return(fb);
    return res;
}

static bool fromApp(httpd_req_t *req, const char *qs);
static esp_err_t viewOnly(httpd_req_t *req);

// إعدادات حساس الكاميرا من الصفحة الأصلية للكيت: GET /control?var=<الاسم>&val=<القيمة>
static esp_err_t cmd_handler(httpd_req_t *req)
{
    char qs[112], variable[32], value[16];
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) != ESP_OK ||
        httpd_query_key_value(qs, "var", variable, sizeof(variable)) != ESP_OK ||
        httpd_query_key_value(qs, "val", value, sizeof(value)) != ESP_OK)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "var and val are needed");
    }
    if (!fromApp(req, qs)) // تغيّر الصورة عند كل المشاهدين: للتطبيق وحده ، ومن المتصفح تبقى /cam للمشاهدة
    {
        return viewOnly(req);
    }

    int val = atoi(value);
    sensor_t *s = esp_camera_sensor_get();
    if (!s)
    {
        return httpd_resp_send_500(req); // لا كاميرا
    }
    int res = 0;

    if (!strcmp(variable, "framesize"))
    {
        if (s->pixformat == PIXFORMAT_JPEG)
            res = s->set_framesize(s, (framesize_t)val);
    }
    else if (!strcmp(variable, "quality"))
        res = s->set_quality(s, val);
    else if (!strcmp(variable, "contrast"))
        res = s->set_contrast(s, val);
    else if (!strcmp(variable, "brightness"))
        res = s->set_brightness(s, val);
    else if (!strcmp(variable, "saturation"))
        res = s->set_saturation(s, val);
    else if (!strcmp(variable, "gainceiling"))
        res = s->set_gainceiling(s, (gainceiling_t)val);
    else if (!strcmp(variable, "colorbar"))
        res = s->set_colorbar(s, val);
    else if (!strcmp(variable, "awb"))
        res = s->set_whitebal(s, val);
    else if (!strcmp(variable, "agc"))
        res = s->set_gain_ctrl(s, val);
    else if (!strcmp(variable, "aec"))
        res = s->set_exposure_ctrl(s, val);
    else if (!strcmp(variable, "hmirror"))
        res = s->set_hmirror(s, val);
    else if (!strcmp(variable, "vflip"))
        res = s->set_vflip(s, val);
    else if (!strcmp(variable, "awb_gain"))
        res = s->set_awb_gain(s, val);
    else if (!strcmp(variable, "agc_gain"))
        res = s->set_agc_gain(s, val);
    else if (!strcmp(variable, "aec_value"))
        res = s->set_aec_value(s, val);
    else if (!strcmp(variable, "aec2"))
        res = s->set_aec2(s, val);
    else if (!strcmp(variable, "dcw"))
        res = s->set_dcw(s, val);
    else if (!strcmp(variable, "bpc"))
        res = s->set_bpc(s, val);
    else if (!strcmp(variable, "wpc"))
        res = s->set_wpc(s, val);
    else if (!strcmp(variable, "raw_gma"))
        res = s->set_raw_gma(s, val);
    else if (!strcmp(variable, "lenc"))
        res = s->set_lenc(s, val);
    else if (!strcmp(variable, "special_effect"))
        res = s->set_special_effect(s, val);
    else if (!strcmp(variable, "wb_mode"))
        res = s->set_wb_mode(s, val);
    else if (!strcmp(variable, "ae_level"))
        res = s->set_ae_level(s, val);
    else if (!strncmp(variable, "face_", 5))
        ; // أزرار الوجوه في الصفحة الأصلية: كانت لمكتبة لم تعد موجودة ؛ الوجوه الآن في تطبيقنا (face_glue.cpp)
    else
    {
        res = -1;
    }

    if (res)
    {
        return httpd_resp_send_500(req);
    }

    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t status_handler(httpd_req_t *req)
{
    static char json_response[1024];

    sensor_t *s = esp_camera_sensor_get();
    if (!s)
    {
        return httpd_resp_send_500(req); // لا كاميرا
    }
    char *p = json_response;
    *p++ = '{';

    p += sprintf(p, "\"framesize\":%u,", s->status.framesize);
    p += sprintf(p, "\"quality\":%u,", s->status.quality);
    p += sprintf(p, "\"brightness\":%d,", s->status.brightness);
    p += sprintf(p, "\"contrast\":%d,", s->status.contrast);
    p += sprintf(p, "\"saturation\":%d,", s->status.saturation);
    p += sprintf(p, "\"sharpness\":%d,", s->status.sharpness);
    p += sprintf(p, "\"special_effect\":%u,", s->status.special_effect);
    p += sprintf(p, "\"wb_mode\":%u,", s->status.wb_mode);
    p += sprintf(p, "\"awb\":%u,", s->status.awb);
    p += sprintf(p, "\"awb_gain\":%u,", s->status.awb_gain);
    p += sprintf(p, "\"aec\":%u,", s->status.aec);
    p += sprintf(p, "\"aec2\":%u,", s->status.aec2);
    p += sprintf(p, "\"ae_level\":%d,", s->status.ae_level);
    p += sprintf(p, "\"aec_value\":%u,", s->status.aec_value);
    p += sprintf(p, "\"agc\":%u,", s->status.agc);
    p += sprintf(p, "\"agc_gain\":%u,", s->status.agc_gain);
    p += sprintf(p, "\"gainceiling\":%u,", s->status.gainceiling);
    p += sprintf(p, "\"bpc\":%u,", s->status.bpc);
    p += sprintf(p, "\"wpc\":%u,", s->status.wpc);
    p += sprintf(p, "\"raw_gma\":%u,", s->status.raw_gma);
    p += sprintf(p, "\"lenc\":%u,", s->status.lenc);
    p += sprintf(p, "\"vflip\":%u,", s->status.vflip);
    p += sprintf(p, "\"hmirror\":%u,", s->status.hmirror);
    p += sprintf(p, "\"dcw\":%u,", s->status.dcw);
    p += sprintf(p, "\"colorbar\":%u,", s->status.colorbar);
    p += sprintf(p, "\"face_detect\":0,\"face_enroll\":0,\"face_recognize\":0");
    *p++ = '}';
    *p++ = 0;
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, json_response, strlen(json_response));
}

static esp_err_t index_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    sensor_t *s = esp_camera_sensor_get();
    if (!s)
    {
        return httpd_resp_send_500(req); // لا كاميرا
    }
    if (s->id.PID == OV3660_PID)
    {
        return httpd_resp_send(req, (const char *)index_ov3660_html_gz, index_ov3660_html_gz_len);
    }
    return httpd_resp_send(req, (const char *)index_ov2640_html_gz, index_ov2640_html_gz_len);
}

// ═══════════════════════════ إضافات «نصّار» ═══════════════════════════

// الصفحة الرئيسية = تطبيق التحكم (مضغوط gzip داخل app_page.h)
static esp_err_t app_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, (const char *)app_page_html_gz, app_page_html_gz_len);
}

// المتصفح يطلب favicon.ico مع كل صفحة؛ نردّ 204 كي لا يُغلق الخادم الاتصال بخطأ 404
static esp_err_t favicon_handler(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

// ═══ التطبيق يقود والمتصفح يشاهد ═══
// تطبيق أندرويد يرسل مفتاحه (app_key.h) في ?k=... أو في الترويسة X-Nassar-Key. بدونه يُعامَل الطلب كمشاهد:
// يرى الفيديو والبيانات والوجوه ، ويستطيع الإيقاف فقط ، ولا يغيّر شيئًا في الروبوت.
static char g_appKey[nk::KEY_CHARS + 1] = ""; // يُحسب مرة عند تشغيل الخادم (قبل أي طلب)

static bool fromApp(httpd_req_t *req, const char *qs)
{
    char v[nk::KEY_CHARS + 2];
    if (qs && qs[0] && httpd_query_key_value(qs, "k", v, sizeof(v)) == ESP_OK)
        return nk::keyMatches(g_appKey, v);
    if (httpd_req_get_hdr_value_str(req, "X-Nassar-Key", v, sizeof(v)) == ESP_OK)
        return nk::keyMatches(g_appKey, v);
    return false;
}

static esp_err_t viewOnly(httpd_req_t *req)
{
    httpd_resp_set_status(req, "403 Forbidden");
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, "view only: use the Nassar Car app", HTTPD_RESP_USE_STRLEN);
}

// بث الفيديو على المنفذ 81: GET /stream?k=<مفتاح التطبيق> (المفتاح اختياري: يضمن للتطبيق مكانًا ولو سبقته المتصفحات)
static esp_err_t stream_handler(httpd_req_t *req)
{
    char qs[64] = "";
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) != ESP_OK)
        qs[0] = 0;
    return streamHandler(req, fromApp(req, qs));
}

// واجهة الجسر: POST /api/x?s=<مؤشّر>&k=<مفتاح التطبيق>  الجسم = أوامر {...} (اختياري)
// الردّ: سطر ترويسة JSON ثم الإطارات الجديدة القادمة من الأردوينو (إطار في كل سطر). التفاصيل في bridge_core.h
#define API_BODY_MAX 256
#define API_OUT_MAX 1280
static char g_apiBody[API_BODY_MAX]; // خيط خادم المنفذ 80 واحد ، فلا تزاحم على هذه المخازن
static char g_apiOut[API_OUT_MAX];

static esp_err_t api_handler(httpd_req_t *req)
{
    uint32_t since = 0;
    char qs[96] = "";
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) == ESP_OK)
    {
        char v[16];
        if (httpd_query_key_value(qs, "s", v, sizeof(v)) == ESP_OK)
        {
            since = (uint32_t)strtoul(v, NULL, 10);
        }
    }
    else
    {
        qs[0] = 0;
    }
    const bool viewer = !fromApp(req, qs);
    size_t blen = 0;
    if (req->method == HTTP_POST && req->content_len > 0)
    {
        if (req->content_len > API_BODY_MAX)
        {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body too large");
            return ESP_FAIL; // الجسم لم يُقرأ ← يُغلق الاتصال
        }
        while (blen < req->content_len)
        {
            int r = httpd_req_recv(req, g_apiBody + blen, req->content_len - blen);
            if (r <= 0)
            {
                if (r == HTTPD_SOCK_ERR_TIMEOUT)
                {
                    httpd_resp_send_408(req);
                }
                return ESP_FAIL;
            }
            blen += (size_t)r;
        }
    }
    size_t olen = bridgeApi(g_apiBody, blen, since, g_apiOut, sizeof(g_apiOut), viewer);
    if (olen == 0)
    {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, g_apiOut, olen);
}

// جودة الفيديو بأربع درجات: GET /api/cam?q=0..3  (0 أسرع ← 3 أوضح)
// تُحوَّل الدرجة إلى أسماء ثابتة (FRAMESIZE_*) فلا تتأثر بترقيم الدقات في إصدار مكتبة الكاميرا
static const framesize_t kCamSize[4] = {FRAMESIZE_QVGA, FRAMESIZE_CIF, FRAMESIZE_VGA, FRAMESIZE_SVGA};
static const int kCamQuality[4] = {14, 12, 12, 10}; // رقم JPEG: الأصغر = جودة أعلى

static esp_err_t camq_handler(httpd_req_t *req)
{
    int q = -1;
    char qs[80] = "";
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) == ESP_OK)
    {
        char v[8];
        if (httpd_query_key_value(qs, "q", v, sizeof(v)) == ESP_OK)
        {
            q = atoi(v);
        }
    }
    else
    {
        qs[0] = 0;
    }
    if (!fromApp(req, qs)) // الجودة تغيّر الفيديو لكل المشاهدين: للتطبيق وحده
    {
        return viewOnly(req);
    }
    if (q < 0 || q > 3)
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "q must be 0..3");
    }
    sensor_t *s = esp_camera_sensor_get();
    if (!s || s->pixformat != PIXFORMAT_JPEG)
    {
        return httpd_resp_send_500(req);
    }
    s->set_framesize(s, kCamSize[q]);
    s->set_quality(s, kCamQuality[q]);
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, "ok", 2);
}

// خريطة الغرفة في وضع التجنّب: GET /api/map?r=<آخر rev>&top=<سم/ث>&clear=1 ← بيانات ثنائية (map_core.h: Mapper::write)
// خيط الخادم واحد فلا يتزاحم طلبان على ذاكرة الإرسال
static esp_err_t map_handler(httpd_req_t *req)
{
    char qs[112] = "";
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) != ESP_OK)
    {
        qs[0] = 0;
    }
    if ((strstr(qs, "clear=") || strstr(qs, "top=")) && !fromApp(req, qs)) // المسح وسرعة الحساب للتطبيق وحده ؛ القراءة للجميع
    {
        return viewOnly(req);
    }
    const uint8_t *buf = NULL;
    size_t n = mapApi(qs, &buf);
    if (!n)
    {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, (const char *)buf, n);
}

// ذكاء الوجوه: GET /api/face ← JSON (face_core.h: nf::json). كل طلب يُبقي الذكاء يعمل 3 ثوانٍ ؛ peek=1 للقراءة فقط.
// يُسجَّل فقط في لوحة فيها الذكاء (S3 مع PSRAM) ، فغيابه (404) يخبر التطبيق أن يخفي الزر.
static esp_err_t face_handler(httpd_req_t *req)
{
    char qs[32] = "";
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) != ESP_OK)
    {
        qs[0] = 0;
    }
    static const size_t CAP = 1536;
    static char *out = NULL; // خيط الخادم واحد ؛ يُحجز عند أول طلب فقط (لوحة بلا الذكاء لا تخسر شيئًا)
    if (!out && !(out = (char *)malloc(CAP)))
    {
        return httpd_resp_send_500(req);
    }
    size_t n = faceApi(qs, out, CAP);
    if (!n)
    {
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    return httpd_resp_send(req, out, n);
}

// ═══════════════════ صور العائلة: تُحفظ في ذاكرة اللوحة (LittleFS) ويديرها التطبيق ═══════════════════
//  GET  /kids/<ملف>           الملف نفسه (الصور ، وقائمة الأطفال kids.json) ؛ 404 إن لم يوجد
//  GET  /api/kids              {"ok":1,"total":..,"used":..,"files":[["k1.jpg",10643],...]}
//  POST /api/kids?put=<ملف>    الجسم = محتوى الملف (حتى 300 كيلوبايت) ؛ يُكتب في ملف مؤقت ثم يحلّ محل القديم
//  POST /api/kids?del=<ملف>    حذف
//  أسماء الملفات: حروف إنجليزية صغيرة وأرقام و _ و - فقط ، بامتداد jpg أو png أو json ، أو صوت (تسجيلات التشجيع:
//  mp3 أو m4a أو ogg أو opus أو wav) ، بلا مجلدات.
//  لا شيء من هذا يخرج إلى الإنترنت: شبكة السيارة محلية ومحمية بكلمة سر.
#include <LittleFS.h>

#define KIDS_DIR "/kids"
#define KIDS_FILE_MAX (300 * 1024)
static bool g_kidsFs = false;
static char g_kidsBuf[2048];    // خيط خادم المنفذ 80 واحد ، فلا تزاحم على هذا المخزن

static bool kidsNameOk(const char *n)
{
    size_t len = strlen(n);
    if (len < 5 || len > 28 || strstr(n, ".."))
        return false;
    for (size_t i = 0; i < len; i++)
    {
        char c = n[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return false;
    }
    const char *dot = strrchr(n, '.');
    return dot && (!strcmp(dot, ".jpg") || !strcmp(dot, ".png") || !strcmp(dot, ".json") || !strcmp(dot, ".mp3") ||
                   !strcmp(dot, ".m4a") || !strcmp(dot, ".ogg") || !strcmp(dot, ".opus") || !strcmp(dot, ".wav"));
}

static const char *kidsMime(const char *dot)
{
    static const char *const T[][2] = {{".json", "application/json"}, {".png", "image/png"}, {".mp3", "audio/mpeg"},
                                       {".m4a", "audio/mp4"}, {".ogg", "audio/ogg"}, {".opus", "audio/ogg"},
                                       {".wav", "audio/wav"}};
    for (size_t i = 0; i < sizeof(T) / sizeof(T[0]); i++)
        if (!strcmp(dot, T[i][0]))
            return T[i][1];
    return "image/jpeg";
}

static esp_err_t kids_file_handler(httpd_req_t *req)
{
    char n[32];
    size_t i = 0;
    const char *p = req->uri + 6; // بعد "/kids/"
    while (p[i] && p[i] != '?' && i < sizeof(n) - 1)
    {
        n[i] = p[i];
        i++;
    }
    n[i] = 0;
    if (!g_kidsFs || !kidsNameOk(n))
        return httpd_resp_send_404(req);
    char path[48];
    snprintf(path, sizeof(path), KIDS_DIR "/%s", n);
    File f = LittleFS.open(path, "r");
    if (!f)
        return httpd_resp_send_404(req);
    const char *dot = strrchr(n, '.');
    bool json = !strcmp(dot, ".json");
    httpd_resp_set_type(req, kidsMime(dot));
    // اسم الصورة (أو التسجيل) يتغير مع كل رفع جديد ، فيحفظه المتصفح أسبوعًا ؛ والقائمة تُقرأ من جديد دائمًا
    httpd_resp_set_hdr(req, "Cache-Control", json ? "no-store" : "max-age=604800");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    size_t r;
    while ((r = f.read((uint8_t *)g_kidsBuf, sizeof(g_kidsBuf))) > 0)
    {
        if (httpd_resp_send_chunk(req, g_kidsBuf, r) != ESP_OK)
        {
            f.close();
            return ESP_FAIL; // انقطع الاتصال
        }
    }
    f.close();
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t kids_api_handler(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "application/json");
    if (!g_kidsFs)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no storage");
    char qs[112] = "", n[32] = "";
    bool put = false, del = false;
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) == ESP_OK)
    {
        if (httpd_query_key_value(qs, "put", n, sizeof(n)) == ESP_OK)
            put = true;
        else if (httpd_query_key_value(qs, "del", n, sizeof(n)) == ESP_OK)
            del = true;
    }
    else
    {
        qs[0] = 0;
    }
    if ((put || del || req->method == HTTP_POST) && !fromApp(req, qs)) // تعديل صور العائلة للتطبيق وحده ؛ عرضها للجميع
    {
        return viewOnly(req);
    }
    if (req->method == HTTP_GET && !put && !del)
    { // القائمة والمساحة
        String out = "{\"ok\":1,\"total\":" + String((unsigned long)LittleFS.totalBytes()) +
                     ",\"used\":" + String((unsigned long)LittleFS.usedBytes()) + ",\"files\":[";
        File dir = LittleFS.open(KIDS_DIR);
        bool first = true;
        if (dir && dir.isDirectory())
        {
            for (File f = dir.openNextFile(); f; f = dir.openNextFile())
            {
                if (f.isDirectory())
                    continue;
                out += first ? "[\"" : ",[\"";
                first = false;
                out += f.name();
                out += "\",";
                out += String((unsigned long)f.size());
                out += ']';
            }
        }
        out += "]}";
        return httpd_resp_send(req, out.c_str(), out.length());
    }
    if (req->method != HTTP_POST || !kidsNameOk(n))
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad request");
    char path[48], tmp[52];
    snprintf(path, sizeof(path), KIDS_DIR "/%s", n);
    // قائمة الأطفال تُكتب بعد صورهم وقبل حذف القديمة: تغيّرها وحده يعني أن يتعلّم ذكاء الوجوه من جديد
    const bool list = !strcmp(n, "kids.json");
    if (del)
    {
        LittleFS.remove(path);
        if (list)
            faceKidsChanged();
        return httpd_resp_sendstr(req, "{\"ok\":1}");
    }
    size_t len = req->content_len;
    if (len == 0 || len > KIDS_FILE_MAX)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "size");
    if (LittleFS.totalBytes() < LittleFS.usedBytes() + len + 16384)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "storage full");
    snprintf(tmp, sizeof(tmp), KIDS_DIR "/%s.tmp", n);
    File f = LittleFS.open(tmp, "w");
    if (!f)
        return httpd_resp_send_500(req);
    size_t got = 0;
    int waits = 0;
    while (got < len)
    {
        size_t want = len - got < sizeof(g_kidsBuf) ? len - got : sizeof(g_kidsBuf);
        int r = httpd_req_recv(req, g_kidsBuf, want);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++waits < 4)
            continue;
        if (r <= 0 || f.write((const uint8_t *)g_kidsBuf, r) != (size_t)r)
        {
            f.close();
            LittleFS.remove(tmp);
            return r <= 0 ? ESP_FAIL : httpd_resp_send_500(req);
        }
        got += r;
    }
    f.close();
    LittleFS.remove(path);
    if (!LittleFS.rename(tmp, path))
    {
        LittleFS.remove(tmp);
        return httpd_resp_send_500(req);
    }
    if (list)
        faceKidsChanged();
    return httpd_resp_sendstr(req, "{\"ok\":1}");
}

void startCameraServer()
{
    nk::appKey(AP_PASSWORD, g_appKey); // قبل أي طلب
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    // ── تعديلات «نصّار» (انظر README) ──
    config.stack_size = 8192;       // الأصل 4096 ؛ المعالجات الجديدة تستخدم snprintf ونظام الملفات
    config.max_uri_handlers = 20;   // الأصل 8 ؛ المستخدم 14: صفحة الكاميرا /cam وتوابعها (4) + التطبيق وواجهته (5) + صور العائلة (3) + الخريطة (1) + الوجوه (1)
    // المقابس: في النواة 4.0 نسمح بـ 16 ، ولكل خادم 3 داخلية: 3+5 للصفحة و3+4 للفيديو = 15 (تطبيق ومتصفح معًا يحتاجان أكثر من 3)
    config.max_open_sockets = CONFIG_LWIP_MAX_SOCKETS >= 16 ? 5 : 3;
    config.lru_purge_enable = true; // إن امتلأت المقابس يُغلَق أقدم اتصال خامل بدل رفض الجديد
    config.uri_match_fn = httpd_uri_match_wildcard; // لمسار /kids/*
    g_kidsFs = LittleFS.begin(true, "/littlefs", 4, "spiffs"); // أول مرة: يهيّئ القسم فارغًا (ثوانٍ قليلة)
    if (g_kidsFs)
        LittleFS.mkdir(KIDS_DIR);
    Serial.printf("[kids] storage %s, %u of %u bytes used\n", g_kidsFs ? "ready" : "FAILED",
                  g_kidsFs ? (unsigned)LittleFS.usedBytes() : 0u, g_kidsFs ? (unsigned)LittleFS.totalBytes() : 0u);

    httpd_uri_t index_uri = {
        .uri = "/cam", // صفحة الكاميرا الأصلية للكيت: للمشاهدة (إعداداتها تُرفض دون مفتاح التطبيق)
        .method = HTTP_GET,
        .handler = index_handler,
        .user_ctx = NULL};

    httpd_uri_t status_uri = {
        .uri = "/status",
        .method = HTTP_GET,
        .handler = status_handler,
        .user_ctx = NULL};

    httpd_uri_t cmd_uri = {
        .uri = "/control",
        .method = HTTP_GET,
        .handler = cmd_handler,
        .user_ctx = NULL};

    httpd_uri_t capture_uri = {
        .uri = "/capture",
        .method = HTTP_GET,
        .handler = capture_handler,
        .user_ctx = NULL};

    httpd_uri_t app_uri = {
        .uri = "/", // تطبيق التحكم
        .method = HTTP_GET,
        .handler = app_handler,
        .user_ctx = NULL};

    httpd_uri_t api_get_uri = {
        .uri = "/api/x",
        .method = HTTP_GET,
        .handler = api_handler,
        .user_ctx = NULL};

    httpd_uri_t api_post_uri = {
        .uri = "/api/x",
        .method = HTTP_POST,
        .handler = api_handler,
        .user_ctx = NULL};

    httpd_uri_t camq_uri = {
        .uri = "/api/cam",
        .method = HTTP_GET,
        .handler = camq_handler,
        .user_ctx = NULL};

    httpd_uri_t favicon_uri = {
        .uri = "/favicon.ico",
        .method = HTTP_GET,
        .handler = favicon_handler,
        .user_ctx = NULL};

    httpd_uri_t map_uri = {
        .uri = "/api/map",
        .method = HTTP_GET,
        .handler = map_handler,
        .user_ctx = NULL};

    Serial.printf("Starting web server on port: '%d'\n", config.server_port);
    if (httpd_start(&camera_httpd, &config) == ESP_OK)
    {
        httpd_register_uri_handler(camera_httpd, &index_uri);
        httpd_register_uri_handler(camera_httpd, &cmd_uri);
        httpd_register_uri_handler(camera_httpd, &status_uri);
        httpd_register_uri_handler(camera_httpd, &capture_uri);
        httpd_register_uri_handler(camera_httpd, &app_uri);
        httpd_register_uri_handler(camera_httpd, &api_get_uri);
        httpd_register_uri_handler(camera_httpd, &api_post_uri);
        httpd_register_uri_handler(camera_httpd, &camq_uri);
        httpd_register_uri_handler(camera_httpd, &favicon_uri);
        httpd_register_uri_handler(camera_httpd, &map_uri);
        if (faceAvailable())
        {
            httpd_uri_t face_uri = {.uri = "/api/face", .method = HTTP_GET, .handler = face_handler, .user_ctx = NULL};
            httpd_register_uri_handler(camera_httpd, &face_uri);
        }
        httpd_uri_t kids_file_uri = {.uri = "/kids/*", .method = HTTP_GET, .handler = kids_file_handler, .user_ctx = NULL};
        httpd_uri_t kids_get_uri = {.uri = "/api/kids", .method = HTTP_GET, .handler = kids_api_handler, .user_ctx = NULL};
        httpd_uri_t kids_post_uri = {.uri = "/api/kids", .method = HTTP_POST, .handler = kids_api_handler, .user_ctx = NULL};
        httpd_register_uri_handler(camera_httpd, &kids_file_uri);
        httpd_register_uri_handler(camera_httpd, &kids_get_uri);
        httpd_register_uri_handler(camera_httpd, &kids_post_uri);
    }
    config.server_port += 1; // منفذ بث الفيديو
    config.ctrl_port += 1;
    config.stack_size = 4096; // لا يبثّ بنفسه: يسلّم كل مشاهد إلى خيطه (stream_glue.cpp)
    config.max_open_sockets = CONFIG_LWIP_MAX_SOCKETS >= 16 ? STREAM_MAX_VIEWERS + 1 : 2; // والزائد ليُردّ على من لا مكان له
    streamBegin();
    httpd_uri_t stream_uri = {.uri = "/stream", .method = HTTP_GET, .handler = stream_handler, .user_ctx = NULL};
    Serial.printf("Starting stream server on port: '%d'\n", config.server_port);
    if (httpd_start(&stream_httpd, &config) == ESP_OK)
        httpd_register_uri_handler(stream_httpd, &stream_uri);
}
