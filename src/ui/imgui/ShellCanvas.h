// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include "ui/imgui/KeyEvent.h"
#include "ui/imgui/PanelView.h"
#include "ui/imgui/imgui_bgfx.h"

#include "SizerLayout.h"

#include <SDL3/SDL.h>
#include <bgfx/bgfx.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class ShellCanvas {
public:
    explicit ShellCanvas(SDL_Window *window);
    ~ShellCanvas();

    SizerLayout::Layout &layout();
    void attachPanel(int panelId, PanelView *panel);
    void trackSplit(int id);
    PanelView *panelAt(float x, float y);
    bool panelContainsScreen(int panelId, float screenX, float screenY);
    void tick();
    void render();
    void onResize(int w, int h);
    void suppressCursor(bool suppressed);
    void updatePanels();
    void setVsync(bool enabled);
    void feedMotion(float x, float y, bool shift, bool alt);
    void feedButton(int button, int clicks, bool down, float x, float y, bool shift, bool alt);
    void feedWheel(float x, float y, float rotX, float rotY, bool shift, bool alt);
    void feedEnter();
    void feedLeave();
    void feedFocus(bool focused);
    void feedBackendKey(const KeyEvent &event, bool down);
    void feedBackendText(const char *utf8);
    void broadcastModifiers(bool shift, bool alt);
    void showToast(const HoverTip &tip);
    void clearToast();

    std::function<void(int, float)> onSplitChanged;
    std::function<void(int)> onSplitDoubleClick;

private:
    struct Size {
        int x = -1;
        int y = -1;
        bool operator==(const Size &o) const {
            return x == o.x && y == o.y;
        }
        bool operator!=(const Size &o) const {
            return !(*this == o);
        }
    };

    bool ensureBackend();
    void syncSwapChain();
    void refreshLayout();
    int dividerAt(float x, float y) const;
    void updateHover(PanelView *hovered, bool shift, bool alt);
    void drawToast(float ww, float wh, double nowS);

    SizerLayout::Layout tree;
    std::map<int, std::unique_ptr<PanelView>> panels;
    std::map<int, SizerLayout::Rect> rects;
    std::vector<int> splitIds;

    bgfx::ViewId viewId;
    bgfx::FrameBufferHandle fb;
    bool isMainWindow;
    bool backendHeld;

    SDL_Window *window = nullptr;
    SDL_Cursor *cursors[7] = {};
    int clientW = 0;
    int clientH = 0;

    float wheelX;
    float wheelY;
    double lastPaintS;
    Size lastSize;

    float lastMouseX;
    float lastMouseY;
    bool mouseIn;
    bool leftDown;
    bool rightDown;
    bool middleDown;
    bool shiftDown;
    bool altDown;
    PanelView *hoverPanel;
    int dragSplit;
    float dragGrab;
    int appliedCursor;
    bool cursorSuppressed = false;
    bool vsyncEnabled = true;
    std::vector<std::function<void()>> deferred;

    HoverTip toastText;
    HoverTip toastPending;
    HoverTip toastFiredTip;
    double toastShownS = 0.0;
    double lastMouseMoveS = 0.0;

    ImguiKeyPress dialogKeys[16];
    int numDialogKeys;
    char dialogText[64];
    bool dialogCtrl;
    bool dialogShift;
    bool dialogAlt;
    void queueDialogKey(ImGuiKey key, bool down);
    bool inputCaptured(float x, float y);

    void transferFocus(PanelView *target);
    void drainActions();
    void applyCursor(int cursorId);
    void applySwapChain(const Size &size);
};

class LogoPanel : public PanelView {
public:
    LogoPanel(const std::string &path, const std::string &bgHex);
    ~LogoPanel() override;

    bool valid() const;

private:
    void drawView(const BgfxEdges &edges, float mx, float my) override;

    std::string imagePath;
    uint32_t bgColor;
    bgfx::TextureHandle tex = BGFX_INVALID_HANDLE;
    int imgW = 0;
    int imgH = 0;
    bool attempted = false;
};
