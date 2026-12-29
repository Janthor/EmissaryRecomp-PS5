// The console test title: runs each test and says which passed. The runtime's own tests keep their main, renamed by
// build.sh. SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>

extern "C" int host_context_tests_main();
extern "C" int lean_window_tests_main();
int FiberStressTests();

int main() {
    const struct {
        const char* name;
        int (*run)();
    } tests[] = {
        {"host_context_tests", host_context_tests_main},
        {"fiber_stress_tests", FiberStressTests},
        {"lean_window_tests", lean_window_tests_main},
    };
    int failed = 0;
    for (const auto& test : tests) {
        std::printf("start %s\n", test.name);
        const int status = test.run();
        std::printf("%s %s\n", status == 0 ? "PASS" : "FAIL", test.name);
        failed += status != 0;
    }
    std::printf("tests done: %d failed\n", failed);
    return failed;
}
