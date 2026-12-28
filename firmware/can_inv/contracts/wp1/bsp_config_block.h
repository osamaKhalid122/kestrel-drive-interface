#ifndef KDI1_BSP_CONFIG_BLOCK_H
#define KDI1_BSP_CONFIG_BLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * KDI-1 CRC-Protected Flash Configuration Block Layout & Loader Contract
 *
 * Citations:
 *   - RM0468 Rev 3 Section 4.3.1 & 4.3.3: STM32H723VGT6 Flash Sector 7 is 128 KB
 *     (0x080E0000 - 0x080FFFFF); minimum program unit is one 256-bit (32-byte)
 *     Flash word protected by 10-bit ECC.
 *   - Architecture v1.5 Section 9 & D11: one-point VBAT bring-up calibration stores
 *     a gain correction factor in the CRC-protected flash config block; uncalibrated
 *     units use the nominal 20.6078 ratio and report "uncalibrated".
 *   - Architecture v1.5 Section 22.1 & D7: CAN bitrate/FD default (500 kbit/s classic)
 *     and service-port unlock token stored in the CRC-protected config block.
 *
 * Byte Order & Integrity Specification (WP1-07):
 *   - Endianness : Little-endian (ARMv7-M Cortex-M7 native).
 *   - CRC-32     : IEEE 802.3 / Ethernet CRC-32 over raw bytes [0x00..0x3B] (60 bytes):
 *                    * Polynomial (normal)    : 0x04C11DB7
 *                    * Polynomial (reflected) : 0xEDB88320
 *                    * Initial value          : 0xFFFFFFFF
 *                    * Reflect input / output : true / true
 *                    * Final XOR (xorout)     : 0xFFFFFFFF
 *                    * Standard check vector  : "123456789" -> 0xCBF43926
 *                    * Nominal default block  : 0x83B2FEF1 (magic=0x4B444931, version=1,
 *                      flags=0, vbat_gain_ppm=1000000, can_bitrate_bps=500000, rest 0).
 *
 * Layout (64 bytes = 2 x 32-byte STM32H723 ECC Flash words):
 *   Offset 0x00 ( 4 B): magic               (0x4B444931 = "KDI1")
 *   Offset 0x04 ( 2 B): version             (1)
 *   Offset 0x06 ( 2 B): flags               (bit 0: VBAT one-point calibration valid)
 *   Offset 0x08 ( 4 B): vbat_gain_ppm       (nominal 1000000 = 1.000000x; arch v1.5 Sec 9/D11)
 *   Offset 0x0C ( 4 B): can_bitrate_bps     (default 500000; arch v1.5 Sec 22.1)
 *   Offset 0x10 ( 1 B): can_fd_enable       (0 = classic CAN default)
 *   Offset 0x11 ( 3 B): rsvd0[3]            (zero-filled, covered by CRC)
 *   Offset 0x14 (32 B): unlock_token_hash   (service-port unlock credential; D7)
 *   Offset 0x34 ( 8 B): rsvd1[8]            (zero-filled expansion, covered by CRC)
 *   Offset 0x3C ( 4 B): crc32               (IEEE 802.3 CRC-32 over bytes 0x00..0x3B = 60 B)
 */

#define BSP_FLASH_CFG_BASE_ADDR       (0x080E0000u) /* RM0468 Sector 7 base */
#define BSP_FLASH_CFG_SECTOR_BYTES    (131072u)     /* 128 KB sector */
#define BSP_FLASH_CFG_WORD_ALIGN      (32u)         /* 256-bit ECC Flash word */
#define BSP_FLASH_CFG_MAGIC           (0x4B444931u) /* "KDI1" */
#define BSP_FLASH_CFG_VERSION         (1u)
#define BSP_CFG_FLAG_VBAT_CAL_VALID   (0x0001u)
#define BSP_CFG_VBAT_GAIN_NOMINAL_PPM (1000000u)    /* 1.000000x nominal 20.6078 ratio */
#define BSP_CFG_CAN_BITRATE_DEFAULT   (500000u)     /* 500 kbit/s classic CAN default */
#define BSP_CFG_CRC_PAYLOAD_BYTES     (60u)         /* Offsets 0x00..0x3B */

typedef struct {
    uint32_t magic;                 /* 0x00 */
    uint16_t version;               /* 0x04 */
    uint16_t flags;                 /* 0x06 */
    uint32_t vbat_gain_ppm;         /* 0x08 */
    uint32_t can_bitrate_bps;       /* 0x0C */
    uint8_t  can_fd_enable;         /* 0x10 */
    uint8_t  rsvd0[3];              /* 0x11 */
    uint8_t  unlock_token_hash[32]; /* 0x14 */
    uint8_t  rsvd1[8];              /* 0x34 */
    uint32_t crc32;                 /* 0x3C: covers offsets 0x00..0x3B (60 bytes) */
} bsp_flash_cfg_block_t;

#if defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 201112L)
_Static_assert(sizeof(bsp_flash_cfg_block_t) == 64u,
               "bsp_flash_cfg_block_t must be 64 bytes (2 x 32-byte ECC flash words)");
_Static_assert(offsetof(bsp_flash_cfg_block_t, vbat_gain_ppm) == 8u,
               "vbat_gain_ppm must sit at offset 0x08");
_Static_assert(offsetof(bsp_flash_cfg_block_t, crc32) == 60u,
               "crc32 must sit at offset 0x3C covering bytes 0x00..0x3B");
#endif

/*
 * Populate out with the fail-safe nominal default configuration block and valid CRC-32.
 * @context Privileged pre-scheduler init, task context, or host test. Non-blocking, O(1).
 */
void bsp_config_block_default(bsp_flash_cfg_block_t *out);

/*
 * Compute IEEE 802.3 CRC-32 over the 60-byte payload (offsets 0x00..0x3B) of blk.
 * @context Privileged init, task context, or host test. Pure, non-blocking.
 */
uint32_t bsp_config_block_crc32(const bsp_flash_cfg_block_t *blk);

/*
 * Validate magic, version, and IEEE 802.3 CRC-32 of a candidate config block.
 * @context Privileged init, task context, or host test. Pure, non-blocking.
 */
bool bsp_config_block_validate(const bsp_flash_cfg_block_t *blk);

/*
 * Load and validate a config block from src into out.
 * On NULL, magic/version mismatch, or CRC-32 failure, loads fail-safe nominal defaults
 * into out (with valid CRC) and returns false. Returns true if src was valid.
 * @context Privileged pre-scheduler init (reads Sector 7 FLASH_CFG) or host test.
 */
bool bsp_config_block_load(const bsp_flash_cfg_block_t *src, bsp_flash_cfg_block_t *out);

#endif /* KDI1_BSP_CONFIG_BLOCK_H */
