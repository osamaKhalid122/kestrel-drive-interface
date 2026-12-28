#ifndef KDI1_SERVICE_SHA256_H
#define KDI1_SERVICE_SHA256_H

/**
 * @file service_sha256.h
 * @brief WP6 software SHA-256 (FIPS 180-4) for the D7 unlock credential.
 *
 * Lead ruling (WP6 ruling 1): unlock hash is SHA-256 in software over the raw
 * token bytes, no salt, no hardware hash block. Static memory only.
 * Reference: NIST FIPS 180-4, sections 4.2.2, 5.1.1, 5.3.3, 6.2.
 */

#include <stdbool.h>
#include <stdint.h>

/** @brief SHA-256 digest length in bytes (FIPS 180-4 section 6.2). */
#define SERVICE_SHA256_DIGEST_BYTES (32u)

/** @brief Longest message accepted by service_sha256() (bytes). */
#define SERVICE_SHA256_MAX_MSG_BYTES (128u)

/**
 * @brief Compute SHA-256 over len bytes of msg.
 * @param msg  Input bytes (may be NULL only when len == 0).
 * @param len  Input length, 0..SERVICE_SHA256_MAX_MSG_BYTES.
 * @param out  32-byte digest output (non-null).
 * @return true on success; false on bad parameters (out untouched).
 * @context service task. Non-blocking, bounded.
 */
bool service_sha256(const uint8_t *msg, uint32_t len, uint8_t out[SERVICE_SHA256_DIGEST_BYTES]);

/**
 * @brief Constant-time equality of two 32-byte digests.
 *
 * Always examines all 32 bytes; no early exit (Lead ruling 1).
 */
bool service_sha256_ct_equal(const uint8_t a[SERVICE_SHA256_DIGEST_BYTES],
                             const uint8_t b[SERVICE_SHA256_DIGEST_BYTES]);

#endif /* KDI1_SERVICE_SHA256_H */
