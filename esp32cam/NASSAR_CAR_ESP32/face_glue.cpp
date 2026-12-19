// face_glue.cpp — «ذكاء الوجوه» على لوحة ESP32-S3 (انظر face_glue.h)
//
// النماذج من Espressif (رخصة MIT ، في lib/): كاشف الوجوه MSR+MNP ، وبصمة الوجه MFN للتعرّف ، تعمل بمكتبة ESP-DL
// المبنية من مصدرها في lib/esp-dl (نسخة النواة مختصرة بلا ما تحتاجه النماذج). السكربت scripts/pio_face_models.py يحزمها ويعرّف مساراتها ،
// وهنا تُضمّ إلى البرنامج نفسه في الفلاش (فلا تحتاج رفع ملفات منفصلة).
//
// خيط واحد للذكاء على النواة 1 بأقل أولوية: البث والجسر مع الأردوينو وخادم الويب أولى منه دائمًا.
//   1) أول تشغيل: تحميل النماذج (الأوزان تُنسخ إلى PSRAM).
//   2) التعلّم: لكل طفل في /kids/kids.json تُقرأ صورته ويُكشف وجهه وتُحسب بصمته ، وبصمة ثانية من الصورة معكوسة.
//      إن لم يُكشف الوجه (صورة مقرّبة جدًا) يُعاد الكشف بعد إحاطة الصورة بإطار رمادي.
//   3) لكل إطار من البث: فك JPEG ← كشف الوجوه ← تتبّعها ← بصمة الوجوه الجديدة فقط ← أقرب طفل.
#include "face_glue.h"

#if defined(NASSAR_FACE_AI) && NASSAR_FACE_AI

#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <new>
#include <vector>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "dl_image_jpeg.hpp"
#include "human_face_detect.hpp"
#include "human_face_recognition.hpp"
#include "face_core.h"

// النموذجان مضمومان إلى rodata (الفلاش) بمحاذاة 16 بايت ، بالأسماء التي يقرؤها كود Espressif
asm(".section .rodata.embedded\n"
    ".balign 16\n"
    ".global _binary_human_face_detect_espdl_start\n"
    "_binary_human_face_detect_espdl_start:\n"
    ".incbin \"" NASSAR_FACE_DET_PACK "\"\n"
    ".balign 16\n"
    ".global _binary_human_face_feat_espdl_start\n"
    "_binary_human_face_feat_espdl_start:\n"
    ".incbin \"" NASSAR_FACE_FEAT_PACK "\"\n"
    ".previous\n");

namespace {

constexpr uint32_t ACTIVE_MS = 3000;       // يعمل ما دام التطبيق يسأل خلال هذه المدة
constexpr uint32_t FRAME_GAP_MS = 80;      // أقل فاصل بين إطارين يأخذهما من البث
constexpr size_t JPEG_MAX = 400 * 1024;
constexpr int KIDS_MAX = 12;
constexpr size_t KIDS_JSON_MAX = 64 * 1024;
constexpr size_t PHOTO_MAX = 320 * 1024;
constexpr uint32_t STACK_BYTES = 16 * 1024;
constexpr uint32_t RETRY_MS = 10000;       // بعد فشل تحميل النماذج
constexpr uint32_t UNLOAD_MS = 30000;      // بلا طلبات هذه المدة: نحرّر النماذج (نحو 75KB من الذاكرة الداخلية و2.5MB من PSRAM)
                                           // ، وبصمات الأطفال تبقى فلا يعاد التعلّم عند التشغيل التالي (تحميل نحو ثانية)
const char *const KIDS_DIR = "/littlefs/kids/";

struct Kid {
    char id[24];
    int8_t st;      // 1 تعلّم وجهه ، 0 لا وجه في صورته ، -1 تعذّر فتح الصورة
    uint8_t nfeat;
    float *feat[2]; // بصمة الصورة ، وبصمة الصورة معكوسة (PSRAM)
};

SemaphoreHandle_t g_lock = nullptr;        // يحمي g_snap و g_kids بين خيط الذكاء وخادم الويب
TaskHandle_t volatile g_task = nullptr;
volatile uint32_t g_poll = 0;              // آخر سؤال من التطبيق
volatile uint32_t g_take = 0;              // آخر إطار أُخذ من البث
volatile bool g_kidsDirty = true;
volatile uint8_t g_state = nf::ST_OFF;
uint8_t g_slot = 0;                        // 0 فارغ ، 1 يُملأ (خيط البث) ، 2 جاهز / يعالَج (خيط الذكاء)

uint8_t *g_jpg = nullptr;                  // نسخة الإطار (PSRAM)
size_t g_jpgCap = 0, g_jpgLen = 0;
uint32_t g_jpgAt = 0;

nf::Snapshot g_snap = {};                  // آخر نتيجة
uint32_t g_snapAt = 0;                     // وقت التقاط إطارها
Kid g_kids[KIDS_MAX] = {};
int g_nKids = 0;

HumanFaceDetect *g_det = nullptr;
HumanFaceFeat *g_feat = nullptr;
int g_featLen = 0;
nf::Tracker g_trk;
bool g_stackLogged = false;

inline uint32_t since(uint32_t t) { return millis() - t; }

void *psAlloc(size_t n) { return heap_caps_aligned_alloc(16, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }

bool readFile(const char *path, uint8_t **buf, size_t *len, size_t max)
{
    *buf = nullptr;
    *len = 0;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    bool ok = false;
    if (fseek(f, 0, SEEK_END) == 0)
    {
        const long n = ftell(f);
        if (n > 0 && (size_t)n <= max && fseek(f, 0, SEEK_SET) == 0)
        {
            uint8_t *b = (uint8_t *)psAlloc((size_t)n + 1);
            if (b && fread(b, 1, (size_t)n, f) == (size_t)n)
            {
                b[n] = 0;
                *buf = b;
                *len = (size_t)n;
                ok = true;
            }
            else
                heap_caps_free(b);
        }
    }
    fclose(f);
    return ok;
}

// بصمة أكبر وجه في الصورة (مطبّعة) ؛ false إن لم يُكشف وجه
bool featureOf(const dl::image::img_t &img, float *out)
{
    std::list<dl::detect::result_t> &res = g_det->run(img);
    const dl::detect::result_t *best = nullptr;
    for (const auto &r : res)
        if (r.keypoint.size() >= 10 && (!best || r.box_area() > best->box_area()))
            best = &r;
    if (!best)
        return false;
    dl::TensorBase *t = g_feat->run(img, best->keypoint);
    if (!t || t->get_dtype() != dl::DATA_TYPE_FLOAT || t->get_size() != g_featLen)
        return false;
    memcpy(out, t->get_element_ptr<float>(), (size_t)g_featLen * sizeof(float));
    return true;
}

// الصورة في وسط لوحة رمادية أكبر منها بنسبة pct% (يصغر الوجه نسبيًا فيلتقطه الكاشف)
dl::image::img_t padded(const dl::image::img_t &src, int pct)
{
    dl::image::img_t p = src;
    p.width = (uint16_t)(((src.width * pct) / 100 + 1) & ~1);
    p.height = (uint16_t)(((src.height * pct) / 100 + 1) & ~1);
    p.data = psAlloc(p.bytes());
    if (!p.data)
        return p;
    memset(p.data, 114, p.bytes());
    const int ox = (p.width - src.width) / 2, oy = (p.height - src.height) / 2;
    for (int y = 0; y < src.height; y++)
        memcpy((uint8_t *)p.data + ((size_t)(y + oy) * p.width + ox) * 3, (const uint8_t *)src.data + (size_t)y * src.width * 3,
               (size_t)src.width * 3);
    return p;
}

void mirror(dl::image::img_t &img)
{
    uint8_t *row = (uint8_t *)img.data;
    for (int y = 0; y < img.height; y++, row += (size_t)img.width * 3)
        for (int a = 0, b = img.width - 1; a < b; a++, b--)
            for (int c = 0; c < 3; c++)
            {
                const uint8_t t = row[a * 3 + c];
                row[a * 3 + c] = row[b * 3 + c];
                row[b * 3 + c] = t;
            }
}

bool featureOfPhoto(const dl::image::img_t &img, float *out)
{
    if (featureOf(img, out))
        return true;
    static const int grow[] = {160, 220};
    for (int g : grow)
    {
        dl::image::img_t p = padded(img, g);
        if (!p.data)
            return false;
        const bool ok = featureOf(p, out);
        heap_caps_free(p.data);
        if (ok)
            return true;
        vTaskDelay(1);
    }
    return false;
}

int8_t learnKid(const char *file, Kid &k)
{
    char path[96];
    snprintf(path, sizeof(path), "%s%s", KIDS_DIR, file);
    uint8_t *buf = nullptr;
    size_t len = 0;
    if (!readFile(path, &buf, &len, PHOTO_MAX))
        return -1;
    dl::image::jpeg_img_t j = {buf, len};
    dl::image::img_t img = dl::image::sw_decode_jpeg(j, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
    heap_caps_free(buf);
    if (!img.data)
        return -1;
    for (int pass = 0; pass < 2; pass++)
    {
        if (pass)
            mirror(img);
        float *f = (float *)psAlloc((size_t)g_featLen * sizeof(float));
        if (f && featureOfPhoto(img, f))
            k.feat[k.nfeat++] = f;
        else
            heap_caps_free(f);
        vTaskDelay(1);
    }
    heap_caps_free(img.data);
    return k.nfeat ? 1 : 0;
}

void freeKids(Kid *k, int n)
{
    for (int i = 0; i < n; i++)
        for (int j = 0; j < k[i].nfeat; j++)
            heap_caps_free(k[i].feat[j]);
}

void learn()
{
    const uint32_t t0 = millis();
    static Kid fresh[KIDS_MAX];
    memset(fresh, 0, sizeof(fresh));
    int n = 0;
    uint8_t *js = nullptr;
    size_t jl = 0;
    char path[64];
    snprintf(path, sizeof(path), "%skids.json", KIDS_DIR);
    if (readFile(path, &js, &jl, KIDS_JSON_MAX))
    {
        cJSON *root = cJSON_ParseWithLength((const char *)js, jl);
        const cJSON *arr = root ? cJSON_GetObjectItemCaseSensitive(root, "kids") : nullptr;
        const cJSON *it = nullptr;
        cJSON_ArrayForEach(it, arr)
        {
            if (n >= KIDS_MAX)
                break;
            const cJSON *id = cJSON_GetObjectItemCaseSensitive(it, "id");
            const cJSON *img = cJSON_GetObjectItemCaseSensitive(it, "img");
            if (!cJSON_IsString(id) || !cJSON_IsString(img) || !nf::idOk(id->valuestring) || !nf::fileOk(img->valuestring))
                continue;
            Kid &k = fresh[n++];
            strlcpy(k.id, id->valuestring, sizeof(k.id));
            k.st = learnKid(img->valuestring, k);
            Serial.printf("[face] learned %s: %s\n", k.id, k.st > 0 ? "ok" : (k.st == 0 ? "no face in photo" : "photo unreadable"));
        }
        cJSON_Delete(root);
    }
    heap_caps_free(js);

    static Kid old[KIDS_MAX];
    xSemaphoreTake(g_lock, portMAX_DELAY);
    memcpy(old, g_kids, sizeof(old));
    const int oldN = g_nKids;
    memcpy(g_kids, fresh, sizeof(fresh));
    g_nKids = n;
    g_snap.n = 0; // أرقام الأطفال في النتيجة القديمة لم تعد صالحة
    xSemaphoreGive(g_lock);
    freeKids(old, oldN);
    g_trk.reset();
    Serial.printf("[face] %d kids in %u ms, free psram %u\n", n, (unsigned)since(t0),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

bool load()
{
    const uint32_t t0 = millis();
    const size_t ps0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    g_det = new (std::nothrow) HumanFaceDetect(HumanFaceDetect::MSRMNP_S8_V1, false);
    g_feat = new (std::nothrow) HumanFaceFeat(HumanFaceFeat::MFN_S8_V1, false);
    if (!g_det || !g_feat)
    {
        delete g_det;
        delete g_feat;
        g_det = nullptr;
        g_feat = nullptr;
        return false;
    }
    g_featLen = g_feat->get_feat_len();
    Serial.printf("[face] models ready in %u ms, feature %d, psram used %u\n", (unsigned)since(t0), g_featLen,
                  (unsigned)(ps0 - heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
    return g_featLen > 0;
}

// النماذج لا يستعملها إلا هذا الخيط (التعلّم والإطارات) ، فتحريرها هنا آمن
void unload()
{
    delete g_det;
    delete g_feat;
    g_det = nullptr;
    g_feat = nullptr;
    Serial.printf("[face] models unloaded (idle), free heap %u, free psram %u\n", (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

void frame()
{
    const uint32_t t0 = millis();
    dl::image::jpeg_img_t j = {g_jpg, g_jpgLen};
    dl::image::img_t img = dl::image::sw_decode_jpeg(j, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
    if (!img.data)
        return;
    const uint32_t t1 = millis();
    std::list<dl::detect::result_t> &res = g_det->run(img);
    const uint32_t t2 = millis();

    nf::Face f[nf::MAX_FACES];
    std::vector<int> kp[nf::MAX_FACES];
    int n = 0;
    for (const auto &r : res) // مرتّبة بالثقة من الكاشف
    {
        if (n >= nf::MAX_FACES)
            break;
        if (r.box.size() < 4)
            continue;
        nf::Face &x = f[n];
        x.b = {(int16_t)constrain(r.box[0], 0, img.width - 1), (int16_t)constrain(r.box[1], 0, img.height - 1),
               (int16_t)constrain(r.box[2], 0, img.width - 1), (int16_t)constrain(r.box[3], 0, img.height - 1)};
        x.score = (uint8_t)constrain((int)(r.score * 100.f + 0.5f), 0, 100);
        x.kid = nf::KID_PENDING;
        x.sim = 0;
        x.recog = false;
        x.track = -1;
        x.src = (uint8_t)n;
        kp[n] = r.keypoint;
        n++;
    }
    g_trk.plan(f, n, t2);
    for (int i = 0; i < n; i++)
    {
        if (!f[i].recog || kp[f[i].src].size() < 10)
            continue;
        dl::TensorBase *t = g_feat->run(img, kp[f[i].src]);
        if (!t || t->get_dtype() != dl::DATA_TYPE_FLOAT || t->get_size() != g_featLen)
            continue;
        const float *v = t->get_element_ptr<float>();
        int best = -1;
        float bestSim = -1.f;
        for (int k = 0; k < g_nKids; k++) // g_kids لا يغيّرها إلا هذا الخيط
            for (int s = 0; s < g_kids[k].nfeat; s++)
            {
                const float sim = nf::similarity(v, g_kids[k].feat[s], g_featLen);
                if (sim > bestSim)
                {
                    bestSim = sim;
                    best = k;
                }
            }
        g_trk.result(f[i], best, bestSim, millis());
        // للضبط على الروبوت: أقرب طفل ودرجة التشابه (مرة لكل وجه كل RECHECK_MS على الأكثر)
        Serial.printf("[face] match: closest %s %.2f (needs %.2f) -> %s\n", best >= 0 ? g_kids[best].id : "-",
                      (double)bestSim, (double)nf::MATCH_THR,
                      f[i].kid >= 0 ? g_kids[f[i].kid].id : "?");
    }
    const uint32_t t3 = millis();
    heap_caps_free(img.data);

    xSemaphoreTake(g_lock, portMAX_DELAY);
    g_snap.w = img.width;
    g_snap.h = img.height;
    g_snap.seq++;
    g_snap.msDecode = (uint16_t)(t1 - t0);
    g_snap.msDetect = (uint16_t)(t2 - t1);
    g_snap.msRecog = (uint16_t)(t3 - t2);
    g_snap.n = n;
    memcpy(g_snap.f, f, sizeof(f));
    g_snapAt = g_jpgAt;
    xSemaphoreGive(g_lock);

    if (!g_stackLogged && g_snap.seq >= 20)
    {
        g_stackLogged = true;
        Serial.printf("[face] running: decode %u ms, detect %u ms, recognize %u ms; stack left %u bytes\n",
                      (unsigned)(t1 - t0), (unsigned)(t2 - t1), (unsigned)(t3 - t2),
                      (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    }
}

void setState(uint8_t s) { g_state = s; }

// يحرّر مكان الإطار إن كان فيه إطار جاهز فقط (2 ← 0). إن كان خيط البث يملؤه الآن (1) فلا نلمسه ،
// وإلا أخذه بث ثانٍ في الوقت نفسه فكتب الاثنان في المخزن معًا.
void dropFrame()
{
    uint8_t ready = 2;
    __atomic_compare_exchange_n(&g_slot, &ready, 0, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
}

void worker(void *)
{
    uint32_t failedAt = 0;
    bool failed = false;
    for (;;)
    {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(400));
        if (since(g_poll) > ACTIVE_MS)
        {
            if (g_state != nf::ST_OFF)
            {
                setState(nf::ST_OFF);
                g_trk.reset();
                xSemaphoreTake(g_lock, portMAX_DELAY);
                g_snap.n = 0;
                xSemaphoreGive(g_lock);
            }
            dropFrame();
            if (g_det && since(g_poll) > UNLOAD_MS)
                unload();
            continue;
        }
        if (!g_det)
        {
            if (failed && since(failedAt) < RETRY_MS)
                continue;
            setState(nf::ST_LOAD);
            if (!load())
            {
                failed = true;
                failedAt = millis();
                setState(nf::ST_ERR);
                Serial.println("[face] could not load the face models (not enough PSRAM?)");
                continue;
            }
            failed = false;
        }
        if (g_kidsDirty)
        {
            g_kidsDirty = false;
            setState(nf::ST_LEARN);
            learn();
            dropFrame(); // إطار انتظر أثناء التعلّم صار قديمًا
            continue;
        }
        setState(nf::ST_RUN);
        if (__atomic_load_n(&g_slot, __ATOMIC_ACQUIRE) == 2)
        {
            frame();
            __atomic_store_n(&g_slot, 0, __ATOMIC_RELEASE);
        }
    }
}

bool start()
{
    if (g_task)
        return true;
    if (!psramFound())
        return false;
    if (!g_lock)
        g_lock = xSemaphoreCreateMutex();
    if (!g_lock)
        return false;
    TaskHandle_t h = nullptr;
    if (xTaskCreatePinnedToCore(worker, "face", STACK_BYTES, nullptr, 1, &h, 1) != pdPASS)
        return false;
    g_task = h;
    return true;
}

} // namespace

bool faceAvailable() { return psramFound(); }

void faceOfferJpeg(const uint8_t *jpg, size_t len, uint16_t w, uint16_t h)
{
    TaskHandle_t t = g_task;
    if (!t || g_state != nf::ST_RUN || !len || len > JPEG_MAX || since(g_poll) > ACTIVE_MS || since(g_take) < FRAME_GAP_MS)
        return;
    uint8_t expect = 0;
    if (!__atomic_compare_exchange_n(&g_slot, &expect, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return; // الخيط مشغول بإطار ، أو بث آخر يملأ المكان الآن
    if (len > g_jpgCap)
    {
        heap_caps_free(g_jpg);
        g_jpgCap = 0;
        g_jpg = (uint8_t *)psAlloc(len + 16 * 1024);
        if (!g_jpg)
        {
            __atomic_store_n(&g_slot, 0, __ATOMIC_RELEASE);
            return;
        }
        g_jpgCap = len + 16 * 1024;
    }
    memcpy(g_jpg, jpg, len);
    g_jpgLen = len;
    (void)w; // الأبعاد الحقيقية تأتي من فك JPEG نفسه
    (void)h;
    g_jpgAt = millis();
    g_take = g_jpgAt;
    __atomic_store_n(&g_slot, 2, __ATOMIC_RELEASE);
    xTaskNotifyGive(t);
}

size_t faceApi(const char *query, char *out, size_t cap)
{
    const bool peek = query && strstr(query, "peek=1");
    if (!peek)
    {
        if (!start())
        {
            nf::Snapshot s = {};
            s.state = nf::ST_ERR;
            return nf::json(out, cap, s, nullptr, nullptr, 0);
        }
        g_poll = millis();
        xTaskNotifyGive(g_task);
    }
    if (!g_lock)
    {
        nf::Snapshot s = {};
        return nf::json(out, cap, s, nullptr, nullptr, 0);
    }
    static const char *ids[KIDS_MAX];
    static int8_t st[KIDS_MAX];
    xSemaphoreTake(g_lock, portMAX_DELAY);
    nf::Snapshot s = g_snap;
    s.state = g_state;
    s.age = s.seq ? since(g_snapAt) : 0;
    if (s.state != nf::ST_RUN)
        s.n = 0;
    const int nk = g_nKids;
    for (int i = 0; i < nk; i++)
    {
        ids[i] = g_kids[i].id;
        st[i] = g_kids[i].st;
    }
    const size_t n = nf::json(out, cap, s, ids, st, nk); // داخل القفل: المعرّفات تشير إلى g_kids
    xSemaphoreGive(g_lock);
    return n;
}

void faceKidsChanged()
{
    g_kidsDirty = true;
    TaskHandle_t t = g_task;
    if (t)
        xTaskNotifyGive(t);
}

#else // بلا ذكاء الوجوه (لوحة ESP32 القديمة ، أو Arduino IDE)

bool faceAvailable() { return false; }
void faceOfferJpeg(const uint8_t *, size_t, uint16_t, uint16_t) {}
size_t faceApi(const char *, char *out, size_t cap)
{
    if (cap)
        out[0] = 0;
    return 0;
}
void faceKidsChanged() {}

#endif
