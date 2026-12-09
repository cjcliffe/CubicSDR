// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "AppFrame.h"
#include "SplitUtil.h"
#include "lodepng.h"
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
#include "rs232.h"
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

static void showBookmarkReset() {
    openConfirm("Reset Bookmarks?", "Resetting bookmarks will erase all current bookmarks; are you sure?",
        []() {
            GetCubicSDR().getBookmarkMgr().resetBookmarks();
            GetCubicSDR().getBookmarkMgr().updateBookmarks();
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        });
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
    if (lodepng::decode(iconRgba, iconW, iconH, s_cubicsdrIconPng, sizeof(s_cubicsdrIconPng)) == 0
        && iconW > 0 && iconH > 0) {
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
    gainCanvas->setHelpTip("Tuner gains, usually in dB. Click / use Mousewheel to change.");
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
    spectrumAvgMeter = makeSpectrumAvgMeter();
    waterfallCanvas = makeWaterfall();
    waterfallDataThread = new FFTVisualDataThread();
    waterfallDataThread->setInputQueue("IQDataInput", GetCubicSDR().getWaterfallVisualQueue());
    waterfallDataThread->setOutputQueue("FFTDataOutput", waterfallCanvas->getVisualDataQueue());
    waterfallDataThread->getProcessor()->setHideDC(true);
    t_FFTData = new std::thread(&FFTVisualDataThread::threadMain, waterfallDataThread);
    waterfallSpeedMeter = makeWaterfallSpeedMeter();
    bookmarkView = new BookmarkCanvas();
    bookmarkView->setHelpTip("Bookmarks. Click to select, double-click to activate, drag to reorganize.");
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

enum ShellPanels {
    SP_LOGO,
    SP_GAIN,
    SP_MODE,
    SP_MODE_ADV,
    SP_PROPS,
    SP_DEMOD_SPEC,
    SP_DEMOD_WATER,
    SP_SIGNAL,
    SP_SCOPE,
    SP_DELTA,
    SP_TUNER,
    SP_GAIN_METER,
    SP_SOLO,
    SP_RECORD,
    SP_MUTE,
    SP_SPECTRUM,
    SP_PEAK,
    SP_AVG,
    SP_WATERFALL,
    SP_SPEED,
    SP_BOOKMARKS
};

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
    shell->attachPanel(SP_AVG, spectrumAvgMeter);
    shell->attachPanel(SP_WATERFALL, waterfallCanvas);
    shell->attachPanel(SP_SPEED, waterfallSpeedMeter);
    shell->attachPanel(SP_BOOKMARKS, bookmarkView);
#ifdef CUBICSDR_HEADER_IMAGE
    std::string headerPath = GetCubicSDR().getExecutableDir();
    headerPath += filePathSeparator + std::string("" CUBICSDR_HEADER_IMAGE);
    auto *logo = new LogoPanel(headerPath, std::string("" CUBICSDR_HEADER_BG));
    shell->attachPanel(SP_LOGO, logo);
#endif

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
    int ctlTray = tree.addSplit(false, pPeak, pAvg, 1.0f / 9.0f);
    tree.setSplitMins(ctlTray, 24.0f, 8.0f);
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
#ifdef CUBICSDR_HEADER_IMAGE
    int pLogo = tree.addPanel(SP_LOGO);
    int trayR0 = tree.addSplit(true, pLogo, splitGain, 0.5f);
    tree.setFixed(trayR0, 200.0f);
    int trayRoot = trayR0;
#else
    int trayRoot = splitGain;
#endif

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
            cfg->setBookmarkSplit(frac);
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
    pProperties->setHelpTip("Modem properties. Hover a row for a description of each setting.");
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
    pCanvas->setHelpTip("Choose advanced modulation types.");
    return pCanvas;
}

ScopeCanvas *AppFrame::makeScopeCanvas() {
    auto *pCanvas = new ScopeCanvas();
    pCanvas->setHelpTip("Audio Visuals, drag left/right to toggle Scope or Spectrum, 'B' to toggle decibels display.");
    return pCanvas;
}

MeterCanvas *AppFrame::makeWaterfallSpeedMeter() {
    auto *pCanvas = new MeterCanvas("WaterfallSpeed");
    pCanvas->setHelpTip("Waterfall speed, click or drag to adjust (max 1024 lines per second). Double-click or middle-click to reset to default.");
    pCanvas->setMax(sqrt(1024));
    pCanvas->setLevel(sqrt(DEFAULT_WATERFALL_LPS));
    pCanvas->setDefaultValue(sqrt(DEFAULT_WATERFALL_LPS));
    pCanvas->setShowUserInput(false);
    return pCanvas;
}

WaterfallCanvas *AppFrame::makeWaterfall() {
    auto *pCanvas = new WaterfallCanvas();
    pCanvas->setup(DEFAULT_FFT_SIZE, DEFAULT_MAIN_WATERFALL_LINES_NB);
    pCanvas->setHelpTip("Click sets demodulator frequency, ALT-drag draws a range, SHIFT-click creates new. Arrows/wheel "
        "navigate/zoom, C centers, TAB cycles selection. Right-drag or SHIFT+UP/DOWN adjusts visual gain, "
        "right-click resets it. Middle-drag up/down to glide-zoom. Shift-R/M record/mute all.");
    return pCanvas;
}

MeterCanvas *AppFrame::makeSpectrumAvgMeter() {
    auto *pCanvas = new MeterCanvas("SpectrumAvg");
    pCanvas->setHelpTip("Spectrum averaging speed, click or drag to adjust. Double-click or middle-click to reset to default.");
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
    pCanvas->setHelpTip("Drag horizontal to adjust center frequency. Arrow keys or wheel to navigate/zoom bandwidth. "
        "Right-drag or SHIFT+UP/DOWN to adjust visual gain, right-click to reset it. 'B' to toggle decibels "
        "display.");
    return pCanvas;
}

namespace {

ModeSelectorCanvas *makeToggleButton(
    const char *viewName, const char *label, const RGBA4f &highlight, const std::string &tip) {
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

bool pollToggleButton(ModeSelectorCanvas *button, int &value) {
    if (!button->modeChanged()) {
        return false;
    }
    value = button->getSelection();
    button->clearModeChanged();
    return true;
}

} // namespace

ModeSelectorCanvas *AppFrame::makePeakHoldButton() {
    return makeToggleButton(
        "PeakHold", "P", RGBA4f(0.2f, 0.8f, 0.2f), "Peak Hold Toggle (P) - Enable to hold the spectrum peak values.");
}

ModeSelectorCanvas *AppFrame::makeModemMuteButton() {
    return makeToggleButton("ModemMute", "M", RGBA4f(0.8f, 0.2f, 0.2f),
        "Demodulator Mute Toggle (M) - Enable to mute demodulator audio.");
}

ModeSelectorCanvas *AppFrame::makeSoloModeButton() {
    return makeToggleButton(
        "SoloMode", "S", RGBA4f(0.8f, 0.8f, 0.2f), "Solo Mode Toggle (S) - Enable to listen to the selected demodulator only.");
}

MeterCanvas *AppFrame::makeModemGainMeter() {
    auto *pCanvas = new MeterCanvas("DemodGain");
    pCanvas->setMax(2.0);
    pCanvas->setHelpTip("Current Demodulator Gain Level.  Click / Drag to set Gain level.  Double-click or middle-click to reset to default.");
    pCanvas->setDefaultValue(1.0f);
    pCanvas->setShowUserInput(false);
    return pCanvas;
}

TuningCanvas *AppFrame::makeModemTuner() {
    auto *pCanvas = new TuningCanvas();
    pCanvas->setHelpTip(
        "Tuner. Click, wheel, or drag digits to tune; SPACE for direct input. Hover each section for more actions.");
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeDeltaLockButton() {
    return makeToggleButton(
        "DeltaLock", "V", RGBA4f(0.8f, 0.8f, 0.2f), "Delta Lock Toggle (V) - Enable to lock modem relative to center frequency.");
}

ModeSelectorCanvas *AppFrame::makeDemodRecordButton() {
    auto *pCanvas = makeToggleButton("DemodRecord", "R", RGBA4f(0.2f, 0.8f, 0.2f), "");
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
    pCanvas->setHelpTip("Current Signal Level.  Click / Drag to set Squelch level.  Right-Click to auto-set above noise.  Double-click or middle-click to reset (squelch off).");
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
    pCanvas->setMinBandwidth(8000);
    pCanvas->getVisualDataQueue()->set_max_num_items(3);
    pCanvas->setLinesPerSecond((int)(DEFAULT_DEMOD_WATERFALL_LINES_NB / DEMOD_WATERFALL_DURATION_IN_SECONDS));
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeModemSelectorPanel() {
    vector<string> modemList = {"FM", "FMS", "NBFM", "AM", "CW", "LSB", "USB", "DSB", "I/Q" };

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
    demodModeSelector->setHelpTip("Use buttons to choose modulation type. Click the active type to reset its parameters.");
#else
    pCanvas->setHelpTip("Choose modulation type: FM/FMS (F), NBFM (N), AM (A), CW (W), LSB (L), USB (U), DSB/LSB/USB (D), I/Q (I). Click the active type to reset its parameters.");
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

#ifdef USE_HAMLIB
void AppFrame::enableRig() {
    GetCubicSDR().stopRig();
    GetCubicSDR().initRig(rigModel, rigPort, rigSerialRate);

    if (devInfo != nullptr) {
        std::string deviceId = devInfo->getDeviceId();
        DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(deviceId);
        rigSDRIF = devConfig->getRigIF(rigModel);
        if (rigSDRIF) {
            GetCubicSDR().lockFrequency(rigSDRIF);
        } else {
            GetCubicSDR().unlockFrequency();
        }
    } else {
        GetCubicSDR().unlockFrequency();
    }
    
    GetCubicSDR().getConfig()->setRigEnabled(true);
}

void AppFrame::disableRig() {
    GetCubicSDR().stopRig();
    GetCubicSDR().unlockFrequency();
    GetCubicSDR().getConfig()->setRigEnabled(false);
}

#ifdef USE_HAMLIB
rig_model_t AppFrame::getMenuRigModel() {
    return rigModel;
}

int AppFrame::getMenuRigSerialRate() {
    return rigSerialRate;
}

const std::vector<int> &AppFrame::getMenuRigSerialRates() {
    return rigSerialRates;
}

bool AppFrame::getMenuRigEnableWanted() {
    return rigEnableWanted;
}
#endif

void AppFrame::setRigControlPort(const std::string& portName) {
    if (!portName.empty()) {
        rigPort = portName;

        GetCubicSDR().stopRig();
        GetCubicSDR().initRig(rigModel, rigPort, rigSerialRate);

    }
}


#endif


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


bool AppFrame::isBookmarksPanelVisible() {
    return shell->layout().panelVisible(SP_BOOKMARKS);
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

void AppFrame::actionOnMenuRig(const MenuAction &action) {
#ifdef USE_HAMLIB
    bool resetRig = false;
    if (action.kind == MenuActionKind::RigModel) {
        rigModel = (rig_model_t)action.value;

        if (devInfo != nullptr) {
            std::string deviceId = devInfo->getDeviceId();
            DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(deviceId);

            rigSDRIF = devConfig->getRigIF(rigModel);
            if (rigSDRIF) {
                GetCubicSDR().lockFrequency(rigSDRIF);
            } else {
                GetCubicSDR().unlockFrequency();
            }
        } else {
            GetCubicSDR().unlockFrequency();
        }

        resetRig = true;
    }

    if (action.kind == MenuActionKind::RigSerial) {
        rigSerialRate = action.value;
        resetRig = true;
    }

    if (action.kind == MenuActionKind::RigPort) {
        if (!portDialogOpen()) {
            openPortDialog(rigPort);
        }
    }

    if (action.kind == MenuActionKind::RigToggle) {
        resetRig = false;
        if (!GetCubicSDR().rigIsActive()) {
            enableRig();
            rigEnableWanted = true;
        } else {
            disableRig();
            rigEnableWanted = false;
        }
    }

    if (action.kind == MenuActionKind::RigSdrIf) {
        if (devInfo != nullptr) {
            std::string deviceId = devInfo->getDeviceId();
            DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(deviceId);
            openPrompt("Frequency", "Rig SDR-IF Frequency (Hz)",
                std::to_string(devConfig->getRigIF(rigModel)), true, 0, 2000000000,
                [this](const std::string &value) {
                    rigSDRIF = std::stoll(value);
                    std::string devId = devInfo != nullptr ? devInfo->getDeviceId() : "";
                    if (!devId.empty()) {
                        GetCubicSDR().getConfig()->getDevice(devId)->setRigIF(rigModel, rigSDRIF);
                    }
                    if (rigSDRIF && GetCubicSDR().rigIsActive()) {
                        GetCubicSDR().lockFrequency(rigSDRIF);
                    } else {
                        GetCubicSDR().unlockFrequency();
                    }
                });
        }
    }

    if (action.kind == MenuActionKind::RigControl) {
        if (GetCubicSDR().rigIsActive()) {
            RigThread *rt = GetCubicSDR().getRigThread();
            rt->setControlMode(!rt->getControlMode());
            GetCubicSDR().getConfig()->setRigControlMode(rt->getControlMode());
        } else {
            GetCubicSDR().getConfig()->setRigControlMode(!GetCubicSDR().getConfig()->getRigControlMode());
        }
    }

    if (action.kind == MenuActionKind::RigFollow) {
        if (GetCubicSDR().rigIsActive()) {
            RigThread *rt = GetCubicSDR().getRigThread();
            rt->setFollowMode(!rt->getFollowMode());
            GetCubicSDR().getConfig()->setRigFollowMode(rt->getFollowMode());
        } else {
            GetCubicSDR().getConfig()->setRigFollowMode(!GetCubicSDR().getConfig()->getRigFollowMode());
        }
    }

    if (action.kind == MenuActionKind::RigCenterLock) {
        if (GetCubicSDR().rigIsActive()) {
            RigThread *rt = GetCubicSDR().getRigThread();
            rt->setCenterLock(!rt->getCenterLock());
            GetCubicSDR().getConfig()->setRigCenterLock(rt->getCenterLock());
        } else {
            GetCubicSDR().getConfig()->setRigCenterLock(!GetCubicSDR().getConfig()->getRigCenterLock());
        }
    }

    if (action.kind == MenuActionKind::RigFollowModem) {
        if (GetCubicSDR().rigIsActive()) {
            RigThread *rt = GetCubicSDR().getRigThread();
            rt->setFollowModem(!rt->getFollowModem());
            GetCubicSDR().getConfig()->setRigFollowModem(rt->getFollowModem());
        } else {
            GetCubicSDR().getConfig()->setRigFollowModem(!GetCubicSDR().getConfig()->getRigFollowModem());
        }
    }

    if (GetCubicSDR().rigIsActive() && resetRig) {
        GetCubicSDR().stopRig();
        GetCubicSDR().initRig(rigModel, rigPort, rigSerialRate);
    }
#endif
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
    if (!show) {
        menuState().statusText.clear();
        if (shell != nullptr) {
            shell->clearToast();
        }
    }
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
    GetCubicSDR().getConfig()->setBookmarksVisible(isBookmarksPanelVisible());
#ifdef USE_HAMLIB
    GetCubicSDR().getConfig()->setRigModel(rigModel);
    GetCubicSDR().getConfig()->setRigRate(rigSerialRate);
    GetCubicSDR().getConfig()->setRigPort(rigPort);
#endif
    GetCubicSDR().getConfig()->save();
    GetCubicSDR().getBookmarkMgr().saveToFile("bookmarks.xml");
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
    handlePeakHold();

#if USE_HAMLIB
    handleRigMenu();
#endif
}

#if USE_HAMLIB
void AppFrame::handleRigMenu() {
    if (rigEnableWanted && !GetCubicSDR().rigIsActive()) {
        rigEnableWanted = false;
        GetCubicSDR().stopRig();
        GetCubicSDR().getConfig()->setRigEnabled(false);
    }
}
#endif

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
        if (demodBw < 20000) {
            demodBw = 20000;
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
    if (!currentSessionFile.empty()) {
        std::string filePart = currentSessionFile.substr(currentSessionFile.find_last_of(filePathSeparator) + 1);
        titleBar += ": " + filePart;
    }
    if (window != nullptr) {
        SDL_SetWindowTitle(window, titleBar.c_str());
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

void AppFrame::gkNudge(const DemodulatorInstancePtr& demod, int snap) {
    if (demod) {
        //A delta-locked demod rides the center: slide the assembly instead of
        //setting a frequency the post thread snaps straight back (GH#629).
        //The post thread advances the demod and its label exactly once.
        if (demod->isDeltaLock()) {
            GetCubicSDR().setFrequency(GetCubicSDR().getFrequency()+snap);
            return;
        }

        auto demodFreq = demod->getFrequency()+snap;
        auto demodBw = demod->getBandwidth();

        auto ctr = GetCubicSDR().getFrequency();
        auto bw = GetCubicSDR().getSampleRate();

        // Don't let it get nudged out of view.
        if (ctr - (bw / 2) > (demodFreq - demodBw / 2) || ctr + (bw / 2) < (demodFreq + demodBw / 2)) {
            GetCubicSDR().setFrequency(ctr+(snap*2));
        }

        demod->setFrequency(demod->getFrequency()+snap);
        demod->updateLabel(demod->getFrequency());
    }
}

static bool panelNavKey(int code, EditKey &key) {
    switch (code) {
    case SHELL_KEY_DELETE:
        key = EditKey::Delete;
        return true;
    case SHELL_KEY_RETURN:
    case SHELL_KEY_NUMPAD_ENTER:
        key = EditKey::Enter;
        return true;
    case SHELL_KEY_ESCAPE:
        key = EditKey::Escape;
        return true;
    default:
        break;
    }
    return false;
}

static void forwardNavKey(KeyEvent &event, PanelView *target) {
    EditKey navKey;
    if (panelNavKey(event.code, navKey)) {
        target->queueKey(navKey);
    }
}

int AppFrame::OnGlobalKeyDown(KeyEvent &event) {
    if (!windowActive) {
        return -1;
    }

    if (shell != nullptr) {
        shell->feedBackendKey(event, true);
    }
    if (anyOverlayOpen()) {
        if (!event.ctrl && !event.alt) {
            int code = event.code;
            bool controlKey = (code >= SHELL_KEY_F1 && code <= SHELL_KEY_F24);
            switch (code) {
            case SHELL_KEY_BACK:
            case SHELL_KEY_TAB:
            case SHELL_KEY_RETURN:
            case SHELL_KEY_ESCAPE:
            case SHELL_KEY_DELETE:
            case SHELL_KEY_INSERT:
            case SHELL_KEY_HOME:
            case SHELL_KEY_END:
            case SHELL_KEY_PAGEUP:
            case SHELL_KEY_PAGEDOWN:
            case SHELL_KEY_LEFT:
            case SHELL_KEY_RIGHT:
            case SHELL_KEY_UP:
            case SHELL_KEY_DOWN:
            case SHELL_KEY_SHIFT:
            case SHELL_KEY_CONTROL:
            case SHELL_KEY_MENU:
            case SHELL_KEY_WINDOWS_MENU:
            case SHELL_KEY_NUMPAD_ENTER:
            case SHELL_KEY_NUMPAD_LEFT:
            case SHELL_KEY_NUMPAD_RIGHT:
            case SHELL_KEY_NUMPAD_UP:
            case SHELL_KEY_NUMPAD_DOWN:
            case SHELL_KEY_NUMPAD_INSERT:
            case SHELL_KEY_NUMPAD_DELETE:
            case SHELL_KEY_NUMPAD_HOME:
            case SHELL_KEY_NUMPAD_END:
            case SHELL_KEY_NUMPAD_PAGEUP:
            case SHELL_KEY_NUMPAD_PAGEDOWN:
                controlKey = true;
                break;
            default:
                break;
            }
            if (!controlKey) {
                return -1;
            }
        }
        return 1;
    }
    if (menuState().dropdownOpen) {
        return 1;
    }
#if ENABLE_DIGITAL_LAB
    if (digitalConsoleFocused()) {
        return 1;
    }
#endif

    
    if (modemProps && (modemProps->hasFocus() || modemProps->isMouseInView() || modemProps->capturesKeys())) {
        bool ctrlChord = event.ctrl && !event.alt;
        forwardNavKey(event, modemProps);
        return ctrlChord ? 1 : -1;
    }

    if (bookmarkView && isBookmarksPanelVisible()
        && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())) {
        forwardNavKey(event, bookmarkView);
        return -1;
    }

    // Ctrl+B shares the bookmark menu toggle path, Ctrl+D the device
    // selector path. Session chords replace the old accelerator table.
    if (event.ctrl && !event.alt) {
        int keyCode = event.code;
        if (keyCode == 'B' || keyCode == 'b' || keyCode == 2) {
            toggleBookmarks();
            return 1;
        }
        if (keyCode == 'D' || keyCode == 'd' || keyCode == 4) {
            GetCubicSDR().deviceSelector();
            return 1;
        }
        if (keyCode == 'O' || keyCode == 'o' || keyCode == 15) {
            dispatchMenuAction(MenuAction{MenuActionKind::SessionOpen});
            return 1;
        }
        if (keyCode == 'S' || keyCode == 's' || keyCode == 19) {
            dispatchMenuAction(MenuAction{MenuActionKind::SessionSave});
            return 1;
        }
        if (keyCode == 'A' || keyCode == 'a' || keyCode == 1) {
            dispatchMenuAction(MenuAction{MenuActionKind::SessionSaveAs});
            return 1;
        }
    }
    
    DemodulatorInstancePtr demod = nullptr;
     
    DemodulatorInstancePtr lastDemod = GetCubicSDR().getDemodMgr().getCurrentModem();
    //Nudge always acts on the selection.
    DemodulatorInstancePtr actionDemod = lastDemod;
    
    int snap = GetCubicSDR().getFrequencySnap();

    // AltGr chords claim no shortcuts; their text still arrives separately.
    if (event.ctrl && event.alt) {
        return -1;
    }
    
    if (event.ctrl) {
        return 1;
    }
    
    if (event.shift) {
        if (snap != 1) {
            snap /= 2;
        }
    }
    
    switch (event.code) {
        case SHELL_KEY_UP:
        case SHELL_KEY_NUMPAD_UP:
        case SHELL_KEY_DOWN:
        case SHELL_KEY_NUMPAD_DOWN:
        case SHELL_KEY_LEFT:
        case SHELL_KEY_NUMPAD_LEFT:
        case SHELL_KEY_RIGHT:
        case SHELL_KEY_NUMPAD_RIGHT:
            waterfallCanvas->OnKeyDown(event);  // TODO: Move the stuff from there to here
            return 1;
        case 'V':
            return 1;
        case 'A':
        case 'F':
        case 'L':
        case 'U':
        case 'S':
        case 'P':
        case 'M':
        case 'R':
        case 'D':
        case 'I':
        case 'N':
        case 'W':
            return 1;
        case SHELL_KEY_TAB:
            lastDemod = GetCubicSDR().getDemodMgr().getCurrentModem();
            if (event.shift) {
                demod = GetCubicSDR().getDemodMgr().getPreviousDemodulator(lastDemod);
            } else if (GetCubicSDR().getSoloMode()) {
                demod = GetCubicSDR().getDemodMgr().takeMostRecentBreaker(lastDemod);
                if (!demod) {
                    demod = GetCubicSDR().getDemodMgr().getNextDemodulator(lastDemod);
                }
            } else {
                demod = GetCubicSDR().getDemodMgr().getNextDemodulator(lastDemod);
            }
            if (demod) {
                GetCubicSDR().getDemodMgr().setActiveDemodulator(demod);
            }
            return 1;
        default:
            break;
    }
    
    //Re-dispatch the key events if the mouse cursor is within a given
    //widget region, effectively activating its specific key shortcuts,
    //which else are overridden by this global key handler.
    PanelView *keyTargets[] = {demodTuner, waterfallCanvas, spectrumCanvas, scopeCanvas, demodWaterfallCanvas,
        demodSpectrumCanvas};
    for (PanelView *target : keyTargets) {
        if (target != nullptr && target->isMouseInView()) {
            target->OnKeyDown(event);
            break;
        }
    }

    // Unmatched keys pass through so their CHAR event still generates;
    // translated brackets match in OnGlobalChar.
    return -1;
}

int AppFrame::OnGlobalKeyUp(KeyEvent &event) {
    if (!windowActive) {
        return -1;
    }

    if (shell != nullptr) {
        shell->feedBackendKey(event, false);
        shell->broadcastModifiers(event.shift, event.alt);
    }
    if (anyOverlayOpen()) {
        return 1;
    }
    if (menuState().dropdownOpen) {
        return 1;
    }
#if ENABLE_DIGITAL_LAB
    if (digitalConsoleFocused()) {
        return 1;
    }
#endif
    
    
    if (modemProps && (modemProps->hasFocus() || modemProps->isMouseInView() || modemProps->capturesKeys())) {
        return 1;
    }

    if (bookmarkView && isBookmarksPanelVisible()
        && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())) {
        return -1;
    }

    if (event.ctrl) {
        return 1;
    }

    DemodulatorInstancePtr lastDemod = GetCubicSDR().getDemodMgr().getCurrentModem();
    //V/M/R prefer the hovered demodulator but always fall back to the selection.
    DemodulatorInstancePtr actionDemod = waterfallCanvas ? waterfallCanvas->getHoverDemod() : nullptr;
    if (!actionDemod) {
        actionDemod = lastDemod;
    }

    // Last mode key pressed; D advances its sideband cycle only when
    // pressed in streak, otherwise it homes straight to DSB.
    static char lastModeKey = 0;
    
    switch (event.code) {
        case SHELL_KEY_SPACE:
            if (!demodTuner->isMouseInView()) {
                GetCubicSDR().showFrequencyInput(getFrequencyDialogTarget());
                return 1;
            }
            break;
        case SHELL_KEY_UP:
        case SHELL_KEY_NUMPAD_UP:
        case SHELL_KEY_DOWN:
        case SHELL_KEY_NUMPAD_DOWN:
        case SHELL_KEY_LEFT:
        case SHELL_KEY_NUMPAD_LEFT:
        case SHELL_KEY_RIGHT:
        case SHELL_KEY_NUMPAD_RIGHT:
            waterfallCanvas->OnKeyUp(event);
            return 1;
        case 'V':
            if (actionDemod && actionDemod->isDeltaLock()) {
                actionDemod->setDeltaLock(false);
            } else if (actionDemod) {
                actionDemod->setDeltaLockOfs(deltaLockOffset(actionDemod->getFrequency(), GetCubicSDR().getFrequency()));
                actionDemod->setDeltaLock(true);
            } else {
                bool locked = !GetCubicSDR().getDemodMgr().getLastDeltaLock();
                GetCubicSDR().getDemodMgr().setLastDeltaLock(locked);
                deltaLockButton->setSelection(locked ? 1 : -1);
            }
            break;
        case 'A':
            demodModeSelector->setSelection("AM");
            lastModeKey = 'A';
            return 1;
            break;
        case 'W':
            demodModeSelector->setSelection("CW");
            lastModeKey = 'W';
            return 1;
            break;
        case 'F':
            if (demodModeSelector->getSelectionLabel() == "FM") {
                demodModeSelector->setSelection("FMS");
            } else {
                demodModeSelector->setSelection("FM");
            }
            lastModeKey = 'F';
            return 1;
            break;
        case 'N':
            demodModeSelector->setSelection("NBFM");
            lastModeKey = 'N';
            return 1;
            break;
        case 'L':
            demodModeSelector->setSelection("LSB");
            lastModeKey = 'L';
            return 1;
            break;
        case 'U':
            demodModeSelector->setSelection("USB");
            lastModeKey = 'U';
            return 1;
            break;
        case 'D':
            if (lastModeKey == 'D') {
                if (demodModeSelector->getSelectionLabel() == "DSB") {
                    demodModeSelector->setSelection("LSB");
                } else if (demodModeSelector->getSelectionLabel() == "LSB") {
                    demodModeSelector->setSelection("USB");
                } else {
                    demodModeSelector->setSelection("DSB");
                }
            } else {
                demodModeSelector->setSelection("DSB");
            }
            lastModeKey = 'D';
            return 1;
            break;
        case 'I':
            demodModeSelector->setSelection("I/Q");
            lastModeKey = 'I';
            return 1;
            break;
        case 'S':
            GetCubicSDR().setSoloMode(!GetCubicSDR().getSoloMode());
            return 1;
            break;
        case 'R':
            if (event.shift) {
                toggleAllActiveDemodRecording();
            } else {
                toggleDemodRecording(actionDemod);
            }
            break;
        case 'P':
            GetCubicSDR().getSpectrumProcessor()->setPeakHold(!GetCubicSDR().getSpectrumProcessor()->getPeakHold());
            if (GetCubicSDR().getDemodSpectrumProcessor()) {
                GetCubicSDR().getDemodSpectrumProcessor()->setPeakHold(GetCubicSDR().getSpectrumProcessor()->getPeakHold());
            }
            peakHoldButton->setSelection(GetCubicSDR().getSpectrumProcessor()->getPeakHold()?1:0);
            peakHoldButton->clearModeChanged();
            break;
        case 'M':
            if (event.shift) {
                toggleAllDemodMuted();
            } else if (actionDemod) {
                actionDemod->setMuted(!actionDemod->isMuted());
            } else {
                bool muted = !GetCubicSDR().getDemodMgr().isLastMuted();
                GetCubicSDR().getDemodMgr().setLastMuted(muted);
                demodMuteButton->setSelection(muted ? 1 : -1);
            }
            break;
        case SHELL_KEY_DELETE:
        case SHELL_KEY_BACK:
        case SHELL_KEY_NUMPAD_DELETE:
            if (actionDemod) {
                GetCubicSDR().removeDemodulator(actionDemod);
                GetCubicSDR().getDemodMgr().deleteThread(actionDemod);
                if (waterfallCanvas && waterfallCanvas->getHoverDemod() == actionDemod) {
                    waterfallCanvas->clearHoverDemod();
                }
            }
            break;
        default:
            break;
    }

    //Re-dispatch the key events if the mouse cursor is within a given
    //widget region, effectively activating its specific key shortcuts,
    //which else are overridden by this global key handler.
    PanelView *keyTargets[] = {demodTuner, waterfallCanvas, spectrumCanvas, scopeCanvas, demodWaterfallCanvas,
        demodSpectrumCanvas};
    for (PanelView *target : keyTargets) {
        if (target != nullptr && target->isMouseInView()) {
            target->OnKeyUp(event);
            break;
        }
    }

    return 1;
}

void AppFrame::OnGlobalTextInput(const char *utf8) {
    if (!windowActive || utf8 == nullptr || utf8[0] == '\0') {
        return;
    }

    if (anyOverlayOpen()) {
        if (dialogState().suppressCharOnce) {
            dialogState().suppressCharOnce = false;
        } else if (shell != nullptr) {
            shell->feedBackendText(utf8);
        }
        return;
    }
    if (menuState().dropdownOpen) {
        return;
    }
#if ENABLE_DIGITAL_LAB
    if (digitalConsoleFocused()) {
        return;
    }
#endif

    if (shell != nullptr
        && ((modemProps
                && (modemProps->hasFocus() || modemProps->isMouseInView()
                    || modemProps->capturesKeys()))
            || (bookmarkView
                && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())))) {
        shell->feedBackendText(utf8);
        return;
    }

    // Translated characters only exist here: key down/up codes are
    // untranslated, so layout-dependent brackets match on text input.
    int snap = GetCubicSDR().getFrequencySnap();
    DemodulatorInstancePtr actionDemod = GetCubicSDR().getDemodMgr().getCurrentModem();

    switch (utf8[0]) {
        case '[':
            gkNudge(actionDemod, -snap);
            break;
        case ']':
            gkNudge(actionDemod, snap);
            break;
        case '{':
            gkNudge(actionDemod, -(snap != 1 ? snap / 2 : snap));
            break;
        case '}':
            gkNudge(actionDemod, (snap != 1 ? snap / 2 : snap));
            break;
        default:
            break;
    }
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
        recordButton->setHelpTip("Demodulator Record Toggle (R) - Set a recording path first ('Recording' menu -> 'Set Recording Path').");
    } else {
        recordButton->setHelpTip("Demodulator Record Toggle (R) - Enable to record demodulator audio.");
    }
}

void AppFrame::toggleDemodRecording(const DemodulatorInstancePtr& demod) {
    if (!GetCubicSDR().getConfig()->verifyRecordingPath()) {
        return;
    }

    if (demod) {
        demod->setRecording(!demod->isRecording());
        GetCubicSDR().getBookmarkMgr().updateActiveList();
    }
}

void AppFrame::toggleAllActiveDemodRecording() {
    if (!GetCubicSDR().getConfig()->verifyRecordingPath()) {
        return;
    }

    //In-range demods only; a partial set completes, all-recording clears.
    auto activeDemods = GetCubicSDR().getDemodMgr().getOrderedDemodulators(true);
    if (activeDemods.empty()) {
        return;
    }

    bool allRecording = true;
    for (const auto& i : activeDemods) {
        if (!i->isRecording()) {
            allRecording = false;
            break;
        }
    }

    for (const auto& i : activeDemods) {

        i->setRecording(!allRecording);
    }
    //this effectively refresh the BookmarkView buttons, including Recording buttons.
    GetCubicSDR().getBookmarkMgr().updateActiveList();
}

void AppFrame::toggleAllDemodMuted() {
    //In-range demods only; a partial set completes, all-muted clears.
    auto activeDemods = GetCubicSDR().getDemodMgr().getOrderedDemodulators(true);
    if (activeDemods.empty()) {
        return;
    }

    bool allMuted = true;
    for (const auto& i : activeDemods) {
        if (!i->isMuted()) {
            allMuted = false;
            break;
        }
    }

    for (const auto& i : activeDemods) {
        i->setMuted(!allMuted);
    }
    GetCubicSDR().getBookmarkMgr().updateActiveList();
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
