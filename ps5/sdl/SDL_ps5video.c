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
 * SDL_PS5_DISPLAY=WIDTHxHEIGHT in the environment sets the size (default
 * 1920x1080).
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
    /* The fastest mode of this size up to 60 Hz: 59.94, not the 119.88 a title may declare */
    for (uint32_t i = 0; i < count; i++) {
        const VkDisplayModeParametersKHR *mode = &modes[i].parameters;
        if (mode->visibleRegion.width == (uint32_t)size->w && mode->visibleRegion.height == (uint32_t)size->h &&
            mode->refreshRate <= 60000 && mode->refreshRate > refresh) {
            best = i;
            refresh = mode->refreshRate;
        }
    }
    if (!refresh) {
        SDL_free(modes);
        return SDL_SetError("VK_KHR_display has no %dx%d mode up to 60 Hz", size->w, size->h);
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
    SDL_LogInfo(SDL_LOG_CATEGORY_VIDEO, "ps5: surface mode %ux%u at %u mHz", info.imageExtent.width,
                info.imageExtent.height, refresh);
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
    int w = 1920, h = 1080;
    const char *size = SDL_getenv("SDL_PS5_DISPLAY");

    if (size && SDL_sscanf(size, "%dx%d", &w, &h) != 2) {
        w = 1920;
        h = 1080;
    }
    SDL_zero(mode);
    mode.format = SDL_PIXELFORMAT_XRGB8888;
    mode.w = w;
    mode.h = h;
    mode.refresh_rate = 59.94f;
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
