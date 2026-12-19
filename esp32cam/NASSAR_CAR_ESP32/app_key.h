/*
 * app_key.h — مفتاح التطبيق: التطبيق وحده يقود الروبوت ، والمتصفح للمشاهدة فقط.
 *
 *  المفتاح = أول 16 بايتًا من SHA-256("NASSAR_CAR app key v1|" + كلمة سر الشبكة) ، 32 حرفًا ست عشريًا صغيرًا.
 *  يحسبه تطبيق أندرويد عند بنائه (android/app/build.gradle بالصيغة نفسها) ويرسله مع طلباته ، ويحسبه الروبوت عند
 *  الإقلاع. لا يكشف كلمة السر ، ولا يعرفه المتصفح.
 *
 *  C++ صِرف (بلا Arduino ولا mbedtls: مكتبة mbedtls 4 في النواة 4.0 لم تعد تعرض دوال SHA القديمة) ، فيُختبر على
 *  الكمبيوتر بمتجهات الاختبار الرسمية (tests/appkey).
 */
#ifndef NASSAR_APP_KEY_H
#define NASSAR_APP_KEY_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace nk {

static const char KEY_SALT[] = "NASSAR_CAR app key v1|";
static const size_t KEY_CHARS = 32;

// SHA-256 (FIPS 180-4)
class Sha256 {
 public:
  Sha256() { reset(); }

  void reset() {
    static const uint32_t H0[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                   0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    memcpy(h_, H0, sizeof h_);
    bytes_ = 0;
    fill_ = 0;
  }

  void update(const void* data, size_t n) {
    const uint8_t* p = (const uint8_t*)data;
    bytes_ += n;
    while (n--) {
      buf_[fill_++] = *p++;
      if (fill_ == 64) {
        block(buf_);
        fill_ = 0;
      }
    }
  }

  void finish(uint8_t out[32]) {
    const uint64_t bits = bytes_ * 8u;
    buf_[fill_++] = 0x80;
    if (fill_ > 56) {
      while (fill_ < 64) buf_[fill_++] = 0;
      block(buf_);
      fill_ = 0;
    }
    while (fill_ < 56) buf_[fill_++] = 0;
    for (int i = 0; i < 8; i++) buf_[56 + i] = (uint8_t)(bits >> (56 - 8 * i));
    block(buf_);
    for (int i = 0; i < 8; i++) {
      out[4 * i] = (uint8_t)(h_[i] >> 24);
      out[4 * i + 1] = (uint8_t)(h_[i] >> 16);
      out[4 * i + 2] = (uint8_t)(h_[i] >> 8);
      out[4 * i + 3] = (uint8_t)h_[i];
    }
    reset();
  }

 private:
  static uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

  void block(const uint8_t* b) {
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
      w[i] = (uint32_t)b[4 * i] << 24 | (uint32_t)b[4 * i + 1] << 16 | (uint32_t)b[4 * i + 2] << 8 | b[4 * i + 3];
    for (int i = 16; i < 64; i++) {
      const uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], bb = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
    for (int i = 0; i < 64; i++) {
      const uint32_t t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
      const uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & bb) ^ (a & c) ^ (bb & c));
      h = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = bb;
      bb = a;
      a = t1 + t2;
    }
    h_[0] += a;
    h_[1] += bb;
    h_[2] += c;
    h_[3] += d;
    h_[4] += e;
    h_[5] += f;
    h_[6] += g;
    h_[7] += h;
  }

  uint32_t h_[8];
  uint64_t bytes_;
  uint8_t buf_[64];
  size_t fill_;
};

// مفتاح التطبيق من كلمة سر الشبكة (قد تكون "" لشبكة مفتوحة) ← out[33] منتهٍ بصفر
inline void appKey(const char* password, char out[KEY_CHARS + 1]) {
  Sha256 s;
  s.update(KEY_SALT, sizeof(KEY_SALT) - 1);
  if (password) s.update(password, strlen(password));
  uint8_t d[32];
  s.finish(d);
  static const char kHexDigits[] = "0123456789abcdef";   // ليس HEX: اسم ماكرو في Arduino (Print.h)
  for (size_t i = 0; i < KEY_CHARS / 2; i++) {
    out[2 * i] = kHexDigits[d[i] >> 4];
    out[2 * i + 1] = kHexDigits[d[i] & 15];
  }
  out[KEY_CHARS] = 0;
}

// مقارنة بزمن ثابت للأحرف الـ32 (لا تكشف مدة المقارنة كم حرفًا صحيحًا) ؛ given قد يكون nullptr
inline bool keyMatches(const char* expect, const char* given) {
  if (!expect || !given) return false;
  uint8_t diff = 0;
  for (size_t i = 0; i < KEY_CHARS; i++) {
    if (!given[i]) return false;
    diff |= (uint8_t)(expect[i] ^ given[i]);
  }
  return diff == 0 && given[KEY_CHARS] == 0;
}

}  // namespace nk

#endif
