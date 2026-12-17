#
#   Copyright (c) 2020 Project CHIP Authors
#
#   Licensed under the Apache License, Version 2.0 (the "License");
#   you may not use this file except in compliance with the License.
#   You may obtain a copy of the License at
#
#       http://www.apache.org/licenses/LICENSE-2.0
#
#   Unless required by applicable law or agreed to in writing, software
#   distributed under the License is distributed on an "AS IS" BASIS,
#   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#   See the License for the specific language governing permissions and
#   limitations under the License.
#

#
#   @file
#     CMake project for building and running selected CHIP unit tests using
#     'nrfconnect' platform integration layer in CHIP and Zephyr
#     'native_sim[/native/64]' platforms. Note that certain design decisions behind
#     the native_sim platforms make them inapplicable for some unit tests,
#     hence only a subset of CHIP unit tests is listed in the project.
#     See: https://docs.zephyrproject.org/4.0.0/boards/native/native_sim/doc/index.html
#     for more details.
#

cmake_minimum_required(VERSION 3.20)

get_filename_component(CHIP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/third_party/connectedhomeip REALPATH)

# Make sure all components can see project mbedTLS config
include_directories(AFTER ${CMAKE_CURRENT_SOURCE_DIR}/main/include)

# ==================================================
# Setup CHIP build
# ==================================================

set(CHIP_CFLAGS
    -DCHIP_SYSTEM_CONFIG_USE_POSIX_TIME_FUNCTS=1
    -DCHIP_SYSTEM_CONFIG_USE_ZEPHYR_SOCKET_EXTENSIONS=0
    -DCHIP_SYSTEM_CONFIG_USE_ZEPHYR_NET_IF=0
    -DCHIP_SYSTEM_CONFIG_USE_BSD_IFADDRS=1
    -I${CMAKE_CURRENT_SOURCE_DIR}/main/include
)

# ==================================================
# Setup Pigweed
# ==================================================

# Pigweed backends must be configured before find_package(Zephyr) because Zephyr
# processes the Pigweed module during find_package(Zephyr) and binds each facade
# to its backend at that point.
include(${CHIP_ROOT}/third_party/pigweed/repo/pw_build/pigweed.cmake)
include(${CHIP_ROOT}/third_party/pigweed/repo/pw_log/backend.cmake)
include(${CHIP_ROOT}/third_party/pigweed/repo/pw_assert/backend.cmake)
include(${CHIP_ROOT}/third_party/pigweed/repo/pw_sys_io/backend.cmake)

pw_set_backend(pw_log pw_log_basic)
pw_set_backend(pw_assert.check pw_assert.print_and_abort_check_backend)
pw_set_backend(pw_assert.assert pw_assert.print_and_abort_assert_backend)
# native_sim runs as a host process; stdio avoids pw_sys_io_zephyr's dependency on
# Zephyr kernel headers (heap_constants.h build-order issue on Zephyr 4.4).
pw_set_backend(pw_sys_io pw_sys_io_stdio)

# Load NCS/Zephyr build system
list(APPEND ZEPHYR_EXTRA_MODULES ${CHIP_ROOT}/config/nrfconnect/chip-module)
list(APPEND ZEPHYR_EXTRA_MODULES ${CHIP_ROOT}/third_party/pigweed/repo)
find_package(Zephyr HINTS $ENV{ZEPHYR_BASE})

# ==================================================
# Build 'all tests' runner
# ==================================================

project(AllChipTests)
enable_testing()

target_sources(app PRIVATE main/runner.cpp)
# pw_sys_io_stdio and its default_putget_bytes object are already linked
# via --whole-archive libCHIP_tests.a; linking them here duplicates symbols.
target_link_libraries(app PUBLIC
  chip
  $<TARGET_FILE:kernel>
  pw_unit_test
)
target_compile_definitions(app PUBLIC CHIP_HAVE_CONFIG_H)

if(CONFIG_CHIP_EVENT_LOOP_YIELD)
    # The periodic event loop wake-ups break tests that expect an idle event loop to sleep
    # until its next timer, so only the tests that need the wake-ups run in this configuration.
    add_test(NativeSimEventLoopYield zephyr/zephyr.exe -testargs TestNativeSimEventLoop)
else()
    add_test(AllChipTests zephyr/zephyr.exe)
endif()
