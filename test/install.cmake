# Copyright (c) 2025 - 2026 IQM Finland Oy
# All rights reserved.
#
# Licensed under the Apache License v2.0 with LLVM Exceptions (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# https://github.com/iqm-finland/QDMI-on-IQM/blob/main/LICENSE
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
# License for the specific language governing permissions and limitations under
# the License.
#
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

cmake_minimum_required(VERSION 3.28)
set(package iqm-qdmi-device)
get_filename_component(source "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(work "${source}/build/install-check")
string(
  RANDOM
  LENGTH 8
  ALPHABET 0123456789abcdef suffix)
set(prefix "${work}/prefix-${suffix}")
set(consumer "${work}/consumer-${suffix}")

function(run)
  execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

if(NOT DEFINED installed_prefix)
  set(installed_prefix "${work}/relocated-${suffix}")
  run("${CMAKE_COMMAND}"
      --preset
      release
      -S
      "${source}"
      -B
      "${work}/producer"
      -DBUILD_IQM_QDMI_TESTS=OFF)
  run("${CMAKE_COMMAND}" --build "${work}/producer" --config Release)
  foreach(component Runtime Development)
    run("${CMAKE_COMMAND}"
        --install
        "${work}/producer"
        --config
        Release
        --prefix
        "${prefix}"
        --component
        "${package}_${component}")
  endforeach()
  file(RENAME "${prefix}" "${installed_prefix}")
endif()

file(
  WRITE "${consumer}/main.c"
  [=[
#include "iqm-qdmi-device/constants.h"
#include <assert.h>

#ifdef __cplusplus
template <class T>
constexpr bool same_slot(T alias, T slot) { return alias == slot; }
#define CHECK_ALIAS(alias, slot) static_assert(same_slot(alias, slot), #alias)
#else
#define CHECK_ALIAS(alias, slot) static_assert(alias == slot, #alias)
#endif
CHECK_ALIAS(IQM_QDMI_DEVICE_SESSION_PARAMETER_QUANTUM_COMPUTER_ID,
            QDMI_DEVICE_SESSION_PARAMETER_CUSTOM1);
CHECK_ALIAS(IQM_QDMI_DEVICE_SESSION_PARAMETER_QUANTUM_COMPUTER_ALIAS,
            QDMI_DEVICE_SESSION_PARAMETER_CUSTOM2);
CHECK_ALIAS(IQM_QDMI_DEVICE_SESSION_PARAMETER_REQUEST_TIMEOUT,
            QDMI_DEVICE_SESSION_PARAMETER_CUSTOM3);
CHECK_ALIAS(IQM_QDMI_DEVICE_SESSION_PARAMETER_CALIBRATION_SET_ID,
            QDMI_DEVICE_SESSION_PARAMETER_CUSTOM4);
CHECK_ALIAS(IQM_QDMI_PROGRAM_FORMAT_RESERVATION,
            QDMI_PROGRAM_FORMAT_CUSTOM1);
CHECK_ALIAS(IQM_QDMI_DEVICE_JOB_PARAMETER_RUN_REQUEST_OPTIONS,
            QDMI_DEVICE_JOB_PARAMETER_CUSTOM1);
CHECK_ALIAS(IQM_QDMI_DEVICE_JOB_PARAMETER_RESERVATION_ID,
            QDMI_DEVICE_JOB_PARAMETER_CUSTOM2);
CHECK_ALIAS(IQM_QDMI_DEVICE_PROPERTY_CALIBRATION_SET_ID,
            QDMI_DEVICE_PROPERTY_CUSTOM1);
CHECK_ALIAS(IQM_QDMI_DEVICE_JOB_PROPERTY_CALIBRATION_SET_ID,
            QDMI_DEVICE_JOB_PROPERTY_CUSTOM1);
CHECK_ALIAS(IQM_QDMI_JOB_RESULT_CALIBRATION_SET_ID,
            QDMI_JOB_RESULT_CUSTOM1);

#include "iqm_qdmi/device.h"

int main(void) {
  return IQM_QDMI_device_initialize() != QDMI_SUCCESS ||
         IQM_QDMI_device_finalize() != QDMI_SUCCESS;
}
]=])
file(
  CONFIGURE
  OUTPUT
  "${consumer}/CMakeLists.txt"
  CONTENT
  [=[
cmake_minimum_required(VERSION 3.28)
project(installed-consumer LANGUAGES C CXX)
find_package(@package@ REQUIRED CONFIG PATHS "@installed_prefix@" NO_DEFAULT_PATH)
add_executable(consumer main.c)
target_compile_features(consumer PRIVATE c_std_11)
target_link_libraries(consumer PRIVATE iqm-qdmi-device)
configure_file(main.c main.cpp COPYONLY)
add_library(constants-cxx OBJECT "${CMAKE_CURRENT_BINARY_DIR}/main.cpp")
target_compile_features(constants-cxx PRIVATE cxx_std_11)
target_link_libraries(constants-cxx PRIVATE iqm-qdmi-device)
enable_testing()
add_test(NAME installed-consumer COMMAND consumer)
if(WIN32)
  set_tests_properties(installed-consumer PROPERTIES ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:$<TARGET_FILE_DIR:iqm-qdmi-device>")
endif()
]=]
  @ONLY)
run("${CMAKE_COMMAND}" -S "${consumer}" -B "${consumer}"
    -DCMAKE_BUILD_TYPE=Release)
run("${CMAKE_COMMAND}" --build "${consumer}" --config Release)
run("${CMAKE_CTEST_COMMAND}"
    --test-dir
    "${consumer}"
    -C
    Release
    --output-on-failure
    --no-tests=error)
