cmake_minimum_required(VERSION 3.20)
project(kdi1_can_inv C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(KDI1_BOARD_REV_D 0 CACHE STRING "Board revision D flag (0 or 1)")

set(KDI1_STRICT_WARNINGS
  -Wall -Wextra -Werror -pedantic -Wconversion -Wsign-conversion -Wshadow
  -Wstrict-prototypes -Wmissing-prototypes -Wundef -Wcast-qual -Wcast-align
  -Wdouble-promotion -Wformat=2 -fno-common -fstack-usage)

set(KDI1_CAN_INV_SRCS
  src/can_inv_bit_timing.c
  src/can_inv_codec.c
  src/can_inv_bus_silent.c
  src/drv_fdcan.c
  src/can_inv_core.c
  src/inverter_if_impl.c
  src/can_inv_task.c)

set(KDI1_CAN_INV_INC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/include
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/wp1
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/wp2
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/src/stubs)

if(CMAKE_CROSSCOMPILING)
  add_library(kdi1_can_inv OBJECT ${KDI1_CAN_INV_SRCS} src/fdcan_hw_stm32.c)
  target_include_directories(kdi1_can_inv PRIVATE ${KDI1_CAN_INV_INC})
  target_compile_options(kdi1_can_inv PRIVATE ${KDI1_STRICT_WARNINGS} -O2)
  target_compile_definitions(kdi1_can_inv PRIVATE
    CAN_INV_TARGET_STM32H7=1 BUILD_PROFILE_RELEASE=1 KDI1_BOARD_REV_D=${KDI1_BOARD_REV_D})
else()
  add_library(kdi1_can_inv STATIC ${KDI1_CAN_INV_SRCS} src/stubs/wp4_host_stubs.c src/stubs/fdcan_hw_host.c)
  target_include_directories(kdi1_can_inv PUBLIC ${KDI1_CAN_INV_INC})
  target_compile_options(kdi1_can_inv PRIVATE ${KDI1_STRICT_WARNINGS} -O0 -g)
  target_compile_definitions(kdi1_can_inv PUBLIC CAN_INV_HOST_TEST=1 BUILD_PROFILE_DEBUG=1 KDI1_BOARD_REV_D=${KDI1_BOARD_REV_D})

  add_executable(test_can_inv_phase_a tests/unity/unity.c tests/test_can_inv_phase_a.c)
  target_link_libraries(test_can_inv_phase_a PRIVATE kdi1_can_inv)
  target_include_directories(test_can_inv_phase_a PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/unity)
  target_compile_options(test_can_inv_phase_a PRIVATE -Wall -Wextra -Werror)
  enable_testing()
  add_test(NAME can_inv_phase_a COMMAND test_can_inv_phase_a)
endif()
