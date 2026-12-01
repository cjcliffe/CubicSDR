// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/MenuState.h"
#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include "AppFrame.h"
#include "CubicSDR.h"
#include "CubicSDRDefs.h"

MenuState &menuState() {
    static MenuState state;
    return state;
}

namespace {

void menuAction(int id, const std::function<void(std::function<void()>)> &defer) {
    defer([id]() { wxGetApp().getAppFrame()->dispatchMenuAction(id); });
}

void menuItem(const char *label, const char *shortcut, int id,
    const std::function<void(std::function<void()>)> &defer) {
    if (ImGui::MenuItem(label, shortcut)) {
        menuAction(id, defer);
    }
}

} // namespace

void drawMenuStrip(float x, float y, float w, float h,
    const std::function<void(std::function<void()>)> &defer) {
    ImGui::PushFont(imguiMonoFont(), 15.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 3.0f));
    ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    bool begun = ImGui::Begin("##menustrip", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
            | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar);
    bool anyOpen = false;
    if (begun && ImGui::BeginMenuBar()) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
        if (ImGui::BeginMenu("File")) {
            anyOpen = true;
#ifdef CUBICSDR_ENABLE_ABOUT_DIALOG
            std::string aboutLabel = std::string("About ") + CUBICSDR_INSTALL_NAME;
            menuItem(aboutLabel.c_str(), nullptr, wxID_ABOUT_CUBICSDR, defer);
#endif
            menuItem("SDR Devices", "Ctrl+D", wxID_SDR_DEVICES, defer);
            ImGui::Separator();
            menuItem("Stop / Start Device", nullptr, wxID_SDR_START_STOP, defer);
            ImGui::Separator();
            if (ImGui::BeginMenu("Session")) {
                menuItem("Open Session", "Ctrl+O", wxID_OPEN, defer);
                menuItem("Save Session", "Ctrl+S", wxID_SAVE, defer);
                menuItem("Save Session As..", "Ctrl+A", wxID_SAVEAS, defer);
                ImGui::Separator();
                menuItem("Reset Session", nullptr, wxID_RESET, defer);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::BeginMenu("Bookmarks")) {
                menuItem("Open Bookmarks", nullptr, wxID_OPEN_BOOKMARKS, defer);
                menuItem("Save Bookmarks", nullptr, wxID_SAVE_BOOKMARKS, defer);
                menuItem("Save Bookmarks As..", nullptr, wxID_SAVEAS_BOOKMARKS, defer);
                ImGui::Separator();
                menuItem("Reset Bookmarks", nullptr, wxID_RESET_BOOKMARKS, defer);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            menuItem("Close", nullptr, wxID_CLOSE, defer);
            ImGui::EndMenu();
        }
        ImGui::PopStyleVar();
        ImGui::EndMenuBar();
    }
    ImGui::End();
    menuState().dropdownOpen = anyOpen;
    ImGui::PopStyleVar();
    ImGui::PopFont();
}

void drawStatusStrip(float x, float y, float w, float h) {
    ImGui::PushFont(imguiMonoFont(), 15.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 2.0f));
    ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    bool begun = ImGui::Begin("##statusstrip", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
            | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
            | ImGuiWindowFlags_NoSavedSettings);
    if (begun) {
        ImGui::TextUnformatted(menuState().statusText.c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopFont();
}
