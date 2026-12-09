// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModeSelectorCanvas.h"

#include <imgui.h>

#include "ui/imgui/imgui_bgfx.h"
#include "ui/imgui/imgui_draw_util.h"
#include "ModeSelector.h"
#include "CubicSDR.h"
#include "AppFrame.h"


#include <chrono>
#include <cmath>
#include <cstring>

ModeSelectorCanvas::ModeSelectorCanvas(const std::string &windowName)
    : PanelView(), viewName(windowName), numChoices(0), currentSelection(-1), toggleMode(false),
      inputChanged(false), highlightColor(1, 1, 1), highlightOverride(false),
      pulseMode(false), pulsePhase(0), disabled(false) {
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
    if (!helpTip.empty()) {
        showHelpTip(helpTip);
    }
    requestCursor(SHELL_CURSOR_HAND);
}

void ModeSelectorCanvas::onLeaveView() {
    requestCursor(SHELL_CURSOR_CROSS);
}

void ModeSelectorCanvas::drawView(const BgfxEdges &/*edges*/, float /*mx*/, float /*my*/) {
    ViewSize size = viewSize();
    ImGui::SetNextWindowPos(viewOrigin(), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)size.x, (float)size.y), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
    ImGui::Begin(viewName.c_str(), nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus
            | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollbar
            | ImGuiWindowFlags_NoScrollWithMouse);
    ImVec2 origin = ImGui::GetWindowPos();
    ImVec2 wsize = ImGui::GetWindowSize();
    ImDrawList *dl = ImGui::GetWindowDrawList();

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
    int n = numChoices;
    float rowH = n > 0 ? h / (float)n : h;
    for (int i = 0; i < n; i++) {
        float y0 = (float)i * rowH;
        float y1 = (float)(i + 1) * rowH;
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
            dl, label, (rmin.x + rmax.x) * 0.5f, (rmin.y + rmax.y) * 0.5f, fontPx, ink, TextAlign::Center);
        if (pulsing) {
            float blend = ModeSelector::pulseBlend(pulsePhase);
            ImU32 fill = packColor(offHue.r, offHue.g, offHue.b, blend);
            ImU32 over = packColor(0.0f, 0.0f, 0.0f, blend);
            dl->AddRectFilled(rmin, rmax, fill, 0.0f);
            drawProportionalText(dl, label, (rmin.x + rmax.x) * 0.5f, (rmin.y + rmax.y) * 0.5f,
                fontPx, over, TextAlign::Center);
        }
        ImGui::PopID();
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
        auto yb = [&](int k) { return oy + roundf((float)k * rowH) + 0.5f; };
        if (need(0)) {
            dl->AddLine(ImVec2(xa, oy + 0.5f), ImVec2(xb, oy + 0.5f), line);
        }
        if (need(n - 1)) {
            dl->AddLine(ImVec2(xa, oy + h - 0.5f), ImVec2(xb, oy + h - 0.5f), line);
        }
        for (int i = 1; i < n; i++) {
            if (need(i - 1) || need(i)) {
                dl->AddLine(ImVec2(xa, yb(i)), ImVec2(xb, yb(i)), line);
            }
        }
        for (int i = 0; i < n; i++) {
            if (!need(i)) {
                continue;
            }
            float ya = (i == 0) ? oy + 0.5f : yb(i);
            float yb2 = (i == n - 1) ? oy + h - 0.5f : yb(i + 1);
            dl->AddLine(ImVec2(xa, ya), ImVec2(xa, yb2), line);
            dl->AddLine(ImVec2(xb, ya), ImVec2(xb, yb2), line);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}
void ModeSelectorCanvas::setHelpTip(std::string tip) {
    helpTip = tip;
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
