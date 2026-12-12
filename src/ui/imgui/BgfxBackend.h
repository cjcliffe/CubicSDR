// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include "ui/imgui/imgui_bgfx.h"

#include <SDL3/SDL.h>
#include <bgfx/bgfx.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#if defined(__linux__)
#include <dlfcn.h>
#endif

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

#if defined(__linux__)
inline void *&bgfxBackendEglRef() {
    static void *handle = nullptr;
    return handle;
}

inline void bgfxBackendEglRefAcquire() {
    if (bgfxBackendEglRef() == nullptr) {
        bgfxBackendEglRef() = dlopen("libEGL.so.1", RTLD_LAZY | RTLD_LOCAL);
    }
}

inline void bgfxBackendEglRefRelease() {
    if (bgfxBackendEglRef() != nullptr) {
        dlclose(bgfxBackendEglRef());
        bgfxBackendEglRef() = nullptr;
    }
}
#endif

inline const char *bgfxBackendRendererName(bgfx::RendererType::Enum type) {
    switch (type) {
    case bgfx::RendererType::Metal:
        return "Metal";
    case bgfx::RendererType::OpenGL:
        return "OpenGL";
    case bgfx::RendererType::OpenGLES:
        return "OpenGLES";
    case bgfx::RendererType::Noop:
        return "Noop";
    default:
        return "other";
    }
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
#if defined(__linux__)
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::strcmp(driver, "wayland") == 0) {
        init.platformData.type = bgfx::NativeWindowHandleType::Wayland;
    }
#endif
    init.reset = BGFX_RESET_VSYNC;
    init.swapChain.width = (uint32_t)pw;
    init.swapChain.height = (uint32_t)ph;
    init.swapChain.nwh = nwh;
    init.swapChain.ndt = ndt;
    bgfx::RendererType::Enum order[2] = {init.type, bgfx::RendererType::Count};
    int attempts = 1;
#if defined(__linux__)
    const char *force = std::getenv("CUBICSDR_GL_RENDERER");
    if (force != nullptr && std::strcmp(force, "gles") == 0) {
        order[0] = bgfx::RendererType::OpenGLES;
    } else if (force == nullptr || std::strcmp(force, "gl") != 0) {
        order[1] = bgfx::RendererType::OpenGLES;
        attempts = 2;
    }
#endif
    for (int attempt = 0; attempt < attempts; attempt++) {
        init.type = order[attempt];
        if (!bgfx::init(init)) {
            continue;
        }
        if (bgfx::getRendererType() == bgfx::RendererType::Noop) {
            bgfx::shutdown();
            continue;
        }
#if defined(__linux__)
        bgfxBackendEglRefAcquire();
#endif
        if (!imguiInitBackend()) {
            imguiShutdownBackend();
            bgfx::shutdown();
            continue;
        }
        std::cout << "bgfx renderer: " << bgfxBackendRendererName(bgfx::getRendererType()) << std::endl;
        isMain = true;
        bgfxBackendReady() = true;
        bgfxBackendHosts()++;
        return true;
    }
    return false;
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
