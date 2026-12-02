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
#include "wx/clipbrd.h"
#include "wx/cursor.h"
#include "wx/dcclient.h"
#include "wx/image.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::string g_dialogClipboardText;

const char *dialogClipboardGet(void * /*userData*/) {
    if (wxTheClipboard->Open()) {
        if (wxTheClipboard->IsSupported(wxDF_TEXT)) {
            wxTextDataObject data;
            wxTheClipboard->GetData(data);
            g_dialogClipboardText = data.GetText().ToStdString();
        }
        wxTheClipboard->Close();
    }
    return g_dialogClipboardText.c_str();
}

void dialogClipboardSet(void * /*userData*/, const char *text) {
    if (text == nullptr) {
        return;
    }
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(text)));
        wxTheClipboard->Close();
    }
}

ImGuiKey mapDialogKey(int code) {
    switch (code) {
    case WXK_LEFT:
    case WXK_NUMPAD_LEFT:
        return ImGuiKey_LeftArrow;
    case WXK_RIGHT:
    case WXK_NUMPAD_RIGHT:
        return ImGuiKey_RightArrow;
    case WXK_UP:
    case WXK_NUMPAD_UP:
        return ImGuiKey_UpArrow;
    case WXK_DOWN:
    case WXK_NUMPAD_DOWN:
        return ImGuiKey_DownArrow;
    case WXK_HOME:
    case WXK_NUMPAD_HOME:
        return ImGuiKey_Home;
    case WXK_END:
    case WXK_NUMPAD_END:
        return ImGuiKey_End;
    case WXK_PAGEUP:
    case WXK_NUMPAD_PAGEUP:
        return ImGuiKey_PageUp;
    case WXK_PAGEDOWN:
    case WXK_NUMPAD_PAGEDOWN:
        return ImGuiKey_PageDown;
    case WXK_INSERT:
    case WXK_NUMPAD_INSERT:
        return ImGuiKey_Insert;
    case WXK_DELETE:
    case WXK_NUMPAD_DELETE:
        return ImGuiKey_Delete;
    case WXK_BACK:
        return ImGuiKey_Backspace;
    case WXK_TAB:
        return ImGuiKey_Tab;
    case WXK_RETURN:
    case WXK_NUMPAD_ENTER:
        return ImGuiKey_Enter;
    case WXK_ESCAPE:
        return ImGuiKey_Escape;
    case WXK_SPACE:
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
    if (code >= WXK_NUMPAD0 && code <= WXK_NUMPAD9) {
        return (ImGuiKey)(ImGuiKey_Keypad0 + code - WXK_NUMPAD0);
    }
    return ImGuiKey_None;
}

} // namespace

ShellCanvas::ShellCanvas(wxWindow *parent)
    : wxWindow(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxWANTS_CHARS | wxBORDER_NONE),
      viewId(bgfxBackendNextView()), fb(BGFX_INVALID_HANDLE), isMainWindow(false), backendHeld(false),
      wheelX(0.0f), wheelY(0.0f), lastPaintS(0.0), lastSize(-1, -1), lastPaintSize(-1, -1),
      lastMouseX(-1.0f),
      lastMouseY(-1.0f), mouseIn(false), leftDown(false), rightDown(false), middleDown(false),
      shiftDown(false), altDown(false), hoverPanel(nullptr), dragSplit(-1), dragGrab(0.0f),
      appliedCursor(wxCURSOR_ARROW), numDialogKeys(0), dialogCtrl(false), dialogShift(false),
      dialogAlt(false) {
    dialogText[0] = '\0';
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    Bind(wxEVT_PAINT, &ShellCanvas::OnPaint, this);
    Bind(wxEVT_SIZE, &ShellCanvas::OnSize, this);
    Bind(wxEVT_MOTION, &ShellCanvas::OnMotion, this);
    Bind(wxEVT_LEFT_DOWN, &ShellCanvas::OnButton, this);
    Bind(wxEVT_LEFT_UP, &ShellCanvas::OnButton, this);
    Bind(wxEVT_LEFT_DCLICK, &ShellCanvas::OnButton, this);
    Bind(wxEVT_RIGHT_DOWN, &ShellCanvas::OnButton, this);
    Bind(wxEVT_RIGHT_UP, &ShellCanvas::OnButton, this);
    Bind(wxEVT_MIDDLE_DOWN, &ShellCanvas::OnButton, this);
    Bind(wxEVT_MIDDLE_UP, &ShellCanvas::OnButton, this);
    Bind(wxEVT_MOUSEWHEEL, &ShellCanvas::OnWheel, this);
    Bind(wxEVT_ENTER_WINDOW, &ShellCanvas::OnEnter, this);
    Bind(wxEVT_LEAVE_WINDOW, &ShellCanvas::OnLeave, this);
    Bind(wxEVT_SET_FOCUS, &ShellCanvas::OnFocusSet, this);
    Bind(wxEVT_KILL_FOCUS, &ShellCanvas::OnFocusKill, this);
    imguiSetClipboardFns(dialogClipboardGet, dialogClipboardSet, nullptr);
}

ShellCanvas::~ShellCanvas() {
    for (auto &kv : panels) {
        delete kv.second;
    }
    panels.clear();
    if (bgfx::isValid(fb)) {
        bgfx::destroy(fb);
        fb = BGFX_INVALID_HANDLE;
    }
    if (backendHeld) {
        bgfxBackendRelease();
        backendHeld = false;
    }
}

SizerLayout::Layout &ShellCanvas::layout() {
    return tree;
}

void ShellCanvas::attachPanel(int panelId, PanelView *panel) {
    auto it = panels.find(panelId);
    if (it != panels.end()) {
        delete it->second;
    }
    panels[panelId] = panel;
    if (panel != nullptr) {
        panel->onRefreshRequest = [this]() { Refresh(); };
        panel->onCursorRequest = [this, panel](int cursorId) {
            if (panel == hoverPanel && dragSplit < 0 && dividerAt(lastMouseX, lastMouseY) < 0) {
                applyCursor(cursorId);
            }
        };
        panel->onFocusRequest = [panel]() { panel->setFocused(true); };
        panel->onHelpTip = [this](const std::string &tip) {
            wxGetApp().getAppFrame()->setStatusText(this, tip);
        };
        panel->onDeferAction = [this](std::function<void()> action) { deferred.push_back(action); };
    }
    Refresh();
}

void ShellCanvas::queueDialogKey(ImGuiKey key, bool down) {
    if (key == ImGuiKey_None || numDialogKeys >= 16) {
        return;
    }
    dialogKeys[numDialogKeys].key = key;
    dialogKeys[numDialogKeys].down = down;
    numDialogKeys++;
}

void ShellCanvas::feedDialogKey(const wxKeyEvent &event, bool down) {
    bool ctrl = event.ControlDown();
    bool shift = event.ShiftDown();
    bool alt = event.AltDown();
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
    queueDialogKey(mapDialogKey(event.GetKeyCode()), down);
    Refresh();
}

void ShellCanvas::feedDialogText(const char *utf8) {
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
    Refresh();
}

bool ShellCanvas::inputCaptured(float x, float y) {
    if (anyOverlayOpen() || menuState().dropdownOpen) {
        return true;
    }
#if ENABLE_DIGITAL_LAB
    return digitalConsoleHit(x, y);
#else
    return false;
#endif
}

void ShellCanvas::transferFocus(PanelView *target) {
    for (auto &kv : panels) {
        if (kv.second != nullptr && kv.second != target && kv.second->hasFocus()) {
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

void ShellCanvas::applyCursor(int cursorId) {
    int id = cursorId < 0 ? (int)wxCURSOR_ARROW : cursorId;
    if (id == appliedCursor) {
        return;
    }
    appliedCursor = id;
    SetCursor(wxCursor(static_cast<wxStockCursor>(id)));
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
            return kv.second;
        }
    }
    return nullptr;
}

bool ShellCanvas::panelContainsScreen(int panelId, const wxPoint &screenPt) {
    refreshLayout();
    auto it = rects.find(panelId);
    if (it == rects.end()) {
        return false;
    }
    const SizerLayout::Rect &r = it->second;
    wxPoint origin = ClientToScreen(wxPoint(0, 0));
    wxRect rect(origin.x + (int)r.x, origin.y + (int)r.y, (int)r.w, (int)r.h);
    return rect.Contains(screenPt);
}

void ShellCanvas::tick() {
    for (auto &kv : panels) {
        if (kv.second != nullptr) {
            kv.second->frameUpdate();
        }
    }
    drainActions();
    serviceDeviceDialog();
    Refresh();
}

void ShellCanvas::OnPaint(wxPaintEvent &WXUNUSED(event)) {
    wxPaintDC dc(this);
    if (!ensureBackend()) {
        const RGBA4f &bg = ThemeMgr::mgr.currentTheme->generalBackground;
        dc.SetBackground(wxBrush(wxColour(clampByte(bg.r), clampByte(bg.g), clampByte(bg.b))));
        dc.Clear();
        return;
    }
    wxSize size = GetClientSize();
    if (size.x <= 0 || size.y <= 0) {
        return;
    }
    double nowS = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    double minInterval =
        (double)wxGetApp().getAppFrame()->getFrameIntervalMs() / 1000.0;
    if (size == lastPaintSize && nowS - lastPaintS < minInterval) {
        return;
    }
    lastPaintSize = size;
    if (!isMainWindow) {
        if (!bgfx::isValid(fb)) {
            void *nwh = nullptr;
            void *ndt = nullptr;
            if (!bgfxNativeHandles(this, nwh, ndt)) {
                return;
            }
            double scale = GetContentScaleFactor();
            fb = bgfxBackendSwapchain(nwh, ndt, (int)(size.x * scale), (int)(size.y * scale));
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
    imguiBeginFrame(in, size.x, size.y, dt, (float)GetContentScaleFactor());
    for (auto &kv : panels) {
        if (kv.second == nullptr) {
            continue;
        }
        auto it = rects.find(kv.first);
        if (it == rects.end()) {
            continue;
        }
        const SizerLayout::Rect &r = it->second;
        kv.second->setViewRect(r.x, r.y, r.w, r.h, (float)GetContentScaleFactor());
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
    drawMenuStrip(0.0f, 0.0f, (float)size.x, kMenuStripH,
        [this](std::function<void()> action) { deferred.push_back(action); });
    drawStatusStrip(0.0f, (float)size.y - kStatusStripH, (float)size.x, kStatusStripH);
#if ENABLE_DIGITAL_LAB
    drawDigitalConsoles((float)size.x, (float)size.y);
#endif
    if (deviceDialogState().open) {
        drawDeviceOverlay(deviceDialogState(), (float)size.x, (float)size.y,
            [this](std::function<void()> action) { deferred.push_back(action); });
    }
    if (dialogState().open) {
        DialogAction action = drawDialogOverlay(dialogState(), (float)size.x, (float)size.y);
        if (action == DialogAction::Submitted) {
            DialogState submitted = dialogState();
            deferred.push_back([submitted]() { applyDialogSubmit(submitted); });
        }
    }
    if (confirmState().open) {
        DialogAction action = drawConfirmOverlay(confirmState(), (float)size.x, (float)size.y);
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
        DialogAction action = drawPromptOverlay(promptState(), (float)size.x, (float)size.y);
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
        drawAboutOverlay(aboutState(), (float)size.x, (float)size.y);
    }
#ifdef USE_HAMLIB
    if (portState().open) {
        DialogAction action = drawPortOverlay(portState(), (float)size.x, (float)size.y);
        if (action == DialogAction::Submitted) {
            std::string value(portState().fieldBuf);
            deferred.push_back([value]() { wxGetApp().getAppFrame()->setRigControlPort(value); });
        }
    }
#endif
    imguiEndFrame(viewId);
    bgfx::frame();
}

void ShellCanvas::OnSize(wxSizeEvent &event) {
    event.Skip();
    wxSize size = GetClientSize() * GetContentScaleFactor();
    if (size.x <= 0 || size.y <= 0) {
        return;
    }
    if (size == lastSize) {
        return;
    }
    lastSize = size;
    if (!bgfxBackendIsReady()) {
        return;
    }
    if (isMainWindow) {
        void *nwh = nullptr;
        void *ndt = nullptr;
        if (bgfxNativeHandles(this, nwh, ndt)) {
            bgfx::SwapChain desc{};
            desc.width = (uint32_t)size.x;
            desc.height = (uint32_t)size.y;
            desc.nwh = nwh;
            desc.ndt = ndt;
            bgfx::reset(BGFX_RESET_NONE, &desc);
        }
    } else if (bgfx::isValid(fb)) {
        bgfx::destroy(fb);
        fb = BGFX_INVALID_HANDLE;
    }
    Refresh();
}

void ShellCanvas::OnMotion(wxMouseEvent &event) {
    shiftDown = event.ShiftDown();
    altDown = event.AltDown();
    lastMouseX = (float)event.GetX();
    lastMouseY = (float)event.GetY();
    mouseIn = true;
    if (inputCaptured(lastMouseX, lastMouseY)) {
        Refresh();
        return;
    }
    refreshLayout();
    if (dragSplit >= 0) {
        float pos = tree.isVertical(dragSplit) ? lastMouseX : lastMouseY;
        tree.drag(dragSplit, pos - dragGrab);
        refreshLayout();
        applyCursor(tree.isVertical(dragSplit) ? (int)wxCURSOR_SIZEWE : (int)wxCURSOR_SIZENS);
        Refresh();
        return;
    }
    int div = dividerAt(lastMouseX, lastMouseY);
    PanelView *hovered = div >= 0 ? nullptr : panelAt(lastMouseX, lastMouseY);
    updateHover(hovered, shiftDown, altDown);
    if (div >= 0) {
        applyCursor(tree.isVertical(div) ? (int)wxCURSOR_SIZEWE : (int)wxCURSOR_SIZENS);
    } else if (hovered != nullptr) {
        applyCursor(hovered->currentCursor());
        hovered->feedMotion(lastMouseX, lastMouseY, shiftDown, altDown);
    } else {
        applyCursor(-1);
    }
    Refresh();
}

void ShellCanvas::OnButton(wxMouseEvent &event) {
    shiftDown = event.ShiftDown();
    altDown = event.AltDown();
    lastMouseX = (float)event.GetX();
    lastMouseY = (float)event.GetY();
    wxEventType type = event.GetEventType();
    if (inputCaptured(lastMouseX, lastMouseY)) {
        if (type == wxEVT_LEFT_DOWN || type == wxEVT_LEFT_DCLICK) {
            leftDown = true;
        } else if (type == wxEVT_LEFT_UP) {
            leftDown = false;
        } else if (type == wxEVT_RIGHT_DOWN) {
            rightDown = true;
        } else if (type == wxEVT_RIGHT_UP) {
            rightDown = false;
        } else if (type == wxEVT_MIDDLE_DOWN) {
            middleDown = true;
        } else if (type == wxEVT_MIDDLE_UP) {
            middleDown = false;
        }
        Refresh();
        return;
    }
    refreshLayout();
    if (type == wxEVT_LEFT_DOWN || type == wxEVT_LEFT_DCLICK) {
        int div = dividerAt(lastMouseX, lastMouseY);
        if (div >= 0) {
            transferFocus(nullptr);
            if (type == wxEVT_LEFT_DCLICK) {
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
            Refresh();
            return;
        }
    }
    if (type == wxEVT_LEFT_UP) {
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
                applyCursor(tree.isVertical(div) ? (int)wxCURSOR_SIZEWE : (int)wxCURSOR_SIZENS);
            } else if (hovered != nullptr) {
                applyCursor(hovered->currentCursor());
            } else {
                applyCursor(-1);
            }
        }
    }
    PanelView *target = panelAt(lastMouseX, lastMouseY);
    if (type == wxEVT_LEFT_DOWN) {
        leftDown = true;
        transferFocus(target);
        if (target != nullptr) {
            target->feedButtonDown(0, 1, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (type == wxEVT_LEFT_DCLICK) {
        leftDown = true;
        transferFocus(target);
        if (target != nullptr) {
            target->feedButtonDown(0, 2, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (type == wxEVT_LEFT_UP) {
        leftDown = false;
        if (target != nullptr) {
            target->feedButtonUp(0, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (type == wxEVT_RIGHT_DOWN) {
        rightDown = true;
        transferFocus(target);
        if (target != nullptr) {
            target->feedButtonDown(1, 1, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (type == wxEVT_RIGHT_UP) {
        rightDown = false;
        if (target != nullptr) {
            target->feedButtonUp(1, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (type == wxEVT_MIDDLE_DOWN) {
        middleDown = true;
        transferFocus(target);
        if (target != nullptr) {
            target->feedButtonDown(2, 1, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    } else if (type == wxEVT_MIDDLE_UP) {
        middleDown = false;
        if (target != nullptr) {
            target->feedButtonUp(2, lastMouseX, lastMouseY, shiftDown, altDown);
        }
    }
    Refresh();
}

void ShellCanvas::OnWheel(wxMouseEvent &event) {
    shiftDown = event.ShiftDown();
    altDown = event.AltDown();
    lastMouseX = (float)event.GetX();
    lastMouseY = (float)event.GetY();
    if (inputCaptured(lastMouseX, lastMouseY)) {
        int delta = event.GetWheelDelta();
        if (delta == 0) {
            delta = 120;
        }
        int rot = event.GetWheelRotation() * 120 / delta;
        if (event.GetWheelAxis() == wxMOUSE_WHEEL_HORIZONTAL) {
            wheelX += (float)rot / 120.0f;
        } else {
            wheelY += (float)rot / 120.0f;
        }
        Refresh();
        return;
    }
    int delta = event.GetWheelDelta();
    if (delta == 0) {
        delta = 120;
    }
    int rot = event.GetWheelRotation() * 120 / delta;
    PanelView *target = panelAt(lastMouseX, lastMouseY);
    if (event.GetWheelAxis() == wxMOUSE_WHEEL_HORIZONTAL) {
        if (target != nullptr) {
            target->feedWheel(0, rot, shiftDown, altDown);
        }
        wheelX += (float)rot / 120.0f;
    } else {
        if (target != nullptr) {
            target->feedWheel(rot, 0, shiftDown, altDown);
        }
        wheelY += (float)rot / 120.0f;
    }
    Refresh();
}

void ShellCanvas::OnEnter(wxMouseEvent &event) {
    shiftDown = event.ShiftDown();
    altDown = event.AltDown();
    mouseIn = true;
    Refresh();
}

void ShellCanvas::OnLeave(wxMouseEvent &WXUNUSED(event)) {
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
    Refresh();
}

void ShellCanvas::OnFocusSet(wxFocusEvent &event) {
    event.Skip();
}

void ShellCanvas::OnFocusKill(wxFocusEvent &event) {
    event.Skip();
    for (auto &kv : panels) {
        if (kv.second != nullptr) {
            kv.second->feedFocus(false);
        }
    }
}

bool ShellCanvas::ensureBackend() {
    if (backendHeld) {
        return true;
    }
    void *nwh = nullptr;
    void *ndt = nullptr;
    if (!bgfxNativeHandles(this, nwh, ndt)) {
        return false;
    }
    wxSize size = GetClientSize();
    double scale = GetContentScaleFactor();
    int pw = (int)(size.x * scale);
    int ph = (int)(size.y * scale);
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
    wxSize size = GetClientSize();
    SizerLayout::Rect container{
        0.0f, kMenuStripH, (float)size.x, (float)size.y - kMenuStripH - kStatusStripH};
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
    ViewSize size = viewSize();
    ImGui::SetNextWindowPos(viewOrigin(), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)size.x, (float)size.y), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
    ImGui::Begin("Logo", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground
            | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImVec2 origin = ImGui::GetWindowPos();
    ImVec2 wsize = ImGui::GetWindowSize();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(origin, ImVec2(origin.x + wsize.x, origin.y + wsize.y), bgColor);
    if (!attempted && bgfxBackendIsReady() && !imagePath.empty()) {
        attempted = true;
        wxImage image;
        if (image.LoadFile(imagePath, wxBITMAP_TYPE_ANY) && image.IsOk()) {
            imgW = image.GetWidth();
            imgH = image.GetHeight();
            std::vector<uint8_t> rgba((size_t)imgW * (size_t)imgH * 4u, 255);
            const uint8_t *rgb = image.GetData();
            for (int i = 0; i < imgW * imgH; i++) {
                rgba[(size_t)i * 4u + 0u] = rgb[(size_t)i * 3u + 0u];
                rgba[(size_t)i * 4u + 1u] = rgb[(size_t)i * 3u + 1u];
                rgba[(size_t)i * 4u + 2u] = rgb[(size_t)i * 3u + 2u];
            }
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
    ImGui::End();
    ImGui::PopStyleVar(2);
}
