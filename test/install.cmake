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

cmake_minimum_required(VERSION 3.24)
set(package iqm-qdmi-device)
get_filename_component(source "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(work "${source}/build/install-check")
string(
  RANDOM
  LENGTH 8
  ALPHABET 0123456789abcdef suffix)
set(prefix "${work}/prefix-${suffix}")
set(relocated "${work}/relocated-${suffix}")
set(consumer "${work}/consumer")

function(run)
  execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

run("${CMAKE_COMMAND}"
    -S
    "${source}"
    -B
    "${work}/producer"
    -DCMAKE_BUILD_TYPE=Release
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
file(RENAME "${prefix}" "${relocated}")

file(
  WRITE "${consumer}/check_constants.h"
  [=[
#include "iqm-qdmi-device/constants.h"
#include <assert.h>

#define CHECK_ALIAS(alias, slot) static_assert(alias == slot, #alias)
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
]=])
file(WRITE "${consumer}/constants.cpp" "#include \"check_constants.h\"\n")
file(
  WRITE "${consumer}/main.c"
  [=[
#include "check_constants.h"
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
cmake_minimum_required(VERSION 3.24)
project(installed-consumer LANGUAGES C CXX)
find_package(@package@ REQUIRED CONFIG PATHS "@relocated@" NO_DEFAULT_PATH)
add_executable(consumer main.c constants.cpp)
target_compile_features(consumer PRIVATE c_std_11 cxx_std_11)
target_link_libraries(consumer PRIVATE iqm-qdmi-device)
if(WIN32)
  add_custom_command(TARGET consumer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_FILE:iqm-qdmi-device> $<TARGET_FILE_DIR:consumer>)
endif()
enable_testing()
add_test(NAME installed-consumer COMMAND consumer)
]=]
  @ONLY)
run("${CMAKE_COMMAND}" -S "${consumer}" -B "${work}/consumer-${suffix}"
    -DCMAKE_BUILD_TYPE=Release)
run("${CMAKE_COMMAND}" --build "${work}/consumer-${suffix}" --config Release)
run("${CMAKE_CTEST_COMMAND}"
    --test-dir
    "${work}/consumer-${suffix}"
    -C
    Release
    --output-on-failure
    --no-tests=error)
