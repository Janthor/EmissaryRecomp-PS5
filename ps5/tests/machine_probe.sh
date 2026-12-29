#!/usr/bin/env bash
# Build the machine probe (docs/ps5/planos/6.7-velocidade.md, step b).
#
#   ps5/tests/machine_probe.sh [OUT_DIR]          default build/machine_probe; writes OUT_DIR/PPSA99413
#   ps5/tests/machine_probe.sh --host [OUT_DIR]   default build/machine_probe-pc; builds and runs on this PC
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
tests=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$tests/../.." && pwd)
runtime=$root/wiicompiled/runtime
host=false
[[ ${1:-} == --host ]] && { host=true; shift; }
# -O2 and the flags of the other test titles; prospero-clang adds -femulated-tls, as for the game
flags=(-O2 -g1 -Wall -march=x86-64-v3 -mno-vzeroupper -fno-omit-frame-pointer -I "$runtime/include"
    -DMKW_LEAN_MEMORY=1)

if $host; then
    out=${1:-$root/build/machine_probe-pc}
    mkdir -p "$out"
    clang++ "${flags[@]}" -std=c++20 -pthread "$tests/machine_probe.cpp" "$runtime/src/lean_window.cpp" \
        -o "$out/machine_probe"
    "$out/machine_probe" "$out/machine_probe.log"
    exit
fi

out=${1:-$root/build/machine_probe}
sdk=${PS5_PAYLOAD_SDK:-$root/../ref/toolchain/ps5-payload-sdk}
mkdir -p "$out/obj"
flags+=(-DMKW_PLATFORM_PS5=1)
"$sdk/bin/prospero-clang" "${flags[@]}" -c "$root/ps5/src/console.c" -o "$out/obj/console.o"
for source in "$tests/machine_probe.cpp" "$runtime/src/lean_window.cpp"; do
    name=$(basename "$source" .cpp)
    "$sdk/bin/prospero-clang++" "${flags[@]}" -std=c++20 -c "$source" -o "$out/obj/$name.o"
done
PS5_RADV=0 bash "$root/ps5/tools/link-title.sh" "$out" "$tests/sce_sys" "$out"/obj/{console,machine_probe,lean_window}.o
