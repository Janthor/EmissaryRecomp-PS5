#!/usr/bin/env bash
# check-elf.sh accepts plain and BLAKE3 code, and refuses AVX-512 on any register width.
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
check=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/check-elf.sh
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

expect() { # expect pass|fail NAME INSTRUCTION
    printf '.text\n.globl %s\n%s:\n%s\nret\n' "$2" "$2" "$3" | clang -c -x assembler - -o "$work/a.o"
    if bash "$check" "$work/a.o" > /dev/null 2>&1; then got=pass; else got=fail; fi
    [[ $got == "$1" ]] || { echo "$2 '$3': expected $1, got $got" >&2; exit 1; }
}
expect pass plain 'vaddps %ymm1, %ymm2, %ymm3'
expect pass blake3_hash_many_avx512 'vmovdqa64 %zmm1, %zmm2'
expect fail zmm 'vmovdqa64 %zmm1, %zmm2'
expect fail xmm_only 'vmovdqa64 %xmm1, %xmm2'
expect fail high_register 'vaddps %xmm17, %xmm2, %xmm3'
expect fail mask 'kmovw %eax, %k1'
expect fail segment 'vmovdqu64 %fs:(%rax), %xmm1'
printf '' | clang -c -x assembler - -o "$work/empty.o"
! bash "$check" "$work/empty.o" > /dev/null 2>&1 || { echo "an empty ELF passed" >&2; exit 1; }
echo "check-elf.sh: ok"
