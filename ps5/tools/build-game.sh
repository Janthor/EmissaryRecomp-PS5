#!/usr/bin/env bash
# From the person's own disc image to the game's title folder for the PS5: translate (when the
# translator's inputs or the disc changed), compile and link, package.
#
#   ps5/tools/build-game.sh DISC [OUT_DIR]      default build/ps5-game
#
# The title folder is OUT_DIR/native/WiiCompiled.title/PPSA99412, and the ELF with symbols
# OUT_DIR/native/WiiCompiled.title/link/title.elf. The disc image is not part of it: it goes to
# /app0/disc on the console, once. Nothing under OUT_DIR belongs in git.
#
#   JOBS             parallel compiles (default 4)
#   PS5_VULKAN_DIR   PS5_Vulkan, set up by setup.sh (default ../ref/PS5_Vulkan)
#   PS5_PAYLOAD_SDK  the SDK (default ../ref/toolchain/ps5-payload-sdk)
#
# Needs about 7 GB of RAM headroom; on a busy machine run it under a memory limit, such as
# systemd-run --user --scope -p MemoryMax=7G.
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
[[ $# -ge 1 ]] || { sed -n '2,12s/^# \{0,1\}//p' "$0" >&2; exit 2; }
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
vulkan=$(cd -- "${PS5_VULKAN_DIR:-$root/../ref/PS5_Vulkan}" && pwd)
sdk=$(cd -- "${PS5_PAYLOAD_SDK:-$root/../ref/toolchain/ps5-payload-sdk}" && pwd)
disc=$1
mkdir -p "${2:-$root/build/ps5-game}/tmp"
out=$(cd -- "${2:-$root/build/ps5-game}" && pwd)
jobs=${JOBS:-4}
export TMPDIR=$out/tmp   # the compiler's and the linker's scratch files: /tmp may be a small tmpfs

# The translator's project file asks for .NET's server GC, one heap per CPU: it then runs out of
# memory on a 16 GB PC with other programs open
DOTNET_gcServer=0 python3 "$root/tools/build.py" --cmake cmake --translate-only --disc="$disc" \
    --build-dir="$out/translate" --jobs="$jobs"

console=$out/console.o
sh "$root/ps5/tools/cc-init-array.sh" "$sdk/bin/prospero-clang" -O2 -g1 -c "$root/ps5/src/console.c" -o "$console"
# The staged tree of the translation, which has generated/ beside runtime/
cmake -G Ninja -S "$out/translate/source/wiicompiled/runtime" -B "$out/native" \
    -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" \
    -DCMAKE_PROJECT_mkw_recompiled_INCLUDE="$root/ps5/cmake/ps5-title.cmake" \
    -DPS5_PORT_DIR="$root" -DPS5_VULKAN_DIR="$vulkan" -DPS5_CONSOLE_OBJECT="$console" \
    -DPS5_SCE_SYS="$root/ps5/sce_sys" \
    -DCMAKE_BUILD_TYPE=Release -DMKW_TRANSLATED_COMPILE_JOBS="$jobs" \
    -DMKW_BUILD_PRODUCTS=ON -DBRAWL_ONLINE_ROOT=
# expansion_gate.py (a report after the link) starts one objdump per CPU unless told otherwise
MKW_GATE_JOBS=$jobs ninja -C "$out/native" -j "$jobs" WiiCompiled

# What the build leaves beside the executable and the runtime expects there
app=$out/native/WiiCompiled.title/PPSA99412
cp -r "$out/native/wii_bootstrap" "$app/"
cp "$out/native/dsp_coef.bin" "$out/native/cacert.pem" "$app/"
printf '==> %s\n' "$app"
