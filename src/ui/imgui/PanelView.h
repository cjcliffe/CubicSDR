// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <imgui.h>

#include <cfloat>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

struct KeyEvent;

struct HoverTipRow {
    std::string keys;
    std::string action;
    bool operator==(const HoverTipRow &o) const {
        return keys == o.keys && action == o.action;
    }
    bool operator!=(const HoverTipRow &o) const {
        return !(*this == o);
    }
};

struct HoverTip {
    std::string title;
    std::string body;
    std::vector<HoverTipRow> rows;
    bool empty() const {
        return title.empty() && body.empty() && rows.empty();
    }
    bool operator==(const HoverTip &o) const {
        return title == o.title && body == o.body && rows == o.rows;
    }
    bool operator!=(const HoverTip &o) const {
        return !(*this == o);
    }
};

enum class EditKey { Delete, Enter, Escape };

enum ShellCursor : int {
    SHELL_CURSOR_ARROW = 0,
    SHELL_CURSOR_CROSS,
    SHELL_CURSOR_HAND,
    SHELL_CURSOR_IBEAM,
    SHELL_CURSOR_SIZENS,
    SHELL_CURSOR_SIZEWE,
    SHELL_CURSOR_SIZING
};

struct BgfxEdges {
    bool leftPressed = false;
    int leftClicks = 0;
    bool leftReleased = false;
    bool rightPressed = false;
    bool rightReleased = false;
    bool middlePressed = false;
    bool middleReleased = false;
    int wheelRotV = 0;
    int wheelRotH = 0;
    bool mouseLeft = false;
    EditKey keys[8] = {};
    int numKeys = 0;
};

struct ViewSize {
    int x = 0;
    int y = 0;
};

class PanelView {
public:
    PanelView();
    virtual ~PanelView();

    virtual void frameUpdate();
    void renderView();
    void renderView(const BgfxEdges &edges);

    virtual bool isMouseInView() const;
    virtual bool isShiftDown() const;
    virtual bool isAltDown() const;
    virtual bool hasFocus() const;
    void setFocused(bool focused);

    virtual float mouseX() const;
    virtual float mouseY() const;
    virtual bool isLeftDown() const;
    virtual bool isRightDown() const;
    virtual bool isMiddleDown() const;

    virtual void queueKey(EditKey key);
    virtual void syncModifiers(bool shift, bool alt);
    void setModifiers(bool shift, bool alt);

    ViewSize viewSize() const;
    ImVec2 viewOrigin() const;
    void beginPanelView(const char *name, ImVec2 &origin, ImVec2 &wsize, ImDrawList* &dl,
        ImGuiWindowFlags extra = ImGuiWindowFlags_None);
    void endPanelView();
    float contentScale() const;
    void setViewRect(float x, float y, float w, float h, float scale);
    void requestCursor(int cursorId);
    int currentCursor() const;
    void requestFocus();
    void setHelpTip(HoverTip tip);
    void showHelpTip(const HoverTip &tip);
    void showHelpTip(const std::string &tip);
    void deferAction(std::function<void()> action);
    virtual void commitEditors();

    virtual void feedMotion(float x, float y, bool shift, bool alt);
    virtual void feedButtonDown(int button, int clicks, float x, float y, bool shift, bool alt);
    virtual void feedButtonUp(int button, float x, float y, bool shift, bool alt);
    virtual void feedWheel(int rotV, int rotH, bool shift, bool alt);
    virtual void feedEnter(bool shift, bool alt);
    virtual void feedLeave();
    virtual void feedFocus(bool focused);
    virtual void OnKeyDown(KeyEvent &event);
    virtual void OnKeyUp(KeyEvent &event);

    virtual BgfxEdges takeEdges();

    std::function<void(int)> onCursorRequest;
    std::function<void()> onFocusRequest;
    std::function<void(const HoverTip &)> onToast;
    std::function<void(std::function<void()>)> onDeferAction;

protected:
    virtual void drawView(const BgfxEdges &edges, float mx, float my) = 0;
    virtual void onEnterView();
    virtual void onLeaveView();

    HoverTip helpTip;

private:
    BgfxEdges pending;
    float lastMouseX;
    float lastMouseY;
    bool mouseInView;
    bool leftDown;
    bool rightDown;
    bool middleDown;
    bool shiftDown;
    bool altDown;
    bool focused;
    float originX;
    float originY;
    float sizeW;
    float sizeH;
    float scaleFactor;
    int lastCursor = -1;
};

inline PanelView::PanelView()
    : lastMouseX(-1.0f), lastMouseY(-1.0f), mouseInView(false), leftDown(false), rightDown(false),
      middleDown(false), shiftDown(false), altDown(false), focused(false), originX(0.0f),
      originY(0.0f), sizeW(0.0f), sizeH(0.0f), scaleFactor(1.0f) {
}

inline PanelView::~PanelView() = default;

inline void PanelView::frameUpdate() {
}

inline void PanelView::renderView() {
    BgfxEdges edges = takeEdges();
    drawView(edges, lastMouseX, lastMouseY);
}

inline void PanelView::renderView(const BgfxEdges &edges) {
    drawView(edges, lastMouseX, lastMouseY);
}

inline bool PanelView::isMouseInView() const {
    return mouseInView;
}

inline bool PanelView::isShiftDown() const {
    return shiftDown;
}

inline bool PanelView::isAltDown() const {
    return altDown;
}

inline bool PanelView::hasFocus() const {
    return focused;
}

inline void PanelView::setFocused(bool focusedIn) {
    focused = focusedIn;
}

inline float PanelView::mouseX() const {
    return lastMouseX;
}

inline float PanelView::mouseY() const {
    return lastMouseY;
}

inline bool PanelView::isLeftDown() const {
    return leftDown;
}

inline bool PanelView::isRightDown() const {
    return rightDown;
}

inline bool PanelView::isMiddleDown() const {
    return middleDown;
}

inline void PanelView::queueKey(EditKey key) {
    if (pending.numKeys < 8) {
        pending.keys[pending.numKeys++] = key;
    }
}

inline void PanelView::syncModifiers(bool shift, bool alt) {
    shiftDown = shiftDown && shift;
    altDown = altDown && alt;
}

inline void PanelView::setModifiers(bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
}

inline ViewSize PanelView::viewSize() const {
    return ViewSize{(int)sizeW, (int)sizeH};
}

inline ImVec2 PanelView::viewOrigin() const {
    return ImVec2(originX, originY);
}

inline void PanelView::beginPanelView(const char *name, ImVec2 &origin, ImVec2 &wsize,
    ImDrawList* &dl, ImGuiWindowFlags extra) {
    ViewSize size = viewSize();
    ImGui::SetNextWindowPos(viewOrigin(), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)size.x, (float)size.y), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
    ImGui::Begin(name, nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus
            | extra);
    origin = ImGui::GetWindowPos();
    wsize = ImGui::GetWindowSize();
    dl = ImGui::GetWindowDrawList();
}

inline void PanelView::endPanelView() {
    ImGui::End();
    ImGui::PopStyleVar(2);
}

inline void PanelView::setViewRect(float x, float y, float w, float h, float scale) {
    originX = x;
    originY = y;
    sizeW = w;
    sizeH = h;
    scaleFactor = scale;
}

inline float PanelView::contentScale() const {
    return scaleFactor;
}

inline void PanelView::requestCursor(int cursorId) {
    lastCursor = cursorId;
    if (onCursorRequest) {
        onCursorRequest(cursorId);
    }
}

inline int PanelView::currentCursor() const {
    return lastCursor;
}

inline void PanelView::showHelpTip(const HoverTip &tip) {
    if (!tip.empty() && onToast) {
        onToast(tip);
    }
}

inline void PanelView::showHelpTip(const std::string &tip) {
    HoverTip wrapped;
    wrapped.body = tip;
    showHelpTip(wrapped);
}

inline void PanelView::requestFocus() {
    if (onFocusRequest) {
        onFocusRequest();
    }
}

inline void PanelView::deferAction(std::function<void()> action) {
    if (onDeferAction) {
        onDeferAction(action);
    }
}

inline void PanelView::commitEditors() {
}

inline void PanelView::feedMotion(float x, float y, bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
    lastMouseX = x;
    lastMouseY = y;
    mouseInView = true;
}

inline void PanelView::feedButtonDown(int button, int clicks, float x, float y, bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
    lastMouseX = x;
    lastMouseY = y;
    if (button == 0) {
        leftDown = true;
        pending.leftPressed = true;
        pending.leftClicks = clicks;
    } else if (button == 1) {
        rightDown = true;
        pending.rightPressed = true;
    } else if (button == 2) {
        middleDown = true;
        pending.middlePressed = true;
    }
}

inline void PanelView::feedButtonUp(int button, float x, float y, bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
    lastMouseX = x;
    lastMouseY = y;
    if (button == 0) {
        leftDown = false;
        pending.leftReleased = true;
    } else if (button == 1) {
        rightDown = false;
        pending.rightReleased = true;
    } else if (button == 2) {
        middleDown = false;
        pending.middleReleased = true;
    }
}

inline void PanelView::feedWheel(int rotV, int rotH, bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
    pending.wheelRotV += rotV;
    pending.wheelRotH += rotH;
}

inline void PanelView::feedEnter(bool shift, bool alt) {
    shiftDown = shift;
    altDown = alt;
    mouseInView = true;
    onEnterView();
}

inline void PanelView::feedLeave() {
    pending.mouseLeft = true;
    shiftDown = false;
    altDown = false;
    leftDown = false;
    rightDown = false;
    middleDown = false;
    mouseInView = false;
    lastMouseX = -FLT_MAX;
    lastMouseY = -FLT_MAX;
    onLeaveView();
}

inline void PanelView::feedFocus(bool focusedIn) {
    setFocused(focusedIn);
}

inline void PanelView::OnKeyDown(KeyEvent &) {
}

inline void PanelView::OnKeyUp(KeyEvent &) {
}

inline BgfxEdges PanelView::takeEdges() {
    BgfxEdges edges = pending;
    pending = BgfxEdges();
    return edges;
}

inline void PanelView::setHelpTip(HoverTip tip) {
    helpTip = tip;
}

inline void PanelView::onEnterView() {
    if (!helpTip.empty()) {
        showHelpTip(helpTip);
    }
}

inline void PanelView::onLeaveView() {
}
