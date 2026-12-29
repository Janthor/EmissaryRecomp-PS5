#!/usr/bin/env bash
# RADV's archive with the port's VideoOut fix (ps5/patches/radv-videoout-vrr.patch): 119.88 Hz is
# kept on a display with VRR.
#
#   ps5/tools/radv-vrr.sh OUT.a
#
# Compiles the one patched file with the flags of PS5_Vulkan's release build and puts its object in
# a copy of that build's archive. Nothing of PS5_Vulkan is written, unless OUT.a names its archive:
# to apply the fix for every title, with no title linking meanwhile,
#
#   ps5/tools/radv-vrr.sh ../ref/PS5_Vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a
#
# The driver's build id, and with it the shader cache, stays the same. build-game.sh and
# tests/gpu_triangle.sh link their titles with such a copy.
#
#   PS5_VULKAN_DIR   PS5_Vulkan, set up by setup.sh (default ../ref/PS5_Vulkan)
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

[[ $# -eq 1 ]] || { sed -n '2,/^# SPDX/s/^# \{0,1\}//p' "$0" >&2; exit 2; }
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
vulkan=$(cd -- "${PS5_VULKAN_DIR:-$root/../ref/PS5_Vulkan}" && pwd)
sdk=$(cd -- "${PS5_PAYLOAD_SDK:-$vulkan/../toolchain/ps5-payload-sdk}" && pwd)
build=$vulkan/.deps/work/radv-build-ps5-release
archive=$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a
source=src/vulkan/wsi/wsi_common_videoout.c
[[ -f $archive && -f $build/compile_commands.json ]] ||
    { echo "radv-vrr.sh: no release build of RADV in $vulkan (run ps5/tools/setup.sh)" >&2; exit 2; }
# The build tree must be the one the archive came from
revision=$(sed -n 's/^revision: //p' "$vulkan/.deps/native/radv-release/PROVENANCE.txt")
[[ $(< "$vulkan/.deps/work/radv-src/.revision") == "$revision" ]] ||
    { echo "radv-vrr.sh: RADV's sources are not at the archive's revision $revision" >&2; exit 2; }

mkdir -p "$(dirname -- "$1")"
out=$(cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
work=$(mktemp -d "$out.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/$(dirname $source)"
cp "$vulkan/.deps/work/radv-src/$source" "$work/$source"
patch -s -N -F0 -p1 -d "$work" < "$root/ps5/patches/radv-videoout-vrr.patch" ||
    { echo "radv-vrr.sh: ps5/patches/radv-videoout-vrr.patch does not apply to RADV's $source at $revision: redo it" >&2
      exit 1; }

# meson's own command for the file, with our source and object in place of the build's
python3 -I - "$build" "$work/$source" "$work/wsi_common_videoout.c.o" <<'PY'
import json, shlex, subprocess, sys
build, source, output = sys.argv[1:]
entry, = [e for e in json.load(open(build + "/compile_commands.json"))
          if e["file"].endswith("/wsi_common_videoout.c")]
command, words = [], iter(shlex.split(entry["command"]))
for word in words:
    if word in ("-MQ", "-MF", "-o", "-c"):
        next(words)
    elif word != "-MD":
        command.append(word)
subprocess.run(command + ["-o", output, "-c", source], cwd=build, check=True)
PY
cp "$archive" "$work/archive.a"
[[ $("$sdk/bin/llvm-ar" t "$work/archive.a" | grep -cx wsi_common_videoout.c.o) == 1 ]] ||
    { echo "radv-vrr.sh: $archive does not have one wsi_common_videoout.c.o" >&2; exit 1; }
"$sdk/bin/llvm-ar" rs "$work/archive.a" "$work/wsi_common_videoout.c.o"
mv "$work/archive.a" "$out"
echo "==> [radv-vrr] $out"
