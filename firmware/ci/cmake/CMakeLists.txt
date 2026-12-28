# Kestrel Drive Interface (KDI-1) - WP8 top-level firmware superbuild.
#
# Pulls in every WP tree present next to ci/ (platform, safety_ctrl, vbat, can_inv,
# eth_net, service, supervision) plus the frozen contracts/include.
# Absent WP folders (a CI branch is main plus one WP) are listed and skipped.
#
# Configure (out-of-tree build dir required), Cortex-M7 RELEASE, rev D:
#   cmake -S <ci>/cmake -B <build> -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=<ci>/cmake/arm-none-eabi-m7.cmake \
#     -DKDI1_BOARD_REV_D=1 -DKDI1_BUILD_PROFILE=RELEASE
cmake_minimum_required(VERSION 3.20)
project(kdi1_firmware C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

get_filename_component(KDI1_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

# Board revision: KDI1_BOARD_REV_D 0 = rev C, 1 = rev D (architecture D1).
set(KDI1_BOARD_REV_D 0 CACHE STRING "Board revision D flag (0 or 1)")
if(NOT (KDI1_BOARD_REV_D STREQUAL "0" OR KDI1_BOARD_REV_D STREQUAL "1"))
  message(FATAL_ERROR "KDI1_BOARD_REV_D must be 0 or 1")
endif()

# Build profile mutual exclusion (architecture section 18 / WP2 ED-24).
set(KDI1_BUILD_PROFILE "RELEASE" CACHE STRING "DEBUG or RELEASE")
if(DEFINED BUILD_PROFILE_DEBUG AND DEFINED BUILD_PROFILE_RELEASE)
  message(FATAL_ERROR "BUILD_PROFILE_DEBUG and BUILD_PROFILE_RELEASE are mutually exclusive")
endif()
if(NOT (KDI1_BUILD_PROFILE STREQUAL "DEBUG" OR KDI1_BUILD_PROFILE STREQUAL "RELEASE"))
  message(FATAL_ERROR "KDI1_BUILD_PROFILE must be DEBUG or RELEASE")
endif()
if(KDI1_BUILD_PROFILE STREQUAL "RELEASE")
  set(BUILD_PROFILE_RELEASE ON CACHE BOOL "" FORCE)
  set(BUILD_PROFILE_DEBUG OFF CACHE BOOL "" FORCE)
else()
  set(BUILD_PROFILE_RELEASE OFF CACHE BOOL "" FORCE)
  set(BUILD_PROFILE_DEBUG ON CACHE BOOL "" FORCE)
endif()

# Section 18 flags.
add_compile_options(-Wall -Wextra -Werror -Wconversion -Wshadow -Wdouble-promotion -fstack-usage)

# Board flag passed through unchanged as 0/1. WPs that declare it with option()
# (platform) treat 0 as OFF and 1 as ON; WPs that use a STRING cache read 0/1.
# Forcing ON/OFF here would leak -DKDI1_BOARD_REV_D=OFF into STRING-style WPs.

set(KDI1_WPS platform safety_ctrl vbat can_inv eth_net service supervision)
set(KDI1_PRESENT_WPS "")
foreach(wp IN LISTS KDI1_WPS)
  if(EXISTS "${KDI1_ROOT}/${wp}/CMakeLists.txt")
    message(STATUS "KDI-1 superbuild: adding ${wp}")
    add_subdirectory("${KDI1_ROOT}/${wp}" "${CMAKE_CURRENT_BINARY_DIR}/wp_${wp}")
    list(APPEND KDI1_PRESENT_WPS ${wp})
  else()
    message(STATUS "KDI-1 superbuild: ${wp} not present on this branch")
  endif()
endforeach()
if(KDI1_PRESENT_WPS STREQUAL "")
  message(FATAL_ERROR "KDI-1 superbuild: no WP found under ${KDI1_ROOT}")
endif()

foreach(wp IN LISTS KDI1_PRESENT_WPS)
  if(EXISTS "${KDI1_ROOT}/contracts/include")
    # frozen contract headers, read-only input
  endif()
endforeach()

# Stack-usage summary and map report are produced by scripts/build_host.sh from
# the *.su files and linker .map files of this build (see docs/design_note.md).
