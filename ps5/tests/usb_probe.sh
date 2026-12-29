#!/usr/bin/env bash
# Build the GameCube adapter probe titles (docs/ps5/planos/4.12-adaptador-gamecube.md, step a).
#
#   ps5/tests/usb_probe.sh [OUT_DIR]   default build/usb_probe; writes OUT_DIR/PPSA99413
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
tests=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$tests/../.." && pwd)
sdk=${PS5_PAYLOAD_SDK:-$root/../ref/toolchain/ps5-payload-sdk}
out=${1:-$root/build/usb_probe}
mkdir -p "$out/obj"
cc=$sdk/bin/prospero-clang
flags=(-O2 -g1 -Wall -march=x86-64-v3 -mno-vzeroupper -fno-omit-frame-pointer -DMKW_PLATFORM_PS5=1
    -I "$root/../ref/PS5_PayloadSDK/platform/include")
"$cc" "${flags[@]}" -c "$root/ps5/src/console.c" -o "$out/obj/console.o"
# libSceUsbd has no stub in the SDK: the same source names the imports
"$cc" -fPIC -DUSBD_STUB -c "$tests/usb_probe.c" -o "$out/obj/usbd_stub.o"
"$sdk/bin/prospero-lld" --shared -soname libSceUsbd.sprx -o "$out/libSceUsbd.so" "$out/obj/usbd_stub.o"

"$cc" "${flags[@]}" -c "$tests/usb_probe.c" -o "$out/obj/usb_probe.o"
PS5_RADV=0 PS5_EXTRA_STUBS=$out/libSceUsbd.so bash "$root/ps5/tools/link-title.sh" "$out" "$tests/sce_sys" \
    "$out/obj/console.o" "$out/obj/usb_probe.o" "$out/libSceUsbd.so" "$sdk/target/lib/libSceSysmodule.so"
