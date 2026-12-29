// The title of task 2.6, without the game: says where the runtime will keep its files and what it
// found there, with the runtime's own functions. ps5/tools/build.sh builds it.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "files_probe.h"
#include "platform/host_platform.h"
#include "ps5_disc.h"
#include "runtime_config.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include <fcntl.h>
#include <unistd.h>

extern "C" int sceKernelDebugOutText(int channel, const char* text);

namespace {

// Microseconds per call of what one NANDWrite does (task 2.8): its trace line to klog, the same line
// appended to the log file, and 512 bytes of the save with fwrite, with and without fflush; the file
// ones on a new file and on one of 8 MiB. Also klog records of 8 and 800 bytes, to tell a cost per byte
// from one per call, and a printf through the batched log. 10 cases of 5 s at most each.
void MeasureWrites() {
    using Clock = std::chrono::steady_clock;
    static const char zeros[1 << 20] = {};
    char line[81];
    std::memset(line, '.', 79);
    line[79] = '\n';
    line[80] = 0;

    const auto measure = [](const char* what, const char* size, auto&& call, int most = 500) {
        const auto start = Clock::now();
        auto now = start;
        int calls = 0;
        bool ok = true;
        while (ok && calls < most && now - start < std::chrono::seconds(5)) {
            ok = call();
            ++calls;
            now = Clock::now();
        }
        // So that the result is in a batch of its own: klog gets only the first 4 KiB of each (log_file.h)
        usleep(700000);
        std::printf("proof: write: %s, %s: %.1f us/call, %d calls%s\n", what, size,
                    std::chrono::duration<double, std::micro>(now - start).count() / calls, calls,
                    ok ? "" : ", FAILED");
    };
    measure("klog 80 bytes", "no file", [&] { return sceKernelDebugOutText(0, line) >= 0; });
    char longest[801];
    std::memset(longest, '.', 799);
    longest[799] = '\n';
    longest[800] = 0;
    measure("klog 8 bytes", "no file", [&] { return sceKernelDebugOutText(0, line + 72) >= 0; }, 100);
    measure("klog 800 bytes", "no file", [&] { return sceKernelDebugOutText(0, longest) >= 0; }, 100);
    measure("printf 80 bytes", "batched", [&] { return std::printf("%s", line) == 80; });

    const char* const big = "/app0/userdata/measure-8MiB";
    const char* const empty = "/app0/userdata/measure-empty";
    const auto create = [](const char* path, int mebibytes) {
        std::FILE* const file = std::fopen(path, "wb");
        bool ok = file != nullptr;
        for (int i = 0; ok && i < mebibytes; ++i) {
            ok = std::fwrite(zeros, 1, sizeof zeros, file) == sizeof zeros;
        }
        if (file) {
            ok = std::fclose(file) == 0 && ok;
        }
        if (!ok) {
            std::printf("proof: write: cannot create %s\n", path);
        }
        return ok;
    };
    const auto start = Clock::now();
    if (!create(big, 8)) {
        return;
    }
    std::printf("proof: write: 8 MiB filled in %.0f ms\n",
                std::chrono::duration<double, std::milli>(Clock::now() - start).count());

    const struct {
        const char* path;
        const char* size;
    } files[] = {{empty, "empty"}, {big, "8 MiB"}};
    for (const auto& target : files) {
        if (target.path == empty && !create(empty, 0)) {
            continue;
        }
        const int fd = open(target.path, O_WRONLY | O_APPEND);
        if (fd >= 0) {
            measure("write 80 bytes O_APPEND", target.size, [&] { return write(fd, line, 80) == 80; });
            close(fd);
        }
        for (const bool flush : {true, false}) {
            // A new empty file for each; the 8 MiB one has grown by 296 KiB at most since it was filled
            if (target.path == empty) {
                create(empty, 0);
            }
            std::FILE* const file = std::fopen(target.path, "r+b");
            if (!file || std::fseek(file, 0, SEEK_END) != 0) {
                std::printf("proof: write: cannot open %s\n", target.path);
            } else {
                measure(flush ? "fwrite 512 bytes and fflush" : "fwrite 512 bytes", target.size, [&] {
                    return std::fwrite(zeros, 1, 512, file) == 512 && (!flush || std::fflush(file) == 0);
                });
            }
            if (file) {
                std::fclose(file);
            }
        }
    }
    std::error_code ec;
    std::filesystem::remove(empty, ec);
    std::filesystem::remove(big, ec);
}

}  // namespace

int main() {
    const auto say = [](const char* what, const std::filesystem::path& path) {
        std::printf("proof: %s %s\n", what, path.string().c_str());
    };
    say("executable", RuntimePlatform::ExecutablePath().value_or("(unknown)"));
    say("executable directory", RuntimeConfigFile::ExecutableDirectory().value_or("(unknown)"));
    say("user data", RuntimeConfigFile::ApplicationDataDirectory());
    say("config", RuntimeConfigFile::ResolveConfigPath());

    // What the runtime does first with that folder: its default Config.toml, when there is none
    RuntimeConfigFile::EnsureConfigFile();
    std::error_code ec;
    const auto size = std::filesystem::file_size(RuntimeConfigFile::ResolveConfigPath(), ec);
    std::printf("proof: config is %lld bytes\n", ec ? -1LL : static_cast<long long>(size));

    const char* const probe = std::getenv("EMISSARY_PROBE");
    std::printf("proof: EMISSARY_PROBE=%s\n", probe ? probe : "(not set)");

    const auto images = Ps5::DiscImages();
    std::printf("proof: %zu disc image(s) in /app0/disc\n", images.size());
    for (const auto& image : images) {
        say("disc image", image);
    }

    // Whether a path relative to the working directory lands in /app0: the file is the one above
    std::FILE* const relative = std::fopen("userdata/Config.toml", "rb");
    std::printf("proof: relative userdata/Config.toml %s\n", relative ? "opened" : "not opened");
    if (relative) {
        std::fclose(relative);
    }

    // The runtime asks for it in a few places; libc's own faults (ps5dl_getcwd, src/shims.c)
    const auto current = std::filesystem::current_path(ec);
    std::printf("proof: current path %s\n", ec ? ec.message().c_str() : current.string().c_str());
    Ps5::ProbeFiles("/app0/userdata/proof");
    MeasureWrites();
    std::printf("proof: done\n");
    return 0;
}
