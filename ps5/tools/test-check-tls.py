#!/usr/bin/env python3
"""check-tls.py takes a good title and refuses damaged copies of it.

  ps5/tools/test-check-tls.py title.elf eboot.elf

SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

CHECK = Path(__file__).resolve().with_name("check-tls.py")


def run(title, eboot, *values):
    return subprocess.run([sys.executable, "-I", CHECK, title, eboot, *values], capture_output=True, text=True)


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    title, eboot = sys.argv[1:]
    good = run(title, eboot)
    assert good.returncode == 0, good.stderr
    data = Path(eboot).read_bytes()
    table, = struct.unpack_from("<Q", data, 0x20)
    size, count = struct.unpack_from("<HH", data, 0x36)
    header = next(table + i * size for i in range(count) if struct.unpack_from("<I", data, table + i * size)[0] == 7)
    offset, = struct.unpack_from("<Q", data, header + 8)
    file_size, memory_size = struct.unpack_from("<QQ", data, header + 32)

    def patched(at, value):
        copy = bytearray(data)
        copy[at:at + 8] = struct.pack("<Q", value)
        return copy

    damaged = {
        "alignment 64": patched(header + 48, 64),
        "another memsz": patched(header + 40, memory_size + 32),
        "another filesz": patched(header + 32, file_size - 8),
        "template read 8 bytes late": patched(header + 8, offset + 8),
        "a changed initial value": patched(offset, struct.unpack_from("<Q", data, offset)[0] ^ 1),
    }
    with tempfile.TemporaryDirectory() as folder:
        for what, copy in damaged.items():
            path = Path(folder) / "eboot.elf"
            path.write_bytes(copy)
            result = run(title, path)
            assert result.returncode != 0 and "AssertionError" in result.stderr, f"{what}: not refused"
            print(f"refused, {what}: {result.stderr.strip().splitlines()[-1]}")
    assert run(title, eboot, "0xdeadbeefdeadbeef").returncode != 0, "a value that is not there: not refused"
    print("test-check-tls.py: ok")


if __name__ == "__main__":
    main()
