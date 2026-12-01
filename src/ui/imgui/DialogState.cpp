// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/DialogState.h"
#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include <cstdlib>
#include <cstring>

#include "CubicSDR.h"
#include "Frequency.h"

namespace {

const char *kFreqAllowed = "0123456789.MKGHZmkghz";
const char *kRangeAllowed = "0123456789.MKGHZmkghz-";

int charFilter(ImGuiInputTextCallbackData *data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
        const char *allowed = (const char *)data->UserData;
        if (allowed == nullptr) {
            return 0;
        }
        if (data->EventChar < 256 && std::strchr(allowed, (char)data->EventChar) != nullptr) {
            return 0;
        }
        return 1;
    }
    return 0;
}

} // namespace

DialogState &dialogState() {
    static DialogState state;
    return state;
}

void openDialog(FrequencyDialogTarget target, bool isLabel, DemodulatorInstancePtr demod,
    const std::string &title, const std::string &initial) {
    DialogState &ds = dialogState();
    ds.open = true;
    ds.isLabel = isLabel;
    ds.target = target;
    ds.title = title;
    ds.demod = demod;
    std::strncpy(ds.buf, initial.c_str(), sizeof(ds.buf) - 1);
    ds.buf[sizeof(ds.buf) - 1] = '\0';
    ds.focusField = true;
}

void closeDialog() {
    DialogState &ds = dialogState();
    ds.open = false;
    ds.demod.reset();
}

ConfirmState &confirmState() {
    static ConfirmState state;
    return state;
}

void openConfirm(const std::string &title, const std::string &message, std::function<void()> onOK) {
    ConfirmState &cs = confirmState();
    cs.open = true;
    cs.title = title;
    cs.message = message;
    cs.onOK = onOK;
    cs.focusOK = true;
}

void closeConfirm() {
    ConfirmState &cs = confirmState();
    cs.open = false;
    cs.onOK = nullptr;
}

PromptState &promptState() {
    static PromptState state;
    return state;
}

void openPrompt(const std::string &title, const std::string &message, const std::string &initial,
    bool intMode, long long intMin, long long intMax, std::function<void(const std::string &)> onSubmit) {
    PromptState &ps = promptState();
    ps.open = true;
    ps.title = title;
    ps.message = message;
    std::strncpy(ps.buf, initial.c_str(), sizeof(ps.buf) - 1);
    ps.buf[sizeof(ps.buf) - 1] = '\0';
    ps.focusField = true;
    ps.intMode = intMode;
    ps.intMin = intMin;
    ps.intMax = intMax;
    ps.onSubmit = onSubmit;
}

void closePrompt() {
    PromptState &ps = promptState();
    ps.open = false;
    ps.onSubmit = nullptr;
}

namespace {

bool parsePromptInt(const char *text, long long minVal, long long maxVal, long long &out) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    char *end = nullptr;
    long long value = std::strtoll(text, &end, 10);
    if (end == nullptr || *end != '\0') {
        return false;
    }
    if (value < minVal || value > maxVal) {
        return false;
    }
    out = value;
    return true;
}

int intFilter(ImGuiInputTextCallbackData *data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
        if (data->EventChar < 256
            && (data->EventChar == '-' || (data->EventChar >= '0' && data->EventChar <= '9'))) {
            return 0;
        }
        return 1;
    }
    return 0;
}

float maxLineWidth(const char *text) {
    float maxW = 0.0f;
    const char *p = text;
    while (*p != '\0') {
        const char *nl = std::strchr(p, '\n');
        const char *end = nl != nullptr ? nl : p + std::strlen(p);
        float lineW = ImGui::CalcTextSize(p, end).x;
        if (lineW > maxW) {
            maxW = lineW;
        }
        if (nl == nullptr) {
            break;
        }
        p = nl + 1;
    }
    return maxW;
}

} // namespace

DialogAction drawPromptOverlay(PromptState &ps, float ww, float wh) {
    if (!ps.open) {
        return DialogAction::None;
    }
    ImGui::PushFont(imguiMonoFont(), 18.0f);
    float w = ps.openWidth;
    if (ps.focusField || w <= 0.0f) {
        float titleW = ImGui::CalcTextSize(ps.title.c_str()).x;
        float msgW = maxLineWidth(ps.message.c_str());
        float contentW = ImGui::CalcTextSize(ps.buf).x;
        float maxW = titleW;
        if (msgW > maxW) {
            maxW = msgW;
        }
        if (contentW > maxW) {
            maxW = contentW;
        }
        w = maxW * 1.2f + 64.0f;
        if (w < 360.0f) {
            w = 360.0f;
        }
        if (w > ww - 40.0f) {
            w = ww - 40.0f;
        }
        ps.openWidth = w;
    }
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    bg->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(ww, wh), ImGui::GetColorU32(ImGuiCol_ModalWindowDimBg));
    if (ps.focusField) {
        ImGui::SetNextWindowPos(ImVec2((ww - w) * 0.5f, wh * 0.5f - 60.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(w, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowFocus();
    }
    bool keepOpen = true;
    DialogAction action = DialogAction::None;
    ImGuiWindowFlags modalFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
    bool begun = ImGui::Begin(ps.title.c_str(), &keepOpen, modalFlags);
    ImVec2 modalPos(0.0f, 0.0f);
    ImVec2 modalSize(0.0f, 0.0f);
    if (begun) {
        modalPos = ImGui::GetWindowPos();
        modalSize = ImGui::GetWindowSize();
        if (ps.focusField) {
            ImGui::SetKeyboardFocusHere();
            ps.focusField = false;
        }
        ImGui::TextWrapped("%s", ps.message.c_str());
        ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll;
        ImGuiInputTextCallback filter = nullptr;
        if (ps.intMode) {
            flags |= ImGuiInputTextFlags_CallbackCharFilter;
            filter = intFilter;
        }
        ImGui::SetNextItemWidth(w - 16.0f);
        bool done = ImGui::InputText("##in", ps.buf, sizeof(ps.buf), flags, filter);
        ImGui::TextDisabled("Enter applies, Escape cancels");
        if (done) {
            long long intVal = 0;
            if (!ps.intMode || parsePromptInt(ps.buf, ps.intMin, ps.intMax, intVal)) {
                action = DialogAction::Submitted;
                ps.open = false;
            }
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            action = DialogAction::Cancelled;
            closePrompt();
        } else if (!keepOpen) {
            action = DialogAction::Cancelled;
            closePrompt();
        }
    }
    ImGui::End();
    if (action == DialogAction::None && begun && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false)) {
        ImVec2 mp = ImGui::GetIO().MousePos;
        if (mp.x < modalPos.x || mp.y < modalPos.y || mp.x >= modalPos.x + modalSize.x
            || mp.y >= modalPos.y + modalSize.y) {
            action = DialogAction::Cancelled;
            closePrompt();
        }
    }
    ImGui::PopFont();
    return action;
}

DialogAction drawConfirmOverlay(ConfirmState &cs, float ww, float wh) {
    if (!cs.open) {
        return DialogAction::None;
    }
    ImGui::PushFont(imguiMonoFont(), 18.0f);
    float w = cs.openWidth;
    if (cs.focusOK || w <= 0.0f) {
        float maxW = ImGui::CalcTextSize(cs.title.c_str()).x;
        const char *p = cs.message.c_str();
        while (*p != '\0') {
            const char *nl = std::strchr(p, '\n');
            float lineW = ImGui::CalcTextSize(p, nl != nullptr ? nl : p + std::strlen(p)).x;
            if (lineW > maxW) {
                maxW = lineW;
            }
            if (nl == nullptr) {
                break;
            }
            p = nl + 1;
        }
        w = maxW * 1.2f + 64.0f;
        if (w < 360.0f) {
            w = 360.0f;
        }
        if (w > ww - 40.0f) {
            w = ww - 40.0f;
        }
        cs.openWidth = w;
    }
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    bg->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(ww, wh), ImGui::GetColorU32(ImGuiCol_ModalWindowDimBg));
    if (cs.focusOK) {
        ImGui::SetNextWindowPos(ImVec2((ww - w) * 0.5f, wh * 0.5f - 60.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(w, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowFocus();
    }
    bool keepOpen = true;
    DialogAction action = DialogAction::None;
    ImGuiWindowFlags modalFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
    bool begun = ImGui::Begin(cs.title.c_str(), &keepOpen, modalFlags);
    ImVec2 modalPos(0.0f, 0.0f);
    ImVec2 modalSize(0.0f, 0.0f);
    if (begun) {
        modalPos = ImGui::GetWindowPos();
        modalSize = ImGui::GetWindowSize();
        ImGui::TextWrapped("%s", cs.message.c_str());
        float btnW = (w - 16.0f - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        bool cancelPressed = ImGui::Button("Cancel", ImVec2(btnW, 0.0f));
        ImGui::SameLine();
        if (cs.focusOK) {
            ImGui::SetKeyboardFocusHere();
            cs.focusOK = false;
        }
        bool okPressed = ImGui::Button("OK", ImVec2(btnW, 0.0f));
        if (cancelPressed) {
            action = DialogAction::Cancelled;
            closeConfirm();
        } else if (okPressed || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            action = DialogAction::Submitted;
            cs.open = false;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            action = DialogAction::Cancelled;
            closeConfirm();
        } else if (!keepOpen) {
            action = DialogAction::Cancelled;
            closeConfirm();
        }
    }
    ImGui::End();
    if (action == DialogAction::None && begun && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false)) {
        ImVec2 mp = ImGui::GetIO().MousePos;
        if (mp.x < modalPos.x || mp.y < modalPos.y || mp.x >= modalPos.x + modalSize.x
            || mp.y >= modalPos.y + modalSize.y) {
            action = DialogAction::Cancelled;
            closeConfirm();
        }
    }
    ImGui::PopFont();
    return action;
}

DialogAction drawDialogOverlay(DialogState &ds, float ww, float wh) {
    if (!ds.open) {
        return DialogAction::None;
    }
    ImGui::PushFont(imguiMonoFont(), 18.0f);
    float w = ds.openWidth;
    if (ds.focusField || w <= 0.0f) {
        float titleW = ImGui::CalcTextSize(ds.title.c_str()).x;
        float contentW = ImGui::CalcTextSize(ds.buf).x;
        w = (titleW > contentW ? titleW : contentW) * 1.5f + 64.0f;
        if (w < 280.0f) {
            w = 280.0f;
        }
        if (w > ww - 40.0f) {
            w = ww - 40.0f;
        }
        ds.openWidth = w;
    }
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    bg->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(ww, wh), ImGui::GetColorU32(ImGuiCol_ModalWindowDimBg));
    if (ds.focusField) {
        ImGui::SetNextWindowPos(ImVec2((ww - w) * 0.5f, wh * 0.5f - 60.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(w, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowFocus();
    }
    bool keepOpen = true;
    DialogAction action = DialogAction::None;
    ImGuiWindowFlags modalFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
    bool begun = ImGui::Begin(ds.title.c_str(), &keepOpen, modalFlags);
    ImVec2 modalPos(0.0f, 0.0f);
    ImVec2 modalSize(0.0f, 0.0f);
    if (begun) {
        modalPos = ImGui::GetWindowPos();
        modalSize = ImGui::GetWindowSize();
        if (ds.focusField) {
            ImGui::SetKeyboardFocusHere();
            ds.focusField = false;
        }
        const char *allowed = nullptr;
        if (!ds.isLabel) {
            bool rangedTarget = (ds.target == FDIALOG_TARGET_DEFAULT || ds.target == FDIALOG_TARGET_CENTERFREQ)
                && !ds.demod;
            allowed = rangedTarget ? kRangeAllowed : kFreqAllowed;
        }
        ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll
            | ImGuiInputTextFlags_CallbackCharFilter;
        ImGui::SetNextItemWidth(w - 16.0f);
        bool done = ImGui::InputText("##in", ds.buf, sizeof(ds.buf), flags, charFilter, (void *)allowed);
        ImGui::TextDisabled("Enter applies, Escape cancels");
        if (done) {
            action = DialogAction::Submitted;
            ds.open = false;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            action = DialogAction::Cancelled;
            closeDialog();
        } else if (!keepOpen) {
            action = DialogAction::Cancelled;
            closeDialog();
        }
    }
    ImGui::End();
    if (action == DialogAction::None && begun && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false)) {
        ImVec2 mp = ImGui::GetIO().MousePos;
        if (mp.x < modalPos.x || mp.y < modalPos.y || mp.x >= modalPos.x + modalSize.x
            || mp.y >= modalPos.y + modalSize.y) {
            action = DialogAction::Cancelled;
            closeDialog();
        }
    }
    ImGui::PopFont();
    return action;
}

void applyDialogSubmit(const DialogState &ds) {
    std::string strValue(ds.buf);
    DemodulatorInstancePtr activeDemod = ds.demod;

    if (ds.isLabel) {
        if (activeDemod == nullptr) {
            return;
        }
        wxString value = wxString::FromUTF8(strValue.c_str());
        if (value != wxString(activeDemod->getDemodulatorType())) {
            activeDemod->setDemodulatorUserLabel(value.ToStdWstring());
        } else {
            activeDemod->setDemodulatorUserLabel(L"");
        }
        wxGetApp().getBookmarkMgr().updateActiveList();
        return;
    }

    std::string lastDemodType = activeDemod ? activeDemod->getDemodulatorType()
                                           : wxGetApp().getDemodMgr().getLastDemodulatorType();
    long long freq, freq2, freq_ctr, range_bw;
    double dblval;

    if (ds.target == FDIALOG_TARGET_DEFAULT || ds.target == FDIALOG_TARGET_FREQ
        || ds.target == FDIALOG_TARGET_CENTERFREQ) {
        bool ranged = false;
        size_t range_pos;
        std::string strValue2;
        if ((range_pos = strValue.find_first_of("-")) > 0) {
            strValue2 = strValue.substr(range_pos + 1);
            strValue = strValue.substr(0, range_pos);
            if (!activeDemod && strValue.length() && strValue2.length()) {
                if (ds.target == FDIALOG_TARGET_DEFAULT) {
                    ranged = true;
                } else if (ds.target == FDIALOG_TARGET_CENTERFREQ && range_pos != std::string::npos) {
                    ranged = true;
                }
            }
        }
        if (ranged) {
            freq = strToFrequency(strValue, FrequencyUnit::Auto);
            freq2 = strToFrequency(strValue2, FrequencyUnit::Auto);
        } else {
            freq = strToFrequency(strValue, FrequencyUnit::Auto);
        }
        if (activeDemod) {
            activeDemod->setFrequency(freq);
            activeDemod->updateLabel(freq);

            freq_ctr = wxGetApp().getFrequency();
            range_bw = wxGetApp().getSampleRate();

            if (freq_ctr - (range_bw / 2) > freq || freq_ctr + (range_bw / 2) < freq) {
                wxGetApp().setFrequency(freq);
            }
        } else {
            if (ranged && (freq || freq2)) {
                if (freq > freq2) {
                    std::swap(freq, freq2);
                }
                range_bw = (freq2 - freq);
                freq_ctr = freq + (range_bw / 2);
                if (range_bw > wxGetApp().getSampleRate()) {
                    range_bw = wxGetApp().getSampleRate();
                }
                if (range_bw < 30000) {
                    range_bw = 30000;
                }
                if (freq == freq2) {
                    wxGetApp().setFrequency(freq_ctr);
                    wxGetApp().getAppFrame()->setViewState();
                } else {
                    if (wxGetApp().getSampleRate() / 4 > range_bw) {
                        wxGetApp().setFrequency(freq_ctr + wxGetApp().getSampleRate() / 4);
                    } else {
                        wxGetApp().setFrequency(freq_ctr);
                    }
                    wxGetApp().getAppFrame()->setViewState(freq_ctr, range_bw);
                }
            } else {
                wxGetApp().setFrequency(freq);
            }
        }
    }
    if (ds.target == FDIALOG_TARGET_BANDWIDTH) {
        freq = strToFrequency(strValue, FrequencyUnit::kHz);
        if (lastDemodType == "USB" || lastDemodType == "LSB") {
            freq *= 2;
        }
        if (freq > CHANNELIZER_RATE_MAX) {
            freq = CHANNELIZER_RATE_MAX;
        }
        if (activeDemod) {
            activeDemod->setBandwidth(freq);
        } else {
            wxGetApp().getDemodMgr().setLastBandwidth(freq);
        }
    }
    if (ds.target == FDIALOG_TARGET_WATERFALL_LPS) {
        try {
            freq = std::stoi(strValue);
        } catch (const std::exception &) {
            return;
        }
        if (freq > 1024) {
            freq = 1024;
        }
        if (freq < 1) {
            freq = 1;
        }
        wxGetApp().getAppFrame()->setWaterfallLinesPerSecond(freq);
    }
    if (ds.target == FDIALOG_TARGET_SPECTRUM_AVG) {
        try {
            dblval = std::stod(strValue);
        } catch (const std::exception &) {
            return;
        }
        if (dblval > 0.99) {
            dblval = 0.99;
        }
        if (dblval < 0.1) {
            dblval = 0.1;
        }
        wxGetApp().getAppFrame()->setSpectrumAvgSpeed(dblval);
    }
    if (ds.target == FDIALOG_TARGET_GAIN) {
        try {
            freq = std::stoi(strValue);
        } catch (const std::exception &) {
            return;
        }
        SDRDeviceInfo *devInfo = wxGetApp().getDevice();
        std::string gainName = wxGetApp().getActiveGainEntry();
        if (gainName.empty()) {
            return;
        }
        SDRRangeMap gains = devInfo->getGains(SOAPY_SDR_RX, 0);
        if (freq > gains[gainName].maximum()) {
            freq = gains[gainName].maximum();
        }
        if (freq < gains[gainName].minimum()) {
            freq = gains[gainName].minimum();
        }
        wxGetApp().setGain(gainName, freq);
        wxGetApp().getAppFrame()->refreshGainUI();
    }
}
