/*
 * SDL3's video driver for the PlayStation 5.
 *
 * From PS5_WindWakerHD's ps5/sdl/SDL_ps5video.c, "Wind Waker HD for the
 * PlayStation 5 - SDL3's video driver for the console", Copyright (C) 2026
 * Mihawk, changed for this port: the surface takes the VK_KHR_display mode of
 * the SDL display's size.
 *
 * The console has one output and no windows: this gives SDL one display and
 * lets it keep its window bookkeeping (size, flags, events) for a window that
 * is the whole screen. Nothing is drawn through SDL. Its Vulkan calls answer
 * for the console: the "library" is RADV, linked into the title, and a window's
 * surface is VK_KHR_display's first display.
 *
 * SDL_PS5_DISPLAY=WIDTHxHEIGHT[@HZ] in the environment sets the size (default
 * 1920x1080) and, with HZ above 60, asks for 119.88 Hz. That takes a title whose
 * param.json declares it, and a screen and console output that offer it. A size
 * or rate that is not offered gets the nearest there is, and SDL's display then
 * says what was taken.
 *
 * SPDX-License-Identifier: Zlib
 */
#include "SDL_internal.h"

#ifdef SDL_VIDEO_DRIVER_PS5

#include "video/SDL_sysvideo.h"
#include "events/SDL_events_c.h"

#ifdef SDL_VIDEO_VULKAN
#include "video/SDL_vulkan_internal.h"

/* RADV's entry point: there is no Vulkan loader, the driver is in the title */
extern PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);

static bool PS5_Vulkan_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    _this->vulkan_config.vkGetInstanceProcAddr = (void *)vk_icdGetInstanceProcAddr;
    _this->vulkan_config.vkEnumerateInstanceExtensionProperties =
        (void *)vk_icdGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties");
    if (!_this->vulkan_config.vkEnumerateInstanceExtensionProperties) {
        return SDL_SetError("RADV has no vkEnumerateInstanceExtensionProperties");
    }
    SDL_strlcpy(_this->vulkan_config.loader_path, "radv", SDL_arraysize(_this->vulkan_config.loader_path));
    return true;
}

static void PS5_Vulkan_UnloadLibrary(SDL_VideoDevice *_this)
{
}

static char const *const *PS5_Vulkan_GetInstanceExtensions(SDL_VideoDevice *_this, Uint32 *count)
{
    static const char *const extensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME };
    if (count) {
        *count = SDL_arraysize(extensions);
    }
    return extensions;
}

/* Not SDL_Vulkan_Display_CreateSurface: it takes the mode of the screen's native
 * resolution, which RADV reports as 3840x2160, and the swapchain has the mode's size */
static bool PS5_Vulkan_CreateSurface(SDL_VideoDevice *_this, SDL_Window *window, VkInstance instance,
                                     const struct VkAllocationCallbacks *allocator, VkSurfaceKHR *surface)
{
    PFN_vkGetInstanceProcAddr get = (PFN_vkGetInstanceProcAddr)_this->vulkan_config.vkGetInstanceProcAddr;
#define PS5_VULKAN_FUNCTION(name) PFN_##name name = (PFN_##name)get(instance, #name)
    PS5_VULKAN_FUNCTION(vkEnumeratePhysicalDevices);
    PS5_VULKAN_FUNCTION(vkGetPhysicalDeviceDisplayPropertiesKHR);
    PS5_VULKAN_FUNCTION(vkGetDisplayModePropertiesKHR);
    PS5_VULKAN_FUNCTION(vkCreateDisplayPlaneSurfaceKHR);
#undef PS5_VULKAN_FUNCTION
    const SDL_DisplayMode *size = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    VkPhysicalDevice gpu;
    VkDisplayPropertiesKHR display;
    VkDisplayModePropertiesKHR *modes;
    VkDisplaySurfaceCreateInfoKHR info;
    uint32_t count = 1, best = 0, refresh = 0;
    VkResult result;
    uint32_t width, height;

    if (!vkEnumeratePhysicalDevices || !vkGetPhysicalDeviceDisplayPropertiesKHR || !vkGetDisplayModePropertiesKHR ||
        !vkCreateDisplayPlaneSurfaceKHR) {
        return SDL_SetError("VK_KHR_display is not enabled in the Vulkan instance");
    }
    /* One GPU, one display: VK_INCOMPLETE would still fill the first */
    result = vkEnumeratePhysicalDevices(instance, &count, &gpu);
    if (result < 0 || count == 0) {
        return SDL_SetError("vkEnumeratePhysicalDevices: %d", result);
    }
    count = 1;
    result = vkGetPhysicalDeviceDisplayPropertiesKHR(gpu, &count, &display);
    if (result < 0 || count == 0) {
        return SDL_SetError("vkGetPhysicalDeviceDisplayPropertiesKHR: %d", result);
    }

    /* The console has several modes: ask how many before reading them */
    result = vkGetDisplayModePropertiesKHR(gpu, display.display, &count, NULL);
    if (result != VK_SUCCESS || !size) {
        return SDL_SetError("vkGetDisplayModePropertiesKHR: %d", result);
    }
    modes = (VkDisplayModePropertiesKHR *)SDL_calloc(count, sizeof(*modes));
    if (!modes) {
        return false;
    }
    result = vkGetDisplayModePropertiesKHR(gpu, display.display, &count, modes);
    if (result != VK_SUCCESS) {
        SDL_free(modes);
        return SDL_SetError("vkGetDisplayModePropertiesKHR: %d", result);
    }
    /* The fastest mode of this size up to what was asked: 59.94 unless SDL_PS5_DISPLAY asked for more */
    const uint32_t limit = size->refresh_rate > 60.0f ? 120000 : 60000;
    for (uint32_t i = 0; i < count; i++) {
        SDL_LogInfo(SDL_LOG_CATEGORY_VIDEO, "ps5: mode offered %ux%u at %u mHz",
                    modes[i].parameters.visibleRegion.width, modes[i].parameters.visibleRegion.height,
                    modes[i].parameters.refreshRate);
    }
    /* A size that is not offered must not keep the title from opening: 1920x1080 then */
    for (width = (uint32_t)size->w, height = (uint32_t)size->h;; width = 1920, height = 1080) {
        for (uint32_t i = 0; i < count; i++) {
            const VkDisplayModeParametersKHR *mode = &modes[i].parameters;
            if (mode->visibleRegion.width == width && mode->visibleRegion.height == height &&
                mode->refreshRate <= limit && mode->refreshRate > refresh) {
                best = i;
                refresh = mode->refreshRate;
            }
        }
        if (refresh || (width == 1920 && height == 1080)) {
            break;
        }
        SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO, "ps5: no %ux%u mode offered: taking 1920x1080", width, height);
    }
    if (!refresh) {
        SDL_free(modes);
        return SDL_SetError("VK_KHR_display has no %ux%u mode up to %u mHz", width, height, limit);
    }

    SDL_zero(info);
    info.sType = VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR;
    info.displayMode = modes[best].displayMode;
    info.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    info.globalAlpha = 1.0f;
    info.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    info.imageExtent = modes[best].parameters.visibleRegion;
    SDL_free(modes);
    result = vkCreateDisplayPlaneSurfaceKHR(instance, &info, allocator, surface);
    if (result != VK_SUCCESS) {
        return SDL_SetError("vkCreateDisplayPlaneSurfaceKHR: %d", result);
    }
    SDL_LogInfo(SDL_LOG_CATEGORY_VIDEO, "ps5: surface mode %ux%u at %u mHz (asked up to %u mHz)",
                info.imageExtent.width, info.imageExtent.height, refresh, limit);

    /* SDL's display still says what was asked: aurora takes the swapchain's size from the window and
     * paces inserted frames by the display's refresh */
    if (info.imageExtent.width != (uint32_t)size->w || info.imageExtent.height != (uint32_t)size->h ||
        SDL_fabsf(size->refresh_rate - refresh / 1000.0f) > 0.5f) {
        SDL_VideoDisplay *screen = SDL_GetVideoDisplayForWindow(window);
        const int w = (int)info.imageExtent.width, h = (int)info.imageExtent.height;
        screen->desktop_mode.w = w;
        screen->desktop_mode.h = h;
        screen->desktop_mode.refresh_rate = refresh / 1000.0f;
        screen->desktop_mode.refresh_rate_numerator = (int)refresh;
        screen->desktop_mode.refresh_rate_denominator = 1000;
        SDL_SendWindowEvent(window, SDL_EVENT_WINDOW_RESIZED, w, h);
        SDL_SendDisplayEvent(screen, SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED, w, h);
    }
    return true;
}

static void PS5_Vulkan_DestroySurface(SDL_VideoDevice *_this, VkInstance instance, VkSurfaceKHR surface,
                                      const struct VkAllocationCallbacks *allocator)
{
    SDL_Vulkan_DestroySurface_Internal(_this->vulkan_config.vkGetInstanceProcAddr, instance, surface, allocator);
}
#endif // SDL_VIDEO_VULKAN

static bool PS5_VideoInit(SDL_VideoDevice *_this)
{
    SDL_DisplayMode mode;
    int w = 1920, h = 1080, hz = 60;
    /* Not SDL_getenv: its copy of the environment comes from dlsym("environ"), empty of env.txt's lines on the console */
    const char *size = SDL_getenv_unsafe("SDL_PS5_DISPLAY");

    if (size && SDL_sscanf(size, "%dx%d@%d", &w, &h, &hz) < 2) {
        w = 1920;
        h = 1080;
    }
    /* RADV switches the output to 119.88 Hz whenever param.json declares it, whichever mode is then
     * taken, and would flip at 120: unless that was asked for, it must not see the declaration */
    if (hz <= 60) {
        SDL_setenv_unsafe("PS5_VIDEOOUT_PARAM_JSON", "/dev/null", 1);
    }
    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    mode.w = w;
    mode.h = h;
    /* What was asked, until the surface takes a mode and says which */
    mode.refresh_rate = hz > 60 ? 119.88f : 59.94f;
    return SDL_AddBasicVideoDisplay(&mode) != 0;
}

static void PS5_VideoQuit(SDL_VideoDevice *_this)
{
}

static void PS5_PumpEvents(SDL_VideoDevice *_this)
{
}

static bool PS5_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID props)
{
    /* The window is the screen, and always has the pad's focus */
    SDL_SetKeyboardFocus(window);
    return true;
}

static bool PS5_SetWindowPosition(SDL_VideoDevice *_this, SDL_Window *window)
{
    return true;
}

static void PS5_SetWindowSize(SDL_VideoDevice *_this, SDL_Window *window)
{
    /* The size stays the display's */
}

static SDL_FullscreenResult PS5_SetWindowFullscreen(SDL_VideoDevice *_this, SDL_Window *window, SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    return SDL_FULLSCREEN_SUCCEEDED;
}

static void PS5_DeleteDevice(SDL_VideoDevice *device)
{
    SDL_free(device);
}

static SDL_VideoDevice *PS5_CreateDevice(void)
{
    SDL_VideoDevice *device = (SDL_VideoDevice *)SDL_calloc(1, sizeof(SDL_VideoDevice));
    if (!device) {
        return NULL;
    }
    device->VideoInit = PS5_VideoInit;
    device->VideoQuit = PS5_VideoQuit;
    device->PumpEvents = PS5_PumpEvents;
    device->CreateSDLWindow = PS5_CreateWindow;
    device->SetWindowPosition = PS5_SetWindowPosition;
    device->SetWindowSize = PS5_SetWindowSize;
    device->SetWindowFullscreen = PS5_SetWindowFullscreen;
#ifdef SDL_VIDEO_VULKAN
    device->Vulkan_LoadLibrary = PS5_Vulkan_LoadLibrary;
    device->Vulkan_UnloadLibrary = PS5_Vulkan_UnloadLibrary;
    device->Vulkan_GetInstanceExtensions = PS5_Vulkan_GetInstanceExtensions;
    device->Vulkan_CreateSurface = PS5_Vulkan_CreateSurface;
    device->Vulkan_DestroySurface = PS5_Vulkan_DestroySurface;
#endif
    device->free = PS5_DeleteDevice;
    device->device_caps = VIDEO_DEVICE_CAPS_FULLSCREEN_ONLY;
    return device;
}

VideoBootStrap PS5_bootstrap = {
    "ps5", "PlayStation 5 video driver",
    PS5_CreateDevice,
    NULL, // no ShowMessageBox implementation
    false
};

#endif // SDL_VIDEO_DRIVER_PS5
