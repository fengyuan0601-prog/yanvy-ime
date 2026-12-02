# SPDX-License-Identifier: BSD-3-Clause
cmake_minimum_required(VERSION 3.19)
project(ime_core LANGUAGES CXX)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../version.json" YANVY_CORE_VERSION_JSON)
string(JSON YANVY_CORE_VERSION GET "${YANVY_CORE_VERSION_JSON}" version)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../version.json")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_target(verify_trusted_policy
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/generate_policy.py"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
  COMMENT "Verifying pinned inputs and the compiled trust policy"
  VERBATIM
)
find_path(RIME_INCLUDE_DIR rime_api.h REQUIRED)
find_library(RIME_LIBRARY NAMES rime librime REQUIRED)
add_library(ime_core STATIC ime_core.cpp)
add_dependencies(ime_core verify_trusted_policy)
target_include_directories(ime_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${RIME_INCLUDE_DIR})
target_link_libraries(ime_core PUBLIC ${RIME_LIBRARY})
target_compile_definitions(ime_core PRIVATE YANVY_DISTRIBUTION_VERSION="${YANVY_CORE_VERSION}")
add_executable(ime-core main.cpp)
target_link_libraries(ime-core PRIVATE ime_core)
if(WIN32)
  enable_language(RC)
  # librime 1.10 uses narrow file APIs in several dependency adapters.
  # Tell Windows to use UTF-8 in our engine processes, independently of the
  # system code page. The TSF DLL leaves its host application's locale alone.
  function(yanvy_utf8_engine_host target)
    set(core_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    target_sources(${target} PRIVATE "${core_dir}/windows_utf8.rc")
    target_include_directories(${target} PRIVATE "${core_dir}")
    set_source_files_properties("${core_dir}/windows_utf8.rc"
      PROPERTIES OBJECT_DEPENDS "${core_dir}/windows_utf8.manifest")
    if(MSVC)
      target_link_options(${target} PRIVATE /MANIFEST:NO)
    endif()
  endfunction()
  yanvy_utf8_engine_host(ime-core)
endif()
if(MINGW)
  target_link_options(ime-core PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()
if(MSVC)
  target_compile_options(ime_core PRIVATE /W4 /utf-8 /guard:cf)
  target_link_options(ime-core PRIVATE /GUARD:CF /DYNAMICBASE)
  target_compile_options(ime-core PRIVATE /W4 /utf-8 /guard:cf)
endif()
