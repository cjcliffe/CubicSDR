// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "imgui_bgfx.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <SDL3/SDL.h>
#include <bgfx/bgfx.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

void buildLayout(ImGuiID dockspace) {
    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, ImGui::GetMainViewport()->Size);

    ImGuiID book = 0;
    ImGuiID r1 = 0;
    ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Left, 0.22f, &book, &r1);
    ImGuiID props = 0;
    ImGuiID c1 = 0;
    ImGui::DockBuilderSplitNode(r1, ImGuiDir_Right, 0.14f, &props, &c1);
    ImGuiID b1 = 0;
    ImGuiID t1 = 0;
    ImGui::DockBuilderSplitNode(c1, ImGuiDir_Down, 0.45f, &b1, &t1);
    ImGuiID spec = 0;
    ImGuiID water = 0;
    ImGui::DockBuilderSplitNode(t1, ImGuiDir_Right, 0.5f, &water, &spec);
    ImGuiID scope = 0;
    ImGuiID b2 = 0;
    ImGui::DockBuilderSplitNode(b1, ImGuiDir_Right, 0.6f, &b2, &scope);
    ImGuiID tune = 0;
    ImGuiID b3 = 0;
    ImGui::DockBuilderSplitNode(b2, ImGuiDir_Right, 0.5f, &b3, &tune);
    ImGuiID meter = 0;
    ImGuiID b4 = 0;
    ImGui::DockBuilderSplitNode(b3, ImGuiDir_Down, 0.5f, &b4, &meter);
    ImGuiID extraA = 0;
    ImGuiID extraB = 0;
    ImGui::DockBuilderSplitNode(b4, ImGuiDir_Right, 0.5f, &extraB, &extraA);

    ImGui::DockBuilderDockWindow("Bookmarks", book);
    ImGui::DockBuilderDockWindow("Spectrum", spec);
    ImGui::DockBuilderDockWindow("Waterfall", water);
    ImGui::DockBuilderDockWindow("Scope", scope);
    ImGui::DockBuilderDockWindow("Tuner", tune);
    ImGui::DockBuilderDockWindow("Meters", meter);
    ImGui::DockBuilderDockWindow("Modem Props", props);
    ImGui::DockBuilderDockWindow("Extra A", extraA);
    ImGui::DockBuilderDockWindow("Extra B", extraB);
    ImGui::DockBuilderFinish(dockspace);
}

} // namespace

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "sdl init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("dock spike - drag tabs to rearrange", 1100, 700, SDL_WINDOW_RESIZABLE);
    if (win == nullptr) {
        std::fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    int ww = 0;
    int wh = 0;
    SDL_GetWindowSize(win, &ww, &wh);
    void *nwh = nullptr;
    void *ndt = nullptr;
#if defined(_WIN32)
    nwh = SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#elif defined(__linux__)
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::strcmp(driver, "x11") == 0) {
        nwh = (void *)(uintptr_t)SDL_GetNumberProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        ndt = SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    } else {
        nwh = SDL_GetPointerProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
        ndt = SDL_GetPointerProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    }
#elif defined(__APPLE__)
    nwh = SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
#endif
    int pxW = 0;
    int pxH = 0;
    SDL_GetWindowSizeInPixels(win, &pxW, &pxH);
    bgfx::Init init;
#if defined(__APPLE__)
    init.type = bgfx::RendererType::Metal;
#else
    init.type = bgfx::RendererType::OpenGL;
#endif
    init.reset = BGFX_RESET_VSYNC;
    init.swapChain.width = (uint32_t)pxW;
    init.swapChain.height = (uint32_t)pxH;
    init.swapChain.nwh = nwh;
    init.swapChain.ndt = ndt;
    if (!bgfx::init(init)) {
        std::fprintf(stderr, "bgfx init failed\n");
        return 1;
    }
    if (!imguiInitBackend()) {
        std::fprintf(stderr, "imgui backend init failed\n");
        return 1;
    }
    imguiSetClearColor(IM_COL32(12, 12, 16, 255));
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;

    static float gain = 0.5f;
    static float freq = 100.0f;
    static bool mute = false;
    static int mode = 1;
    static char label[64] = "demo";
    static float level = 0.0f;

    bool layoutBuilt = false;
    bool running = true;
    float mx = 0.0f;
    float my = 0.0f;
    bool left = false;
    uint64_t lastNs = SDL_GetTicksNS();
    double timeS = 0.0;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT:
                running = false;
                break;
            case SDL_EVENT_WINDOW_RESIZED: {
                SDL_GetWindowSize(win, &ww, &wh);
                SDL_GetWindowSizeInPixels(win, &pxW, &pxH);
                bgfx::SwapChain desc{};
                desc.width = (uint32_t)pxW;
                desc.height = (uint32_t)pxH;
                desc.nwh = nwh;
                desc.ndt = ndt;
                bgfx::reset(BGFX_RESET_VSYNC, &desc);
                break;
            }
            case SDL_EVENT_MOUSE_MOTION:
                mx = ev.motion.x;
                my = ev.motion.y;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    left = true;
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    left = false;
                }
                break;
            case SDL_EVENT_TEXT_INPUT: {
                ImGuiIO &io = ImGui::GetIO();
                io.AddInputCharactersUTF8(ev.text.text);
                break;
            }
            default:
                break;
            }
        }
        float fbScale = SDL_GetWindowDisplayScale(win);
        if (fbScale <= 0.0f) {
            fbScale = 1.0f;
        }
        uint64_t nowNs = SDL_GetTicksNS();
        float dt = (float)((double)(nowNs - lastNs) / 1000000000.0);
        lastNs = nowNs;
        timeS += dt;
        level = 0.5f + 0.5f * std::sin((float)timeS * 2.0f);

        ImguiInput in;
        in.mx = mx;
        in.my = my;
        in.left = left;
        imguiBeginFrame(in, ww, wh, dt, fbScale);
        ImGuiID dockspace = ImGui::GetID("DockSpace");
        if (!layoutBuilt) {
            layoutBuilt = true;
            buildLayout(dockspace);
        }
        ImGui::DockSpaceOverViewport(dockspace, ImGui::GetMainViewport(), ImGuiDockNodeFlags_None);

        ImGui::Begin("Bookmarks");
        ImGui::Text("Tree goes here");
        ImGui::InputText("Label", label, sizeof(label));
        ImGui::End();

        ImGui::Begin("Spectrum");
        ImGui::Text("Spectrum canvas");
        ImGui::SliderFloat("Gain", &gain, 0.0f, 1.0f);
        ImGui::End();

        ImGui::Begin("Waterfall");
        ImGui::Text("Waterfall canvas");
        ImGui::SliderFloat("Lines/sec", &freq, 1.0f, 200.0f);
        ImGui::End();

        ImGui::Begin("Scope");
        ImGui::Text("Scope canvas");
        ImGui::ProgressBar(level);
        ImGui::End();

        ImGui::Begin("Tuner");
        ImGui::Text("Tuner strip");
        ImGui::RadioButton("AM", &mode, 0);
        ImGui::RadioButton("FM", &mode, 1);
        ImGui::End();

        ImGui::Begin("Meters");
        ImGui::Text("Meters");
        ImGui::Checkbox("Mute", &mute);
        ImGui::End();

        ImGui::Begin("Modem Props");
        ImGui::Text("Property grid");
        ImGui::Button("Apply");
        ImGui::End();

        ImGui::Begin("Extra A");
        ImGui::Text("Future panel A");
        ImGui::End();

        ImGui::Begin("Extra B");
        ImGui::Text("Future panel B");
        ImGui::End();

        imguiEndFrame(0);
        bgfx::frame();
    }
    imguiShutdownBackend();
    bgfx::shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
