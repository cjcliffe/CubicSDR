// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/DemodPopupState.h"
#include "ui/imgui/imgui_draw_util.h"
#include "AppFrame.h"
#include "CubicSDR.h"
#include "WaterfallCanvas.h"

#include <imgui.h>

#include <cfloat>
#include <cstdio>
#include <map>
#include <set>

namespace {

struct PopupEntry {
    unsigned long long rev = 0;
    DemodSinkSnapshot snap;
    HoverTip tip;
    double shownS = 0.0;
    bool hadContent = false;
    float lastW = 0.0f;
    float lastH = 0.0f;
};

struct PopupRect {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
};

std::map<DemodulatorInstance *, PopupEntry> popupEntries;
std::vector<PopupRect> popupRects;

const size_t TAIL_LINES = 8;

HoverTip tipForSnapshot(const DemodSinkSnapshot &snap) {
    HoverTip tip;
    if (!snap.card.empty()) {
        tip.title = snap.card.title;
        tip.body = snap.card.body;
        for (size_t i = 0; i < snap.card.rows.size(); i++) {
            HoverTipRow row;
            row.keys = snap.card.rows[i].label;
            row.action = snap.card.rows[i].value;
            tip.rows.push_back(row);
        }
        return tip;
    }
    size_t start = snap.lines.size() > TAIL_LINES ? snap.lines.size() - TAIL_LINES : 0;
    for (size_t i = start; i < snap.lines.size(); i++) {
        if (!tip.body.empty()) {
            tip.body += '\n';
        }
        tip.body += snap.lines[i];
    }
    return tip;
}

} // namespace

void drawDemodPopups(float ww, float wh, double nowS) {
    popupRects.clear();
    if (!GetCubicSDR().getConfig()->getShowDemodPopups()) {
        popupEntries.clear();
        return;
    }
    AppFrame *frame = GetCubicSDR().getAppFrame();
    WaterfallCanvas *waterfall = frame != nullptr ? frame->getWaterfallCanvas() : nullptr;
    if (waterfall == nullptr) {
        popupEntries.clear();
        return;
    }
    std::vector<DemodulatorInstancePtr> demods = GetCubicSDR().getDemodMgr().getDemodulators();
    std::set<DemodulatorInstance *> live;
    for (size_t i = 0; i < demods.size(); i++) {
        live.insert(demods[i].get());
    }
    for (auto it = popupEntries.begin(); it != popupEntries.end();) {
        if (live.count(it->first) == 0) {
            it = popupEntries.erase(it);
        } else {
            ++it;
        }
    }
    for (size_t i = 0; i < demods.size(); i++) {
        DemodTextSink *sink = demods[i]->getTextSink();
        if (sink == nullptr) {
            continue;
        }
        PopupEntry &entry = popupEntries[demods[i].get()];
        unsigned long long rev = sink->revision();
        if (rev != entry.rev) {
            entry.rev = rev;
            entry.snap = sink->snapshot();
            entry.tip = tipForSnapshot(entry.snap);
        }
        if (!entry.snap.hasContent) {
            entry.hadContent = false;
            continue;
        }
        if (!entry.hadContent) {
            entry.hadContent = true;
            entry.shownS = nowS;
        }
        WaterfallCanvas::PopupAnchor anchor = waterfall->demodPopupAnchor(demods[i]);
        if (!anchor.visible) {
            continue;
        }
        float alpha = (float)((nowS - entry.shownS) / 0.25);
        if (alpha > 1.0f) {
            alpha = 1.0f;
        }
        float posX = anchor.x;
        float posY = anchor.yTop;
        if (entry.lastW > 0.0f && entry.lastH > 0.0f) {
            const float pad = 6.0f;
            for (int pass = 0; pass < 8; pass++) {
                float x0 = posX - entry.lastW * 0.5f;
                float x1 = posX + entry.lastW * 0.5f;
                float y0 = posY - entry.lastH;
                float y1 = posY;
                bool moved = false;
                for (size_t r = 0; r < popupRects.size(); r++) {
                    if (x0 < popupRects[r].x1 + pad && x1 > popupRects[r].x0 - pad
                        && y0 < popupRects[r].y1 + pad && y1 > popupRects[r].y0 - pad) {
                        posY = popupRects[r].y0 - pad;
                        moved = true;
                        break;
                    }
                }
                if (!moved) {
                    break;
                }
            }
            if (posY > wh - 8.0f) {
                posY = wh - 8.0f;
            }
            if (posY < entry.lastH + 8.0f) {
                posY = entry.lastH + 8.0f;
            }
        }
        ImVec2 rmin(0.0f, 0.0f);
        ImVec2 rmax(0.0f, 0.0f);
        ImGui::PushID(demods[i].get());
        char popupId[48];
        std::snprintf(popupId, sizeof(popupId), "##demodpopup_%p", (void *)demods[i].get());
        drawCardBox(popupId, ImVec2(posX, posY), ImVec2(0.5f, 1.0f), alpha,
            entry.tip, nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
                | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
                | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing,
            &rmin, &rmax);
        ImGui::PopID();
        entry.lastW = rmax.x - rmin.x;
        entry.lastH = rmax.y - rmin.y;
        PopupRect rect;
        rect.x0 = rmin.x;
        rect.y0 = rmin.y;
        rect.x1 = rmax.x;
        rect.y1 = rmax.y;
        popupRects.push_back(rect);
        if (sink->historyAllowed() && ImGui::IsMouseHoveringRect(rmin, rmax, false)
            && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            openDemodHistory(demods[i]);
        }
    }
}

bool demodPopupHit(float x, float y) {
    for (size_t i = 0; i < popupRects.size(); i++) {
        if (x >= popupRects[i].x0 && x < popupRects[i].x1 && y >= popupRects[i].y0
            && y < popupRects[i].y1) {
            return true;
        }
    }
    return false;
}

DemodHistoryState &demodHistoryState() {
    static DemodHistoryState state;
    return state;
}

void openDemodHistory(const DemodulatorInstancePtr &demod) {
    DemodHistoryState &hs = demodHistoryState();
    hs.open = true;
    hs.demod = demod;
    hs.textRev = ~0ULL;
    hs.tailPinned = true;
    hs.tailMaxY = 0.0f;
}

void drawDemodHistoryOverlay(float ww, float wh) {
    DemodHistoryState &hs = demodHistoryState();
    hs.hasRect = false;
    if (!hs.open) {
        return;
    }
    bool alive = false;
    std::vector<DemodulatorInstancePtr> demods = GetCubicSDR().getDemodMgr().getDemodulators();
    for (size_t i = 0; i < demods.size(); i++) {
        if (demods[i] == hs.demod) {
            alive = true;
            break;
        }
    }
    DemodTextSink *sink = alive ? hs.demod->getTextSink() : nullptr;
    if (sink == nullptr || !sink->historyAllowed()) {
        hs.open = false;
        return;
    }
    if (sink->revision() != hs.textRev) {
        hs.textRev = sink->revision();
        hs.text.clear();
        std::vector<DemodHistoryEntry> kept = sink->history();
        for (size_t i = 0; i < kept.size(); i++) {
            hs.text += kept[i].text;
            if (hs.text.empty() || hs.text[hs.text.size() - 1] != '\n') {
                hs.text += '\n';
            }
        }
    }
    std::string title = "Output history";
    std::string label = hs.demod->getLabel();
    if (!label.empty()) {
        title += " - " + label;
    }
    title += "###demodhistory";
    ImGui::SetNextWindowPos(ImVec2(ww * 0.5f, wh * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(ww * 0.5f, wh * 0.5f), ImGuiCond_FirstUseEver);
    bool keepOpen = hs.open;
    bool begun = ImGui::Begin(title.c_str(), &keepOpen, ImGuiWindowFlags_NoSavedSettings);
    hs.minX = ImGui::GetWindowPos().x;
    hs.minY = ImGui::GetWindowPos().y;
    hs.maxX = hs.minX + ImGui::GetWindowSize().x;
    hs.maxY = hs.minY + ImGui::GetWindowSize().y;
    hs.hasRect = true;
    if (begun) {
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)
            && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            keepOpen = false;
        }
        float footerH = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
        ImGui::BeginChild("##histScroll", ImVec2(0.0f, -footerH), ImGuiChildFlags_Borders);
        hs.buf.assign(hs.text.begin(), hs.text.end());
        hs.buf.push_back('\0');
        float wrapW = ImGui::GetContentRegionAvail().x - 8.0f;
        float textH = ImGui::CalcTextSize(hs.buf.data(), nullptr, false, wrapW).y
            + ImGui::GetStyle().FramePadding.y * 2.0f + ImGui::GetTextLineHeight();
        ImGui::InputTextMultiline("##histText", hs.buf.data(), hs.buf.size(),
            ImVec2(-FLT_MIN, textH),
            ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_NoHorizontalScroll);
        float scrollY = ImGui::GetScrollY();
        float scrollMaxY = ImGui::GetScrollMaxY();
        float lineH = ImGui::GetTextLineHeight();
        bool grew = scrollMaxY > hs.tailMaxY + 1.0f;
        bool atBottom = scrollY >= scrollMaxY - lineH;
        if ((hs.tailPinned && grew) || atBottom) {
            ImGui::SetScrollHereY(1.0f);
            hs.tailPinned = true;
        } else {
            hs.tailPinned = false;
        }
        hs.tailMaxY = scrollMaxY;
        ImGui::EndChild();
        if (ImGui::Button("Copy")) {
            ImGui::SetClipboardText(hs.text.c_str());
        }
        ImGui::SameLine();
        if (ImGui::Button("Close")) {
            keepOpen = false;
        }
    }
    ImGui::End();
    hs.open = keepOpen;
}

bool demodHistoryHit(float x, float y) {
    DemodHistoryState &hs = demodHistoryState();
    return hs.hasRect && x >= hs.minX && x < hs.maxX && y >= hs.minY && y < hs.maxY;
}
