// The console test title: runs each test and says which passed. The runtime's own tests keep their main, renamed by
// build.sh. SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <iostream>

extern "C" int host_context_tests_main();
extern "C" int lean_window_tests_main();
int FiberStressTests();

int main() {
    // One line for each way of writing; std::cout's is written in two pieces and must still arrive as one
    std::printf("console: printf %d\n", 1);
    std::puts("console: puts");
    std::cout << "console: " << "std::cout" << std::endl;
    std::fprintf(stderr, "console: stderr\n");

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
        // host_context_tests' status is the line of the check that failed (build.sh)
        std::printf("%s %s (status %d)\n", status == 0 ? "PASS" : "FAIL", test.name, status);
        failed += status != 0;
    }
    std::printf("tests done: %d failed\n", failed);
    // The game's main does this; last, so that a crash here costs no result
    std::printf("console: setvbuf %d\n", std::setvbuf(stdout, nullptr, _IONBF, 0));
    return failed;
}
