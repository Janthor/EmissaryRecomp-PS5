#!/usr/bin/env python3
"""tools/build.py for the PS5's translation: same options, but the game is translated again only when something the
translator reads changed. build.py's own rule covers every byte of runtime/src; here a source there counts only by what
the translator takes out of it, and .NET does not start when the translation is up to date. The PC's build is untouched.

The extraction follows the translator's NativeSourceParsing.cs, GeneratedMarkers.cs, RuntimeNativeGuestEffectAnalyzer.cs
and GuestEabi.CheckHandWrittenPrototypes, and takes a superset where it can: when in doubt, translate.

SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / 'tools'))
import build  # noqa: E402

# translator/src as translator_reads() was written against it (translator_hash). Any other translator may read more from
# runtime/src, so then every byte counts again. To update: check what the new one reads, then take the hash that
# test-translate.py prints.
TRANSLATOR = 'b041cf8cab6851e0b1448cef58eb5503be06c9bb024f7fd640f5001d162d8e76'
NATIVES = 'wiicompiled/runtime/src/'
# build_modules.py rewrites it in the staged tree: a new copy from the checkout has to be rewritten too
LAYOUT = NATIVES + 'hle/brawl_module_layout.inc'

SYMBOL = r'(?P<symbol>[A-Za-z_]\w*)'
# The registrations whose function's body the translator analyses
ANALYSED = [re.compile(p) for p in (
    r'REGISTER_NATIVE_FUNCTION(?:_AS)?\s*\(\s*0x[0-9A-Fa-f]{8}\s*,\s*' + SYMBOL,
    r'PPC_NATIVE_OVERRIDE(?:_VOID)?\s*\(\s*[0-9A-Fa-f]{8}\s*,\s*' + SYMBOL)]
MARKERS = ANALYSED + [re.compile(p) for p in (
    r'PPC_NATIVE_OVERRIDE(?:_VOID)?\s*\(\s*[0-9A-Fa-f]{8}\s*,\s*[A-Za-z_]\w*\s*,?\s*[^;]*?\);',
    r'PPC_NATIVE_OVERRIDE_VOID\s*\(\s*[0-9A-Fa-f]+\s*,\s*[^,]+,\s*\([^)]*\)\s*,',
    r'REGISTER_TRANSLATED_FUNCTION\s*\(\s*0x[0-9A-Fa-f]{8}\s*,\s*[A-Za-z_]\w*',
    r'GX_FATAL_STUB\s*\(\s*[0-9A-Fa-f]{8}',
    r'MKW_NATIVE_BODY\s*\(\s*0x[0-9A-Fa-f]{8}u?\s*,\s*[A-Za-z_]\w*\s*\)',
    r'\b(?:void|uint64_t|MkwEabiPair|MkwEabiQuad)\s+func_[0-9A-Fa-f]{8}_eabi\s*\([^)]*\)')]
COMMENT_OR_LITERAL = re.compile(r'''//[^\n]*|/\*.*?(?:\*/|\Z)|"(?:\\.|[^"\\])*(?:"|\Z)|'(?:\\.|[^'\\])*(?:'|\Z)''',
                                re.DOTALL)


def code_of(text):
    """The text as the translator scans it: `#if 0` branches, comments and literals blanked."""
    frames, lines = [], []  # frames: [opened by `#if 0`, live]
    for line in text.split('\n'):
        visible = all(live for _, live in frames)
        stripped = line.lstrip()
        if stripped.startswith('#'):
            directive = stripped[1:].lstrip()
            if directive.startswith(('ifdef', 'ifndef')):
                frames.append([False, True])
            elif directive.startswith('if'):
                zero = bool(re.match(r'0(?!\w)', directive[2:].lstrip()))
                frames.append([zero, not zero])
            elif directive.startswith(('else', 'elif')) and frames:
                if frames[-1][0]:
                    frames[-1] = [True, True]
            elif directive.startswith('endif') and frames:
                frames.pop()
        lines.append(line if visible and all(live for _, live in frames) else '')
    return COMMENT_OR_LITERAL.sub(lambda m: '' if m[0].startswith('/') else ' ', '\n'.join(lines))


def block_end(code, opening):
    depth = 0
    for index in range(opening, len(code)):
        depth += {'{': 1, '}': -1}.get(code[index], 0)
        if not depth:
            return index + 1
    return len(code)


def translator_reads(text):
    """What the translator takes out of one native source: its markers, and the definitions of the registered
    functions (their signature and body decide the guest registers the translated callers keep)."""
    code = code_of(text)
    found = [m[0] for pattern in MARKERS for m in pattern.finditer(code)]
    for symbol in sorted({m['symbol'] for pattern in ANALYSED for m in pattern.finditer(code)}):
        for m in re.finditer(rf'\b{symbol}\s*\([^)]*\)\s*(?:noexcept\s*)?\{{', code):
            start = max(code.rfind(end, 0, m.start()) for end in ';{}') + 1  # takes in the return type
            found.append(code[start:block_end(code, m.end() - 1)])
    return [' '.join(part.split()) for part in found]


def translator_hash(sources):
    translator = {name: digest for name, digest in sources.items() if name.startswith('wiicompiled/translator/src/')}
    return hashlib.sha256(json.dumps(translator, sort_keys=True).encode()).hexdigest()


def narrowed(sources):
    """build.py's {file: digest}, with runtime/src reduced to what the translator reads."""
    if translator_hash(sources) != TRANSLATOR:
        print('translate.py: the translator changed since its reads were checked: any change in runtime/src '
              'translates again', flush=True)
        return sources
    inputs = {}
    for name, digest in sources.items():
        if not name.startswith(NATIVES) or name == LAYOUT:
            inputs[name] = digest
        elif name.lower().endswith(('.cpp', '.h', '.hpp')):
            if found := translator_reads((ROOT / name).read_text('utf-8-sig', errors='replace')):
                inputs[name] = found
    return inputs


def deferring(run, stamp):
    """build.py's run(), with the translator's `dotnet build` held back until a translation really starts."""
    held = []

    def deferred(*args, cwd=None):
        names = [Path(str(arg)).name for arg in args]
        if 'Translator.Cli.csproj' in names:
            held.append((args, cwd))
            return
        if held and ('build_modules.py' in names or 'Translator.Cli.dll' in names):
            stamp.unlink(missing_ok=True)  # an interrupted translation must not pass for the last complete one
            build_args, build_cwd = held.pop()
            run(*build_args, cwd=build_cwd)
        run(*args, cwd=cwd)
    return deferred


def main():
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument('--build-dir', type=Path, default=ROOT / 'build')
    stamp = parser.parse_known_args()[0].build_dir.resolve() / 'translated.json'
    fingerprint = build.translation_fingerprint
    # The translator also takes options from these, which build.py's key leaves out
    env = {name: value for name, value in os.environ.items() if name.startswith(('MKW_', 'TRANSLATOR_'))}
    build.translation_fingerprint = lambda sources: (
        fingerprint(narrowed(sources)) + (json.dumps(env, sort_keys=True) if env else ''))
    build.run = deferring(build.run, stamp)
    try:
        build.main()
    except (OSError, RuntimeError, build.subprocess.CalledProcessError, KeyError) as error:
        raise SystemExit(f'Build failed: {error}')


if __name__ == '__main__':
    main()
