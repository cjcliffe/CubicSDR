// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <imgui.h>

#include "ColorTheme.h"

inline ImVec4 themeVec(const RGBA4f &c) {
    return ImVec4(c.r, c.g, c.b, c.a);
}

inline ImVec4 themeScaled(const RGBA4f &c, float s) {
    float r = c.r * s;
    float g = c.g * s;
    float b = c.b * s;
    if (r > 1.0f) {
        r = 1.0f;
    }
    if (g > 1.0f) {
        g = 1.0f;
    }
    if (b > 1.0f) {
        b = 1.0f;
    }
    return ImVec4(r, g, b, c.a);
}

inline ImVec4 themeHoverBg(const RGBA4f &c) {
    float s = 1.0f;
    for (int i = 0; i < 8; i++) {
        float lum = 0.2126f * c.r * s + 0.7152f * c.g * s + 0.0722f * c.b * s;
        if (lum <= 0.55f) {
            break;
        }
        s *= 0.75f;
    }
    return themeScaled(c, s);
}

inline int pushUiThemeColors() {
    const ColorTheme &th = *ThemeMgr::mgr.currentTheme;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, themeVec(th.generalBackground));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, themeVec(th.generalBackground));
    ImGui::PushStyleColor(ImGuiCol_Border, themeVec(th.uiBorder));
    ImGui::PushStyleColor(ImGuiCol_Text, themeVec(th.text));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, themeScaled(th.text, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_Button, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, themeVec(th.uiActive));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, themeVec(th.uiField));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, themeScaled(th.uiField, 1.35f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, themeScaled(th.uiField, 1.7f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg, themeScaled(th.uiField, 1.5f));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, themeScaled(th.uiField, 1.5f));
    ImGui::PushStyleColor(ImGuiCol_Header, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_CheckMark, themeVec(th.text));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, themeScaled(th.generalBackground, 2.0f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, themeVec(th.uiActive));
    ImGui::PushStyleColor(ImGuiCol_Separator, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, themeVec(th.uiField));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg,
        ImVec4(th.uiHover.r, th.uiHover.g, th.uiHover.b, 0.35f));
    ImGui::PushStyleColor(ImGuiCol_ResizeGrip, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripHovered, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripActive, themeVec(th.uiActive));
    return 27;
}
