/**
 * @file service_sha256.c
 * @brief Software SHA-256 per NIST FIPS 180-4 (sections 4.2.2, 5.1.1, 5.3.3, 6.2).
 */

#include "service_hooks_cfg.h"
#include "service_sha256.h"

#include <stddef.h>

#define SHA_BLOCK_BYTES   (64u)
#define SHA_WORDS         (8u)
#define SHA_SCHEDULE      (64u)

/* FIPS 180-4 section 4.2.2: first 32 bits of the fractional parts of the cube roots of the first 64 primes. */
static const uint32_t s_k[SHA_SCHEDULE] = {
    0x428A2F98u, 0x71374491u, 0xB5C0FBCFu, 0xE9B5DBA5u, 0x3956C25Bu, 0x59F111F1u, 0x923F82A4u, 0xAB1C5ED5u,
    0xD807AA98u, 0x12835B01u, 0x243185BEu, 0x550C7DC3u, 0x72BE5D74u, 0x80DEB1FEu, 0x9BDC06A7u, 0xC19BF174u,
    0xE49B69C1u, 0xEFBE4786u, 0x0FC19DC6u, 0x240CA1CCu, 0x2DE92C6Fu, 0x4A7484AAu, 0x5CB0A9DCu, 0x76F988DAu,
    0x983E5152u, 0xA831C66Du, 0xB00327C8u, 0xBF597FC7u, 0xC6E00BF3u, 0xD5A79147u, 0x06CA6351u, 0x14292967u,
    0x27B70A85u, 0x2E1B2138u, 0x4D2C6DFCu, 0x53380D13u, 0x650A7354u, 0x766A0ABBu, 0x81C2C92Eu, 0x92722C85u,
    0xA2BFE8A1u, 0xA81A664Bu, 0xC24B8B70u, 0xC76C51A3u, 0xD192E819u, 0xD6990624u, 0xF40E3585u, 0x106AA070u,
    0x19A4C116u, 0x1E376C08u, 0x2748774Cu, 0x34B0BCB5u, 0x391C0CB3u, 0x4ED8AA4Au, 0x5B9CCA4Fu, 0x682E6FF3u,
    0x748F82EEu, 0x78A5636Fu, 0x84C87814u, 0x8CC70208u, 0x90BEFFFAu, 0xA4506CEBu, 0xBEF9A3F7u, 0xC67178F2u
};

static uint32_t sha_rotr(uint32_t x, uint32_t n)
{
    return (x >> n) | (x << (32u - n));
}

static void sha_compress(uint32_t h[SHA_WORDS], const uint8_t block[SHA_BLOCK_BYTES])
{
    uint32_t w[SHA_SCHEDULE];
    const uint32_t w_count = (uint32_t)(sizeof(w) / sizeof(w[0]));

    _Static_assert((sizeof(w) / sizeof(w[0])) == 64u, "SHA-256 schedule has 64 words");
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t d;
    uint32_t e;
    uint32_t f;
    uint32_t g;
    uint32_t hh;
    uint32_t t;

    for (t = 0u; t < 16u; t++) {
        uint32_t i = t * 4u;
        w[t] = ((uint32_t)block[i] << 24) | ((uint32_t)block[i + 1u] << 16) |
               ((uint32_t)block[i + 2u] << 8) | (uint32_t)block[i + 3u];
    }
    for (t = 16u; t < w_count; t++) {
        uint32_t s0 = sha_rotr(w[t - 15u], 7u) ^ sha_rotr(w[t - 15u], 18u) ^ (w[t - 15u] >> 3);
        uint32_t s1 = sha_rotr(w[t - 2u], 17u) ^ sha_rotr(w[t - 2u], 19u) ^ (w[t - 2u] >> 10);
        w[t] = w[t - 16u] + s0 + w[t - 7u] + s1;
    }

    a = h[0];
    b = h[1];
    c = h[2];
    d = h[3];
    e = h[4];
    f = h[5];
    g = h[6];
    hh = h[7];

    for (t = 0u; t < w_count; t++) {
        uint32_t s1 = sha_rotr(e, 6u) ^ sha_rotr(e, 11u) ^ sha_rotr(e, 25u);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = hh + s1 + ch + s_k[t] + w[t];
        uint32_t s0 = sha_rotr(a, 2u) ^ sha_rotr(a, 13u) ^ sha_rotr(a, 22u);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;

        hh = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;

    /* Clear the schedule copy (token-derived data). */
    for (t = 0u; t < w_count; t++) {
        ((volatile uint32_t *)w)[t] = 0u; /* volatile: keep the wipe of token-derived data */
    }
}

bool service_sha256(const uint8_t *msg, uint32_t len, uint8_t out[SERVICE_SHA256_DIGEST_BYTES])
{
    /* Padded message: at most 128 + 1 + pad + 8 <= 192 bytes (3 blocks). */
    uint8_t buf[192];

    _Static_assert(sizeof(buf) == 192u, "SHA-256 padded buffer is 192 bytes");
    bool ok = true;

    if ((out == NULL) || (len > SERVICE_SHA256_MAX_MSG_BYTES) || ((msg == NULL) && (len > 0u))) {
        ok = false;
    } else {
        uint32_t total;
        uint32_t i;
        uint64_t bits;
        /* FIPS 180-4 section 5.3.3 initial hash value. */
        uint32_t h[SHA_WORDS] = {
                0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
                0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u
        };

        for (i = 0u; i < (uint32_t)sizeof(buf); i++) {
            buf[i] = 0u;
        }
        for (i = 0u; i < len; i++) {
            buf[i] = msg[i];
        }
        buf[len] = 0x80u;
        total = len + 1u;
        while ((total % SHA_BLOCK_BYTES) != 56u) {
            total++;
        }
        bits = (uint64_t)len * 8u;
        for (i = 0u; i < 8u; i++) {
            uint32_t shift = 56u - (8u * i);

            buf[total + i] = (uint8_t)(bits >> shift);
        }
        total += 8u;

        for (i = 0u; i < total; i += SHA_BLOCK_BYTES) {
            sha_compress(h, &buf[(size_t)i]);
        }
        for (i = 0u; i < SHA_WORDS; i++) {
            out[(size_t)i * 4u] = (uint8_t)(h[i] >> 24);
            out[((size_t)i * 4u) + 1u] = (uint8_t)(h[i] >> 16);
            out[((size_t)i * 4u) + 2u] = (uint8_t)(h[i] >> 8);
            out[((size_t)i * 4u) + 3u] = (uint8_t)h[i];
        }
        for (i = 0u; i < (uint32_t)sizeof(buf); i++) {
            buf[i] = 0u;
        }
    }
    return ok;
}

bool service_sha256_ct_equal(const uint8_t a[SERVICE_SHA256_DIGEST_BYTES],
                             const uint8_t b[SERVICE_SHA256_DIGEST_BYTES])
{
    bool eq = false;

    if ((a != NULL) && (b != NULL)) {
        uint32_t diff = 0u;
        uint32_t i;

        for (i = 0u; i < SERVICE_SHA256_DIGEST_BYTES; i++) {
            diff |= (uint32_t)(a[i] ^ b[i]);
        }
        eq = (diff == 0u);
    }
    return eq;
}
