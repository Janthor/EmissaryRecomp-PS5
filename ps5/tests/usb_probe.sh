#!/usr/bin/env bash
# Build the GameCube adapter probe titles (docs/ps5/planos/4.12-adaptador-gamecube.md, step a).
#
#   ps5/tests/usb_probe.sh [OUT_DIR]   default build/usb_probe
#
# Writes two titles of the same ID, one to upload at a time:
#   OUT_DIR/import/PPSA99413     imports libSceUsbd: the one to run
#   OUT_DIR/noimport/PPSA99413   without that import, if the console does not start the first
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
# The NIDs of the probe's libSceUsbd names, as the console's symbol tables spell them
python3 - "$tests/usb_probe.c" >"$out/obj/nids.h" <<'PY'
import base64, hashlib, re, sys
source = open(sys.argv[1]).read()
block = source[source.index("#define USBD(X)"):source.index("#ifdef USBD_STUB")]
names = re.findall(r"X\([^,()]+,\s*(\w+),", block)
suffix = bytes.fromhex("518d64a635ded8c1e6b039b1c3e55230")
def nid(name):  # as PS5_Vulkan's tooling/native/sce_module_writer.cpp
    digest = hashlib.sha1(name.encode() + suffix).digest()[:8][::-1]
    return base64.b64encode(digest, b"+-").decode()[:11]
print("static const char *const usbd_nids[] = {")
for name in names:
    print(f'    "{nid("sceUsbd" + name)}", /* {name} */')
print("};")
PY
# libSceUsbd has no stub in the SDK: the same source names the imports
"$cc" -fPIC -DUSBD_STUB -c "$tests/usb_probe.c" -o "$out/obj/usbd_stub.o"
"$sdk/bin/prospero-lld" --shared -soname libSceUsbd.sprx -o "$out/libSceUsbd.so" "$out/obj/usbd_stub.o"

"$cc" "${flags[@]}" -I "$out/obj" -c "$tests/usb_probe.c" -o "$out/obj/usb_probe.o"
PS5_RADV=0 PS5_EXTRA_STUBS=$out/libSceUsbd.so bash "$root/ps5/tools/link-title.sh" "$out/import" "$tests/sce_sys" \
    "$out/obj/console.o" "$out/obj/usb_probe.o" "$out/libSceUsbd.so" "$sdk/target/lib/libSceSysmodule.so"
"$cc" "${flags[@]}" -I "$out/obj" -DNO_IMPORT -c "$tests/usb_probe.c" -o "$out/obj/usb_probe_noimport.o"
PS5_RADV=0 bash "$root/ps5/tools/link-title.sh" "$out/noimport" "$tests/sce_sys" \
    "$out/obj/console.o" "$out/obj/usb_probe_noimport.o" "$sdk/target/lib/libSceSysmodule.so"
# The NIDs the probe looks for are the ones the converter wrote
nid=$(sed -n 's/.*"\(.*\)", \/\* InterruptTransfer .*/\1/p' "$out/obj/nids.h")
grep -aqF "$nid#" "$out/import/link/eboot.elf"
