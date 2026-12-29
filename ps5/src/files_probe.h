// The file operations the runtime relies on and a title may refuse or fault in, each named in the
// log before it runs, so a crash says which one. proof.cpp runs them on the console, glue_test on
// the PC. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace Ps5 {

// Works in `folder`, which it removes first and last. Returns the names of the operations that did
// not answer "ok", each followed by ';'.
inline std::string ProbeFiles(const std::filesystem::path& folder) {
    namespace fs = std::filesystem;
    std::string failed;
    const auto step = [&failed](const char* name, auto&& operation) {
        std::printf("proof: files: %s\n", name);
        std::error_code ec;
        const bool done = operation(ec);
        if (!ec && done) {
            std::printf("proof: files: %s: ok\n", name);
            return;
        }
        failed += std::string(name) + ';';
        if (ec) {
            std::printf("proof: files: %s: error %d %s\n", name, ec.value(), ec.message().c_str());
        } else {
            std::printf("proof: files: %s: no\n", name);
        }
    };
    const auto write = [](const fs::path& path, const char* text) {
        std::ofstream file(path, std::ios::binary);
        file << text;
        file.close();
        return !file.fail();
    };
    const auto holds = [](const fs::path& path, const std::string& text) {
        std::ifstream file(path, std::ios::binary);
        std::string read;
        std::getline(file, read);
        return read == text;
    };
    const auto a = folder / "a", b = folder / "b", c = folder / "c", sub = folder / "sub";

    step("remove_all leftovers", [&](std::error_code& ec) {
        fs::remove_all(folder, ec);
        return true;
    });
    step("create_directories", [&](std::error_code& ec) { return fs::create_directories(sub, ec); });
    step("write and read", [&](std::error_code&) {
        return write(a, "first") && holds(a, "first") && write(sub / "d", "d");
    });
    // gx.cpp and settings_overlay.cpp ask for files by name alone, with no error_code: a title's libc
    // answers that EINVAL (src/shims.c), and exists then throws
    step("exists, relative and missing", [](std::error_code&) { return !fs::exists("no-such-file.txt"); });
    step("fopen, relative", [&](std::error_code& ec) {
        std::FILE* const file = std::fopen(a.lexically_relative(fs::current_path(ec)).c_str(), "rb");
        return file && std::fclose(file) == 0;
    });
    step("rename to a new name", [&](std::error_code& ec) {
        fs::rename(a, b, ec);
        return holds(b, "first");
    });
    step("rename over a file", [&](std::error_code& ec) {
        if (!write(c, "second")) {
            return false;
        }
        fs::rename(b, c, ec);
        return holds(c, "first");
    });
    step("resize_file", [&](std::error_code& ec) {
        fs::resize_file(c, 3, ec);
        return !ec && holds(c, "fir");
    });
    step("last_write_time", [&](std::error_code& ec) {
        static_cast<void>(fs::last_write_time(c, ec));
        return true;
    });
    step("weakly_canonical", [&](std::error_code& ec) { return fs::weakly_canonical(c, ec) == c; });
    step("directory_iterator", [&](std::error_code& ec) {
        int entries = 0;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            ++entries;
        }
        return entries == 2;  // c, sub
    });
    step("recursive_directory_iterator", [&](std::error_code& ec) {
        int entries = 0;
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            ++entries;
        }
        return entries == 3;  // c, sub, sub/d
    });
    step("remove a file", [&](std::error_code& ec) { return fs::remove(c, ec); });
    step("remove missing", [&](std::error_code& ec) { return fs::remove(c, ec); });
    step("remove_all", [&](std::error_code& ec) {
        fs::remove_all(folder, ec);
        std::error_code gone;
        return !fs::exists(folder, gone);
    });
    // ax_mix.cpp and network_ssl.cpp walk up from the working directory to the root
    step("is_regular_file /dsp_coef.bin", [](std::error_code& ec) { return !fs::is_regular_file("/dsp_coef.bin", ec); });
    step("is_regular_file /", [](std::error_code& ec) { return !fs::is_regular_file("/", ec); });
    return failed;
}

}  // namespace Ps5
