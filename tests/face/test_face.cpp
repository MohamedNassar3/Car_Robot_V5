// اختبارات وحدة لمنطق «ذكاء الوجوه» (face_core.h ، الملف نفسه الذي يُرفع إلى ESP32) — تُشغَّل على الكمبيوتر:  ./run.sh
// النماذج نفسها (الكشف والبصمة) لا تُختبر هنا: تعمل على اللوحة فقط. هنا: التتبّع بين الإطارات ، وقرار الاسم ،
// والتشابه ، وفحص المعرّفات وأسماء الملفات ، ونص JSON لواجهة /api/face.
#include "face_core.h"
#include <math.h>
#include <stdio.h>
#include <string>

using namespace nf;

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define SECTION(n) printf("[%s]\n", n)

static Face face(int x0, int y0, int x1, int y1, int score = 90)
{
    Face f = {};
    f.b = {(int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1};
    f.score = (uint8_t)score;
    f.kid = KID_PENDING;
    f.track = -1;
    return f;
}

static void test_geometry()
{
    SECTION("iou / sameFace");
    Box a = {0, 0, 100, 100}, b = {50, 0, 150, 100}, c = {200, 200, 260, 260};
    CHECK(fabsf(iou(a, a) - 1.f) < 1e-6f);
    CHECK(fabsf(iou(a, b) - 1.f / 3.f) < 1e-4f);
    CHECK(iou(a, c) == 0.f);
    CHECK(sameFace(a, b));
    CHECK(!sameFace(a, c));
    // قفزة بين إطارين (الروبوت يتحرك): تداخل قليل لكن المركز قريب والحجم نفسه
    Box d = {0, 0, 100, 100}, e = {45, 10, 145, 110};
    CHECK(iou(d, e) < 0.4f);
    CHECK(sameFace(d, e));
    // المركز نفسه لكن الحجم مختلف جدًا: وجهان مختلفان (طفل قريب ووجه بعيد خلفه)
    Box f = {40, 40, 60, 60};
    CHECK(!sameFace(d, f));
    // صندوق فارغ لا يقسم على صفر
    Box z = {10, 10, 10, 10};
    CHECK(iou(z, z) == 0.f);
    CHECK(!sameFace(z, z));
}

static void test_similarity_decide()
{
    SECTION("similarity / decide");
    const float u[4] = {0.5f, 0.5f, 0.5f, 0.5f}, v[4] = {0.5f, 0.5f, 0.5f, 0.5f}, w[4] = {0.5f, -0.5f, 0.5f, -0.5f};
    CHECK(fabsf(similarity(u, v, 4) - 1.f) < 1e-6f);
    CHECK(fabsf(similarity(u, w, 4)) < 1e-6f);
    CHECK(decide(KID_PENDING, 2, 0.71f) == 2);
    CHECK(decide(KID_PENDING, 2, 0.49f) == KID_UNKNOWN);
    CHECK(decide(2, 2, 0.45f) == 2);           // عُرف قبل لحظة: يبقى اسمه فوق (العتبة - الهامش)
    CHECK(decide(2, 2, 0.41f) == KID_UNKNOWN); // تحت الهامش
    CHECK(decide(1, 2, 0.45f) == KID_UNKNOWN); // طفل آخر قريب من العتبة: لا نخمّن
    CHECK(decide(KID_UNKNOWN, -1, 0.9f) == KID_UNKNOWN); // لا أطفال في العائلة
    CHECK(decide(KID_PENDING, 0, MATCH_THR) == 0);
}

static void test_tracker()
{
    SECTION("tracker");
    Tracker t;
    t.reset();
    uint32_t now = 1000;

    // إطار 1: وجهان ، الأكبر أولًا ، كلاهما يحتاج تعرّفًا
    Face f[MAX_FACES] = {face(300, 100, 360, 160), face(50, 50, 200, 200)};
    f[0].src = 0;
    f[1].src = 1;
    int want = t.plan(f, 2, now);
    CHECK(want == 2);
    CHECK(f[0].b.x0 == 50 && f[0].src == 1); // رُتّبت بالمساحة ، وبقي رقمها الأصلي
    CHECK(f[0].recog && f[1].recog);
    CHECK(f[0].kid == KID_PENDING);
    t.result(f[0], 1, 0.8f, now);
    t.result(f[1], 0, 0.2f, now);
    CHECK(f[0].kid == 1 && f[0].sim == 80);
    CHECK(f[1].kid == KID_UNKNOWN && f[1].sim == 20);

    // إطار 2 بعد 200 مللي ثانية: تحرّكا قليلًا ، لا تعرّف جديد ، الأسماء محفوظة
    now += 200;
    Face g[MAX_FACES] = {face(60, 55, 210, 205), face(305, 100, 365, 160)};
    want = t.plan(g, 2, now);
    CHECK(want == 0);
    CHECK(g[0].kid == 1 && g[0].sim == 80);
    CHECK(g[1].kid == KID_UNKNOWN);
    CHECK(!g[0].recog && !g[1].recog);

    // والوجه ظاهر في كل إطار: قبل RECHECK_MS من آخر تعرّف لا شيء ، وبعده يعاد التعرّف
    // (بلا إطارات أكثر من TRACK_DROP_MS يُنسى الوجه: انظر أسفل)
    const uint32_t recogAt = now - 200;
    for (uint32_t at = now + 300; at < recogAt + RECHECK_MS; at += 300)
    {
        now = at;
        Face g2[MAX_FACES] = {face(61, 55, 211, 205)};
        want = t.plan(g2, 1, now);
        CHECK(want == 0 && g2[0].kid == 1);
    }
    now = recogAt + RECHECK_MS;
    Face h[MAX_FACES] = {face(62, 55, 212, 205)};
    want = t.plan(h, 1, now);
    CHECK(want == 1 && h[0].recog && h[0].kid == 1);
    t.result(h[0], 1, 0.46f, now); // تحت العتبة بقليل لكنه هو نفسه: يبقى اسمه
    CHECK(h[0].kid == 1);

    // غاب الوجه أكثر من TRACK_DROP_MS: يُنسى ، وظهوره من جديد يعني تعرّفًا جديدًا
    now += TRACK_DROP_MS + 100;
    Face k[MAX_FACES] = {face(62, 55, 212, 205)};
    want = t.plan(k, 1, now);
    CHECK(want == 1 && k[0].kid == KID_PENDING);

    // وجه صغير (بعيد): لا يُفحص ، ويظهر «بعيد» إن لم يُعرف بعد
    t.reset();
    Face s[MAX_FACES] = {face(10, 10, 10 + MIN_RECOG_PX - 1, 50)};
    want = t.plan(s, 1, now);
    CHECK(want == 0 && !s[0].recog && s[0].kid == KID_FAR);

    // ستة وجوه: اثنان فقط يُفحصان في الإطار ، والباقي في الإطار التالي
    t.reset();
    Face m[MAX_FACES];
    for (int i = 0; i < MAX_FACES; i++)
        m[i] = face(i * 100, 0, i * 100 + 60 + i * 5, 60 + i * 5);
    want = t.plan(m, MAX_FACES, now);
    CHECK(want == MAX_RECOG_PER_FRAME);
    CHECK(m[0].recog && m[1].recog && !m[2].recog);
    CHECK(m[0].b.w() >= m[1].b.w() && m[1].b.w() >= m[2].b.w()); // الأكبر أولًا
    for (int i = 0; i < MAX_FACES; i++)
        if (m[i].recog)
            t.result(m[i], -1, 0.f, now);
    now += 100;
    Face m2[MAX_FACES];
    for (int i = 0; i < MAX_FACES; i++)
        m2[i] = face(i * 100, 0, i * 100 + 60 + i * 5, 60 + i * 5);
    want = t.plan(m2, MAX_FACES, now);
    CHECK(want == MAX_RECOG_PER_FRAME);
    CHECK(!m2[0].recog && !m2[1].recog && m2[2].recog && m2[3].recog);

    // أكثر من MAX_TRACKS وجهًا عبر الزمن: يُعاد استعمال أقدم متتبَّع بلا تجاوز للحدود
    t.reset();
    for (int i = 0; i < 3 * MAX_TRACKS; i++)
    {
        Face one[MAX_FACES] = {face(i * 300, 0, i * 300 + 80, 80)};
        t.plan(one, 1, now + i);
        CHECK(one[0].track >= 0 && one[0].track < MAX_TRACKS);
    }

    // نتيجة بمتتبَّع غير صالح لا تكسر شيئًا ، والتشابه يُحصر في 0..100
    Face bad = face(0, 0, 50, 50);
    bad.track = -1;
    t.result(bad, 0, 0.9f, now);
    CHECK(bad.kid == KID_PENDING);
    Face one[MAX_FACES] = {face(0, 0, 80, 80)};
    t.plan(one, 1, now + 1000);
    t.result(one[0], 0, 1.7f, now);
    CHECK(one[0].sim == 100);
    Face two[MAX_FACES] = {face(500, 0, 580, 80)};
    t.plan(two, 1, now + 1000);
    t.result(two[0], 0, -0.3f, now);
    CHECK(two[0].sim == 0 && two[0].kid == KID_UNKNOWN);
}

// الاسم المعروف لا يختفي من محاولة فاشلة واحدة (التفاتة ، حركة) ، ولا يبقى على وجه غيره
static void test_name_stays()
{
    SECTION("name stays");
    Tracker t;
    t.reset();
    uint32_t now = 1000;
    // الوجه غائب dt ثم يظهر مكانه
    auto gap = [&](uint32_t dt, int best, float sim, bool expectRecog) {
        now += dt;
        Face f[MAX_FACES] = {face(60, 50, 210, 200)};
        const int want = t.plan(f, 1, now);
        CHECK((want == 1) == expectRecog && f[0].recog == expectRecog);
        if (f[0].recog)
            t.result(f[0], best, sim, now);
        return f[0];
    };
    // الوجه ظاهر طوال dt (إطار كل 200ms كما في الكاميرا) ولا يُفحص قبل نهايتها
    auto step = [&](uint32_t dt, int best, float sim, bool expectRecog) {
        for (; dt > 200; dt -= 200)
            gap(200, best, sim, false);
        return gap(dt, best, sim, expectRecog);
    };
    CHECK(step(0, 1, 0.70f, true).kid == 1);
    // محاولتان فاشلتان: الاسم وتشابهه باقيان ، والمحاولة التالية أسرع من المعتاد
    Face a = step(RECHECK_MS, 1, 0.20f, true);
    CHECK(a.kid == 1 && a.sim == 70);
    CHECK(step(RETRY_MS - 100, 1, 0.20f, false).kid == 1);
    CHECK(step(100, 1, 0.20f, true).kid == 1);
    // نجاح واحد يبدأ العدّ من جديد ، ويعود الفاصل المعتاد
    a = step(RETRY_MS, 1, 0.66f, true);
    CHECK(a.kid == 1 && a.sim == 66);
    CHECK(step(RETRY_MS, 1, 0.2f, false).kid == 1);
    CHECK(step(RECHECK_MS - RETRY_MS, 0, 0.2f, true).kid == 1);
    CHECK(step(RETRY_MS, -1, 0.f, true).kid == 1);
    a = step(RETRY_MS, 0, 0.30f, true); // الثالثة على التوالي: يُسحب الاسم
    CHECK(a.kid == KID_UNKNOWN && a.sim == 30);
    CHECK(step(RETRY_MS, 0, 0.9f, false).kid == KID_UNKNOWN); // ووجه غير معروف يُفحص بالفاصل المعتاد
    CHECK(step(RECHECK_MS - RETRY_MS, 0, 0.55f, true).kid == 0);
    // طفل آخر فوق العتبة: يتغيّر الاسم فورًا
    CHECK(step(RECHECK_MS, 2, 0.60f, true).kid == 2);
    // غاب أقل من GAP_MS: كأنه لم يغب. أكثر منه: الاسم يعود فورًا ويُفحص ، وفشل واحد يكفي لسحبه
    CHECK(gap(GAP_MS, 2, 0.6f, false).kid == 2);
    CHECK(gap(GAP_MS + 1, 2, 0.6f, true).kid == 2);
    CHECK(gap(GAP_MS + 1, 2, 0.2f, true).kid == KID_UNKNOWN);
    // غاب أكثر من TRACK_DROP_MS: وجه جديد بلا اسم قبل الفحص ، ولو كان معروفًا
    CHECK(step(RECHECK_MS, 2, 0.6f, true).kid == 2);
    now += TRACK_DROP_MS + 1;
    Face f[MAX_FACES] = {face(60, 50, 210, 200)};
    CHECK(t.plan(f, 1, now) == 1 && f[0].kid == KID_PENDING);
}

static void test_names()
{
    SECTION("idOk / fileOk");
    CHECK(idOk("k1"));
    CHECK(idOk("kmj3x9a2"));
    CHECK(idOk("k_1-2"));
    CHECK(!idOk(""));
    CHECK(!idOk(nullptr));
    CHECK(!idOk("k\"1"));
    CHECK(!idOk("k 1"));
    CHECK(!idOk("k\\1"));
    CHECK(!idOk("abcdefghijklmnopqrstuvwx")); // 24 حرفًا: أطول من المخزن
    CHECK(idOk("abcdefghijklmnopqrstuvw"));   // 23
    CHECK(fileOk("kmj3x9a2-ab12c.jpg"));
    CHECK(!fileOk("../kids.json"));
    CHECK(!fileOk("a/b.jpg"));
    CHECK(!fileOk(".hidden"));
    CHECK(!fileOk(""));
}

static void test_json()
{
    SECTION("json");
    Snapshot s = {};
    s.state = ST_RUN;
    s.w = 800;
    s.h = 600;
    s.seq = 7;
    s.age = 180;
    s.msDecode = 40;
    s.msDetect = 38;
    s.msRecog = 250;
    s.n = 3;
    s.f[0] = face(10, 20, 110, 140, 97);
    s.f[0].kid = 0;
    s.f[0].sim = 71;
    s.f[1] = face(300, 50, 380, 150, 88);
    s.f[1].kid = KID_UNKNOWN;
    s.f[1].sim = 31;
    s.f[2] = face(500, 60, 530, 95, 62);
    s.f[2].kid = KID_FAR;
    s.f[2].sim = 5;
    const char *ids[] = {"k1", "k2"};
    const int8_t st[] = {1, 0};
    char out[512];
    size_t n = json(out, sizeof(out), s, ids, st, 2);
    const std::string want =
        "{\"v\":1,\"st\":\"run\",\"w\":800,\"h\":600,\"seq\":7,\"age\":180,\"ms\":[40,38,250],"
        "\"faces\":[[10,20,110,140,97,\"k1\",71],[300,50,380,150,88,\"?\",31],[500,60,530,95,62,\"\",0]],"
        "\"kids\":[[\"k1\",1],[\"k2\",0]]}";
    CHECK(n == want.size());
    CHECK(want == out);
    if (want != out)
        printf("  got  %s\n  want %s\n", out, want.c_str());

    // رقم طفل خارج القائمة (القائمة تغيّرت للتو): يُكتب "" لا عنوان ذاكرة عشوائي
    s.n = 1;
    s.f[0].kid = 5;
    n = json(out, sizeof(out), s, ids, st, 2);
    CHECK(n > 0 && std::string(out).find("[10,20,110,140,97,\"\",0]") != std::string::npos);

    // حالة بلا وجوه ولا أطفال
    Snapshot e = {};
    e.state = ST_LEARN;
    n = json(out, sizeof(out), e, nullptr, nullptr, 0);
    CHECK(std::string(out) == "{\"v\":1,\"st\":\"learn\",\"w\":0,\"h\":0,\"seq\":0,\"age\":0,\"ms\":[0,0,0],\"faces\":[],\"kids\":[]}");
    CHECK(n == strlen(out));
    CHECK(std::string(stateName(ST_ERR)) == "err" && std::string(stateName(200)) == "err");

    // مخزن صغير: يعيد 0 ونصًا فارغًا ، بلا كتابة خارج المخزن
    char tiny[40];
    memset(tiny, 'x', sizeof(tiny));
    n = json(tiny, 32, s, ids, st, 2);
    CHECK(n == 0 && tiny[0] == 0);
    CHECK(tiny[32] == 'x' && tiny[39] == 'x');

    // أقصى حالة: 6 وجوه و12 طفلًا بمعرّفات 23 حرفًا تتسع في مخزن الخادم (1536 بايت)
    Snapshot big = s;
    big.n = MAX_FACES;
    big.seq = 4000000000u;
    big.age = 4000000000u;
    for (int i = 0; i < MAX_FACES; i++)
    {
        big.f[i] = face(-32768, -32768, 32767, 32767, 100);
        big.f[i].kid = (int8_t)i;
        big.f[i].sim = 100;
    }
    const char *longIds[12];
    int8_t longSt[12];
    for (int i = 0; i < 12; i++)
    {
        longIds[i] = "abcdefghijklmnopqrstuvw";
        longSt[i] = -1;
    }
    static char server[1536];
    n = json(server, sizeof(server), big, longIds, longSt, 12);
    CHECK(n > 0 && n < sizeof(server));
    printf("  worst case JSON: %u bytes of 1536\n", (unsigned)n);
}

int main()
{
    test_geometry();
    test_similarity_decide();
    test_tracker();
    test_name_stays();
    test_names();
    test_json();
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
