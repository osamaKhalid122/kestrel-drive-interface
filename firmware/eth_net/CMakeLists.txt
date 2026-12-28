cmake_minimum_required(VERSION 3.16)
project(kdi1_eth_net C)

# KDI-1 WP5 Ethernet host unit-test build (Phase A). Target image link is owned by WP1 integration.
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_library(kdi1_eth_net STATIC
  src/drv_dp83tc812.c
  src/drv_eth_mac.c
  src/svc_eth.c
  contracts/stubs/osal_stub.c
  contracts/stubs/supervision_if_stub.c
  tests/fakes/eth_bsp_fake.c
)
target_include_directories(kdi1_eth_net PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/tests
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/tests
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/include
  ${CMAKE_CURRENT_SOURCE_DIR}/contracts/stubs
)
target_compile_definitions(kdi1_eth_net PUBLIC BUILD_PROFILE_DEBUG ETH_NET_HOST_TEST)
target_compile_options(kdi1_eth_net PRIVATE
  -Wall -Wextra -Werror -pedantic -Wconversion -Wsign-conversion -Wshadow
  -Wstrict-prototypes -Wmissing-prototypes -Wundef -Wcast-qual -Wcast-align
  -Wdouble-promotion -Wformat=2 -fno-common
)

add_executable(test_eth_net_phase_a
  tests/unity/unity.c
  tests/test_eth_net_phase_a.c
)
target_link_libraries(test_eth_net_phase_a PRIVATE kdi1_eth_net)
target_include_directories(test_eth_net_phase_a PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests/unity)
target_compile_options(test_eth_net_phase_a PRIVATE -Wall -Wextra -Werror)

enable_testing()
add_test(NAME eth_net_phase_a COMMAND test_eth_net_phase_a)
