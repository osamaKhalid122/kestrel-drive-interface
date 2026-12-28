cmake_minimum_required(VERSION 3.20)
project(kdi1_supervision C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(KDI1_BOARD_REV_D "0" CACHE STRING "Board revision D flag (0=rev C, 1=rev D)")
set(KDI1_BOARD_REV_E "0" CACHE STRING "Board revision E flag (0=no, 1=rev E)")
if(CMAKE_CROSSCOMPILING)
  set(KDI1_BUILD_PROFILE "RELEASE" CACHE STRING "Build profile (DEBUG or RELEASE)")
else()
  set(KDI1_BUILD_PROFILE "DEBUG" CACHE STRING "Build profile (DEBUG or RELEASE)")
endif()

set(KDI1_STRICT_WARNINGS
  -Wall
  -Wextra
  -Werror
  -pedantic
  -Wconversion
  -Wsign-conversion
  -Wshadow
  -Wstrict-prototypes
  -Wmissing-prototypes
  -Wundef
  -Wcast-qual
  -Wcast-align
  -Wdouble-promotion
  -Wformat=2
  -fno-common
  -fstack-usage
)

set(KDI1_WP7_SRCS
  src/svc_ram_sm3.c
  src/svc_watchdog.c
  src/svc_led.c
  src/svc_log.c
  src/svc_telemetry.c
  src/svc_monitor_task.c
)

add_library(kdi1_supervision STATIC ${KDI1_WP7_SRCS})
target_include_directories(kdi1_supervision PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/include
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/upstream
  ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_options(kdi1_supervision PRIVATE ${KDI1_STRICT_WARNINGS})
target_compile_definitions(kdi1_supervision PUBLIC
  KDI1_BOARD_REV_D=${KDI1_BOARD_REV_D}
  KDI1_BOARD_REV_E=${KDI1_BOARD_REV_E}
  BUILD_PROFILE_${KDI1_BUILD_PROFILE}=1
)

if(CMAKE_CROSSCOMPILING)
  target_compile_definitions(kdi1_supervision PRIVATE SUPERVISION_TARGET_STM32H7=1)
  if(KDI1_BUILD_PROFILE STREQUAL "RELEASE")
    target_compile_options(kdi1_supervision PRIVATE -O2)
  else()
    target_compile_options(kdi1_supervision PRIVATE -O0 -g3)
  endif()
else()
  target_compile_options(kdi1_supervision PRIVATE -O0 -g)
  target_compile_definitions(kdi1_supervision PRIVATE KDI1_SUPERVISION_TEST_HOOKS=1)

  add_executable(test_supervision
    tests/unity/unity.c
    tests/stubs/host_wp1_wp2_stubs.c
    contracts/stubs/vbat_telemetry_if_stub.c
    contracts/stubs/can_inv_if_stub.c
    contracts/stubs/eth_if_stub.c
    contracts/stubs/service_port_if_stub.c
    tests/test_supervision.c
  )
  target_link_libraries(test_supervision PRIVATE kdi1_supervision)
  target_include_directories(test_supervision PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/unity
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/stubs
    ${CMAKE_CURRENT_SOURCE_DIR}/contracts/stubs
  )
  target_compile_definitions(test_supervision PRIVATE KDI1_SUPERVISION_TEST_HOOKS=1)

  enable_testing()
  add_test(NAME supervision_unit COMMAND test_supervision)
endif()
