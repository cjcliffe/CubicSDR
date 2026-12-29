// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "AppFrame.h"
#include "SplitUtil.h"
#include "ui/imgui/ShellCanvas.h"
#include "ui/imgui/cubicsdr_icon_png.h"

#include <vector>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include "AudioSinkFileThread.h"
#include "CubicSDR.h"
#include "FontScale.h"
#include "Frequency.h"
#include "DataTree.h"
#include "ColorTheme.h"
#include "DemodulatorMgr.h"
#include "ui/imgui/DeviceDialogState.h"
#include "ui/imgui/DialogState.h"
#include "ui/imgui/MenuState.h"

#if ENABLE_DIGITAL_LAB
#include "ui/imgui/DigitalConsoleState.h"
#endif
#include "TuneRange.h"
#include "SpectrumDsp.h"
#include "WaterfallLps.h"

#include <thread>
#include <iostream>
#include <iomanip>

#include <cstddef>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifdef USE_HAMLIB
#include "RigThread.h"
#include "ui/imgui/PortDialogState.h"
#endif

static void showBookmarkReset() {
    openConfirm("Reset Bookmarks?", "Resetting bookmarks will erase all current bookmarks; are you sure?",
        []() {
            GetCubicSDR().getBookmarkMgr().resetBookmarks();
            GetCubicSDR().getBookmarkMgr().updateBookmarks();
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        });
}

void AppFrame::dispatchMenuAction(MenuAction action) {
    using Kind = MenuActionKind;
    switch (action.kind) {
    case Kind::About:
        actionOnMenuAbout();
        break;
    case Kind::SdrStartStop:
        actionOnMenuSDRStartStop();
        break;
    case Kind::FrameRate:
        actionOnMenuFrameRate(action);
        break;
    case Kind::FftSize:
        actionOnMenuFftSize(action);
        break;
    case Kind::DspMode:
        actionOnMenuDsp(action);
        break;
    case Kind::Pacing:
        actionOnMenuPacing(action);
        break;
    case Kind::LatencyFrames:
        actionOnMenuLatency(action);
        break;
    case Kind::Tips:
        actionOnMenuTips();
        break;
    case Kind::DemodPopups:
        actionOnMenuDemodPopups();
        break;
    case Kind::IqSwap:
        actionOnMenuIQSwap();
        break;
    case Kind::FreqOffset:
        actionOnMenuFreqOffset();
        break;
    case Kind::DbOffset:
        actionOnMenuDBOffset();
        break;
    case Kind::Agc:
        actionOnMenuAGC();
        break;
    case Kind::SdrDevices:
        actionOnMenuSDRDevices();
        break;
    case Kind::SetPpm:
        actionOnMenuSetPPM();
        break;
    case Kind::SessionOpen:
    case Kind::SessionSave:
    case Kind::SessionSaveAs:
    case Kind::BookmarksOpen:
    case Kind::BookmarksSave:
    case Kind::BookmarksSaveAs:
    case Kind::BookmarksReset:
        actionOnMenuLoadSave(action);
        break;
    case Kind::SessionReset:
        actionOnMenuReset();
        break;
    case Kind::Close:
        actionOnMenuClose();
        break;
    case Kind::Setting:
    case Kind::Antenna:
        actionOnMenuSettings(action);
        break;
    case Kind::SampleRateIndex:
    case Kind::SampleRateManual:
    case Kind::SampleRateManualDialog:
        actionOnMenuSampleRate(action);
        break;
    case Kind::AudioRate:
        actionOnMenuAudioSampleRate(action);
        break;
    case Kind::RecordingPath:
    case Kind::IQRecord:
    case Kind::IQPlay:
    case Kind::SquelchSilence:
    case Kind::SquelchSkip:
    case Kind::SquelchAlways:
    case Kind::FileTimeLimit:
        actionOnMenuRecording(action);
        break;
    case Kind::Theme:
    case Kind::FontScale:
    case Kind::ToggleBookmarks:
        actionOnMenuDisplay(action);
        break;
    case Kind::RigToggle:
    case Kind::RigPort:
    case Kind::RigSdrIf:
    case Kind::RigControl:
    case Kind::RigFollow:
    case Kind::RigCenterLock:
    case Kind::RigFollowModem:
    case Kind::RigModel:
    case Kind::RigSerial:
        actionOnMenuRig(action);
        break;
    }
}

SDRDeviceInfo *AppFrame::getMenuDeviceInfo() {
    return devInfo;
}

const SoapySDR::ArgInfoList &AppFrame::getMenuSettingArgs() {
    return settingArgs;
}

const std::vector<long> &AppFrame::getMenuSampleRates() {
    return sampleRates;
}

long AppFrame::getMenuManualSampleRate() {
    return manualSampleRate;
}

const std::vector<std::string> &AppFrame::getMenuAntennaNames() {
    return antennaNames;
}

void AppFrame::toggleBookmarks() {
    if (isBookmarksPanelVisible()) {
        bookmarkView->commitEditors();
        bookmarkView->takeEdges();
    }
    shell->layout().setPanelVisible(SP_BOOKMARKS, !isBookmarksPanelVisible());
}

void AppFrame::actionOnMenuDisplay(const MenuAction &action) {
    if (action.kind == MenuActionKind::Theme) {
        ThemeMgr::mgr.setTheme(action.value);
        modemProps->updateTheme();
        bookmarkView->updateTheme();
    } else if (action.kind == MenuActionKind::FontScale) {
        FontScale::setScale((FontScale::Scale)action.value);
    } else if (action.kind == MenuActionKind::ToggleBookmarks) {
        toggleBookmarks();
    }
}

void AppFrame::actionOnMenuReset() {
    GetCubicSDR().getDemodMgr().terminateAll();
    GetCubicSDR().setFrequency(98000000);
    GetCubicSDR().getDemodMgr().setLastDemodulatorType("FMS");
    demodModeSelector->setSelection("FMS");
    GetCubicSDR().getDemodMgr().setLastMuted(false);
    GetCubicSDR().getDemodMgr().setLastBandwidth(DEFAULT_DEMOD_BW);
    GetCubicSDR().getDemodMgr().setLastGain(1.0);
    GetCubicSDR().getDemodMgr().setLastSquelchLevel(-100);
    waterfallCanvas->setBandwidth(GetCubicSDR().getSampleRate());
    waterfallCanvas->setCenterFrequency(GetCubicSDR().getFrequency());
    spectrumCanvas->setBandwidth(GetCubicSDR().getSampleRate());
    spectrumCanvas->setCenterFrequency(GetCubicSDR().getFrequency());
    waterfallDataThread->setLinesPerSecond(DEFAULT_WATERFALL_LPS);
    waterfallCanvas->setLinesPerSecond(DEFAULT_WATERFALL_LPS);
    waterfallSpeedMeter->setLevel(sqrt(DEFAULT_WATERFALL_LPS));
    GetCubicSDR().getSpectrumProcessor()->setFFTAverageRate(0.5f);
    spectrumAvgMeter->setLevel(0.5f);

    currentSessionFile = "";
    updateTitle();
    currentBookmarkFile = "";
    shell->layout().setPanelVisible(SP_BOOKMARKS, true);
}

void AppFrame::actionOnMenuAbout() {
    openAboutDialog();
}

void AppFrame::actionOnMenuSettings(const MenuAction &action) {
    if (action.kind == MenuActionKind::Antenna) {
        GetCubicSDR().setAntennaName(action.text);
        return;
    }

    for (auto &arg : settingArgs) {
        if (arg.key != action.text) {
            continue;
        }
        if (arg.type == SoapySDR::ArgInfo::STRING && !arg.options.empty()) {
            if (action.value >= 0 && action.value < (int)arg.options.size()) {
                GetCubicSDR().getSDRThread()->writeSetting(arg.key, arg.options[action.value]);
            }
            return;
        }
        if (arg.type == SoapySDR::ArgInfo::BOOL) {
            bool on = GetCubicSDR().getSDRThread()->readSetting(arg.key) == "true";
            GetCubicSDR().getSDRThread()->writeSetting(arg.key, on ? "false" : "true");
            return;
        }
        if (arg.type == SoapySDR::ArgInfo::STRING) {
            std::string key = arg.key;
            openPrompt(arg.name, arg.description,
                GetCubicSDR().getSDRThread()->readSetting(arg.key), false, 0, 0,
                [key](const std::string &value) {
                    if (!value.empty()) {
                        GetCubicSDR().getSDRThread()->writeSetting(key, value);
                    }
                });
            return;
        }
        if (arg.type == SoapySDR::ArgInfo::INT) {
            int currentVal;
            try {
                currentVal = std::stoi(GetCubicSDR().getSDRThread()->readSetting(arg.key));
            }
            catch (const std::invalid_argument &) {
                currentVal = 0;
            }
            std::string key = arg.key;
            openPrompt(arg.name, arg.description, std::to_string(currentVal), true,
                (long long)arg.range.minimum(), (long long)arg.range.maximum(),
                [key](const std::string &value) {
                    GetCubicSDR().getSDRThread()->writeSetting(key, value);
                });
            return;
        }
        if (arg.type == SoapySDR::ArgInfo::FLOAT) {
            std::string key = arg.key;
            openPrompt(arg.name, arg.description,
                GetCubicSDR().getSDRThread()->readSetting(arg.key), false, 0, 0,
                [key](const std::string &value) {
                    try {
                        GetCubicSDR().getSDRThread()->writeSetting(key, value);
                    }
                    catch (const std::invalid_argument &) {
                        // ...
                    }
                });
            return;
        }
    }
}

void AppFrame::actionOnMenuAGC() {
    if (GetCubicSDR().getDevice() == nullptr) {
        return;
    }
    if (!GetCubicSDR().getAGCMode()) {
        GetCubicSDR().setAGCMode(true);
        shell->layout().setPanelVisible(SP_GAIN, false);
    }
    else {
        GetCubicSDR().setAGCMode(false);
        shell->layout().setPanelVisible(SP_GAIN, true);
        shell->layout().setSplitMins(splitGain,
            (float)GetCubicSDR().getDevice()->getSoapyDevice()->listGains(SOAPY_SDR_RX, 0).size() * 40.0f,
            40.0f);
        gainCanvas->updateGainUI();
    }
}

void AppFrame::actionOnMenuSampleRate(const MenuAction &action) {
    if (action.kind == MenuActionKind::SampleRateManual) {
        GetCubicSDR().setSampleRate(manualSampleRate);
        return;
    }
    else if (action.kind == MenuActionKind::SampleRateManualDialog) {

        int rateHigh = 0, rateLow = 0;

        SDRDeviceInfo *dev = GetCubicSDR().getDevice();
        if (dev != nullptr) {

            std::vector<long> sampleRateList = dev->getSampleRates(SOAPY_SDR_RX, 0);

            //default
            rateLow = MANUAL_SAMPLE_RATE_MIN;
            rateHigh = MANUAL_SAMPLE_RATE_MAX;

            if (!sampleRateList.empty()) {
                rateLow = sampleRateList.front();
                rateHigh = sampleRateList.back();
            }

            openPrompt("Manual Sample Rate Entry",
                "\n" + dev->getName() + "\n\n  min: " + std::to_string(rateLow) + " Hz" + ", max: "
                    + std::to_string(rateHigh) + " Hz\n",
                std::to_string(manualSampleRate > 0 ? manualSampleRate : GetCubicSDR().getSampleRate()),
                true, rateLow, rateHigh, [this](const std::string &value) {
                    manualSampleRate = std::stol(value);
                    GetCubicSDR().setSampleRate(manualSampleRate);
                });
        }

        return;
    }
    else if (action.kind == MenuActionKind::SampleRateIndex) {
        if (action.value >= 0 && action.value < (int)sampleRates.size()) {
            GetCubicSDR().setSampleRate(sampleRates[action.value]);
        }
        return;
    }
}

void AppFrame::actionOnMenuAudioSampleRate(const MenuAction &action) {
    AudioThread::setDeviceSampleRate(action.value, action.aux);
}

void AppFrame::actionOnMenuLoadSave(const MenuAction &action) {
    if (action.kind == MenuActionKind::SessionSave) {
        if (!currentSessionFile.empty()) {
            saveSession(currentSessionFile);
        }
        else {
            pickSaveFile("XML files", "xml", [this](std::string path) {
                if (!path.empty()) {
                    saveSession(path);
                }
            });
        }
    }
    else if (action.kind == MenuActionKind::SessionOpen) {
        pickOpenFile("XML files", "xml", [this](std::string path) {
            if (!path.empty()) {
                loadSession(path);
            }
        });
    }
    else if (action.kind == MenuActionKind::SessionSaveAs) {
        pickSaveFile("XML files", "xml", [this](std::string path) {
            if (!path.empty()) {
                saveSession(path);
            }
        });
    }
    else if (action.kind == MenuActionKind::BookmarksSave) {
        if (!currentBookmarkFile.empty()) {
            GetCubicSDR().getBookmarkMgr().saveToFile(currentBookmarkFile, false, true);
        }
        else {
            pickSaveFile("XML files", "xml", [this](std::string picked) {
                if (picked.empty()) {
                    return;
                }

                // Make sure the file name actually ends in .xml
                std::string fileName = picked;
                std::string lcFileName = fileName;

                std::transform(lcFileName.begin(), lcFileName.end(), lcFileName.begin(), ::tolower);

                if (lcFileName.find_last_of(".xml") != lcFileName.length() - 1) {
                    fileName.append(".xml");
                }

                GetCubicSDR().getBookmarkMgr().saveToFile(fileName, false, true);
                currentBookmarkFile = fileName;
            });
        }
    }
    else if (action.kind == MenuActionKind::BookmarksOpen) {
        pickOpenFile("XML files", "xml", [this](std::string picked) {
            if (picked.empty()) {
                return;
            }
            if (GetCubicSDR().getBookmarkMgr().loadFromFile(picked, false, true)) {
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
                GetCubicSDR().getBookmarkMgr().updateActiveList();
                currentBookmarkFile = picked;
            }
            else {
                //failure at loading.
                currentBookmarkFile = "";
            }
        });
    }
    else if (action.kind == MenuActionKind::BookmarksSaveAs) {
        pickSaveFile("XML files", "xml", [this](std::string picked) {
            if (picked.empty()) {
                return;
            }

            // Make sure the file name actually ends in .xml
            std::string fileName = picked;
            std::string lcFileName = fileName;

            std::transform(lcFileName.begin(), lcFileName.end(), lcFileName.begin(), ::tolower);

            if (lcFileName.find_last_of(".xml") != lcFileName.length() - 1) {
                fileName.append(".xml");
            }

            GetCubicSDR().getBookmarkMgr().saveToFile(fileName, false, true);
            currentBookmarkFile = fileName;
        });
    }
    else if (action.kind == MenuActionKind::BookmarksReset) {
        showBookmarkReset();
    }
}

void AppFrame::actionOnMenuRecording(const MenuAction &action) {
    if (action.kind == MenuActionKind::RecordingPath) {
        std::string recPath = GetCubicSDR().getConfig()->getRecordingPath();
        pickOpenFolder(recPath, [this](std::string picked) {
            if (picked.empty()) {
                return;
            }
            GetCubicSDR().getConfig()->setRecordingPath(picked);
            updateRecordButtonState(demodRecordButton);
        });
    }
    else if (action.kind == MenuActionKind::IQRecord) {
        toggleIQRecording();
    }
    else if (action.kind == MenuActionKind::IQPlay) {
        if (GetCubicSDR().isPlayingIQ()) {
            GetCubicSDR().stopIQPlayback();
            return;
        }
        pickOpenFile("SigMF recordings", "sigmf-meta;sigmf-data", [](std::string picked) {
            if (!picked.empty()) {
                GetCubicSDR().startIQPlayback(picked);
            }
        });
    }
    else if (action.kind == MenuActionKind::SquelchSilence) {
        GetCubicSDR().getConfig()->setRecordingSquelchOption(AudioSinkFileThread::SQUELCH_RECORD_SILENCE);
    }
    else if (action.kind == MenuActionKind::SquelchSkip) {
        GetCubicSDR().getConfig()->setRecordingSquelchOption(AudioSinkFileThread::SQUELCH_SKIP_SILENCE);
    }
    else if (action.kind == MenuActionKind::SquelchAlways) {
        GetCubicSDR().getConfig()->setRecordingSquelchOption(AudioSinkFileThread::SQUELCH_RECORD_ALWAYS);
    }
    else if (action.kind == MenuActionKind::FileTimeLimit) {
        int currentFileLimitSeconds = GetCubicSDR().getConfig()->getRecordingFileTimeLimit();
        openPrompt("File Time Limit",
            "\nFile time limit:\n\nCreates a new file automatically, each time the recording lasts longer than the limit, named according to the current time.\n\n  min: 0 s (no limit), max: 36000 s (10 hours)\n",
            std::to_string(currentFileLimitSeconds > 0 ? currentFileLimitSeconds : 0), true, 0,
            36000, [](const std::string &value) {
                GetCubicSDR().getConfig()->setRecordingFileTimeLimit(std::stoi(value));
            });
    }
}

void AppFrame::actionOnMenuClose() {
    requestClose();
}

void AppFrame::actionOnMenuSetPPM() {
    openPrompt("Frequency Correction",
        "Frequency correction for device in PPM.\ni.e. -51 for -51 PPM\n\nNote: you can adjust PPM interactively\nby holding ALT over the frequency tuning bar.\n",
        std::to_string(GetCubicSDR().getPPM()), true, -1000, 1000,
        [](const std::string &value) { GetCubicSDR().setPPM(std::stoll(value)); });
}

void AppFrame::actionOnMenuSDRDevices() {
    GetCubicSDR().deviceSelector();
}

void AppFrame::actionOnMenuDBOffset() {
    openPrompt("Power Level Offset",
        "Shift the displayed RF power level by this amount.\ni.e. -30 for -30 dB",
        std::to_string(GetCubicSDR().getConfig()->getDBOffset()), true, -1000, 1000,
        [](const std::string &value) {
            GetCubicSDR().getConfig()->setDBOffset((int)std::stoll(value));
        });
}

void AppFrame::actionOnMenuFreqOffset() {
    //enter in kHz to accommodate > 2GHz shifts for down/upconverters on 32 bit platforms.
    openPrompt("Frequency Offset",
        "Shift the displayed frequency by this amount of kHz.\ni.e. -125000 for -125 MHz",
        std::to_string((long long)(GetCubicSDR().getOffset() / 1000.0)), true, -2000000000,
        2000000000, [](const std::string &value) {
            GetCubicSDR().setOffset(std::stoll(value) * 1000);
        });
}

void AppFrame::actionOnMenuIQSwap() {
    GetCubicSDR().getSDRThread()->setIQSwap(!GetCubicSDR().getSDRThread()->getIQSwap());
}

void AppFrame::actionOnMenuTips() {
    bool show = !GetCubicSDR().getConfig()->getShowTips();
    GetCubicSDR().getConfig()->setShowTips(show);
    if (!show && shell != nullptr) {
        shell->clearToast();
    }
}

void AppFrame::actionOnMenuDemodPopups() {
    bool show = !GetCubicSDR().getConfig()->getShowDemodPopups();
    GetCubicSDR().getConfig()->setShowDemodPopups(show);
}

void AppFrame::actionOnMenuFrameRate(const MenuAction &action) {
    AppConfig::FrameRateEnum frameEnumSet = AppConfig::FRAME_NORMAL;
    if (action.value == (int)AppConfig::FRAME_HIGH) {
        frameEnumSet = AppConfig::FRAME_HIGH;
    } else if (action.value == (int)AppConfig::FRAME_LOW) {
        frameEnumSet = AppConfig::FRAME_LOW;
    }
    GetCubicSDR().getConfig()->setFrameRate(frameEnumSet);
}

void AppFrame::actionOnMenuFftSize(const MenuAction &action) {
    int fftSize = action.value;
    GetCubicSDR().getConfig()->setSpectrumFFTSize(fftSize);
    setMainWaterfallFFTSize(effectiveSpectrumFFT(fftSize, GetCubicSDR().getSampleRate()));
}

void AppFrame::actionOnMenuDsp(const MenuAction &action) {
    AppConfig::DspModeEnum dspEnumSet = AppConfig::DSP_NORMAL;
    if (action.value == (int)AppConfig::DSP_ENHANCED) {
        dspEnumSet = AppConfig::DSP_ENHANCED;
    }
    GetCubicSDR().getConfig()->setDspMode(dspEnumSet);

    //update Channelizer mode:
    if (dspEnumSet == AppConfig::DSP_ENHANCED) {
        GetCubicSDR().setChannelizerType(SDRPostPFBCH2);
    } else {
        GetCubicSDR().setChannelizerType(SDRPostPFBCH);
    }
}

void AppFrame::actionOnMenuPacing(const MenuAction &action) {
    bool pacingSet = action.value == 1;
    GetCubicSDR().getConfig()->setStreamPacing(pacingSet);
    GetCubicSDR().setStreamPacing(pacingSet);
}

void AppFrame::actionOnMenuLatency(const MenuAction &action) {
    int frames = action.value;
    GetCubicSDR().getConfig()->setAudioBufferFrames(frames);
    AudioThread::setBufferFrames(frames);
}

void AppFrame::actionOnMenuSDRStartStop() {
    if (!GetCubicSDR().getSDRThread()->isTerminated()) {
        GetCubicSDR().stopDevice(true, 2000);
    } else {
        SDRDeviceInfo *dev = GetCubicSDR().getDevice();
        if (dev != nullptr) {
            GetCubicSDR().setDevice(dev, 0);
        }
    }
}

std::string AppFrame::getSettingsLabel(const std::string& settingsName,
                                       const std::string& settingsValue,
                                       const std::string& settingsSuffix) {

    size_t itemStringSize = 40;
    int justifValueSize = itemStringSize - settingsName.length() - 1;

    std::stringstream full_label;

    full_label << settingsName + " : ";
    full_label << std::right << std::setw(justifValueSize);

    if (settingsSuffix.empty()) {
        full_label << settingsValue;
    } else {
        full_label << settingsValue + " " + settingsSuffix;
    }

    return full_label.str();
}
