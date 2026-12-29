# mkw_jit_suite_tests: the runtime's run-time compiler tests in one program (tests/jit_suite.cpp). Included after the
# runtime's own tests are defined (mkw_configure_interpreter_test).
#
# Each test expects a process of its own (the function registry is finalized once, options are read once), so each one
# gets its own copy of the runtime: its object and the shared ones linked into one relocatable object, in which only the
# test's main, renamed, stays global.
#
# SPDX-License-Identifier: GPL-3.0-or-later
set(tests exec_memory mem int branch branch_direct core stale quality generic differential forms fp)
set(suite "${CMAKE_CURRENT_LIST_DIR}/../tests/jit_suite.cpp")
set(wrappers)
foreach(name IN LISTS tests)
    string(REPLACE "_direct" "" source "${name}")
    set(wrapper "${CMAKE_CURRENT_BINARY_DIR}/jit-suite/${name}.cpp")
    file(GENERATE OUTPUT "${wrapper}" CONTENT
        "#define main jit_${name}_main\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/tests/jit_${source}_tests.cpp\"\n")
    list(APPEND wrappers "${wrapper}")
endforeach()
add_library(mkw_jit_suite_objects OBJECT EXCLUDE_FROM_ALL ${wrappers})
# the function reads its paths from the caller's CMAKE_CURRENT_LIST_DIR: the runtime's folder
set(CMAKE_CURRENT_LIST_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
mkw_configure_interpreter_test(mkw_jit_suite_objects)

find_program(MKW_SUITE_LLD ld.lld REQUIRED)
find_program(MKW_SUITE_OBJCOPY llvm-objcopy REQUIRED)
set(objects "$<TARGET_OBJECTS:mkw_jit_suite_objects>")
set(copies)
foreach(name IN LISTS tests)
    set(copy "${CMAKE_CURRENT_BINARY_DIR}/jit-suite/${name}.copy.o")
    string(LENGTH "jit_${name}_main" length)
    add_custom_command(OUTPUT "${copy}"
        COMMAND "${MKW_SUITE_LLD}" -r --force-group-allocation -o "${copy}"
            "$<FILTER:${objects},INCLUDE,jit-suite/${name}\\.cpp>" "$<FILTER:${objects},EXCLUDE,jit-suite/>"
        COMMAND "${MKW_SUITE_OBJCOPY}" "--keep-global-symbol=_Z${length}jit_${name}_mainv" "${copy}"
        DEPENDS mkw_jit_suite_objects ${objects}
        COMMAND_EXPAND_LISTS VERBATIM)
    list(APPEND copies "${copy}")
endforeach()
add_executable(mkw_jit_suite_tests EXCLUDE_FROM_ALL "${suite}" ${copies})
target_compile_features(mkw_jit_suite_tests PRIVATE cxx_std_20)
find_package(Threads REQUIRED)
target_link_libraries(mkw_jit_suite_tests PRIVATE Threads::Threads)
target_link_options(mkw_jit_suite_tests PRIVATE -Wl,--gc-sections)
