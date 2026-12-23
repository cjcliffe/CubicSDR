// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModeSelectorCanvas.h"

#include <imgui.h>

#include "ui/imgui/imgui_bgfx.h"
#include "ui/imgui/imgui_draw_util.h"
#include "ModeSelector.h"
#include "CubicSDR.h"
#include "AppFrame.h"
#include "FontScale.h"


#include <chrono>
#include <cmath>
#include <cstring>

ModeSelectorCanvas::ModeSelectorCanvas(const std::string &windowName)
    : PanelView(), viewName(windowName), numChoices(0), currentSelection(-1), toggleMode(false),
      inputChanged(false), highlightColor(1, 1, 1), highlightOverride(false),
      pulseMode(false), pulsePhase(0), disabled(false),
      firstRow(0), wheelAccum(0), pendingEnsureVisible(false) {
    requestCursor(SHELL_CURSOR_HAND);
}

ModeSelectorCanvas::~ModeSelectorCanvas() = default;

void ModeSelectorCanvas::frameUpdate() {
    if (pulseMode && currentSelection != -1) {
        long long timeMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::high_resolution_clock::now().time_since_epoch())
                               .count();
        pulsePhase = ModeSelector::pulsePhaseAt(timeMs);
    }
}

void ModeSelectorCanvas::onEnterView() {
    PanelView::onEnterView();
    requestCursor(SHELL_CURSOR_HAND);
}

void ModeSelectorCanvas::onLeaveView() {
    requestCursor(SHELL_CURSOR_CROSS);
}

void ModeSelectorCanvas::drawView(const BgfxEdges &/*edges*/, float /*mx*/, float /*my*/) {
    ImVec2 origin;
    ImVec2 wsize;
    ImDrawList *dl = nullptr;
    beginPanelView(viewName.c_str(), origin, wsize, dl,
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const RGBA4f &bg = ThemeMgr::mgr.currentTheme->generalBackground;
    const RGBA4f &text = ThemeMgr::mgr.currentTheme->text;
    const RGBA4f &uiBtn = ThemeMgr::mgr.currentTheme->uiButton;
    const RGBA4f &uiHov = ThemeMgr::mgr.currentTheme->uiHover;
    const RGBA4f &offHue = highlightOverride ? highlightColor : uiHov;
    const RGBA4f &onFill = highlightOverride ? highlightColor : uiBtn;
    ImU32 bgCol = packColor(bg.r, bg.g, bg.b);
    ImU32 black = packColor(0.0f, 0.0f, 0.0f);
    ImU32 foreCol = packColor(text.r, text.g, text.b);
    float w = wsize.x;
    float h = wsize.y;
    float ox = origin.x;
    float oy = origin.y;
    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), bgCol);

    float fontPx = (w < 30.0f || h < 200.0f) ? 16.0f : 18.0f;
    float fs = (float)FontScale::getScaleFactor();
    float arrowH = 24.0f * fs;
    int n = numChoices;
    float minH = ModeSelector::minRowHeight(fontPx, h);
    bool crowded = ModeSelector::needsScroll(n, minH, h, arrowH);
    int visCount = crowded ? ModeSelector::scrollVisibleCount(h, arrowH, minH) : n;
    firstRow = ModeSelector::clampFirstRow(firstRow, n, visCount);
    if (pendingEnsureVisible) {
        pendingEnsureVisible = false;
        firstRow = ModeSelector::ensureFirstVisible(firstRow, currentSelection, n, visCount);
    }
    if (crowded && !disabled && ImGui::IsWindowHovered()) {
        float wheel = ImGui::GetIO().MouseWheel;
        if (wheel != 0.0f) {
            ModeSelector::WheelSteps taken = ModeSelector::consumeWheel(wheelAccum + wheel);
            wheelAccum = taken.rest;
            firstRow = ModeSelector::clampFirstRow(firstRow - taken.steps, n, visCount);
        }
    }
    ModeSelector::ScrollRange vis = ModeSelector::visibleScrollRows(firstRow, n, visCount);
    float listTop = crowded ? arrowH : 0.0f;
    float listBottom = crowded ? h - arrowH : h;
    float rowH = n > 0 ? h / (float)n : h;
    if (crowded) {
        rowH = (listBottom - listTop) / (float)visCount;
    }
    if (crowded) {
        dl->PushClipRect(ImVec2(ox, oy + listTop), ImVec2(ox + w, oy + listBottom), true);
    }
    for (int i = vis.first; i < vis.last; i++) {
        float y0 = listTop + (float)(i - vis.first) * rowH;
        float y1 = y0 + rowH;
        if (y1 <= y0 || w <= 0.0f) {
            continue;
        }
        bool on = (i == currentSelection);
        bool pulsing = pulseMode && on && !disabled;
        const char *label = selections[(size_t)i].label.c_str();
        ImGui::PushID(i);
        ImGui::SetCursorPos(ImVec2(0.0f, y0));
        bool clicked = ImGui::InvisibleButton("##msbtn", ImVec2(w, y1 - y0));
        bool hov = ImGui::IsItemHovered();
        ImVec2 rmin = ImGui::GetItemRectMin();
        ImVec2 rmax = ImGui::GetItemRectMax();
        ImU32 bgc = 0;
        bool fillIt = false;
        if (!disabled && hov && !highlightOverride && !pulsing) {
            bgc = packColor(uiHov.r, uiHov.g, uiHov.b);
            fillIt = true;
        } else if (on && !pulsing) {
            bgc = disabled ? packColor(onFill.r, onFill.g, onFill.b, 0.3f)
                           : packColor(onFill.r, onFill.g, onFill.b);
            fillIt = true;
        }
        if (fillIt) {
            dl->AddRectFilled(rmin, rmax, bgc, 0.0f);
        }
        if (!disabled && clicked) {
            ModeSelector::ReleaseResult result =
                ModeSelector::resolveRelease(currentSelection, i, toggleMode, true, disabled);
            if (result.changed) {
                inputChanged = true;
            }
            currentSelection = result.selection;
        }
        ImU32 ink;
        if (disabled) {
            ink = on ? packColor(0.0f, 0.0f, 0.0f, 0.3f)
                     : packColor(offHue.r, offHue.g, offHue.b, 0.3f);
        } else if (on && !pulsing) {
            ink = highlightOverride ? black : foreCol;
        } else {
            ink = (hov && !highlightOverride) ? foreCol : packColor(offHue.r, offHue.g, offHue.b);
        }
        drawProportionalText(
            dl, label, (rmin.x + rmax.x) * 0.5f, oy + y0 + rowH * 0.5f, fontPx, ink, TextAlign::Center);
        if (pulsing) {
            float blend = ModeSelector::pulseBlend(pulsePhase);
            ImU32 fill = packColor(offHue.r, offHue.g, offHue.b, blend);
            ImU32 over = packColor(0.0f, 0.0f, 0.0f, blend);
            dl->AddRectFilled(rmin, rmax, fill, 0.0f);
            drawProportionalText(dl, label, (rmin.x + rmax.x) * 0.5f, oy + y0 + rowH * 0.5f,
                fontPx, over, TextAlign::Center);
        }
        ImGui::PopID();
    }
    if (crowded) {
        dl->PopClipRect();
        int maxFirst = ModeSelector::maxFirstRow(n, visCount);
        for (int a = 0; a < 2; a++) {
            bool up = (a == 0);
            float ay0 = up ? 0.0f : h - arrowH;
            bool atLimit = up ? vis.first <= 0 : vis.first >= maxFirst;
            ImGui::PushID(up ? "msup" : "msdown");
            ImGui::SetCursorPos(ImVec2(0.0f, ay0));
            bool clicked = ImGui::InvisibleButton("##msarrow", ImVec2(w, arrowH));
            bool hov = ImGui::IsItemHovered();
            ImVec2 rmin = ImGui::GetItemRectMin();
            ImVec2 rmax = ImGui::GetItemRectMax();
            if (!disabled && !atLimit && hov) {
                dl->AddRectFilled(rmin, rmax, packColor(uiHov.r, uiHov.g, uiHov.b), 0.0f);
            }
            if (!disabled && clicked && !atLimit) {
                firstRow = ModeSelector::stepFirstRow(firstRow, up ? -1 : 1, n, visCount);
            }
            ImU32 chev;
            if (disabled || atLimit) {
                chev = packColor(offHue.r, offHue.g, offHue.b, 0.3f);
            } else if (hov) {
                chev = foreCol;
            } else {
                chev = packColor(offHue.r, offHue.g, offHue.b);
            }
            float cx = (rmin.x + rmax.x) * 0.5f;
            float cyy = (rmin.y + rmax.y) * 0.5f;
            float chw = 5.0f * fs;
            float chh = 3.5f * fs;
            if (up) {
                dl->AddTriangleFilled(ImVec2(cx, cyy - chh), ImVec2(cx - chw, cyy + chh), ImVec2(cx + chw, cyy + chh), chev);
            } else {
                dl->AddTriangleFilled(ImVec2(cx, cyy + chh), ImVec2(cx - chw, cyy - chh), ImVec2(cx + chw, cyy - chh), chev);
            }
            ImGui::PopID();
        }
    }
    if (n > 0 && w > 1.0f && h > 1.0f) {
        float dimA = disabled ? 0.3f : 1.0f;
        ImU32 line = packColor(offHue.r, offHue.g, offHue.b, dimA);
        auto need = [&](int r) {
            bool onr = (r == currentSelection);
            return !onr || (pulseMode && onr && !disabled);
        };
        float xa = ox + 0.5f;
        float xb = ox + w - 0.5f;
        float edgeTop = oy + listTop + 0.5f;
        float edgeBot = oy + listBottom - 0.5f;
        auto yb = [&](int k) { return oy + listTop + roundf((float)(k - vis.first) * rowH) + 0.5f; };
        int first = vis.first;
        int last = vis.last - 1;
        if (crowded) {
            dl->PushClipRect(ImVec2(ox, oy + listTop), ImVec2(ox + w, oy + listBottom), true);
        }
        if (last >= first) {
            if (need(first) || crowded) {
                dl->AddLine(ImVec2(xa, edgeTop), ImVec2(xb, edgeTop), line);
            }
            if (need(last) || crowded) {
                dl->AddLine(ImVec2(xa, edgeBot), ImVec2(xb, edgeBot), line);
            }
            for (int i = first + 1; i <= last; i++) {
                if (need(i - 1) || need(i)) {
                    dl->AddLine(ImVec2(xa, yb(i)), ImVec2(xb, yb(i)), line);
                }
            }
            for (int i = first; i <= last; i++) {
                if (!need(i)) {
                    continue;
                }
                float ya = (i == first) ? edgeTop : yb(i);
                float yb2 = (i == last) ? edgeBot : yb(i + 1);
                dl->AddLine(ImVec2(xa, ya), ImVec2(xa, yb2), line);
                dl->AddLine(ImVec2(xb, ya), ImVec2(xb, yb2), line);
            }
        }
        if (crowded) {
            dl->PopClipRect();
        }
    }
    endPanelView();
}
void ModeSelectorCanvas::addChoice(int value, std::string label) {
    selections.push_back(ModeSelectorMode(value, label));
    numChoices = (int)selections.size();
}

void ModeSelectorCanvas::addChoice(std::string label) {
    int value = (int)selections.size() + 1;
    addChoice(value, label);
}

void ModeSelectorCanvas::setSelection(const std::string& label) {
    for (size_t i = 0; i < selections.size(); i++) {
        if (selections[i].label == label) {
            currentSelection = (int)i;
            pendingEnsureVisible = true;
            return;
        }
    }
    currentSelection = -1;
}

std::string ModeSelectorCanvas::getSelectionLabel() {
    if (currentSelection >= 0 && currentSelection < (int)selections.size()) {
        return selections[currentSelection].label;
    }
    return "";
}

void ModeSelectorCanvas::setSelection(int value) {
    for (size_t i = 0; i < selections.size(); i++) {
        if (selections[i].value == value) {
            currentSelection = (int)i;
            pendingEnsureVisible = true;
            return;
        }
    }
    currentSelection = -1;
}

int ModeSelectorCanvas::getSelection() {
    if (currentSelection >= 0 && currentSelection < (int)selections.size()) {
        return selections[currentSelection].value;
    } else {
        return -1;
    }
}

void ModeSelectorCanvas::setToggleMode(bool toggleMode_in) {
    toggleMode = toggleMode_in;
}

bool ModeSelectorCanvas::modeChanged() const {
    return inputChanged;
}

void ModeSelectorCanvas::clearModeChanged() {
    inputChanged = false;
}

void ModeSelectorCanvas::setHighlightColor(const RGBA4f& hc) {
    highlightColor = hc;
    highlightOverride = true;
}

void ModeSelectorCanvas::setPulseMode(bool pulseMode_in) {
    pulseMode = pulseMode_in;
}

void ModeSelectorCanvas::setDisabled(bool disabled_in) {
    disabled = disabled_in;
}

bool ModeSelectorCanvas::isDisabled() const {
    return disabled;
}
