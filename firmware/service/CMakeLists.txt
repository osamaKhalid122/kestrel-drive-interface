cmake_minimum_required(VERSION 3.20)
project(kdi1_service C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(KDI1_BOARD_REV_D 0 CACHE STRING "Board revision D flag (0 or 1)")
set(KDI1_BUILD_PROFILE "RELEASE" CACHE STRING "Build profile: DEBUG or RELEASE")

set(KDI1_STRICT_WARNINGS
  -Wall -Wextra -Werror -pedantic -Wconversion -Wsign-conversion -Wshadow
  -Wstrict-prototypes -Wmissing-prototypes -Wundef -Wcast-qual -Wcast-align
  -Wdouble-promotion -Wformat=2 -fno-common -fstack-usage)

set(KDI1_WP6_SRCS
  src/service_port.c
  src/service_cmds.c
  src/drv_usb_cdc.c
  src/drv_uart.c
  src/service_task.c
  src/service_sha256.c)

add_library(kdi1_service STATIC ${KDI1_WP6_SRCS})
target_include_directories(kdi1_service PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/include
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/frozen
  ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(kdi1_service PRIVATE ${KDI1_STRICT_WARNINGS})
target_compile_definitions(kdi1_service PUBLIC
  KDI1_BOARD_REV_D=${KDI1_BOARD_REV_D}
  BUILD_PROFILE_${KDI1_BUILD_PROFILE}=1)

if(CMAKE_CROSSCOMPILING)
  target_compile_definitions(kdi1_service PRIVATE SERVICE_TARGET_STM32H7=1)
  target_compile_options(kdi1_service PRIVATE -O2)
else()
  enable_testing()
  add_executable(test_service_phase_a
    tests/test_service_phase_a.c
    tests/test_service_phase_b.c
    tests/unity/unity.c
    contracts/stubs/osal_stub.c
    contracts/stubs/supervision_if_stub.c
    contracts/stubs/telemetry_if_stub.c
    contracts/stubs/can_inv_if_stub.c
    contracts/stubs/eth_if_stub.c
    contracts/stubs/vbat_telemetry_if_stub.c
    tests/safety_ctrl_stub.c)
  target_link_libraries(test_service_phase_a PRIVATE kdi1_service)
  target_include_directories(test_service_phase_a PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/unity
    ${CMAKE_CURRENT_SOURCE_DIR}/contracts/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  target_compile_definitions(test_service_phase_a PRIVATE SERVICE_TEST_HOOKS SERVICE_HOST_BOUNDED_LOOP)
  target_compile_definitions(kdi1_service PRIVATE SERVICE_TEST_HOOKS SERVICE_HOST_BOUNDED_LOOP)
  add_test(NAME service_phase_a COMMAND test_service_phase_a)
endif()
