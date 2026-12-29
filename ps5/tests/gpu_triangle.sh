#!/usr/bin/env bash
# Build the SDL_GPU triangle title (docs/ps5/planos/3.1-video-sdl.md).
#
#   ps5/tests/gpu_triangle.sh [OUT_DIR]          default build/gpu_triangle; writes OUT_DIR/gpu_triangle.title/PPSA99413
#   ps5/tests/gpu_triangle.sh --host [OUT_DIR]   default build/gpu_triangle-pc; writes OUT_DIR/gpu_triangle
#
#   JOBS   parallel compiles (default 5)
#
# The console title declares 120 Hz output (attribute3 524352, 0x80040, in OUT_DIR/sce_sys) and links
# RADV with ps5/tools/radv-vrr.sh's fix. OUT_DIR/param-262208.json is the same with 0x40040, to put in
# the title's sce_sys/ as param.json.
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
tests=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$tests/../.." && pwd)
host=false
[[ ${1:-} == --host ]] && { host=true; shift; }

if $host; then
    out=${1:-$root/build/gpu_triangle-pc}
    cmake -G Ninja -S "$tests/gpu_triangle" -B "$out" -DCMAKE_BUILD_TYPE=Release
else
    out=${1:-$root/build/gpu_triangle}
    vulkan=$(cd -- "${PS5_VULKAN_DIR:-$root/../ref/PS5_Vulkan}" && pwd)
    sdk=$(cd -- "${PS5_PAYLOAD_SDK:-$root/../ref/toolchain/ps5-payload-sdk}" && pwd)
    mkdir -p "$out"
    out=$(cd -- "$out" && pwd)
    export RADV_ARCHIVE=$out/radv/libvulkan_radeon.ps5.a
    PS5_VULKAN_DIR=$vulkan bash "$root/ps5/tools/radv-vrr.sh" "$RADV_ARCHIVE"
    mkdir -p "$out/sce_sys"
    cp "$tests/sce_sys/icon0.png" "$out/sce_sys/"
    declare_attribute3() { sed "s/\"attribute3\": 0,/\"attribute3\": $1,/" "$tests/sce_sys/param.json"; }
    declare_attribute3 524352 > "$out/sce_sys/param.json"
    declare_attribute3 262208 > "$out/param-262208.json"
    grep -q '"attribute3": 524352,' "$out/sce_sys/param.json"
    rm -f "$out/gpu_triangle"  # ninja does not see that the driver or param.json changed
    sh "$root/ps5/tools/cc-init-array.sh" "$sdk/bin/prospero-clang" -O2 -g1 -c "$root/ps5/src/console.c" -o "$out/console.o"
    cmake -G Ninja -S "$tests/gpu_triangle" -B "$out" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" \
        -DCMAKE_PROJECT_gpu_triangle_INCLUDE="$root/ps5/cmake/ps5-title.cmake" \
        -DPS5_PORT_DIR="$root" -DPS5_VULKAN_DIR="$vulkan" -DPS5_CONSOLE_OBJECT="$out/console.o" \
        -DPS5_SCE_SYS="$out/sce_sys"
fi
ninja -C "$out" -j "${JOBS:-5}" gpu_triangle
