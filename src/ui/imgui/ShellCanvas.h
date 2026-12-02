// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include "ui/imgui/KeyEvent.h"
#include "ui/imgui/PanelView.h"
#include "ui/imgui/imgui_bgfx.h"

#include "SizerLayout.h"
#include "wx/event.h"
#include "wx/window.h"

#include <bgfx/bgfx.h>

#include <functional>
#include <map>
#include <vector>

class ShellCanvas : public wxWindow {
public:
    explicit ShellCanvas(wxWindow *parent);
    ~ShellCanvas() override;

    SizerLayout::Layout &layout();
    void attachPanel(int panelId, PanelView *panel);
    void trackSplit(int id);
    PanelView *panelAt(float x, float y);
    bool panelContainsScreen(int panelId, const wxPoint &screenPt);
    void tick();
    void feedDialogKey(const KeyEvent &event, bool down);
    void feedDialogText(const char *utf8);

    std::function<void(int, float)> onSplitChanged;
    std::function<void(int)> onSplitDoubleClick;

private:
    void OnPaint(wxPaintEvent &event);
    void OnSize(wxSizeEvent &event);
    void OnMotion(wxMouseEvent &event);
    void OnButton(wxMouseEvent &event);
    void OnWheel(wxMouseEvent &event);
    void OnEnter(wxMouseEvent &event);
    void OnLeave(wxMouseEvent &event);
    void OnFocusSet(wxFocusEvent &event);
    void OnFocusKill(wxFocusEvent &event);

    bool ensureBackend();
    void refreshLayout();
    int dividerAt(float x, float y) const;
    void updateHover(PanelView *hovered, bool shift, bool alt);

    SizerLayout::Layout tree;
    std::map<int, PanelView *> panels;
    std::map<int, SizerLayout::Rect> rects;
    std::vector<int> splitIds;

    bgfx::ViewId viewId;
    bgfx::FrameBufferHandle fb;
    bool isMainWindow;
    bool backendHeld;

    float wheelX;
    float wheelY;
    double lastPaintS;
    wxSize lastSize;
    wxSize lastPaintSize;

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
    std::vector<std::function<void()>> deferred;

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
