#!/usr/bin/env python3
"""The rule of translate.py that decides whether to translate again. No disc and no .NET: ps5/tools/test-translate.py

SPDX-License-Identifier: GPL-3.0-or-later
"""
import hashlib
from pathlib import Path
import subprocess
import tempfile

import translate

checkout = translate.ROOT
listed = subprocess.check_output(['git', '-C', str(checkout), 'ls-files', '-co', '--exclude-standard', '-z',
                                  'wiicompiled/translator/src'], text=True).split('\0')
sources = {name: hashlib.sha256((checkout / name).read_bytes()).hexdigest()
           for name in listed if name and (checkout / name).is_file()}
assert translate.translator_hash(sources) == translate.TRANSLATOR, (
    'the translator changed: check what it reads from runtime/src, then set TRANSLATOR = '
    f"'{translate.translator_hash(sources)}' in translate.py")

# A real file the next tasks touch: it registers natives, and this function is none of them
vi = (checkout / translate.NATIVES / 'hle/vi.cpp').read_text()
helper = 'IntervalForFormat(uint32_t tvFormat) {'
assert helper in vi
assert translate.translator_reads(vi) == translate.translator_reads(vi.replace(helper, helper + ' int added = 0;'))

BASE = '''// REGISTER_NATIVE_FUNCTION(0x80000001, InAComment)
static int Helper() { return 1; }
extern "C" void Native_HLE(CpuContext* ctx) { if (Helper()) { ctx->gpr[3] = 0; } Log("}"); }
PPC_NATIVE_OVERRIDE_VOID(80000002, Native_HLE, (CpuContext* ctx), (ctx));
#if 0
REGISTER_NATIVE_FUNCTION(0x80000003, Disabled)
#endif
'''
with tempfile.TemporaryDirectory() as directory:
    translate.ROOT = Path(directory)

    def key(files=None, translator=None):
        files = {'hle/a.cpp': BASE, **(files or {})}
        names = dict(translator or sources)
        for name, text in files.items():
            path = translate.ROOT / translate.NATIVES / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            names[translate.NATIVES + name] = hashlib.sha256(text.encode()).hexdigest()
        return translate.build.translation_fingerprint(translate.narrowed(names))

    base = key()

    def changed(old, new):
        assert old in BASE, old
        return key({'hle/a.cpp': BASE.replace(old, new)}) != base

    assert not changed('return 1;', 'return 2;'), 'a function nobody registers'
    assert not changed('InAComment', 'Renamed')
    assert not changed('Disabled)', 'Other)')
    assert not changed('Log("}")', 'Log("{{")')
    assert not changed('ctx->gpr[3] = 0;', 'ctx->gpr[3] =   0; /* why */')
    assert changed('ctx->gpr[3] = 0;', 'ctx->gpr[4] = 0;'), "a registered function's body"
    assert changed('Log("}"); }', 'Log("}"); YieldToScheduler(); }'), 'past a brace in a literal'
    assert changed('extern "C" void Native', 'extern "C" int Native'), 'its return type'
    assert changed('80000002', '80000004'), 'the address'
    assert changed('(CpuContext* ctx), (ctx));', '(uint32_t a), (a));'), 'the declared arguments'
    assert changed('#if 0', '#if 1'), 'a registration enabled'
    for marker in ('REGISTER_NATIVE_FUNCTION_AS(0x80000005, F, "f")', 'REGISTER_TRANSLATED_FUNCTION(0x80000005, F)',
                   'GX_FATAL_STUB(80000005)', 'MKW_NATIVE_BODY(0x80000005u, F) {}',
                   'extern "C" void func_80000005_eabi(CpuContext*, uint32_t);'):
        assert key({'b.h': marker}) != base, marker
    assert key({'b.cpp': 'int unrelated;', 'menu.inc': 'Row();'}) == base
    (translate.ROOT / translate.NATIVES / 'b.cpp').unlink()
    assert key({'hle/brawl_module_layout.inc': 'table'}) != base
    other = {name: digest for name, digest in sources.items()}
    other['wiicompiled/translator/src/New.cs'] = 'x'
    assert key(translator=other) != key({'hle/a.cpp': BASE.replace('return 1;', 'return 2;')}, other)

    # .NET starts only for a translation, and the stamp is gone while one runs
    calls, stamp = [], translate.ROOT / 'translated.json'
    run = translate.deferring(lambda *args, cwd=None: calls.append(args[-1]), stamp)
    stamp.write_text('key')
    run('dotnet', 'build', Path('x/Translator.Cli.csproj'))
    run('cmake', '--build', 'disc-tool')
    assert calls == ['disc-tool'] and stamp.exists()
    run('python3', Path('x/build_modules.py'), 'main.dol')
    run('dotnet', Path('x/Translator.Cli.dll'), 'translate-recursive')
    assert calls[1:] == [Path('x/Translator.Cli.csproj'), 'main.dol', 'translate-recursive'] and not stamp.exists()
print('test-translate.py: ok')
