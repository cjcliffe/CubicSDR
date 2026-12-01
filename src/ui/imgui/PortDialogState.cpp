// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#ifdef USE_HAMLIB

#include "ui/imgui/PortDialogState.h"
#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include <cstring>

#include "rs232.h"

namespace {

bool portCombo(const char *id, int *index, std::vector<std::string> &names, int heightItems) {
    return ImGui::ListBox(
        id, index,
        [](void *data, int idx) -> const char * {
            auto *list = (std::vector<std::string> *)data;
            if (idx < 0 || idx >= (int)list->size()) {
                return "";
            }
            return (*list)[(size_t)idx].c_str();
        },
        &names, (int)names.size(), heightItems);
}

} // namespace

PortState &portState() {
    static PortState state;
    return state;
}

void openPortDialog(const std::string &defaultPort) {
    PortState &ps = portState();
    ps.open = true;
    ps.justOpened = true;
    ps.ports.clear();
    comEnumerate();
    int nPorts = comGetNoPorts();
    if (!defaultPort.empty()) {
        ps.ports.push_back(defaultPort);
    }
    for (int i = 0; i < nPorts; i++) {
#ifdef WIN32
        std::string portName(comGetPortName(i));
#else
        std::string portName(comGetInternalName(i));
#endif
        if (portName != defaultPort) {
            ps.ports.push_back(portName);
        }
    }
    comTerminate();
    std::strncpy(ps.fieldBuf, defaultPort.c_str(), sizeof(ps.fieldBuf) - 1);
    ps.fieldBuf[sizeof(ps.fieldBuf) - 1] = '\0';
    ps.selected = defaultPort.empty() ? -1 : 0;
    ps.focusField = true;
}

void closePortDialog() {
    portState().open = false;
}

DialogAction drawPortOverlay(PortState &ps, float ww, float wh) {
    if (!ps.open) {
        return DialogAction::None;
    }
    ImGui::PushFont(imguiMonoFont(), 15.0f);
    if (ps.justOpened) {
        ImGui::SetNextWindowPos(ImVec2(ww * 0.5f, wh * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowFocus();
        ps.justOpened = false;
    }
    bool keepOpen = true;
    DialogAction action = DialogAction::None;
    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
    bool begun = ImGui::Begin("Select Port", &keepOpen, flags);
    ImVec2 modalPos(0.0f, 0.0f);
    ImVec2 modalSize(0.0f, 0.0f);
    if (begun) {
        modalPos = ImGui::GetWindowPos();
        modalSize = ImGui::GetWindowSize();
        ImGui::Dummy(ImVec2(364.0f, 0.0f));
        int showItems = (int)ps.ports.size();
        if (showItems < 3) {
            showItems = 3;
        }
        if (showItems > 8) {
            showItems = 8;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (portCombo("##ports", &ps.selected, ps.ports, showItems)) {
            if (ps.selected >= 0 && ps.selected < (int)ps.ports.size()) {
                std::strncpy(ps.fieldBuf, ps.ports[(size_t)ps.selected].c_str(), sizeof(ps.fieldBuf) - 1);
                ps.fieldBuf[sizeof(ps.fieldBuf) - 1] = '\0';
            }
        }
        if (ps.focusField) {
            ImGui::SetKeyboardFocusHere();
            ps.focusField = false;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool done = ImGui::InputText(
            "##portfield", ps.fieldBuf, sizeof(ps.fieldBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        float btnW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        bool cancelPressed = ImGui::Button("Cancel", ImVec2(btnW, 0.0f));
        ImGui::SameLine();
        bool okPressed = ImGui::Button("OK", ImVec2(btnW, 0.0f));
        if (done || okPressed) {
            action = DialogAction::Submitted;
            ps.open = false;
        } else if (!ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            action = DialogAction::Submitted;
            ps.open = false;
        } else if (cancelPressed) {
            action = DialogAction::Cancelled;
            closePortDialog();
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            action = DialogAction::Cancelled;
            closePortDialog();
        } else if (!keepOpen) {
            action = DialogAction::Cancelled;
            closePortDialog();
        }
    }
    ImGui::End();
    if (action == DialogAction::None && begun && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false)) {
        ImVec2 mp = ImGui::GetIO().MousePos;
        if (mp.x < modalPos.x || mp.y < modalPos.y || mp.x >= modalPos.x + modalSize.x
            || mp.y >= modalPos.y + modalSize.y) {
            action = DialogAction::Cancelled;
            closePortDialog();
        }
    }
    ImGui::PopFont();
    return action;
}

#endif
