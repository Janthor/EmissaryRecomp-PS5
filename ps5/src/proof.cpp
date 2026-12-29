// The title of task 2.6, without the game: says where the runtime will keep its files and what it
// found there, with the runtime's own functions. ps5/tools/build.sh builds it.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "files_probe.h"
#include "platform/host_platform.h"
#include "ps5_disc.h"
#include "runtime_config.h"

#include <cstdio>
#include <cstdlib>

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
    std::printf("proof: done\n");
    return 0;
}
