#!/usr/bin/env bash
# Build the runtime, Aurora, SDL3, the runtime's tests and the port's title for the PS5, without the game.
#
#   ps5/tools/build.sh [OUT_DIR [TARGET...]]      default build/ps5
#
# Each test is a title folder, OUT_DIR/<test>.title/PPSA99413, to upload one at a time.
# OUT_DIR/emissary.title/PPSA99412 is the port's title, so far without the game (src/proof.cpp).
# TARGETs replace the ninja targets built before it, which is always built.
#
#   JOBS             parallel compiles (default 5)
#   PS5_VULKAN_DIR   PS5_Vulkan, set up by setup.sh (default ../ref/PS5_Vulkan)
#   PS5_PAYLOAD_SDK  the SDK (default ../ref/toolchain/ps5-payload-sdk)
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
vulkan=$(cd -- "${PS5_VULKAN_DIR:-$root/../ref/PS5_Vulkan}" && pwd)
sdk=$(cd -- "${PS5_PAYLOAD_SDK:-$root/../ref/toolchain/ps5-payload-sdk}" && pwd)
mkdir -p "${1:-$root/build/ps5}"
build=$(cd -- "${1:-$root/build/ps5}" && pwd)
[[ $# -gt 0 ]] && shift

# What does not build upstream (psq, docs/ps5/toolchain.md 3) or does not exist on the console (JIT,
# flat memory, huge pages, macOS, the lean window's file variant) is left out, as is host_fma
# (the fma of builds for CPUs without FMA).
tests=(
    cr_logical cr_field module_function_match det_clock platform_paths disc_image
    fighter_outline edge_mesh outline_config runtime_config nand_save sd_overlay save_key nand_settings
    sc_serial input_expr b0xx_keyboard spirv_cache host_context save_states host_fault_context
    lean_window executable_range interpreter_call_forms guest_memory_map gecko_handler
)

# What the runtime's objects do not pull in by themselves: nothing links them until the game does
libraries=(
    mkw_runtime_common GekkoNet mbedtls mbedx509 mbedcrypto SDL3-static
    aurora_core aurora_gx aurora_gd aurora_os aurora_pad aurora_si aurora_mtx aurora_vi aurora_ms aurora_main
    aurora_card
    mkw_pugixml mkw_fatfs
)

console=$build/console.o
sh "$root/ps5/tools/cc-init-array.sh" "$sdk/bin/prospero-clang" -O2 -g1 -c "$root/ps5/src/console.c" -o "$console"
cmake -G Ninja -S "$root/wiicompiled/runtime" -B "$build" \
    -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" \
    -DCMAKE_PROJECT_mkw_recompiled_INCLUDE="$root/ps5/cmake/ps5-title.cmake" \
    -DPS5_PORT_DIR="$root" -DPS5_VULKAN_DIR="$vulkan" -DPS5_CONSOLE_OBJECT="$console" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_VERBOSE_MAKEFILE=OFF \
    -DMKW_BUILD_PRODUCTS=OFF -DMKW_BUILD_INTERPRETER_TESTS=ON -DMKW_JIT=ON
targets=("${tests[@]/#/mkw_}")
[[ $# -gt 0 ]] || set -- "${libraries[@]}" "${targets[@]/%/_tests}"
# -k 0: one test that fails to link must not hide the others
ninja -C "$build" -j "${JOBS:-5}" -k 0 mkw_platform "$@"

runtime=$root/wiicompiled/runtime
"$sdk/bin/prospero-clang++" -std=c++20 -O2 -g1 -Wall -march=x86-64-v3 -mno-vzeroupper -fno-omit-frame-pointer \
    -fexperimental-library -fno-emulated-tls -ftls-model=local-exec -DMKW_PLATFORM_PS5=1 \
    -I "$root/ps5/include" -I "$runtime/include" \
    -isystem "$runtime/third_party/toml11" -c "$root/ps5/src/proof.cpp" -o "$build/proof.o"
PS5_RADV=0 PS5_VULKAN_DIR=$vulkan PS5_PAYLOAD_SDK=$sdk bash "$root/ps5/tools/link-title.sh" \
    "$build/emissary.title" "$root/ps5/sce_sys" "$console" "$build/proof.o" "$build/libmkw_platform.a"
