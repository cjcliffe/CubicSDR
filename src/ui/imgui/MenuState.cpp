// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/MenuState.h"
#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include <sstream>

#include "AppFrame.h"
#include "AudioSinkFileThread.h"
#include "ColorTheme.h"
#include "CubicSDR.h"
#include "CubicSDRDefs.h"
#include "FontScale.h"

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

void menuItemCheck(const char *label, const char *shortcut, int id, bool checked,
    const std::function<void(std::function<void()>)> &defer) {
    if (ImGui::MenuItem(label, shortcut, checked)) {
        menuAction(id, defer);
    }
}

void menuHelp(const char *help) {
    if (help != nullptr && ImGui::IsItemHovered()) {
        menuState().statusText = help;
    }
}

void initAudioDefaults() {
    auto outputDevices = wxGetApp().getDemodMgr().getOutputDevices();
    unsigned int desired_rates[4] = {48000, 44100, 96000, 192000};
    for (auto &outputDevice : outputDevices) {
        unsigned int desired_rate = 0;
        unsigned int desired_rank = 5;
        for (unsigned int &sampleRate : outputDevice.second.sampleRates) {
            for (unsigned int i = 0; i < 4; i++) {
                if (desired_rates[i] == sampleRate && desired_rank > i) {
                    desired_rank = i;
                    desired_rate = sampleRate;
                }
            }
        }
        if (desired_rank > 4) {
            desired_rate = outputDevice.second.sampleRates.back();
        }
        AudioThread::deviceSampleRate[outputDevice.first] = desired_rate;
    }
}

} // namespace

void drawMenuStrip(float x, float y, float w, float h,
    const std::function<void(std::function<void()>)> &defer) {
    static bool audioInitDone = false;
    if (!audioInitDone && !wxGetApp().getDemodMgr().getOutputDevices().empty()) {
        initAudioDefaults();
        audioInitDone = true;
    }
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
        if (ImGui::BeginMenu("Display")) {
            anyOpen = true;
            AppFrame *frame = wxGetApp().getAppFrame();
            int fontScale = FontScale::getScale();
            if (ImGui::BeginMenu("Text Size")) {
                menuItemCheck("Default", nullptr, wxID_DISPLAY_BASE,
                    FontScale::SCALE_NORMAL == fontScale, defer);
                menuItemCheck("1.5x", nullptr, wxID_DISPLAY_BASE + 1,
                    FontScale::SCALE_MEDIUM == fontScale, defer);
                menuItemCheck("2.0x", nullptr, wxID_DISPLAY_BASE + 2,
                    FontScale::SCALE_LARGE == fontScale, defer);
                ImGui::EndMenu();
            }
            int themeId = ThemeMgr::mgr.getTheme();
            if (ImGui::BeginMenu("Color Scheme")) {
                menuItemCheck("Default", nullptr, wxID_THEME_DEFAULT, themeId == COLOR_THEME_DEFAULT,
                    defer);
                menuItemCheck("Default (Jet Waterfall)", nullptr, wxID_THEME_DEFAULT_JET,
                    themeId == COLOR_THEME_DEFAULT_JET, defer);
                menuItemCheck(
                    "RADAR", nullptr, wxID_THEME_RADAR, themeId == COLOR_THEME_RADAR, defer);
                menuItemCheck(
                    "Black & White", nullptr, wxID_THEME_BW, themeId == COLOR_THEME_BW, defer);
                menuItemCheck("Sharp", nullptr, wxID_THEME_SHARP, themeId == COLOR_THEME_SHARP, defer);
                menuItemCheck("Rad", nullptr, wxID_THEME_RAD, themeId == COLOR_THEME_RAD, defer);
                menuItemCheck("Touch", nullptr, wxID_THEME_TOUCH, themeId == COLOR_THEME_TOUCH, defer);
                menuItemCheck("HD", nullptr, wxID_THEME_HD, themeId == COLOR_THEME_HD, defer);
                ImGui::EndMenu();
            }
            menuItemCheck("Hide Bookmarks", "Ctrl+B", wxID_DISPLAY_BOOKMARKS,
                !frame->isBookmarksPanelVisible(), defer);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Recording")) {
            anyOpen = true;
            AppFrame *frame = wxGetApp().getAppFrame();
            std::string recPath = wxGetApp().getConfig()->getRecordingPath();
            if (recPath.length() > 32) {
                recPath = "..." + recPath.substr(recPath.length() - 32, 32);
            }
            std::string pathLabel = frame
                                        ->getSettingsLabel(
                                            "Set Recording Path", recPath.empty() ? "<Not Set>" : recPath)
                                        .ToStdString();
            menuItem(pathLabel.c_str(), nullptr, wxID_RECORDING_PATH, defer);
            ImGui::Separator();
            int squelchOpt = wxGetApp().getConfig()->getRecordingSquelchOption();
            std::string squelchWord = "Record Silence";
            if (squelchOpt == AudioSinkFileThread::SQUELCH_SKIP_SILENCE) {
                squelchWord = "Skip Silence";
            } else if (squelchOpt == AudioSinkFileThread::SQUELCH_RECORD_ALWAYS) {
                squelchWord = "Record Always";
            }
            std::string squelchLabel =
                frame->getSettingsLabel("Squelch", squelchWord).ToStdString();
            if (ImGui::BeginMenu(squelchLabel.c_str())) {
                menuItemCheck("Record Silence", nullptr, wxID_RECORDING_SQUELCH_SILENCE,
                    squelchOpt == AudioSinkFileThread::SQUELCH_RECORD_SILENCE, defer);
                menuHelp(
                    "Record below squelch-break audio as silence, i.e records as the user may hear.");
                menuItemCheck("Skip Silence", nullptr, wxID_RECORDING_SQUELCH_SKIP,
                    squelchOpt == AudioSinkFileThread::SQUELCH_SKIP_SILENCE, defer);
                menuHelp("Do not record below squelch-break audio, i.e squelch-break audio parts are packed "
                         "together.");
                menuItemCheck("Record Always", nullptr, wxID_RECORDING_SQUELCH_ALWAYS,
                    squelchOpt == AudioSinkFileThread::SQUELCH_RECORD_ALWAYS, defer);
                menuHelp("Record everything irrespective of the squelch level.");
                ImGui::EndMenu();
            }
            int fileLimit = wxGetApp().getConfig()->getRecordingFileTimeLimit();
            std::string limitLabel;
            if (fileLimit <= 0) {
                limitLabel = frame->getSettingsLabel("File time limit", "<Not Set>").ToStdString();
            } else {
                limitLabel = frame->getSettingsLabel("File time limit", std::to_string(fileLimit), "s")
                                 .ToStdString();
            }
            menuItem(limitLabel.c_str(), nullptr, wxID_RECORDING_FILE_TIME_LIMIT, defer);
            menuHelp("Creates a new file automatically, each time the recording lasts longer than the "
                     "limit, named according to the current time.");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Audio Sample Rate")) {
            anyOpen = true;
            auto outputDevices = wxGetApp().getDemodMgr().getOutputDevices();
            for (auto &outputDevice : outputDevices) {
                int menu_id =
                    wxID_AUDIO_BANDWIDTH_BASE + wxID_AUDIO_DEVICE_MULTIPLIER * outputDevice.first;
                if (ImGui::BeginMenu(outputDevice.second.name.c_str())) {
                    int j = 0;
                    for (auto srate : outputDevice.second.sampleRates) {
                        std::stringstream srateName;
                        srateName << ((float)srate / 1000.0f) << "kHz";
                        menuItemCheck(srateName.str().c_str(), nullptr, menu_id + j,
                            (int)srate == AudioThread::deviceSampleRate[outputDevice.first], defer);
                        j++;
                    }
                    ImGui::EndMenu();
                }
            }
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
