#!/usr/bin/env python3
"""Refuse a title whose native TLS the loader would not take or PS5_Vulkan's converter lost in silence: compare
link/title.elf with link/eboot.elf.

  check_tls_title.py title.elf eboot.elf

SPDX-License-Identifier: GPL-3.0-or-later
"""
import struct
import sys


def segments(path):
    data = open(path, "rb").read()
    table, = struct.unpack_from("<Q", data, 0x20)
    size, count = struct.unpack_from("<HH", data, 0x36)
    return data, [struct.unpack_from("<IIQQQQQQ", data, table + i * size) for i in range(count)]


def tls(path):
    data, headers = segments(path)
    found = [h for h in headers if h[0] == 7]
    assert len(found) == 1 and found[0][6], f"{path}: no PT_TLS with content"
    _, _, offset, address, _, file_size, memory_size, alignment = found[0]
    # The console's loader refuses the whole title above 32: "alignment of segment 7 is 40. it must be less than 32"
    assert alignment <= 32, f"{path}: PT_TLS aligned to {alignment}, the console's loader takes 32 at most"
    loads = [h for h in headers if h[0] == 1 and h[3] <= address and address + file_size <= h[3] + h[5]]
    assert len(loads) == 1, f"{path}: the TLS template is in no PT_LOAD's file bytes"
    assert offset - loads[0][2] == address - loads[0][3], f"{path}: PT_TLS offset is not where that PT_LOAD maps it"
    assert address % alignment == 0, f"{path}: PT_TLS address not aligned"
    return (address, file_size, memory_size, alignment), data[offset:offset + file_size]


title, eboot = tls(sys.argv[1]), tls(sys.argv[2])
assert title[0] == eboot[0], f"PT_TLS (address, filesz, memsz, align) differs: title {title[0]}, eboot {eboot[0]}"
assert title[1] == eboot[1], "initial values of TLS differ between title.elf and eboot.elf"
for magic in (0x1122334455667788, 0xA11A11A11A11A100, 0xA11A11A11A11A107):
    assert struct.pack("<Q", magic) in eboot[1], f"initial value {magic:#x} is not in eboot.elf's TLS template"
address, file_size, memory_size, alignment = title[0]
print(f"==> TLS: address {address:#x} filesz {file_size:#x} memsz {memory_size:#x} align {alignment:#x}, "
      "same bytes in title.elf and eboot.elf")
