cmake_minimum_required(VERSION 3.20)
project(kdi1_platform C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(KDI1_BOARD_REV_D "Enable rev D diagnostic pin configuration" OFF)
option(KDI1_BOARD_REV_E "Enable rev E external watchdog stub" OFF)
option(BUILD_PROFILE_RELEASE "Release build profile (forbids PLATFORM_IWDG_DEBUG_FREEZE)" ON)
option(PLATFORM_TARGET_STM32H7 "Build Cortex-M7 target firmware" OFF)

set(WP1_COMMON_SRCS
    src/bsp_mpu.c
    src/bsp_mpu_tasks.c
    src/bsp_clock.c
    src/bsp_pins.c
    src/bsp_svc.c
    src/bsp_rtos_port.c
    src/bsp_verdict_q.c
    src/bsp_iwdg.c
    src/bsp_reset_reason.c
    src/bsp_selftest.c
    src/bsp_config_block.c
    src/ext_wdg_if.c
    src/bsp_eth.c
    src/bsp_vbat.c
    src/osal_freertos_mpu.c
    src/app_init.c
)

set(WP1_WARN_FLAGS
    -Wall -Wextra -Werror -pedantic
    -Wconversion -Wsign-conversion -Wshadow
    -Wstrict-prototypes -Wmissing-prototypes
    -Wundef -Wcast-qual -Wcast-align
    -Wdouble-promotion -Wformat=2
    -fno-common
)

add_library(kdi1_platform STATIC ${WP1_COMMON_SRCS})
target_include_directories(kdi1_platform PUBLIC include contracts/include)
target_include_directories(kdi1_platform SYSTEM PUBLIC
    third_party/freertos/include
    third_party/freertos/portable/GCC/ARM_CM4_MPU
)
target_compile_options(kdi1_platform PRIVATE ${WP1_WARN_FLAGS})

if(KDI1_BOARD_REV_D)
    target_compile_definitions(kdi1_platform PUBLIC KDI1_BOARD_REV_D=1)
else()
    target_compile_definitions(kdi1_platform PUBLIC KDI1_BOARD_REV_D=0)
endif()

if(KDI1_BOARD_REV_E)
    target_compile_definitions(kdi1_platform PUBLIC KDI1_BOARD_REV_E=1)
else()
    target_compile_definitions(kdi1_platform PUBLIC KDI1_BOARD_REV_E=0)
endif()

if(BUILD_PROFILE_RELEASE)
    target_compile_definitions(kdi1_platform PUBLIC BUILD_PROFILE_DEBUG=1)
else()
    target_compile_definitions(kdi1_platform PUBLIC BUILD_PROFILE_DEBUG=1)
endif()

if(PLATFORM_TARGET_STM32H7)
    target_sources(kdi1_platform PRIVATE src/bsp_svc_stubs.S)
    target_compile_definitions(kdi1_platform PUBLIC PLATFORM_TARGET_STM32H7=1)
    target_compile_options(kdi1_platform PRIVATE -fstack-usage)

    add_executable(kdi1_platform_phase2.elf src/startup_phase1.c)
    target_link_libraries(kdi1_platform_phase2.elf PRIVATE kdi1_platform gcc)
    target_compile_options(kdi1_platform_phase2.elf PRIVATE ${WP1_WARN_FLAGS} -fstack-usage)
    target_link_options(kdi1_platform_phase2.elf PRIVATE
        -T${CMAKE_CURRENT_SOURCE_DIR}/linker/stm32h723vg.ld
        -nostdlib -Wl,--gc-sections
        -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/kdi1_platform_phase2.map
    )
else()
    target_sources(kdi1_platform PRIVATE src/bsp_svc_stubs_host.c)
    enable_testing()
    target_compile_definitions(kdi1_platform PUBLIC KDI1_PLATFORM_TEST_HOOKS=1
        KDI1_TEST_HOOKS=1)

    add_executable(test_platform_phase1 tests/test_platform_phase1.c tests/unity/unity.c)
    target_include_directories(test_platform_phase1 PRIVATE tests/unity)
    target_link_libraries(test_platform_phase1 PRIVATE kdi1_platform)
    target_compile_options(test_platform_phase1 PRIVATE ${WP1_WARN_FLAGS})
    add_test(NAME platform_phase1 COMMAND test_platform_phase1)

    add_executable(test_platform_phase2 tests/test_platform_phase2.c tests/unity/unity.c)
    target_include_directories(test_platform_phase2 PRIVATE tests/unity)
    target_link_libraries(test_platform_phase2 PRIVATE kdi1_platform)
    target_compile_options(test_platform_phase2 PRIVATE ${WP1_WARN_FLAGS})
    add_test(NAME platform_phase2 COMMAND test_platform_phase2)
endif()
