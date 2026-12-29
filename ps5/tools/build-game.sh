#!/usr/bin/env bash
# From the person's own disc image to the game's title folder for the PS5: translate (when what the
# translator reads or the disc changed: translate.py), compile and link, package.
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
# Another worktree can build into the same OUT_DIR: only what differs from the last build recompiles.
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

# The translator's project file asks for .NET's server GC, one heap per CPU: it then runs out of memory on a 16 GB PC
# with other programs open. The workstation GC, made to compact, peaks near 4.7 GB (under MemoryMax=7G its heap limit
# is 5.25 GB; 4.4 GB was not enough).
DOTNET_gcServer=0 DOTNET_gcConcurrent=0 DOTNET_GCConserveMemory=9 python3 "$root/ps5/tools/translate.py" --cmake cmake --translate-only --disc="$disc" \
    --build-dir="$out/translate" --jobs="$jobs"

# The title compiles ps5/ from a copy whose path does not name this worktree, or every build from another one would
# recompile everything. Copied by content: a file that differs gets a new mtime, the others keep theirs.
port=$out/port
mkdir -p "$port"
rsync -rpc --delete "$root/ps5" "$port/"

# RADV with the port's VideoOut fix, or no title: the link takes it from RADV_ARCHIVE
export RADV_ARCHIVE=$out/radv/libvulkan_radeon.ps5.a
PS5_VULKAN_DIR=$vulkan PS5_PAYLOAD_SDK=$sdk bash "$root/ps5/tools/radv-vrr.sh" "$RADV_ARCHIVE"

console=$out/console.o
sh "$port/ps5/tools/cc-init-array.sh" "$sdk/bin/prospero-clang" -O2 -g1 -c "$port/ps5/src/console.c" -o "$console"
# The staged tree of the translation, which has generated/ beside runtime/
cmake -G Ninja -S "$out/translate/source/wiicompiled/runtime" -B "$out/native" \
    -DCMAKE_TOOLCHAIN_FILE="$sdk/toolchain/prospero.cmake" \
    -DCMAKE_PROJECT_mkw_recompiled_INCLUDE="$port/ps5/cmake/ps5-title.cmake" \
    -DPS5_PORT_DIR="$port" -DPS5_VULKAN_DIR="$vulkan" -DPS5_CONSOLE_OBJECT="$console" \
    -DPS5_SCE_SYS="$port/ps5/sce_sys" \
    -DCMAKE_BUILD_TYPE=Release -DMKW_TRANSLATED_COMPILE_JOBS="$jobs" \
    -DMKW_BUILD_PRODUCTS=ON -DBRAWL_ONLINE_ROOT= -DMKW_JIT=ON
# Ninja sees neither RADV's archive nor what link-title.sh compiles: link again each time
rm -f "$out/native/WiiCompiled"
# expansion_gate.py (a report after the link) starts one objdump per CPU unless told otherwise
MKW_GATE_JOBS=$jobs ninja -C "$out/native" -j "$jobs" WiiCompiled

# What the build leaves beside the executable and the runtime expects there
app=$out/native/WiiCompiled.title/PPSA99412
cp -r "$out/native/wii_bootstrap" "$app/"
cp "$out/native/dsp_coef.bin" "$out/native/cacert.pem" "$app/"
cp "$root/tools/cheats-RSBE01.ini" "$app/default-cheats.ini"   # the starter cheat list (gecko.cpp copies it into UserData)
printf '==> %s\n' "$app"
