# Copyright (C) 2026 Siraj Razick <siraj@cloudgpu.io>
# SPDX-License-Identifier: GPL-3.0

cmake_minimum_required(VERSION 3.24)
project(hola_laya_bridge LANGUAGES C CXX)

set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_COMMON OFF CACHE BOOL "" FORCE)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC AND DEFINED VCPKG_TARGET_TRIPLET AND VCPKG_TARGET_TRIPLET MATCHES "-static$")
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)
endif()

include(FetchContent)
FetchContent_Declare(
  ggml
  GIT_REPOSITORY https://github.com/ggml-org/ggml.git
  GIT_TAG 456172ec733a135778adcd32d00e576a58232e45
  GIT_SHALLOW FALSE
)
FetchContent_MakeAvailable(ggml)

find_package(nlohmann_json 3.11 QUIET)
if(NOT nlohmann_json_FOUND)
  FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
  )
  FetchContent_MakeAvailable(nlohmann_json)
endif()

find_package(ICU REQUIRED COMPONENTS uc i18n data)

set(LAYA_VENDOR "${CMAKE_CURRENT_SOURCE_DIR}/../vendor/laya")

set(LAYA_RUNTIME_SOURCE "${LAYA_VENDOR}/src/runtime.cpp")
set(LAYA_RUNTIME_PATCHED "${CMAKE_CURRENT_BINARY_DIR}/laya-runtime.cpp")
file(READ "${LAYA_RUNTIME_SOURCE}" LAYA_RUNTIME_ORIGINAL)
set(LAYA_RUNTIME_TEXT "${LAYA_RUNTIME_ORIGINAL}")
string(REPLACE
  "std::vector<float> floats(size_t(count));"
  "std::vector<float> floats(static_cast<size_t>(count), 0.0f);"
  LAYA_RUNTIME_TEXT
  "${LAYA_RUNTIME_TEXT}")
if(LAYA_RUNTIME_TEXT STREQUAL LAYA_RUNTIME_ORIGINAL)
  message(FATAL_ERROR "Expected Laya runtime portability patch target was not found")
endif()
file(WRITE "${LAYA_RUNTIME_PATCHED}" "${LAYA_RUNTIME_TEXT}")

add_library(laya STATIC
  "${LAYA_VENDOR}/src/decision.cpp"
  "${LAYA_VENDOR}/src/precision.cpp"
  "${LAYA_VENDOR}/src/tokenizer.cpp"
  "${LAYA_RUNTIME_PATCHED}"
  "${LAYA_VENDOR}/src/protocol.cpp"
)
target_include_directories(laya PUBLIC "${LAYA_VENDOR}/include")
target_compile_features(laya PUBLIC cxx_std_20)
target_compile_options(laya PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/W4>
  $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>)
if(MSVC AND DEFINED VCPKG_TARGET_TRIPLET AND VCPKG_TARGET_TRIPLET MATCHES "-static$")
  target_compile_definitions(laya PUBLIC U_STATIC_IMPLEMENTATION)
endif()
target_link_libraries(laya PUBLIC
  ggml
  nlohmann_json::nlohmann_json
  ICU::i18n
  ICU::uc
  ICU::data
  ${CMAKE_DL_LIBS})

add_library(hola-laya SHARED bridge.cpp)
target_compile_features(hola-laya PRIVATE cxx_std_20)
target_compile_definitions(hola-laya PRIVATE HOLA_LAYA_BUILD=1)
target_include_directories(hola-laya PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../include")
target_link_libraries(hola-laya PRIVATE laya)
if(APPLE)
  set_target_properties(hola-laya PROPERTIES
    BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "@loader_path")
elseif(NOT WIN32)
  set_target_properties(hola-laya PROPERTIES
    BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "$ORIGIN")
  target_link_options(hola-laya PRIVATE LINKER:--disable-new-dtags)
endif()

set(LAYA_BIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../bin")
set_target_properties(hola-laya PROPERTIES
  OUTPUT_NAME "hola-laya"
  LIBRARY_OUTPUT_DIRECTORY "${LAYA_BIN_DIR}"
  RUNTIME_OUTPUT_DIRECTORY "${LAYA_BIN_DIR}"
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/lib"
  LIBRARY_OUTPUT_DIRECTORY_RELEASE "${LAYA_BIN_DIR}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${LAYA_BIN_DIR}"
  ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_BINARY_DIR}/lib")

if(WIN32)
  set_target_properties(hola-laya PROPERTIES PREFIX "" SUFFIX ".dll")
elseif(APPLE)
  set_target_properties(hola-laya PROPERTIES PREFIX "lib" SUFFIX ".dylib")
else()
  set_target_properties(hola-laya PROPERTIES PREFIX "lib" SUFFIX ".so")
endif()
