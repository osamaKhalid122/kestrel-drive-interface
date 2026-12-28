/* Internal bridge to vendored FreeRTOS-Kernel V11.3.3 port headers.
 * Provides pdFALSE/pdTRUE (from upstream projdefs.h) so portmacro.h compiles
 * standalone on host and Cortex-M7 without hand-typing any FreeRTOS constants. */
#ifndef BSP_FREERTOS_DEFS_H
#define BSP_FREERTOS_DEFS_H

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC system_header
#endif

#include <stdint.h>
#include "FreeRTOSConfig.h"

#ifndef pdFALSE
#define pdFALSE ((BaseType_t)0)
#endif
#ifndef pdTRUE
#define pdTRUE ((BaseType_t)1)
#endif

#include "../third_party/freertos/include/mpu_syscall_numbers.h"
#include "../third_party/freertos/portable/GCC/ARM_CM4_MPU/portmacro.h"

#endif /* BSP_FREERTOS_DEFS_H */
