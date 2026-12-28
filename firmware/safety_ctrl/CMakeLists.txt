cmake_minimum_required(VERSION 3.20)
project(kdi1_safety_ctrl C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(SAFETY_CTRL_BOARD_REV_D "Enable rev D diagnostic hooks (OV_FAULT + LV readback)" OFF)
option(SAFETY_CTRL_USE_FREERTOS "Build with FreeRTOS static queues and task" OFF)
option(BUILD_PROFILE_RELEASE "Release build profile (forbids PLATFORM_IWDG_DEBUG_FREEZE)" OFF)

add_library(safety_ctrl STATIC
    src/safety_ram_sm3.c
    src/program_flow.c
    src/watchdog_gate.c
    src/lv_output.c
    src/lv_state_machine.c
    src/safety_ctrl.c
    src/safety_ctrl_task.c
)

target_include_directories(safety_ctrl
    PUBLIC  include contracts/include
    PRIVATE src
)

target_compile_options(safety_ctrl PRIVATE
    -Wall -Wextra -Werror -pedantic
    -Wconversion -Wsign-conversion -Wshadow
    -Wstrict-prototypes -Wmissing-prototypes
    -Wundef -Wcast-qual -Wcast-align
    -Wdouble-promotion -Wformat=2
    -fno-common -fstack-usage
)

if(SAFETY_CTRL_BOARD_REV_D)
    target_compile_definitions(safety_ctrl PUBLIC SAFETY_CTRL_BOARD_REV_D=1)
else()
    target_compile_definitions(safety_ctrl PUBLIC SAFETY_CTRL_BOARD_REV_D=0)
endif()

if(BUILD_PROFILE_RELEASE)
    target_compile_definitions(safety_ctrl PUBLIC BUILD_PROFILE_RELEASE=1)
else()
    target_compile_definitions(safety_ctrl PUBLIC BUILD_PROFILE_DEBUG=1)
endif()

if(SAFETY_CTRL_USE_FREERTOS)
    target_compile_definitions(safety_ctrl PUBLIC SAFETY_CTRL_USE_FREERTOS=1)
endif()
