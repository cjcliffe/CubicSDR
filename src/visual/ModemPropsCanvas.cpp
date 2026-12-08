// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemPropsCanvas.h"

#include <imgui.h>

#include "ui/imgui/UiTheme.h"
#include "ui/imgui/imgui_draw_util.h"
#include "CubicSDR.h"
#include "AppFrame.h"
#include "AudioThread.h"
#include "FontScale.h"


#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace {

const float kHeaderH = 24.0f;
const float kFontPx = 15.0f;
const float kScrollW = 12.0f;

ModemProps::ArgKind kindFor(const ModemArgInfo &arg) {
    using Type = ModemArgInfo::Type;
    switch (arg.type) {
    case Type::BOOL:
        return ModemProps::ArgKind::Bool;
    case Type::INT:
        return ModemProps::ArgKind::Int;
    case Type::FLOAT:
        return ModemProps::ArgKind::Float;
    case Type::STRING:
        return arg.options.empty() ? ModemProps::ArgKind::Text : ModemProps::ArgKind::Enum;
    default:
        return ModemProps::ArgKind::None;
    }
}

ModemProps::GridRow *findRow(std::vector<ModemProps::GridRow> &rows, const std::string &key) {
    for (auto &row : rows) {
        if (row.key == key) {
            return &row;
        }
    }
    return nullptr;
}

bool enumCombo(const char *id, int *index, std::vector<std::string> &names) {
    return ImGui::Combo(
        id, index,
        [](void *data, int idx) -> const char * {
            auto *list = (std::vector<std::string> *)data;
            if (idx < 0 || idx >= (int)list->size()) {
                return "";
            }
            return (*list)[(size_t)idx].c_str();
        },
        &names, (int)names.size());
}

} // namespace

ModemPropsCanvas::ModemPropsCanvas() : PanelView() {
}

ModemPropsCanvas::~ModemPropsCanvas() = default;

void ModemPropsCanvas::initProperties(ModemArgInfoList newArgs, const DemodulatorInstancePtr &demodInstance) {
    demodContext = demodInstance;
    rows.clear();
    rebuildEpoch++;
    editingUI = false;

    if (!demodInstance) {
        title = "Modem Settings";
        return;
    }
    title = demodInstance->getDemodulatorType() + " Settings";

    if (!audioEnumerated) {
        audioEnumerated = true;
        std::vector<RtAudio::DeviceInfo> devices;
        AudioThread::enumerateDevices(devices);
        for (const auto &dev : devices) {
            if (dev.outputChannels) {
                audioOutputs.push_back({std::to_string(dev.ID), dev.name});
            }
        }
    }

    ModemProps::GridRow audio;
    audio.key = "._audio_output";
    audio.name = "Audio Out";
    audio.value = std::to_string(demodInstance->getOutputDevice());
    audio.description = "Set the current modem's audio output device.";
    audio.kind = ModemProps::ArgKind::Enum;
    for (const auto &dev : audioOutputs) {
        audio.options.push_back(dev.first);
        audio.optionNames.push_back(dev.second);
    }
    rows.push_back(audio);

    for (const auto &arg : newArgs) {
        ModemProps::ArgKind kind = kindFor(arg);
        if (kind == ModemProps::ArgKind::None) {
            continue;
        }
        ModemProps::GridRow row;
        row.key = arg.key;
        row.name = arg.name;
        row.value = arg.value;
        row.description = arg.description;
        row.kind = kind;
        row.hasRange = arg.range.minimum() != arg.range.maximum();
        row.rangeMin = arg.range.minimum();
        row.rangeMax = arg.range.maximum();
        row.options = arg.options;
        row.optionNames = arg.optionNames;
        rows.push_back(row);
    }

    for (auto &row : rows) {
        for (size_t i = 0; i < row.options.size(); i++) {
            row.displayNames.push_back(ModemProps::enumDisplayAt(row, (int)i));
        }
        std::strncpy(row.textBuf, row.value.c_str(), sizeof(row.textBuf) - 1);
        row.textBuf[sizeof(row.textBuf) - 1] = '\0';
        row.committedText = row.value;
        if (!ModemProps::parseIntValue(row.value, row.intValue)) {
            row.intValue = 0;
        }
        row.committedInt = row.intValue;
        if (!ModemProps::parseFloatValue(row.value, row.doubleValue)) {
            row.doubleValue = 0.0;
        }
        row.committedDouble = row.doubleValue;
        row.boolValue = row.value == "true";
        row.choiceIndex = ModemProps::enumIndexForValue(row, row.value);
    }
}

void ModemPropsCanvas::setCollapsed(bool state) {
    collapsed = state;
}

bool ModemPropsCanvas::isCollapsed() const {
    return collapsed;
}

void ModemPropsCanvas::updateTheme() {
}

int ModemPropsCanvas::collapsedWidth() const {
    double fs = FontScale::getScaleFactor();
    return (int)(28.0 * fs + 0.5);
}

int ModemPropsCanvas::expandedWidth() const {
    int steps = (int)FontScale::getScale() - (int)FontScale::Scale::SCALE_NORMAL;
    if (steps < 0) {
        steps = 0;
    }
    return 320 + 80 * steps;
}

void ModemPropsCanvas::commitRowValue(ModemProps::GridRow &row) {
    if (row.kind == ModemProps::ArgKind::Text) {
        ModemProps::CommitResult r = ModemProps::commitValue(row, row.textBuf);
        if (r.ok && r.value != row.committedText) {
            row.value = r.value;
            row.committedText = r.value;
            applyWrite(row.key, r.value);
        }
    } else if (row.kind == ModemProps::ArgKind::Int) {
        int v = ModemProps::clampIntValue(row.intValue, row);
        row.intValue = v;
        if (v != row.committedInt) {
            row.value = std::to_string(v);
            row.committedInt = v;
            applyWrite(row.key, row.value);
        }
    } else if (row.kind == ModemProps::ArgKind::Float) {
        double v = ModemProps::clampFloatValue(row.doubleValue, row);
        row.doubleValue = v;
        if (v != row.committedDouble) {
            row.value = ModemProps::formatFloatValue(v);
            row.committedDouble = v;
            applyWrite(row.key, row.value);
        }
    }
}

void ModemPropsCanvas::commitEditors() {
    for (auto &row : rows) {
        commitRowValue(row);
    }
}

void ModemPropsCanvas::applyWrite(const std::string &key, const std::string &value) {
    if (!demodContext || !demodContext->isActive()) {
        return;
    }
    if (key == "._audio_output") {
        try {
            demodContext->setOutputDevice(std::stoi(value));
        } catch (const std::exception &) {
            return;
        }
        for (const auto &row : rows) {
            if (row.key == key) {
                int sel = ModemProps::enumIndexForValue(row, value);
                if (sel >= 0 && (size_t)sel < row.optionNames.size()) {
                    GetCubicSDR().getAppFrame()->setScopeDeviceName(row.optionNames[(size_t)sel]);
                }
                break;
            }
        }
        return;
    }
    demodContext->writeModemSetting(key, value);
}

void ModemPropsCanvas::drawPropRow(ModemProps::GridRow &row, bool escNow, bool &anyHover) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(row.name.c_str());
    if (!row.description.empty() && ImGui::IsItemHovered()) {
        showHelpTip(row.description);
    }
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN);
    std::string id = "##mp" + row.key;
    std::string key = row.key;
    int epoch = rebuildEpoch;
    if (row.kind == ModemProps::ArgKind::Text) {
        bool done = ImGui::InputText(
            id.c_str(), row.textBuf, sizeof(ModemProps::GridRow::textBuf),
            ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemFocused() || ImGui::IsItemActive()) {
            editingUI = true;
        }
        if (done || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
            deferAction([this, key, epoch]() {
                if (epoch != rebuildEpoch) {
                    return;
                }
                ModemProps::GridRow *live = findRow(rows, key);
                if (live != nullptr) {
                    commitRowValue(*live);
                }
            });
        }
        if (ImGui::IsItemHovered()) {
            anyHover = true;
            requestCursor(SHELL_CURSOR_IBEAM);
            if (!row.description.empty()) {
                showHelpTip(row.description);
            }
        }
    } else if (row.kind == ModemProps::ArgKind::Int) {
        bool done = ImGui::InputInt(id.c_str(), &row.intValue, 1, 10, ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemFocused() || ImGui::IsItemActive()) {
            editingUI = true;
        }
        if (done || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
            deferAction([this, key, epoch]() {
                if (epoch != rebuildEpoch) {
                    return;
                }
                ModemProps::GridRow *live = findRow(rows, key);
                if (live != nullptr) {
                    commitRowValue(*live);
                }
            });
        }
        if (ImGui::IsItemHovered()) {
            anyHover = true;
            requestCursor(SHELL_CURSOR_IBEAM);
            if (!row.description.empty()) {
                showHelpTip(row.description);
            }
        }
    } else if (row.kind == ModemProps::ArgKind::Float) {
        bool done = ImGui::InputDouble(
            id.c_str(), &row.doubleValue, 0.0, 0.0, "%g", ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemFocused() || ImGui::IsItemActive()) {
            editingUI = true;
        }
        if (done || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
            deferAction([this, key, epoch]() {
                if (epoch != rebuildEpoch) {
                    return;
                }
                ModemProps::GridRow *live = findRow(rows, key);
                if (live != nullptr) {
                    commitRowValue(*live);
                }
            });
        }
        if (ImGui::IsItemHovered()) {
            anyHover = true;
            requestCursor(SHELL_CURSOR_IBEAM);
            if (!row.description.empty()) {
                showHelpTip(row.description);
            }
        }
    } else if (row.kind == ModemProps::ArgKind::Bool) {
        if (ImGui::Checkbox(id.c_str(), &row.boolValue)) {
            row.value = row.boolValue ? "true" : "false";
            std::string value = row.value;
            deferAction([this, key, value, epoch]() {
                if (epoch != rebuildEpoch) {
                    return;
                }
                if (findRow(rows, key) != nullptr) {
                    applyWrite(key, value);
                }
            });
        }
        if (ImGui::IsItemFocused() || ImGui::IsItemActive()) {
            editingUI = true;
        }
        if (ImGui::IsItemHovered()) {
            anyHover = true;
            requestCursor(SHELL_CURSOR_HAND);
            if (!row.description.empty()) {
                showHelpTip(row.description);
            }
        }
    } else if (row.kind == ModemProps::ArgKind::Enum) {
        if (enumCombo(id.c_str(), &row.choiceIndex, row.displayNames)
            && row.choiceIndex >= 0 && (size_t)row.choiceIndex < row.options.size()) {
            row.value = row.options[(size_t)row.choiceIndex];
            std::string value = row.value;
            deferAction([this, key, value, epoch]() {
                if (epoch != rebuildEpoch) {
                    return;
                }
                if (findRow(rows, key) != nullptr) {
                    applyWrite(key, value);
                }
            });
        }
        if (ImGui::IsItemFocused() || ImGui::IsItemActive()) {
            editingUI = true;
        }
        if (ImGui::IsItemHovered()) {
            anyHover = true;
            requestCursor(SHELL_CURSOR_HAND);
            if (!row.description.empty()) {
                showHelpTip(row.description);
            }
        }
    } else {
        ImGui::TextUnformatted(row.value.c_str());
    }
}

void ModemPropsCanvas::drawView(const BgfxEdges &edges, float /*mx*/, float my) {
    ViewSize size = viewSize();
    ImGui::SetNextWindowPos(viewOrigin(), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)size.x, (float)size.y), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
    ImGui::Begin("ModemProps", nullptr,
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
    ImU32 bgCol = packColor(bg.r, bg.g, bg.b);
    ImU32 headerCol = packColor(uiBtn.r, uiBtn.g, uiBtn.b);
    ImU32 textCol = packColor(text.r, text.g, text.b);

    float fs = (float)FontScale::getScaleFactor();
    float fontPx = kFontPx * fs;
    float headerH = kHeaderH * fs;
    float ox = origin.x;
    float oy = origin.y;
    float w = wsize.x;
    float h = wsize.y;
    float ly = my - oy;
    bool inPanel = isMouseInView();

    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), bgCol);

    bool escNow = false;
    for (int i = 0; i < edges.numKeys; i++) {
        if (edges.keys[i] == EditKey::Escape) {
            escNow = true;
        }
    }

    if (collapsed) {
        dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), headerCol);
        float triCx = ox + 11.0f * fs;
        float triCy = oy + 12.0f * fs;
        dl->AddTriangleFilled(ImVec2(triCx - 4.0f, triCy - 5.0f), ImVec2(triCx - 4.0f, triCy + 5.0f),
            ImVec2(triCx + 4.0f, triCy), textCol);
        drawVerticalText(dl, title.c_str(), ox + 7.0f * fs, oy + 24.0f * fs, fontPx, textCol);
        if (edges.leftPressed && inPanel) {
            collapsed = false;
        }
        editingUI = false;
        ImGui::End();
        ImGui::PopStyleVar(2);
        return;
    }

    if (edges.leftPressed && inPanel && ModemProps::hitHeader(ly, 0.0f, headerH, 0.0f)) {
        collapsed = !collapsed;
    }

    ImGui::PushFont(imguiSansFont(), fontPx);
    int themeColors = pushUiThemeColors();
    editingUI = false;
    bool anyHover = false;
    float padX = 8.0f * fs;
    float padTop = 6.0f * fs;
    if (h > headerH + padTop && w > 2.0f * padX) {
        ImGui::SetCursorPos(ImVec2(0.0f, headerH + padTop));
        if (ImGui::BeginChild("##mpprops", ImVec2(w, h - headerH - padTop),
                ImGuiChildFlags_None)) {
            ImGui::SetCursorPosX(padX);
            if (ImGui::BeginChild("##mpcontent", ImVec2(w - 2.0f * padX, 0.0f),
                    ImGuiChildFlags_AutoResizeY)) {
                if (ImGui::BeginTable("##mprows", 2, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("##mplabel", ImGuiTableColumnFlags_WidthFixed);
                    ImGui::TableSetupColumn("##mpcontrol", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::PushID(rebuildEpoch);
                    for (size_t i = 0; i < rows.size(); i++) {
                        drawPropRow(rows[i], escNow, anyHover);
                    }
                    ImGui::PopID();
                    ImGui::EndTable();
                }
            }
            ImGui::EndChild();
        }
        ImGui::EndChild();
    }
    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + headerH), headerCol);
    float triCx = ox + 12.0f * fs;
    float triCy = oy + headerH * 0.5f;
    dl->AddTriangleFilled(ImVec2(triCx - 5.0f, triCy - 3.0f), ImVec2(triCx + 5.0f, triCy - 3.0f),
        ImVec2(triCx, triCy + 4.0f), textCol);
    drawProportionalText(dl, title.c_str(), ox + 24.0f * fs, oy + headerH * 0.5f, fontPx,
        textCol, TextAlign::Left);
    if (!anyHover) {
        requestCursor(SHELL_CURSOR_ARROW);
    }
    ImGui::PopStyleColor(themeColors);
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopStyleVar(2);
}
