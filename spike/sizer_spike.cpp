// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "imgui_bgfx.h"
#include "imgui_draw_util.h"

#include <imgui.h>

#include <SDL3/SDL.h>
#include <bgfx/bgfx.h>

#include <SizerLayout.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

const char *kLabels[] = {
    "Bookmarks", "Spectrum", "Waterfall", "Scope", "Tuner", "Meters", "Modem Props", "Extra A", "Extra B",
};

uint32_t kPanelCols[] = {
    IM_COL32(38, 44, 58, 255),
    IM_COL32(30, 46, 52, 255),
    IM_COL32(32, 40, 60, 255),
    IM_COL32(44, 38, 52, 255),
    IM_COL32(36, 50, 44, 255),
    IM_COL32(50, 44, 34, 255),
    IM_COL32(40, 42, 50, 255),
    IM_COL32(46, 36, 40, 255),
    IM_COL32(34, 48, 48, 255),
};

struct DividerGeom {
    int id = -1;
    bool vertical = true;
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
};

} // namespace

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "sdl init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("sizer spike - drag the dividers", 1100, 700, SDL_WINDOW_RESIZABLE);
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

    SizerLayout::Layout layout;
    int pBook = layout.addPanel(0);
    int pSpec = layout.addPanel(1);
    int pWater = layout.addPanel(2);
    int pScope = layout.addPanel(3);
    int pTune = layout.addPanel(4);
    int pMeter = layout.addPanel(5);
    int pProps = layout.addPanel(6);
    int pExtraA = layout.addPanel(7);
    int pExtraB = layout.addPanel(8);
    std::vector<int> splits;
    int b4 = layout.addSplit(true, pExtraA, pExtraB, 0.5f);
    int b3 = layout.addSplit(false, pMeter, b4, 0.5f);
    int b2 = layout.addSplit(true, pTune, b3, 0.5f);
    int b1 = layout.addSplit(true, pScope, b2, 0.4f);
    int t1 = layout.addSplit(true, pSpec, pWater, 0.5f);
    int c1 = layout.addSplit(false, t1, b1, 0.55f);
    int r1 = layout.addSplit(true, c1, pProps, 0.86f);
    int root = layout.addSplit(true, pBook, r1, 0.22f);
    splits.push_back(b4);
    splits.push_back(b3);
    splits.push_back(b2);
    splits.push_back(b1);
    splits.push_back(t1);
    splits.push_back(c1);
    splits.push_back(r1);
    splits.push_back(root);
    layout.setRoot(root);

    SDL_Cursor *cursorH = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
    SDL_Cursor *cursorV = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
    SDL_Cursor *cursorArrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);

    bool running = true;
    float mx = 0.0f;
    float my = 0.0f;
    bool left = false;
    bool leftPressed = false;
    bool leftReleased = false;
    bool mouseIn = true;
    int dragSplit = -1;
    int hoverSplit = -1;
    uint64_t lastNs = SDL_GetTicksNS();
    while (running) {
        leftPressed = false;
        leftReleased = false;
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
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
                mouseIn = true;
                break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                mouseIn = false;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                mx = ev.motion.x;
                my = ev.motion.y;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    left = true;
                    leftPressed = true;
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    left = false;
                    leftReleased = true;
                }
                break;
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

        SizerLayout::Rect container{0.0f, 0.0f, (float)ww, (float)wh};
        std::map<int, SizerLayout::Rect> rects = layout.layout(container);

        auto buildDivs = [&]() {
            std::vector<DividerGeom> divs;
            for (size_t i = 0; i < splits.size(); i++) {
                SizerLayout::Rect sr = layout.splitRect(splits[i]);
                if (sr.w <= 0.0f || sr.h <= 0.0f) {
                    continue;
                }
                DividerGeom g;
                g.id = splits[i];
                g.vertical = layout.isVertical(splits[i]);
                float frac = layout.getFrac(splits[i]);
                if (g.vertical) {
                    float dpos = sr.x + frac * sr.w;
                    g.x0 = dpos;
                    g.y0 = sr.y;
                    g.x1 = dpos;
                    g.y1 = sr.y + sr.h;
                } else {
                    float dpos = sr.y + frac * sr.h;
                    g.x0 = sr.x;
                    g.y0 = dpos;
                    g.x1 = sr.x + sr.w;
                    g.y1 = dpos;
                }
                divs.push_back(g);
            }
            return divs;
        };
        std::vector<DividerGeom> divs = buildDivs();

        hoverSplit = -1;
        bool hoverVertical = true;
        if (mouseIn && dragSplit < 0) {
            for (size_t i = 0; i < divs.size(); i++) {
                const DividerGeom &g = divs[i];
                SizerLayout::Rect sr = layout.splitRect(g.id);
                if (g.vertical) {
                    if (std::fabs(mx - g.x0) <= 4.0f && my >= sr.y && my < sr.y + sr.h) {
                        hoverSplit = g.id;
                        hoverVertical = true;
                        break;
                    }
                } else {
                    if (std::fabs(my - g.y0) <= 4.0f && mx >= sr.x && mx < sr.x + sr.w) {
                        hoverSplit = g.id;
                        hoverVertical = false;
                        break;
                    }
                }
            }
        }
        if (leftPressed && hoverSplit >= 0) {
            dragSplit = hoverSplit;
        }
        if (leftReleased) {
            dragSplit = -1;
        }
        if (dragSplit >= 0) {
            if (layout.isVertical(dragSplit)) {
                layout.drag(dragSplit, mx);
                hoverSplit = dragSplit;
                hoverVertical = true;
            } else {
                layout.drag(dragSplit, my);
                hoverSplit = dragSplit;
                hoverVertical = false;
            }
            rects = layout.layout(container);
            divs = buildDivs();
        }
        if (dragSplit >= 0 || hoverSplit >= 0) {
            SDL_SetCursor(hoverVertical ? cursorH : cursorV);
        } else {
            SDL_SetCursor(cursorArrow);
        }

        ImguiInput in;
        in.mx = mx;
        in.my = my;
        in.left = left;
        imguiBeginFrame(in, ww, wh, dt, fbScale);
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2((float)ww, (float)wh));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
        ImGui::Begin("Sizer", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
                | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float fontPx = 15.0f;
        for (const auto &kv : rects) {
            int panel = kv.first;
            const SizerLayout::Rect &r = kv.second;
            uint32_t fill = kPanelCols[panel % 9];
            dl->AddRectFilled(ImVec2(r.x, r.y), ImVec2(r.x + r.w, r.y + r.h), fill);
            dl->AddRect(ImVec2(r.x, r.y), ImVec2(r.x + r.w, r.y + r.h), IM_COL32(90, 90, 110, 255));
            drawTrackedText(dl, kLabels[panel % 9], r.x + r.w * 0.5f, r.y + r.h * 0.5f, fontPx,
                IM_COL32(230, 230, 240, 255), TextAlign::Center);
        }
        for (size_t i = 0; i < divs.size(); i++) {
            const DividerGeom &g = divs[i];
            bool hot = g.id == hoverSplit || g.id == dragSplit;
            uint32_t col = hot ? IM_COL32(120, 170, 255, 255) : IM_COL32(70, 70, 90, 255);
            dl->AddLine(ImVec2(g.x0, g.y0), ImVec2(g.x1, g.y1), col, hot ? 3.0f : 1.0f);
        }
        drawTrackedText(dl, "drag dividers to resize - nine panels", 10.0f, 16.0f, 13.0f,
            IM_COL32(140, 140, 160, 255), TextAlign::Left);
        ImGui::End();
        ImGui::PopStyleVar(2);
        imguiEndFrame(0);
        bgfx::frame();
    }
    SDL_DestroyCursor(cursorH);
    SDL_DestroyCursor(cursorV);
    SDL_DestroyCursor(cursorArrow);
    imguiShutdownBackend();
    bgfx::shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
