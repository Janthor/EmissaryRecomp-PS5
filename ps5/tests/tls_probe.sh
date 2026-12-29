#!/usr/bin/env bash
# Build the native TLS and locality probe (docs/ps5/planos/6.7-velocidade.md, step d2).
#
#   ps5/tests/tls_probe.sh [OUT_DIR]          default build/tls_probe; writes OUT_DIR/PPSA99413
#   ps5/tests/tls_probe.sh --host [OUT_DIR]   default build/tls_probe-pc; builds and runs on this PC
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
tests=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$tests/../.." && pwd)
libco=$root/wiicompiled/runtime/third_party/libco
host=false
[[ ${1:-} == --host ]] && { host=true; shift; }
# -O2 and the flags of the other test titles; prospero-clang adds -femulated-tls, as for the game, and the
# native file takes it back after it
flags=(-O2 -g1 -Wall -march=x86-64-v3 -mno-vzeroupper -fno-omit-frame-pointer -I "$libco")
native=(-fno-emulated-tls -ftls-model=local-exec)

if $host; then
    out=${1:-$root/build/tls_probe-pc}
    mkdir -p "$out/obj"
    clang "${flags[@]}" -femulated-tls -w -c "$libco/libco.c" -o "$out/obj/libco.o"
    clang++ "${flags[@]}" -femulated-tls -std=c++20 -c "$tests/tls_probe.cpp" -o "$out/obj/tls_probe.o"
    clang++ "${flags[@]}" "${native[@]}" -std=c++20 -c "$tests/tls_probe_native.cpp" -o "$out/obj/tls_probe_native.o"
    clang++ -pthread "$out"/obj/{tls_probe,tls_probe_native,libco}.o -o "$out/tls_probe"
    "$out/tls_probe" "$out/tls_probe.log"
    exit
fi

out=${1:-$root/build/tls_probe}
sdk=${PS5_PAYLOAD_SDK:-$root/../ref/toolchain/ps5-payload-sdk}
mkdir -p "$out/obj"
flags+=(-DMKW_PLATFORM_PS5=1)
"$sdk/bin/prospero-clang" "${flags[@]}" -c "$root/ps5/src/console.c" -o "$out/obj/console.o"
"$sdk/bin/prospero-clang" "${flags[@]}" -w -c "$libco/libco.c" -o "$out/obj/libco.o"
"$sdk/bin/prospero-clang++" "${flags[@]}" -std=c++20 -c "$tests/tls_probe.cpp" -o "$out/obj/tls_probe.o"
"$sdk/bin/prospero-clang++" "${flags[@]}" "${native[@]}" -std=c++20 -c "$tests/tls_probe_native.cpp" \
    -o "$out/obj/tls_probe_native.o"
PS5_RADV=0 bash "$root/ps5/tools/link-title.sh" "$out" "$tests/sce_sys" \
    "$out"/obj/{console,tls_probe,tls_probe_native,libco}.o
# link-title.sh checked the title already: the probe's own initial values too
python3 -I "$root/ps5/tools/check-tls.py" "$out/link/title.elf" "$out/link/eboot.elf" \
    0x1122334455667788 0xA11A11A11A11A100 0xA11A11A11A11A107
