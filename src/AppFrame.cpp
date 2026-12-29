// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "AppFrame.h"
#include "SplitUtil.h"
#include "ui/imgui/imgui_draw_util.h"
#include "ui/imgui/ShellCanvas.h"
#include "ui/imgui/BgfxBackend.h"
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
#include "DemodMarkers.h"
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

void SDLCALL AppFrame::filePickCallback(void *userdata, const char *const *filelist, int /*filter*/) {
    std::shared_ptr<FilePickState> *held = (std::shared_ptr<FilePickState> *)userdata;
    {
        std::lock_guard<std::mutex> lock((*held)->mutex);
        if (filelist != nullptr && filelist[0] != nullptr) {
            (*held)->path = filelist[0];
            (*held)->picked = true;
        }
        (*held)->done = true;
    }
    delete held;
}

void AppFrame::pollFilePick() {
    if (pendingPick == nullptr) {
        return;
    }
    std::string path;
    bool ready = false;
    {
        std::lock_guard<std::mutex> lock(pendingPick->mutex);
        if (pendingPick->done) {
            ready = true;
            if (pendingPick->picked) {
                path = pendingPick->path;
            }
        }
    }
    if (!ready) {
        return;
    }
    pendingPick.reset();
    std::function<void(std::string)> handler;
    handler.swap(pendingPickHandler);
    handler(path);
}

void AppFrame::pickOpenFile(
    const char *filterName, const char *filterExt, std::function<void(std::string)> handler) {
    if (pendingPick != nullptr) {
        return;
    }
    SDL_DialogFileFilter filter{filterName, filterExt};
    std::shared_ptr<FilePickState> *held =
        new std::shared_ptr<FilePickState>(std::make_shared<FilePickState>());
    pendingPick = *held;
    pendingPickHandler = handler;
    SDL_ShowOpenFileDialog(filePickCallback, held, window, &filter, 1, nullptr, false);
}

void AppFrame::pickSaveFile(
    const char *filterName, const char *filterExt, std::function<void(std::string)> handler) {
    if (pendingPick != nullptr) {
        return;
    }
    SDL_DialogFileFilter filter{filterName, filterExt};
    std::shared_ptr<FilePickState> *held =
        new std::shared_ptr<FilePickState>(std::make_shared<FilePickState>());
    pendingPick = *held;
    pendingPickHandler = handler;
    SDL_ShowSaveFileDialog(filePickCallback, held, window, &filter, 1, nullptr);
}

void AppFrame::pickOpenFolder(const std::string &start, std::function<void(std::string)> handler) {
    if (pendingPick != nullptr) {
        return;
    }
    std::shared_ptr<FilePickState> *held =
        new std::shared_ptr<FilePickState>(std::make_shared<FilePickState>());
    pendingPick = *held;
    pendingPickHandler = handler;
    SDL_ShowOpenFolderDialog(
        filePickCallback, held, window, start.empty() ? nullptr : start.c_str(), false);
}

AppFrame::AppFrame() : lastHandledDemod(nullptr) {
    window = SDL_CreateWindow(CUBICSDR_TITLE, 1280, 600,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (window == nullptr) {
        std::cerr << "window: " << SDL_GetError() << std::endl;
        return;
    }
    SDL_StartTextInput(window);
    SDL_SetWindowMinimumSize(window, 512, 384);

    std::vector<unsigned char> iconRgba;
    unsigned iconW = 0, iconH = 0;
    if (decodePngRgba(s_cubicsdrIconPng, sizeof(s_cubicsdrIconPng), iconRgba, iconW, iconH)) {
        SDL_Surface *icon = SDL_CreateSurfaceFrom(
            (int)iconW, (int)iconH, SDL_PIXELFORMAT_RGBA32, iconRgba.data(), (int)(iconW * 4));
        if (icon != nullptr) {
            SDL_SetWindowIcon(window, icon);
            SDL_DestroySurface(icon);
        }
    }

    deviceChanged.store(false);
    modemPropertiesUpdated.store(false);

    shell = std::make_unique<ShellCanvas>(window);
#ifdef _WIN32
    SDL_SetWindowsMessageHook(sizeMoveHook, this);
#endif

    gainCanvas = new GainCanvas();
    gainCanvas->setHelpTip(
        {"Device Gain", "Tuner gains, usually in dB.", {{"Click / Mousewheel", "Change gain"}}});
    demodModeSelector = makeModemSelectorPanel();
#ifdef ENABLE_DIGITAL_LAB
    demodModeSelectorAdv = makeModemAdvSelectorPanel();
#endif
    modemProps = makeModemProperties();
#if CUBICSDR_ENABLE_VIEW_DEMOD
    demodSpectrumCanvas = makeDemodSpectrumCanvas();
    GetCubicSDR().getDemodSpectrumProcessor()->setup(DEFAULT_DMOD_FFT_SIZE);
    GetCubicSDR().getDemodSpectrumProcessor()->attachOutput(demodSpectrumCanvas->getVisualDataQueue());
    demodWaterfallCanvas = makeWaterfallCanvas();
    demodWaterfallCanvas->attachSpectrumCanvas(demodSpectrumCanvas);
    demodSpectrumCanvas->attachWaterfallCanvas(demodWaterfallCanvas);
    GetCubicSDR().getDemodSpectrumProcessor()->attachOutput(demodWaterfallCanvas->getVisualDataQueue());
#else
    demodSpectrumCanvas = nullptr;
    demodWaterfallCanvas = nullptr;
#endif
    demodSignalMeter = makeSignalMeter();
#if CUBICSDR_ENABLE_VIEW_SCOPE
    scopeCanvas = makeScopeCanvas();
    GetCubicSDR().getScopeProcessor()->setup(DEFAULT_SCOPE_FFT_SIZE);
    GetCubicSDR().getScopeProcessor()->attachOutput(scopeCanvas->getInputQueue());
#else
    scopeCanvas = nullptr;
#endif
    deltaLockButton = makeDeltaLockButton();
    demodTuner = makeModemTuner();
    demodGainMeter = makeModemGainMeter();
    soloModeButton = makeSoloModeButton();
    demodRecordButton = makeDemodRecordButton();
    demodMuteButton = makeModemMuteButton();
    spectrumCanvas = makeSpectrumCanvas();
    GetCubicSDR().getSpectrumProcessor()->setup(DEFAULT_FFT_SIZE);
    GetCubicSDR().getSpectrumProcessor()->attachOutput(spectrumCanvas->getVisualDataQueue());
    peakHoldButton = makePeakHoldButton();
    iqRecordButton = makeIQRecordButton();
    spectrumAvgMeter = makeSpectrumAvgMeter();
    waterfallCanvas = makeWaterfall();
    waterfallDataThread = new FFTVisualDataThread();
    waterfallDataThread->setInputQueue("IQDataInput", GetCubicSDR().getWaterfallVisualQueue());
    waterfallDataThread->setOutputQueue("FFTDataOutput", waterfallCanvas->getVisualDataQueue());
    waterfallDataThread->getProcessor()->setHideDC(true);
    t_FFTData = new std::thread(&FFTVisualDataThread::threadMain, waterfallDataThread);
    waterfallSpeedMeter = makeWaterfallSpeedMeter();
    bookmarkView = new BookmarkCanvas();
    bookmarkView->setHelpTip(HoverTip{"Bookmarks",
        "",
        {{"Click", "Select"}, {"Double-click", "Activate"}, {"Drag", "Reorganize"}}});
    waterfallCanvas->attachSpectrumCanvas(spectrumCanvas);
    spectrumCanvas->attachWaterfallCanvas(waterfallCanvas);

    buildShellLayout();

    // Load and apply configuration
    initConfigurationSettings();

    restoreShellSplits();

    updateTitle();
}

SDL_Window *AppFrame::getWindow() {
    return window;
}

ShellCanvas *AppFrame::getShell() {
    return shell.get();
}

void AppFrame::runFrame() {
    tickFrame();
    if (shell != nullptr) {
        shell->render();
    }
}

void AppFrame::requestClose() {
    closeRequested = true;
}

bool AppFrame::isCloseRequested() {
    return closeRequested;
}

void AppFrame::setActive(bool active) {
    windowActive = active;
}

void AppFrame::onWindowResized(int w, int h) {
    trackWindowGeometry();
    if (shell != nullptr) {
        shell->onResize(w, h);
    }
}

#ifdef _WIN32
bool SDLCALL AppFrame::sizeMoveHook(void *userdata, MSG *msg) {
    AppFrame *frame = (AppFrame *)userdata;
    if (msg->message == WM_ENTERSIZEMOVE) {
        frame->sizeMoveDepth++;
        if (frame->shell != nullptr) {
            frame->shell->suppressCursor(true);
            frame->shell->setVsync(false);
        }
    } else if (msg->message == WM_EXITSIZEMOVE) {
        if (frame->sizeMoveDepth > 0) {
            frame->sizeMoveDepth--;
        }
        if (frame->sizeMoveDepth == 0 && frame->shell != nullptr) {
            frame->shell->suppressCursor(false);
            frame->shell->setVsync(true);
        }
    } else if (frame->sizeMoveDepth > 0 && frame->shell != nullptr) {
        frame->handleScopeProcessor();
        frame->shell->updatePanels();
        int w = 0;
        int h = 0;
        SDL_GetWindowSize(frame->window, &w, &h);
        if (w > 0 && h > 0) {
            frame->shell->onResize(w, h);
            frame->shell->render();
        }
    }
    return true;
}
#endif

constexpr float MAIN_SPLIT_DEFAULT = 10.0f / 37.0f;

constexpr float VIS_SPLIT_DEFAULT = 6.0f / 25.0f;

constexpr float BOOKMARK_PX_DEFAULT = 200.0f;

constexpr float TRAY_COL_WIDTH = 25.0f;

void AppFrame::buildShellLayout() {
    SizerLayout::Layout &tree = shell->layout();
    shell->attachPanel(SP_GAIN, gainCanvas);
    shell->attachPanel(SP_MODE, demodModeSelector);
#ifdef ENABLE_DIGITAL_LAB
    shell->attachPanel(SP_MODE_ADV, demodModeSelectorAdv);
#endif
    shell->attachPanel(SP_PROPS, modemProps);
#if CUBICSDR_ENABLE_VIEW_DEMOD
    shell->attachPanel(SP_DEMOD_SPEC, demodSpectrumCanvas);
    shell->attachPanel(SP_DEMOD_WATER, demodWaterfallCanvas);
#endif
    shell->attachPanel(SP_SIGNAL, demodSignalMeter);
#if CUBICSDR_ENABLE_VIEW_SCOPE
    shell->attachPanel(SP_SCOPE, scopeCanvas);
#endif
    shell->attachPanel(SP_DELTA, deltaLockButton);
    shell->attachPanel(SP_TUNER, demodTuner);
    shell->attachPanel(SP_GAIN_METER, demodGainMeter);
    shell->attachPanel(SP_SOLO, soloModeButton);
    shell->attachPanel(SP_RECORD, demodRecordButton);
    shell->attachPanel(SP_MUTE, demodMuteButton);
    shell->attachPanel(SP_SPECTRUM, spectrumCanvas);
    shell->attachPanel(SP_PEAK, peakHoldButton);
    shell->attachPanel(SP_IQ_RECORD, iqRecordButton);
    shell->attachPanel(SP_AVG, spectrumAvgMeter);
    shell->attachPanel(SP_WATERFALL, waterfallCanvas);
    shell->attachPanel(SP_SPEED, waterfallSpeedMeter);
    shell->attachPanel(SP_BOOKMARKS, bookmarkView);

    int pGainMeter = tree.addPanel(SP_GAIN_METER);
    int pSolo = tree.addPanel(SP_SOLO);
    int pRecord = tree.addPanel(SP_RECORD);
    int pMute = tree.addPanel(SP_MUTE);
    int gainPair = tree.addSplit(false, pRecord, pMute, 0.5f);
    tree.setFixed(gainPair, 28.0f);
    int gainTrio = tree.addSplit(false, pSolo, gainPair, 0.5f);
    tree.setFixed(gainTrio, 28.0f);
    int gainTray = tree.addSplit(false, pGainMeter, gainTrio, 0.5f);
    tree.setFixedSecond(gainTray, 84.0f);

    int pDelta = tree.addPanel(SP_DELTA);
    int pTuner = tree.addPanel(SP_TUNER);
    int tunerTray = tree.addSplit(true, pDelta, pTuner, 0.0f);
    tree.setSplitMins(tunerTray, 20.0f, 200.0f);

#if CUBICSDR_ENABLE_VIEW_SCOPE
    int pScope = tree.addPanel(SP_SCOPE);
    int scopeTray = tree.addSplit(false, pScope, tunerTray, 8.0f / 9.0f);
    tree.setSplitMins(scopeTray, 16.0f, 28.0f);
#else
    int scopeTray = tunerTray;
#endif

#if CUBICSDR_ENABLE_VIEW_DEMOD
    int pDemodSpec = tree.addPanel(SP_DEMOD_SPEC);
    int pDemodWater = tree.addPanel(SP_DEMOD_WATER);
    int visuals = tree.addSplit(false, pDemodSpec, pDemodWater, 1.0f / 3.0f);
    tree.setSplitMins(visuals, 8.0f, 8.0f);
#endif

    int pSpectrum = tree.addPanel(SP_SPECTRUM);
    int pPeak = tree.addPanel(SP_PEAK);
    int pAvg = tree.addPanel(SP_AVG);
    int pIQRecord = tree.addPanel(SP_IQ_RECORD);
    int recordAvg = tree.addSplit(false, pIQRecord, pAvg, 1.0f / 8.0f);
    tree.setSplitMins(recordAvg, 24.0f, 8.0f);
    int ctlTray = tree.addSplit(false, pPeak, recordAvg, 1.0f / 9.0f);
    tree.setSplitMins(ctlTray, 24.0f, 32.0f);
    int spectrumRow = tree.addSplit(true, pSpectrum, ctlTray, 0.5f);
    tree.setFixedSecond(spectrumRow, TRAY_COL_WIDTH);

    int pWaterfall = tree.addPanel(SP_WATERFALL);
    int pSpeed = tree.addPanel(SP_SPEED);
    int waterfallRow = tree.addSplit(true, pWaterfall, pSpeed, 0.5f);
    tree.setFixedSecond(waterfallRow, TRAY_COL_WIDTH);

    int pBookmarks = tree.addPanel(SP_BOOKMARKS);
    splitVis = tree.addSplit(false, spectrumRow, waterfallRow, VIS_SPLIT_DEFAULT);
    tree.setSplitMins(splitVis, 1.0f, 1.0f);
    splitBookmark = tree.addSplit(true, pBookmarks, splitVis, 0.5f);
    tree.setSplitMins(splitBookmark, 1.0f, 1.0f);

    int pSignal = tree.addPanel(SP_SIGNAL);
    int trayR6 = tree.addSplit(true, scopeTray, gainTray, 0.5f);
    tree.setFixedSecond(trayR6, TRAY_COL_WIDTH);
    int trayR5 = tree.addSplit(true, pSignal, trayR6, 1.0f / 32.0f);
    tree.setSplitMins(trayR5, 12.0f, 100.0f);
#if CUBICSDR_ENABLE_VIEW_DEMOD
    int trayR4 = tree.addSplit(true, visuals, trayR5, 30.0f / 62.0f);
    tree.setSplitMins(trayR4, 128.0f, 100.0f);
#else
    int trayR4 = trayR5;
#endif
    int pProps = tree.addPanel(SP_PROPS);
    splitProps = tree.addSplit(true, pProps, trayR4, 0.5f);
    tree.setFixed(splitProps, (float)modemProps->expandedWidth());
    int pMode = tree.addPanel(SP_MODE);
#ifdef ENABLE_DIGITAL_LAB
    int pAdv = tree.addPanel(SP_MODE_ADV);
    int trayR2b = tree.addSplit(true, pAdv, splitProps, 0.5f);
    tree.setFixed(trayR2b, 50.0f);
    int trayR2 = tree.addSplit(true, pMode, trayR2b, 0.5f);
    tree.setFixed(trayR2, 50.0f);
#else
    int trayR2 = tree.addSplit(true, pMode, splitProps, 0.5f);
    tree.setFixed(trayR2, 50.0f);
#endif
    int pGainLeaf = tree.addPanel(SP_GAIN);
    splitGain = tree.addSplit(true, pGainLeaf, trayR2, 0.0f);
    tree.setSplitMins(splitGain, 40.0f, 40.0f);
    int trayRoot = splitGain;

    splitMain = tree.addSplit(false, trayRoot, splitBookmark, MAIN_SPLIT_DEFAULT);
    tree.setSplitMins(splitMain, 1.0f, 1.0f);
    tree.setRoot(splitMain);
    shell->trackSplit(splitMain);
    shell->trackSplit(splitBookmark);
    shell->trackSplit(splitVis);

    tree.setPanelVisible(SP_GAIN, false);
    tree.setPanelVisible(SP_BOOKMARKS, GetCubicSDR().getConfig()->getBookmarksVisible());

    shell->onSplitChanged = [this](int id, float frac) {
        AppConfig *cfg = GetCubicSDR().getConfig();
        if (id == splitMain) {
            cfg->setMainSplit(frac);
        } else if (id == splitBookmark) {
            if (!bookmarkView->isCollapsed()) {
                cfg->setBookmarkSplit(frac);
            }
        } else if (id == splitVis) {
            cfg->setVisSplit(frac);
        }
    };
    shell->onSplitDoubleClick = [this](int id) {
        SizerLayout::Layout &layout = shell->layout();
        AppConfig *cfg = GetCubicSDR().getConfig();
        if (id == splitMain) {
            layout.setFrac(splitMain, MAIN_SPLIT_DEFAULT);
            cfg->setMainSplit(MAIN_SPLIT_DEFAULT);
        } else if (id == splitVis) {
            layout.setFrac(splitVis, VIS_SPLIT_DEFAULT);
            cfg->setVisSplit(VIS_SPLIT_DEFAULT);
        } else if (id == splitBookmark) {
            int cw = 0;
            int ch = 0;
            SDL_GetWindowSize(window, &cw, &ch);
            if (cw > 0) {
                float frac = bookmarkView->fitWidth() / (float)cw;
                if (frac < 0.05f) {
                    frac = 0.05f;
                }
                if (frac > 0.9f) {
                    frac = 0.9f;
                }
                bookmarkView->setCollapsed(false);
                layout.clearFixed(splitBookmark);
                layout.setFrac(splitBookmark, frac);
                cfg->setBookmarkSplit(frac);
            }
        }
    };
}

void AppFrame::restoreShellSplits() {
    AppConfig *cfg = GetCubicSDR().getConfig();
    SizerLayout::Layout &tree = shell->layout();
    int cw = 0;
    int ch = 0;
    SDL_GetWindowSize(window, &cw, &ch);
    if (cw <= 0 || ch <= 0) {
        return;
    }
    float main = splitStoredToFraction(cfg->getMainSplit(), ch);
    if (main < 0.0f) {
        main = MAIN_SPLIT_DEFAULT;
    }
    float vis = splitStoredToFraction(cfg->getVisSplit(), ch);
    if (vis < 0.0f) {
        vis = VIS_SPLIT_DEFAULT;
    }
    float bookmarks = splitStoredToFraction(cfg->getBookmarkSplit(), cw);
    if (bookmarks < 0.0f) {
        bookmarks = BOOKMARK_PX_DEFAULT / (float)cw;
    }
    tree.setFrac(splitMain, main);
    tree.setFrac(splitVis, vis);
    tree.setFrac(splitBookmark, bookmarks);
    cfg->setMainSplit(main);
    cfg->setVisSplit(vis);
    cfg->setBookmarkSplit(bookmarks);
}

void AppFrame::initConfigurationSettings() {

    // Init Theme
    ThemeMgr::mgr.setTheme(GetCubicSDR().getConfig()->getTheme());
    bookmarkView->updateTheme();

    // Init Font Scale
    int fontScale = GetCubicSDR().getConfig()->getFontScale();
    FontScale::setScale((FontScale::Scale)fontScale);

    // Init window position from configuration
    int winX = 0, winY = 0, winW = 0, winH = 0;
    if (GetCubicSDR().getConfig()->getWindowRect(winX, winY, winW, winH)) {
        SDL_SetWindowPosition(window, winX, winY);
        SDL_SetWindowSize(window, winW, winH);
    } else {
        SDL_SetWindowSize(window, 1280, 600);
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }

    // Init maximize state
    if (GetCubicSDR().getConfig()->getWindowMaximized()) {
        SDL_MaximizeWindow(window);
    }

    // Init frequency snap
    GetCubicSDR().setFrequencySnap(GetCubicSDR().getConfig()->getSnap());

    // Restore the zoomed main view, if one was saved
    if (GetCubicSDR().getConfig()->getViewZoomed()) {
        setViewState(GetCubicSDR().getConfig()->getViewCenterFreq(), (int)GetCubicSDR().getConfig()->getViewBandwidth());
    }

    // Init spectrum average speed
    float spectrumAvg = GetCubicSDR().getConfig()->getSpectrumAvgSpeed();
    spectrumAvgMeter->setLevel(spectrumAvg);
    GetCubicSDR().getSpectrumProcessor()->setFFTAverageRate(spectrumAvg);

    // Init waterfall speed
    int wflps =GetCubicSDR().getConfig()->getWaterfallLinesPerSec();
    waterfallSpeedMeter->setLevel(sqrtf(wflps));
    waterfallDataThread->setLinesPerSecond(wflps);
    waterfallCanvas->setLinesPerSecond(wflps);

    // Restore the last modem mode selection
    std::string savedDemodType = GetCubicSDR().getConfig()->getLastDemodType();
    if (!savedDemodType.empty()) {
        demodModeSelector->setSelection(savedDemodType);
#ifdef ENABLE_DIGITAL_LAB
        demodModeSelectorAdv->setSelection(savedDemodType);
#endif
    }
    bool haveModeSelection = !demodModeSelector->getSelectionLabel().empty();
#ifdef ENABLE_DIGITAL_LAB
    haveModeSelection = haveModeSelection || !demodModeSelectorAdv->getSelectionLabel().empty();
#endif
    if (!haveModeSelection) {
        demodModeSelector->setSelection(GetCubicSDR().getDemodMgr().getLastDemodulatorType());
    }

    // Init modem property collapsed state
    int mpc =GetCubicSDR().getConfig()->getModemPropsCollapsed();
    if (mpc) {
        modemProps->setCollapsed(true);
    }

    // Init bookmark panel collapsed state
    if (GetCubicSDR().getConfig()->getBookmarksCollapsed()) {
        bookmarkView->setCollapsed(true);
    }

#ifdef USE_HAMLIB
    rigModel = GetCubicSDR().getConfig()->getRigModel();
    rigSerialRate = GetCubicSDR().getConfig()->getRigRate();
    rigPort = GetCubicSDR().getConfig()->getRigPort();
#endif
}

ModemPropsCanvas *AppFrame::makeModemProperties() {
    auto *pProperties = new ModemPropsCanvas();

    ModemArgInfoList dummyInfo;
    pProperties->initProperties(dummyInfo, nullptr);
    pProperties->updateTheme();
    pProperties->setHelpTip({"Modem Properties", "Hover a row for a description of each setting.", {}});
    return pProperties;
}

ModeSelectorCanvas *AppFrame::makeModemAdvSelectorPanel() {
    auto *pCanvas = new ModeSelectorCanvas("ModemAdvSelector");
    pCanvas->addChoice("ASK");
    pCanvas->addChoice("APSK");
    pCanvas->addChoice("BPSK");
    pCanvas->addChoice("DPSK");
    pCanvas->addChoice("PSK");
    pCanvas->addChoice("FSK");
    pCanvas->addChoice("GMSK");
    pCanvas->addChoice("OOK");
    pCanvas->addChoice("ST");
    pCanvas->addChoice("SQAM");
    pCanvas->addChoice("QAM");
    pCanvas->addChoice("QPSK");
    pCanvas->setHelpTip({"Advanced Modes", "Choose advanced modulation types.", {}});
    return pCanvas;
}

ScopeCanvas *AppFrame::makeScopeCanvas() {
    auto *pCanvas = new ScopeCanvas();
    pCanvas->setHelpTip(HoverTip{"Audio Visuals",
        "",
        {{"Drag left/right", "Toggle scope or spectrum"}, {"B", "Toggle decibels display"}}});
    return pCanvas;
}

MeterCanvas *AppFrame::makeWaterfallSpeedMeter() {
    auto *pCanvas = new MeterCanvas("WaterfallSpeed");
    pCanvas->setHelpTip(HoverTip{"Waterfall Speed",
        "",
        {{"Click / drag", "Adjust speed (max 1024 lines per second)"},
            {"Double-click / middle-click", "Reset to default"}}});
    pCanvas->setMax(sqrt(1024));
    pCanvas->setLevel(sqrt(DEFAULT_WATERFALL_LPS));
    pCanvas->setDefaultValue(sqrt(DEFAULT_WATERFALL_LPS));
    pCanvas->setShowUserInput(false);
    return pCanvas;
}

WaterfallCanvas *AppFrame::makeWaterfall() {
    auto *pCanvas = new WaterfallCanvas();
    pCanvas->setup(DEFAULT_FFT_SIZE, DEFAULT_MAIN_WATERFALL_LINES_NB);
    pCanvas->setHelpTip(HoverTip{"Waterfall",
        "",
        {{"Click", "Set demodulator frequency"},
            {"ALT-drag", "Draw a range"},
            {"SHIFT-click", "Create new"},
            {"Arrows / wheel", "Navigate / zoom"},
            {"C", "Center"},
            {"TAB", "Cycle selection"},
            {"Right-drag", "Adjust visual gain"},
            {"Right-click", "Reset visual gain"},
            {"Middle-drag up/down", "Glide-zoom"},
            {"SHIFT-R / SHIFT-M", "Record / mute all"}}});
    return pCanvas;
}

MeterCanvas *AppFrame::makeSpectrumAvgMeter() {
    auto *pCanvas = new MeterCanvas("SpectrumAvg");
    pCanvas->setHelpTip(HoverTip{"Spectrum Averaging",
        "",
        {{"Click / drag", "Adjust averaging speed"}, {"Double-click / middle-click", "Reset to default"}}});
    pCanvas->setMax(1.0);
    pCanvas->setLevel(0.5f);
    pCanvas->setDefaultValue(0.5f);
    pCanvas->setShowUserInput(false);
    return pCanvas;
}

SpectrumCanvas *AppFrame::makeSpectrumCanvas() {
    auto *pCanvas = new SpectrumCanvas();
    pCanvas->setShowDb(true);
    pCanvas->setUseDBOfs(true);
    pCanvas->setScaleFactorEnabled(true);
    pCanvas->setHelpTip(HoverTip{"Spectrum",
        "",
        {{"Drag horizontal", "Adjust center frequency"},
            {"Arrows / wheel", "Navigate / zoom bandwidth"},
            {"Right-drag", "Adjust visual gain"},
            {"Right-click", "Reset visual gain"},
            {"B", "Toggle decibels display"}}});
    return pCanvas;
}

namespace {

ModeSelectorCanvas *makeToggleButton(
    const char *viewName, const char *label, const RGBA4f &highlight, const HoverTip &tip) {
    auto *pCanvas = new ModeSelectorCanvas(viewName);
    pCanvas->addChoice(1, label);
    pCanvas->setHighlightColor(highlight);
    if (!tip.empty()) {
        pCanvas->setHelpTip(tip);
    }
    pCanvas->setToggleMode(true);
    pCanvas->setSelection(-1);
    return pCanvas;
}

} // namespace

ModeSelectorCanvas *AppFrame::makePeakHoldButton() {
    return makeToggleButton("PeakHold", "P", RGBA4f(0.2f, 0.8f, 0.2f),
        {"Peak Hold (P)", "Enable to hold the spectrum peak values.", {}});
}

ModeSelectorCanvas *AppFrame::makeIQRecordButton() {
    auto *pCanvas = makeToggleButton("IQRecord", "IQ", RGBA4f(0.8f, 0.2f, 0.2f),
        {"I/Q Record", "Enable to record the full device bandwidth to a SigMF file.", {}});
    pCanvas->setPulseMode(true);
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeModemMuteButton() {
    return makeToggleButton("ModemMute", "M", RGBA4f(0.8f, 0.2f, 0.2f),
        {"Demodulator Mute (M)", "Enable to mute demodulator audio.", {}});
}

ModeSelectorCanvas *AppFrame::makeSoloModeButton() {
    return makeToggleButton("SoloMode", "S", RGBA4f(0.8f, 0.8f, 0.2f),
        {"Solo Mode (S)", "Enable to listen to the selected demodulator only.", {}});
}

MeterCanvas *AppFrame::makeModemGainMeter() {
    auto *pCanvas = new MeterCanvas("DemodGain");
    pCanvas->setMax(2.0);
    pCanvas->setHelpTip(HoverTip{"Demodulator Gain",
        "Current demodulator gain level.",
        {{"Click / drag", "Set gain level"}, {"Double-click / middle-click", "Reset to default"}}});
    pCanvas->setDefaultValue(1.0f);
    pCanvas->setShowUserInput(false);
    return pCanvas;
}

TuningCanvas *AppFrame::makeModemTuner() {
    auto *pCanvas = new TuningCanvas();
    pCanvas->setHelpTip(HoverTip{"Tuner",
        "Hover each section for more actions.",
        {{"Click / wheel / drag", "Tune digits"}, {"SPACE", "Direct input"}}});
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeDeltaLockButton() {
    return makeToggleButton("DeltaLock", "V", RGBA4f(0.8f, 0.8f, 0.2f),
        {"Delta Lock (V)", "Enable to lock modem relative to center frequency.", {}});
}

ModeSelectorCanvas *AppFrame::makeDemodRecordButton() {
    auto *pCanvas = makeToggleButton("DemodRecord", "R", RGBA4f(0.2f, 0.8f, 0.2f), HoverTip());
    pCanvas->setPulseMode(true);
    updateRecordButtonState(pCanvas);
    return pCanvas;
}

MeterCanvas *AppFrame::makeSignalMeter() {
    auto *pCanvas = new MeterCanvas("Signal");
    pCanvas->setMax(DEMOD_SIGNAL_MAX);
    pCanvas->setMin(DEMOD_SIGNAL_MIN);
    pCanvas->setLevel(DEMOD_SIGNAL_MIN);
    pCanvas->setInputValue(DEMOD_SIGNAL_MIN);
    pCanvas->setHelpTip(HoverTip{"Signal / Squelch",
        "Current signal level.",
        {{"Click / drag", "Set squelch level"},
            {"Right-click", "Auto-set above noise"},
            {"Double-click / middle-click", "Reset (squelch off)"}}});
    // Meter scale is fixed, so "off" is the meter minimum.
    pCanvas->setDefaultValue(DEMOD_SIGNAL_MIN);
    return pCanvas;
}

SpectrumCanvas *AppFrame::makeDemodSpectrumCanvas() {
    auto *pCanvas = new SpectrumCanvas("DemodSpectrum");
    pCanvas->setView(GetCubicSDR().getConfig()->getCenterFreq(), 300000);
    return pCanvas;
}

WaterfallCanvas *AppFrame::makeWaterfallCanvas() {
    auto *pCanvas = new WaterfallCanvas("DemodWaterfall");
    pCanvas->setup(DEFAULT_DMOD_FFT_SIZE, DEFAULT_DEMOD_WATERFALL_LINES_NB);
    pCanvas->setView(GetCubicSDR().getConfig()->getCenterFreq(), 300000);
    pCanvas->setMinBandwidth(4000);
    pCanvas->getVisualDataQueue()->set_max_num_items(3);
    pCanvas->setLinesPerSecond((int)(DEFAULT_DEMOD_WATERFALL_LINES_NB / DEMOD_WATERFALL_DURATION_IN_SECONDS));
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeModemSelectorPanel() {
    vector<string> modemList = DemodMarkers::demodTypeList();

#ifdef CUBICSDR_MODEM_EXCLUDE
    std::string excludeListStr = "" CUBICSDR_MODEM_EXCLUDE;
    std::vector<std::string> excludeList = str_explode(",",excludeListStr);
    for (auto ex_i : excludeList) {
        std::vector<std::string>::iterator found_i = std::find(modemList.begin(),modemList.end(),ex_i);
        if (found_i != modemList.end()) {
            modemList.erase(found_i);
        }
    }
#endif

    auto *pCanvas = new ModeSelectorCanvas("ModemSelector");

    for (const auto& mt_i : modemList) {
        pCanvas->addChoice(mt_i);
    }

#ifdef CUBICSDR_MODEM_EXCLUDE
    demodModeSelector->setHelpTip(HoverTip{"Mode Selector",
        "",
        {{"Click a type", "Choose modulation"}, {"Click the active type", "Reset its parameters"}}});
#else
    pCanvas->setHelpTip(HoverTip{"Mode Selector",
        "Click the active type to reset its parameters.",
        {{"F", "FM / FMS"},
            {"N", "NBFM"},
            {"A", "AM"},
            {"W", "CW"},
            {"L", "LSB"},
            {"U", "USB"},
            {"D", "DSB / LSB / USB"},
            {"I", "I/Q"}}});
#endif


    return pCanvas;
}

AppFrame::~AppFrame() {
#ifdef _WIN32
    SDL_SetWindowsMessageHook(nullptr, nullptr);
#endif
    if (window == nullptr || shell == nullptr) {
        return;
    }
    close();
    waterfallDataThread->terminate();
    t_FFTData->join();
    delete t_FFTData;
    t_FFTData = nullptr;
    delete waterfallDataThread;
    waterfallDataThread = nullptr;
    shell.reset();
    if (window != nullptr) {
        SDL_DestroyWindow(window);
        window = nullptr;
    }
#if defined(__linux__)
    bgfxBackendEglRefRelease();
#endif
}

void AppFrame::initDeviceParams(SDRDeviceInfo *devInfo_in) {
    devInfo = devInfo_in;
    deviceChanged.store(true);
}

void AppFrame::clearDeviceParams() {
    devInfo = nullptr;
}

void AppFrame::notifyDeviceChanged() {
    deviceChanged.store(true);
}

bool AppFrame::isBookmarksPanelVisible() {
    return shell->layout().panelVisible(SP_BOOKMARKS);
}

void AppFrame::close() {
    if (closed) {
        return;
    }
    closed = true;
    if (window == nullptr || shell == nullptr) {
        return;
    }
    GetCubicSDR().closeDeviceSelector();
    closeAboutDialog();

    if (GetCubicSDR().getDemodSpectrumProcessor()) {
        GetCubicSDR().getDemodSpectrumProcessor()->removeOutput(demodSpectrumCanvas->getVisualDataQueue());
        GetCubicSDR().getDemodSpectrumProcessor()->removeOutput(demodWaterfallCanvas->getVisualDataQueue());
    }
    GetCubicSDR().getSpectrumProcessor()->removeOutput(spectrumCanvas->getVisualDataQueue());

    if (saveDisabled) {
        return;
    }

    trackWindowGeometry();
    GetCubicSDR().getConfig()->setTheme(ThemeMgr::mgr.getTheme());
    GetCubicSDR().getConfig()->setFontScale(FontScale::getScale());
    GetCubicSDR().getConfig()->setSnap(GetCubicSDR().getFrequencySnap());
    GetCubicSDR().getConfig()->setCenterFreq(GetCubicSDR().getFrequency());
    std::string exitDemodType = demodModeSelector->getSelectionLabel();
#ifdef ENABLE_DIGITAL_LAB
    if (exitDemodType.empty()) {
        exitDemodType = demodModeSelectorAdv->getSelectionLabel();
    }
#endif
    if (!exitDemodType.empty()) {
        GetCubicSDR().getConfig()->setLastDemodType(exitDemodType);
    }
    long long viewCenterFreq = 0, viewBandwidth = 0;
    if (GetCubicSDR().getMainZoomedView(viewCenterFreq, viewBandwidth)) {
        GetCubicSDR().getConfig()->setViewZoomed(true);
        GetCubicSDR().getConfig()->setViewCenterFreq(viewCenterFreq);
        GetCubicSDR().getConfig()->setViewBandwidth(viewBandwidth);
    } else {
        GetCubicSDR().getConfig()->setViewZoomed(false);
    }
    GetCubicSDR().getConfig()->setSpectrumAvgSpeed(GetCubicSDR().getSpectrumProcessor()->getFFTAverageRate());
    GetCubicSDR().getConfig()->setWaterfallLinesPerSec(waterfallDataThread->getLinesPerSecond());
    GetCubicSDR().getConfig()->setManualDevices(SDREnumerator::getManuals());
    GetCubicSDR().getConfig()->setModemPropsCollapsed(modemProps->isCollapsed());
    GetCubicSDR().getConfig()->setBookmarksCollapsed(bookmarkView->isCollapsed());
    GetCubicSDR().getConfig()->setBookmarksVisible(isBookmarksPanelVisible());
#ifdef USE_HAMLIB
    GetCubicSDR().getConfig()->setRigModel(rigModel);
    GetCubicSDR().getConfig()->setRigRate(rigSerialRate);
    GetCubicSDR().getConfig()->setRigPort(rigPort);
#endif
    GetCubicSDR().getConfig()->save();
    GetCubicSDR().getBookmarkMgr().saveToFile("bookmarks.xml");
}

int AppFrame::getFrameIntervalMs() {
    // No device streaming: repaint work dominates idle CPU, so run the pump
    // at the low frame rate regardless of the selected Frame Rate setting.
    if (GetCubicSDR().getSDRThread()->getDevice() == nullptr) {
        return 66;
    }
    switch (GetCubicSDR().getConfig()->getFrameRate()) {
    case AppConfig::FRAME_HIGH:
        return 16;
    case AppConfig::FRAME_LOW:
        return 66;
    case AppConfig::FRAME_NORMAL:
    default:
        return 33;
    }
}

void AppFrame::saveSession(const std::string& fileName) {
    GetCubicSDR().getSessionMgr().saveSession(fileName);

    currentSessionFile = fileName;
    menuState().statusText = "Saved session: " + currentSessionFile;
    updateTitle();
}

bool AppFrame::loadSession(const std::string& fileName) {
    bool result = GetCubicSDR().getSessionMgr().loadSession(fileName);

    int sample_rate = GetCubicSDR().getSampleRate();

    //scan the available sample rates and see if it matches a predefined one
    bool predefined = false;
    for (auto discreteRate : sampleRates) {
        if (discreteRate == sample_rate) {
            predefined = true;
            break;
        }
    } //end for
    //this is a manual entry
    if (!predefined) {
        manualSampleRate = sample_rate;
    }

    deviceChanged.store(true);

    currentSessionFile = fileName;

    menuState().statusText = "Loaded session file: " + currentSessionFile;
    updateTitle();

    GetCubicSDR().getBookmarkMgr().updateActiveList();

    return result;
}

FFTVisualDataThread *AppFrame::getWaterfallDataThread() {
    return waterfallDataThread;
}

WaterfallCanvas *AppFrame::getWaterfallCanvas() {
    return waterfallCanvas;
}

SpectrumCanvas *AppFrame::getSpectrumCanvas() {
    return spectrumCanvas;
}

void AppFrame::notifyUpdateModemProperties() {
   
    modemPropertiesUpdated.store(true);
}

void AppFrame::setMainWaterfallFFTSize(int fftSize) {
    GetCubicSDR().getSpectrumProcessor()->setFFTSize(fftSize);
    spectrumCanvas->setFFTSize(fftSize);
    waterfallDataThread->getProcessor()->setFFTSize(fftSize);
    waterfallCanvas->setFFTSize(fftSize);
}

void AppFrame::setScopeDeviceName(std::string deviceName) {
    if (scopeCanvas) {
        scopeCanvas->setDeviceName(deviceName);
    }
}

void AppFrame::refreshGainUI() {
    gainCanvas->updateGainUI();
}

bool AppFrame::isUserDemodBusy() {
    return userDemodBusy.load();
}

bool AppFrame::computeUserDemodBusy() {
    // Live mouse state, not latched tracker flags: a lost up/leave event
    // sticks a latch for the rest of the session, which would silently
    // disable every squelch steal. Runs on the UI thread; the post thread
    // reads the cached atomic.
    if (menuState().dropdownOpen) {
        return true;
    }
    float gx = 0.0f;
    float gy = 0.0f;
    SDL_MouseButtonFlags buttons = SDL_GetGlobalMouseState(&gx, &gy);
    auto over = [&](int panelId) { return shell->panelContainsScreen(panelId, gx, gy); };
    if (over(SP_PROPS)) {
        return true;
    }
    return (buttons & SDL_BUTTON_LMASK) != 0 && (over(SP_WATERFALL) || over(SP_DEMOD_WATER));
}

BookmarkCanvas *AppFrame::getBookmarkView() {
    return bookmarkView;
}

void AppFrame::disableSave(bool state) {
    saveDisabled = state;
}

FrequencyDialogTarget AppFrame::getFrequencyDialogTarget() {
    FrequencyDialogTarget target = FDIALOG_TARGET_CENTERFREQ;
    
    if (waterfallSpeedMeter->isMouseInView()) {
        target = FDIALOG_TARGET_WATERFALL_LPS;
    }
    else if (spectrumAvgMeter->isMouseInView()) {
        target = FDIALOG_TARGET_SPECTRUM_AVG;
    }
    else if (demodTuner->isMouseInView()) {
        switch (demodTuner->getHoverState()) {
            case TuningCanvas::ActiveState::TUNING_HOVER_BW:
                target = FDIALOG_TARGET_BANDWIDTH;
                break;
            case TuningCanvas::ActiveState::TUNING_HOVER_FREQ:
                target = FDIALOG_TARGET_FREQ;
                break;
            case TuningCanvas::ActiveState::TUNING_HOVER_CENTER:
                target = FDIALOG_TARGET_CENTERFREQ;
                break;
            default:
                target = FDIALOG_TARGET_CENTERFREQ;
                break;
                
        }
    }
    else if (gainCanvas->isMouseInView()) {
        target = FDIALOG_TARGET_GAIN;
    }
    return target;
}

void AppFrame::updateRecordButtonState(ModeSelectorCanvas *recordButton) {
    // The path can vanish outside the app, but not sixty times a second:
    // re-stat at most every few dozen ticks, then only touch the button
    // when the verdict changed.
    if (lastRecordPathState >= 0 && ++recordPathCheckTick % 30 != 0) {
        return;
    }
    // No recording path means no recording: dim the button and swallow its
    // clicks. The tip still shows on hover and explains what is missing.
    bool noPath = !GetCubicSDR().getConfig()->isRecordingPathValid();
    int state = noPath ? 1 : 0;
    if (state == lastRecordPathState) {
        return;
    }
    lastRecordPathState = state;
    recordButton->setDisabled(noPath);
    if (noPath) {
        recordButton->setHelpTip(
            {"Demodulator Record (R)", "Set a recording path first ('Recording' menu -> 'Set Recording Path').", {}});
    } else {
        recordButton->setHelpTip({"Demodulator Record (R)", "Enable to record demodulator audio.", {}});
    }
}

void AppFrame::setWaterfallLinesPerSecond(int lps) {
    waterfallSpeedMeter->setUserInputValue(sqrt(lps));
}

void AppFrame::setSpectrumAvgSpeed(double avg) {
    spectrumAvgMeter->setUserInputValue(avg);
}

void AppFrame::setViewState(long long center_freq, int bandwidth) {
    spectrumCanvas->setView(center_freq, bandwidth);
    waterfallCanvas->setView(center_freq, bandwidth);
}

void AppFrame::setViewState() {
    spectrumCanvas->setCenterFrequency(GetCubicSDR().getFrequency());
    waterfallCanvas->setCenterFrequency(GetCubicSDR().getFrequency());
    spectrumCanvas->disableView();
    waterfallCanvas->disableView();
}

long long AppFrame::getViewCenterFreq() {
    return waterfallCanvas->getCenterFrequency();

}

int AppFrame::getViewBandwidth() {
    return waterfallCanvas->getBandwidth();
}
