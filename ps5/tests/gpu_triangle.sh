#!/usr/bin/env bash
# Build the SDL_GPU triangle title (docs/ps5/planos/3.1-video-sdl.md).
#
#   ps5/tests/gpu_triangle.sh [OUT_DIR]          default build/gpu_triangle; writes OUT_DIR/gpu_triangle.title/PPSA99413
#   ps5/tests/gpu_triangle.sh --host [OUT_DIR]   default build/gpu_triangle-pc; writes OUT_DIR/gpu_triangle
#
#   JOBS   parallel compiles (default 5)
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
    sh "$root/ps5/tools/cc-init-array.sh" "$sdk/bin/prospero-clang" -O2 -g1 -c "$root/ps5/src/console.c" -o "$out/console.o"
    cmake -G Ninja -S "$tests/gpu_triangle" -B "$out" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" \
        -DCMAKE_PROJECT_gpu_triangle_INCLUDE="$root/ps5/cmake/ps5-title.cmake" \
        -DPS5_PORT_DIR="$root" -DPS5_VULKAN_DIR="$vulkan" -DPS5_CONSOLE_OBJECT="$out/console.o"
fi
ninja -C "$out" -j "${JOBS:-5}" gpu_triangle
