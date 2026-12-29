#!/usr/bin/env bash
# Build the console test title.
#
#   ps5/tests/build.sh [OUT_DIR]      default build/ps5-tests; writes OUT_DIR/PPSA99413
#   ps5/tests/build.sh --host         build and run the same tests on this PC
#
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
tests=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$tests/../.." && pwd)
runtime=$root/wiicompiled/runtime
flags=(-O2 -g1 -Wall -march=x86-64-v3 -mno-vzeroupper -fno-omit-frame-pointer
    -I "$runtime/include" -I "$runtime/third_party/libco")
host=false
[[ ${1:-} == --host ]] && { host=true; shift; }
out=${1:-$root/build/ps5-tests}
mkdir -p "$out/obj"

if $host; then
    cc=clang cxx=clang++
else
    sdk=${PS5_PAYLOAD_SDK:-$root/../ref/toolchain/ps5-payload-sdk}
    cc=$sdk/bin/prospero-clang cxx=$sdk/bin/prospero-clang++
    flags+=(-DMKW_PLATFORM_PS5=1)
    "$cc" "${flags[@]}" -c "$root/ps5/src/console.c" -o "$out/obj/console.o"
fi
"$cc" "${flags[@]}" -c "$runtime/third_party/libco/libco.c" -o "$out/obj/libco.o"
compile() { "$cxx" "${flags[@]}" -std=c++20 -c "$1" -o "$out/obj/$2.o" "${@:3}"; }
compile "$tests/main.cpp" main
compile "$tests/fiber_stress_tests.cpp" fiber_stress_tests
compile "$runtime/src/host_context.cpp" host_context
# The upstream test does not say which check failed, so a copy returns its line number instead of 1
sed -e 's/return 1;/return __LINE__;/' \
    -e 's/std::abort();/__builtin_printf("abort at line %d\\n", __LINE__), std::abort();/' \
    "$runtime/tests/host_context_tests.cpp" >"$out/obj/host_context_tests.cpp"
# The runtime's tests are programs: each one's main becomes <name>_main
for name in host_context_tests lean_window_tests; do
    source=$runtime/tests/$name.cpp
    [[ -e $out/obj/$name.cpp ]] && source=$out/obj/$name.cpp
    compile "$source" "$name"
    llvm-objcopy --redefine-sym "main=${name}_main" "$out/obj/$name.o"
done

if $host; then
    # The title's glue: env.txt, the log files, the disc images and the runtime's folders on the console
    # Of shims.c, only what the test calls is linked: the rest wants the console
    "$cc" "${flags[@]}" -ffunction-sections -c "$root/ps5/src/shims.c" -o "$out/obj/shims.o"
    "$cxx" "${flags[@]}" -std=c++20 -DMKW_PLATFORM_PS5=1 -I "$root/ps5/include" "$tests/glue_test.cpp" \
        "$runtime/src/platform/host_platform.cpp" "$out/obj/shims.o" -Wl,--gc-sections -o "$out/glue_test"
    "$out/glue_test"
    "$cc" "${flags[@]}" "$tests/log_test.c" -Wl,--wrap=abort,--wrap=_Exit,--wrap=_exit,--wrap=raise \
        -pthread -o "$out/log_test"
    "$out/log_test"
    "$cc" "${flags[@]}" -I "$root/ps5/include" -I "$root/../ref/PS5_PayloadSDK/platform/include" \
        "$tests/present_test.c" -pthread -o "$out/present_test"
    "$out/present_test"
    "$cc" "${flags[@]}" "$tests/gc_adapter_test.c" -o "$out/gc_adapter_test"
    "$out/gc_adapter_test"
    "$cxx" "$out"/obj/{main,libco,host_context,host_context_tests,fiber_stress_tests,lean_window_tests}.o -o "$out/tests"
    exec "$out/tests"
fi
PS5_RADV=0 bash "$root/ps5/tools/link-title.sh" "$out" "$tests/sce_sys" "$out"/obj/*.o
