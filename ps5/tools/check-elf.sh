#!/usr/bin/env bash
# Refuse an ELF with AVX-512 code: the PS5's Zen 2 has none, and the title dies before main.
#
#   ps5/tools/check-elf.sh ELF...
#
# Give it the linked ELF with symbols (link/llvm-pie.elf), not the converted eboot.elf: only
# BLAKE3's own AVX-512 functions are allowed, by name, because they are picked by cpuid.
# An EVEX instruction starts with 0x62; searching for %zmm alone misses those on %xmm and %ymm.
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
[[ $# -gt 0 ]] || { sed -n '2,9s/^# \{0,1\}//p' "$0" >&2; exit 2; }
objdump=$(command -v llvm-objdump) || { echo "check-elf.sh: llvm-objdump was not found" >&2; exit 2; }

status=0
for elf; do
    # insns guards against a file that disassembles to nothing passing as clean
    "$objdump" -d "$elf" | awk -v elf="$elf" '
        /^[0-9a-f]+ </ { name = $2; gsub(/[<>:]/, "", name); next }
        /^ *[0-9a-f]+: / { insns++ }
        /^ *[0-9a-f]+: ((2e|3e|64|65|67) )*62 / || /%k[0-7]/ {
            if (name !~ /^blake3_[a-z_]+_avx512$/) { bad[name]++; total++ }
        }
        END {
            if (!insns) { print elf ": no code was disassembled" > "/dev/stderr"; exit 1 }
            for (name in bad) printf "%s: %d AVX-512 instructions in %s\n", elf, bad[name], name > "/dev/stderr"
            if (total) exit 1
            printf "%s: ok, %d instructions\n", elf, insns
        }' || status=1
done
exit $status
