// اختبارات مفتاح التطبيق app_key.h (الملف نفسه الذي يُرفع إلى ESP32): SHA-256 بمتجهات الاختبار الرسمية وأطوال حدود الكتلة،
// والمفتاح المشتق من كلمة السر (القيم المتوقعة من hashlib في بايثون ، وهي ما يحسبه build.gradle للتطبيق أيضًا) ، والمقارنة.
#include "app_key.h"
#include <stdio.h>
#include <string>

using namespace nk;

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define SECTION(n) printf("[%s]\n", n)

static std::string hex(const uint8_t* d, size_t n) {
  static const char H[] = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; i++) { s += H[d[i] >> 4]; s += H[d[i] & 15]; }
  return s;
}
static std::string sha(const std::string& in) {
  Sha256 s; s.update(in.data(), in.size());
  uint8_t d[32]; s.finish(d);
  return hex(d, 32);
}
static std::string key(const char* pw) { char k[KEY_CHARS + 1]; appKey(pw, k); return k; }

int main() {
  SECTION("SHA-256 official vectors");
  CHECK(sha("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(sha("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  {
    Sha256 s; std::string a(1000, 'a');
    for (int i = 0; i < 1000; i++) s.update(a.data(), a.size());   // مليون حرف a
    uint8_t d[32]; s.finish(d);
    CHECK(hex(d, 32) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  }

  SECTION("block-boundary lengths");
  CHECK(sha(std::string(55, 'x')) == "d5e285683cd4efc02d021a5c62014694958901005d6f71e89e0989fac77e4072");
  CHECK(sha(std::string(56, 'x')) == "04c26261370ee7541549d16dee320c723e3fd14671e66a099afe0a377c16888e");
  CHECK(sha(std::string(63, 'x')) == "75220b47218278e656f2013bb8f0c455a25eaf01e86c64924e9d48d89776d6f2");
  CHECK(sha(std::string(64, 'x')) == "7ce100971f64e7001e8fe5a51973ecdfe1ced42befe7ee8d5fd6219506b5393c");
  CHECK(sha(std::string(65, 'x')) == "9537c5fdf120482f7d58d25e9ed583f52c02b4e304ea814db1633ad565aed7e9");
  CHECK(sha(std::string(119, 'x')) == "000b48d4edf0fa7bee3c6236ecd2785baa5db4eeb8bb54341b029e0d9fa5fb0c");
  CHECK(sha(std::string(120, 'x')) == "13f05a0b594787f5ecd315edc96141bd3243203d1b7d4f0836f37308b276ba98");
  CHECK(sha(std::string(1000, 'x')) == "44f8354494a5ba03ba1792a8d3e9c534c47a9181980fde7a3f44b06ef2ae7c7f");
  {   // نفس النتيجة إن جاءت البيانات قطعًا ، والكائن يعود صالحًا بعد finish
    Sha256 s; std::string a(130, 'x');
    s.update(a.data(), 1); s.update(a.data() + 1, 62); s.update(a.data() + 63, 2); s.update(a.data() + 65, 0); s.update(a.data() + 65, 65);
    uint8_t d[32]; s.finish(d);
    Sha256 t; t.update(a.data(), a.size()); uint8_t e[32]; t.finish(e);
    CHECK(hex(d, 32) == hex(e, 32));
    s.update("abc", 3); s.finish(d);
    CHECK(hex(d, 32) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  }

  SECTION("app key");
  CHECK(key("") == "d5cf2245a42f46b70a0cb153b64c6aa6");
  CHECK(key("secret-pass") == "6ad1aedb5e46bb32e6cd299de9b874fd");
  CHECK(key("Pass with spaces 123") == "771182f36e2c4b909aedd2544b64915e");
  CHECK(key(nullptr) == key(""));
  CHECK(key("secret-pass").size() == KEY_CHARS);

  SECTION("keyMatches");
  const std::string k = key("secret-pass");
  CHECK(keyMatches(k.c_str(), k.c_str()));
  CHECK(!keyMatches(k.c_str(), nullptr));
  CHECK(!keyMatches(k.c_str(), ""));
  CHECK(!keyMatches(k.c_str(), k.substr(0, 31).c_str()));                 // أقصر
  CHECK(!keyMatches(k.c_str(), (k + "0").c_str()));                       // أطول
  std::string bad = k; bad[31] = bad[31] == 'a' ? 'b' : 'a';
  CHECK(!keyMatches(k.c_str(), bad.c_str()));                              // آخر حرف
  bad = k; bad[0] = bad[0] == 'a' ? 'b' : 'a';
  CHECK(!keyMatches(k.c_str(), bad.c_str()));                              // أول حرف
  std::string up = k; for (auto& c : up) if (c >= 'a' && c <= 'f') c = (char)(c - 32);
  CHECK(up == k || !keyMatches(k.c_str(), up.c_str()));                    // الأحرف الكبيرة مفتاح آخر

  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
