// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include "ui/imgui/imgui_bgfx.h"

#include "wx/window.h"

#include <bgfx/bgfx.h>

#if defined(__linux__)
#include <gdk/gdk.h>
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#endif
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif
#endif

inline bool bgfxNativeHandles(wxWindow *window, void *&nwh, void *&ndt) {
#if defined(_WIN32)
    nwh = window->GetHandle();
    ndt = nullptr;
    return nwh != nullptr;
#elif defined(__linux__)
    GtkWidget *widget = static_cast<GtkWidget *>(window->GetHandle());
    GdkWindow *gdkWindow = gtk_widget_get_window(widget);
    if (gdkWindow == nullptr) {
        return false;
    }
    GdkDisplay *display = gdk_window_get_display(gdkWindow);
#ifdef GDK_WINDOWING_X11
    if (GDK_IS_X11_DISPLAY(display)) {
        nwh = (void *)(uintptr_t)gdk_x11_window_get_xid(gdkWindow);
        ndt = gdk_x11_display_get_xdisplay(display);
        return nwh != nullptr && ndt != nullptr;
    }
#endif
#ifdef GDK_WINDOWING_WAYLAND
    if (GDK_IS_WAYLAND_DISPLAY(display)) {
        nwh = gdk_wayland_window_get_wl_surface(gdkWindow);
        ndt = gdk_wayland_display_get_wl_display(display);
        return nwh != nullptr && ndt != nullptr;
    }
#endif
    return false;
#elif defined(__APPLE__)
    nwh = window->GetHandle();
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
    init.reset = BGFX_RESET_NONE;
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
