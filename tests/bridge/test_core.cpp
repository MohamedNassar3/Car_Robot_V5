// اختبارات وحدة لمنطق الجسر (bridge_core.h) — تُشغَّل على الكمبيوتر:  ./run.sh
//   (أي: g++ -std=gnu++11 -Wall -Wextra -fsanitize=address,undefined -I../../esp32cam/NASSAR_CAR_ESP32 test_core.cpp -o test_core && ./test_core)
#include "bridge_core.h"
#include <assert.h>
#include <deque>
#include <string>
#include <vector>
#include <random>
#include <stdio.h>
#include <stdlib.h>

using namespace nb;

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ_S(a, b) do { std::string _a = (a), _b = (b); if (_a == _b) g_pass++; else { g_fail++; printf("  FAIL %s:%d  \"%s\" != \"%s\"\n", __FILE__, __LINE__, _a.c_str(), _b.c_str()); } } while (0)
#define SECTION(n) printf("[%s]\n", n)

// ───────────────────────── محاكي العتاد ─────────────────────────
struct MockHal : BridgeHal {
  uint32_t now = 0;
  bool     lockHeld = false;
  int      violations = 0;                 // استدعاء عتاد أثناء القفل / قفل متداخل
  std::deque<uint8_t> fromUno;             // بايتات «يرسلها» الأردوينو
  std::string toUno;                       // كل ما كتبه الجسر على UART
  std::vector<std::string> writes;         // كل كتابة على حدة
  double   fifo = 0;                       // نموذج FIFO الإرسال (127 بايت ، يفرغ 0.96 بايت/ms عند 9600)
  uint32_t fifoT = 0;
  bool     modelFifo = true;
  int      stationCount = 0;
  std::vector<std::pair<uint32_t,bool>> ledLog;
  int      overrun = 0;                    // كتابة أكبر من المساحة الحرة

  void drainFifo() {
    if (!modelFifo) return;
    fifo -= (double)(uint32_t)(now - fifoT) * 0.96;
    if (fifo < 0) fifo = 0;
    fifoT = now;
  }
  void chk() { if (lockHeld) violations++; }
  uint32_t millis() override { return now; }
  int  uartAvailable() override { chk(); return (int)fromUno.size(); }
  int  uartRead() override { chk(); if (fromUno.empty()) return -1; int c = fromUno.front(); fromUno.pop_front(); return c; }
  int  uartCanWrite() override { chk(); drainFifo(); return modelFifo ? (int)(127 - fifo) : 127; }
  void uartWrite(const char* b, size_t n) override {
    chk(); drainFifo();
    if (modelFifo && fifo + n > 127.0) overrun++;
    fifo += n;
    toUno.append(b, n); writes.push_back(std::string(b, n));
  }
  int  stations() override { chk(); return stationCount; }
  void led(bool h) override { chk(); ledLog.push_back(std::make_pair(now, h)); }
  void lock() override { if (lockHeld) violations++; lockHeld = true; }
  void unlock() override { if (!lockHeld) violations++; lockHeld = false; }

  void uno(const std::string& s) { for (size_t i = 0; i < s.size(); i++) fromUno.push_back((uint8_t)s[i]); }
};

static std::string slurp(const char* p, size_t n) { return std::string(p, n); }

// تقسيم ردّ API إلى سطر ترويسة + إطارات
struct ApiResp { std::string hdr; std::vector<std::string> frames; long q = -1; int f = -1; long a = -1; };
static ApiResp parseResp(const std::string& r) {
  ApiResp o; size_t p = 0; bool first = true;
  while (p < r.size()) {
    size_t e = r.find('\n', p);
    if (e == std::string::npos) { o.frames.push_back("<<NO-NEWLINE>>"); break; }
    std::string line = r.substr(p, e - p);
    if (first) { o.hdr = line; first = false; }
    else o.frames.push_back(line);
    p = e + 1;
  }
  sscanf(o.hdr.c_str(), "{\"q\":%ld,\"f\":%d,\"a\":%ld", &o.q, &o.f, &o.a);
  return o;
}
static ApiResp callApi(Bridge& b, const std::string& body, uint32_t since, bool viewer = false) {
  static char out[1280];
  size_t n = b.api(body.data(), body.size(), since, out, sizeof(out), viewer);
  return parseResp(slurp(out, n));
}
// تشغيل pump مع تقدّم الزمن 1 مللي ثانية في كل دورة
static void run(MockHal& h, Bridge& b, uint32_t ms) { for (uint32_t i = 0; i < ms; i++) { h.now++; b.pump(); } }

// ───────────────────────── 1) FrameAssembler ─────────────────────────
static std::vector<std::string> feedAll(FrameAssembler& a, const std::string& s) {
  std::vector<std::string> v;
  for (size_t i = 0; i < s.size(); i++) if (a.feed((uint8_t)s[i])) v.push_back(std::string(a.frame(), a.len()));
  return v;
}
static void test_assembler() {
  SECTION("FrameAssembler");
  { FrameAssembler a; auto v = feedAll(a, "{\"N\":1,\"D1\":5}"); CHECK(v.size() == 1); CHECK_EQ_S(v[0], "{\"N\":1,\"D1\":5}"); }
  { FrameAssembler a; auto v = feedAll(a, "{\"N\":1}{\"N\":2}"); CHECK(v.size() == 2); CHECK_EQ_S(v[1], "{\"N\":2}"); }
  { FrameAssembler a; auto v = feedAll(a, "{ \"N\" : 1 ,\t\"D1\"\r\n: 5 }"); CHECK(v.size() == 1); CHECK_EQ_S(v[0], "{\"N\":1,\"D1\":5}"); }
  { FrameAssembler a; auto v = feedAll(a, "abc\x01zz{\"N\":3}"); CHECK(v.size() == 1); CHECK(a.stray() >= 5); }
  { FrameAssembler a; auto v = feedAll(a, "{\"N\":1,\"D1\"{\"N\":2}"); CHECK(v.size() == 1); CHECK_EQ_S(v[0], "{\"N\":2}"); CHECK(a.aborts() == 1); }   // إعادة مزامنة على آخر {
  { FrameAssembler a; auto v = feedAll(a, "{\"N\":1,\x01\"D1\":5}{\"N\":9}"); CHECK(v.size() == 1); CHECK_EQ_S(v[0], "{\"N\":9}"); CHECK(a.aborts() == 1); }
  { FrameAssembler a; std::string s = "{\"H\":\""; s += std::string(120, 'x'); s += "\"}"; auto v = feedAll(a, s + "{\"N\":4}"); CHECK(v.size() == 1); CHECK_EQ_S(v[0], "{\"N\":4}"); CHECK(a.aborts() >= 1); }
  { // الطول الأقصى بالضبط (FRAME_MAX = 120 بما فيها الأقواس) مقبول ، وبايت واحد زائد مرفوض
    FrameAssembler a; std::string ok = "{\"H\":\"" + std::string(FRAME_MAX - 8, 'x') + "\"}"; CHECK(ok.size() == FRAME_MAX);
    auto v = feedAll(a, ok); CHECK(v.size() == 1);
    FrameAssembler b2; std::string bad = "{\"H\":\"" + std::string(FRAME_MAX - 7, 'x') + "\"}"; CHECK(bad.size() == FRAME_MAX + 1u);
    auto w = feedAll(b2, bad); CHECK(w.empty());
  }
  { FrameAssembler a; auto v = feedAll(a, "{\"H\":\"\xd9\x85\"}{\"N\":5}"); CHECK(v.size() == 1); CHECK_EQ_S(v[0], "{\"N\":5}"); }   // بايتات UTF-8 ⇒ إطار مهمل
  { FrameAssembler a; auto v = feedAll(a, "}}}{\"N\":6}"); CHECK(v.size() == 1); }
  { FrameAssembler a; auto v = feedAll(a, "{}"); CHECK(v.size() == 1); CHECK_EQ_S(v[0], "{}"); }
  { FrameAssembler a; auto v = feedAll(a, "{Heartbeat}"); CHECK(v.size() == 1); CHECK(a.len() == 11); }
  { // إطار مجزّأ على عدة قراءات
    FrameAssembler a; std::vector<std::string> all; const char* parts[] = {"{\"N\"", ":10,\"D1\"", ":50}{\"N", "\":2}"};
    for (int i = 0; i < 4; i++) { auto v = feedAll(a, parts[i]); all.insert(all.end(), v.begin(), v.end()); }
    CHECK(all.size() == 2); CHECK_EQ_S(all[0], "{\"N\":10,\"D1\":50}"); CHECK_EQ_S(all[1], "{\"N\":2}");
  }
  { // اختبار عشوائي: ما يخرج دائمًا إطار سليم
    std::mt19937 rng(1234); FrameAssembler a; long frames = 0, bad = 0;
    for (int i = 0; i < 2000000; i++) {
      uint8_t c = (uint8_t)(rng() & 0xFF);
      if ((rng() & 7) == 0) c = '{'; else if ((rng() & 15) == 0) c = '}';
      if (a.feed(c)) {
        frames++; const char* f = a.frame(); size_t n = a.len();
        bool ok = n >= 2 && n <= FRAME_MAX && f[0] == '{' && f[n - 1] == '}' && f[n] == 0;
        for (size_t k = 1; k + 1 < n; k++) if (f[k] == '{' || f[k] == '}' || (uint8_t)f[k] < 0x21 || (uint8_t)f[k] > 0x7E) ok = false;
        if (!ok) bad++;
      }
    }
    CHECK(frames > 1000); CHECK(bad == 0);
  }
}

// ───────────────────────── 2) TxQueue ─────────────────────────
static void test_txqueue() {
  SECTION("TxQueue");
  { TxQueue q; char o[128]; CHECK(q.empty()); CHECK(q.popIfFits(o, 100) == 0);
    CHECK(q.push("{\"N\":1}", 7)); CHECK(q.push("{\"N\":22}", 8)); CHECK(q.used() == 7 + 8 + 2);
    CHECK(q.popIfFits(o, 5) == 0); CHECK(q.used() == 17);                         // لا يتسع ⇒ لا يُستهلك
    CHECK(q.popIfFits(o, 100) == 7); CHECK(memcmp(o, "{\"N\":1}", 7) == 0);
    CHECK(q.popIfFits(o, 100) == 8); CHECK(memcmp(o, "{\"N\":22}", 8) == 0);
    CHECK(q.empty()); CHECK(q.used() == 0); }
  { TxQueue q; CHECK(!q.push("", 0)); CHECK(!q.push("x", FRAME_MAX + 1)); CHECK(q.empty()); }
  { TxQueue q; int n = 0; char f[50]; memset(f, 'a', sizeof f); while (q.push(f, 50)) n++;   // السعة: (512)/(51) = 10
    CHECK(n == TX_CAP / 51); CHECK(q.dropped() == 1); q.clear(); CHECK(q.empty()); CHECK(q.push(f, 50)); }
  { // مقارنة مع نموذج مرجعي على مليون عملية عشوائية (يشمل الالتفاف حول نهاية الحلقة)
    std::mt19937 rng(99); TxQueue q; std::deque<std::string> ref; size_t refBytes = 0; long mism = 0;
    for (int i = 0; i < 1000000; i++) {
      int op = rng() % 10;
      if (op < 5) {
        size_t len = 1 + rng() % FRAME_MAX; std::string s(len, 'a'); for (size_t k = 0; k < len; k++) s[k] = (char)('a' + rng() % 26);
        bool fits = refBytes + 1 + len <= TX_CAP; bool r = q.push(s.data(), (uint8_t)len);
        if (r != fits) mism++;
        if (fits) { ref.push_back(s); refBytes += 1 + len; }
      } else if (op < 9) {
        uint8_t cap = (uint8_t)(rng() % 120); char o[128]; uint8_t n = q.popIfFits(o, cap);
        if (ref.empty() || ref.front().size() > cap) { if (n != 0) mism++; }
        else { if (n != ref.front().size() || memcmp(o, ref.front().data(), n) != 0) mism++; refBytes -= 1 + ref.front().size(); ref.pop_front(); }
      } else if ((rng() % 50) == 0) { q.clear(); ref.clear(); refBytes = 0; }
      if (q.used() != refBytes) mism++;
    }
    CHECK(mism == 0);
  }
}

// ───────────────────────── 3) RxRing ─────────────────────────
static std::vector<std::string> collectAll(RxRing& r, uint32_t since, size_t outMax, uint32_t* last, uint8_t* fl) {
  std::vector<char> out(outMax + 1); size_t n = r.collect(since, out.data(), outMax, last, fl, '\n');
  std::vector<std::string> v; size_t p = 0;
  while (p < n) { size_t e = p; while (e < n && out[e] != '\n') e++; v.push_back(std::string(&out[p], e - p)); p = e + 1; }
  return v;
}
static void test_rxring() {
  SECTION("RxRing");
  RxRing r; uint32_t last; uint8_t fl;
  { auto v = collectAll(r, 0, 1000, &last, &fl); CHECK(v.empty()); CHECK(last == 0); CHECK(fl == 0); }
  r.push("{a}", 3); r.push("{b}", 3); r.push("{c}", 3);
  { auto v = collectAll(r, 0, 1000, &last, &fl); CHECK(v.size() == 3); CHECK_EQ_S(v[0], "{a}"); CHECK_EQ_S(v[2], "{c}"); CHECK(last == 3); CHECK(fl == 0); }
  { auto v = collectAll(r, 2, 1000, &last, &fl); CHECK(v.size() == 1); CHECK_EQ_S(v[0], "{c}"); CHECK(last == 3); }
  { auto v = collectAll(r, 3, 1000, &last, &fl); CHECK(v.empty()); CHECK(last == 3); CHECK(fl == 0); }
  { auto v = collectAll(r, 99, 1000, &last, &fl); CHECK((fl & F_RESET) != 0); CHECK(v.size() == 3); CHECK(last == 3); }   // العميل «أمام» الخادم
  const int over = RX_SLOTS + 8;
  for (int i = 0; i < over; i++) { char b[16]; int n = snprintf(b, sizeof b, "{f%d}", i); r.push(b, (uint8_t)n); }       // تجاوز السعة
  { auto v = collectAll(r, 0, 4000, &last, &fl); CHECK((fl & F_GAP) != 0); CHECK(v.size() == RX_SLOTS); CHECK(last == r.seq());
    CHECK_EQ_S(v.back(), std::string("{f") + std::to_string(over - 1) + "}"); CHECK_EQ_S(v.front(), "{f8}"); }
  { // قطع الردّ بحجم صغير ثم المتابعة من lastSeq بلا ضياع ولا تكرار
    RxRing q; std::vector<std::string> sent; std::mt19937 rng(5); uint32_t cur = 0; std::vector<std::string> got; long errs = 0;
    for (int i = 0; i < 20000; i++) {
      int pushes = rng() % 4;
      for (int k = 0; k < pushes; k++) { std::string s = "{" + std::to_string(sent.size()) + std::string(rng() % 40, 'z') + "}"; q.push(s.data(), (uint8_t)s.size()); sent.push_back(s); }
      size_t outMax = 30 + rng() % 200; uint32_t lastSeq; uint8_t f2;
      auto v = collectAll(q, cur, outMax, &lastSeq, &f2);
      if (f2 & (F_GAP | F_RESET)) { errs++; }         // لا يجب أن يحدث ما دمنا نستعلم بانتظام
      for (size_t k = 0; k < v.size(); k++) got.push_back(v[k]);
      cur = lastSeq;
      if (q.seq() - cur >= RX_SLOTS - 4) { while (q.seq() - cur > 0) { uint32_t l2; uint8_t f3; auto w = collectAll(q, cur, 1000, &l2, &f3); for (auto& x : w) got.push_back(x); cur = l2; if (w.empty()) break; } }
    }
    CHECK(errs == 0); CHECK(got.size() <= sent.size());
    bool same = true; for (size_t i = 0; i < got.size(); i++) if (got[i] != sent[i]) { same = false; break; }
    CHECK(same);
  }
  { // sep = 0 : بلا فواصل
    RxRing q; q.push("{a}", 3); q.push("{bb}", 4); char o[32]; uint32_t l; uint8_t f; size_t n = q.collect(0, o, sizeof o, &l, &f, 0);
    CHECK(n == 7); CHECK(memcmp(o, "{a}{bb}", 7) == 0);
  }
}

// ───────────────────────── 4) LinkGuard ─────────────────────────
static void test_guard() {
  SECTION("LinkGuard");
  LinkGuard g(2000);
  CHECK(!g.check(100000)); CHECK(!g.active());
  g.touch(1000); CHECK(g.active()); CHECK(!g.check(2999)); CHECK(!g.check(3000)); CHECK(g.check(3001)); CHECK(!g.check(3002)); CHECK(!g.active());
  g.touch(5000); CHECK(!g.check(6000)); g.touch(6500); CHECK(!g.check(8400)); CHECK(g.check(8501));
  // التفاف millis()
  LinkGuard w(2000); w.touch(0xFFFFFC00u); CHECK(!w.check(0xFFFFFFFFu)); CHECK(!w.check(0x000003D0u)); CHECK(w.check(0x000003D1u));   // 1024 مللي ثانية حتى الصفر ثم 976
  // وقت قديم (قُرئ قبل touch من خيط آخر): ليس سكوتًا ، ولا إيقاف كاذب
  LinkGuard s(2000); s.touch(10000); CHECK(!s.check(9990)); CHECK(s.active()); CHECK(!s.check(12000)); CHECK(s.check(12001));
  LinkGuard z(2000); z.touch(0x00000005u); CHECK(!z.check(0xFFFFFFF0u)); CHECK(z.active());                // ومع التفاف millis أيضًا
}

// ───────────────────────── 5) Bridge ─────────────────────────
static void test_bridge_api() {
  SECTION("Bridge.api / pump");
  MockHal h; Bridge b(h); h.stationCount = 1;
  run(h, b, 200);
  h.toUno.clear(); h.writes.clear();
  // أوامر بالترتيب
  auto r = callApi(b, "{\"N\":10,\"D1\":50,\"D2\":0}{\"H\":\"a1\",\"N\":16,\"D1\":1,\"D2\":5}", 0);
  CHECK(r.f == 0); CHECK(r.q == 0); CHECK(r.hdr.find(std::string("\"v\":\"") + NB_VERSION + "\"") != std::string::npos);
  run(h, b, 5);
  CHECK_EQ_S(h.toUno, "{\"N\":10,\"D1\":50,\"D2\":0}{\"H\":\"a1\",\"N\":16,\"D1\":1,\"D2\":5}");
  CHECK(h.writes.size() == 2); CHECK(h.overrun == 0);
  // ردود الأردوينو تصل بالرقم
  h.uno("{a1_ok}{\"m\":1,\"d\":30}garbage{H_pong}");
  run(h, b, 5);
  r = callApi(b, "", 0);
  CHECK(r.frames.size() == 3); CHECK_EQ_S(r.frames[0], "{a1_ok}"); CHECK_EQ_S(r.frames[1], "{\"m\":1,\"d\":30}"); CHECK_EQ_S(r.frames[2], "{H_pong}");
  CHECK(r.q == 3); CHECK(r.f == 0);
  auto r2 = callApi(b, "", (uint32_t)r.q);
  CHECK(r2.frames.empty()); CHECK(r2.q == 3); CHECK(r2.hdr.find("\"v\"") == std::string::npos);
  // إطار جديد فقط
  h.uno("{H_ok}"); run(h, b, 3);
  r2 = callApi(b, "", 3); CHECK(r2.frames.size() == 1); CHECK_EQ_S(r2.frames[0], "{H_ok}"); CHECK(r2.q == 4);
  CHECK(h.violations == 0);

  // إيقاف يمسح الأوامر المتراكمة (نوقف نموذج FIFO ونمنع الكتابة بجعل المساحة صفرًا)
  { MockHal h2; Bridge b2(h2); h2.stationCount = 1; run(h2, b2, 150);
    h2.modelFifo = true; h2.fifo = 127; h2.fifoT = h2.now;            // FIFO ممتلئ تمامًا: لا شيء يُكتب الآن
    h2.toUno.clear();
    callApi(b2, "{\"N\":10,\"D1\":100,\"D2\":0}{\"N\":10,\"D1\":100,\"D2\":0}{\"H\":\"s\",\"N\":100}{\"N\":17,\"D1\":1}", 0);
    run(h2, b2, 400);
    CHECK_EQ_S(h2.toUno, "{\"H\":\"s\",\"N\":100}{\"N\":17,\"D1\":1}");  // أوامر ما قبل الإيقاف ألغيت ، وما بعده بقي بترتيبه
  }

  // إطارات غير صالحة
  { MockHal h3; Bridge b3(h3); h3.stationCount = 1; run(h3, b3, 150); h3.toUno.clear();
    auto q1 = callApi(b3, "{WA_OK}", 0); CHECK((q1.f & F_BAD) != 0);                 // ليس أمر روبوت ({" مطلوبة)
    auto q2 = callApi(b3, "xx{\"N\":1}", 0);  CHECK((q2.f & F_BAD) != 0);             // بايتات خارج الإطار
    auto q3 = callApi(b3, "{\"N\":1", 0);     CHECK((q3.f & F_BAD) != 0);             // إطار ناقص
    auto q4 = callApi(b3, "{\"N\":1}", 0);    CHECK(q4.f == 0);
    run(h3, b3, 50);
    CHECK_EQ_S(h3.toUno, "{\"N\":1}{\"N\":1}");   // الصالح فقط (q2 تحتوي إطارًا صالحًا بعد البايتات الغريبة + q4)
  }
  // امتلاء الطابور
  { MockHal h4; Bridge b4(h4); h4.stationCount = 1; run(h4, b4, 150);
    h4.fifo = 127; h4.fifoT = h4.now;
    std::string body; for (int i = 0; i < 30; i++) body += "{\"N\":10,\"D1\":50,\"D2\":0}";      // 30 × 25 = 750 بايت > 512
    auto q = callApi(b4, body, 0); CHECK((q.f & F_TXFULL) != 0); CHECK(h4.violations == 0);
  }
  // أعلام الأرقام
  CHECK(Bridge::isStopFrame("{\"N\":100}", 9)); CHECK(Bridge::isStopFrame("{\"H\":\"x\",\"N\":100}", 17));
  CHECK(Bridge::isStopFrame("{\"N\":100,\"H\":\"x\"}", 17)); CHECK(!Bridge::isStopFrame("{\"N\":10}", 8));
  CHECK(!Bridge::isStopFrame("{\"N\":1000}", 10)); CHECK(!Bridge::isStopFrame("{\"D1\":100}", 10)); CHECK(!Bridge::isStopFrame("{\"xN\":100}", 10));
  CHECK(!Bridge::isStopFrame("{\"N\":10,\"D1\":100}", 17));
}

static void test_bridge_safety() {
  SECTION("Bridge failsafes + LED");
  // حارس الاتصال
  { MockHal h; Bridge b(h); h.stationCount = 1; run(h, b, 300);
    CHECK(!b.linkActive()); h.toUno.clear();
    run(h, b, 5000); CHECK_EQ_S(h.toUno, "");                                  // لم يستخدم أحد الـAPI بعد ⇒ لا إيقاف
    callApi(b, "{\"N\":10,\"D1\":50,\"D2\":0}", 0); run(h, b, 1500);
    callApi(b, "", 0);                                                         // تجديد
    h.toUno.clear(); run(h, b, 1900); CHECK_EQ_S(h.toUno, "");
    run(h, b, 300); CHECK_EQ_S(h.toUno, "{\"N\":101}"); CHECK(b.stops() == 1);   // الإصدار 1.2: إيقاف لطيف
    h.toUno.clear(); run(h, b, 5000); CHECK_EQ_S(h.toUno, "");                 // مرة واحدة فقط
    callApi(b, "", 0); run(h, b, 2100); CHECK_EQ_S(h.toUno, "{\"N\":101}");    // يُعاد التسليح عند أول طلب جديد
    { auto r = callApi(b, "", 0); CHECK(r.hdr.find("\"x\":2") != std::string::npos); CHECK(r.hdr.find("\"r\":1") != std::string::npos); }
    CHECK(h.violations == 0);
  }
  // «إيقاف» أرسله التطبيق قبل أن يسكت لا يضيع: يصل N100 أولًا ثم الإيقاف اللطيف
  { MockHal h; Bridge b(h); h.stationCount = 1; run(h, b, 50);
    h.fifo = 127.0 + 0.96 * 2050; h.fifoT = h.now;                           // خط UART مشغول: لا يخرج شيء ثانيتين
    callApi(b, "{\"N\":100}", 0); h.toUno.clear(); run(h, b, 2200);
    CHECK_EQ_S(h.toUno, "{\"N\":100}{\"N\":101}"); CHECK(h.overrun == 0);
  }
  // غياب كل الأجهزة (قراءة لحظية لا تكفي: يجب أن يستمر الغياب STA_GONE_MS)
  { MockHal h; Bridge b(h); h.stationCount = 0; run(h, b, 1000); CHECK(b.stops() == 0);   // الإقلاع بلا أحد ليس حدثًا
    h.stationCount = 1; run(h, b, 500); h.toUno.clear(); h.stationCount = 0; run(h, b, 300);
    h.stationCount = 1; run(h, b, 300); CHECK(b.stops() == 0);                   // غياب قصير ثم عودة: لا شيء
    h.stationCount = 0; run(h, b, 1700);
    CHECK(b.stops() == 1); CHECK(h.toUno.find("{\"N\":101}") != std::string::npos);
    h.toUno.clear(); run(h, b, 3000); CHECK(h.toUno.find("N") == std::string::npos);
  }
  // مؤشّر الـLED: يومض كل 100 مللي ثانية بلا أجهزة ، ثابت مع جهاز — دون أي رسائل إلى الأردوينو
  { MockHal h; Bridge b(h); h.stationCount = 0; run(h, b, 1000);
    int toggles = (int)h.ledLog.size(); CHECK(toggles >= 8 && toggles <= 11);
    bool alt = true; for (size_t i = 1; i < h.ledLog.size(); i++) if (h.ledLog[i].second == h.ledLog[i - 1].second) alt = false; CHECK(alt);
    CHECK(h.ledLog[0].second == true);                                          // يبدأ HIGH كالأصل
    CHECK_EQ_S(h.toUno, "");                                                    // الإصدار 1.1: لا {WA_NO}
    h.stationCount = 1; run(h, b, 400);
    CHECK(h.ledLog.back().second == false); CHECK_EQ_S(h.toUno, "");          // ولا {WA_OK}
    size_t n0 = h.ledLog.size(); run(h, b, 1000); CHECK(h.ledLog.size() == n0);   // لا وميض بعد الاتصال
    h.stationCount = 0; run(h, b, 1000); CHECK(h.ledLog.size() >= n0 + 8);     // يعود الوميض عند مغادرة الجميع
  }
  // أُزيلت رسائل اختبار المصنع: لا شيء يُكتب للأردوينو عند الإقلاع ، وإطاراتها (إن وصلت) تمرّ للتطبيق كأي إطار
  { MockHal h; Bridge b(h); h.stationCount = 1; run(h, b, 3000);
    CHECK_EQ_S(h.toUno, "");
    h.uno("{BT_detection}{WA_detection}{H_ok}"); run(h, b, 50);
    CHECK_EQ_S(h.toUno, "");
    auto r = callApi(b, "", 0); CHECK(r.frames.size() == 3); CHECK_EQ_S(r.frames[2], "{H_ok}");
  }
  // التفاف millis() أثناء التشغيل
  { MockHal h; h.now = 0xFFFFFF00u; h.fifoT = h.now; Bridge b(h); h.stationCount = 1; run(h, b, 300);
    callApi(b, "{\"N\":10,\"D1\":50,\"D2\":0}", 0); h.toUno.clear(); run(h, b, 2300);
    CHECK(h.toUno.find("{\"N\":101}") != std::string::npos);
    CHECK(h.now < 0x10000u);   // فعلًا تجاوزنا الصفر
  }
}

static void test_bridge_fuzz() {
  SECTION("Bridge fuzz");
  std::mt19937 rng(777);
  MockHal h; Bridge b(h); h.stationCount = 1; run(h, b, 150);
  long frames = 0, badFrames = 0; uint32_t cur = 0;
  for (int it = 0; it < 30000; it++) {
    // ضجيج على UART
    int n = rng() % 40; for (int i = 0; i < n; i++) { uint8_t c = (uint8_t)(rng() & 0xFF); if ((rng() & 7) == 0) c = '{'; else if ((rng() & 7) == 1) c = '}'; h.fromUno.push_back(c); }
    // أجسام API عشوائية: خليط من أوامر سليمة ومشوّهة وضجيج
    if ((rng() & 1) == 0) {
      std::string body; int pieces = 1 + rng() % 6;
      for (int p = 0; p < pieces; p++) {
        char tmp[64]; int kind = rng() % 6;
        if (kind == 0) { snprintf(tmp, sizeof tmp, "{\"N\":10,\"D1\":%d,\"D2\":%d}", (int)(rng() % 511) - 255, (int)(rng() % 511) - 255); body += tmp; }
        else if (kind == 1) { snprintf(tmp, sizeof tmp, "{ \"H\":\"t%d\", \"N\":16, \"D1\":%d }", (int)(rng() % 99), (int)(rng() % 14)); body += tmp; }
        else if (kind == 2) { body += "{\"N\":100}"; }
        else if (kind == 3) { snprintf(tmp, sizeof tmp, "{\"N\":10,\"D1\":%d", (int)(rng() % 100)); body += tmp; }                 // ناقص
        else if (kind == 4) { int m = rng() % 30; for (int i = 0; i < m; i++) body.push_back((char)(rng() & 0xFF)); }               // ضجيج
        else { body += "{WA_OK}"; }
      }
      callApi(b, body, cur);
    }
    // وبعض الإطارات السليمة من الأردوينو
    if ((rng() & 7) == 0) h.uno("{H_ok}");
    run(h, b, 1 + rng() % 3);
    auto r = callApi(b, "", cur);
    for (auto& f : r.frames) { frames++; if (f.size() < 2 || f.size() > FRAME_MAX || f[0] != '{' || f[f.size() - 1] != '}' || f.find('{', 1) != std::string::npos) badFrames++; }
    if (r.q >= 0) cur = (uint32_t)r.q;
  }
  CHECK(frames > 100); CHECK(badFrames == 0); CHECK(h.violations == 0); CHECK(h.overrun == 0);
  // كل ما كُتب إلى الأردوينو إطارات صالحة فقط (أوامر {" أو رسائل النظام)
  FrameAssembler a; long bytes = 0, written = 0; std::string& s = h.toUno; bool allOk = true;
  for (size_t i = 0; i < s.size(); i++) { bytes++; if (a.feed((uint8_t)s[i])) written++; }
  (void)bytes; CHECK(a.aborts() == 0); CHECK(a.stray() == 0); (void)allOk; CHECK(written > 1000);
}

// ───────────────────────── 1.3: مراقب الإطارات (خريطة وضع التجنّب) ─────────────────────────
struct TapLog { std::vector<std::string> f; std::vector<uint32_t> t; int lockedCalls = 0; MockHal* h = nullptr; };
static void tapFn(const char* f, uint8_t n, uint32_t nowMs, void* ctx) {
  TapLog* L = (TapLog*)ctx;
  if (L->h->lockHeld) L->lockedCalls++;                 // يجب أن يُستدعى خارج القفل
  L->f.push_back(std::string(f, n)); L->t.push_back(nowMs);
}
static void test_bridge_tap() {
  SECTION("Bridge frame tap");
  MockHal h; Bridge b(h); h.stationCount = 1; run(h, b, 150);
  TapLog L; L.h = &h;
  b.setTap(tapFn, &L);
  const std::string st = "{\"m\":3,\"d\":42,\"v\":760,\"y\":-15,\"s\":0,\"p\":90,\"f\":24,\"a\":130,\"b\":128,\"g\":15,\"h\":40}";
  h.uno("noise" + st + "\n{H_ok}junk{bad");
  run(h, b, 5);
  CHECK(L.f.size() == 2);
  if (L.f.size() == 2) { CHECK_EQ_S(L.f[0], st); CHECK_EQ_S(L.f[1], "{H_ok}"); CHECK(L.t[0] == 151 && L.t[1] == 151); }   // كلها في أول دورة pump (الوقت 151)
  CHECK(L.lockedCalls == 0); CHECK(h.violations == 0);
  // التطبيق ما زال يرى الإطارات نفسها (المراقب لا يستهلكها)
  auto r = callApi(b, "", 0);
  bool seen = false; for (auto& f : r.frames) if (f == st) seen = true;
  CHECK(seen);
  // إطار مقطوع أو طويل جدًا لا يصل للمراقب
  size_t before = L.f.size();
  h.uno("{\"m\":3,\"d\":4"); run(h, b, 3);
  h.uno("{" + std::string(FRAME_MAX + 10, 'x') + "}"); run(h, b, 5);
  CHECK(L.f.size() == before);
  // إيقاف المراقب
  b.setTap(nullptr, nullptr);
  h.uno(st); run(h, b, 3);
  CHECK(L.f.size() == before);
}

// المتصفح يشاهد فقط: لا يمرّ منه إلا الإيقاف والقراءة ، ولا يجدّد حارس الاتصال
static bool allowed(const std::string& f) { return Bridge::viewerAllowed(f.data(), (uint8_t)f.size()); }
static void test_bridge_viewer() {
  SECTION("Bridge viewer (browser without the app key)");
  // ما يُسمح به
  CHECK(allowed("{\"N\":100}")); CHECK(allowed("{\"N\":101}")); CHECK(allowed("{\"N\":19}"));
  CHECK(allowed("{\"H\":\"a1\",\"N\":19}")); CHECK(allowed("{\"H\":\"c3\",\"N\":12,\"D1\":1}")); CHECK(allowed("{\"N\":12,\"D1\":0}"));
  CHECK(allowed("{\"H\":\"\",\"N\":100}"));
  // ما يُرفض: كل ما يحرّك أو يغيّر ، والصيغ الملتوية
  CHECK(!allowed("{\"N\":10,\"D1\":120,\"D2\":0}"));                  // قيادة
  CHECK(!allowed("{\"N\":11,\"D1\":3}"));                             // وضع
  CHECK(!allowed("{\"N\":15,\"D1\":60}"));                            // الرأس
  CHECK(!allowed("{\"N\":16,\"D1\":5,\"D2\":20}"));                   // معامل
  CHECK(!allowed("{\"N\":16,\"D1\":5}"));                             // حتى قراءة المعامل: ليست في القائمة
  CHECK(!allowed("{\"N\":13,\"D1\":90}")); CHECK(!allowed("{\"N\":14}")); CHECK(!allowed("{\"N\":17,\"D1\":255}")); CHECK(!allowed("{\"N\":24}"));
  CHECK(!allowed("{\"N\":19,\"N\":10,\"D1\":200}"));                  // N مرتان: قد يقرأ الأردوينو الأخير
  CHECK(!allowed("{\"N\":10,\"N\":19}"));
  CHECK(!allowed("{\"N\":19,\"D1\":5}"));                             // D1 مع غير 12
  CHECK(!allowed("{\"N\":12,\"D2\":1}")); CHECK(!allowed("{\"N\":100,\"D3\":1}")); CHECK(!allowed("{\"N\":19,\"T\":1}"));
  CHECK(!allowed("{\"N\":\"19\"}")); CHECK(!allowed("{\"n\":19}")); CHECK(!allowed("{\"N\":-100}")); CHECK(!allowed("{\"N\":1000}"));
  CHECK(!allowed("{\"N\":1900}")); CHECK(!allowed("{\"N\":19x}")); CHECK(!allowed("{\"N\":}")); CHECK(!allowed("{\"N\"19}"));
  CHECK(!allowed("{}")); CHECK(!allowed("{\"H\":\"x\"}")); CHECK(!allowed("{\"H\":\"a-b\",\"N\":19}")); CHECK(!allowed("{\"H\":19,\"N\":19}"));
  CHECK(!allowed("{Heartbeat}")); CHECK(!allowed("{\"N\":19")); CHECK(!allowed("\"N\":19}"));

  // في الجسر: أمر القيادة من المتصفح لا يصل الأردوينو ويُعلَّم الردّ ، والإيقاف والقراءة يصلان
  { MockHal h; Bridge b(h); h.stationCount = 1; run(h, b, 200); h.toUno.clear();
    auto r = callApi(b, "{\"N\":10,\"D1\":200,\"D2\":0}{\"H\":\"v1\",\"N\":19}", 0, true);
    CHECK(r.f & F_VIEW);
    run(h, b, 20);
    CHECK_EQ_S(h.toUno, "{\"H\":\"v1\",\"N\":19}");
    h.toUno.clear();
    r = callApi(b, "{\"N\":100}", 0, true); CHECK(!(r.f & F_VIEW));
    run(h, b, 20); CHECK_EQ_S(h.toUno, "{\"N\":100}");
    h.toUno.clear();                                                     // التطبيق (بلا viewer) يقود كالعادة
    r = callApi(b, "{\"N\":10,\"D1\":200,\"D2\":0}", 0, false); CHECK(!(r.f & F_VIEW));
    run(h, b, 20); CHECK_EQ_S(h.toUno, "{\"N\":10,\"D1\":200,\"D2\":0}");
    // المتصفح يقرأ إطارات الأردوينو مثل التطبيق
    h.uno("{\"m\":0,\"d\":50}"); run(h, b, 5);
    r = callApi(b, "", 0, true); CHECK(r.frames.size() >= 1); CHECK_EQ_S(r.frames.back(), "{\"m\":0,\"d\":50}");
    CHECK(h.violations == 0);
  }
  // حارس الاتصال يتبع التطبيق وحده: متصفح يسأل كل 80 مللي ثانية لا يمنع الإيقاف اللطيف حين يسكت التطبيق
  { MockHal h; Bridge b(h); h.stationCount = 2; run(h, b, 300); h.toUno.clear();
    for (int i = 0; i < 60; i++) { callApi(b, "", 0, true); run(h, b, 80); }   // المتصفح وحده ~5 ث: الحارس لم يتسلّح
    CHECK_EQ_S(h.toUno, ""); CHECK(!b.linkActive());
    callApi(b, "{\"N\":10,\"D1\":50,\"D2\":0}", 0, false); run(h, b, 100); h.toUno.clear();   // التطبيق يقود ثم يسكت
    for (int i = 0; i < 25; i++) { callApi(b, "", 0, true); run(h, b, 80); }   // المتصفح ما زال يسأل
    CHECK(h.toUno.find("{\"N\":101}") != std::string::npos); CHECK(b.stops() == 1);
  }
}

int main() {
  test_assembler(); test_txqueue(); test_rxring(); test_guard();
  test_bridge_api(); test_bridge_safety(); test_bridge_fuzz(); test_bridge_tap(); test_bridge_viewer();
  printf("\n==== %d passed, %d failed ====\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
