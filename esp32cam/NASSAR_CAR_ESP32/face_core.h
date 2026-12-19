/*
 * face_core.h — منطق «ذكاء الوجوه» الخالص (بلا كاميرا ولا نماذج): يُختبر على الحاسوب (tests/face).
 *
 *  • تتبّع الوجوه بين الإطارات: وجه في مكانه تقريبًا هو نفسه ، فلا نعيد التعرّف عليه في كل إطار
 *    (البصمة تأخذ نحو ربع ثانية لكل وجه) بل كل RECHECK_MS ، ونعرض اسمه المعروف بينهما.
 *  • قرار الاسم: أقرب طفل إن كان التشابه فوق العتبة ، مع هامش صغير لمن عُرف قبل لحظة كي لا يرتعش الاسم.
 *    والاسم المعروف لا تسحبه التفاتة واحدة: يلزم KEEP_MISSES محاولات فاشلة متتالية ، أو طفل آخر فوق العتبة.
 *  • التشابه = جيب تمام الزاوية بين بصمتين مطبّعتين (حاصل الضرب النقطي).
 *  • نص JSON لواجهة /api/face.
 */
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace nf {

constexpr int MAX_FACES = 6;            // أقصى عدد وجوه يُبلَّغ عنها في الإطار
constexpr int MAX_TRACKS = 8;
constexpr int MAX_RECOG_PER_FRAME = 2;  // أكبر وجهين أولًا ؛ البقية في الإطارات التالية
constexpr int MIN_RECOG_PX = 40;        // وجه أضيق من هذا (بنقاط الإطار) أبعد من أن يُعرف بثقة
constexpr uint32_t RECHECK_MS = 1500;   // يعاد التعرّف على الوجه المتتبَّع كل هذه المدة
constexpr uint32_t RETRY_MS = 700;      // بعد محاولة فاشلة لوجه معروف نعيد المحاولة أسرع
constexpr uint8_t KEEP_MISSES = 3;      // محاولات فاشلة متتالية قبل أن يُسحب الاسم (التفاتة الرأس لا تمحوه)
constexpr uint32_t GAP_MS = 1200;       // غاب أكثر من هذا ثم ظهر مكانه: يبقى اسمه ، ويُفحص فورًا ، ومحاولة فاشلة واحدة تسحبه
constexpr uint32_t TRACK_DROP_MS = 3000;// وجه غاب أكثر من هذا يُنسى
constexpr float MATCH_THR = 0.50f;      // عتبة Espressif لنموذج MFN
constexpr float KEEP_MARGIN = 0.08f;    // من عُرف قبل لحظة يبقى اسمه حتى (العتبة - الهامش)

constexpr int8_t KID_UNKNOWN = -1;      // وجه لا يشبه أحدًا من العائلة
constexpr int8_t KID_PENDING = -2;      // لم يُفحص بعد
constexpr int8_t KID_FAR = -3;          // أصغر من أن يُعرف (بعيد)

struct Box {
    int16_t x0, y0, x1, y1;
    int w() const { return x1 - x0; }
    int h() const { return y1 - y0; }
    int32_t area() const { return (int32_t)(w() > 0 ? w() : 0) * (h() > 0 ? h() : 0); }
};

inline float iou(const Box &a, const Box &b)
{
    const int ix0 = a.x0 > b.x0 ? a.x0 : b.x0, iy0 = a.y0 > b.y0 ? a.y0 : b.y0;
    const int ix1 = a.x1 < b.x1 ? a.x1 : b.x1, iy1 = a.y1 < b.y1 ? a.y1 : b.y1;
    if (ix1 <= ix0 || iy1 <= iy0)
        return 0.f;
    const float inter = (float)(ix1 - ix0) * (float)(iy1 - iy0);
    const float uni = (float)a.area() + (float)b.area() - inter;
    return uni > 0.f ? inter / uni : 0.f;
}

// نفس الوجه؟ تداخل كافٍ ، أو مركزان قريبان (الروبوت يتحرك فيقفز الصندوق بين إطارين)
inline bool sameFace(const Box &a, const Box &b)
{
    if (iou(a, b) >= 0.25f)
        return true;
    const int ax = (a.x0 + a.x1) / 2, ay = (a.y0 + a.y1) / 2, bx = (b.x0 + b.x1) / 2, by = (b.y0 + b.y1) / 2;
    const int dx = ax - bx, dy = ay - by;
    const int side = a.w() > b.w() ? a.w() : b.w();
    const int ratio100 = a.w() > 0 && b.w() > 0 ? (a.w() * 100) / b.w() : 0;
    return ratio100 >= 60 && ratio100 <= 166 && (int32_t)dx * dx + (int32_t)dy * dy <= (int32_t)side * side * 36 / 100;
}

// تشابه بصمتين مطبّعتين (طول كل منهما 1)
inline float similarity(const float *a, const float *b, int n)
{
    float s = 0.f;
    for (int i = 0; i < n; i++)
        s += a[i] * b[i];
    return s;
}

// الاسم النهائي من أقرب طفل (best) وتشابهه ، ومن الاسم السابق للوجه نفسه (prev)
inline int8_t decide(int8_t prev, int best, float sim)
{
    if (best < 0)
        return KID_UNKNOWN;
    if (sim >= MATCH_THR)
        return (int8_t)best;
    if (best == prev && sim >= MATCH_THR - KEEP_MARGIN)
        return prev;
    return KID_UNKNOWN;
}

struct Face {
    Box b;
    uint8_t score;  // ثقة الكشف 0..100
    int8_t kid;     // رقم الطفل ، أو KID_*
    uint8_t sim;    // التشابه 0..100 (حين عُرف)
    bool recog;     // يحتاج تعرّفًا في هذا الإطار
    int8_t track;
    uint8_t src;    // ترتيبه في نتيجة الكاشف (لنقاط ملامحه) ؛ plan() يعيد ترتيب الوجوه
};

class Tracker {
  public:
    void reset() { memset(t_, 0, sizeof(t_)); }

    // يرتّب الوجوه من الأكبر ، ويربط كل وجه بمتتبَّع ، ويضع له اسمه المعروف ويحدد من يحتاج تعرّفًا الآن.
    int plan(Face *f, int n, uint32_t now)
    {
        for (int i = 0; i < MAX_TRACKS; i++)
            if (t_[i].live && (uint32_t)(now - t_[i].seen) > TRACK_DROP_MS)
                t_[i].live = false;
        for (int i = 1; i < n; i++) // ترتيب بالإدراج: n صغير
            for (int j = i; j > 0 && f[j].b.area() > f[j - 1].b.area(); j--)
            {
                Face x = f[j];
                f[j] = f[j - 1];
                f[j - 1] = x;
            }
        bool taken[MAX_TRACKS] = {};
        int want = 0;
        for (int i = 0; i < n; i++)
        {
            int best = -1;
            float bestIou = -1.f;
            for (int k = 0; k < MAX_TRACKS; k++)
            {
                if (!t_[k].live || taken[k] || !sameFace(f[i].b, t_[k].b))
                    continue;
                const float v = iou(f[i].b, t_[k].b);
                if (v > bestIou)
                {
                    bestIou = v;
                    best = k;
                }
            }
            if (best < 0)
                best = slot_(now);
            Track &t = t_[best];
            if (!t.live)
            {
                t.live = true;
                t.kid = KID_PENDING;
                t.sim = 0;
                t.recogAt = 0;
                t.checked = false;
                t.miss = 0;
            }
            else if ((uint32_t)(now - t.seen) > GAP_MS)
            {
                t.checked = false;
                t.miss = KEEP_MISSES - 1;
            }
            taken[best] = true;
            t.b = f[i].b;
            t.seen = now;
            f[i].track = (int8_t)best;
            f[i].kid = t.kid;
            f[i].sim = t.sim;
            f[i].recog = false;
            if (f[i].b.w() < MIN_RECOG_PX)
            {
                if (t.kid == KID_PENDING)
                    f[i].kid = KID_FAR;
                continue;
            }
            if (want < MAX_RECOG_PER_FRAME && (!t.checked || (uint32_t)(now - t.recogAt) >= (t.miss ? RETRY_MS : RECHECK_MS)))
            {
                f[i].recog = true;
                want++;
            }
        }
        return want;
    }

    // نتيجة التعرّف على الوجه f (أقرب طفل best وتشابهه sim)
    void result(Face &f, int best, float sim, uint32_t now)
    {
        if (f.track < 0 || f.track >= MAX_TRACKS)
            return;
        Track &t = t_[f.track];
        const int8_t kid = decide(t.kid, best, sim);
        if (kid != KID_UNKNOWN || t.kid < 0 || ++t.miss >= KEEP_MISSES)
        {
            const float s = sim < 0.f ? 0.f : (sim > 1.f ? 1.f : sim);
            t.kid = kid;
            t.sim = (uint8_t)(s * 100.f + 0.5f);
            t.miss = 0;
        } // وإلا: يبقى الاسم وتشابهه السابق إلى المحاولة التالية
        t.recogAt = now;
        t.checked = true;
        f.kid = t.kid;
        f.sim = t.sim;
    }

  private:
    struct Track {
        Box b;
        int8_t kid;
        uint8_t sim;
        uint8_t miss; // محاولات فاشلة متتالية منذ آخر تعرّف ناجح
        bool live, checked;
        uint32_t seen, recogAt;
    };
    Track t_[MAX_TRACKS] = {};

    int slot_(uint32_t now)
    {
        int old = 0;
        for (int k = 0; k < MAX_TRACKS; k++)
        {
            if (!t_[k].live)
                return k;
            if ((uint32_t)(now - t_[k].seen) > (uint32_t)(now - t_[old].seen))
                old = k;
        }
        t_[old].live = false;
        return old;
    }
};

// معرّف الطفل كما يكتبه التطبيق ("k" + أرقام وحروف) ؛ نرفض غيره كي يبقى نص JSON سليمًا
inline bool idOk(const char *s)
{
    if (!s || !*s)
        return false;
    size_t n = 0;
    for (; s[n]; n++)
    {
        const char c = s[n];
        if (n >= 23 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    }
    return true;
}

// اسم ملف صورة داخل /kids (بلا مسارات)
inline bool fileOk(const char *s)
{
    if (!s || !*s || s[0] == '.')
        return false;
    size_t n = 0;
    for (; s[n]; n++)
    {
        const char c = s[n];
        if (n >= 47 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return false;
    }
    return true;
}

// حالة الذكاء كما تظهر للتطبيق
enum State : uint8_t { ST_OFF = 0, ST_LOAD, ST_LEARN, ST_RUN, ST_ERR };
inline const char *stateName(uint8_t s)
{
    static const char *const k[] = {"off", "load", "learn", "run", "err"};
    return s <= ST_ERR ? k[s] : "err";
}

struct Snapshot {
    uint8_t state;
    uint16_t w, h;     // أبعاد الإطار الذي تنتمي إليه الصناديق
    uint32_t seq;      // رقم النتيجة (يزيد مع كل إطار مُعالَج)
    uint32_t age;      // عمر الإطار بالمللي ثانية
    uint16_t msDecode, msDetect, msRecog;
    int n;
    Face f[MAX_FACES];
};

// يكتب JSON في out ؛ يعيد الطول (0 إن لم يتسع). kidIds/kidSt: أطفال العائلة بالترتيب نفسه لأرقام f[].kid
//  {"v":1,"st":"run","w":800,"h":600,"seq":7,"age":180,"ms":[40,38,250],
//   "faces":[[x0,y0,x1,y1,score,"kid",sim],...],"kids":[["k1",1],["k2",0]]}
//  kid: معرّف الطفل ، أو "?" غير معروف ، أو "" لم يُفحص / بعيد. حالة الطفل: 1 تعلّم وجهه ، 0 لا وجه في صورته ، -1 تعذّر فتحها
__attribute__((format(printf, 4, 5))) inline void jput(char *out, size_t cap, size_t &p, const char *fmt, ...)
{
    if (p >= cap)
        return;
    va_list ap;
    va_start(ap, fmt);
    const int r = vsnprintf(out + p, cap - p, fmt, ap);
    va_end(ap);
    p = r < 0 ? cap : p + (size_t)r;
}

inline size_t json(char *out, size_t cap, const Snapshot &s, const char *const *kidIds, const int8_t *kidSt, int nk)
{
    size_t p = 0;
#define put(...) jput(out, cap, p, __VA_ARGS__)
    put("{\"v\":1,\"st\":\"%s\",\"w\":%u,\"h\":%u,\"seq\":%lu,\"age\":%lu,\"ms\":[%u,%u,%u],\"faces\":[", stateName(s.state),
        (unsigned)s.w, (unsigned)s.h, (unsigned long)s.seq, (unsigned long)s.age, (unsigned)s.msDecode,
        (unsigned)s.msDetect, (unsigned)s.msRecog);
    for (int i = 0; i < s.n && i < MAX_FACES; i++)
    {
        const Face &f = s.f[i];
        const char *id = f.kid >= 0 && f.kid < nk ? kidIds[f.kid] : (f.kid == KID_UNKNOWN ? "?" : "");
        put("%s[%d,%d,%d,%d,%u,\"%s\",%u]", i ? "," : "", f.b.x0, f.b.y0, f.b.x1, f.b.y1, (unsigned)f.score, id,
            (unsigned)(id[0] ? f.sim : 0)); // بلا اسم (ينتظر ، بعيد ، أو رقم طفل لم يعد في القائمة) ⇒ لا تشابه
    }
    put("],\"kids\":[");
    for (int i = 0; i < nk; i++)
        put("%s[\"%s\",%d]", i ? "," : "", kidIds[i], (int)kidSt[i]);
    put("]}");
#undef put
    if (p >= cap)
    {
        if (cap)
            out[0] = 0;
        return 0;
    }
    return p;
}

} // namespace nf
