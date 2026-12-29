// The parts of the title's glue that run on the PC too (build.sh --host): src/boot.h, include/ps5_disc.h
// and the folders host_platform.cpp answers on the console. SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/boot.h"
#include "../src/files_probe.h"
#include "platform/host_platform.h"
#include "ps5_disc.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

extern "C" char* ps5dl_getcwd(char* buffer, size_t size);  // src/shims.c
extern "C" const char* ps5_title_path(const char* path, char* buffer, size_t size);

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        std::printf("glue FAIL: %s\n", what);
        ++failures;
    }
}

std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

void Run(const fs::path& logs, const char* text) {
    const int fd = boot_log_open(logs.c_str());
    Check(fd >= 0 && write(fd, text, std::strlen(text)) == static_cast<ssize_t>(std::strlen(text)), "log written");
    close(fd);
}

bool Is(const char* name, const char* value) {
    const char* const set = std::getenv(name);
    return set && std::string(set) == value;
}

}  // namespace

int main() {
    char pattern[] = "/tmp/emissary-glue-XXXXXX";
    if (!mkdtemp(pattern)) {
        std::perror("mkdtemp");
        return 1;
    }
    const fs::path root = pattern;

    std::ofstream(root / "env.txt", std::ios::binary)
        << "\xEF\xBB\xBFGLUE_FIRST=1\r\n# GLUE_COMMENT=1\n\nGLUE_PAIR=a=b c\nnot a pair\n=nameless\n"
        << "GLUE_LONG=" << std::string(3000, 'x') << "\nGLUE_LAST=no newline";
    boot_env_load((root / "env.txt").c_str());
    Check(Is("GLUE_FIRST", "1"), "byte order mark and CRLF");
    Check(!std::getenv("GLUE_COMMENT"), "comment");
    Check(Is("GLUE_PAIR", "a=b c"), "value with '=' and space");
    Check(!std::getenv("GLUE_LONG"), "long line ignored");
    Check(Is("GLUE_LAST", "no newline"), "line after a long one, without newline");
    boot_env_load((root / "missing").c_str());

    Run(root, "first");
    Check(Read(root / "emissary.log") == "first", "first run");
    Run(root, "second");
    Check(Read(root / "emissary.log") == "second" && Read(root / "emissary.previous.log") == "first", "second run");
    Run(root, "third");
    Check(Read(root / "emissary.previous.log") == "second", "third run");
    // A last run that cannot be moved aside is appended to
    fs::remove(root / "emissary.previous.log");
    fs::create_directories(root / "emissary.previous.log" / "in the way");
    Run(root, " fourth");
    Check(Read(root / "emissary.log") == "third fourth", "rename refused keeps the last run");

    Check(Ps5::DiscImages(root / "disc").empty(), "no folder");
    fs::create_directories(root / "disc" / "folder.iso");
    for (const char* name : {"Game (USA).RVZ", "a.iso", "notes.txt", "partial.iso.tmp"}) {
        std::ofstream(root / "disc" / name) << "fake";
    }
    const auto images = Ps5::DiscImages(root / "disc");
    Check(images.size() == 2 && images[0].filename() == "Game (USA).RVZ" && images[1].filename() == "a.iso",
          "images by extension, sorted");

    Check(RuntimePlatform::ExecutablePath() == fs::path("/app0/eboot.bin"), "executable");
    Check(RuntimePlatform::ExecutableDirectory() == fs::path("/app0"), "executable directory");
    Check(RuntimePlatform::ApplicationDataDirectory("WiiCompiled") == fs::path("/app0/userdata"), "user data");

    char cwd[6];
    Check(ps5dl_getcwd(cwd, sizeof cwd) == cwd && std::strcmp(cwd, "/app0") == 0, "cwd");
    Check(!ps5dl_getcwd(cwd, 5) && errno == ERANGE, "cwd: short buffer");
    Check(!ps5dl_getcwd(cwd, 0) && errno == EINVAL, "cwd: size 0");
    for (const size_t size : {size_t{0}, size_t{1}, size_t{1024}}) {
        char* const allocated = ps5dl_getcwd(nullptr, size);
        Check(allocated && std::strcmp(allocated, "/app0") == 0, "cwd: no buffer");
        std::free(allocated);
    }

    char full[16];
    Check(std::strcmp(ps5_title_path("a/b", full, sizeof full), "/app0/a/b") == 0, "path: relative");
    const char* const absolute = "/an/absolute/path/longer/than/the/buffer";
    Check(ps5_title_path(absolute, full, sizeof full) == absolute, "path: absolute");
    Check(!*ps5_title_path("", full, sizeof full) && !ps5_title_path(nullptr, full, sizeof full), "path: none");
    Check(ps5_title_path("123456789", full, sizeof full) == full, "path: just fits");
    errno = 0;
    Check(!ps5_title_path("1234567890", full, sizeof full) && errno == ENAMETOOLONG, "path: too long");

    // What a PC answers "no such file" to, and nothing else
    Check(Ps5::ProbeFiles(root / "proof") == "remove missing;is_regular_file /dsp_coef.bin;", "file operations");
    Check(!fs::exists(root / "proof"), "file operations leave nothing");

    fs::remove_all(root);
    std::printf("glue: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
