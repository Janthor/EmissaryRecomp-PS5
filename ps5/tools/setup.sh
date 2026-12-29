#!/usr/bin/env bash
# Set up what the PS5 port builds with: the SDK, RADV and the packaging tools, at pinned revisions.
#
#   ps5/tools/setup.sh [DIR]       DIR defaults to ../ref, beside this repository
#
# Fills DIR with PS5_Vulkan, PS5_Mesa, PS5_PayloadSDK and toolchain/. The three repositories sit
# side by side because their scripts look for each other by relative path. What is already at its
# pin is kept, so running it again is cheap. A checkout at another revision is an error, not
# overwritten. JOBS limits the build (default 5).
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

vulkan_revision=7f492b4c6f67a4e8c8c67a4272cfeef22abea9cc
# PS5_Vulkan pins these two itself; the check below fails when they stop matching
mesa_revision=1ba9874f478657ccf6da72ce55f0260164cc0bd0
sdk_revision=b83202be73e930050e00de0f1b4d9ec46c0391bf
# The SDK the titles link, newer than RADV's: that one has no ps5_vrange_commit nor ps5_localeconv,
# and hands out direct memory with its old contents
title_sdk_revision=88d6e41ec7ee7e76d871ff14cd78b5cc4c8e5989

zlib_file=zlib-1.3.2.tar.gz
zlib_url=https://github.com/madler/zlib/releases/download/v1.3.2/$zlib_file
zlib_hash=bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16

# Arch's own build: baseline x86-64. CachyOS's has AVX-512, which the PS5 lacks (check-elf.sh)
rt_file=compiler-rt-23.1.7-2-x86_64.pkg.tar.zst
rt_url=https://archive.archlinux.org/packages/c/compiler-rt/$rt_file
rt_hash=cae5d31e4379fa8b78c9f23e9c546577dd093d1863564257744772693ac03f16
rt_member=usr/lib/clang/23/lib/x86_64-pc-linux-gnu/libclang_rt.builtins.a
rt_member_hash=913a97621a6d697b30094eb51d6c7ef4dbe99a2b68d4cfd873a797460e8f4b9e

say() { printf '==> %s\n' "$*"; }
fail() { echo "setup.sh: $*" >&2; exit 2; }

repository=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
dir=${1:-$repository/../ref}
mkdir -p "$dir"
dir=$(cd -- "$dir" && pwd)
jobs=${JOBS:-5}

missing=()
for command in git curl wget unzip rsync make tar zstd flock sha256sum python3 meson ninja \
        clang clang++ llvm-ar llvm-ranlib llvm-objdump glslangValidator; do
    command -v "$command" > /dev/null || missing+=("$command")
done
[[ ${#missing[@]} -eq 0 ]] || fail "missing commands: ${missing[*]}"

fetch() { # fetch URL SHA256 FILE
    if [[ ! -f $3 ]] || ! sha256sum --check --status <<< "$2  $3"; then
        mkdir -p "$(dirname "$3")"
        curl -fsSL --retry 3 -o "$3.download" "$1"
        sha256sum --check --status <<< "$2  $3.download" || fail "$1 does not have the pinned SHA-256"
        mv "$3.download" "$3"
    fi
}

checkout() { # checkout NAME REVISION...: only those commits, not the history; the last one checked out
    local path=$dir/$1 revision
    [[ -d $path/.git ]] || git init -q "$path"
    for revision in "${@:2}"; do
        git -C "$path" cat-file -e "$revision^{commit}" 2> /dev/null ||
            git -C "$path" fetch -q --depth 1 "https://github.com/mihawk-99/$1.git" "$revision"
    done
    git -C "$path" rev-parse -q --verify HEAD > /dev/null || git -C "$path" checkout -q --detach "$revision"
}

say "sources in $dir"
checkout PS5_Vulkan $vulkan_revision
checkout PS5_Mesa $mesa_revision
checkout PS5_PayloadSDK $sdk_revision $title_sdk_revision
vulkan=$dir/PS5_Vulkan
# Only PS5_Vulkan is used from its working tree; the other two are exported at the pin
[[ $(git -C "$vulkan" rev-parse HEAD) == "$vulkan_revision" ]] || fail "$vulkan is not at $vulkan_revision"
grep -qxF "sdk_revision=$sdk_revision" "$vulkan/tools/setup-native-dependencies.sh" &&
    grep -qF "$mesa_revision" "$vulkan/tools/build-radv.sh" ||
    fail "PS5_Vulkan pins another SDK or Mesa: update the revisions in setup.sh"

say "compiler-rt without AVX-512"
toolchain=$dir/toolchain
fetch $rt_url $rt_hash "$toolchain/dl/$rt_file"
# PS5_Vulkan's link finds the builtins through --print-resource-dir, and only them
builtins=$toolchain/resource/lib/linux/libclang_rt.builtins-x86_64.a
mkdir -p "$(dirname "$builtins")"
tar --zstd -xOf "$toolchain/dl/$rt_file" $rt_member > "$builtins"
sha256sum --check --status <<< "$rt_member_hash  $builtins" || fail "$rt_file does not have the pinned builtins"
cat > "$toolchain/ps5-clang" <<'WRAPPER'
#!/bin/sh
# Written by ps5/tools/setup.sh: the system's clang, with the baseline x86-64 builtins for links.
[ "$1" = --print-resource-dir ] && [ $# -eq 1 ] && { echo "$(dirname "$(readlink -f "$0")")/resource"; exit 0; }
exec clang "$@"
WRAPPER
printf '#!/bin/sh\nexec ninja -j%s "$@"\n' "$jobs" > "$toolchain/ninja"
chmod +x "$toolchain/ps5-clang" "$toolchain/ninja"

say "payload SDK for the titles"
title_sdk=$toolchain/ps5-payload-sdk
if [[ ! -f $title_sdk/.ps5-sdk-revision || $(< "$title_sdk/.ps5-sdk-revision") != "$title_sdk_revision" ]]; then
    tree=$(mktemp -d)
    trap 'rm -rf -- "$tree"' EXIT
    git -C "$dir/PS5_PayloadSDK" archive $title_sdk_revision | tar -x -C "$tree"
    bash "$tree/platform/tools/setup-sdk.sh" "$title_sdk" $title_sdk_revision "$toolchain/dl"
fi

say "RADV's payload SDK, zlib and libc.prx"
# zlib.net does not resolve everywhere; PS5_Vulkan accepts the archive when it is already there
fetch $zlib_url $zlib_hash "$vulkan/.deps/native/zlib/$zlib_file"
BUILD_JOBS=$jobs bash "$vulkan/tools/setup-native-dependencies.sh" > /dev/null
if [[ ! -x $vulkan/build/host/ps5-native-tool ]] ||
        ! (cd "$vulkan/runtime" && sha256sum --check --status libc.prx.sha256); then
    bash "$vulkan/tools/rebuild-libc.sh" > /dev/null
    mkdir -p "$vulkan/build/host"
    cp "$vulkan/build/runtime-shim/ps5-native-tool" "$vulkan/build/host/"
fi

say "RADV (release), the long part"
PS5_CLANG=$toolchain/ps5-clang NINJA=$toolchain/ninja bash "$vulkan/tools/build-radv.sh" release

say "ready. For a title's build:"
printf 'export PS5_VULKAN_DIR=%q\nexport PS5_PAYLOAD_SDK=%q\nexport PS5_CLANG=%q\n' \
    "$vulkan" "$title_sdk" "$toolchain/ps5-clang"
