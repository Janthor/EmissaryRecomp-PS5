#!/usr/bin/env bash
# Link a title with PS5_Vulkan's recipe and package its folder.
#
#   ps5/tools/link-title.sh OUT_DIR SCE_SYS_DIR OBJECT|ARCHIVE|LINKER_FLAG...
#
# Writes OUT_DIR/link/title.elf (with symbols, checked by check-elf.sh) and OUT_DIR/<TITLE_ID>/,
# ready to upload. SCE_SYS_DIR has param.json, which names the title, and its art.
# The arguments may be CMake's link line: what is meant for the compiler driver is dropped.
#
#   PS5_VULKAN_DIR   PS5_Vulkan, set up by setup.sh (default ../ref/PS5_Vulkan)
#   PS5_PAYLOAD_SDK  the SDK (default ../ref/toolchain/ps5-payload-sdk)
#   PS5_CLANG        its --print-resource-dir names the compiler-rt to link (default setup.sh's)
#   PS5_RADV=0       leave the Vulkan driver out, for a title that draws nothing
#   PS5_EXTRA_STUBS  a stub .so for a module the SDK has none for, also given among the arguments
#
# From PS5_WindWakerHD's ps5/tools/link-title.sh, changed for this port.
# Copyright (C) 2026 Mihawk
# SPDX-License-Identifier: MIT
set -euo pipefail

[[ $# -ge 3 ]] || { sed -n '2,16s/^# \{0,1\}//p' "$0" >&2; exit 2; }
out=$1 sce_sys=$2
shift 2
tools=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ref=$tools/../../../ref
vulkan=$(cd -- "${PS5_VULKAN_DIR:-$ref/PS5_Vulkan}" && pwd)
sdk=$(cd -- "${PS5_PAYLOAD_SDK:-$vulkan/../toolchain/ps5-payload-sdk}" && pwd)
export PS5_CLANG=${PS5_CLANG:-$(cd -- "$vulkan/../toolchain" && pwd)/ps5-clang}
native=$vulkan/tooling/native
tool=$vulkan/build/host/ps5-native-tool
for file in "$tool" "$sce_sys/param.json" "$sdk/bin/prospero-lld" "$vulkan/tools/radv-link.sh" \
        "$vulkan/runtime/libc.prx" "$PS5_CLANG"; do
    [[ -e $file ]] || { echo "link-title.sh: missing $file (run ps5/tools/setup.sh)" >&2; exit 2; }
done

objects=()
for argument in "$@"; do
    case $argument in
    -Xlinker | --start-group | --end-group) ;; # one group holds everything below
    *) objects+=("$argument") ;;
    esac
done

link=$out/link
mkdir -p "$link/stubs"
# Native TLS, as the CMake build's (cmake/ps5-title.cmake)
cc() { PS5_PAYLOAD_SDK="$sdk" sh "$vulkan/tooling/prospero-clang18" -fno-emulated-tls -ftls-model=local-exec "$@"; }

if [[ ${PS5_RADV:-1} == 0 ]]; then
    archive=$link/no-radv.a
    rm -f "$archive"
    "$sdk/bin/llvm-ar" rc "$archive"
else
    archive=${RADV_ARCHIVE:-$vulkan/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a}
fi

cc -std=c++20 -O2 -fno-exceptions -fno-rtti -c "$native/app_crt.cpp" -o "$link/app_crt.o"
cc -std=c11 -O2 -c "$tools/../src/shims.c" -o "$link/shims.o"
# RADV calls AGC, which the SDK has no stubs for: these name its imports
stubs=()
for library in libSceAgc:agc_canary_link_stub libSceAgcDriver:agc_driver_canary_link_stub; do
    name=${library%%:*}
    cc -std=c11 -O2 -fPIC -c "$vulkan/vendor/ps5/sdk/stubs/${library##*:}.c" -o "$link/stubs/$name.o"
    "$sdk/bin/prospero-lld" --shared -soname "$name.prx" -o "$link/stubs/$name.so" "$link/stubs/$name.o"
    stubs+=("$link/stubs/$name.so")
done

# The display's timing (src/videoout.c), for a title that has the driver that flips
own=("$link/shims.o")
if [[ ${PS5_RADV:-1} != 0 ]]; then
    cc -std=c11 -O2 -I "$tools/../include" -c "$tools/../src/videoout.c" -o "$link/videoout.o"
    own+=("$link/videoout.o")
fi

# Where threads run and the sampler, both off without their env.txt variables (src/affinity.c, src/sampler.c)
for source in affinity sampler; do
    cc -std=c11 -O2 -g1 -fno-omit-frame-pointer -c "$tools/../src/$source.c" -o "$link/$source.o"
    own+=("$link/$source.o")
done

# shellcheck source=/dev/null
source "$vulkan/tools/radv-link.sh"
radv_link_recipe "$vulkan" "$sdk" "$archive"
radv_linker_script=(-T "$tools/title.ld") # PS5_Vulkan's layout with a PT_TLS
# src/affinity.c stands in front of the platform's pthread_create wrap, which a copy of the archive renames
platform=$link/libps5platform.a
"$sdk/bin/llvm-objcopy" --redefine-sym __wrap_pthread_create=ps5_platform_pthread_create \
    "$sdk/target/lib/libps5platform.a" "$platform"
radv_link_inputs=("${radv_link_inputs[@]/#"$sdk/target/lib/libps5platform.a"/$platform}")
# libc names that no module a title loads exports: src/shims.c answers each as ps5dl_<name>.
# They stay local, because the title converter refuses exports.
mapfile -t shims < <("$sdk/bin/llvm-nm" --defined-only "$link/shims.o" | sed -n 's/.* T ps5dl_//p')
{ printf '{\n    local:\n'; printf '        %s;\n' "${shims[@]}"; printf '};\n'; } > "$link/shims.map"
radv_link_flags+=(--version-script "$link/shims.map")
for name in "${shims[@]}"; do radv_link_flags+=("--defsym=$name=ps5dl_$name"); done
# src/console.c, which the caller links: what writes to standard output or error goes to klog and
# the log file, and main starts with its checks; the ways a run ends flush the log (src/log_file.h)
for name in printf vprintf fprintf vfprintf puts fputs putchar putc fputc fwrite perror write main \
        abort exit _Exit _exit raise; do
    radv_link_flags+=("--wrap=$name")
done
# src/shims.c stands in front of each libc function it has a __wrap_ for: sysconf, and those that
# take a path, which a title's libc does not read when it is relative. src/videoout.c: the flips.
mapfile -t wraps < <("$sdk/bin/llvm-nm" --defined-only "${own[@]}" | sed -n 's/.* T __wrap_//p')
for name in "${wraps[@]}"; do radv_link_flags+=("--wrap=$name"); done
# A weak name nobody defines (the runtime's translations that only other builds have, the profiler's
# hook) is null, as on the PC. As an import, the title converter would refuse it: no module exports it.
radv_link_flags+=(-z nodynamic-undefined-weak)

elf=$link/title.elf
"$sdk/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
    --version-script "$native/app-symbols.map" --exclude-libs=ALL -e _start -o "$elf" \
    "$link/app_crt.o" "${own[@]}" \
    --start-group "${objects[@]}" "$sdk/target/lib/libc++experimental.a" --end-group \
    "${stubs[@]}" "${radv_link_inputs[@]}" --as-needed "$sdk"/target/lib/*.so

# An import only these two stubs define links, and is null at run time: its first call jumps to 0
null_imports=$(comm -23 \
    <("$sdk/bin/llvm-nm" -D --undefined-only "$elf" | awk '$1 == "U" { sub(/@.*/, "", $2); print $2 }' | sort -u) \
    <(for library in "$sdk"/target/lib/*.so "${stubs[@]}" ${PS5_EXTRA_STUBS:+"$PS5_EXTRA_STUBS"}; do
        case ${library##*/} in libkernel_sys.so | libScePosixForWebKit.so) continue ;; esac
        "$sdk/bin/llvm-nm" -D --defined-only "$library" 2> /dev/null | awk '{ print $NF }'
    done | sort -u))
[[ -z $null_imports ]] ||
    { echo "link-title.sh: null at run time, bind them in src/shims.c: ${null_imports//$'\n'/ }" >&2; exit 1; }
bash "$tools/check-elf.sh" "$elf"

"$tool" link --in "$elf" --out "$link/eboot.elf" --stub-dir "$sdk/target/lib" \
    --stub "${stubs[0]}" --stub "${stubs[1]}" --module-sdk 0x02000009 --companion-sdk 0x08050001 \
    --file-name eboot.elf ${PS5_EXTRA_STUBS:+--stub "$PS5_EXTRA_STUBS"}
python3 -I "$tools/check-tls.py" "$elf" "$link/eboot.elf"
title_id=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["titleId"])' "$sce_sys/param.json")
app=$out/$title_id
mkdir -p "$app/sce_sys" "$app/sce_module"
"$tool" self --sign --in "$link/eboot.elf" --out "$app/eboot.bin" --magic 0x1D3D154F
"$tool" self --inspect --file "$app/eboot.bin" > /dev/null
cp "$sce_sys"/* "$app/sce_sys/"
(cd "$vulkan/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)
cp "$vulkan/runtime/libc.prx" "$app/sce_module/"
printf '==> %s: %s (eboot.bin %s bytes)\n' "$title_id" "$app" "$(stat -c %s "$app/eboot.bin")"
