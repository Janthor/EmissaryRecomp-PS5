#!/usr/bin/env python3
"""Refuse a title whose native TLS the console's loader would not take or PS5_Vulkan's converter lost in silence
(compares link/title.elf with link/eboot.elf), or where a thread_local is in both TLS models.

  check-tls.py title.elf eboot.elf [VALUE...]     VALUE: a 64-bit initial value the template must hold

SPDX-License-Identifier: GPL-3.0-or-later
"""
import struct
import sys

ANCHOR, ANCHOR_VALUE = "ps5_tls_anchor", 0x505335544C530001  # src/shims.c


def segments(data):
    table, = struct.unpack_from("<Q", data, 0x20)
    size, count = struct.unpack_from("<HH", data, 0x36)
    return [struct.unpack_from("<IIQQQQQQ", data, table + i * size) for i in range(count)]


def symbols(data):
    """(name, type, value, size) of each symbol of .symtab."""
    table, = struct.unpack_from("<Q", data, 0x28)
    size, count = struct.unpack_from("<HH", data, 0x3A)
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, table + i * size) for i in range(count)]
    for section in sections:
        if section[1] != 2:  # SHT_SYMTAB
            continue
        names = sections[section[6]][4]
        for at in range(section[4], section[4] + section[5], section[9]):
            name, info, _, _, value, length = struct.unpack_from("<IBBHQQ", data, at)
            yield data[names + name:data.index(b"\0", names + name)].decode(), info & 0xF, value, length


def tls(path, data):
    headers = segments(data)
    found = [h for h in headers if h[0] == 7]
    assert len(found) == 1 and found[0][6], f"{path}: no PT_TLS with content"
    _, _, offset, address, _, file_size, memory_size, alignment = found[0]
    # The console's loader refuses the whole title above 32: "alignment of segment 7 is 40. it must be less than 32"
    assert alignment <= 32, f"{path}: PT_TLS aligned to {alignment}, the console's loader takes 32 at most"
    assert 0 < file_size <= memory_size, f"{path}: PT_TLS filesz {file_size:#x}, memsz {memory_size:#x}"
    loads = [h for h in headers if h[0] == 1 and h[3] <= address and address + file_size <= h[3] + h[5]]
    assert len(loads) == 1, f"{path}: the TLS template is in no PT_LOAD's file bytes"
    assert offset - loads[0][2] == address - loads[0][3], f"{path}: PT_TLS offset is not where that PT_LOAD maps it"
    assert address % alignment == 0, f"{path}: PT_TLS address not aligned"
    return (address, file_size, memory_size, alignment), data[offset:offset + file_size]


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    title_path, eboot_path = sys.argv[1:3]
    title_data, eboot_data = open(title_path, "rb").read(), open(eboot_path, "rb").read()
    title, eboot = tls(title_path, title_data), tls(eboot_path, eboot_data)
    assert title[0] == eboot[0], f"PT_TLS (address, filesz, memsz, align) differs: title {title[0]}, eboot {eboot[0]}"
    assert title[1] == eboot[1], "initial values of TLS differ between title.elf and eboot.elf"
    address, file_size, memory_size, alignment = title[0]

    native, emulated = {}, set()
    for name, kind, value, length in symbols(title_data):
        if kind == 6:  # STT_TLS: the value is the offset in the block
            assert value + length <= memory_size, f"{name} ends outside the TLS block"
            native[name] = value
        elif name.startswith("__emutls_v."):
            emulated.add(name.removeprefix("__emutls_v."))
    split = sorted(native.keys() & emulated)
    assert not split, f"thread_local in both TLS models, two variables where the source has one: {', '.join(split)}"

    assert ANCHOR in native, f"{title_path}: no {ANCHOR} (src/shims.c compiled without native TLS?)"
    at = native[ANCHOR]
    assert eboot[1][at:at + 8] == struct.pack("<Q", ANCHOR_VALUE), "eboot.elf's TLS template is not where its values are"
    for value in (int(word, 0) for word in sys.argv[3:]):
        assert struct.pack("<Q", value) in eboot[1], f"initial value {value:#x} is not in eboot.elf's TLS template"
    print(f"==> TLS: address {address:#x} filesz {file_size:#x} memsz {memory_size:#x} align {alignment:#x}, same "
          f"bytes in title.elf and eboot.elf; {len(native)} native and {len(emulated)} emulated variables, none in both")


if __name__ == "__main__":
    main()
