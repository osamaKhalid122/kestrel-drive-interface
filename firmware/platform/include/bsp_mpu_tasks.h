#ifndef KDI1_BSP_MPU_TASKS_H
#define KDI1_BSP_MPU_TASKS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp_mpu.h"

#define BSP_MPU_TASK_FIRST_REGION   (0u)
#define BSP_MPU_TASK_LAST_REGION    (10u)
#define BSP_MPU_TASK_SLOT_COUNT     (11u)
#define BSP_MPU_TASK_STACK_REGION   (11u)

typedef struct {
    void    *pvBaseAddress;
    uint32_t ulLengthInBytes;
    uint32_t ulParameters;
} bsp_mpu_freertos_region_t;

typedef enum {
    BSP_TASK_ID_SAFETY_CTRL = 0u,
    BSP_TASK_ID_CAN_INV     = 1u,
    BSP_TASK_ID_MONITOR     = 2u,
    BSP_TASK_ID_ETH_NET     = 3u,
    BSP_TASK_ID_SERVICE     = 4u,
    BSP_TASK_ID_COUNT       = 5u
} bsp_task_id_t;

const bsp_mpu_region_t *bsp_mpu_get_task_regions(bsp_task_id_t task_id, size_t *count);
bool bsp_mpu_validate_task_region_set(bsp_task_id_t task_id,
                                      const bsp_mpu_region_t *regions,
                                      size_t count);
bool bsp_mpu_validate_all_task_regions(void);
size_t bsp_mpu_fill_freertos_regions(bsp_task_id_t task_id,
                                     bsp_mpu_freertos_region_t *out,
                                     size_t max_entries);

#endif /* KDI1_BSP_MPU_TASKS_H */
