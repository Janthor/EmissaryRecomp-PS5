#!/usr/bin/env python3
"""Checks the profiling instruments on the PC: the CPU lists of BRAWL_AFFINITY_* (include/ps5_cpu_list.h), and
symbolise-samples.py on a samples file made from known addresses of a real title.

  ps5/tools/test-profile.py TITLE_ELF

SPDX-License-Identifier: GPL-3.0-or-later
"""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

TOOLS = Path(__file__).resolve().parent

LISTS = {'2': 0x4, '2,3': 0xc, '0,6-12': 0x1fc1, '0-12': 0x1fff, '63': 1 << 63,
         '': 0, 'a': 0, '3-2': 0, '2,': 0, '64': 0, '-1': 0, '2-': 0, '2;3': 0}


def cpu_lists(scratch):
    source = scratch / 'cpu_list.c'
    source.write_text('#include <stdio.h>\n#include "ps5_cpu_list.h"\nint main(int c, char **v) '
                      '{ for (int i = 1; i < c; i++) printf("%llx\\n", (unsigned long long)ps5_cpu_list(v[i])); }\n')
    program = scratch / 'cpu_list'
    subprocess.run(['cc', '-Wall', '-Werror', '-I', TOOLS.parent / 'include', source, '-o', program], check=True)
    out = subprocess.run([program, *LISTS], capture_output=True, text=True, check=True).stdout.split()
    assert [int(word, 16) for word in out] == list(LISTS.values()), dict(zip(LISTS, out))


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    elf = sys.argv[1]
    symbols = {}
    for line in subprocess.run(['llvm-nm', '--defined-only', '--demangle', elf], capture_output=True, text=True,
                               check=True).stdout.splitlines():
        address, kind, name = line.split(maxsplit=2)
        if kind in 'tT':
            symbols.setdefault(name, int(address, 16))

    def find(pattern):
        return next((a, n) for n, a in symbols.items() if re.search(pattern, n))

    # group -> a function of the title that belongs to it
    known = {
        'translated functions': find(r'^func_[0-9A-F]{8}_body$'),
        'interpreter': find(r'^PpcInterpreter::Run\(CpuContext'),
        '__emutls_get_address': find(r'^__emutls_get_address$'),
        'HLE': find(r'^DCFlushRange_HLE$'),
        'GX/Aurora': find(r'^aurora::gx::fifo::'),
        'wait and kernel': find(r'^SDL_WaitCondition$'),
        'libc and heap': find(r'^__wrap_malloc$'),
    }
    slide, libc, kernel = 0x1234000, 0x7f0000000000, 0x7f1000000000
    # the sampler's own anchor; a title.elf from before the sampler has main
    anchor_name = 'ps5_sampler_resim' if 'ps5_sampler_resim' in symbols else 'main'
    anchor = symbols[anchor_name]
    lines = [f'anchor {anchor_name} {anchor + slide:x}', 'period_us 1000',
             f'import memcpy {libc + 0x100:x} {libc:x} {libc + 0x10000:x}',
             f'import pthread_self {kernel + 0x10:x} {kernel:x} {kernel + 0x10000:x}',
             f'import pthread_getspecific {kernel + 0x4000:x} {kernel:x} {kernel + 0x10000:x}',
             f'import _umtx_op {kernel + 0x8000:x} {kernel:x} {kernel + 0x10000:x}']
    caller = known['HLE'][0] + slide + 9
    lines += [f's {address + slide + 4:x} {caller:x}' for address, _ in known.values()]
    lines += [f's {libc + 0x140:x} {caller:x}',          # memcpy called by the HLE function
              f's {kernel + 0x8004:x} {caller:x}',       # a wait in the kernel
              f's {kernel + 0x4004:x}',                  # pthread_getspecific
              f's {kernel + 0xf000:x}',                  # kernel, far from any import
              'sent 11 taken 11', 's 12']                # a line the console never finished
    with tempfile.TemporaryDirectory() as folder:
        scratch = Path(folder)
        cpu_lists(scratch)
        samples = scratch / 'samples.txt'
        samples.write_text('\n'.join(lines))
        out = subprocess.run([sys.executable, TOOLS / 'symbolise-samples.py', samples, elf], capture_output=True,
                             text=True, check=True).stdout
    print(out)
    expected = dict.fromkeys(known, 1)
    expected['libc and heap'] += 1
    expected['wait and kernel'] += 2
    expected['__emutls_get_address'] += 1
    got = {group: int(count) for count, group in re.findall(r'^ +[\d.]+% +(\d+) +(.+)$', out, re.M)}
    for group, count in got.items():
        assert count == expected.get(group, 0), f'{group}: {count}, expected {expected.get(group, 0)}'
    assert set(expected) <= set(got)
    assert re.search(r'libc memcpy\n +<- 100%  DCFlushRange_HLE', out), 'the caller of memcpy'
    print('test-profile.py: ok')


if __name__ == '__main__':
    main()
