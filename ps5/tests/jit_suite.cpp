// The runtime's run-time compiler tests (wiicompiled/runtime/tests/jit_*_tests.cpp) in one program, as one title: a
// console session has few launches. ps5/cmake/jit-suite.cmake renames each test's main and gives each its own copy of
// the runtime. Each result is printed before the next test starts; a test that crashes is the last one begun.
//
//     JIT_SUITE=mem,branch     in /app0/env.txt: only these
//
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

int jit_exec_memory_main();
int jit_mem_main();
int jit_int_main();
int jit_branch_main();
int jit_branch_direct_main();
int jit_core_main();
int jit_stale_main();
int jit_quality_main();
int jit_generic_main();
int jit_differential_main();
int jit_forms_main();
int jit_fp_main();

int main() {
    // The order: what unwinds exceptions through compiled code early, the long ones last. branch_direct is the branch
    // test with its calls entered through jit_enter_direct, as the game enters patched functions.
    static constexpr struct {
        const char* name;
        int (*run)();
    } tests[] = {
        {"exec_memory", jit_exec_memory_main}, {"mem", jit_mem_main},         {"int", jit_int_main},
        {"branch", jit_branch_main},           {"branch_direct", jit_branch_direct_main},
        {"core", jit_core_main},               {"stale", jit_stale_main},     {"quality", jit_quality_main},
        {"generic", jit_generic_main},         {"differential", jit_differential_main},
        {"forms", jit_forms_main},             {"fp", jit_fp_main},
    };
    const char* const only = std::getenv("JIT_SUITE");
    int run = 0, failed = 0;
    for (const auto& test : tests) {
        if (only != nullptr && ("," + std::string(only) + ",").find("," + std::string(test.name) + ",") == std::string::npos)
            continue;
        // the tests set their own switches, and each copy of the runtime reads them anew: none may reach the next test
        for (const char* name : {"BRAWL_JIT_STATS", "BRAWL_JIT_CODE_LIMIT", "BRAWL_JIT_FP_COUNTERS", "BRAWL_JIT_FORMS_FAULT",
                                 "JIT_BRANCH_DIRECT"})
            unsetenv(name);
        if (std::string(test.name) == "branch_direct") setenv("JIT_BRANCH_DIRECT", "1", 1);
        std::printf("jit suite: %s: begin\n", test.name);
        std::fflush(stdout);
        const int result = test.run();
        std::fflush(stdout);
        usleep(700000);  // the title's log thread writes twice a second: let it drain what the test printed
        ++run;
        failed += result != 0;
        std::printf("jit suite: %s: %s (%d)\n", test.name, result == 0 ? "PASS" : "FAIL", result);
        std::fflush(stdout);
        usleep(700000);
    }
    std::printf("jit suite: %d run, %d failed\n", run, failed);
    return failed != 0;
}
