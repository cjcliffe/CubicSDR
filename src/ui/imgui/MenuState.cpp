// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/MenuState.h"

#include "ui/imgui/UiTheme.h"
#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include <set>
#include <sstream>

#include "AppFrame.h"
#include "ui/imgui/DeviceDialogState.h"
#include "AudioMixer.h"
#include "AudioSinkFileThread.h"
#include "ColorTheme.h"
#include "CubicSDR.h"
#include "CubicSDRDefs.h"
#include "FontScale.h"
#include "Frequency.h"

#ifdef USE_HAMLIB
#include "RigThread.h"
#endif

MenuState &menuState() {
    static MenuState state;
    return state;
}

namespace {

using Kind = MenuActionKind;

const unsigned int kLatencyFrameLevels[] = {512, 1024, 2048, 4096};
const int kLatencyFrameCount = 4;

int latencyIndexForFrames(int frames) {
    for (int i = 0; i < kLatencyFrameCount; i++) {
        if ((int)kLatencyFrameLevels[i] == frames) {
            return i;
        }
    }
    return 1;
}

int latencyLabelRate() {
    auto active = GetCubicSDR().getDemodMgr().getCurrentModem();
    if (active) {
        auto found = AudioThread::deviceSampleRate.find(active->getOutputDevice());
        if (found != AudioThread::deviceSampleRate.end() && found->second > 0) {
            return found->second;
        }
    }
    return 48000;
}

void menuAction(MenuAction action, const std::function<void(std::function<void()>)> &defer) {
    defer([action]() { GetCubicSDR().getAppFrame()->dispatchMenuAction(action); });
}

void menuItem(const char *label, const char *shortcut, MenuAction action,
    const std::function<void(std::function<void()>)> &defer) {
    if (ImGui::MenuItem(label, shortcut)) {
        menuAction(action, defer);
    }
}

void menuItemCheck(const char *label, const char *shortcut, MenuAction action, bool checked,
    const std::function<void(std::function<void()>)> &defer) {
    if (ImGui::MenuItem(label, shortcut, checked)) {
        menuAction(action, defer);
    }
}

void menuHelp(const char *help) {
    if (help != nullptr && *help != '\0' && ImGui::IsItemHovered()) {
        menuState().statusText = help;
    }
}

void takeSettingsSnapshot(AppFrame *frame, SDRDeviceInfo *dev) {
    MenuState &ms = menuState();
    ms.settingsSnap = DeviceMenuSnapshot();
    SoapySDR::Device *soapyDev = dev->getSoapyDevice();
    for (const SoapySDR::ArgInfo &arg : frame->getMenuSettingArgs()) {
        ms.settingsSnap.settingValues[arg.key] = soapyDev->readSetting(arg.key);
    }
    if (dev->getAntennaNames(SOAPY_SDR_TX, 0).size() > 1) {
        ms.settingsSnap.txVisible = true;
        ms.settingsSnap.txCurrent = dev->getAntennaName(SOAPY_SDR_TX, 0);
    }
    ms.settingsSnap.hasCorr = dev->hasCORR(SOAPY_SDR_RX, 0);
    ms.settingsSnap.hasGains = !soapyDev->listGains(SOAPY_SDR_RX, 0).empty();
}

void initAudioDefaults() {
    auto outputDevices = GetCubicSDR().getDemodMgr().getOutputDevices();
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
    if (!audioInitDone && !GetCubicSDR().getDemodMgr().getOutputDevices().empty()) {
        initAudioDefaults();
        audioInitDone = true;
    }
    ImGui::PushFont(imguiSansFont(), 15.0f);
    int themeColors = pushUiThemeColors();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(32.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    bool begun = ImGui::Begin("##menustrip", nullptr,
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
            | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar);
    bool anyOpen = false;
    if (begun && ImGui::BeginMenuBar()) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
        ImGui::BeginDisabled(anyOverlayOpen());
        if (ImGui::BeginMenu("File")) {
            anyOpen = true;
#ifdef CUBICSDR_ENABLE_ABOUT_DIALOG
            std::string aboutLabel = std::string("About ") + CUBICSDR_INSTALL_NAME;
            menuItem(aboutLabel.c_str(), nullptr, MenuAction{Kind::About}, defer);
#endif
            menuItem("SDR Devices", "Ctrl+D", MenuAction{Kind::SdrDevices}, defer);
            ImGui::Separator();
            menuItem("Stop / Start Device", nullptr, MenuAction{Kind::SdrStartStop}, defer);
            ImGui::Separator();
            if (ImGui::BeginMenu("Session")) {
                menuItem("Open Session", "Ctrl+O", MenuAction{Kind::SessionOpen}, defer);
                menuItem("Save Session", "Ctrl+S", MenuAction{Kind::SessionSave}, defer);
                menuItem("Save Session As..", "Ctrl+A", MenuAction{Kind::SessionSaveAs}, defer);
                ImGui::Separator();
                menuItem("Reset Session", nullptr, MenuAction{Kind::SessionReset}, defer);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::BeginMenu("Bookmarks")) {
                menuItem("Open Bookmarks", nullptr, MenuAction{Kind::BookmarksOpen}, defer);
                menuItem("Save Bookmarks", nullptr, MenuAction{Kind::BookmarksSave}, defer);
                menuItem("Save Bookmarks As..", nullptr, MenuAction{Kind::BookmarksSaveAs}, defer);
                ImGui::Separator();
                menuItem("Reset Bookmarks", nullptr, MenuAction{Kind::BookmarksReset}, defer);
                ImGui::EndMenu();
            }
            ImGui::Separator();
            menuItem("Close", nullptr, MenuAction{Kind::Close}, defer);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Settings")) {
            anyOpen = true;
            AppFrame *frame = GetCubicSDR().getAppFrame();
            SDRDeviceInfo *menuDev = frame->getMenuDeviceInfo();
            if (!menuState().settingsWasOpen) {
                if (menuDev != nullptr) {
                    takeSettingsSnapshot(frame, menuDev);
                }
                menuState().settingsWasOpen = true;
            }
            DeviceMenuSnapshot &snap = menuState().settingsSnap;
            menuItemCheck("Show Hover Tips", nullptr, MenuAction{Kind::Tips},
                GetCubicSDR().getConfig()->getShowTips(), defer);
            menuItemCheck("Show Demod Popups", nullptr, MenuAction{Kind::DemodPopups},
                GetCubicSDR().getConfig()->getShowDemodPopups(), defer);
            AppConfig::FrameRateEnum frameRate = GetCubicSDR().getConfig()->getFrameRate();
            std::string frameWord = frameRate == AppConfig::FRAME_HIGH
                ? "High (60 fps)"
                : (frameRate == AppConfig::FRAME_LOW ? "Low (15 fps)" : "Normal (30 fps)");
            std::string frameLabel =
                frame->getSettingsLabel("Frame Rate", frameWord);
            if (ImGui::BeginMenu(frameLabel.c_str())) {
                menuItemCheck("High (60 fps)", nullptr,
                    MenuAction{Kind::FrameRate, (int)AppConfig::FRAME_HIGH},
                    frameRate == AppConfig::FRAME_HIGH, defer);
                menuItemCheck("Normal (30 fps)", nullptr,
                    MenuAction{Kind::FrameRate, (int)AppConfig::FRAME_NORMAL},
                    frameRate == AppConfig::FRAME_NORMAL, defer);
                menuItemCheck("Low (15 fps)", nullptr,
                    MenuAction{Kind::FrameRate, (int)AppConfig::FRAME_LOW},
                    frameRate == AppConfig::FRAME_LOW, defer);
                ImGui::EndMenu();
            }
            int fftSize = GetCubicSDR().getConfig()->getSpectrumFFTSize();
            int fftChecked = fftSize == 8192 ? 3 : (fftSize == 4096 ? 2 : (fftSize == 1024 ? 0 : 1));
            const char *fftWords[] = {"1024", "2048", "4096", "8192"};
            const int fftSizes[] = {1024, 2048, 4096, 8192};
            std::string fftLabel =
                frame->getSettingsLabel("Spectrum FFT Size", fftWords[fftChecked]);
            if (ImGui::BeginMenu(fftLabel.c_str())) {
                for (int i = 0; i < 4; i++) {
                    menuItemCheck(fftWords[i], nullptr, MenuAction{Kind::FftSize, fftSizes[i]},
                        i == fftChecked, defer);
                }
                ImGui::EndMenu();
            }
            AppConfig::DspModeEnum dspMode = GetCubicSDR().getConfig()->getDspMode();
            std::string dspWord = dspMode == AppConfig::DSP_ENHANCED ? "Enhanced" : "Normal";
            std::string dspLabel = frame->getSettingsLabel("DSP", dspWord);
            if (ImGui::BeginMenu(dspLabel.c_str())) {
                menuItemCheck("Enhanced", nullptr,
                    MenuAction{Kind::DspMode, (int)AppConfig::DSP_ENHANCED},
                    dspMode == AppConfig::DSP_ENHANCED, defer);
                menuItemCheck("Normal", nullptr, MenuAction{Kind::DspMode, (int)AppConfig::DSP_NORMAL},
                    dspMode == AppConfig::DSP_NORMAL, defer);
                ImGui::EndMenu();
            }
            bool pacing = GetCubicSDR().getConfig()->getStreamPacing();
            std::string pacingLabel =
                frame->getSettingsLabel("Pacing", pacing ? "On" : "Off");
            if (ImGui::BeginMenu(pacingLabel.c_str())) {
                menuItemCheck(
                    "On", nullptr, MenuAction{Kind::Pacing, 1}, pacing, defer);
                menuItemCheck(
                    "Off", nullptr, MenuAction{Kind::Pacing, 0}, !pacing, defer);
                ImGui::EndMenu();
            }
            int latencyRate = latencyLabelRate();
            int latencyIdx = latencyIndexForFrames(GetCubicSDR().getConfig()->getAudioBufferFrames());
            std::string latencyLabel = frame
                                           ->getSettingsLabel("Latency",
                                               AudioMixer::formatLatencyLabel(
                                                   kLatencyFrameLevels[latencyIdx], latencyRate))
                                           ;
            if (ImGui::BeginMenu(latencyLabel.c_str())) {
                for (int i = 0; i < kLatencyFrameCount; i++) {
                    std::string opt =
                        AudioMixer::formatLatencyLabel(kLatencyFrameLevels[i], latencyRate);
                    menuItemCheck(opt.c_str(), nullptr,
                        MenuAction{Kind::LatencyFrames, (int)kLatencyFrameLevels[i]},
                        i == latencyIdx, defer);
                }
                ImGui::EndMenu();
            }
            if (menuDev != nullptr) {
                ImGui::Separator();
                std::string dbLabel = frame
                                          ->getSettingsLabel("Power Level Offset",
                                              std::to_string(GetCubicSDR().getConfig()->getDBOffset()),
                                              "dB")
                                          ;
                menuItem(dbLabel.c_str(), nullptr, MenuAction{Kind::DbOffset}, defer);
                std::string freqLabel = frame
                                            ->getSettingsLabel("Frequency Offset",
                                                std::to_string(GetCubicSDR().getOffset() / 1000), "kHz")
                                            ;
                menuItem(freqLabel.c_str(), nullptr, MenuAction{Kind::FreqOffset}, defer);
                if (snap.hasCorr) {
                    std::string ppmLabel = frame
                                               ->getSettingsLabel(
                                                   "Device PPM", std::to_string(GetCubicSDR().getPPM()),
                                                   "ppm")
                                               ;
                    menuItem(ppmLabel.c_str(), nullptr, MenuAction{Kind::SetPpm}, defer);
                }
                if (menuDev->getDriver() != "rtlsdr") {
                    menuItemCheck("I/Q Swap", nullptr, MenuAction{Kind::IqSwap},
                        GetCubicSDR().getSDRThread()->getIQSwap(), defer);
                }
                if (snap.hasGains) {
                    bool agcChecked =
                        GetCubicSDR().getDevice() == nullptr ? true : GetCubicSDR().getAGCMode();
                    menuItemCheck(
                        "Automatic Gain", nullptr, MenuAction{Kind::Agc}, agcChecked, defer);
                }
                const std::vector<std::string> &antennaNames = frame->getMenuAntennaNames();
                if (antennaNames.size() > 1) {
                    ImGui::Separator();
                    std::string currentAntenna = GetCubicSDR().getAntennaName();
                    bool matched = false;
                    for (const std::string &name : antennaNames) {
                        if (name == currentAntenna) {
                            matched = true;
                            break;
                        }
                    }
                    std::string antennaLabel = matched
                        ? frame->getSettingsLabel("Antenna", currentAntenna)
                        : "Antenna";
                    if (ImGui::BeginMenu(antennaLabel.c_str())) {
                        for (size_t i = 0; i < antennaNames.size(); i++) {
                            menuItemCheck(antennaNames[i].c_str(), nullptr,
                                MenuAction::antenna(antennaNames[i]),
                                antennaNames[i] == currentAntenna, defer);
                        }
                        ImGui::EndMenu();
                    }
                }
                if (snap.txVisible) {
                    ImGui::Separator();
                    std::string txLabel =
                        frame->getSettingsLabel("TX Antenna", snap.txCurrent);
                    ImGui::MenuItem(txLabel.c_str(), nullptr, false, false);
                }
                const SoapySDR::ArgInfoList &settingArgs = frame->getMenuSettingArgs();
                if (!settingArgs.empty()) {
                    ImGui::Separator();
                }
                for (const SoapySDR::ArgInfo &arg : settingArgs) {
                    std::string currentVal;
                    auto found = snap.settingValues.find(arg.key);
                    if (found != snap.settingValues.end()) {
                        currentVal = found->second;
                    }
                    if (arg.type == SoapySDR::ArgInfo::BOOL) {
                        menuItemCheck(arg.name.c_str(), nullptr, MenuAction::setting(arg.key),
                            currentVal == "true", defer);
                        menuHelp(arg.description.c_str());
                    } else if (arg.type == SoapySDR::ArgInfo::INT
                        || arg.type == SoapySDR::ArgInfo::FLOAT) {
                        std::string itemLabel =
                            frame->getSettingsLabel(arg.name, currentVal, arg.units);
                        menuItem(itemLabel.c_str(), nullptr, MenuAction::setting(arg.key), defer);
                        menuHelp(arg.description.c_str());
                    } else if (arg.type == SoapySDR::ArgInfo::STRING) {
                        if (!arg.options.empty()) {
                            std::string subLabel = frame
                                                       ->getSettingsLabel(
                                                           arg.name, currentVal, arg.units)
                                                       ;
                            if (ImGui::BeginMenu(subLabel.c_str())) {
                                for (size_t j = 0; j < arg.options.size(); j++) {
                                    std::string displayName = arg.options[j];
                                    if (!arg.optionNames.empty()) {
                                        displayName = arg.optionNames[j];
                                    }
                                    menuItemCheck(displayName.c_str(), nullptr,
                                        MenuAction::setting(arg.key, (int)j),
                                        currentVal == arg.options[j], defer);
                                }
                                ImGui::EndMenu();
                            }
                            menuHelp(arg.description.c_str());
                        } else {
                            std::string itemLabel = frame
                                                        ->getSettingsLabel(
                                                            arg.name, currentVal, arg.units)
                                                        ;
                            menuItem(itemLabel.c_str(), nullptr, MenuAction::setting(arg.key),
                                defer);
                            menuHelp(arg.description.c_str());
                        }
                    }
                }
            }
            ImGui::EndMenu();
        } else {
            menuState().settingsWasOpen = false;
        }
        if (ImGui::BeginMenu("Sample Rate")) {
            anyOpen = true;
            AppFrame *frame = GetCubicSDR().getAppFrame();
            const std::vector<long> &rates = frame->getMenuSampleRates();
            if (rates.empty()) {
                ImGui::MenuItem("(No Device)", nullptr, false, false);
            } else {
                long current = GetCubicSDR().getSampleRate();
                bool anyMatch = false;
                for (size_t i = 0; i < rates.size(); i++) {
                    bool match = (current == rates[i]);
                    anyMatch = anyMatch || match;
                    menuItemCheck(frequencyToStr(rates[i]).c_str(), nullptr,
                        MenuAction{Kind::SampleRateIndex, (int)i}, match, defer);
                }
                long manual = frame->getMenuManualSampleRate();
                std::string manualLabel =
                    manual <= 0 ? "Manual :  N/A" : "Manual :  " + frequencyToStr(manual);
                ImGui::BeginDisabled(manual <= 0);
                menuItemCheck(manualLabel.c_str(), nullptr,
                    MenuAction{Kind::SampleRateManual}, !anyMatch, defer);
                ImGui::EndDisabled();
                ImGui::Separator();
                menuItem("Manual Entry...", nullptr, MenuAction{Kind::SampleRateManualDialog}, defer);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Audio Sample Rate")) {
            anyOpen = true;
            auto outputDevices = GetCubicSDR().getDemodMgr().getOutputDevices();
            for (auto &outputDevice : outputDevices) {
                if (ImGui::BeginMenu(outputDevice.second.name.c_str())) {
                    for (auto srate : outputDevice.second.sampleRates) {
                        std::stringstream srateName;
                        srateName << ((float)srate / 1000.0f) << "kHz";
                        menuItemCheck(srateName.str().c_str(), nullptr,
                            MenuAction{Kind::AudioRate, outputDevice.first, (int)srate},
                            (int)srate == AudioThread::deviceSampleRate[outputDevice.first], defer);
                    }
                    ImGui::EndMenu();
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Recording")) {
            anyOpen = true;
            AppFrame *frame = GetCubicSDR().getAppFrame();
            std::string recPath = GetCubicSDR().getConfig()->getRecordingPath();
            if (recPath.length() > 32) {
                recPath = "..." + recPath.substr(recPath.length() - 32, 32);
            }
            std::string pathLabel = frame
                                        ->getSettingsLabel(
                                            "Set Recording Path", recPath.empty() ? "<Not Set>" : recPath)
                                        ;
            menuItem(pathLabel.c_str(), nullptr, MenuAction{Kind::RecordingPath}, defer);
            menuItemCheck("Record I/Q", nullptr, MenuAction{Kind::IQRecord},
                GetCubicSDR().getIQRecorder() != nullptr, defer);
            menuHelp("Record the full device bandwidth as 16-bit I/Q in a SigMF file.");
            menuItem(GetCubicSDR().isPlayingIQ() ? "Stop I/Q Playback" : "Play I/Q Recording...", nullptr,
                MenuAction{Kind::IQPlay}, defer);
            menuHelp("Play a SigMF recording as if it were a live device.");
            ImGui::Separator();
            int squelchOpt = GetCubicSDR().getConfig()->getRecordingSquelchOption();
            std::string squelchWord = "Record Silence";
            if (squelchOpt == AudioSinkFileThread::SQUELCH_SKIP_SILENCE) {
                squelchWord = "Skip Silence";
            } else if (squelchOpt == AudioSinkFileThread::SQUELCH_RECORD_ALWAYS) {
                squelchWord = "Record Always";
            }
            std::string squelchLabel =
                frame->getSettingsLabel("Squelch", squelchWord);
            if (ImGui::BeginMenu(squelchLabel.c_str())) {
                menuItemCheck("Record Silence", nullptr, MenuAction{Kind::SquelchSilence},
                    squelchOpt == AudioSinkFileThread::SQUELCH_RECORD_SILENCE, defer);
                menuHelp(
                    "Record below squelch-break audio as silence, i.e records as the user may hear.");
                menuItemCheck("Skip Silence", nullptr, MenuAction{Kind::SquelchSkip},
                    squelchOpt == AudioSinkFileThread::SQUELCH_SKIP_SILENCE, defer);
                menuHelp("Do not record below squelch-break audio, i.e squelch-break audio parts are packed "
                         "together.");
                menuItemCheck("Record Always", nullptr, MenuAction{Kind::SquelchAlways},
                    squelchOpt == AudioSinkFileThread::SQUELCH_RECORD_ALWAYS, defer);
                menuHelp("Record everything irrespective of the squelch level.");
                ImGui::EndMenu();
            }
            int fileLimit = GetCubicSDR().getConfig()->getRecordingFileTimeLimit();
            std::string limitLabel;
            if (fileLimit <= 0) {
                limitLabel = frame->getSettingsLabel("File time limit", "<Not Set>");
            } else {
                limitLabel =
                    frame->getSettingsLabel("File time limit", std::to_string(fileLimit), "s");
            }
            menuItem(limitLabel.c_str(), nullptr, MenuAction{Kind::FileTimeLimit}, defer);
            menuHelp("Creates a new file automatically, each time the recording lasts longer than the "
                     "limit, named according to the current time.");
            ImGui::EndMenu();
        }
#ifdef USE_HAMLIB
        if (ImGui::BeginMenu("Rig Control")) {
            anyOpen = true;
            AppFrame *frame = GetCubicSDR().getAppFrame();
            menuItemCheck("Enable Rig", nullptr, MenuAction{Kind::RigToggle},
                frame->getMenuRigEnableWanted(), defer);
            menuItem("SDR-IF", nullptr, MenuAction{Kind::RigSdrIf}, defer);
            bool rigActive = GetCubicSDR().rigIsActive();
            bool controlMode = rigActive ? GetCubicSDR().getRigThread()->getControlMode()
                                         : GetCubicSDR().getConfig()->getRigControlMode();
            bool followMode = rigActive ? GetCubicSDR().getRigThread()->getFollowMode()
                                        : GetCubicSDR().getConfig()->getRigFollowMode();
            bool centerLock = rigActive ? GetCubicSDR().getRigThread()->getCenterLock()
                                        : GetCubicSDR().getConfig()->getRigCenterLock();
            bool followModem = rigActive ? GetCubicSDR().getRigThread()->getFollowModem()
                                         : GetCubicSDR().getConfig()->getRigFollowModem();
            menuItemCheck("Control Rig", nullptr, MenuAction{Kind::RigControl}, controlMode, defer);
            menuItemCheck("Follow Rig", nullptr, MenuAction{Kind::RigFollow}, followMode, defer);
            menuItemCheck(
                "Floating Center", nullptr, MenuAction{Kind::RigCenterLock}, centerLock, defer);
            menuItemCheck(
                "Track Modem", nullptr, MenuAction{Kind::RigFollowModem}, followModem, defer);
            RigList &rl = RigThread::enumerate();
            std::map<std::string, int> mfgCount;
            for (auto ri : rl) {
                mfgCount[ri->mfg_name]++;
            }
            if (ImGui::BeginMenu("Model")) {
                std::set<std::string> doneMfg;
                for (size_t k = 0; k < rl.size(); k++) {
                    std::string mfg(rl[k]->mfg_name);
                    if (mfgCount[mfg] > 1) {
                        if (doneMfg.find(mfg) != doneMfg.end()) {
                            continue;
                        }
                        doneMfg.insert(mfg);
                        if (ImGui::BeginMenu(mfg.c_str())) {
                            for (size_t j = 0; j < rl.size(); j++) {
                                if (std::string(rl[j]->mfg_name) != mfg) {
                                    continue;
                                }
                                std::string modelString = mfg + " " + rl[j]->model_name;
                                menuItemCheck(modelString.c_str(), nullptr,
                                    MenuAction{Kind::RigModel, (int)rl[j]->rig_model},
                                    frame->getMenuRigModel() == rl[j]->rig_model, defer);
                                menuHelp(rl[j]->copyright);
                            }
                            ImGui::EndMenu();
                        }
                    } else {
                        std::string modelString = mfg + " " + rl[k]->model_name;
                        menuItemCheck(modelString.c_str(), nullptr,
                            MenuAction{Kind::RigModel, (int)rl[k]->rig_model},
                            frame->getMenuRigModel() == rl[k]->rig_model, defer);
                        menuHelp(rl[k]->copyright);
                    }
                }
                ImGui::EndMenu();
            }
            const std::vector<int> &serialRates = frame->getMenuRigSerialRates();
            if (ImGui::BeginMenu("Serial Rate")) {
                for (size_t i = 0; i < serialRates.size(); i++) {
                    std::string rateString = std::to_string(serialRates[i]) + " baud";
                    menuItemCheck(rateString.c_str(), nullptr,
                        MenuAction{Kind::RigSerial, serialRates[i]},
                        frame->getMenuRigSerialRate() == serialRates[i], defer);
                }
                ImGui::EndMenu();
            }
            menuItem("Control Port", nullptr, MenuAction{Kind::RigPort}, defer);
            ImGui::EndMenu();
        }
#endif
        if (ImGui::BeginMenu("Display")) {
            anyOpen = true;
            AppFrame *frame = GetCubicSDR().getAppFrame();
            int fontScale = FontScale::getScale();
            if (ImGui::BeginMenu("Text Size")) {
                menuItemCheck("Default", nullptr,
                    MenuAction{Kind::FontScale, FontScale::SCALE_NORMAL},
                    FontScale::SCALE_NORMAL == fontScale, defer);
                menuItemCheck("1.5x", nullptr, MenuAction{Kind::FontScale, FontScale::SCALE_MEDIUM},
                    FontScale::SCALE_MEDIUM == fontScale, defer);
                menuItemCheck("2.0x", nullptr, MenuAction{Kind::FontScale, FontScale::SCALE_LARGE},
                    FontScale::SCALE_LARGE == fontScale, defer);
                ImGui::EndMenu();
            }
            int themeId = ThemeMgr::mgr.getTheme();
            if (ImGui::BeginMenu("Color Scheme")) {
                menuItemCheck("Default", nullptr, MenuAction{Kind::Theme, COLOR_THEME_DEFAULT},
                    themeId == COLOR_THEME_DEFAULT, defer);
                menuItemCheck("Default (Jet Waterfall)", nullptr,
                    MenuAction{Kind::Theme, COLOR_THEME_DEFAULT_JET},
                    themeId == COLOR_THEME_DEFAULT_JET, defer);
                menuItemCheck("RADAR", nullptr, MenuAction{Kind::Theme, COLOR_THEME_RADAR},
                    themeId == COLOR_THEME_RADAR, defer);
                menuItemCheck("Black & White", nullptr, MenuAction{Kind::Theme, COLOR_THEME_BW},
                    themeId == COLOR_THEME_BW, defer);
                menuItemCheck("Sharp", nullptr, MenuAction{Kind::Theme, COLOR_THEME_SHARP},
                    themeId == COLOR_THEME_SHARP, defer);
                menuItemCheck("Rad", nullptr, MenuAction{Kind::Theme, COLOR_THEME_RAD},
                    themeId == COLOR_THEME_RAD, defer);
                menuItemCheck("Touch", nullptr, MenuAction{Kind::Theme, COLOR_THEME_TOUCH},
                    themeId == COLOR_THEME_TOUCH, defer);
                menuItemCheck("HD", nullptr, MenuAction{Kind::Theme, COLOR_THEME_HD},
                    themeId == COLOR_THEME_HD, defer);
                ImGui::EndMenu();
            }
            menuItemCheck("Hide Bookmarks", "Ctrl+B", MenuAction{Kind::ToggleBookmarks},
                !frame->isBookmarksPanelVisible(), defer);
            ImGui::EndMenu();
        }
        ImGui::EndDisabled();
        ImGui::PopStyleVar();
        ImGui::EndMenuBar();
    }
    ImGui::End();
    menuState().dropdownOpen = anyOpen;
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(themeColors);
    ImGui::PopFont();
}

void drawStatusStrip(float x, float y, float w, float h) {
    ImGui::PushFont(imguiSansFont(), 13.0f);
    int themeColors = pushUiThemeColors();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 2.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(32.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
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
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(themeColors);
    ImGui::PopFont();
}
