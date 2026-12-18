// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#if ENABLE_DIGITAL_LAB

#include "ui/imgui/DigitalConsoleState.h"
#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include <algorithm>
#include <cstring>

namespace {

const size_t kMaxConsoleLines = 2000;

void wrapLines(const std::vector<std::string> &raw, const std::string &frag, float pxWidth,
    std::vector<std::string> &out) {
    out.clear();
    float adv = ImGui::CalcTextSize("0123456789").x / 10.0f;
    int maxChars = adv > 0.0f ? (int)(pxWidth / adv) : 80;
    if (maxChars < 16) {
        maxChars = 16;
    }
    for (size_t li = 0; li <= raw.size(); li++) {
        const std::string &line = li < raw.size() ? raw[li] : frag;
        if (li == raw.size() && frag.empty()) {
            break;
        }
        size_t pos = 0;
        if (line.empty()) {
            out.emplace_back();
            continue;
        }
        while (pos < line.size()) {
            size_t rest = line.size() - pos;
            if ((int)rest <= maxChars) {
                out.push_back(line.substr(pos));
                break;
            }
            size_t cut = line.rfind(' ', pos + (size_t)maxChars);
            if (cut == std::string::npos || cut <= pos) {
                out.push_back(line.substr(pos, (size_t)maxChars));
                pos += (size_t)maxChars;
            } else {
                out.push_back(line.substr(pos, cut - pos));
                pos = cut + 1;
                while (pos < line.size() && line[pos] == ' ') {
                    pos++;
                }
            }
        }
    }
}

std::mutex g_registryBusy;
std::vector<ModemDigitalOutputConsole *> g_consoles;
int g_cascadeNext = 0;
bool g_anyFocused = false;

} // namespace

ModemDigitalOutputConsole::ModemDigitalOutputConsole() : ModemDigitalOutput() {
    std::lock_guard<std::mutex> lock(g_registryBusy);
    cascade = g_cascadeNext;
    g_cascadeNext = (g_cascadeNext + 1) % 6;
    g_consoles.push_back(this);
}

ModemDigitalOutputConsole::~ModemDigitalOutputConsole() {
    std::lock_guard<std::mutex> lock(g_registryBusy);
    g_consoles.erase(std::remove(g_consoles.begin(), g_consoles.end(), this), g_consoles.end());
}

void ModemDigitalOutputConsole::setTitle(const std::string &titleIn) {
    title = titleIn;
}

bool ModemDigitalOutputConsole::isShown() {
    return open;
}

void ModemDigitalOutputConsole::appendLocked(const char *text, size_t len) {
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            lines.push_back(lineFrag);
            lineFrag.clear();
        } else {
            lineFrag.push_back(c);
        }
    }
    while (lines.size() > kMaxConsoleLines) {
        lines.erase(lines.begin());
    }
    linesDirty = true;
}

void ModemDigitalOutputConsole::write(std::string outp) {
    if (paused.load()) {
        return;
    }
    std::lock_guard<std::mutex> lock(linesBusy);
    if (closed) {
        return;
    }
    appendLocked(outp.data(), outp.size());
}

void ModemDigitalOutputConsole::write(char outc) {
    if (paused.load()) {
        return;
    }
    std::lock_guard<std::mutex> lock(linesBusy);
    if (closed) {
        return;
    }
    appendLocked(&outc, 1);
}

void ModemDigitalOutputConsole::Show() {
    closed = false;
    open = true;
}

void ModemDigitalOutputConsole::Hide() {
    open = false;
}

void ModemDigitalOutputConsole::Close() {
    std::lock_guard<std::mutex> lock(linesBusy);
    closed = true;
    open = false;
    lines.clear();
    lineFrag.clear();
    linesDirty = false;
}

bool digitalConsoleHit(float x, float y) {
    std::lock_guard<std::mutex> lock(g_registryBusy);
    for (ModemDigitalOutputConsole *outp : g_consoles) {
        if (outp->open && x >= outp->winX && y >= outp->winY && x < outp->winX + outp->winW
            && y < outp->winY + outp->winH) {
            return true;
        }
    }
    return false;
}

bool digitalConsoleFocused() {
    return g_anyFocused;
}

void drawDigitalConsoles(float ww, float wh) {
    std::vector<ModemDigitalOutputConsole *> live;
    {
        std::lock_guard<std::mutex> lock(g_registryBusy);
        live = g_consoles;
    }
    g_anyFocused = false;
    ImGui::PushFont(imguiMonoFont(), 13.0f);
    for (ModemDigitalOutputConsole *outp : live) {
        if (!outp->open) {
            continue;
        }
        std::string windowTitle = outp->title.empty() ? "Digital Output" : outp->title;
        windowTitle += "###console" + std::to_string((long long)outp);
        ImGui::SetNextWindowPos(
            ImVec2((ww - 441.0f) * 0.5f + (float)outp->cascade * 28.0f,
                (wh - 394.0f) * 0.5f + (float)outp->cascade * 28.0f),
            ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(441.0f, 394.0f), ImGuiCond_FirstUseEver);
        bool keepOpen = true;
        bool begun = ImGui::Begin(windowTitle.c_str(), &keepOpen, ImGuiWindowFlags_NoSavedSettings);
        if (begun) {
            ImVec2 pos = ImGui::GetWindowPos();
            ImVec2 size = ImGui::GetWindowSize();
            outp->winX = pos.x;
            outp->winY = pos.y;
            outp->winW = size.x;
            outp->winH = size.y;
            if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                g_anyFocused = true;
            }
            {
                float wrapPx = ImGui::GetContentRegionAvail().x - 8.0f;
                std::lock_guard<std::mutex> lock(outp->linesBusy);
                if (outp->linesDirty || wrapPx != outp->wrapW) {
                    wrapLines(outp->lines, outp->lineFrag, wrapPx, outp->drawLines);
                    outp->wrapW = wrapPx;
                    outp->linesDirty = false;
                }
            }
            float footerH =
                ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
            ImGui::BeginChild("##conlog", ImVec2(0.0f, -footerH), ImGuiChildFlags_Borders);
            ImGuiListClipper clipper;
            clipper.Begin((int)outp->drawLines.size());
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
                    ImGui::TextUnformatted(outp->drawLines[(size_t)i].c_str());
                }
            }
            float scrollY = ImGui::GetScrollY();
            float scrollMaxY = ImGui::GetScrollMaxY();
            float lineH = ImGui::GetTextLineHeight();
            bool grew = scrollMaxY > outp->tailMaxY + 1.0f;
            bool atBottom = scrollY >= scrollMaxY - lineH;
            if ((outp->tailPinned && grew) || atBottom) {
                ImGui::SetScrollHereY(1.0f);
                outp->tailPinned = true;
            } else {
                outp->tailPinned = false;
            }
            outp->tailMaxY = scrollMaxY;
            ImGui::EndChild();
            float btnW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2.0f)
                / 3.0f;
            if (ImGui::Button("Clear", ImVec2(btnW, 0.0f))) {
                std::lock_guard<std::mutex> lock(outp->linesBusy);
                outp->lines.clear();
                outp->lineFrag.clear();
                outp->drawLines.clear();
                outp->linesDirty = false;
                outp->tailPinned = true;
                outp->tailMaxY = 0.0f;
            }
            ImGui::SameLine();
            if (ImGui::Button("Copy", ImVec2(btnW, 0.0f))) {
                std::string joined;
                {
                    std::lock_guard<std::mutex> lock(outp->linesBusy);
                    for (const std::string &line : outp->lines) {
                        joined += line;
                        joined += '\n';
                    }
                    joined += outp->lineFrag;
                }
                ImGui::SetClipboardText(joined.c_str());
            }
            ImGui::SameLine();
            const char *pauseLabel = outp->paused.load() ? "Run" : "Stop";
            if (ImGui::Button(pauseLabel, ImVec2(btnW, 0.0f))) {
                outp->paused.store(!outp->paused.load());
            }
        }
        ImGui::End();
        if (!keepOpen) {
            outp->open = false;
        }
    }
    ImGui::PopFont();
}

#endif
