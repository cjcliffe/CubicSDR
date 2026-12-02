// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "imgui_bgfx.h"
#include "imgui_draw_util.h"

#include <imgui.h>

#include <SDL3/SDL.h>
#include <bgfx/bgfx.h>

#include <KeyEvent.h>
#include <PanelView.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

const int kFrameBudgetMs = 16;

int sdlTranslateKey(SDL_Keycode code) {
    if (code >= SDLK_0 && code <= SDLK_9) {
        return (int)code;
    }
    if (code >= SDLK_A && code <= SDLK_Z) {
        return (int)code - ('a' - 'A');
    }
    // SDL scancode-derived codes are not one F1-F24 run: navigation and
    // the numpad sit between F12 and F13, and KP_0 sorts after KP_9.
    if (code >= SDLK_F1 && code <= SDLK_F12) {
        return SHELL_KEY_F1 + (int)(code - SDLK_F1);
    }
    if (code >= SDLK_F13 && code <= SDLK_F24) {
        return SHELL_KEY_F13 + (int)(code - SDLK_F13);
    }
    switch (code) {
    case SDLK_BACKSPACE:
        return SHELL_KEY_BACK;
    case SDLK_TAB:
        return SHELL_KEY_TAB;
    case SDLK_RETURN:
        return SHELL_KEY_RETURN;
    case SDLK_ESCAPE:
        return SHELL_KEY_ESCAPE;
    case SDLK_SPACE:
        return SHELL_KEY_SPACE;
    case SDLK_DELETE:
        return SHELL_KEY_DELETE;
    case SDLK_INSERT:
        return SHELL_KEY_INSERT;
    case SDLK_HOME:
        return SHELL_KEY_HOME;
    case SDLK_END:
        return SHELL_KEY_END;
    case SDLK_PAGEUP:
        return SHELL_KEY_PAGEUP;
    case SDLK_PAGEDOWN:
        return SHELL_KEY_PAGEDOWN;
    case SDLK_LEFT:
        return SHELL_KEY_LEFT;
    case SDLK_UP:
        return SHELL_KEY_UP;
    case SDLK_RIGHT:
        return SHELL_KEY_RIGHT;
    case SDLK_DOWN:
        return SHELL_KEY_DOWN;
    case SDLK_LSHIFT:
    case SDLK_RSHIFT:
        return SHELL_KEY_SHIFT;
    case SDLK_LCTRL:
    case SDLK_RCTRL:
        return SHELL_KEY_CONTROL;
    case SDLK_LALT:
    case SDLK_RALT:
        return SHELL_KEY_MENU;
    case SDLK_KP_ENTER:
        return SHELL_KEY_NUMPAD_ENTER;
    case SDLK_KP_0:
        return SHELL_KEY_NUMPAD0;
    case SDLK_KP_1:
        return SHELL_KEY_NUMPAD1;
    case SDLK_KP_2:
        return SHELL_KEY_NUMPAD2;
    case SDLK_KP_3:
        return SHELL_KEY_NUMPAD3;
    case SDLK_KP_4:
        return SHELL_KEY_NUMPAD4;
    case SDLK_KP_5:
        return SHELL_KEY_NUMPAD5;
    case SDLK_KP_6:
        return SHELL_KEY_NUMPAD6;
    case SDLK_KP_7:
        return SHELL_KEY_NUMPAD7;
    case SDLK_KP_8:
        return SHELL_KEY_NUMPAD8;
    case SDLK_KP_9:
        return SHELL_KEY_NUMPAD9;
    default:
        break;
    }
    if (code >= 32 && code < 127) {
        return (int)code;
    }
    return SHELL_KEY_NONE;
}

const char *shellKeyName(int code) {
    switch (code) {
    case SHELL_KEY_NONE:
        return "NONE";
    case SHELL_KEY_BACK:
        return "BACK";
    case SHELL_KEY_TAB:
        return "TAB";
    case SHELL_KEY_RETURN:
        return "RETURN";
    case SHELL_KEY_ESCAPE:
        return "ESCAPE";
    case SHELL_KEY_SPACE:
        return "SPACE";
    case SHELL_KEY_DELETE:
        return "DELETE";
    case SHELL_KEY_INSERT:
        return "INSERT";
    case SHELL_KEY_HOME:
        return "HOME";
    case SHELL_KEY_END:
        return "END";
    case SHELL_KEY_PAGEUP:
        return "PAGEUP";
    case SHELL_KEY_PAGEDOWN:
        return "PAGEDOWN";
    case SHELL_KEY_LEFT:
        return "LEFT";
    case SHELL_KEY_UP:
        return "UP";
    case SHELL_KEY_RIGHT:
        return "RIGHT";
    case SHELL_KEY_DOWN:
        return "DOWN";
    case SHELL_KEY_SHIFT:
        return "SHIFT";
    case SHELL_KEY_CONTROL:
        return "CONTROL";
    case SHELL_KEY_MENU:
        return "MENU";
    case SHELL_KEY_NUMPAD_ENTER:
        return "NUMPAD_ENTER";
    default:
        break;
    }
    if (code >= SHELL_KEY_NUMPAD0 && code <= SHELL_KEY_NUMPAD9) {
        static char numpad[16];
        std::snprintf(numpad, sizeof(numpad), "NUMPAD%d", code - SHELL_KEY_NUMPAD0);
        return numpad;
    }
    if (code >= SHELL_KEY_F1 && code <= SHELL_KEY_F24) {
        static char fn[8];
        std::snprintf(fn, sizeof(fn), "F%d", code - SHELL_KEY_F1 + 1);
        return fn;
    }
    static char printable[2] = {0, 0};
    if (code >= 32 && code < 127) {
        printable[0] = (char)code;
        return printable;
    }
    return "?";
}

std::string g_clipText;

const char *spikeClipboardGet(void * /*userData*/) {
    char *text = SDL_GetClipboardText();
    if (text != nullptr) {
        g_clipText = text;
        SDL_free(text);
    }
    return g_clipText.c_str();
}

void spikeClipboardSet(void * /*userData*/, const char *text) {
    if (text != nullptr) {
        SDL_SetClipboardText(text);
    }
}

struct DialogResult {
    std::string title;
    std::vector<std::string> paths;
    bool cancelled = true;
};

ImGuiKey sdlToImGuiKey(SDL_Keycode code) {
    switch (code) {
    case SDLK_LEFT:
        return ImGuiKey_LeftArrow;
    case SDLK_RIGHT:
        return ImGuiKey_RightArrow;
    case SDLK_UP:
        return ImGuiKey_UpArrow;
    case SDLK_DOWN:
        return ImGuiKey_DownArrow;
    case SDLK_HOME:
        return ImGuiKey_Home;
    case SDLK_END:
        return ImGuiKey_End;
    case SDLK_PAGEUP:
        return ImGuiKey_PageUp;
    case SDLK_PAGEDOWN:
        return ImGuiKey_PageDown;
    case SDLK_INSERT:
        return ImGuiKey_Insert;
    case SDLK_DELETE:
        return ImGuiKey_Delete;
    case SDLK_BACKSPACE:
        return ImGuiKey_Backspace;
    case SDLK_TAB:
        return ImGuiKey_Tab;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        return ImGuiKey_Enter;
    case SDLK_ESCAPE:
        return ImGuiKey_Escape;
    case SDLK_SPACE:
        return ImGuiKey_Space;
    case SDLK_LSHIFT:
    case SDLK_RSHIFT:
        return ImGuiKey_LeftShift;
    case SDLK_LCTRL:
    case SDLK_RCTRL:
        return ImGuiKey_LeftCtrl;
    case SDLK_LALT:
    case SDLK_RALT:
        return ImGuiKey_LeftAlt;
    default:
        break;
    }
    if (code >= SDLK_A && code <= SDLK_Z) {
        return (ImGuiKey)(ImGuiKey_A + code - SDLK_A);
    }
    if (code >= SDLK_0 && code <= SDLK_9) {
        return (ImGuiKey)(ImGuiKey_0 + code - SDLK_0);
    }
    if (code == SDLK_KP_0) {
        return ImGuiKey_Keypad0;
    }
    if (code >= SDLK_KP_1 && code <= SDLK_KP_9) {
        return (ImGuiKey)(ImGuiKey_Keypad1 + code - SDLK_KP_1);
    }
    if (code >= SDLK_F1 && code <= SDLK_F12) {
        return (ImGuiKey)(ImGuiKey_F1 + code - SDLK_F1);
    }
    if (code >= SDLK_F13 && code <= SDLK_F24) {
        return (ImGuiKey)(ImGuiKey_F13 + code - SDLK_F13);
    }
    return ImGuiKey_None;
}

void SDLCALL dialogCallback(void *userdata, const char *const *filelist, int /*filter*/) {
    DialogResult *out = (DialogResult *)userdata;
    out->paths.clear();
    out->cancelled = true;
    if (filelist != nullptr) {
        for (const char *const *p = filelist; *p != nullptr; p++) {
            out->paths.push_back(*p);
        }
        out->cancelled = false;
    }
}

} // namespace

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "sdl init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("sdl shell spike - keys, clipboard, dialogs, cursors", 1100, 700,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (win == nullptr) {
        std::fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_StartTextInput(win);
    int ww = 0;
    int wh = 0;
    SDL_GetWindowSize(win, &ww, &wh);
    void *nwh = nullptr;
    void *ndt = nullptr;
#if defined(_WIN32)
    nwh =
        SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#elif defined(__linux__)
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::strcmp(driver, "x11") == 0) {
        nwh = (void *)(uintptr_t)SDL_GetNumberProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        ndt = SDL_GetPointerProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    } else {
        nwh = SDL_GetPointerProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
        ndt = SDL_GetPointerProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    }
#elif defined(__APPLE__)
    nwh =
        SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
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
    imguiSetClipboardFns(spikeClipboardGet, spikeClipboardSet, nullptr);

    SDL_Cursor *cursorArrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
    SDL_Cursor *cursorText = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    SDL_Cursor *cursorHand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
    SDL_Cursor *cursorH = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
    SDL_Cursor *cursorV = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);

    bool running = true;
    float mx = 0.0f;
    float my = 0.0f;
    bool left = false;
    bool right = false;
    bool middle = false;
    float wheelX = 0.0f;
    float wheelY = 0.0f;
    char editBuf[256] = {0};
    std::vector<std::string> keyLog;
    DialogResult dialogResult;
    dialogResult.title = "no dialog opened yet";
    int messageResult = -1;
    double fps = 0.0;
    uint64_t lastNs = SDL_GetTicksNS();
    uint64_t fpsNs = lastNs;
    int fpsFrames = 0;
    BgfxEdges edges;
    while (running) {
        edges = BgfxEdges();
        wheelX = 0.0f;
        wheelY = 0.0f;
        ImguiInput in;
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
                    edges.leftPressed = true;
                    edges.leftClicks = ev.button.clicks;
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    right = true;
                    edges.rightPressed = true;
                } else if (ev.button.button == SDL_BUTTON_MIDDLE) {
                    middle = true;
                    edges.middlePressed = true;
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    left = false;
                    edges.leftReleased = true;
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    right = false;
                    edges.rightReleased = true;
                } else if (ev.button.button == SDL_BUTTON_MIDDLE) {
                    middle = false;
                    edges.middleReleased = true;
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                wheelX += ev.wheel.x;
                wheelY += ev.wheel.y;
                edges.wheelRotH += (int)ev.wheel.x;
                edges.wheelRotV += (int)ev.wheel.y;
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                bool down = ev.type == SDL_EVENT_KEY_DOWN;
                if (in.numKeys < 16) {
                    in.keys[in.numKeys].key = sdlToImGuiKey(ev.key.key);
                    in.keys[in.numKeys].down = down;
                    if (in.keys[in.numKeys].key != ImGuiKey_None) {
                        in.numKeys++;
                    }
                }
                if (!ev.key.repeat) {
                    KeyEvent key;
                    key.code = sdlTranslateKey(ev.key.key);
                    key.shift = (ev.key.mod & (SDL_KMOD_LSHIFT | SDL_KMOD_RSHIFT)) != 0;
                    key.ctrl = (ev.key.mod & (SDL_KMOD_LCTRL | SDL_KMOD_RCTRL)) != 0;
                    key.alt = (ev.key.mod & (SDL_KMOD_LALT | SDL_KMOD_RALT)) != 0;
                    char line[96];
                    std::snprintf(line, sizeof(line), "%s %-12s shift=%d ctrl=%d alt=%d",
                        down ? "down" : "up", shellKeyName(key.code), (int)key.shift,
                        (int)key.ctrl, (int)key.alt);
                    keyLog.push_back(line);
                    if (keyLog.size() > 12) {
                        keyLog.erase(keyLog.begin());
                    }
                }
                break;
            }
            case SDL_EVENT_TEXT_INPUT: {
                size_t have = std::strlen(in.text);
                size_t add = std::strlen(ev.text.text);
                if (have + add < sizeof(in.text)) {
                    std::strcat(in.text, ev.text.text);
                }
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
        fpsFrames++;
        if (nowNs - fpsNs >= 500000000ULL) {
            fps = (double)fpsFrames * 1000000000.0 / (double)(nowNs - fpsNs);
            fpsFrames = 0;
            fpsNs = nowNs;
        }

        in.mx = mx;
        in.my = my;
        in.left = left;
        in.right = right;
        in.middle = middle;
        in.wheelX = wheelX;
        in.wheelY = wheelY;
        SDL_Cursor *wantCursor = cursorArrow;
        if (mx >= 20.0f && mx < 220.0f && my >= 120.0f && my < 170.0f) {
            wantCursor = cursorText;
        } else if (mx >= 230.0f && mx < 430.0f && my >= 120.0f && my < 170.0f) {
            wantCursor = cursorHand;
        } else if (mx >= 440.0f && mx < 640.0f && my >= 120.0f && my < 170.0f) {
            wantCursor = cursorH;
        } else if (mx >= 650.0f && mx < 850.0f && my >= 120.0f && my < 170.0f) {
            wantCursor = cursorV;
        }
        SDL_SetCursor(wantCursor);

        imguiBeginFrame(in, ww, wh, dt, fbScale);
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2((float)ww, (float)wh));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
        ImGui::Begin("SdlShell", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
                | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        char statLine[256];
        std::snprintf(statLine, sizeof(statLine),
            "fps %.0f  fbScale %.2f  mouse %.0f,%.0f  wheel %.0f,%.0f  clicks %d", fps, fbScale, mx,
            my, wheelX, wheelY, edges.leftClicks);
        dl->AddText(ImVec2(20.0f, 20.0f), IM_COL32(230, 230, 240, 255), statLine);
        char edgeLine[256];
        std::snprintf(edgeLine, sizeof(edgeLine), "edges L:%d/%d R:%d/%d M:%d/%d",
            (int)edges.leftPressed, (int)edges.leftReleased, (int)edges.rightPressed,
            (int)edges.rightReleased, (int)edges.middlePressed, (int)edges.middleReleased);
        dl->AddText(ImVec2(20.0f, 42.0f), IM_COL32(140, 200, 140, 255), edgeLine);
        dl->AddText(ImVec2(20.0f, 64.0f), IM_COL32(140, 140, 160, 255),
            "type below (tests backend keys + text + clipboard); hover boxes switch cursors");
        dl->AddRectFilled(ImVec2(20.0f, 120.0f), ImVec2(220.0f, 170.0f), IM_COL32(40, 60, 90, 255));
        dl->AddText(ImVec2(30.0f, 138.0f), IM_COL32(230, 230, 240, 255), "text cursor");
        dl->AddRectFilled(ImVec2(230.0f, 120.0f), ImVec2(430.0f, 170.0f), IM_COL32(60, 50, 90, 255));
        dl->AddText(ImVec2(240.0f, 138.0f), IM_COL32(230, 230, 240, 255), "hand cursor");
        dl->AddRectFilled(ImVec2(440.0f, 120.0f), ImVec2(640.0f, 170.0f), IM_COL32(50, 80, 60, 255));
        dl->AddText(ImVec2(450.0f, 138.0f), IM_COL32(230, 230, 240, 255), "ew-resize cursor");
        dl->AddRectFilled(ImVec2(650.0f, 120.0f), ImVec2(850.0f, 170.0f), IM_COL32(90, 60, 50, 255));
        dl->AddText(ImVec2(660.0f, 138.0f), IM_COL32(230, 230, 240, 255), "ns-resize cursor");

        ImGui::SetCursorPos(ImVec2(20.0f, 190.0f));
        ImGui::PushItemWidth(400.0f);
        ImGui::InputText("edit", editBuf, sizeof(editBuf));
        ImGui::PopItemWidth();
        ImGui::SetCursorPos(ImVec2(20.0f, 224.0f));
        if (ImGui::Button("Open file...")) {
            dialogResult.title = "open file";
            SDL_ShowOpenFileDialog(dialogCallback, &dialogResult, win, nullptr, 0, nullptr, false);
        }
        ImGui::SameLine();
        if (ImGui::Button("Save file...")) {
            dialogResult.title = "save file";
            SDL_ShowSaveFileDialog(dialogCallback, &dialogResult, win, nullptr, 0, nullptr);
        }
        ImGui::SameLine();
        if (ImGui::Button("Pick folder...")) {
            dialogResult.title = "pick folder";
            SDL_ShowOpenFolderDialog(dialogCallback, &dialogResult, win, nullptr, false);
        }
        ImGui::SameLine();
        if (ImGui::Button("Message box")) {
            SDL_MessageBoxData data{};
            SDL_MessageBoxButtonData buttons[2] = {};
            buttons[0].buttonID = 1;
            buttons[0].text = "Yes";
            buttons[1].buttonID = 2;
            buttons[1].text = "No";
            data.window = win;
            data.title = "spike message";
            data.message = "SDL_ShowMessageBox works";
            data.numbuttons = 2;
            data.buttons = buttons;
            messageResult = -1;
            SDL_ShowMessageBox(&data, &messageResult);
        }
        ImGui::SetCursorPos(ImVec2(20.0f, 258.0f));
        ImGui::Text("dialog [%s]: %s", dialogResult.title.c_str(),
            dialogResult.cancelled ? "(cancelled/none)" : "");
        for (size_t i = 0; i < dialogResult.paths.size(); i++) {
            ImGui::Text("  %s", dialogResult.paths[i].c_str());
        }
        if (messageResult >= 0) {
            ImGui::Text("message box button: %d", messageResult);
        }
        char clipLine[300];
        std::snprintf(clipLine, sizeof(clipLine), "clipboard: [%.200s]", g_clipText.c_str());
        ImGui::Text("%s", clipLine);
        ImGui::Text("key log (SDL -> ShellKey):");
        for (size_t i = 0; i < keyLog.size(); i++) {
            ImGui::Text("  %s", keyLog[i].c_str());
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
        imguiEndFrame(0);
        bgfx::frame();

        uint64_t frameNs = SDL_GetTicksNS() - nowNs;
        uint64_t budgetNs = (uint64_t)kFrameBudgetMs * 1000000ULL;
        if (frameNs < budgetNs) {
            SDL_DelayNS(budgetNs - frameNs);
        }
    }
    SDL_DestroyCursor(cursorArrow);
    SDL_DestroyCursor(cursorText);
    SDL_DestroyCursor(cursorHand);
    SDL_DestroyCursor(cursorH);
    SDL_DestroyCursor(cursorV);
    imguiShutdownBackend();
    bgfx::shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

