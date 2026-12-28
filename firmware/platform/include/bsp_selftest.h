#ifndef KDI1_BSP_SELFTEST_H
#define KDI1_BSP_SELFTEST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * KDI-1 WP1 Startup & Runtime Self-Tests (Architecture v1.3 Decision D3)
 *
 * Mechanisms (ISO 26262-5 Annex D, own implementation, no X-CUBE-STL):
 *   1. CPU core register & ALU pattern test (bitwise/arithmetic/shift/complement).
 *   2. Flash CRC-32 (IEEE 802.3 poly 0x04C11DB7, init 0xFFFFFFFF; startup full,
 *      runtime incremental chunked). Hardware CRC unit at 0x58024C00 (RM0468 Table 7).
 *   3. RAM March C- test on caller-supplied safety RAM word buffer (destructive
 *      startup variant with save/restore per word for runtime incremental variant).
 *   4. HSE vs LSI clock cross-check using measured timer tick ratio against
 *      DS13313 Table 38 LSI bounds (29.4 kHz - 33.6 kHz).
 */

#define BSP_CRC_BASE_ADDR           (0x58024C00u) /* RM0468 Rev 3 Table 7 */
#define BSP_SELFTEST_CRC32_POLY     (0xEDB88320u) /* Reflected IEEE 802.3 */
#define BSP_SELFTEST_CRC32_INIT     (0xFFFFFFFFu)

typedef enum {
    BSP_ST_PENDING = 0u,
    BSP_ST_PASS    = 1u,
    BSP_ST_FAIL    = 2u
} bsp_st_status_t;

typedef struct {
    bool cpu_alu_ok;
    bool flash_crc_ok;
    bool ram_march_c_ok;
    bool clock_xcheck_ok;
    bool all_passed;
} bsp_selftest_report_t;

/* Individual D3 self-test primitives (host-testable with fault injection) */
bool     bsp_selftest_cpu_alu(uint32_t seed);
uint32_t bsp_selftest_crc32_update(uint32_t crc_acc, const uint8_t *data, size_t len);
bool     bsp_selftest_flash_crc(const uint8_t *flash_base, size_t len, uint32_t expected_crc);
bool     bsp_selftest_ram_march_c(uint32_t *ram_words, size_t word_count);
bool     bsp_selftest_clock_xcheck(uint32_t hse_ticks, uint32_t lsi_ticks,
                                   uint32_t hse_hz, uint32_t lsi_min_hz, uint32_t lsi_max_hz);

/* Startup full self-test suite (runs synchronously before scheduler start) */
bool bsp_selftest_run_startup(const uint8_t *flash_base, size_t flash_len, uint32_t expected_crc,
                              uint32_t *ram_words, size_t ram_word_count,
                              uint32_t hse_ticks, uint32_t lsi_ticks,
                              bsp_selftest_report_t *report);

/* Runtime incremental self-test step (bounded O(chunk_bytes) per call) */
void            bsp_selftest_runtime_init(const uint8_t *flash_base, size_t flash_len,
                                          uint32_t expected_crc, uint32_t *ram_words,
                                          size_t ram_word_count);
bsp_st_status_t bsp_selftest_runtime_step(size_t flash_chunk_bytes, size_t ram_chunk_words);

bool            bsp_selftest_startup_passed(void);
bsp_st_status_t bsp_selftest_runtime_get_status(void);

#endif /* KDI1_BSP_SELFTEST_H */
