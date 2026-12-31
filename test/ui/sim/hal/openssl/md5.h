#pragma once

#include <cmath>
#include <string>

#include "sha.h"

// MD5Builder hashes small strings, so the message is kept until the end.
struct MD5_CTX {
  std::string message;
};

inline int MD5_Init(MD5_CTX* ctx) {
  ctx->message.clear();
  return 1;
}

inline int MD5_Update(MD5_CTX* ctx, const void* data, size_t len) {
  ctx->message.append(static_cast<const char*>(data), len);
  return 1;
}

inline int MD5_Final(unsigned char* out, MD5_CTX* ctx) {
  static constexpr int SHIFTS[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  compat_digest::forEachBlock(
      reinterpret_cast<const uint8_t*>(ctx->message.data()), ctx->message.size(), false, [&h](const uint8_t* p) {
        uint32_t w[16];
        for (int i = 0; i < 16; ++i) {
          w[i] = uint32_t{p[4 * i + 3]} << 24 | uint32_t{p[4 * i + 2]} << 16 | uint32_t{p[4 * i + 1]} << 8 | p[4 * i];
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (int i = 0; i < 64; ++i) {
          uint32_t f;
          int g;
          if (i < 16) {
            f = (b & c) | (~b & d), g = i;
          } else if (i < 32) {
            f = (d & b) | (~d & c), g = (5 * i + 1) % 16;
          } else if (i < 48) {
            f = b ^ c ^ d, g = (3 * i + 5) % 16;
          } else {
            f = c ^ (b | ~d), g = (7 * i) % 16;
          }
          const auto k = static_cast<uint32_t>(std::floor(std::fabs(std::sin(i + 1.0)) * 4294967296.0));
          const uint32_t t = a + f + k + w[g];
          a = d, d = c, c = b;
          b += compat_digest::rotl(t, SHIFTS[i / 16][i % 4]);
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d;
      });
  for (int i = 0; i < 16; ++i) out[i] = static_cast<unsigned char>(h[i / 4] >> (8 * (i % 4)));
  return 1;
}
