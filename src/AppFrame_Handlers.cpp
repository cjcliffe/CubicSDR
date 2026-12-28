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

namespace {

bool pollToggleButton(ModeSelectorCanvas *button, int &value) {
    if (!button->modeChanged()) {
        return false;
    }
    value = button->getSelection();
    button->clearModeChanged();
    return true;
}


} // namespace

void AppFrame::handleUpdateDeviceParams() {

    if (!deviceChanged.load() || devInfo == nullptr) {
        return;
    }

    menuState().settingsWasOpen = false;

    SoapySDR::Device *soapyDev = devInfo->getSoapyDevice();

    AppConfig::DspModeEnum dspMode = GetCubicSDR().getConfig()->getDspMode();
    if (dspMode == AppConfig::DSP_ENHANCED) {
        GetCubicSDR().setChannelizerType(SDRPostThreadChannelizerType::SDRPostPFBCH2);
    } else {
        GetCubicSDR().setChannelizerType(SDRPostThreadChannelizerType::SDRPostPFBCH);
    }

    GetCubicSDR().setStreamPacing(GetCubicSDR().getConfig()->getStreamPacing());

    if (soapyDev->listGains(SOAPY_SDR_RX, 0).empty() && !GetCubicSDR().getAGCMode()) {
        GetCubicSDR().setAGCMode(true);
    }

    antennaNames = devInfo->getAntennaNames(SOAPY_SDR_RX, 0);

    settingArgs = soapyDev->getSettingInfo();

    sampleRates = devInfo->getSampleRates(SOAPY_SDR_RX, 0);
    if (!sampleRates.empty()) {
        long minRate = sampleRates.front();
        long maxRate = sampleRates.back();
        if (manualSampleRate > 0 && (manualSampleRate < minRate || manualSampleRate > maxRate)) {
            manualSampleRate = -1;
        }
    }

    if (!GetCubicSDR().getAGCMode()) {
        shell->layout().setPanelVisible(SP_GAIN, true);
        shell->layout().setSplitMins(
            splitGain, (float)devInfo->getSoapyDevice()->listGains(SOAPY_SDR_RX, 0).size() * 50.0f, 40.0f);
    } else {
        shell->layout().setPanelVisible(SP_GAIN, false);
    }

#if USE_HAMLIB
    if (GetCubicSDR().getConfig()->getRigEnabled() && !GetCubicSDR().rigIsActive()) {
        enableRig();
        rigEnableWanted = true;
    }

    std::string deviceId = devInfo->getDeviceId();
    DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(deviceId);

    if (GetCubicSDR().rigIsActive()) {
        rigSDRIF = devConfig->getRigIF(rigModel);
        if (rigSDRIF) {
            GetCubicSDR().lockFrequency(rigSDRIF);
        } else {
            GetCubicSDR().unlockFrequency();
        }
    }
#endif

    deviceChanged.store(false);
}

void AppFrame::trackWindowGeometry() {
    if (window == nullptr) {
        return;
    }
    SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if ((flags & SDL_WINDOW_HIDDEN) || (flags & SDL_WINDOW_MINIMIZED)) {
        return;
    }
#ifdef __APPLE__
    int posY = 0;
    SDL_GetWindowPosition(window, nullptr, &posY);
    if (posY <= 0) {
        return;
    }
#endif
    bool maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
    if (!maximized) {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        SDL_GetWindowPosition(window, &x, &y);
        SDL_GetWindowSize(window, &w, &h);
        GetCubicSDR().getConfig()->setWindow(x, y, w, h);
    }
    GetCubicSDR().getConfig()->setWindowMaximized(maximized);
}

void AppFrame::tickFrame() {
    pollFilePick();
    userDemodBusy.store(computeUserDemodBusy());
    // A menu owns keyboard input while open; yanking focus mid-menu would
    // fight menu navigation.
    if (!menuState().dropdownOpen && scopeCanvas && scopeCanvas->hasFocus()) {
        scopeCanvas->setFocused(false);
        waterfallCanvas->setFocused(true);
    }

    processFrame();
    // Bookmark updates ride the frame tick: the idle-priority update timer
    // can stall for seconds under burst load while frames keep flowing.
    if (bookmarkView) { bookmarkView->pollUpdates(); }

    shell->tick();
}

void AppFrame::processFrame() {
    handleUpdateDeviceParams();

    // The recording path can vanish outside the app; re-gate the button
    // every tick so it never records into the void with the glow on.
    updateRecordButtonState(demodRecordButton);

    DemodulatorInstancePtr demod = GetCubicSDR().getDemodMgr().getCurrentModem();

    if (demod && demod->isModemInitialized()) {
        handleCurrentModem();
    } else if (demod) {
        // Wait state for current demodulator modem to activate..
    } else {
        handleModeSelector();
        handleGainMeter();
        handleDemodWaterfallSpectrum();
        handleSpectrumWaterfall();
        handleMuteButton();
        handleDeltaLockButton();
        handleSoloButton();
        // No demodulator to record: park the button instead of showing a
        // stale recording state from a deleted demodulator.
        if (demodRecordButton->getSelection() != -1) {
            demodRecordButton->setSelection(-1);
        }
        demodRecordButton->clearModeChanged();
    }

    handleScopeProcessor();
    handleScopeSpectrumProcessors();
    handleModemProperties();
    handleBookmarkPanel();
    handlePeakHold();
    handleIQRecording();
    GetCubicSDR().updateIQPlayback();

#if USE_HAMLIB
    handleRigMenu();
#endif
}

void AppFrame::handlePeakHold() {
    int peakHoldMode = peakHoldButton->getSelection();
    if (pollToggleButton(peakHoldButton, peakHoldMode)) {
        GetCubicSDR().getSpectrumProcessor()->setPeakHold(peakHoldMode == 1);

        //make the peak hold act on the current dmod also, like a zoomed-in version.
        if (GetCubicSDR().getDemodSpectrumProcessor()) {
            GetCubicSDR().getDemodSpectrumProcessor()->setPeakHold(peakHoldMode == 1);
        }
    }
}

void AppFrame::toggleIQRecording() {
    if (GetCubicSDR().getIQRecorder()) {
        GetCubicSDR().stopIQRecording();
    } else {
        GetCubicSDR().startIQRecording();
    }
}

void AppFrame::handleIQRecording() {
    int buttonMode = iqRecordButton->getSelection();
    if (pollToggleButton(iqRecordButton, buttonMode)) {
        toggleIQRecording();
    }

    auto recorder = GetCubicSDR().getIQRecorder();
    if (recorder && (recorder->hasFailed() || !GetCubicSDR().isDeviceRunning())) {
        GetCubicSDR().stopIQRecording();
    }

    bool recording = GetCubicSDR().getIQRecorder() != nullptr;
    int wantedSelection = recording ? 1 : -1;
    bool changed = lastIQStatusMs != 0 ? !recording : recording;
    if (iqRecordButton->getSelection() != wantedSelection) {
        iqRecordButton->setSelection(wantedSelection);
        iqRecordButton->clearModeChanged();
    }
    unsigned long long now = SDL_GetTicks();
    if (changed || (recording && now - lastIQStatusMs >= 1000)) {
        lastIQStatusMs = recording ? now : 0;
        updateTitle();
    }
}

void AppFrame::handleModemProperties() {
    DemodulatorInstancePtr demod = GetCubicSDR().getDemodMgr().getCurrentModem();

    if (modemPropertiesUpdated.load() && demod && demod->isModemInitialized()) {

        //reset notification flag
        modemPropertiesUpdated.store(false);

        modemProps->initProperties(demod->getModemArgs(), demod);
        modemProps->updateTheme();
#if ENABLE_DIGITAL_LAB
        if (demod->getModemType() == "digital") {
            auto *outp = (ModemDigitalOutputConsole *) demod->getOutput();
            if (!outp->isShown()) {
                outp->setTitle(demod->getDemodulatorType() + ": " + frequencyToStr(demod->getFrequency()));
            }
            demod->showOutput();
        }
#endif
    } else if (!demod && modemPropertiesUpdated.load()) {
        //Like the branch above, this rebuild is one-shot; without clearing
        //the flag it reruns every tick and saturates the UI thread.
        modemPropertiesUpdated.store(false);
        ModemArgInfoList dummyInfo;
        modemProps->initProperties(dummyInfo, nullptr);
        modemProps->updateTheme();
    }

    int wantPropsWidth = modemProps->isCollapsed() ? modemProps->collapsedWidth() : modemProps->expandedWidth();
    if (wantPropsWidth != propsAppliedWidth) {
        propsAppliedWidth = wantPropsWidth;
        shell->layout().setFixed(splitProps, (float)wantPropsWidth);
    }
}

void AppFrame::handleBookmarkPanel() {
    bool wantCollapsed = bookmarkView->isCollapsed();
    if (wantCollapsed != bookmarksAppliedCollapsed) {
        bookmarksAppliedCollapsed = wantCollapsed;
        if (wantCollapsed) {
            shell->layout().setFixed(splitBookmark, (float)bookmarkView->collapsedWidth());
        } else {
            shell->layout().clearFixed(splitBookmark);
            shell->layout().setFrac(splitBookmark, GetCubicSDR().getConfig()->getBookmarkSplit());
        }
    }
}

void AppFrame::handleScopeSpectrumProcessors() {
    SpectrumVisualProcessor *proc = GetCubicSDR().getSpectrumProcessor();

    if (spectrumAvgMeter->inputChanged()) {
        float val = spectrumAvgMeter->getInputValue();
        if (val < 0.01) {
            val = 0.01f;
        }
        if (val > 0.99) {
            val = 0.99f;
        }
        spectrumAvgMeter->setLevel(val);
        proc->setFFTAverageRate(val);

        char statusBuf[128];
        std::snprintf(
            statusBuf, sizeof(statusBuf), "Spectrum averaging speed changed to %0.2f%%.", val * 100.0);
        menuState().statusText = statusBuf;
    }

    SpectrumVisualProcessor *dproc = GetCubicSDR().getDemodSpectrumProcessor();

    if (dproc) {
        dproc->setView(demodWaterfallCanvas->getViewState(), demodWaterfallCanvas->getCenterFrequency(),
                       demodWaterfallCanvas->getBandwidth());
    }

    SpectrumVisualProcessor *wproc = waterfallDataThread->getProcessor();

    if (waterfallSpeedMeter->inputChanged()) {
        float val = waterfallSpeedMeter->getInputValue();
        waterfallSpeedMeter->setLevel(val);
        int lps = waterfallMeterToLps(val);
        waterfallDataThread->setLinesPerSecond(lps);
        waterfallCanvas->setLinesPerSecond(lps);
        char statusBuf[128];
        std::snprintf(
            statusBuf, sizeof(statusBuf), "Waterfall max speed changed to %d lines per second.", lps);
        menuState().statusText = statusBuf;
    }

    wproc->setView(waterfallCanvas->getViewState(), waterfallCanvas->getCenterFrequency(),
                   waterfallCanvas->getBandwidth());

    proc->setView(wproc->isView(), wproc->getCenterFrequency(), wproc->getBandwidth());
}

void AppFrame::handleScopeProcessor() {
    if (scopeCanvas) {
        scopeCanvas->setPPMMode(demodTuner->isAltDown());

        GetCubicSDR().getScopeProcessor()->setScopeEnabled(scopeCanvas->scopeVisible());
        GetCubicSDR().getScopeProcessor()->setSpectrumEnabled(scopeCanvas->spectrumVisible());
        GetCubicSDR().getAudioVisualQueue()->set_max_num_items(
                (scopeCanvas->scopeVisible() ? 1 : 0) + (scopeCanvas->spectrumVisible() ? 1 : 0));

        GetCubicSDR().getScopeProcessor()->run();
    }
}

void AppFrame::handleMuteButton() {
    int muteMode = 0;
    if (pollToggleButton(demodMuteButton, muteMode)) {
        GetCubicSDR().getDemodMgr().setLastMuted(muteMode == 1);
    }
}

void AppFrame::handleDeltaLockButton() {
    int deltaMode = 0;
    if (pollToggleButton(deltaLockButton, deltaMode)) {
        GetCubicSDR().getDemodMgr().setLastDeltaLock(deltaMode == 1);
    }
}

void AppFrame::handleSoloButton() {
    int soloMode = soloModeButton->getSelection();
    if (pollToggleButton(soloModeButton, soloMode)) {
        GetCubicSDR().setSoloMode(soloMode == 1);
    } else {
        if (GetCubicSDR().getSoloMode() != (soloMode == 1)) {
            soloModeButton->setSelection(GetCubicSDR().getSoloMode() ? 1 : -1);
        }
    }
}

void AppFrame::handleSpectrumWaterfall() {
    if (spectrumCanvas->getViewState() &&
        abs(GetCubicSDR().getFrequency() - spectrumCanvas->getCenterFrequency()) > (GetCubicSDR().getSampleRate() / 2)) {
        spectrumCanvas->setCenterFrequency(GetCubicSDR().getFrequency());
        waterfallCanvas->setCenterFrequency(GetCubicSDR().getFrequency());
    }
}

void AppFrame::handleDemodWaterfallSpectrum() {
    if (demodWaterfallCanvas && GetCubicSDR().getFrequency() != demodWaterfallCanvas->getCenterFrequency()) {
        demodWaterfallCanvas->setCenterFrequency(GetCubicSDR().getFrequency());
        if (demodSpectrumCanvas) {
            demodSpectrumCanvas->setCenterFrequency(GetCubicSDR().getFrequency());
        }
    }
}

void AppFrame::handleGainMeter() {
    DemodulatorMgr *mgr = &GetCubicSDR().getDemodMgr();

    demodGainMeter->setLevel(mgr->getLastGain());
    if (demodSignalMeter->inputChanged()) {
        mgr->setLastSquelchLevel(demodSignalMeter->getInputValue());
    }
    if (demodGainMeter->inputChanged()) {
        mgr->setLastGain(demodGainMeter->getInputValue());
        demodGainMeter->setLevel(demodGainMeter->getInputValue());
    }
}

void AppFrame::handleModeSelector() {
    DemodulatorMgr *mgr = &GetCubicSDR().getDemodMgr();

    string dSelection = demodModeSelector->getSelectionLabel();
#ifdef ENABLE_DIGITAL_LAB
    string dSelectionadv = demodModeSelectorAdv->getSelectionLabel();

    // basic demodulators
    if (!dSelection.empty() && dSelection != mgr->getLastDemodulatorType()) {
        mgr->setLastDemodulatorType(dSelection);
        mgr->setLastBandwidth(Modem::getModemDefaultSampleRate(dSelection));
        demodTuner->setHalfBand(dSelection == "USB" || dSelection == "LSB");
        demodModeSelectorAdv->setSelection(-1);
    }
        // advanced demodulators
    else if (!dSelectionadv.empty() && dSelectionadv != mgr->getLastDemodulatorType()) {
        mgr->setLastDemodulatorType(dSelectionadv);
        mgr->setLastBandwidth(Modem::getModemDefaultSampleRate(dSelectionadv));
        demodTuner->setHalfBand(false);
        demodModeSelector->setSelection(-1);
    }
#else
    // basic demodulators
    if (dSelection != "" && dSelection != mgr->getLastDemodulatorType()) {
        mgr->setLastDemodulatorType(dSelection);
        mgr->setLastBandwidth(Modem::getModemDefaultSampleRate(dSelection));
        demodTuner->setHalfBand(dSelection=="USB" || dSelection=="LSB");
    }
#endif
    // Discard clicks; there is no demod to apply them to.
    demodModeSelector->clearModeChanged();
#ifdef ENABLE_DIGITAL_LAB
    demodModeSelectorAdv->clearModeChanged();
#endif
}

void AppFrame::handleCurrentModem() {

    DemodulatorInstancePtr demod = GetCubicSDR().getDemodMgr().getCurrentModem();

    if (demod->isTracking()) {
        if (spectrumCanvas->getViewState()) {
            long long diff =
                    abs(demod->getFrequency() - spectrumCanvas->getCenterFrequency()) + (demod->getBandwidth() / 2) +
                    (demod->getBandwidth() / 4);

            if (diff > spectrumCanvas->getBandwidth() / 2) {
                if (demod->getBandwidth() > (int) spectrumCanvas->getBandwidth()) {
                    diff = abs(demod->getFrequency() - spectrumCanvas->getCenterFrequency());
                } else {
                    diff = diff - spectrumCanvas->getBandwidth() / 2;
                }
                spectrumCanvas->moveCenterFrequency(
                        (demod->getFrequency() < spectrumCanvas->getCenterFrequency()) ? diff : -diff);
                demod->setTracking(false);
            }
        } else {
            demod->setTracking(false);
        }
    }

    if (demod->getBandwidth() != GetCubicSDR().getDemodMgr().getLastBandwidth()) {
        GetCubicSDR().getDemodMgr().setLastBandwidth(demod->getBandwidth());
    }

    if (demod.get() != lastHandledDemod) {
        demodSignalMeter->setInputValue(demod->getSquelchLevel());
        demodGainMeter->setInputValue(demod->getGain());
        GetCubicSDR().getDemodMgr().setLastGain(demod->getGain());
        int outputDevice = demod->getOutputDevice();
        if (scopeCanvas) {
            auto outputDevices = GetCubicSDR().getDemodMgr().getOutputDevices();
            scopeCanvas->setDeviceName(outputDevices[outputDevice].name);
        }
        string dType = demod->getDemodulatorType();
        demodModeSelector->setSelection(dType);
#ifdef ENABLE_DIGITAL_LAB
        demodModeSelectorAdv->setSelection(dType);
#endif
        deltaLockButton->setSelection(demod->isDeltaLock() ? 1 : -1);
        demodRecordButton->setSelection(demod->isRecording() ? 1 : -1);
        demodMuteButton->setSelection(demod->isMuted() ? 1 : -1);
        modemPropertiesUpdated.store(true);
        demodTuner->setHalfBand(dType == "USB" || dType == "LSB");
    }
    if (!demodWaterfallCanvas || demodWaterfallCanvas->getDragState() == WaterfallCanvas::WF_DRAG_NONE) {
        long long centerFreq = demod->getFrequency();
        unsigned int demodBw = (unsigned int) ceil((float) demod->getBandwidth() * 2.25);

        if (demod->getDemodulatorType() == "USB") {
            demodBw /= 2;
            centerFreq += demod->getBandwidth() / 4;
        }

        if (demod->getDemodulatorType() == "LSB") {
            demodBw /= 2;
            centerFreq -= demod->getBandwidth() / 4;
        }

        if (demodBw > GetCubicSDR().getSampleRate() / 2) {
            demodBw = GetCubicSDR().getSampleRate() / 2;
        }
        if (demodBw < 4000) {
            demodBw = 4000;
        }

        if (demodWaterfallCanvas && centerFreq != demodWaterfallCanvas->getCenterFrequency()) {
            demodWaterfallCanvas->setCenterFrequency(centerFreq);
            demodSpectrumCanvas->setCenterFrequency(centerFreq);
        }

        string dSelection = demodModeSelector->getSelectionLabel();
#ifdef ENABLE_DIGITAL_LAB
        string dSelectionadv = demodModeSelectorAdv->getSelectionLabel();

        // basic demodulators
        if (!dSelection.empty() && dSelection != demod->getDemodulatorType()) {
            demod->setDemodulatorType(dSelection);
            demodTuner->setHalfBand(dSelection == "USB" || dSelection == "LSB");
            demodModeSelectorAdv->setSelection(-1);
        }
            // advanced demodulators
        else if (!dSelectionadv.empty() && dSelectionadv != demod->getDemodulatorType()) {
            demod->setDemodulatorType(dSelectionadv);
            demodTuner->setHalfBand(false);
            demodModeSelector->setSelection(-1);
        }
        // Re-clicking the active type resets its parameters to defaults.
        else if (!dSelection.empty() && demodModeSelector->modeChanged()) {
            demod->resetDemodulatorSettings();
        }
        else if (!dSelectionadv.empty() && demodModeSelectorAdv->modeChanged()) {
            demod->resetDemodulatorSettings();
        }
        demodModeSelector->clearModeChanged();
        demodModeSelectorAdv->clearModeChanged();
#else
        // basic demodulators
        if (dSelection != "" && dSelection != demod->getDemodulatorType()) {
            demod->setDemodulatorType(dSelection);
            demodTuner->setHalfBand(dSelection=="USB" || dSelection=="LSB");
        }
        // Re-clicking the active type resets its parameters to defaults.
        else if (dSelection != "" && demodModeSelector->modeChanged()) {
            demod->resetDemodulatorSettings();
        }
        demodModeSelector->clearModeChanged();
#endif

        int muteMode = demodMuteButton->getSelection();
        if (demodMuteButton->modeChanged()) {
            if (demod->isMuted() && muteMode == -1) {
                demod->setMuted(false);
            } else if (!demod->isMuted() && muteMode == 1) {
                demod->setMuted(true);
            }
            GetCubicSDR().getDemodMgr().setLastMuted(demod->isMuted());
            demodMuteButton->clearModeChanged();
        } else {
            if (demod->isMuted() && muteMode == -1) {
                demodMuteButton->setSelection(1);
                GetCubicSDR().getDemodMgr().setLastMuted(demod->isMuted());
            } else if (!demod->isMuted() && muteMode == 1) {
                demodMuteButton->setSelection(-1);
                GetCubicSDR().getDemodMgr().setLastMuted(demod->isMuted());
            }
        }

        int deltaMode = deltaLockButton->getSelection();
        if (deltaLockButton->modeChanged()) {
            if (demod->isDeltaLock() && deltaMode == -1) {
                demod->setDeltaLock(false);
            } else if (!demod->isDeltaLock() && deltaMode == 1) {
                demod->setDeltaLockOfs(deltaLockOffset(demod->getFrequency(), GetCubicSDR().getFrequency()));
                demod->setDeltaLock(true);
            }
            GetCubicSDR().getDemodMgr().setLastDeltaLock(demod->isDeltaLock());
            deltaLockButton->clearModeChanged();
        } else {
            if (demod->isDeltaLock() && deltaMode == -1) {
                deltaLockButton->setSelection(1);
                GetCubicSDR().getDemodMgr().setLastDeltaLock(true);
            } else if (!demod->isDeltaLock() && deltaMode == 1) {
                deltaLockButton->setSelection(-1);
                GetCubicSDR().getDemodMgr().setLastDeltaLock(false);
            }
        }

        int recordMode = demodRecordButton->getSelection();
        if (demodRecordButton->modeChanged()) {
            demodRecordButton->clearModeChanged();
            // Disabled means no recording path is set: force the visual back
            // off and never open a dialog from the tick.
            if (demodRecordButton->isDisabled()) {
                demodRecordButton->setSelection(-1);
            } else {
                if (demod->isRecording() && recordMode == -1) {
                    demod->setRecording(false);
                } else if (!demod->isRecording() && recordMode == 1) {
                    demod->setRecording(true);
                }
                GetCubicSDR().getBookmarkMgr().updateActiveList();
            }
        } else {
            if (demod->isRecording() && recordMode == -1) {
                demodRecordButton->setSelection(1);
            } else if (!demod->isRecording() && recordMode == 1) {
                demodRecordButton->setSelection(-1);
            }
        }

        handleSoloButton();

        if (demodWaterfallCanvas) {
            demodWaterfallCanvas->setBandwidth(demodBw);
            demodSpectrumCanvas->setBandwidth(demodBw);
        }
    }

    demodSignalMeter->setLevel(demod->getSignalLevel());
    demodSignalMeter->setMin(demod->getSignalFloor());
    demodSignalMeter->setMax(demod->getSignalCeil());

    demodGainMeter->setLevel(demod->getGain());
    bool meterAdjusting = demodSignalMeter->inputChanged();
    if (meterAdjusting) {
        demod->setSquelchLevel(demodSignalMeter->getInputValue());
    }
    demod->setScaleHold(meterAdjusting);
    demodSignalMeter->setSnapOffset(demod->getHysteresis());
    if (demodGainMeter->inputChanged()) {
        demod->setGain(demodGainMeter->getInputValue());
        demodGainMeter->setLevel(demodGainMeter->getInputValue());
    }
    lastHandledDemod = demod.get();
}

void AppFrame::updateTitle() {
    std::string titleBar = CUBICSDR_TITLE;
    //append the name of the current Device, if any.
    std::string deviceName = GetCubicSDR().getDeviceName();
    if (!deviceName.empty()) {
        titleBar += " - " + deviceName;
    }
    if (GetCubicSDR().isPlayingIQ()) {
        titleBar += " [" + GetCubicSDR().getIQPlaybackName() + "]";
    }
    if (!currentSessionFile.empty()) {
        std::string filePart = currentSessionFile.substr(currentSessionFile.find_last_of(filePathSeparator) + 1);
        titleBar += ": " + filePart;
    }
    if (auto recorder = GetCubicSDR().getIQRecorder()) {
        char status[128];
        std::snprintf(status, sizeof(status), " [I/Q REC %.1f MB, %lld samples dropped, %lld device overflows]",
            (double)recorder->getBytesWritten() / 1e6, recorder->getDroppedSamples(),
            recorder->getDeviceOverflows());
        titleBar += status;
    }
    if (window != nullptr) {
        SDL_SetWindowTitle(window, titleBar.c_str());
    }
}
