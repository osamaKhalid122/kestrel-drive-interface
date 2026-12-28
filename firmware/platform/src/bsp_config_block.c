#include "bsp_config_block.h"
#include "bsp_selftest.h"
#include "bsp_config.h"
#include <string.h>

void bsp_config_block_default(bsp_flash_cfg_block_t *out)
{
    if (out != NULL) {
        (void)memset(out, 0, sizeof(*out));
        out->magic           = BSP_FLASH_CFG_MAGIC;
        out->version         = BSP_FLASH_CFG_VERSION;
        out->flags           = 0u;
        out->vbat_gain_ppm   = BSP_CFG_VBAT_GAIN_NOMINAL_PPM;
        out->can_bitrate_bps = BSP_CFG_CAN_BITRATE_DEFAULT;
        out->can_fd_enable   = 0u;
        out->crc32           = bsp_config_block_crc32(out);
    }
}

uint32_t bsp_config_block_crc32(const bsp_flash_cfg_block_t *blk)
{
    uint32_t crc = 0u;

    if (blk != NULL) {
        const uint8_t *raw = (const uint8_t *)blk;
        uint32_t acc = bsp_selftest_crc32_update(BSP_SELFTEST_CRC32_INIT, raw, BSP_CFG_CRC_PAYLOAD_BYTES);
        crc = ~acc;
    }
    return crc;
}

bool bsp_config_block_validate(const bsp_flash_cfg_block_t *blk)
{
    bool ok = false;

    if (blk != NULL) {
        if ((blk->magic == BSP_FLASH_CFG_MAGIC) &&
            (blk->version == BSP_FLASH_CFG_VERSION)) {
            uint32_t computed = bsp_config_block_crc32(blk);
            ok = (computed == blk->crc32);
        }
    }
    return ok;
}

bool bsp_config_block_load(const bsp_flash_cfg_block_t *src, bsp_flash_cfg_block_t *out)
{
    bool valid = false;

    if (out != NULL) {
        if ((src != NULL) && bsp_config_block_validate(src)) {
            *out = *src;
            valid = true;
        } else {
            bsp_config_block_default(out);
            valid = false;
        }
    }
    return valid;
}
