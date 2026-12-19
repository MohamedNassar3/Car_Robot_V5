// اختبارات وحدة لخريطة وضع التجنّب (map_core.h ، الملف نفسه الذي يُرفع إلى ESP32) — تُشغَّل على الكمبيوتر:  ./run.sh
//   ./test_map                          كل الاختبارات
//   ./test_map --replay frames.txt out  يغذّي الخريطة بإطارات (سطر لكل إطار ، 50 مللي ثانية بينها) ويكتب صورتها الثنائية
//                                       (للمقارنة مع نسخة JavaScript في المحاكي: يجب أن تتطابق بايتًا ببايت أو تكاد)
#include "map_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using namespace nm;

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) CHECK(fabs((double)(a) - (double)(b)) <= (tol))
#define SECTION(n) printf("[%s]\n", n)

static const uint16_t SIDE = 256;
static std::vector<int8_t> g_grid(SIDE * SIDE);

static std::string frame(int m, int d, int y, int p, int f, int a, int b, int v = 760) {
  char s[160];
  snprintf(s, sizeof s, "{\"m\":%d,\"d\":%d,\"v\":%d,\"y\":%d,\"s\":0,\"p\":%d,\"f\":%d,\"a\":%d,\"b\":%d,\"g\":15,\"h\":40}", m, d, v, y, p, f, a, b);
  return s;
}
struct Rig {
  Mapper mp; uint32_t t = 1000;
  Rig() { mp.begin(g_grid.data(), SIDE); }
  void feed(const std::string& s, uint32_t dt = 50) { t += dt; mp.feed(s.data(), s.size(), t); }
  void hold(int ms, int m, int d, int y, int p, int f, int a, int b) { for (int i = 0; i < ms / 50; i++) feed(frame(m, d, y, p, f, a, b)); }
  int cellCode(float xcm, float ycm) const { return Mapper::code(mp.cellAt((int)floorf(xcm / CELL_CM) + SIDE / 2, (int)floorf(ycm / CELL_CM) + SIDE / 2)); }
};
static uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static int16_t i16(const uint8_t* p) { return (int16_t)u16(p); }
static uint32_t u32(const uint8_t* p) { return (uint32_t)u16(p) | ((uint32_t)u16(p + 2) << 16); }

static void test_parse() {
  SECTION("parseTele");
  Tele t;
  std::string s = frame(3, 42, -1795, 30, 153, -130, 128);
  CHECK(parseTele(s.data(), s.size(), t));
  CHECK(t.m == 3 && t.d == 42 && t.y == -1795 && t.p == 30 && t.f == 153 && t.a == -130 && t.b == 128 && t.v == 760);
  const char* bad[] = {
    "{H_ok}", "{c1_err2}", "{\"H\":\"c1\",\"I\":\"NASSAR_CAR\",\"V\":\"2.2.0\"}", "{\"A\":30,\"C\":55}", "{\"B\":4}",
    "{\"m\":3,\"d\":42,\"y\":0,\"p\":90,\"a\":0}",                      // ينقصه b
    "{\"m\":3,\"d\":42,\"y\":0,\"p\":90,\"a\":0,\"b\":0",               // بلا قوس الإغلاق
    "{\"m\":3,\"d\":,\"y\":0,\"p\":90,\"a\":0,\"b\":0}", "{\"m\":3 ,\"d\":1,\"y\":0,\"p\":90,\"a\":0,\"b\":0}",
    "{\"m\":-,\"d\":1,\"y\":0,\"p\":90,\"a\":0,\"b\":0}", "{\"mm\":3,\"d\":1,\"y\":0,\"p\":90,\"a\":0,\"b\":0}", "{}", "{\"", ""
  };
  for (const char* b : bad) { Tele u; CHECK(!parseTele(b, strlen(b), u)); }
  std::string dance = frame(5, 0, 0, 90, 24, 0, 0); dance.insert(dance.size() - 1, ",\"k\":123,\"j\":2");
  CHECK(parseTele(dance.data(), dance.size(), t) && t.m == 5);
  std::string huge = "{\"m\":3,\"d\":99999999999999,\"y\":0,\"p\":90,\"a\":0,\"b\":0}";
  CHECK(parseTele(huge.data(), huge.size(), t));                              // لا فيضان: يتوقف عند حدّ
}

static void test_speed() {
  SECTION("speed model (copy of the Uno's Motors::cms256_)");
  CHECK(speedCms(40, 60, 7.4f) == 0.f && speedCms(-40, 60, 7.4f) == 0.f);
  NEAR(speedCms(255, 60, 7.4f), 60.f, 0.01);
  NEAR(speedCms(-255, 60, 7.4f), -60.f, 0.01);
  NEAR(speedCms(255, 60, 4.0f), 60.f, 0.01);                                  // لا قراءة بطارية: بلا تصحيح
  NEAR(speedCms(255, 60, 12.f), 60.f * 307.f / 256.f, 0.01);                  // حدّ التصحيح الأعلى
  NEAR(speedCms(255, 60, 5.5f), 60.f * 205.f / 256.f, 0.01);                  // والأدنى
}

static void test_motion() {
  SECTION("dead reckoning");
  { Rig r;
    r.hold(500, 3, 200, 0, 90, 24, 0, 0);
    CHECK(r.mp.active() && r.mp.x() == 0 && r.mp.y() == 0);
    r.hold(5000, 3, 200, 0, 90, 24, 130, 130);
    float v = speedCms(130, 60, 7.6f);                                       // ≈ 25.8 سم/ث
    NEAR(r.mp.y(), v * 5.f - v * 0.15f, 2.5);                                 // ناقص تأخر الانطلاق (150 مللي ثانية)
    NEAR(r.mp.x(), 0, 0.01);
    r.hold(1000, 3, 200, 0, 90, 24, 0, 0);
    float y1 = r.mp.y();
    r.hold(1000, 3, 200, 0, 90, 24, 0, 0);
    CHECK(r.mp.y() == y1);                                                     // توقفت
    // استدارة في المكان: a = -b ⇒ لا انتقال
    for (int k = 0; k <= 18; k++) r.feed(frame(3, 200, k * 50, 90, 24 | 32, 170, -170));
    NEAR(r.mp.y(), y1, 0.01); NEAR(r.mp.heading(), 90, 0.01);
    r.hold(2000, 3, 200, 900, 90, 24, 130, 130);                              // ثم إلى اليمين (+x)
    CHECK(r.mp.x() > 40 && fabsf(r.mp.y() - y1) < 0.5f);
    // للخلف
    float x1 = r.mp.x();
    r.hold(1000, 3, 200, 900, 90, 24, -130, -130);
    CHECK(r.mp.x() < x1 - 15);
  }
  { Rig r;                                                                      // الاتجاه يلتف عند ±180 بلا قفزة
    r.feed(frame(3, 200, 1750, 90, 24, 0, 0));
    for (int y = 1750; y <= 1800; y += 10) r.feed(frame(3, 200, y, 90, 24, 0, 0));
    for (int y = -1790; y <= -1700; y += 10) r.feed(frame(3, 200, y, 90, 24, 0, 0));
    NEAR(r.mp.heading(), 15, 0.01);                                             // من 175 إلى 190 (-170) ⇒ +15
  }
  { Rig r;                                                                      // تصفير الجيرو (قفزة كبيرة) لا يغيّر الاتجاه
    r.hold(200, 3, 200, 600, 90, 24, 0, 0);
    r.hold(200, 3, 200, 0, 90, 24, 0, 0);
    NEAR(r.mp.heading(), 0, 0.01);
    r.hold(200, 3, 200, 100, 90, 24, 0, 0);
    NEAR(r.mp.heading(), 10, 0.01);
  }
  { Rig r;                                                                      // فجوة طويلة في الإطارات: لا تخمين
    r.hold(1000, 3, 200, 0, 90, 24, 130, 130);
    float y0 = r.mp.y();
    r.feed(frame(3, 200, 0, 90, 24, 130, 130), 5000);
    NEAR(r.mp.y(), y0, 0.01);
    r.feed(frame(3, 200, 0, 90, 24, 130, 130), 400);                            // فجوة 400 ← تُحسب 200 فقط
    CHECK(r.mp.y() - y0 < 0.21f * 27.f);
  }
  { Rig r;                                                                      // السرعة القصوى المضبوطة
    r.mp.setTopSpeed(120);
    r.hold(3000, 3, 200, 0, 90, 24, 255, 255);
    CHECK(r.mp.y() > 300);
    r.mp.setTopSpeed(5); CHECK(r.mp.topSpeed() == 120);                         // خارج المدى: يُهمل
  }
}

static void test_sonar() {
  SECTION("sonar → cells");
  { Rig r;
    r.hold(300, 3, 100, 0, 90, 24, 0, 0);                                       // الرأس لم يستقر 300 مللي ثانية بعد
    CHECK(r.cellCode(0, 108) == 0);
    r.hold(200, 3, 100, 0, 90, 24, 0, 0);
    CHECK(r.cellCode(0, 108) == 3);                                             // الجدار أمامنا: 8 سم (موضع الحساس) + 100
    CHECK(r.cellCode(0, 60) == 1 && r.cellCode(0, 30) == 1);                    // وما قبله فارغ
    CHECK(r.cellCode(0, 0) == 1);                                               // وتحت السيارة
    CHECK(r.cellCode(0, 125) == 0);                                             // وما بعده مجهول
  }
  { Rig r;                                                                      // «لا شيء» (200): فراغ حتى 150 من الحساس (8 + 150 = 158) ولا جدار
    r.hold(1500, 3, 200, 0, 90, 24, 0, 0);
    CHECK(r.cellCode(0, 100) == 1 && r.cellCode(0, 150) == 1 && r.cellCode(0, 165) == 0 && r.cellCode(0, 208) == 0);
  }
  { Rig r;                                                                      // الرأس يمينًا (30) ⇒ الجدار على يمين الروبوت
    r.hold(200, 3, 200, 0, 90, 24, 0, 0);
    r.hold(800, 3, 60, 0, 30, 24 | 64, 0, 0);
    float b = 60.f * 3.14159265f / 180.f;
    CHECK(r.cellCode(60 * sinf(b), 8 + 60 * cosf(b)) == 3);
    CHECK(r.cellCode(-60 * sinf(b), 8 + 60 * cosf(b)) == 0);
  }
  { Rig r;                                                                      // أثناء الدوران لا رسم
    r.hold(400, 3, 200, 0, 90, 24, 0, 0);
    uint32_t rv = r.mp.rev();
    r.hold(1000, 3, 50, 0, 90, 24 | 32, 0, 0);
    CHECK(r.cellCode(0, 58) == 0); (void)rv;
    // دوران سريع بلا علم الدوران (أكثر من 45°/ث) لا يُرسم أيضًا
    for (int k = 0; k < 20; k++) r.feed(frame(3, 50, k * 50, 90, 24, 0, 0));    // 100°/ث
    CHECK(r.mp.rev() - rv < 30);
  }
  { Rig r;                                                                      // خارج وضع التجنّب: لا رسم لكن الموضع يتابَع
    r.hold(1000, 1, 80, 0, 90, 24, 0, 0);
    CHECK(r.cellCode(0, 88) == 0 && !r.mp.active());
    r.hold(2000, 1, 200, 0, 90, 24, 130, 130);
    CHECK(r.mp.y() > 40);
  }
}

static void test_lifecycle() {
  SECTION("new map / lifted / clear");
  Rig r;
  r.hold(1000, 3, 100, 0, 90, 24, 0, 0);
  uint32_t rev1 = r.mp.rev();
  CHECK(r.cellCode(0, 108) == 3);
  r.hold(1000, 0, 100, 0, 90, 24, 0, 0);                                         // خروج من الوضع
  r.hold(1000, 3, 100, 0, 90, 24, 0, 0);                                         // وعودة: الخريطة نفسها تكمل
  CHECK(r.cellCode(0, 108) == 3);
  r.hold(500, 3, 0, 0, 90, 24 | 1, 0, 0);                                        // رُفع
  uint8_t buf[64]; r.mp.write(buf, sizeof buf, 0);
  CHECK(buf[3] & 2);
  CHECK(r.cellCode(0, 108) == 3);                                                // ما زالت معروضة حتى يُنزل
  // أُنزل أمام فراغ ⇒ خريطة جديدة: الجدار القديم (مشبع 100) يختفي ، ولا يبقى من المسار إلا نقطة البداية.
  // (لو بقيت الخريطة القديمة لنزل الجدار إلى 94 فقط وبقي «عائقًا»)
  r.hold(100, 3, 200, 0, 90, 24, 0, 0);
  CHECK(r.cellCode(0, 108) == 0 && r.mp.pathCount() <= 1 && r.mp.rev() > rev1);
  r.mp.write(buf, sizeof buf, 0); CHECK(!(buf[3] & 2));
  r.hold(1000, 3, 100, 0, 90, 24, 0, 0);
  CHECK(r.cellCode(0, 108) == 3);
  uint32_t rv = r.mp.rev();
  r.mp.clear();                                                                  // «خريطة جديدة» من التطبيق
  CHECK(r.mp.rev() == rv + 1 && r.cellCode(0, 108) == 0 && r.mp.x() == 0);
}

static void test_write() {
  SECTION("binary format");
  Rig r;
  std::vector<uint8_t> out(Mapper::maxBytes(SIDE));
  size_t n = r.mp.write(out.data(), out.size(), 0xFFFFFFFFu);
  CHECK(n == HEADER_BYTES && out[0] == 'N' && out[1] == 'M' && out[2] == 1 && out[3] == 0 && u16(&out[22]) == 0);
  r.hold(500, 3, 100, 0, 90, 24, 0, 0);
  r.hold(4000, 3, 200, 300, 90, 24, 130, 130);                                   // 30° يمينًا
  n = r.mp.write(out.data(), out.size(), 0xFFFFFFFFu);
  uint16_t w = u16(&out[22]), h = u16(&out[24]), np = u16(&out[26]);
  CHECK(out[3] == (1 | 4) && u32(&out[4]) == r.mp.rev() && out[8] == CELL_CM && u16(&out[10]) == SIDE);
  CHECK(n == HEADER_BYTES + np * 4u + ((size_t)w * h + 3) / 4);
  NEAR(i16(&out[12]), r.mp.x(), 0.6); NEAR(i16(&out[14]), r.mp.y(), 0.6);
  NEAR(u16(&out[16]), 300, 1);
  CHECK(np > 10 && np == r.mp.pathCount());
  // آخر نقطة مسار قريبة من الموضع ، والنقاط تبعد 5 سم أو أكثر عن بعضها
  int16_t lx = i16(&out[HEADER_BYTES + (np - 1) * 4]), ly = i16(&out[HEADER_BYTES + (np - 1) * 4 + 2]);
  CHECK(fabsf(lx - r.mp.x()) < 6 && fabsf(ly - r.mp.y()) < 6);
  // المربعات المعبّأة = cellAt
  size_t k = HEADER_BYTES + np * 4u; uint16_t i0 = u16(&out[18]), j0 = u16(&out[20]); bool same = true;
  for (uint16_t jj = 0, c = 0; jj < h; jj++) for (uint16_t ii = 0; ii < w; ii++, c++)
    if (((out[k + c / 4] >> ((c % 4) * 2)) & 3) != Mapper::code(r.mp.cellAt(i0 + ii, j0 + jj))) same = false;
  CHECK(same);
  // لا جديد ⇒ الترويسة وحدها (والموضع)
  n = r.mp.write(out.data(), out.size(), r.mp.rev());
  CHECK(n == HEADER_BYTES && u16(&out[22]) == 0 && u16(&out[26]) == 0 && u32(&out[4]) == r.mp.rev());
  // ذاكرة صغيرة: يُختصر المسار ثم تُحذف المربعات ، ولا كتابة خارج الحدود
  std::vector<uint8_t> small(HEADER_BYTES + 40 + 8, 0xEE);
  n = r.mp.write(small.data(), HEADER_BYTES + 40, 0xFFFFFFFFu);
  CHECK(n <= HEADER_BYTES + 40 && small[HEADER_BYTES + 40] == 0xEE);
  CHECK(r.mp.write(small.data(), HEADER_BYTES - 1, 0) == 0);
}

static void test_path_ring() {
  SECTION("path ring buffer");
  Rig r;
  r.hold(100, 3, 200, 0, 90, 24, 0, 0);
  r.mp.setTopSpeed(250);
  // نحو 12.5 سم في كل إطار ⇒ نقطة مسار لكل إطار (أقصى حد) ؛ 60 ثانية = 1200 إطار > 1024 نقطة (نحو 150 م)
  r.hold(60000, 3, 200, 0, 90, 24, 255, 255);
  CHECK(r.mp.pathCount() == PATH_POINTS);
  std::vector<uint8_t> out(Mapper::maxBytes(SIDE));
  size_t n = r.mp.write(out.data(), out.size(), 0xFFFFFFFFu); (void)n;
  uint16_t np = u16(&out[26]);
  bool rising = true;
  for (uint16_t q = 1; q < np; q++) if (i16(&out[HEADER_BYTES + q * 4 + 2]) <= i16(&out[HEADER_BYTES + (q - 1) * 4 + 2])) rising = false;
  CHECK(np == PATH_POINTS && rising);                                            // الأحدث بترتيبها الزمني
  // الشبكة 12.8 م: ما خرج عنها لا يُكتب (ولا انهيار)
  CHECK(r.mp.y() > 6400);
}

static int replay(const char* in, const char* outPath) {
  FILE* f = fopen(in, "rb");
  if (!f) { perror(in); return 2; }
  Rig r; r.t = 0;
  char line[512];
  while (fgets(line, sizeof line, f)) {
    size_t n = strlen(line);
    while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    r.feed(std::string(line, n));
  }
  fclose(f);
  std::vector<uint8_t> out(Mapper::maxBytes(SIDE));
  size_t n = r.mp.write(out.data(), out.size(), 0xFFFFFFFFu);
  FILE* o = fopen(outPath, "wb");
  if (!o) { perror(outPath); return 2; }
  fwrite(out.data(), 1, n, o); fclose(o);
  printf("%zu bytes, x=%.1f y=%.1f heading=%.1f path=%u rev=%u\n", n, r.mp.x(), r.mp.y(), r.mp.heading(), r.mp.pathCount(), (unsigned)r.mp.rev());
  return 0;
}

int main(int argc, char** argv) {
  if (argc == 4 && std::string(argv[1]) == "--replay") return replay(argv[2], argv[3]);
  test_parse(); test_speed(); test_motion(); test_sonar(); test_lifecycle(); test_write(); test_path_ring();
  printf("\n==== %d passed, %d failed ====\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
