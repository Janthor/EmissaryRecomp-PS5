# What the console adds to the runtime's own build. tools/build.sh names this file as
# CMAKE_PROJECT_mkw_recompiled_INCLUDE: CMake includes it right after project().
#
# Adapted from PS5_WindWakerHD's ps5/cmake/ps5-game.cmake. Copyright (C) 2026 Mihawk
# SPDX-License-Identifier: MIT
foreach(required PS5_PORT_DIR PS5_VULKAN_DIR PS5_CONSOLE_OBJECT)
    if(NOT ${required})
        message(FATAL_ERROR "ps5-title.cmake: ${required} is not set (use ps5/tools/build.sh)")
    endif()
endforeach()

# -fno-omit-frame-pointer: the console's crash backtraces are frame-pointer walks.
# No -march here: the runtime takes MKW_HOST_ISA, as on the PC.
add_compile_options(-g1 -ffunction-sections -fdata-sections -fno-omit-frame-pointer)
# The SDK's libc++ is LLVM 18's, where std::jthread is still experimental
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fexperimental-library>)
# Native TLS: thread_local is a load from %fs, not a call. After the SDK's -femulated-tls, which these take back.
# What is built elsewhere (RADV, libc++abi, libps5platform) stays emulated: tools/check-tls.py refuses a title where a
# variable is in both.
add_compile_options(-fno-emulated-tls -ftls-model=local-exec)
# Headers that stand in front of the SDK's
include_directories(BEFORE "${PS5_PORT_DIR}/ps5/include")
# An init array, in the order the source has: tools/cc-init-array.sh has the reason
set(CMAKE_C_COMPILER_LAUNCHER sh ${PS5_PORT_DIR}/ps5/tools/cc-init-array.sh)
set(CMAKE_CXX_COMPILER_LAUNCHER sh ${PS5_PORT_DIR}/ps5/tools/cc-init-array.sh)

# SDL3: threads, time and files as a FreeBSD has them; SDL_GPU on Vulkan. Video, audio and joystick
# drivers are the console's, in ps5/sdl (aurora's SDL patches add them); the dummy audio stays as the fallback.
set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
foreach(on SDL_DUMMYVIDEO SDL_DUMMYAUDIO SDL_VIRTUAL_JOYSTICK SDL_VULKAN SDL_GPU)
    set(${on} ON CACHE BOOL "" FORCE)
endforeach()
foreach(off SDL_TEST_LIBRARY SDL_TESTS SDL_EXAMPLES SDL_INSTALL SDL_X11 SDL_WAYLAND SDL_KMSDRM SDL_RPI
        SDL_ROCKCHIP SDL_VIVANTE SDL_OFFSCREEN SDL_OPENGL SDL_OPENGLES SDL_RENDER_VULKAN SDL_RENDER_GPU
        SDL_CAMERA SDL_OPENVR SDL_OSS SDL_ALSA SDL_JACK SDL_PIPEWIRE SDL_PULSEAUDIO SDL_SNDIO SDL_DISKAUDIO
        SDL_DBUS SDL_IBUS SDL_LIBURING SDL_LIBUDEV SDL_HIDAPI SDL_HIDAPI_LIBUSB SDL_DLOPEN_NOTES
        SDL_DEPS_SHARED)
    set(${off} OFF CACHE BOOL "" FORCE)
endforeach()

# zlib is in the RADV archive already (Mesa's own): its headers, and nothing to link.
# The redirect answers libpng's find_package(ZLIB).
set(zlib_include "${PS5_VULKAN_DIR}/.deps/native/zlib/root/usr/include")
add_library(ps5_zlib INTERFACE)
target_include_directories(ps5_zlib INTERFACE "${zlib_include}")
add_library(ZLIB::ZLIB ALIAS ps5_zlib)
file(WRITE "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/ZLIBConfig.cmake"
    "set(ZLIB_FOUND TRUE)\nset(ZLIB_INCLUDE_DIR \"${zlib_include}\")\nset(ZLIB_INCLUDE_DIRS \"${zlib_include}\")\n")

if(NOT PS5_SCE_SYS)
    set(PS5_SCE_SYS "${PS5_PORT_DIR}/ps5/tests/sce_sys")  # the test title's id; the game's is ps5/sce_sys
endif()

# One link at a time: PS5_Vulkan's radv-link.sh writes a scratch file under a fixed name in its own folder
set_property(GLOBAL PROPERTY JOB_POOLS ps5_link=1)
set(CMAKE_JOB_POOL_LINK ps5_link)

# Every executable is a title: PS5_Vulkan's link, then OUT/<target>.title/<TITLE_ID>/ to upload.
# A build's titles all use PS5_SCE_SYS's id: tools/link-title.sh packages them, and one is uploaded at a time.
set(CMAKE_CXX_LINK_EXECUTABLE
    "env PS5_VULKAN_DIR=${PS5_VULKAN_DIR} PS5_PAYLOAD_SDK=${PS5_PAYLOAD_SDK} bash ${PS5_PORT_DIR}/ps5/tools/link-title.sh <TARGET>.title ${PS5_SCE_SYS} ${PS5_CONSOLE_OBJECT} <OBJECTS> <LINK_LIBRARIES> && cp <TARGET>.title/link/title.elf <TARGET>")
