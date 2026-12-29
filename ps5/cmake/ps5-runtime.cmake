# The whole runtime, compiled for the console without the game (MKW_BUILD_PRODUCTS=OFF):
# wiicompiled/runtime/cmake/PublicProducts.cmake's mkw_runtime_common without the translator's output.
# Nothing links it: the translated code it calls into is not there.
#
# SPDX-License-Identifier: GPL-3.0-or-later
set(runtime "${CMAKE_CURRENT_SOURCE_DIR}")
# Stands in for the translator's per-game header, as the runtime's own tests do
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ps5-runtime-config/generated/RuntimeConfig.h"
    CONTENT "#pragma once\n#include <cstdint>\nnamespace RuntimeConfig { inline constexpr uint32_t SDA1_BASE = 0, SDA2_BASE = 0; }\n")
set(NO_ASIO_BUILD ON CACHE BOOL "Use application transport" FORCE)
add_subdirectory("${runtime}/third_party/gekkonet/GekkoLib" "${CMAKE_CURRENT_BINARY_DIR}/gekkonet")
target_include_directories(GekkoNet PRIVATE "${runtime}/third_party/gekkonet_compat")

add_library(mkw_runtime_common OBJECT ${SOURCES})
if(MKW_JIT)
    target_include_directories(mkw_runtime_common SYSTEM PRIVATE "${MKW_JIT_XBYAK_DIR}")
    if(MKW_BUILD_INTERPRETER_TESTS)
        include("${CMAKE_CURRENT_LIST_DIR}/jit-suite.cmake")
    endif()
endif()
target_include_directories(mkw_runtime_common PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ps5-runtime-config"
    "${runtime}/include" "${runtime}/src" "${runtime}/.." "${runtime}/../aurora-main/include")
target_compile_features(mkw_runtime_common PRIVATE cxx_std_20)
# Some sources lean on it for <cstdint>
target_precompile_headers(mkw_runtime_common PRIVATE "${runtime}/include/mkw_pch.h")
target_compile_definitions(mkw_runtime_common PRIVATE TARGET_PC SDL_MAIN_HANDLED)
target_compile_options(mkw_runtime_common PRIVATE ${MKW_BASELINE_ARCH_FLAG})
target_link_libraries(mkw_runtime_common PRIVATE aurora::gx aurora::pad aurora::si aurora::vi aurora::mtx GekkoNet
    mkw_platform mkw::pugixml mkw::toml11 mkw::cryptopp mkw::mbedtls mkw::fatfs mkw::disc mkw::libco)
if(TARGET libzstd_static)
    target_link_libraries(mkw_runtime_common PRIVATE libzstd_static)
    target_compile_definitions(mkw_runtime_common PRIVATE SAVE_STATES_ZSTD)
endif()
