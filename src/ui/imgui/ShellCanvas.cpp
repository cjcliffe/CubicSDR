// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/ShellCanvas.h"
#include "ui/imgui/BgfxBackend.h"
#include "ui/imgui/AboutDialogState.h"
#include "ui/imgui/DeviceDialogState.h"
#include "ui/imgui/DialogState.h"
#include "ui/imgui/MenuState.h"

#if ENABLE_DIGITAL_LAB
#include "ui/imgui/DigitalConsoleState.h"
#endif

#ifdef USE_HAMLIB
#include "ui/imgui/PortDialogState.h"
#endif
#include "ui/imgui/imgui_bgfx.h"
#include "ui/imgui/imgui_draw_util.h"

#include "ColorTheme.h"
#include "CubicSDR.h"
#include "AppFrame.h"
#include "lodepng.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::string g_dialogClipboardText;

const char *dialogClipboardGet(void * /*userData*/) {
    g_dialogClipboardText = GetAppServices().getClipboardText();
    return g_dialogClipboardText.c_str();
}

void dialogClipboardSet(void * /*userData*/, const char *text) {
    if (text == nullptr) {
        return;
    }
    GetAppServices().setClipboardText(text);
}

ImGuiKey mapBackendKey(int code) {
    switch (code) {
    case SHELL_KEY_LEFT:
    case SHELL_KEY_NUMPAD_LEFT:
        return ImGuiKey_LeftArrow;
    case SHELL_KEY_RIGHT:
    case SHELL_KEY_NUMPAD_RIGHT:
        return ImGuiKey_RightArrow;
    case SHELL_KEY_UP:
    case SHELL_KEY_NUMPAD_UP:
        return ImGuiKey_UpArrow;
    case SHELL_KEY_DOWN:
    case SHELL_KEY_NUMPAD_DOWN:
        return ImGuiKey_DownArrow;
    case SHELL_KEY_HOME:
    case SHELL_KEY_NUMPAD_HOME:
        return ImGuiKey_Home;
    case SHELL_KEY_END:
    case SHELL_KEY_NUMPAD_END:
        return ImGuiKey_End;
    case SHELL_KEY_PAGEUP:
    case SHELL_KEY_NUMPAD_PAGEUP:
        return ImGuiKey_PageUp;
    case SHELL_KEY_PAGEDOWN:
    case SHELL_KEY_NUMPAD_PAGEDOWN:
        return ImGuiKey_PageDown;
    case SHELL_KEY_INSERT:
    case SHELL_KEY_NUMPAD_INSERT:
        return ImGuiKey_Insert;
    case SHELL_KEY_DELETE:
    case SHELL_KEY_NUMPAD_DELETE:
        return ImGuiKey_Delete;
    case SHELL_KEY_BACK:
        return ImGuiKey_Backspace;
    case SHELL_KEY_TAB:
        return ImGuiKey_Tab;
    case SHELL_KEY_RETURN:
    case SHELL_KEY_NUMPAD_ENTER:
        return ImGuiKey_Enter;
    case SHELL_KEY_ESCAPE:
        return ImGuiKey_Escape;
    case SHELL_KEY_SPACE:
        return ImGuiKey_Space;
    default:
        break;
    }
    if ((code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z')) {
        return (ImGuiKey)(ImGuiKey_A + (code & ~32) - 'A');
    }
    if (code >= '0' && code <= '9') {
        return (ImGuiKey)(ImGuiKey_0 + code - '0');
    }
    if (code >= SHELL_KEY_NUMPAD0 && code <= SHELL_KEY_NUMPAD9) {
        return (ImGuiKey)(ImGuiKey_Keypad0 + code - SHELL_KEY_NUMPAD0);
    }
    return ImGuiKey_None;
}

} // namespace

ShellCanvas::ShellCanvas(SDL_Window *windowIn)
    : viewId(bgfxBackendNextView()), fb(BGFX_INVALID_HANDLE), isMainWindow(false),
      backendHeld(false), window(windowIn), wheelX(0.0f), wheelY(0.0f), lastPaintS(0.0),
      lastMouseX(-1.0f),
      lastMouseY(-1.0f), mouseIn(false), leftDown(false), rightDown(false), middleDown(false),
      shiftDown(false), altDown(false), hoverPanel(nullptr), dragSplit(-1), dragGrab(0.0f),
      appliedCursor(SHELL_CURSOR_ARROW), numDialogKeys(0), dialogCtrl(false), dialogShift(false),
      dialogAlt(false) {
    dialogText[0] = '\0';
    cursors[SHELL_CURSOR_ARROW] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
    cursors[SHELL_CURSOR_CROSS] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
    cursors[SHELL_CURSOR_HAND] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
    cursors[SHELL_CURSOR_IBEAM] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_TEXT);
    cursors[SHELL_CURSOR_SIZENS] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_NS_RESIZE);
    cursors[SHELL_CURSOR_SIZEWE] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_EW_RESIZE);
    cursors[SHELL_CURSOR_SIZING] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_MOVE);
    SDL_GetWindowSize(window, &clientW, &clientH);
    imguiSetClipboardFns(dialogClipboardGet, dialogClipboardSet, nullptr);
}

ShellCanvas::~ShellCanvas() {
    panels.clear();
    if (bgfx::isValid(fb)) {
        bgfx::destroy(fb);
        fb = BGFX_INVALID_HANDLE;
    }
    if (backendHeld) {
        bgfxBackendRelease();
        backendHeld = false;
    }
    for (size_t i = 0; i < 7; i++) {
        if (cursors[i] != nullptr) {
            SDL_DestroyCursor(cursors[i]);
            cursors[i] = nullptr;
        }
    }
}

SizerLayout::Layout &ShellCanvas::layout() {
    return tree;
}

void ShellCanvas::attachPanel(int panelId, PanelView *panel) {
    panels[panelId] = std::unique_ptr<PanelView>(panel);
    if (panel != nullptr) {
        panel->onCursorRequest = [this, panel](int cursorId) {
            if (panel == hoverPanel && dragSplit < 0 && dividerAt(lastMouseX, lastMouseY) < 0) {
                applyCursor(cursorId);
            }
        };
        panel->onFocusRequest = [panel]() { panel->setFocused(true); };
        panel->onToast = [this](const HoverTip &tip) { showToast(tip); };
        panel->onDeferAction = [this](std::function<void()> action) { deferred.push_back(action); };
    }
}

void ShellCanvas::queueDialogKey(ImGuiKey key, bool down) {
    if (key == ImGuiKey_None || numDialogKeys >= 16) {
        return;
    }
    dialogKeys[numDialogKeys].key = key;
    dialogKeys[numDialogKeys].down = down;
    numDialogKeys++;
}

void ShellCanvas::feedBackendKey(const KeyEvent &event, bool down) {
    bool ctrl = event.ctrl;
    bool shift = event.shift;
    bool alt = event.alt;
    if (ctrl != dialogCtrl) {
        queueDialogKey(ImGuiMod_Ctrl, ctrl);
        dialogCtrl = ctrl;
    }
    if (shift != dialogShift) {
        queueDialogKey(ImGuiMod_Shift, shift);
        dialogShift = shift;
    }
    if (alt != dialogAlt) {
        queueDialogKey(ImGuiMod_Alt, alt);
        dialogAlt = alt;
    }
    queueDialogKey(mapBackendKey(event.code), down);
}

void ShellCanvas::broadcastModifiers(bool shift, bool alt) {
    for (auto &kv : panels) {
        if (kv.second != nullptr) {
            kv.second->syncModifiers(shift, alt);
        }
    }
}

void ShellCanvas::feedBackendText(const char *utf8) {
    if (utf8 != nullptr) {
        size_t have = std::strlen(dialogText);
        size_t add = std::strlen(utf8);
        if (have + add >= sizeof(dialogText)) {
            add = sizeof(dialogText) - have - 1;
        }
        if (add > 0) {
            std::memcpy(dialogText + have, utf8, add);
            dialogText[have + add] = '\0';
        }
    }
}

bool ShellCanvas::inputCaptured(float x, float y) {
    if (anyOverlayOpen() || menuState().dropdownOpen) {
        return true;
    }
#if ENABLE_DIGITAL_LAB
    return digitalConsoleHit(x, y);
#else
    (void)x;
    (void)y;
    return false;
#endif
}

void ShellCanvas::transferFocus(PanelView *target) {
    for (auto &kv : panels) {
        if (kv.second != nullptr && kv.second.get() != target && kv.second->hasFocus()) {
            kv.second->commitEditors();
            kv.second->setFocused(false);
        }
    }
    if (target != nullptr) {
        target->setFocused(true);
    }
}

void ShellCanvas::drainActions() {
    std::vector<std::function<void()>> run;
    run.swap(deferred);
    for (size_t i = 0; i < run.size(); i++) {
        run[i]();
    }
}

void ShellCanvas::suppressCursor(bool suppressed) {
    cursorSuppressed = suppressed;
    if (!suppressed) {
        appliedCursor = -1;
    }
}

void ShellCanvas::applyCursor(int cursorId) {
    if (cursorSuppressed) {
        return;
    }
    int id = cursorId < 0 ? (int)SHELL_CURSOR_ARROW : cursorId;
    if (id < 0 || id > SHELL_CURSOR_SIZING) {
        id = SHELL_CURSOR_ARROW;
    }
    if (id == appliedCursor) {
        return;
    }
    appliedCursor = id;
    if (cursors[id] != nullptr) {
        SDL_SetCursor(cursors[id]);
    }
}

void ShellCanvas::trackSplit(int id) {
    splitIds.push_back(id);
}

PanelView *ShellCanvas::panelAt(float x, float y) {
    refreshLayout();
    for (const auto &kv : panels) {
        auto it = rects.find(kv.first);
        if (it == rects.end()) {
            continue;
        }
        const SizerLayout::Rect &r = it->second;
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) {
            return kv.second.get();
        }
    }
    return nullptr;
}

bool ShellCanvas::panelContainsScreen(int panelId, float screenX, float screenY) {
    refreshLayout();
    auto it = rects.find(panelId);
    if (it == rects.end()) {
        return false;
    }
    const SizerLayout::Rect &r = it->second;
    int ox = 0;
    int oy = 0;
    SDL_GetWindowPosition(window, &ox, &oy);
    int top = 0;
    int left = 0;
    int bottom = 0;
    int right = 0;
    if (SDL_GetWindowBordersSize(window, &top, &left, &bottom, &right)) {
        ox += left;
        oy += top;
    }
    float lx = screenX - (float)ox;
    float ly = screenY - (float)oy;
    return lx >= r.x && lx < r.x + r.w && ly >= r.y && ly < r.y + r.h;
}

void ShellCanvas::tick() {
    updatePanels();
    drainActions();
    serviceDeviceDialog();
}

void ShellCanvas::updatePanels() {
    for (auto &kv : panels) {
        if (kv.second != nullptr) {
            kv.second->frameUpdate();
        }
    }
}

void ShellCanvas::render() {
    if (!ensureBackend()) {
        // A hidden window may report no pixels yet; only warn once visible.
        if ((SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) == 0) {
            static bool logged = false;
            if (!logged) {
                logged = true;
                std::fprintf(stderr, "bgfx backend unavailable; rendering disabled\n");
            }
        }
        return;
    }
    if (clientW <= 0 || clientH <= 0) {
        return;
    }
    syncSwapChain();
    double nowS = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    float contentScale = SDL_GetWindowDisplayScale(window);
    if (contentScale <= 0.0f) {
        contentScale = 1.0f;
    }
    if (!isMainWindow) {
        if (!bgfx::isValid(fb)) {
            void *nwh = nullptr;
            void *ndt = nullptr;
            if (!bgfxNativeHandles(window, nwh, ndt)) {
                return;
            }
            fb = bgfxBackendSwapchain(
                nwh, ndt, (int)(clientW * contentScale), (int)(clientH * contentScale));
            if (!bgfx::isValid(fb)) {
                return;
            }
        }
        bgfx::setViewFrameBuffer(viewId, fb);
    }
    refreshLayout();
    imguiSetClearColor(0x46465AFF);
    ImguiInput in;
    in.mx = lastMouseX;
    in.my = lastMouseY;
    in.left = leftDown;
    in.right = rightDown;
    in.middle = middleDown;
    in.wheelX = wheelX;
    in.wheelY = wheelY;
    wheelX = 0.0f;
    wheelY = 0.0f;
    in.numKeys = numDialogKeys;
    for (int i = 0; i < numDialogKeys && i < 16; i++) {
        in.keys[i] = dialogKeys[i];
    }
    numDialogKeys = 0;
    std::strncpy(in.text, dialogText, sizeof(in.text) - 1);
    in.text[sizeof(in.text) - 1] = '\0';
    dialogText[0] = '\0';
    float dt = lastPaintS <= 0.0 ? 1.0f / 60.0f : (float)(nowS - lastPaintS);
    lastPaintS = nowS;
    if (dt > 0.1f) {
        dt = 0.1f;
    }
    imguiBeginFrame(in, clientW, clientH, dt, contentScale);
    for (auto &kv : panels) {
        if (kv.second == nullptr) {
            continue;
        }
        auto it = rects.find(kv.first);
        if (it == rects.end()) {
            continue;
        }
        const SizerLayout::Rect &r = it->second;
        kv.second->setViewRect(r.x, r.y, r.w, r.h, contentScale);
        kv.second->renderView();
    }
    ImDrawList *fg = ImGui::GetForegroundDrawList();
    bool overlaysOpen = anyOverlayOpen() || menuState().dropdownOpen;
    if (overlaysOpen || inputCaptured(lastMouseX, lastMouseY)) {
        applyCursor(-1);
    }
    std::vector<int> allSplits = overlaysOpen ? std::vector<int>() : tree.splitIds();
    for (size_t i = 0; i < allSplits.size(); i++) {
        int id = allSplits[i];
        if (!tree.splitActive(id)) {
            continue;
        }
        bool tracked = false;
        for (size_t t = 0; t < splitIds.size(); t++) {
            if (splitIds[t] == id) {
                tracked = true;
                break;
            }
        }
        SizerLayout::Rect sr = tree.splitRect(id);
        if (sr.w <= 0.0f || sr.h <= 0.0f) {
            continue;
        }
        float firstPx = tree.splitFirstPx(id);
        bool hot = tracked && (id == dragSplit || (dragSplit < 0 && dividerAt(lastMouseX, lastMouseY) == id));
        if (!hot) {
            continue;
        }
        uint32_t col = IM_COL32(120, 170, 255, 255);
        float thick = 3.0f;
        if (tree.isVertical(id)) {
            float dpos = roundf(sr.x + firstPx) + thick * 0.5f;
            fg->AddLine(ImVec2(dpos, sr.y), ImVec2(dpos, sr.y + sr.h), col, thick);
        } else {
            float dpos = roundf(sr.y + firstPx) + thick * 0.5f;
            fg->AddLine(ImVec2(sr.x, dpos), ImVec2(sr.x + sr.w, dpos), col, thick);
        }
    }
    drawMenuStrip(0.0f, 0.0f, (float)clientW, kMenuStripH,
        [this](std::function<void()> action) { deferred.push_back(action); });
    drawStatusStrip(0.0f, (float)clientH - kStatusStripH, (float)clientW, kStatusStripH);
    drawToast((float)clientW, (float)clientH, nowS);
#if ENABLE_DIGITAL_LAB
    drawDigitalConsoles((float)clientW, (float)clientH);
#endif
    if (deviceDialogState().open) {
        drawDeviceOverlay(deviceDialogState(), (float)clientW, (float)clientH,
            [this](std::function<void()> action) { deferred.push_back(action); });
    }
    if (dialogState().open) {
        DialogAction action = drawDialogOverlay(dialogState(), (float)clientW, (float)clientH);
        if (action == DialogAction::Submitted) {
            DialogState submitted = dialogState();
            deferred.push_back([submitted]() { applyDialogSubmit(submitted); });
        }
    }
    if (confirmState().open) {
        DialogAction action = drawConfirmOverlay(confirmState(), (float)clientW, (float)clientH);
        if (action == DialogAction::Submitted) {
            std::function<void()> onOK = confirmState().onOK;
            deferred.push_back([onOK]() {
                if (onOK) {
                    onOK();
                }
            });
        }
    }
    if (promptState().open) {
        DialogAction action = drawPromptOverlay(promptState(), (float)clientW, (float)clientH);
        if (action == DialogAction::Submitted) {
            std::string value(promptState().buf);
            std::function<void(const std::string &)> onSubmit = promptState().onSubmit;
            deferred.push_back([value, onSubmit]() {
                if (onSubmit) {
                    onSubmit(value);
                }
            });
        }
    }
    if (aboutState().open) {
        drawAboutOverlay(aboutState(), (float)clientW, (float)clientH);
    }
#ifdef USE_HAMLIB
    if (portState().open) {
        DialogAction action = drawPortOverlay(portState(), (float)clientW, (float)clientH);
        if (action == DialogAction::Submitted) {
            std::string value(portState().fieldBuf);
            deferred.push_back([value]() { GetCubicSDR().getAppFrame()->setRigControlPort(value); });
        }
    }
#endif
    imguiEndFrame(viewId);
    bgfx::frame();
}

void ShellCanvas::onResize(int w, int h) {
    clientW = w;
    clientH = h;
    syncSwapChain();
}

void ShellCanvas::syncSwapChain() {
    int pxW = 0;
    int pxH = 0;
    SDL_GetWindowSizeInPixels(window, &pxW, &pxH);
    if (pxW <= 0 || pxH <= 0) {
        return;
    }
    Size size;
    size.x = pxW;
    size.y = pxH;
    if (size == lastSize) {
        return;
    }
    lastSize = size;
    if (!bgfxBackendIsReady()) {
        return;
    }
    applySwapChain(size);
}

void ShellCanvas::setVsync(bool enabled) {
    if (!isMainWindow || !bgfxBackendIsReady()) {
        return;
    }
    int pxW = 0;
    int pxH = 0;
    SDL_GetWindowSizeInPixels(window, &pxW, &pxH);
    if (pxW <= 0 || pxH <= 0) {
        return;
    }
    Size size;
    size.x = pxW;
    size.y = pxH;
    lastSize = size;
    vsyncEnabled = enabled;
    applySwapChain(size);
}

void ShellCanvas::applySwapChain(const Size &size) {
    if (isMainWindow) {
        void *nwh = nullptr;
        void *ndt = nullptr;
        if (bgfxNativeHandles(window, nwh, ndt)) {
            bgfx::SwapChain desc{};
            desc.width = (uint32_t)size.x;
            desc.height = (uint32_t)size.y;
            desc.nwh = nwh;
            desc.ndt = ndt;
            bgfx::reset(vsyncEnabled ? BGFX_RESET_VSYNC : BGFX_RESET_NONE, &desc);
        }
    } else if (bgfx::isValid(fb)) {
        bgfx::destroy(fb);
        fb = BGFX_INVALID_HANDLE;
    }
}

void ShellCanvas::feedMotion(float x, float y, bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
    lastMouseX = x;
    lastMouseY = y;
    mouseIn = true;
    lastMouseMoveS =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    toastText = HoverTip();
    if (inputCaptured(lastMouseX, lastMouseY)) {
        return;
    }
    refreshLayout();
    if (dragSplit >= 0) {
        float pos = tree.isVertical(dragSplit) ? lastMouseX : lastMouseY;
        tree.drag(dragSplit, pos - dragGrab);
        refreshLayout();
        applyCursor(tree.isVertical(dragSplit) ? (int)SHELL_CURSOR_SIZEWE : (int)SHELL_CURSOR_SIZENS);
        return;
    }
    int div = dividerAt(lastMouseX, lastMouseY);
    PanelView *hovered = div >= 0 ? nullptr : panelAt(lastMouseX, lastMouseY);
    updateHover(hovered, shiftDown, altDown);
    if (div >= 0) {
        applyCursor(tree.isVertical(div) ? (int)SHELL_CURSOR_SIZEWE : (int)SHELL_CURSOR_SIZENS);
    } else if (hovered != nullptr) {
        applyCursor(hovered->currentCursor());
        hovered->feedMotion(lastMouseX, lastMouseY, shiftDown, altDown);
    } else {
        applyCursor(-1);
    }
}

void ShellCanvas::feedButton(
    int button, int clicks, bool down, float x, float y, bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
    lastMouseX = x;
    lastMouseY = y;
    if (inputCaptured(lastMouseX, lastMouseY)) {
        if (button == 0) {
            leftDown = down;
        } else if (button == 1) {
            rightDown = down;
        } else if (button == 2) {
            middleDown = down;
        }
        return;
    }
    refreshLayout();
    if (button == 0 && down) {
        int div = dividerAt(lastMouseX, lastMouseY);
        if (div >= 0) {
            transferFocus(nullptr);
            if (clicks >= 2) {
                if (onSplitDoubleClick) {
                    onSplitDoubleClick(div);
                }
            } else {
                dragSplit = div;
                SizerLayout::Rect sr = tree.splitRect(div);
                float start = tree.isVertical(div) ? sr.x + tree.splitFirstPx(div)
                                                  : sr.y + tree.splitFirstPx(div);
                float pos = tree.isVertical(div) ? lastMouseX : lastMouseY;
                dragGrab = pos - start;
            }
            return;
        }
    }
    if (button == 0 && !down) {
        bool wasDragging = dragSplit >= 0;
        if (wasDragging && onSplitChanged) {
            onSplitChanged(dragSplit, tree.getFrac(dragSplit));
        }
        dragSplit = -1;
        if (wasDragging) {
            int div = dividerAt(lastMouseX, lastMouseY);
            PanelView *hovered = div >= 0 ? nullptr : panelAt(lastMouseX, lastMouseY);
            updateHover(hovered, shiftDown, altDown);
            if (div >= 0) {
                applyCursor(tree.isVertical(div) ? (int)SHELL_CURSOR_SIZEWE : (int)SHELL_CURSOR_SIZENS);
            } else if (hovered != nullptr) {
                applyCursor(hovered->currentCursor());
            } else {
                applyCursor(-1);
            }
        }
    }
    PanelView *target = panelAt(lastMouseX, lastMouseY);
    if (button == 0 && down) {
        leftDown = true;
        transferFocus(target);
        if (target != nullptr) {
            target->feedButtonDown(0, clicks >= 2 ? 2 : 1, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (button == 0) {
        leftDown = false;
        if (target != nullptr) {
            target->feedButtonUp(0, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (button == 1 && down) {
        rightDown = true;
        transferFocus(target);
        if (target != nullptr) {
            target->feedButtonDown(1, 1, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (button == 1) {
        rightDown = false;
        if (target != nullptr) {
            target->feedButtonUp(1, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (button == 2 && down) {
        middleDown = true;
        transferFocus(target);
        if (target != nullptr) {
            target->feedButtonDown(2, 1, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (button == 2) {
        middleDown = false;
        if (target != nullptr) {
            target->feedButtonUp(2, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    }
}

void ShellCanvas::feedWheel(float x, float y, float rotX, float rotY, bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
    lastMouseX = x;
    lastMouseY = y;
    lastMouseMoveS =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    toastText = HoverTip();
    if (inputCaptured(lastMouseX, lastMouseY)) {
        wheelX += rotX;
        wheelY += rotY;
        return;
    }
    int rotH = (int)std::round(rotX * 120.0f);
    int rotV = (int)std::round(rotY * 120.0f);
    PanelView *target = panelAt(lastMouseX, lastMouseY);
    if (rotH != 0) {
        if (target != nullptr) {
            target->feedWheel(0, rotH, shiftDown, altDown);
        }
        wheelX += rotX;
    }
    if (rotV != 0) {
        if (target != nullptr) {
            target->feedWheel(rotV, 0, shiftDown, altDown);
        }
        wheelY += rotY;
    }
}

void ShellCanvas::feedEnter() {
    SDL_Keymod mod = SDL_GetModState();
    shiftDown = (mod & (SDL_KMOD_LSHIFT | SDL_KMOD_RSHIFT)) != 0;
    altDown = (mod & (SDL_KMOD_LALT | SDL_KMOD_RALT)) != 0;
    mouseIn = true;
}

void ShellCanvas::feedLeave() {
    if (hoverPanel != nullptr) {
        hoverPanel->feedLeave();
        hoverPanel = nullptr;
    }
    dragSplit = -1;
    leftDown = false;
    rightDown = false;
    middleDown = false;
    mouseIn = false;
    lastMouseX = -1.0f;
    lastMouseY = -1.0f;
    applyCursor(-1);
    clearToast();
}

void ShellCanvas::showToast(const HoverTip &tip) {
    if (tip.empty()) {
        return;
    }
    if (!GetCubicSDR().getConfig()->getShowTips()) {
        return;
    }
    if (tip == toastText) {
        toastPending = HoverTip();
        return;
    }
    toastPending = tip;
}

void ShellCanvas::clearToast() {
    toastText = HoverTip();
    toastPending = HoverTip();
    toastFiredTip = HoverTip();
    toastShownS = 0.0;
}

void ShellCanvas::drawToast(float ww, float wh, double nowS) {
    if (!toastPending.empty() && nowS - lastMouseMoveS >= 0.5) {
        if (!leftDown && !rightDown && !middleDown
            && (toastFiredTip.empty() || toastPending != toastFiredTip)) {
            toastText = toastPending;
            toastShownS = nowS;
            toastFiredTip = toastPending;
        }
        toastPending = HoverTip();
    }
    if (toastText.empty()) {
        return;
    }
    if (!GetCubicSDR().getConfig()->getShowTips()) {
        return;
    }
    float alpha = (float)((nowS - toastShownS) / 0.25);
    if (alpha > 1.0f) {
        alpha = 1.0f;
    }
    const char *footer = "You can turn these popups off under Settings > Show Hover Tips.";
    bool haveTitle = !toastText.title.empty();
    bool haveBody = !toastText.body.empty();
    bool haveRows = !toastText.rows.empty();
    ImGui::PushFont(imguiSansFont(), 18.0f);
    ImVec2 titleSize = haveTitle ? ImGui::CalcTextSize(toastText.title.c_str()) : ImVec2(0.0f, 0.0f);
    ImGui::PopFont();
    ImGui::PushFont(imguiSansFont(), 16.0f);
    ImVec2 bodySize = haveBody ? ImGui::CalcTextSize(toastText.body.c_str()) : ImVec2(0.0f, 0.0f);
    ImGui::PopFont();
    ImGui::PushFont(imguiSansFont(), 13.0f);
    ImVec2 footerSize = ImGui::CalcTextSize(footer);
    ImGui::PopFont();
    float padX = 14.0f;
    float padY = 10.0f;
    float keysColW = 0.0f;
    if (haveRows) {
        ImGui::PushFont(imguiSansFont(), 15.0f);
        for (const HoverTipRow &row : toastText.rows) {
            ImVec2 ks = ImGui::CalcTextSize(row.keys.c_str());
            if (ks.x > keysColW) {
                keysColW = ks.x;
            }
        }
        ImGui::PopFont();
        if (keysColW > 200.0f) {
            keysColW = 200.0f;
        }
    }
    const float rowGapX = 12.0f;
    float contentMax = footerSize.x;
    if (titleSize.x > contentMax) {
        contentMax = titleSize.x;
    }
    if (bodySize.x > contentMax) {
        contentMax = bodySize.x;
    }
    if (haveRows && keysColW + rowGapX + 160.0f > contentMax) {
        contentMax = keysColW + rowGapX + 160.0f;
    }
    float boxW = contentMax + padX * 2.0f;
    const float maxBoxW = 560.0f;
    if (boxW > maxBoxW) {
        boxW = maxBoxW;
    }
    float contentW = boxW - padX * 2.0f;
    ImGui::PushFont(imguiSansFont(), 18.0f);
    float titleH = haveTitle ? ImGui::CalcTextSize(toastText.title.c_str(), nullptr, false, contentW).y : 0.0f;
    ImGui::PopFont();
    ImGui::PushFont(imguiSansFont(), 16.0f);
    float bodyH = haveBody ? ImGui::CalcTextSize(toastText.body.c_str(), nullptr, false, contentW).y : 0.0f;
    ImGui::PopFont();
    ImGui::PushFont(imguiSansFont(), 13.0f);
    float footerH = ImGui::CalcTextSize(footer, nullptr, false, contentW).y;
    ImGui::PopFont();
    float rowsH = 0.0f;
    const float rowGapY = 2.0f;
    std::vector<float> rowH;
    if (haveRows) {
        ImGui::PushFont(imguiSansFont(), 15.0f);
        float actionW = contentW - keysColW - rowGapX;
        if (actionW < 40.0f) {
            actionW = 40.0f;
        }
        for (size_t i = 0; i < toastText.rows.size(); i++) {
            const HoverTipRow &row = toastText.rows[i];
            float kh = ImGui::CalcTextSize(row.keys.c_str()).y;
            float ah = ImGui::CalcTextSize(row.action.c_str(), nullptr, false, actionW).y;
            float rh = kh > ah ? kh : ah;
            rowH.push_back(rh);
            rowsH += rh;
            if (i + 1 < toastText.rows.size()) {
                rowsH += rowGapY;
            }
        }
        ImGui::PopFont();
    }
    float spacingY = ImGui::GetStyle().ItemSpacing.y;
    float boxH = padY * 2.0f + 6.0f + footerH;
    if (haveTitle) {
        boxH += titleH + spacingY;
    }
    if (haveBody) {
        boxH += bodyH + spacingY;
    }
    if (haveRows) {
        boxH += rowsH + spacingY;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(18, 18, 26, 205));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 48));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(240, 240, 245, 255));
    ImGui::SetNextWindowPos(ImVec2(ww * 0.5f, wh - kStatusStripH - 10.0f), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowSize(ImVec2(boxW, boxH), ImGuiCond_Always);
    bool begun = ImGui::Begin("##hovertip", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
            | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs
            | ImGuiWindowFlags_NoFocusOnAppearing);
    if (begun) {
        if (haveTitle) {
            ImGui::PushFont(imguiSansFont(), 18.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 255, 255));
            ImGui::TextWrapped("%s", toastText.title.c_str());
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::Spacing();
        }
        if (haveBody) {
            ImGui::PushFont(imguiSansFont(), 16.0f);
            ImGui::TextWrapped("%s", toastText.body.c_str());
            ImGui::PopFont();
            ImGui::Spacing();
        }
        if (haveRows) {
            float baseX = ImGui::GetCursorPosX();
            float y = ImGui::GetCursorPosY();
            ImGui::PushFont(imguiSansFont(), 15.0f);
            for (size_t i = 0; i < toastText.rows.size(); i++) {
                const HoverTipRow &row = toastText.rows[i];
                ImVec2 ks = ImGui::CalcTextSize(row.keys.c_str());
                ImGui::SetCursorPos(ImVec2(baseX + keysColW - ks.x, y));
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 214, 140, 255));
                ImGui::TextUnformatted(row.keys.c_str());
                ImGui::PopStyleColor();
                ImGui::SetCursorPos(ImVec2(baseX + keysColW + rowGapX, y));
                ImGui::PushTextWrapPos(baseX + contentW);
                ImGui::TextUnformatted(row.action.c_str());
                ImGui::PopTextWrapPos();
                y += rowH[i];
                if (i + 1 < toastText.rows.size()) {
                    y += rowGapY;
                }
            }
            ImGui::PopFont();
            ImGui::SetCursorPosY(y);
            ImGui::Spacing();
        }
        ImGui::PushFont(imguiSansFont(), 13.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(150, 150, 160, 255));
        ImGui::TextWrapped("%s", footer);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(4);
}

void ShellCanvas::feedFocus(bool focused) {
    if (!focused) {
        for (auto &kv : panels) {
            if (kv.second != nullptr) {
                kv.second->feedFocus(false);
            }
        }
    }
}

bool ShellCanvas::ensureBackend() {
    if (backendHeld) {
        return true;
    }
    void *nwh = nullptr;
    void *ndt = nullptr;
    if (!bgfxNativeHandles(window, nwh, ndt)) {
        return false;
    }
    int pw = 0;
    int ph = 0;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    if (pw <= 0 || ph <= 0) {
        return false;
    }
    if (!bgfxBackendAcquire(nwh, ndt, pw, ph, isMainWindow)) {
        return false;
    }
    backendHeld = true;
    return true;
}

void ShellCanvas::refreshLayout() {
    SizerLayout::Rect container{0.0f, kMenuStripH, (float)clientW, (float)clientH - kMenuStripH - kStatusStripH};
    rects = tree.layout(container);
    for (auto &kv : rects) {
        SizerLayout::Rect &r = kv.second;
        float x1 = r.x + r.w;
        float y1 = r.y + r.h;
        r.x = std::round(r.x);
        r.y = std::round(r.y);
        r.w = std::round(x1) - r.x;
        r.h = std::round(y1) - r.y;
    }
}

int ShellCanvas::dividerAt(float x, float y) const {
    for (size_t i = 0; i < splitIds.size(); i++) {
        if (!tree.splitActive(splitIds[i]) || tree.isFixed(splitIds[i])) {
            continue;
        }
        SizerLayout::Rect sr = tree.splitRect(splitIds[i]);
        if (sr.w <= 0.0f || sr.h <= 0.0f) {
            continue;
        }
        float firstPx = tree.splitFirstPx(splitIds[i]);
        if (tree.isVertical(splitIds[i])) {
            float dpos = sr.x + firstPx + 0.5f;
            if (std::fabs(x - dpos) <= 4.0f && y >= sr.y && y < sr.y + sr.h) {
                return splitIds[i];
            }
        } else {
            float dpos = sr.y + firstPx + 0.5f;
            if (std::fabs(y - dpos) <= 4.0f && x >= sr.x && x < sr.x + sr.w) {
                return splitIds[i];
            }
        }
    }
    return -1;
}

void ShellCanvas::updateHover(PanelView *hovered, bool shift, bool alt) {
    if (hovered == hoverPanel) {
        return;
    }
    if (hoverPanel != nullptr) {
        hoverPanel->feedLeave();
    }
    hoverPanel = hovered;
    toastText = HoverTip();
    toastPending = HoverTip();
    toastFiredTip = HoverTip();
    if (hoverPanel != nullptr) {
        hoverPanel->feedEnter(shift, alt);
    }
}

LogoPanel::LogoPanel(const std::string &path, const std::string &bgHex)
    : PanelView(), imagePath(path), bgColor(IM_COL32(0, 0, 0, 255)) {
    if (bgHex.size() == 6) {
        unsigned long rgb = std::strtoul(bgHex.c_str(), nullptr, 16);
        bgColor = IM_COL32(
            (int)((rgb >> 16) & 0xFF), (int)((rgb >> 8) & 0xFF), (int)(rgb & 0xFF), 255);
    }
}

LogoPanel::~LogoPanel() {
    if (bgfx::isValid(tex)) {
        bgfx::destroy(tex);
        tex = BGFX_INVALID_HANDLE;
    }
}

bool LogoPanel::valid() const {
    return bgfx::isValid(tex) || !attempted;
}

void LogoPanel::drawView(const BgfxEdges & /*edges*/, float /*mx*/, float /*my*/) {
    ImVec2 origin;
    ImVec2 wsize;
    ImDrawList *dl = nullptr;
    beginPanelView("Logo", origin, wsize, dl);
    dl->AddRectFilled(origin, ImVec2(origin.x + wsize.x, origin.y + wsize.y), bgColor);
    if (!attempted && bgfxBackendIsReady() && !imagePath.empty()) {
        attempted = true;
        std::vector<uint8_t> rgba;
        unsigned w = 0;
        unsigned h = 0;
        if (lodepng::decode(rgba, w, h, imagePath) == 0 && w > 0 && h > 0) {
            imgW = (int)w;
            imgH = (int)h;
            tex = bgfx::createTexture2D(
                (uint16_t)imgW, (uint16_t)imgH, false, 1, bgfx::TextureFormat::RGBA8, 0,
                bgfx::copy(rgba.data(), (uint32_t)rgba.size()));
        }
    }
    if (bgfx::isValid(tex) && imgW > 0 && imgH > 0 && wsize.x > 0.0f && wsize.y > 0.0f) {
        float scale = std::min(wsize.x / (float)imgW, wsize.y / (float)imgH);
        float dw = (float)imgW * scale;
        float dh = (float)imgH * scale;
        ImVec2 minPt(origin.x + (wsize.x - dw) * 0.5f, origin.y + (wsize.y - dh) * 0.5f);
        dl->AddImage(imguiTextureId(tex), minPt, ImVec2(minPt.x + dw, minPt.y + dh));
    }
    endPanelView();
}
