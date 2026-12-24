// SPDX-License-Identifier: GPL-3.0-or-later
/* sha1.h - which file is this? */
#ifndef SHA1_H
#define SHA1_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static inline void sha1_block(uint32_t s[5], const uint8_t *p)
{
    uint32_t w[80], a = s[0], b = s[1], c = s[2], d = s[3], e = s[4], t;
    int i;
#define SHA1_ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))
    for (i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (; i < 80; i++) { t = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16]; w[i] = SHA1_ROL(t, 1); }
    for (i = 0; i < 80; i++) {
        t = SHA1_ROL(a, 5) + e + w[i] + (i < 20 ? ((b & c) | (~b & d)) + 0x5a827999u : i < 40 ? (b ^ c ^ d) + 0x6ed9eba1u :
                                         i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8f1bbcdcu : (b ^ c ^ d) + 0xca62c1d6u);
        e = d; d = c; c = SHA1_ROL(b, 30); b = a; a = t;
    }
#undef SHA1_ROL
    s[0] += a; s[1] += b; s[2] += c; s[3] += d; s[4] += e;
}
static inline void sha1(const void *data, size_t n, uint8_t h[20])
{
    uint32_t s[5] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u, 0xc3d2e1f0u};
    const uint8_t *p = data;
    const uint64_t bits = (uint64_t)n * 8;
    uint8_t end[128] = {0};
    size_t k;
    int i;
    for (; n >= 64; n -= 64, p += 64) sha1_block(s, p);
    if (n) memcpy(end, p, n);
    end[n] = 0x80;
    k = n < 56 ? 64 : 128;
    for (i = 0; i < 8; i++) end[k - 1 - (size_t)i] = (uint8_t)(bits >> 8 * i);
    sha1_block(s, end);
    if (k == 128) sha1_block(s, end + 64);
    for (i = 0; i < 20; i++) h[i] = (uint8_t)(s[i / 4] >> (24 - i % 4 * 8));
}
static inline void sha1_text(const void *d, size_t n, char hex[41])
{
    uint8_t h[20];
    int i;
    sha1(d, n, h);
    for (i = 0; i < 20; i++) snprintf(hex + i * 2, 3, "%02x", h[i]);
}
#endif
