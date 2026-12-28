#include "bsp_mpu_tasks.h"
#include "bsp_config.h"
#include "bsp_freertos_defs.h"

#define BSP_MPU_FDCAN1_BASE         (0x4000A000u)
#define BSP_MPU_FDCAN1_TX_RAM_BASE  (0x4000AD00u)
#define BSP_MPU_FDCAN1_TX_RAM_SIZE  (64u)
#define BSP_MPU_VBAT_STATE_BASE     (0x20009C00u)
#define BSP_MPU_VBAT_STATE_SIZE     (512u)

_Static_assert(BSP_MPU_TASK_FIRST_REGION == (uint32_t)portFIRST_CONFIGURABLE_REGION,
               "BSP_MPU_TASK_FIRST_REGION must match portFIRST_CONFIGURABLE_REGION");
_Static_assert(BSP_MPU_TASK_LAST_REGION == (uint32_t)portLAST_CONFIGURABLE_REGION,
               "BSP_MPU_TASK_LAST_REGION must match portLAST_CONFIGURABLE_REGION");
_Static_assert(BSP_MPU_TASK_SLOT_COUNT == (uint32_t)portNUM_CONFIGURABLE_REGIONS,
               "BSP_MPU_TASK_SLOT_COUNT must match portNUM_CONFIGURABLE_REGIONS");
_Static_assert(BSP_MPU_TASK_STACK_REGION == (uint32_t)portSTACK_REGION,
               "BSP_MPU_TASK_STACK_REGION must match portSTACK_REGION");
_Static_assert((BSP_MPU_FDCAN1_TX_RAM_BASE & (BSP_MPU_FDCAN1_TX_RAM_SIZE - 1u)) == 0u,
               "FDCAN1 TX Message RAM base must be 64-byte MPU-aligned");
_Static_assert((BSP_MPU_VBAT_STATE_BASE & (BSP_MPU_VBAT_STATE_SIZE - 1u)) == 0u,
               ".kdi1_vbat_state base must be 512-byte MPU-aligned");

static const bsp_mpu_region_t s_safety_ctrl_regions[] = {
    { 0u, 0x20005000u, BSP_MPU_SIZE_2KB,  BSP_MPU_AP_FULL_ACCESS,       1u, 1u, 0u, 0u, 1u, 0x00u },
    { 1u, 0x20006400u, BSP_MPU_SIZE_512B, BSP_MPU_AP_FULL_ACCESS,       1u, 1u, 0u, 0u, 1u, 0x00u },
    { 2u, 0x20006600u, BSP_MPU_SIZE_512B, BSP_MPU_AP_PRIV_RW_UNPRIV_RO, 1u, 1u, 0u, 0u, 1u, 0x00u }
};

static const bsp_mpu_region_t s_can_inv_regions[] = {
    { 0u, 0x20007000u,                BSP_MPU_SIZE_2KB,  BSP_MPU_AP_FULL_ACCESS,       1u, 1u, 0u, 0u, 1u, 0x00u },
    { 1u, BSP_MPU_FDCAN1_BASE,        BSP_MPU_SIZE_1KB,  BSP_MPU_AP_FULL_ACCESS,       1u, 0u, 0u, 1u, 1u, 0x00u },
    { 2u, 0x20006400u,                BSP_MPU_SIZE_512B, BSP_MPU_AP_PRIV_RW_UNPRIV_RO, 1u, 1u, 0u, 0u, 1u, 0x00u },
    { 3u, BSP_MPU_FDCAN1_TX_RAM_BASE, BSP_MPU_SIZE_64B,  BSP_MPU_AP_FULL_ACCESS,       1u, 0u, 0u, 1u, 1u, 0x00u }
};

static const bsp_mpu_region_t s_monitor_regions[] = {
    { 0u, 0x20006000u,             BSP_MPU_SIZE_1KB,  BSP_MPU_AP_FULL_ACCESS,       1u, 1u, 0u, 0u, 1u, 0x00u },
    { 1u, 0x20006600u,             BSP_MPU_SIZE_512B, BSP_MPU_AP_FULL_ACCESS,       1u, 1u, 0u, 0u, 1u, 0x00u },
    { 2u, 0x20006400u,             BSP_MPU_SIZE_512B, BSP_MPU_AP_PRIV_RW_UNPRIV_RO, 1u, 1u, 0u, 0u, 1u, 0x00u },
    { 3u, BSP_MPU_VBAT_STATE_BASE, BSP_MPU_SIZE_512B, BSP_MPU_AP_FULL_ACCESS,       1u, 1u, 0u, 0u, 1u, 0x00u }
};

static const bsp_mpu_region_t s_eth_net_regions[] = {
    { 0u, 0x24000000u, BSP_MPU_SIZE_32KB, BSP_MPU_AP_FULL_ACCESS, 1u, 1u, 1u, 1u, 0u, 0x00u }
};

static const bsp_mpu_region_t s_service_regions[] = {
    { 0u, 0x24008000u, BSP_MPU_SIZE_8KB,  BSP_MPU_AP_FULL_ACCESS,       1u, 1u, 1u, 1u, 0u, 0x00u },
    { 1u, 0x40004400u, BSP_MPU_SIZE_1KB,  BSP_MPU_AP_FULL_ACCESS,       1u, 0u, 0u, 1u, 1u, 0x00u },
    { 2u, 0x20006400u, BSP_MPU_SIZE_512B, BSP_MPU_AP_PRIV_RW_UNPRIV_RO, 1u, 1u, 0u, 0u, 1u, 0x00u },
    { 3u, 0x38000000u, BSP_MPU_SIZE_1KB,  BSP_MPU_AP_FULL_ACCESS,       1u, 1u, 0u, 0u, 1u, 0x00u }
};

_Static_assert((sizeof(s_safety_ctrl_regions) / sizeof(s_safety_ctrl_regions[0])) <= (size_t)portNUM_CONFIGURABLE_REGIONS,
               "safety_ctrl MPU regions exceed portNUM_CONFIGURABLE_REGIONS");
_Static_assert((sizeof(s_can_inv_regions) / sizeof(s_can_inv_regions[0])) <= (size_t)portNUM_CONFIGURABLE_REGIONS,
               "can_inv MPU regions exceed portNUM_CONFIGURABLE_REGIONS");
_Static_assert((sizeof(s_monitor_regions) / sizeof(s_monitor_regions[0])) <= (size_t)portNUM_CONFIGURABLE_REGIONS,
               "monitor MPU regions exceed portNUM_CONFIGURABLE_REGIONS");
_Static_assert((sizeof(s_eth_net_regions) / sizeof(s_eth_net_regions[0])) <= (size_t)portNUM_CONFIGURABLE_REGIONS,
               "eth_net MPU regions exceed portNUM_CONFIGURABLE_REGIONS");
_Static_assert((sizeof(s_service_regions) / sizeof(s_service_regions[0])) <= (size_t)portNUM_CONFIGURABLE_REGIONS,
               "service MPU regions exceed portNUM_CONFIGURABLE_REGIONS");

static bool range_overlaps(uint32_t base_a, uint32_t size_a, uint32_t base_b, uint32_t size_b)
{
    uint32_t end_a = base_a + (size_a - 1u);
    uint32_t end_b = base_b + (size_b - 1u);
    return (base_a <= end_b) && (base_b <= end_a);
}

const bsp_mpu_region_t *bsp_mpu_get_task_regions(bsp_task_id_t task_id, size_t *count)
{
    const bsp_mpu_region_t *res = NULL;
    size_t n = 0u;

    switch (task_id) {
    case BSP_TASK_ID_SAFETY_CTRL:
        res = s_safety_ctrl_regions;
        n = sizeof(s_safety_ctrl_regions) / sizeof(s_safety_ctrl_regions[0]);
        break;
    case BSP_TASK_ID_CAN_INV:
        res = s_can_inv_regions;
        n = sizeof(s_can_inv_regions) / sizeof(s_can_inv_regions[0]);
        break;
    case BSP_TASK_ID_MONITOR:
        res = s_monitor_regions;
        n = sizeof(s_monitor_regions) / sizeof(s_monitor_regions[0]);
        break;
    case BSP_TASK_ID_ETH_NET:
        res = s_eth_net_regions;
        n = sizeof(s_eth_net_regions) / sizeof(s_eth_net_regions[0]);
        break;
    case BSP_TASK_ID_SERVICE:
        res = s_service_regions;
        n = sizeof(s_service_regions) / sizeof(s_service_regions[0]);
        break;
    case BSP_TASK_ID_COUNT:
    default:
        res = NULL;
        n = 0u;
        break;
    }

    if (count != NULL) {
        *count = n;
    }
    return res;
}

bool bsp_mpu_validate_task_region_set(bsp_task_id_t task_id,
                                      const bsp_mpu_region_t *regions,
                                      size_t count)
{
    bool ok = false;

    if ((regions != NULL) && (count > 0u) && (count <= BSP_MPU_TASK_SLOT_COUNT) &&
        ((uint32_t)task_id < (uint32_t)BSP_TASK_ID_COUNT)) {
        ok = true;
        for (size_t i = 0u; (i < count) && ok; i++) {
            const bsp_mpu_region_t *r = &regions[i];
            if (!bsp_mpu_validate_region(r) ||
                (r->region_num != (uint8_t)i) ||
                (r->xn != 1u)) {
                ok = false;
            } else {
                uint32_t sz = (uint32_t)1u << ((uint32_t)r->size_enc + 1u);
                bool priv_hw_hit = range_overlaps(r->base_addr, sz, 0x58020C00u, 0x400u) ||
                                   range_overlaps(r->base_addr, sz, 0x58004800u, 0x400u) ||
                                   range_overlaps(r->base_addr, sz, 0x58024400u, 0x400u) ||
                                   range_overlaps(r->base_addr, sz, 0x4000A400u, 0x900u) ||
                                   range_overlaps(r->base_addr, sz, 0x4000D400u, 0x400u);
                bool priv_mem_hit = range_overlaps(r->base_addr, sz, 0x20000000u, 0x4000u) ||
                                    range_overlaps(r->base_addr, sz, 0x080E0000u, 0x20000u);
                bool vbat_hit = (task_id != BSP_TASK_ID_MONITOR) &&
                                range_overlaps(r->base_addr, sz, BSP_MPU_VBAT_STATE_BASE, BSP_MPU_VBAT_STATE_SIZE);
                if (priv_hw_hit || priv_mem_hit || vbat_hit) {
                    ok = false;
                } else if ((task_id == BSP_TASK_ID_ETH_NET) || (task_id == BSP_TASK_ID_SERVICE)) {
                    if (range_overlaps(r->base_addr, sz, 0x20005000u, 0x800u) ||
                        range_overlaps(r->base_addr, sz, 0x20006600u, 0x200u)) {
                        ok = false;
                    }
                } else {
                    /* Safety tasks validated above */
                }
            }
        }
    }
    return ok;
}

#if defined(KDI1_PLATFORM_TEST_HOOKS)
static uint32_t s_validated_task_mask = 0u;
uint32_t bsp_mpu_tasks_test_get_validated_mask(void);
uint32_t bsp_mpu_tasks_test_get_validated_mask(void)
{
    return s_validated_task_mask;
}
#endif

bool bsp_mpu_validate_all_task_regions(void)
{
    uint32_t all_ok = 1u;
#if defined(KDI1_PLATFORM_TEST_HOOKS)
    s_validated_task_mask = 0u;
#endif

    for (uint32_t t = 0u; t < (uint32_t)BSP_TASK_ID_COUNT; t++) {
        size_t n = 0u;
        const bsp_mpu_region_t *regs = bsp_mpu_get_task_regions((bsp_task_id_t)t, &n);
#if defined(KDI1_PLATFORM_TEST_HOOKS)
        s_validated_task_mask |= ((uint32_t)1u << t);
#endif
        all_ok &= (uint32_t)bsp_mpu_validate_task_region_set((bsp_task_id_t)t, regs, n);
    }
    return (all_ok == 1u);
}

size_t bsp_mpu_fill_freertos_regions(bsp_task_id_t task_id,
                                     bsp_mpu_freertos_region_t *out,
                                     size_t max_entries)
{
    size_t written = 0u;
    size_t n = 0u;
    const bsp_mpu_region_t *regs = bsp_mpu_get_task_regions(task_id, &n);

    if ((regs != NULL) && (out != NULL) && (max_entries >= n)) {
        for (size_t i = 0u; i < n; i++) {
            const bsp_mpu_region_t *r = &regs[i];
            uint32_t params = (((uint32_t)r->xn) << BSP_MPU_RASR_XN_Pos) |
                              (((uint32_t)r->ap) << BSP_MPU_RASR_AP_Pos) |
                              (((uint32_t)r->tex) << BSP_MPU_RASR_TEX_Pos) |
                              (((uint32_t)r->s) << BSP_MPU_RASR_S_Pos) |
                              (((uint32_t)r->c) << BSP_MPU_RASR_C_Pos) |
                              (((uint32_t)r->b) << BSP_MPU_RASR_B_Pos) |
                              (((uint32_t)r->srd) << BSP_MPU_RASR_SRD_Pos);
            out[i].pvBaseAddress   = (void *)(uintptr_t)r->base_addr;
            out[i].ulLengthInBytes = (uint32_t)1u << ((uint32_t)r->size_enc + 1u);
            out[i].ulParameters    = params;
        }
        for (size_t i = n; i < max_entries; i++) {
            out[i].pvBaseAddress   = NULL;
            out[i].ulLengthInBytes = 0u;
            out[i].ulParameters    = 0u;
        }
        written = n;
    }
    return written;
}
