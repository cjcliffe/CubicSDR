// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include "ui/imgui/imgui_bgfx.h"

#include <SDL3/SDL.h>
#include <bgfx/bgfx.h>

#include <cstdint>
#include <cstring>

inline bool bgfxNativeHandles(SDL_Window *window, void *&nwh, void *&ndt) {
    SDL_PropertiesID props = SDL_GetWindowProperties(window);
#if defined(_WIN32)
    nwh = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
    ndt = nullptr;
    return nwh != nullptr;
#elif defined(__linux__)
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::strcmp(driver, "x11") == 0) {
        nwh = (void *)(uintptr_t)SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        ndt = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    } else {
        nwh = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
        ndt = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    }
    return nwh != nullptr && ndt != nullptr;
#elif defined(__APPLE__)
    nwh = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
    ndt = nullptr;
    return nwh != nullptr;
#else
    nwh = nullptr;
    ndt = nullptr;
    return false;
#endif
}

inline int &bgfxBackendHosts() {
    static int hosts = 0;
    return hosts;
}

inline bool &bgfxBackendReady() {
    static bool ready = false;
    return ready;
}

inline bool bgfxBackendAcquire(void *nwh, void *ndt, int pw, int ph, bool &isMain) {
    isMain = false;
    if (bgfxBackendReady()) {
        bgfxBackendHosts()++;
        return true;
    }
    if (nwh == nullptr || pw <= 0 || ph <= 0) {
        return false;
    }
    bgfx::Init init;
#if defined(__APPLE__)
    init.type = bgfx::RendererType::Metal;
#else
    init.type = bgfx::RendererType::OpenGL;
#endif
    init.reset = BGFX_RESET_VSYNC;
    init.swapChain.width = (uint32_t)pw;
    init.swapChain.height = (uint32_t)ph;
    init.swapChain.nwh = nwh;
    init.swapChain.ndt = ndt;
    if (!bgfx::init(init)) {
        return false;
    }
    if (!imguiInitBackend()) {
        bgfx::shutdown();
        return false;
    }
    isMain = true;
    bgfxBackendReady() = true;
    bgfxBackendHosts()++;
    return true;
}

inline void bgfxBackendRelease() {
    bgfxBackendHosts()--;
    if (bgfxBackendHosts() <= 0 && bgfxBackendReady()) {
        imguiShutdownBackend();
        bgfx::shutdown();
        bgfxBackendReady() = false;
    }
}

inline bool bgfxBackendIsReady() {
    return bgfxBackendReady();
}

inline bgfx::ViewId bgfxBackendNextView() {
    static bgfx::ViewId nextView = 1;
    return nextView++;
}

inline bgfx::FrameBufferHandle bgfxBackendSwapchain(void *nwh, void *ndt, int pw, int ph) {
    bgfx::SwapChain desc{};
    desc.width = (uint32_t)pw;
    desc.height = (uint32_t)ph;
    desc.nwh = nwh;
    desc.ndt = ndt;
    return bgfx::createFrameBuffer(desc);
}
