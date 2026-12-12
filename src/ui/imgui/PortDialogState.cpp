// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#ifdef USE_HAMLIB

#include "ui/imgui/PortDialogState.h"
#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include <cstring>

namespace {

bool portCombo(const char *id, int *index, std::vector<SerialPort> &ports, int heightItems) {
    bool changed = false;
    ImVec2 size(-FLT_MIN, (float)heightItems * ImGui::GetTextLineHeightWithSpacing());
    if (ImGui::BeginListBox(id, size)) {
        for (int i = 0; i < (int)ports.size(); i++) {
            bool usable = !ports[(size_t)i].path.empty();
            bool selectedRow = (*index == i);
            ImGui::PushID(i);
            std::string label = SerialPorts::displayLabel(ports[(size_t)i]);
            if (ImGui::Selectable(
                    label.c_str(), selectedRow, usable ? ImGuiSelectableFlags_None : ImGuiSelectableFlags_Disabled)) {
                *index = i;
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndListBox();
    }
    return changed;
}

void refreshPortList(PortState &ps, const std::string &defaultPort) {
    ps.ports.clear();
    if (!defaultPort.empty()) {
        SerialPort current;
        current.path = defaultPort;
        ps.ports.push_back(current);
    }
    std::vector<SerialPort> found = enumerateSerialPorts();
    ps.enumerated = (int)found.size();
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].path.empty() || found[i].path != defaultPort) {
            ps.ports.push_back(found[i]);
        }
    }
    ps.selected = defaultPort.empty() ? -1 : 0;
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
    refreshPortList(ps, defaultPort);
    std::strncpy(ps.fieldBuf, defaultPort.c_str(), sizeof(ps.fieldBuf) - 1);
    ps.fieldBuf[sizeof(ps.fieldBuf) - 1] = '\0';
    ps.focusField = true;
}

void closePortDialog() {
    portState().open = false;
}

DialogAction drawPortOverlay(PortState &ps, float ww, float wh) {
    if (!ps.open) {
        return DialogAction::None;
    }
    ImGui::PushFont(imguiSansFont(), 15.0f);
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
                std::strncpy(ps.fieldBuf, ps.ports[(size_t)ps.selected].path.c_str(),
                    sizeof(ps.fieldBuf) - 1);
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
        if (ps.enumerated == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(150, 150, 160, 255));
            ImGui::TextWrapped("No serial ports found.");
            ImGui::PopStyleColor();
        }
        bool listed = false;
        for (size_t i = 0; i < ps.ports.size(); i++) {
            if (!ps.ports[i].path.empty() && ps.ports[i].path == ps.fieldBuf) {
                listed = true;
                break;
            }
        }
        if (ps.fieldBuf[0] != '\0' && !listed) {
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(150, 150, 160, 255));
            ImGui::TextWrapped("Not in the list; will try it as-is.");
            ImGui::PopStyleColor();
        }
        float btnW =
            (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;
        bool refreshPressed = ImGui::Button("Refresh", ImVec2(btnW, 0.0f));
        ImGui::SameLine();
        bool cancelPressed = ImGui::Button("Cancel", ImVec2(btnW, 0.0f));
        ImGui::SameLine();
        bool okPressed = ImGui::Button("OK", ImVec2(btnW, 0.0f));
        if (refreshPressed) {
            refreshPortList(ps, ps.fieldBuf);
        }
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
