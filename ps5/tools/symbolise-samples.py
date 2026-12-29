#!/usr/bin/env python3
"""Where the game thread spent its re-run frames: samples.txt (ps5/src/sampler.c) by group and by function.

  ps5/tools/symbolise-samples.py SAMPLES TITLE_ELF [--top N]

TITLE_ELF is the title.elf, with symbols, of the very eboot.bin that wrote SAMPLES. A sample belongs to the group of
the function it was in; "with callers" also charges every function on its sampled stack. In the groups entered from
many places (waits, libc, emulated TLS), "<-" names the nearest caller seen, which skips one when the callee keeps no
frame pointer.

From PS5_WindWakerHD's ps5/tools/symbolise-samples.py, changed for this port. Copyright (C) 2026 Mihawk
SPDX-License-Identifier: MIT
"""
import argparse
import collections
import re
import subprocess

# the order the summary lists them in
TRANSLATED, INTERPRETER, EMUTLS, HLE, GX, WAIT, LIBC, RUNTIME, OTHER = GROUPS = (
    'translated functions', 'interpreter', '__emutls_get_address', 'HLE', 'GX/Aurora', 'wait and kernel',
    'libc and heap', 'rest of the runtime', 'other')
WITH_CALLERS = (EMUTLS, WAIT, LIBC)


def classify(name, file, module):
    """The group of one leaf: its function, its source file, and for a system module's code the module."""
    if module:
        if name.endswith(' pthread_getspecific'):  # what __emutls_get_address calls
            return EMUTLS
        return {'libkernel': WAIT, 'libc': LIBC}.get(module, OTHER)
    plain = name.replace('(anonymous namespace)::', '').split('(')[0]
    if plain == '__emutls_get_address':
        return EMUTLS
    if re.match(r'func_[0-9A-Fa-f]{8}', plain) or '/generated/' in file:
        return TRANSLATED
    if 'PpcInterpreter::' in plain or file.endswith('/ppc_interpreter.cpp'):
        return INTERPRETER
    if re.search(r'WaitDone|SDL_Wait|\bsync$|atomic.*wait|condition_variable|mutex|sched_yield|thread_yield', plain):
        return WAIT
    if '/aurora-main/' in file or '/hle/gx/' in file or re.match(r'(aurora::|GX|vk|radv_|nir_|aco::|SDL_GPU)', plain):
        return GX
    if '/runtime/src/hle/' in file or plain.endswith('_HLE'):
        return HLE
    if (re.match(r'(mem(cpy|set|move|cmp|chr)|str[a-z]+$|__wrap_(malloc|calloc|realloc|free|memalign)|mspace_|dl[a-z]+$'
                 r'|operator (new|delete)|std::)', plain) or file.endswith(('/heap_wrap.c', '/heap.c', '/malloc.c'))):
        return LIBC
    if '/runtime/' in file or '/ps5/' in file:
        return RUNTIME
    return OTHER


def run(*command, text=None):
    return subprocess.run(command, input=text, capture_output=True, text=True, check=True).stdout


def read(path):
    """The anchor (name, address), the imports [(name, address, low, high)], the stacks and the header's numbers."""
    anchor, imports, stacks, numbers = None, [], [], {}
    for line in open(path):
        words = line.split()
        if not line.endswith('\n') or not words:  # the console may have closed the title mid line
            continue
        if words[0] == 's':
            stacks.append([int(word, 16) for word in words[1:]])
        elif words[0] == 'anchor':
            anchor = words[1], int(words[2], 16)
        elif words[0] == 'import':
            imports.append((words[1], *(int(word, 16) for word in words[2:5])))
        elif words[0] == 'period_us':
            numbers['period_us'] = int(words[1])
        elif words[0] == 'sent':
            numbers['sent'] = int(words[1])
    return anchor, imports, [s for s in stacks if s], numbers


def symbolise(elf, addresses):
    """{linked address: (physical function, its file)}: the last frame llvm-symbolizer gives is the one with code."""
    if not addresses:
        return {}
    out = run('llvm-symbolizer', '--obj=' + elf, '--demangle', '--inlines', '--output-style=LLVM',
              text=''.join(f'{a:#x}\n' for a in addresses))
    blocks = [block.split('\n') for block in out.strip('\n').split('\n\n')]
    if len(blocks) != len(addresses):
        raise SystemExit(f'llvm-symbolizer answered {len(blocks)} of {len(addresses)} addresses')
    return {a: (block[-2], re.sub(r':\d+:\d+$', '', block[-1])) for a, block in zip(addresses, blocks)}


def in_module(imports, address):
    """A system module's code: (module, "module nearest-import-below")."""
    here = [i for i in imports if i[2] <= address <= i[3] and i[3]]
    names = {i[0] for i in here}
    module = 'libc' if 'memcpy' in names else 'libkernel' if 'pthread_self' in names else 'unknown module'
    below = max((i for i in here if i[1] <= address), key=lambda i: i[1], default=None)
    return module, f'{module} {below[0] if below and address - below[1] < 0x2000 else "?"}'


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('samples')
    parser.add_argument('elf')
    parser.add_argument('--top', type=int, default=15, help='functions listed in each group (default 15)')
    args = parser.parse_args()

    anchor, imports, stacks, numbers = read(args.samples)
    if not anchor or not stacks:
        raise SystemExit(f'{args.samples}: no anchor line or no sample')
    linked = [int(line.split()[0], 16) for line in run('llvm-nm', '--defined-only', args.elf).splitlines()
              if line.split()[-1] == anchor[0]]
    if not linked:
        raise SystemExit(f'{args.elf}: no symbol {anchor[0]}: not the title.elf of this run')
    slide = anchor[1] - linked[0]
    code = []
    for line in run('llvm-readelf', '-S', '--wide', args.elf).splitlines():
        if match := re.match(r'\s*\[\s*\d+\]\s+\S+\s+\S+\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\S+\s+\w*X', line):
            code.append((int(match[1], 16), int(match[1], 16) + int(match[2], 16)))

    def place(address, level):
        at = address - slide - (1 if level else 0)  # a return address: the call is before it
        return ('title', at) if any(low <= at < high for low, high in code) else ('system', address)

    placed = [[place(a, level) for level, a in enumerate(stack)] for stack in stacks]
    symbols = symbolise(args.elf, sorted({a for stack in placed for kind, a in stack if kind == 'title'}))

    def resolve(frame):
        kind, at = frame
        if kind == 'title':
            return (*symbols[at], None)
        module, name = in_module(imports, at)
        return name, '', module

    counts = collections.Counter()
    functions = collections.defaultdict(collections.Counter)
    callers = collections.defaultdict(collections.Counter)
    inclusive = collections.Counter()
    for stack in placed:
        frames = [resolve(frame) for frame in stack]
        name, file, module = frames[0]
        group = classify(name, file, module)
        counts[group] += 1
        functions[group][name] += 1
        caller = next((n for n, _, m in frames[1:] if not m), None)
        if caller:
            callers[name][caller] += 1
        inclusive.update({n for n, _, _ in frames})

    total = len(placed)
    deep = sum(len(stack) > 1 for stack in placed)
    print(f'{total} samples of re-run advances, every {numbers.get("period_us", "?")} us; '
          f'{numbers.get("sent", "?")} signals sent; {100 * deep / total:.1f}% with a caller')
    print('\nby group:')
    for group in GROUPS:
        print(f'  {100 * counts[group] / total:5.1f}%  {counts[group]:7}  {group}')
    for group in sorted(counts, key=lambda g: -counts[g]):
        print(f'\n{group} ({100 * counts[group] / total:.1f}%):')
        for name, n in functions[group].most_common(args.top):
            print(f'  {100 * n / total:5.1f}%  {name[:150]}')
            if group in WITH_CALLERS:
                for caller, m in callers[name].most_common(3):
                    print(f'            <- {100 * m / n:3.0f}%  {caller[:130]}')
    print('\nwith callers (a function is charged for what it calls):')
    for name, n in inclusive.most_common(args.top * 2):
        print(f'  {100 * n / total:5.1f}%  {name[:150]}')


if __name__ == '__main__':
    main()
