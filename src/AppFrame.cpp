// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "AppFrame.h"
#include "SplitUtil.h"
#include "ui/imgui/ShellCanvas.h"

#include "wx/wxprec.h"

#ifndef WX_PRECOMP
#include "wx/wx.h"
#endif

#include "wx/numdlg.h"
#include "wx/filedlg.h"

#if !wxUSE_GLCANVAS
#error "OpenGL required: set wxUSE_GLCANVAS to 1 and rebuild the library"
#endif

#include <vector>
#include <algorithm>
#include <chrono>
#include <cmath>
#ifdef _WIN32
#include <mmsystem.h>
#include <atomic>
#endif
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
#include "TuneRange.h"
#include "SpectrumDsp.h"
#include "WaterfallLps.h"

#include <thread>
#include <iostream>
#include <iomanip>

#include <wx/panel.h>
#include <wx/numformatter.h>
#include <cstddef>

#if defined(__linux__) || defined(__FreeBSD__)
#include "CubicSDR.xpm"
#endif

wxBEGIN_EVENT_TABLE(AppFrame, wxFrame)
//EVT_MENU(wxID_NEW, AppFrame::OnNewWindow)
EVT_CLOSE(AppFrame::OnClose)
EVT_MOVE(AppFrame::OnMove)
EVT_SIZE(AppFrame::OnSize)
EVT_MENU(wxID_ANY, AppFrame::OnMenu)
EVT_TIMER(wxID_FRAME_TIMER, AppFrame::OnFrameTimer)
wxEND_EVENT_TABLE()

#ifdef USE_HAMLIB
#include "RigThread.h"
#include "PortSelectorDialog.h"
#include "rs232.h"
#endif



static void showBookmarkReset() {
    openConfirm("Reset Bookmarks?", "Resetting bookmarks will erase all current bookmarks; are you sure?",
        []() {
            wxGetApp().getBookmarkMgr().resetBookmarks();
            wxGetApp().getBookmarkMgr().updateBookmarks();
            wxGetApp().getBookmarkMgr().updateActiveList();
        });
}


AppFrame::AppFrame() :
        wxFrame(nullptr, wxID_ANY, CUBICSDR_TITLE), lastHandledDemod(nullptr) {

    frameTimer.SetOwner(this, wxID_FRAME_TIMER);

    initIcon();

    deviceChanged.store(false);
    modemPropertiesUpdated.store(false);

    shell = new ShellCanvas(this);

    gainCanvas = new GainCanvas();
    gainCanvas->setHelpTip("Tuner gains, usually in dB. Click / use Mousewheel to change.");
    demodModeSelector = makeModemSelectorPanel();
#ifdef ENABLE_DIGITAL_LAB
    demodModeSelectorAdv = makeModemAdvSelectorPanel();
#endif
    modemProps = makeModemProperties();
#if CUBICSDR_ENABLE_VIEW_DEMOD
    demodSpectrumCanvas = makeDemodSpectrumCanvas();
    wxGetApp().getDemodSpectrumProcessor()->setup(DEFAULT_DMOD_FFT_SIZE);
    wxGetApp().getDemodSpectrumProcessor()->attachOutput(demodSpectrumCanvas->getVisualDataQueue());
    demodWaterfallCanvas = makeWaterfallCanvas();
    demodWaterfallCanvas->attachSpectrumCanvas(demodSpectrumCanvas);
    demodSpectrumCanvas->attachWaterfallCanvas(demodWaterfallCanvas);
    wxGetApp().getDemodSpectrumProcessor()->attachOutput(demodWaterfallCanvas->getVisualDataQueue());
#else
    demodSpectrumCanvas = nullptr;
    demodWaterfallCanvas = nullptr;
#endif
    demodSignalMeter = makeSignalMeter();
#if CUBICSDR_ENABLE_VIEW_SCOPE
    scopeCanvas = makeScopeCanvas();
    wxGetApp().getScopeProcessor()->setup(DEFAULT_SCOPE_FFT_SIZE);
    wxGetApp().getScopeProcessor()->attachOutput(scopeCanvas->getInputQueue());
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
    wxGetApp().getSpectrumProcessor()->setup(DEFAULT_FFT_SIZE);
    wxGetApp().getSpectrumProcessor()->attachOutput(spectrumCanvas->getVisualDataQueue());
    peakHoldButton = makePeakHoldButton();
    spectrumAvgMeter = makeSpectrumAvgMeter();
    waterfallCanvas = makeWaterfall();
    waterfallDataThread = new FFTVisualDataThread();
    waterfallDataThread->setInputQueue("IQDataInput", wxGetApp().getWaterfallVisualQueue());
    waterfallDataThread->setOutputQueue("FFTDataOutput", waterfallCanvas->getVisualDataQueue());
    waterfallDataThread->getProcessor()->setHideDC(true);
    t_FFTData = new std::thread(&FFTVisualDataThread::threadMain, waterfallDataThread);
    waterfallSpeedMeter = makeWaterfallSpeedMeter();
    bookmarkView = new BookmarkCanvas();
    waterfallCanvas->attachSpectrumCanvas(spectrumCanvas);
    spectrumCanvas->attachWaterfallCanvas(waterfallCanvas);

    buildShellLayout();

    // Primary sizer for the window
    auto *vbox = new wxBoxSizer(wxVERTICAL);
    vbox->Add(shell, 1, wxEXPAND | wxALL, 0);

    this->SetSizer(vbox);

    // Load and apply configuration
    initConfigurationSettings();

    // Initialize accelerators
    initAccelerators();

    // Show the window
    Show();

    restoreShellSplits();

#ifdef _WIN32
    startFrameTimer();
#else
    frameTimer.Start(getFrameIntervalMs());
#endif

    // Force refresh of all
    Refresh();

    // Pop up the device selector; the startup-shown dialog dismisses on
    // Start while manual re-opens stay up for further tweaks.
    wxGetApp().deviceSelector(true);
}

void AppFrame::initIcon() {
#if defined(__linux__) || defined(__FreeBSD__)
    SetIcon(wxICON(cubicsdr));
#endif
#ifdef _WIN32
    SetIcon(wxICON(frame_icon));
#endif

}

void AppFrame::initAccelerators() {
#ifdef USE_HAMLIB
    rigPortDialog = nullptr;
#endif

    wxAcceleratorEntry entries[3];
    entries[0].Set(wxACCEL_CTRL, (int) 'O', wxID_OPEN);
    entries[1].Set(wxACCEL_CTRL, (int) 'S', wxID_SAVE);
    entries[2].Set(wxACCEL_CTRL, (int) 'A', wxID_SAVEAS);

    wxAcceleratorTable accel(3, entries);
    SetAcceleratorTable(accel);
}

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
    wxFileName exePath = wxFileName(wxStandardPaths::Get().GetExecutablePath());
    std::string headerPath = exePath.GetPath().ToStdString();
    headerPath += filePathSeparator + std::string("" CUBICSDR_HEADER_IMAGE);
    wxInitAllImageHandlers();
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
    tree.setPanelVisible(SP_BOOKMARKS, wxGetApp().getConfig()->getBookmarksVisible());

    shell->onSplitChanged = [this](int id, float frac) {
        AppConfig *cfg = wxGetApp().getConfig();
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
        AppConfig *cfg = wxGetApp().getConfig();
        if (id == splitMain) {
            layout.setFrac(splitMain, MAIN_SPLIT_DEFAULT);
            cfg->setMainSplit(MAIN_SPLIT_DEFAULT);
        } else if (id == splitVis) {
            layout.setFrac(splitVis, VIS_SPLIT_DEFAULT);
            cfg->setVisSplit(VIS_SPLIT_DEFAULT);
        }
        shell->Refresh();
    };
}

void AppFrame::restoreShellSplits() {
    AppConfig *cfg = wxGetApp().getConfig();
    SizerLayout::Layout &tree = shell->layout();
    wxSize size = shell->GetClientSize();
    if (size.x <= 0 || size.y <= 0) {
        return;
    }
    float main = splitStoredToFraction(cfg->getMainSplit(), size.y);
    if (main < 0.0f) {
        main = MAIN_SPLIT_DEFAULT;
    }
    float vis = splitStoredToFraction(cfg->getVisSplit(), size.y);
    if (vis < 0.0f) {
        vis = VIS_SPLIT_DEFAULT;
    }
    float bookmarks = splitStoredToFraction(cfg->getBookmarkSplit(), size.x);
    if (bookmarks < 0.0f) {
        bookmarks = BOOKMARK_PX_DEFAULT / (float)size.x;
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
    ThemeMgr::mgr.setTheme(wxGetApp().getConfig()->getTheme());
    bookmarkView->updateTheme();

    // Init Font Scale
    int fontScale = wxGetApp().getConfig()->getFontScale();
    FontScale::setScale((FontScale::Scale)fontScale);

    // Init window position from configuration
    SetMinClientSize(wxSize(512, 384));
    int winX = 0, winY = 0, winW = 0, winH = 0;
    if (wxGetApp().getConfig()->getWindowRect(winX, winY, winW, winH)) {
        SetPosition(wxPoint(winX, winY));
        SetClientSize(winW, winH);
    } else {
        SetClientSize(1280, 600);
        Centre();
    }

    // Init maximize state
    if (wxGetApp().getConfig()->getWindowMaximized()) {
        Maximize();
    }

    // Init frequency snap
    wxGetApp().setFrequencySnap(wxGetApp().getConfig()->getSnap());

    // Init spectrum average speed
    float spectrumAvg = wxGetApp().getConfig()->getSpectrumAvgSpeed();
    spectrumAvgMeter->setLevel(spectrumAvg);
    wxGetApp().getSpectrumProcessor()->setFFTAverageRate(spectrumAvg);

    // Init waterfall speed
    int wflps =wxGetApp().getConfig()->getWaterfallLinesPerSec();
    waterfallSpeedMeter->setLevel(sqrtf(wflps));
    waterfallDataThread->setLinesPerSecond(wflps);
    waterfallCanvas->setLinesPerSecond(wflps);

    // Init modem property collapsed state
    int mpc =wxGetApp().getConfig()->getModemPropsCollapsed();
    if (mpc) {
        modemProps->setCollapsed(true);
    }

#ifdef USE_HAMLIB
    rigModel = wxGetApp().getConfig()->getRigModel();
    rigSerialRate = wxGetApp().getConfig()->getRigRate();
    rigPort = wxGetApp().getConfig()->getRigPort();
#endif
}

ModemPropsCanvas *AppFrame::makeModemProperties() {
    auto *pProperties = new ModemPropsCanvas();

    ModemArgInfoList dummyInfo;
    pProperties->initProperties(dummyInfo, nullptr);
    pProperties->updateTheme();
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
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makePeakHoldButton() {
    auto *pCanvas = new ModeSelectorCanvas("PeakHold");
    pCanvas->addChoice(1, "P");
    pCanvas->setPadding(0, 0);
    pCanvas->setHighlightColor(RGBA4f(0.2f, 0.8f, 0.2f));
    pCanvas->setHelpTip("Peak Hold Toggle (P) - Enable to hold the spectrum peak values.");
    pCanvas->setToggleMode(true);
    pCanvas->setSelection(-1);
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeModemMuteButton() {
    auto *pCanvas = new ModeSelectorCanvas("ModemMute");
    pCanvas->addChoice(1, "M");
    pCanvas->setPadding(0, 0);
    pCanvas->setHighlightColor(RGBA4f(0.8f, 0.2f, 0.2f));
    pCanvas->setHelpTip("Demodulator Mute Toggle (M) - Enable to mute demodulator audio.");
    pCanvas->setToggleMode(true);
    pCanvas->setSelection(-1);
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeSoloModeButton() {
    auto *pCanvas = new ModeSelectorCanvas("SoloMode");
    pCanvas->addChoice(1, "S");
    pCanvas->setPadding(0, 0);
    pCanvas->setHighlightColor(RGBA4f(0.8f, 0.8f, 0.2f));
    pCanvas->setHelpTip("Solo Mode Toggle (S) - Enable to listen to the selected demodulator only.");
    pCanvas->setToggleMode(true);
    pCanvas->setSelection(-1);
    return pCanvas;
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
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeDeltaLockButton() {
    auto *pCanvas = new ModeSelectorCanvas("DeltaLock");
    pCanvas->addChoice(1, "V");
    pCanvas->setPadding(0, 0);
    pCanvas->setHighlightColor(RGBA4f(0.8f, 0.8f, 0.2f));
    pCanvas->setHelpTip("Delta Lock Toggle (V) - Enable to lock modem relative to center frequency.");
    pCanvas->setToggleMode(true);
    pCanvas->setSelection(-1);
    return pCanvas;
}

ModeSelectorCanvas *AppFrame::makeDemodRecordButton() {
    auto *pCanvas = new ModeSelectorCanvas("DemodRecord");
    pCanvas->addChoice(1, "R");
    pCanvas->setPadding(0, 0);
    pCanvas->setHighlightColor(RGBA4f(0.2f, 0.8f, 0.2f));
    pCanvas->setPulseMode(true);
    updateRecordButtonState(pCanvas);
    pCanvas->setToggleMode(true);
    pCanvas->setSelection(-1);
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
    pCanvas->setView(wxGetApp().getConfig()->getCenterFreq(), 300000);
    return pCanvas;
}

WaterfallCanvas *AppFrame::makeWaterfallCanvas() {
    auto *pCanvas = new WaterfallCanvas("DemodWaterfall");
    pCanvas->setup(DEFAULT_DMOD_FFT_SIZE, DEFAULT_DEMOD_WATERFALL_LINES_NB);
    pCanvas->setView(wxGetApp().getConfig()->getCenterFreq(), 300000);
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
    // Defensive: OnClose normally stops the pump, but a
    // Destroy-without-Close path must not leave the timer
    // firing into a destroyed frame.
#ifdef _WIN32
    stopFrameTimer();
#else
    frameTimer.Stop();
#endif

    waterfallDataThread->terminate();
    t_FFTData->join();
}

void AppFrame::initDeviceParams(SDRDeviceInfo *devInfo_in) {
    devInfo = devInfo_in;
    deviceChanged.store(true);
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

    AppConfig::DspModeEnum dspMode = wxGetApp().getConfig()->getDspMode();
    if (dspMode == AppConfig::DSP_ENHANCED) {
        wxGetApp().setChannelizerType(SDRPostThreadChannelizerType::SDRPostPFBCH2);
    } else {
        wxGetApp().setChannelizerType(SDRPostThreadChannelizerType::SDRPostPFBCH);
    }

    wxGetApp().setStreamPacing(wxGetApp().getConfig()->getStreamPacing());

    if (soapyDev->listGains(SOAPY_SDR_RX, 0).empty() && !wxGetApp().getAGCMode()) {
        wxGetApp().setAGCMode(true);
    }

    antennaNames = devInfo->getAntennaNames(SOAPY_SDR_RX, 0);

    settingArgs = soapyDev->getSettingInfo();
    settingsIdMax = wxID_SETTINGS_BASE;
    for (const SoapySDR::ArgInfo &countArg : settingArgs) {
        if (countArg.type == SoapySDR::ArgInfo::STRING && !countArg.options.empty()) {
            settingsIdMax += (int)countArg.options.size();
        } else {
            settingsIdMax++;
        }
    }

    sampleRates = devInfo->getSampleRates(SOAPY_SDR_RX, 0);
    if (!sampleRates.empty()) {
        long minRate = sampleRates.front();
        long maxRate = sampleRates.back();
        if (manualSampleRate > 0 && (manualSampleRate < minRate || manualSampleRate > maxRate)) {
            manualSampleRate = -1;
        }
    }

    if (!wxGetApp().getAGCMode()) {
        shell->layout().setPanelVisible(SP_GAIN, true);
        shell->layout().setSplitMins(
            splitGain, (float)devInfo->getSoapyDevice()->listGains(SOAPY_SDR_RX, 0).size() * 50.0f, 40.0f);
        shell->Refresh();
    } else {
        shell->layout().setPanelVisible(SP_GAIN, false);
        shell->Refresh();
    }

#if USE_HAMLIB
    if (wxGetApp().getConfig()->getRigEnabled() && !wxGetApp().rigIsActive()) {
        enableRig();
        rigEnableWanted = true;
    }

    std::string deviceId = devInfo->getDeviceId();
    DeviceConfig *devConfig = wxGetApp().getConfig()->getDevice(deviceId);

    if (wxGetApp().rigIsActive()) {
        rigSDRIF = devConfig->getRigIF(rigModel);
        if (rigSDRIF) {
            wxGetApp().lockFrequency(rigSDRIF);
        } else {
            wxGetApp().unlockFrequency();
        }
    }
#endif

    deviceChanged.store(false);
}

#ifdef USE_HAMLIB
void AppFrame::enableRig() {
    wxGetApp().stopRig();
    wxGetApp().initRig(rigModel, rigPort, rigSerialRate);

    if (devInfo != nullptr) {
        std::string deviceId = devInfo->getDeviceId();
        DeviceConfig *devConfig = wxGetApp().getConfig()->getDevice(deviceId);
        rigSDRIF = devConfig->getRigIF(rigModel);
        if (rigSDRIF) {
            wxGetApp().lockFrequency(rigSDRIF);
        } else {
            wxGetApp().unlockFrequency();
        }
    } else {
        wxGetApp().unlockFrequency();
    }
    
    wxGetApp().getConfig()->setRigEnabled(true);
}

void AppFrame::disableRig() {
    wxGetApp().stopRig();
    wxGetApp().unlockFrequency();
    wxGetApp().getConfig()->setRigEnabled(false);
}

#ifdef USE_HAMLIB
int AppFrame::getMenuRigModel() {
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
    if (rigPortDialog == nullptr) {
        return;
    }
    if (!portName.empty()) {
        rigPort = portName;

        wxGetApp().stopRig();
        wxGetApp().initRig(rigModel, rigPort, rigSerialRate);
        
        Refresh();
    }
    rigPortDialog->EndModal(0);
    delete rigPortDialog;
    rigPortDialog = nullptr;
}


void AppFrame::dismissRigControlPortDialog() {
    rigPortDialog->EndModal(0);
    delete rigPortDialog;
    rigPortDialog = nullptr;
}

#endif


void AppFrame::OnMenu(wxCommandEvent &event) {
    dispatchMenuAction(event.GetId());
}

bool AppFrame::dispatchMenuAction(int id) {
    return actionOnMenuAbout(id)
    || actionOnMenuSDRStartStop(id)
    || actionOnMenuFrameRate(id)
    || actionOnMenuFftSize(id)
    || actionOnMenuDsp(id)
    || actionOnMenuPacing(id)
    || actionOnMenuLatency(id)
    || actionOnMenuTips(id)
    || actionOnMenuIQSwap(id)
    || actionOnMenuFreqOffset(id)
    || actionOnMenuDBOffset(id)
    || actionOnMenuAGC(id)
    || actionOnMenuSDRDevices(id)
    || actionOnMenuSetPPM(id)
    || actionOnMenuLoadSave(id)
    || actionOnMenuReset(id)
    || actionOnMenuClose(id)
    || actionOnMenuSettings(id)
    || actionOnMenuSampleRate(id)
    || actionOnMenuAudioSampleRate(id)
    || actionOnMenuRecording(id)
    || actionOnMenuDisplay(id)
    //Optional : Rig
    || actionOnMenuRig(id);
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
    shell->layout().setPanelVisible(SP_BOOKMARKS, !isBookmarksPanelVisible());
    shell->Refresh();
}

bool AppFrame::actionOnMenuDisplay(int id) {

    //by default, is managed.
    bool bManaged = true;

    if (id == wxID_THEME_DEFAULT) {
        ThemeMgr::mgr.setTheme(COLOR_THEME_DEFAULT);
    }
    else if (id == wxID_THEME_DEFAULT_JET) {
		ThemeMgr::mgr.setTheme(COLOR_THEME_DEFAULT_JET);
	}
    else if (id == wxID_THEME_SHARP) {
        ThemeMgr::mgr.setTheme(COLOR_THEME_SHARP);
    }
    else if (id == wxID_THEME_BW) {
        ThemeMgr::mgr.setTheme(COLOR_THEME_BW);
    }
    else if (id == wxID_THEME_RAD) {
        ThemeMgr::mgr.setTheme(COLOR_THEME_RAD);
    }
    else if (id == wxID_THEME_TOUCH) {
        ThemeMgr::mgr.setTheme(COLOR_THEME_TOUCH);
    }
    else if (id == wxID_THEME_HD) {
        ThemeMgr::mgr.setTheme(COLOR_THEME_HD);
    }
    else if (id == wxID_THEME_RADAR) {
        ThemeMgr::mgr.setTheme(COLOR_THEME_RADAR);
    }
    //Display : font sizes
    else if (id == wxID_DISPLAY_BASE) {
        FontScale::setScale(FontScale::SCALE_NORMAL);
    }
    else if (id == wxID_DISPLAY_BASE + 1) {
        FontScale::setScale(FontScale::SCALE_MEDIUM);
    }
    else if (id == wxID_DISPLAY_BASE + 2) {
        FontScale::setScale(FontScale::SCALE_LARGE);
    }
    else if (id == wxID_DISPLAY_BOOKMARKS) {
        toggleBookmarks();
    }
    else {
        bManaged = false;
    }

    //update theme choice in children elements:  
    if (id >= wxID_THEME_DEFAULT && id <= wxID_THEME_RADAR) {
       
        modemProps->updateTheme();
        bookmarkView->updateTheme();
    }

    //force all windows refresh
    if (bManaged) {
        Refresh();
        shell->Refresh();
    }

    return bManaged;
}

bool AppFrame::actionOnMenuReset(int id) {

    if (id == wxID_RESET) {

        wxGetApp().getDemodMgr().terminateAll();
        wxGetApp().setFrequency(98000000);
        wxGetApp().getDemodMgr().setLastDemodulatorType("FMS");
        demodModeSelector->setSelection("FMS");
        wxGetApp().getDemodMgr().setLastMuted(false);
        wxGetApp().getDemodMgr().setLastBandwidth(DEFAULT_DEMOD_BW);
        wxGetApp().getDemodMgr().setLastGain(1.0);
        wxGetApp().getDemodMgr().setLastSquelchLevel(-100);
        waterfallCanvas->setBandwidth(wxGetApp().getSampleRate());
        waterfallCanvas->setCenterFrequency(wxGetApp().getFrequency());
        spectrumCanvas->setBandwidth(wxGetApp().getSampleRate());
        spectrumCanvas->setCenterFrequency(wxGetApp().getFrequency());
        waterfallDataThread->setLinesPerSecond(DEFAULT_WATERFALL_LPS);
        waterfallCanvas->setLinesPerSecond(DEFAULT_WATERFALL_LPS);
        waterfallSpeedMeter->setLevel(sqrt(DEFAULT_WATERFALL_LPS));
        wxGetApp().getSpectrumProcessor()->setFFTAverageRate(0.5f);
        spectrumAvgMeter->setLevel(0.5f);

        currentSessionFile = "";
        updateTitle();
		currentBookmarkFile = "";
        shell->layout().setPanelVisible(SP_BOOKMARKS, true);
        //force all windows refresh
        Refresh();

        return true;
    }

    return false;
}

bool AppFrame::actionOnMenuAbout(int id) {

#ifdef __APPLE__
    if (id == wxApp::s_macAboutMenuItemId) {
#else 
    if (id == wxID_ABOUT_CUBICSDR) {
#endif
        if (aboutDlg != nullptr) {
            aboutDlg->Raise();
            aboutDlg->SetFocus();
        }
        else {
            aboutDlg = new AboutDialog(nullptr);
            aboutDlg->Connect(wxEVT_CLOSE_WINDOW, wxCommandEventHandler(AppFrame::OnAboutDialogClose), nullptr, this);

            aboutDlg->Show();
        }

        return true;
    }

    return false;
}

bool AppFrame::actionOnMenuSettings(int id) {

    int antennaIdMax = wxID_ANTENNAS_BASE + antennaNames.size();
    
    if (id >= wxID_ANTENNAS_BASE && id < antennaIdMax) {

        wxGetApp().setAntennaName(antennaNames[id - wxID_ANTENNAS_BASE]);

        return true;
    } 
    else if (id >= wxID_SETTINGS_BASE && id < settingsIdMax) {

        int setIdx = id - wxID_SETTINGS_BASE;
        int menuIdx = 0;

        for (auto & arg : settingArgs) {
            if (arg.type == SoapySDR::ArgInfo::STRING && !arg.options.empty() && setIdx >= menuIdx && setIdx < menuIdx + (int)arg.options.size()) {
                int optIdx = setIdx - menuIdx;
                wxGetApp().getSDRThread()->writeSetting(arg.key, arg.options[optIdx]);
                break;
            }
            else if (arg.type == SoapySDR::ArgInfo::STRING && !arg.options.empty()) {
                menuIdx += arg.options.size();
            }
            else if (menuIdx == setIdx) {
                if (arg.type == SoapySDR::ArgInfo::BOOL) {
                    wxGetApp().getSDRThread()->writeSetting(arg.key, (wxGetApp().getSDRThread()->readSetting(arg.key) == "true") ? "false" : "true");
                    break;
                }
                else if (arg.type == SoapySDR::ArgInfo::STRING) {
                    std::string key = arg.key;
                    openPrompt(arg.name, arg.description,
                        wxGetApp().getSDRThread()->readSetting(arg.key), false, 0, 0,
                        [key](const std::string &value) {
                            if (!value.empty()) {
                                wxGetApp().getSDRThread()->writeSetting(key, value);
                            }
                        });
                    break;
                }
                else if (arg.type == SoapySDR::ArgInfo::INT) {
                    int currentVal;
                    try {
                        currentVal = std::stoi(wxGetApp().getSDRThread()->readSetting(arg.key));
                    }
                    catch (const std::invalid_argument &) {
                        currentVal = 0;
                    }
                    std::string key = arg.key;
                    openPrompt(arg.name, arg.description, std::to_string(currentVal), true,
                        (long long)arg.range.minimum(), (long long)arg.range.maximum(),
                        [key](const std::string &value) {
                            wxGetApp().getSDRThread()->writeSetting(key, value);
                        });
                    break;
                }
                else if (arg.type == SoapySDR::ArgInfo::FLOAT) {
                    std::string key = arg.key;
                    openPrompt(arg.name, arg.description,
                        wxGetApp().getSDRThread()->readSetting(arg.key), false, 0, 0,
                        [key](const std::string &value) {
                            try {
                                wxGetApp().getSDRThread()->writeSetting(key, value);
                            }
                            catch (const std::invalid_argument &) {
                                // ...
                            }
                        });
                    break;
                }
                else {
                    menuIdx++;
                }
            }
            else {
                menuIdx++;
            }
        } //end for
		
        return true;
    }

    return false;
}

bool AppFrame::actionOnMenuAGC(int id) {

    if (id == wxID_AGC_CONTROL) {

        if (wxGetApp().getDevice() == nullptr) {
            return true;
        }
        if (!wxGetApp().getAGCMode()) {
            wxGetApp().setAGCMode(true);
            shell->layout().setPanelVisible(SP_GAIN, false);
            shell->Refresh();
        }
        else {
            wxGetApp().setAGCMode(false);
            shell->layout().setPanelVisible(SP_GAIN, true);
            shell->layout().setSplitMins(splitGain,
                (float)wxGetApp().getDevice()->getSoapyDevice()->listGains(SOAPY_SDR_RX, 0).size() * 40.0f,
                40.0f);
            shell->Refresh();
            gainCanvas->updateGainUI();
        }

        //full Refresh, some graphical elements has changed
        Refresh();

        return true;
    }

    return false;
}

bool AppFrame::actionOnMenuSampleRate(int id) {

    if (id == wxID_BANDWIDTH_MANUAL) {
        wxGetApp().setSampleRate(manualSampleRate);
        return true;
    }
    else if (id == wxID_BANDWIDTH_MANUAL_DIALOG) {

        int rateHigh = 0, rateLow = 0;

        SDRDeviceInfo *dev = wxGetApp().getDevice();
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
                std::to_string(manualSampleRate > 0 ? manualSampleRate : wxGetApp().getSampleRate()),
                true, rateLow, rateHigh, [this](const std::string &value) {
                    manualSampleRate = std::stol(value);
                    wxGetApp().setSampleRate(manualSampleRate);
                });
        }

        return true;
    }
    else if (id >= wxID_BANDWIDTH_BASE && id < wxID_BANDWIDTH_BASE + (int)sampleRates.size()) {

        wxGetApp().setSampleRate(sampleRates[id - wxID_BANDWIDTH_BASE]);
        return true;
    }

    return false;
}

bool AppFrame::actionOnMenuAudioSampleRate(int id) {

    if (id >= wxID_AUDIO_BANDWIDTH_BASE) {

        int evId = id;

        auto outputDevices = wxGetApp().getDemodMgr().getOutputDevices();

        int i = 0;
        for (auto & outputDevice : outputDevices) {
            int menu_id = wxID_AUDIO_BANDWIDTH_BASE + wxID_AUDIO_DEVICE_MULTIPLIER * outputDevice.first;

            int j = 0;
            for (auto srate = outputDevice.second.sampleRates.begin(); srate != outputDevice.second.sampleRates.end();
                srate++) {

                if (evId == menu_id + j) {
                    AudioThread::setDeviceSampleRate(outputDevice.first, *srate);

                    return true;
                }

                j++;
            }
            i++;
        }
    }

    return false;
}

bool AppFrame::actionOnMenuLoadSave(int id) {

    if (id == wxID_SAVE) {

        if (!currentSessionFile.empty()) {
            saveSession(currentSessionFile);
        }
        else {
            wxFileDialog saveFileDialog(this, _("Save XML Session file"), "", "", "XML files (*.xml)|*.xml", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
            if (saveFileDialog.ShowModal() == wxID_CANCEL) {
                return true;
            }
            saveSession(saveFileDialog.GetPath().ToStdString());
        }

        return true;
    }
    else if (id == wxID_OPEN) {
        wxFileDialog openFileDialog(this, _("Open XML Session file"), "", "", "XML files (*.xml)|*.xml", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (openFileDialog.ShowModal() == wxID_CANCEL) {
            return true;
        }
        loadSession(openFileDialog.GetPath().ToStdString());

        return true;
    }
    else if (id == wxID_SAVEAS) {
        wxFileDialog saveFileDialog(this, _("Save XML Session file"), "", "", "XML files (*.xml)|*.xml", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (saveFileDialog.ShowModal() == wxID_CANCEL) {
            return true;
        }
        saveSession(saveFileDialog.GetPath().ToStdString());

        return true;
    }

	//save mecanic for bookmark files
    else if (id == wxID_SAVE_BOOKMARKS) {

		if (!currentBookmarkFile.empty()) {
			wxGetApp().getBookmarkMgr().saveToFile(currentBookmarkFile, false, true);
		}
		else {
			wxFileDialog saveFileDialog(this, _("Save XML Bookmark file"), "", "", "XML files (*.xml)|*.xml", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
			if (saveFileDialog.ShowModal() == wxID_CANCEL) {
				return true;
			}

			// Make sure the file name actually ends in .xml
			std::string fileName = saveFileDialog.GetPath().ToStdString();
			std::string lcFileName = fileName;

			std::transform(lcFileName.begin(), lcFileName.end(), lcFileName.begin(), ::tolower);

			if (lcFileName.find_last_of(".xml") != lcFileName.length() - 1) {
				fileName.append(".xml");
			}

			wxGetApp().getBookmarkMgr().saveToFile(fileName, false, true);
			currentBookmarkFile = fileName;
		}

		return true;
	}
    else if (id == wxID_OPEN_BOOKMARKS) {

		wxFileDialog openFileDialog(this, _("Open XML Bookmark file"), "", "", "XML files (*.xml)|*.xml", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
		if (openFileDialog.ShowModal() == wxID_CANCEL) {
			return true;
		}
		if (wxGetApp().getBookmarkMgr().loadFromFile(openFileDialog.GetPath().ToStdString(), false, true)) {
			
			wxGetApp().getBookmarkMgr().updateBookmarks();
			wxGetApp().getBookmarkMgr().updateActiveList();

			currentBookmarkFile = openFileDialog.GetPath().ToStdString();
		}
		else {
			//failure at loading.
			currentBookmarkFile = "";
		}

		return true;
	}
    else if (id == wxID_SAVEAS_BOOKMARKS) {

		wxFileDialog saveFileDialog(this, _("Save XML Bookmark file"), "", "", "XML files (*.xml)|*.xml", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
		if (saveFileDialog.ShowModal() == wxID_CANCEL) {
			return true;
		}

		// Make sure the file name actually ends in .xml
		std::string fileName = saveFileDialog.GetPath().ToStdString();
		std::string lcFileName = fileName;

		std::transform(lcFileName.begin(), lcFileName.end(), lcFileName.begin(), ::tolower);

		if (lcFileName.find_last_of(".xml") != lcFileName.length() - 1) {
			fileName.append(".xml");
		}

		wxGetApp().getBookmarkMgr().saveToFile(fileName, false, true);
		currentBookmarkFile = fileName;

		return true;
	}
    else if (id == wxID_RESET_BOOKMARKS) {

        showBookmarkReset();

		return true;
	}

    return false;
}

bool AppFrame::actionOnMenuRecording(int id) {

	if (id == wxID_RECORDING_PATH) {

		std::string recPath = wxGetApp().getConfig()->getRecordingPath();

		wxDirDialog recPathDialog(this, _("File Path for Recordings"), recPath, wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
		if (recPathDialog.ShowModal() == wxID_CANCEL) {
			return true;
		}

		wxGetApp().getConfig()->setRecordingPath(recPathDialog.GetPath().ToStdString());

		updateRecordButtonState(demodRecordButton);
		return true;

	}
	else if (id == wxID_RECORDING_SQUELCH_SILENCE) {

		wxGetApp().getConfig()->setRecordingSquelchOption(AudioSinkFileThread::SQUELCH_RECORD_SILENCE);

		return true;
	}
	else if (id == wxID_RECORDING_SQUELCH_SKIP) {

		wxGetApp().getConfig()->setRecordingSquelchOption(AudioSinkFileThread::SQUELCH_SKIP_SILENCE);

		return true;
	}
	else if (id == wxID_RECORDING_SQUELCH_ALWAYS) {
		
		wxGetApp().getConfig()->setRecordingSquelchOption(AudioSinkFileThread::SQUELCH_RECORD_ALWAYS);

		return true;
	}
	else if (id == wxID_RECORDING_FILE_TIME_LIMIT) {

		int currentFileLimitSeconds = wxGetApp().getConfig()->getRecordingFileTimeLimit();

		openPrompt("File Time Limit",
			"\nFile time limit:\n\nCreates a new file automatically, each time the recording lasts longer than the limit, named according to the current time.\n\n  min: 0 s (no limit), max: 36000 s (10 hours)\n",
			std::to_string(currentFileLimitSeconds > 0 ? currentFileLimitSeconds : 0), true, 0,
			36000, [](const std::string &value) {
				wxGetApp().getConfig()->setRecordingFileTimeLimit(std::stoi(value));
			});

		return true;
	}

	return false;
}

bool AppFrame::actionOnMenuRig(int id) {

    bool bManaged = false;

#ifdef USE_HAMLIB

    bool resetRig = false;
    RigList &rl = RigThread::enumerate();
    if (id >= wxID_RIG_MODEL_BASE && id < wxID_RIG_MODEL_BASE + (int)rl.size()) {

        int rigIdx = id - wxID_RIG_MODEL_BASE;

        rigModel = rl[rigIdx]->rig_model;

        if (devInfo != nullptr) {
            std::string deviceId = devInfo->getDeviceId();
            DeviceConfig *devConfig = wxGetApp().getConfig()->getDevice(deviceId);

            rigSDRIF = devConfig->getRigIF(rigModel);
            if (rigSDRIF) {
                wxGetApp().lockFrequency(rigSDRIF);
            } else {
                wxGetApp().unlockFrequency();
            }
        } else {
            wxGetApp().unlockFrequency();
        }

        resetRig = true;
        bManaged = true;
    }

    int rigSerialIdMax = wxID_RIG_SERIAL_BASE + rigSerialRates.size();

    if (id >= wxID_RIG_SERIAL_BASE && id < rigSerialIdMax) {
        int serialIdx = id - wxID_RIG_SERIAL_BASE;
        rigSerialRate = rigSerialRates[serialIdx];
        resetRig = true;
        bManaged = true;
    }

    if (id == wxID_RIG_PORT) {
        if (rigPortDialog == nullptr) {
            rigPortDialog = new PortSelectorDialog(this, wxID_ANY, rigPort);
            rigPortDialog->ShowModal();
        }
    }

    if (id == wxID_RIG_TOGGLE) {
        resetRig = false;
        if (!wxGetApp().rigIsActive()) {
            enableRig();
            rigEnableWanted = true;
        } else {
            disableRig();
            rigEnableWanted = false;
        }

        bManaged = true;
    }

    if (id == wxID_RIG_SDR_IF) {
        if (devInfo != nullptr) {
            std::string deviceId = devInfo->getDeviceId();
            DeviceConfig *devConfig = wxGetApp().getConfig()->getDevice(deviceId);
            openPrompt("Frequency", "Rig SDR-IF Frequency (Hz)",
                std::to_string(devConfig->getRigIF(rigModel)), true, 0, 2000000000,
                [this](const std::string &value) {
                    rigSDRIF = std::stoll(value);
                    std::string devId = devInfo != nullptr ? devInfo->getDeviceId() : "";
                    if (!devId.empty()) {
                        wxGetApp().getConfig()->getDevice(devId)->setRigIF(rigModel, rigSDRIF);
                    }
                    if (rigSDRIF && wxGetApp().rigIsActive()) {
                        wxGetApp().lockFrequency(rigSDRIF);
                    } else {
                        wxGetApp().unlockFrequency();
                    }
                });
        }
        bManaged = true;
    }

    if (id == wxID_RIG_CONTROL) {
        if (wxGetApp().rigIsActive()) {
            RigThread *rt = wxGetApp().getRigThread();
            rt->setControlMode(!rt->getControlMode());
            wxGetApp().getConfig()->setRigControlMode(rt->getControlMode());
        } else {
            wxGetApp().getConfig()->setRigControlMode(!wxGetApp().getConfig()->getRigControlMode());
        }
        bManaged = true;
    }

    if (id == wxID_RIG_FOLLOW) {
        if (wxGetApp().rigIsActive()) {
            RigThread *rt = wxGetApp().getRigThread();
            rt->setFollowMode(!rt->getFollowMode());
            wxGetApp().getConfig()->setRigFollowMode(rt->getFollowMode());
        } else {
            wxGetApp().getConfig()->setRigFollowMode(!wxGetApp().getConfig()->getRigFollowMode());
        }

        bManaged = true;
    }

    if (id == wxID_RIG_CENTERLOCK) {
        if (wxGetApp().rigIsActive()) {
            RigThread *rt = wxGetApp().getRigThread();
            rt->setCenterLock(!rt->getCenterLock());
            wxGetApp().getConfig()->setRigCenterLock(rt->getCenterLock());
        } else {
            wxGetApp().getConfig()->setRigCenterLock(!wxGetApp().getConfig()->getRigCenterLock());
        }

        bManaged = true;
    }

    if (id == wxID_RIG_FOLLOW_MODEM) {
        if (wxGetApp().rigIsActive()) {
            RigThread *rt = wxGetApp().getRigThread();
            rt->setFollowModem(!rt->getFollowModem());
            wxGetApp().getConfig()->setRigFollowModem(rt->getFollowModem());
        } else {
            wxGetApp().getConfig()->setRigFollowModem(!wxGetApp().getConfig()->getRigFollowModem());
        }

        bManaged = true;
    }

    if (wxGetApp().rigIsActive() && resetRig) {
        wxGetApp().stopRig();
        wxGetApp().initRig(rigModel, rigPort, rigSerialRate);
    }
#endif

    return bManaged;
}

bool AppFrame::actionOnMenuClose(int id) {
    if (id == wxID_CLOSE || id == wxID_EXIT) {
        Close(false);
        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuSetPPM(int id) {
    if (id == wxID_SET_PPM) {
        openPrompt("Frequency Correction",
            "Frequency correction for device in PPM.\ni.e. -51 for -51 PPM\n\nNote: you can adjust PPM interactively\nby holding ALT over the frequency tuning bar.\n",
            std::to_string(wxGetApp().getPPM()), true, -1000, 1000,
            [](const std::string &value) { wxGetApp().setPPM(std::stoll(value)); });

        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuSDRDevices(int id) {
    if (id == wxID_SDR_DEVICES) {
        wxGetApp().deviceSelector();
        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuDBOffset(int id) {
    if (id == wxID_SET_DB_OFFSET) {
        openPrompt("Power Level Offset",
            "Shift the displayed RF power level by this amount.\ni.e. -30 for -30 dB",
            std::to_string(wxGetApp().getConfig()->getDBOffset()), true, -1000, 1000,
            [](const std::string &value) {
                wxGetApp().getConfig()->setDBOffset((int)std::stoll(value));
            });
        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuFreqOffset(int id) {
    if (id == wxID_SET_FREQ_OFFSET) {
        //enter in kHz to accommodate > 2GHz shifts for down/upconverters on 32 bit platforms.
        openPrompt("Frequency Offset",
            "Shift the displayed frequency by this amount of kHz.\ni.e. -125000 for -125 MHz",
            std::to_string((long long)(wxGetApp().getOffset() / 1000.0)), true, -2000000000,
            2000000000, [](const std::string &value) {
                wxGetApp().setOffset(std::stoll(value) * 1000);
            });
        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuIQSwap(int id) {
    if (id == wxID_SET_IQSWAP) {
        wxGetApp().getSDRThread()->setIQSwap(!wxGetApp().getSDRThread()->getIQSwap());
        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuTips(int id) {
    if (id == wxID_SET_TIPS) {
        wxGetApp().getConfig()->setShowTips(!wxGetApp().getConfig()->getShowTips());
        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuFrameRate(int id) {
    if (id >= wxID_FRAME_BASE && id <= wxID_FRAME_BASE + (int) AppConfig::FRAME_HIGH) {

        int frameEnumAsInt = id - wxID_FRAME_BASE;
        AppConfig::FrameRateEnum frameEnumSet = AppConfig::FRAME_NORMAL;

        if (frameEnumAsInt == (int) AppConfig::FRAME_HIGH) {
            frameEnumSet = AppConfig::FRAME_HIGH;

        } else if (frameEnumAsInt == (int) AppConfig::FRAME_LOW) {
            frameEnumSet = AppConfig::FRAME_LOW;
        }

        wxGetApp().getConfig()->setFrameRate(frameEnumSet);
#ifdef _WIN32
        startFrameTimer();
#else
        frameTimer.Start(getFrameIntervalMs());
#endif

        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuFftSize(int id) {
    if (id >= wxID_FFT_BASE && id <= wxID_FFT_BASE + 3) {
        int fftSizes[] = {1024, DEFAULT_FFT_SIZE, 4096, 8192};
        int fftSize = fftSizes[id - wxID_FFT_BASE];

        wxGetApp().getConfig()->setSpectrumFFTSize(fftSize);
        setMainWaterfallFFTSize(effectiveSpectrumFFT(fftSize, wxGetApp().getSampleRate()));

        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuDsp(int id) {
    if (id >= wxID_DSP_BASE && id <= wxID_DSP_BASE + (int) AppConfig::DSP_ENHANCED) {

        AppConfig::DspModeEnum dspEnumSet = AppConfig::DSP_NORMAL;

        if (id - wxID_DSP_BASE == (int) AppConfig::DSP_ENHANCED) {
            dspEnumSet = AppConfig::DSP_ENHANCED;
        }

        wxGetApp().getConfig()->setDspMode(dspEnumSet);

        //update Channelizer mode:
        if (dspEnumSet == AppConfig::DSP_ENHANCED) {
            wxGetApp().setChannelizerType(SDRPostPFBCH2);
        } else {
            wxGetApp().setChannelizerType(SDRPostPFBCH);
        }

        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuPacing(int id) {
    if (id >= wxID_PACING_BASE && id <= wxID_PACING_BASE + 1) {

        bool pacingSet = (id - wxID_PACING_BASE) == 1;

        wxGetApp().getConfig()->setStreamPacing(pacingSet);
        wxGetApp().setStreamPacing(pacingSet);

        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuLatency(int id) {
    if (id >= wxID_LATENCY_BASE && id < wxID_LATENCY_BASE + kLatencyFrameCount) {
        int frames = (int)kLatencyFrameLevels[id - wxID_LATENCY_BASE];

        wxGetApp().getConfig()->setAudioBufferFrames(frames);
        AudioThread::setBufferFrames(frames);

        return true;
    }
    return false;
}

bool AppFrame::actionOnMenuSDRStartStop(int id) {
    if (id == wxID_SDR_START_STOP) {
        if (!wxGetApp().getSDRThread()->isTerminated()) {
            wxGetApp().stopDevice(true, 2000);
        } else {
            SDRDeviceInfo *dev = wxGetApp().getDevice();
            if (dev != nullptr) {
                wxGetApp().setDevice(dev, 0);
            }
        }
        return true;
    }
    return false;
}

void AppFrame::OnMove(wxMoveEvent& event) {
    trackWindowGeometry();
    event.Skip();
}

void AppFrame::OnSize(wxSizeEvent& event) {
    trackWindowGeometry();
    event.Skip();
}

void AppFrame::trackWindowGeometry() {
    if (!IsShown() || IsIconized()) {
        return;
    }
#ifdef __APPLE__
    if (GetPosition().y <= 0) {
        return;
    }
#endif
    if (!IsMaximized()) {
        wxGetApp().getConfig()->setWindow(GetPosition().x, GetPosition().y, GetClientSize().x, GetClientSize().y);
    }
    wxGetApp().getConfig()->setWindowMaximized(IsMaximized());
}

void AppFrame::OnClose(wxCloseEvent& event) {
#ifdef _WIN32
    stopFrameTimer();
#else
    frameTimer.Stop();
#endif
    wxGetApp().closeDeviceSelector();
    if (aboutDlg) {
        aboutDlg->Destroy();
    }

    if (wxGetApp().getDemodSpectrumProcessor()) {
        wxGetApp().getDemodSpectrumProcessor()->removeOutput(demodSpectrumCanvas->getVisualDataQueue());
        wxGetApp().getDemodSpectrumProcessor()->removeOutput(demodWaterfallCanvas->getVisualDataQueue());
    }
    wxGetApp().getSpectrumProcessor()->removeOutput(spectrumCanvas->getVisualDataQueue());

    if (saveDisabled) {
        event.Skip();
        return;
    }
    
    trackWindowGeometry();
    wxGetApp().getConfig()->setTheme(ThemeMgr::mgr.getTheme());
    wxGetApp().getConfig()->setFontScale(FontScale::getScale());
    wxGetApp().getConfig()->setSnap(wxGetApp().getFrequencySnap());
    wxGetApp().getConfig()->setCenterFreq(wxGetApp().getFrequency());
    wxGetApp().getConfig()->setSpectrumAvgSpeed(wxGetApp().getSpectrumProcessor()->getFFTAverageRate());
    wxGetApp().getConfig()->setWaterfallLinesPerSec(waterfallDataThread->getLinesPerSecond());
    wxGetApp().getConfig()->setManualDevices(SDREnumerator::getManuals());
    wxGetApp().getConfig()->setModemPropsCollapsed(modemProps->isCollapsed());
    wxGetApp().getConfig()->setBookmarksVisible(isBookmarksPanelVisible());
#ifdef USE_HAMLIB
    wxGetApp().getConfig()->setRigModel(rigModel);
    wxGetApp().getConfig()->setRigRate(rigSerialRate);
    wxGetApp().getConfig()->setRigPort(rigPort);
#endif
    wxGetApp().getConfig()->save();
    wxGetApp().getBookmarkMgr().saveToFile("bookmarks.xml");
    event.Skip();
}

void AppFrame::OnNewWindow(wxCommandEvent& WXUNUSED(event)) {
    new AppFrame();
}

#ifdef _WIN32
namespace {
const UINT WM_FRAME_TICK = WM_APP + 7;
}

// Periodic multimedia-timer callback; posts one tick message per period.
void CALLBACK AppFrame::frameMMTimerProc(UINT /*uTimerID*/, UINT /*uMsg*/, DWORD_PTR dwUser, DWORD_PTR /*dw1*/, DWORD_PTR /*dw2*/) {
    AppFrame *frame = reinterpret_cast<AppFrame *>(dwUser);
    if (frame && !frame->frameTickPending.exchange(true)) {
        // Post a real window message rather than queueing a wx event: modal
        // loops (e.g. menu tracking) dispatch window messages directly but do
        // not flush wx's pending event list, so QueueEvent would stall there.
        if (!PostMessage((HWND)frame->GetHWND(), WM_FRAME_TICK, 0, 0)) {
            frame->frameTickPending.store(false);
        }
    }
}

void AppFrame::startFrameTimer() {
    stopFrameTimer();
    frameTickPending.store(false);
    frameMMTimerId = timeSetEvent(getFrameIntervalMs(), 1, &AppFrame::frameMMTimerProc, (DWORD_PTR)this,
                                 TIME_PERIODIC | TIME_CALLBACK_FUNCTION);
    if (!frameMMTimerId) {
        frameTimer.Start(getFrameIntervalMs());
    }
}

void AppFrame::stopFrameTimer() {
    if (frameMMTimerId) {
        timeKillEvent(frameMMTimerId);
        frameMMTimerId = 0;
    }
    frameTimer.Stop();
}
#endif

void AppFrame::tickFrame() {
    userDemodBusy.store(computeUserDemodBusy());
#ifdef _WIN32
    frameTickPending.store(false);
    // A menu owns keyboard input while open; yanking focus mid-menu would
    // fight menu navigation.
    if (!menuState().dropdownOpen && scopeCanvas && scopeCanvas->hasFocus()) {
        scopeCanvas->setFocused(false);
        waterfallCanvas->setFocused(true);
        shell->SetFocus();
    }
#endif

    // Retune the pump when streaming starts or stops; the interval comes
    // from getFrameIntervalMs(), which runs slow while no device is active.
    bool idleTick = (wxGetApp().getSDRThread()->getDevice() == nullptr);
    if (idleTick != lastIdleTickState) {
        lastIdleTickState = idleTick;
#ifdef _WIN32
        startFrameTimer();
#else
        frameTimer.Start(getFrameIntervalMs());
#endif
    }

    processFrame();
    // Bookmark updates ride the frame tick: the idle-priority update timer
    // can stall for seconds under burst load while frames keep flowing.
    if (bookmarkView) { bookmarkView->pollUpdates(); }

    shell->tick();
}

void AppFrame::OnFrameTimer(wxTimerEvent& /*event*/) {
    tickFrame();
}



#ifdef _WIN32
WXLRESULT AppFrame::MSWWindowProc(WXUINT nMsgCode, WXWPARAM wParam, WXLPARAM lParam) {
    if (nMsgCode == WM_FRAME_TICK) {
        tickFrame();
        return 0;
    }
    return wxFrame::MSWWindowProc(nMsgCode, wParam, lParam);
}
#endif

int AppFrame::getFrameIntervalMs() {
    // No device streaming: repaint work dominates idle CPU, so run the pump
    // at the low frame rate regardless of the selected Frame Rate setting.
    if (wxGetApp().getSDRThread()->getDevice() == nullptr) {
        return 66;
    }
    switch (wxGetApp().getConfig()->getFrameRate()) {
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

    DemodulatorInstancePtr demod = wxGetApp().getDemodMgr().getCurrentModem();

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
            demodRecordButton->requestRefresh();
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
    if (rigEnableWanted && !wxGetApp().rigIsActive()) {
        rigEnableWanted = false;
        wxGetApp().stopRig();
        wxGetApp().getConfig()->setRigEnabled(false);
    }
}
#endif

void AppFrame::handlePeakHold() {
    int peakHoldMode = peakHoldButton->getSelection();
    if (peakHoldButton->modeChanged()) {
        wxGetApp().getSpectrumProcessor()->setPeakHold(peakHoldMode == 1);

        //make the peak hold act on the current dmod also, like a zoomed-in version.
        if (wxGetApp().getDemodSpectrumProcessor()) {
            wxGetApp().getDemodSpectrumProcessor()->setPeakHold(peakHoldMode == 1);
        }
        peakHoldButton->clearModeChanged();
    }
}

void AppFrame::handleModemProperties() {
    DemodulatorInstancePtr demod = wxGetApp().getDemodMgr().getCurrentModem();

    if (modemPropertiesUpdated.load() && demod && demod->isModemInitialized()) {

        //reset notification flag
        modemPropertiesUpdated.store(false);

        modemProps->initProperties(demod->getModemArgs(), demod);
        modemProps->updateTheme();
        modemProps->fitColumns();
#if ENABLE_DIGITAL_LAB
        if (demod->getModemType() == "digital") {
            auto *outp = (ModemDigitalOutputConsole *) demod->getOutput();
            if (!outp->getDialog()) {
                outp->setTitle(demod->getDemodulatorType() + ": " + frequencyToStr(demod->getFrequency()));
                outp->setDialog(new DigitalConsole(this, outp));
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
        modemProps->fitColumns(wantPropsWidth);
        shell->Refresh();
    }
}

void AppFrame::handleScopeSpectrumProcessors() {
    SpectrumVisualProcessor *proc = wxGetApp().getSpectrumProcessor();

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

        menuState().statusText =
            wxString::Format(wxT("Spectrum averaging speed changed to %0.2f%%."), val * 100.0).ToStdString();
    }

    SpectrumVisualProcessor *dproc = wxGetApp().getDemodSpectrumProcessor();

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
        menuState().statusText =
            wxString::Format(wxT("Waterfall max speed changed to %d lines per second."), lps).ToStdString();
    }

    wproc->setView(waterfallCanvas->getViewState(), waterfallCanvas->getCenterFrequency(),
                   waterfallCanvas->getBandwidth());

    proc->setView(wproc->isView(), wproc->getCenterFrequency(), wproc->getBandwidth());
}

void AppFrame::handleScopeProcessor() {
    if (scopeCanvas) {
        scopeCanvas->setPPMMode(demodTuner->isAltDown());

        wxGetApp().getScopeProcessor()->setScopeEnabled(scopeCanvas->scopeVisible());
        wxGetApp().getScopeProcessor()->setSpectrumEnabled(scopeCanvas->spectrumVisible());
        wxGetApp().getAudioVisualQueue()->set_max_num_items(
                (scopeCanvas->scopeVisible() ? 1 : 0) + (scopeCanvas->spectrumVisible() ? 1 : 0));

        wxGetApp().getScopeProcessor()->run();
    }
}

void AppFrame::handleMuteButton() {
    if (demodMuteButton->modeChanged()) {
        int muteMode = demodMuteButton->getSelection();
        if (muteMode == -1) {
            wxGetApp().getDemodMgr().setLastMuted(false);
        } else if (muteMode == 1) {
            wxGetApp().getDemodMgr().setLastMuted(true);
        }
        demodMuteButton->clearModeChanged();
    }
}

void AppFrame::handleDeltaLockButton() {
    if (deltaLockButton->modeChanged()) {
        int deltaMode = deltaLockButton->getSelection();
        if (deltaMode == -1) {
            wxGetApp().getDemodMgr().setLastDeltaLock(false);
        } else if (deltaMode == 1) {
            wxGetApp().getDemodMgr().setLastDeltaLock(true);
        }
        deltaLockButton->clearModeChanged();
    }
}

void AppFrame::handleSoloButton() {
    int soloMode = soloModeButton->getSelection();
    if (soloModeButton->modeChanged()) {
        if (soloMode == 1) {
            wxGetApp().setSoloMode(true);
        } else {
            wxGetApp().setSoloMode(false);
        }
        soloModeButton->clearModeChanged();
    } else {
        if (wxGetApp().getSoloMode() != (soloMode == 1)) {
            soloModeButton->setSelection(wxGetApp().getSoloMode() ? 1 : -1);
            soloModeButton->requestRefresh();
        }
    }
}

void AppFrame::handleSpectrumWaterfall() {
    if (spectrumCanvas->getViewState() &&
        abs(wxGetApp().getFrequency() - spectrumCanvas->getCenterFrequency()) > (wxGetApp().getSampleRate() / 2)) {
        spectrumCanvas->setCenterFrequency(wxGetApp().getFrequency());
        waterfallCanvas->setCenterFrequency(wxGetApp().getFrequency());
    }
}

void AppFrame::handleDemodWaterfallSpectrum() {
    if (demodWaterfallCanvas && wxGetApp().getFrequency() != demodWaterfallCanvas->getCenterFrequency()) {
        demodWaterfallCanvas->setCenterFrequency(wxGetApp().getFrequency());
        if (demodSpectrumCanvas) {
            demodSpectrumCanvas->setCenterFrequency(wxGetApp().getFrequency());
        }
    }
}

void AppFrame::handleGainMeter() {
    DemodulatorMgr *mgr = &wxGetApp().getDemodMgr();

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
    DemodulatorMgr *mgr = &wxGetApp().getDemodMgr();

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

    DemodulatorInstancePtr demod = wxGetApp().getDemodMgr().getCurrentModem();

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

    if (demod->getBandwidth() != wxGetApp().getDemodMgr().getLastBandwidth()) {
        wxGetApp().getDemodMgr().setLastBandwidth(demod->getBandwidth());
    }

    if (demod.get() != lastHandledDemod) {
        demodSignalMeter->setInputValue(demod->getSquelchLevel());
        demodGainMeter->setInputValue(demod->getGain());
        wxGetApp().getDemodMgr().setLastGain(demod->getGain());
        int outputDevice = demod->getOutputDevice();
        if (scopeCanvas) {
            auto outputDevices = wxGetApp().getDemodMgr().getOutputDevices();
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

        if (demodBw > wxGetApp().getSampleRate() / 2) {
            demodBw = wxGetApp().getSampleRate() / 2;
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
            wxGetApp().getDemodMgr().setLastMuted(demod->isMuted());
            demodMuteButton->clearModeChanged();
        } else {
            if (demod->isMuted() && muteMode == -1) {
                demodMuteButton->setSelection(1);
                wxGetApp().getDemodMgr().setLastMuted(demod->isMuted());
                demodMuteButton->requestRefresh();
            } else if (!demod->isMuted() && muteMode == 1) {
                demodMuteButton->setSelection(-1);
                wxGetApp().getDemodMgr().setLastMuted(demod->isMuted());
                demodMuteButton->requestRefresh();
            }
        }

        int deltaMode = deltaLockButton->getSelection();
        if (deltaLockButton->modeChanged()) {
            if (demod->isDeltaLock() && deltaMode == -1) {
                demod->setDeltaLock(false);
            } else if (!demod->isDeltaLock() && deltaMode == 1) {
                demod->setDeltaLockOfs(deltaLockOffset(demod->getFrequency(), wxGetApp().getFrequency()));
                demod->setDeltaLock(true);
            }
            wxGetApp().getDemodMgr().setLastDeltaLock(demod->isDeltaLock());
            deltaLockButton->clearModeChanged();
        } else {
            if (demod->isDeltaLock() && deltaMode == -1) {
                deltaLockButton->setSelection(1);
                wxGetApp().getDemodMgr().setLastDeltaLock(true);
                deltaLockButton->requestRefresh();
            } else if (!demod->isDeltaLock() && deltaMode == 1) {
                deltaLockButton->setSelection(-1);
                wxGetApp().getDemodMgr().setLastDeltaLock(false);
                deltaLockButton->requestRefresh();
            }
        }

        int recordMode = demodRecordButton->getSelection();
        if (demodRecordButton->modeChanged()) {
            demodRecordButton->clearModeChanged();
            // Disabled means no recording path is set: force the visual back
            // off and never open a dialog from the tick.
            if (demodRecordButton->isDisabled()) {
                demodRecordButton->setSelection(-1);
                demodRecordButton->requestRefresh();
            } else {
                if (demod->isRecording() && recordMode == -1) {
                    demod->setRecording(false);
                } else if (!demod->isRecording() && recordMode == 1) {
                    demod->setRecording(true);
                }
                wxGetApp().getBookmarkMgr().updateActiveList();
            }
        } else {
            if (demod->isRecording() && recordMode == -1) {
                demodRecordButton->setSelection(1);
                demodRecordButton->requestRefresh();
            } else if (!demod->isRecording() && recordMode == 1) {
                demodRecordButton->setSelection(-1);
                demodRecordButton->requestRefresh();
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


void AppFrame::OnAboutDialogClose(wxCommandEvent& /* event */) {
    aboutDlg->Destroy();
    aboutDlg = nullptr;
}

void AppFrame::updateTitle() {
    wxString titleBar = CUBICSDR_TITLE;
    //append the name of the current Device, if any.
    std::string deviceName = wxGetApp().getDeviceName();
    if (!deviceName.empty()) {
        titleBar += " - " + deviceName;
    }
    if (!currentSessionFile.empty()) {
        std::string filePart = currentSessionFile.substr(currentSessionFile.find_last_of(filePathSeparator) + 1);
        titleBar += ": " + filePart;
    }
    SetTitle(titleBar);
}

void AppFrame::saveSession(const std::string& fileName) {
    wxGetApp().getSessionMgr().saveSession(fileName);

    currentSessionFile = fileName;
    menuState().statusText =
        wxString::Format(wxT("Saved session: %s"), currentSessionFile.c_str()).ToStdString();
    updateTitle();
}

bool AppFrame::loadSession(const std::string& fileName) {
    bool result = wxGetApp().getSessionMgr().loadSession(fileName);

    int sample_rate = wxGetApp().getSampleRate();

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

    menuState().statusText =
        wxString::Format(wxT("Loaded session file: %s"), currentSessionFile.c_str()).ToStdString();
    updateTitle();

    wxGetApp().getBookmarkMgr().updateActiveList();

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
    wxGetApp().getSpectrumProcessor()->setFFTSize(fftSize);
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
    gainCanvas->requestRefresh();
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
    wxMouseState mouse = wxGetMouseState();
    auto over = [&](int panelId) { return shell->panelContainsScreen(panelId, mouse.GetPosition()); };
    if (over(SP_PROPS)) {
        return true;
    }
    return mouse.LeftIsDown() && (over(SP_WATERFALL) || over(SP_DEMOD_WATER));
}

BookmarkCanvas *AppFrame::getBookmarkView() {
    return bookmarkView;
}

void AppFrame::disableSave(bool state) {
    saveDisabled = state;
}


#ifdef _WIN32
bool AppFrame::canFocus() {
	return (!wxGetApp().isDeviceSelectorOpen() && (!modemProps || !modemProps->isMouseInView()));
}
#endif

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
            wxGetApp().setFrequency(wxGetApp().getFrequency()+snap);
            return;
        }

        auto demodFreq = demod->getFrequency()+snap;
        auto demodBw = demod->getBandwidth();

        auto ctr = wxGetApp().getFrequency();
        auto bw = wxGetApp().getSampleRate();

        // Don't let it get nudged out of view.
        if (ctr - (bw / 2) > (demodFreq - demodBw / 2) || ctr + (bw / 2) < (demodFreq + demodBw / 2)) {
            wxGetApp().setFrequency(ctr+(snap*2));
        }

        demod->setFrequency(demod->getFrequency()+snap);
        demod->updateLabel(demod->getFrequency());
    }
}

static bool modemPropKey(int code, EditKey &key) {
    switch (code) {
    case WXK_LEFT:
        key = EditKey::Left;
        return true;
    case WXK_RIGHT:
        key = EditKey::Right;
        return true;
    case WXK_HOME:
        key = EditKey::Home;
        return true;
    case WXK_END:
        key = EditKey::End;
        return true;
    case WXK_BACK:
        key = EditKey::Backspace;
        return true;
    case WXK_DELETE:
        key = EditKey::Delete;
        return true;
    case WXK_RETURN:
    case WXK_NUMPAD_ENTER:
        key = EditKey::Enter;
        return true;
    case WXK_ESCAPE:
        key = EditKey::Escape;
        return true;
    case WXK_TAB:
        key = EditKey::Tab;
        return true;
    default:
        break;
    }
    return false;
}

static void forwardEditKey(wxKeyEvent &event, PanelView *target) {
    if (event.GetEventType() != wxEVT_KEY_DOWN) {
        return;
    }
    int code = event.GetKeyCode();
    if (event.ControlDown() && !event.AltDown()) {
        if (code == 'C' || code == 'c' || code == 3) {
            target->editCopy();
        } else if (code == 'X' || code == 'x' || code == 24) {
            target->editCut();
        } else if (code == 'V' || code == 'v' || code == 22) {
            target->editPaste();
        } else if (code == 'A' || code == 'a' || code == 1) {
            target->editSelectAll();
        }
        target->requestRefresh();
        return;
    }
    EditKey editKey;
    if (modemPropKey(code, editKey)) {
        target->queueKey(editKey);
        target->requestRefresh();
    }
}

int AppFrame::OnGlobalKeyDown(wxKeyEvent &event) {
    if (!this->IsActive()) {
        return -1;
    }

    if (shell != nullptr) {
        shell->feedDialogKey(event, true);
    }
    if (anyOverlayOpen()) {
        if (!event.ControlDown() && !event.AltDown()) {
            int code = event.GetKeyCode();
            bool controlKey = (code >= WXK_F1 && code <= WXK_F24);
            switch (code) {
            case WXK_BACK:
            case WXK_TAB:
            case WXK_RETURN:
            case WXK_ESCAPE:
            case WXK_DELETE:
            case WXK_INSERT:
            case WXK_HOME:
            case WXK_END:
            case WXK_PAGEUP:
            case WXK_PAGEDOWN:
            case WXK_LEFT:
            case WXK_RIGHT:
            case WXK_UP:
            case WXK_DOWN:
            case WXK_SHIFT:
            case WXK_CONTROL:
            case WXK_MENU:
            case WXK_WINDOWS_MENU:
            case WXK_NUMPAD_ENTER:
            case WXK_NUMPAD_LEFT:
            case WXK_NUMPAD_RIGHT:
            case WXK_NUMPAD_UP:
            case WXK_NUMPAD_DOWN:
            case WXK_NUMPAD_INSERT:
            case WXK_NUMPAD_DELETE:
            case WXK_NUMPAD_HOME:
            case WXK_NUMPAD_END:
            case WXK_NUMPAD_PAGEUP:
            case WXK_NUMPAD_PAGEDOWN:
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

#ifdef USE_HAMLIB
    if (rigPortDialog != nullptr) {
        return -1;
    }
#endif
    
    if (modemProps && (modemProps->hasFocus() || modemProps->isMouseInView() || modemProps->capturesKeys())) {
        bool ctrlChord = event.ControlDown() && !event.AltDown();
        forwardEditKey(event, modemProps);
        return ctrlChord ? 1 : -1;
    }

    if (bookmarkView && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())) {
        forwardEditKey(event, bookmarkView);
        return -1;
    }

    // Ctrl+B shares the bookmark menu toggle path, Ctrl+D the device
    // selector path. Only B and D are claimed here; every other Ctrl
    // combination keeps its previous behavior below.
    if (event.ControlDown() && !event.AltDown()) {
        int keyCode = event.GetKeyCode();
        if (keyCode == 'B' || keyCode == 'b' || keyCode == 2) {
            toggleBookmarks();
            return 1;
        }
        if (keyCode == 'D' || keyCode == 'd' || keyCode == 4) {
            wxGetApp().deviceSelector();
            return 1;
        }
    }
    
    DemodulatorInstancePtr demod = nullptr;
     
    DemodulatorInstancePtr lastDemod = wxGetApp().getDemodMgr().getCurrentModem();
    //Nudge always acts on the selection.
    DemodulatorInstancePtr actionDemod = lastDemod;
    
    int snap = wxGetApp().getFrequencySnap();

    // AltGr chords pass through: filtering them would swallow the
    // translated CHAR they produce.
    if (event.ControlDown() && event.AltDown()) {
        return -1;
    }
    
    if (event.ControlDown()) {
        return 1;
    }
    
    if (event.ShiftDown()) {
        if (snap != 1) {
            snap /= 2;
        }
    }
    
    switch (event.GetKeyCode()) {
        case WXK_UP:
        case WXK_NUMPAD_UP:
        case WXK_DOWN:
        case WXK_NUMPAD_DOWN:
        case WXK_LEFT:
        case WXK_NUMPAD_LEFT:
        case WXK_RIGHT:
        case WXK_NUMPAD_RIGHT:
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
        case WXK_TAB:
            lastDemod = wxGetApp().getDemodMgr().getCurrentModem();
            if (event.ShiftDown()) {
                demod = wxGetApp().getDemodMgr().getPreviousDemodulator(lastDemod);
            } else if (wxGetApp().getSoloMode()) {
                demod = wxGetApp().getDemodMgr().takeMostRecentBreaker(lastDemod);
                if (!demod) {
                    demod = wxGetApp().getDemodMgr().getNextDemodulator(lastDemod);
                }
            } else {
                demod = wxGetApp().getDemodMgr().getNextDemodulator(lastDemod);
            }
            if (demod) {
                wxGetApp().getDemodMgr().setActiveDemodulator(demod);
            }
            return 1;
        default:
            break;
    }
    
    // The hook passes through untouched so CHAR still generates;
    // redispatching here as well would fire canvas shortcuts twice.
    if (event.GetEventType() == wxEVT_CHAR_HOOK) {
        return -1;
    }

    //Re-dispatch the key events if the mouse cursor is within a given
    //widget region, effectively activating its specific key shortcuts,
    //which else are overridden by this global key handler.
    if (demodTuner->isMouseInView()) {
        demodTuner->OnKeyDown(event);
    } else if (waterfallCanvas->isMouseInView()) {
        waterfallCanvas->OnKeyDown(event);
    }
    else if (spectrumCanvas->isMouseInView()) {
        spectrumCanvas->OnKeyDown(event);
    }
    else if (scopeCanvas->isMouseInView()) {
        scopeCanvas->OnKeyDown(event);
    }
    else if (demodWaterfallCanvas && demodWaterfallCanvas->isMouseInView()) {
        demodWaterfallCanvas->OnKeyDown(event);
    }
    else if (demodSpectrumCanvas && demodSpectrumCanvas->isMouseInView()) {
        demodSpectrumCanvas->OnKeyDown(event);
    }

    // Unmatched keys pass through so their CHAR event still generates;
    // translated brackets match in OnGlobalChar.
    return -1;
}

int AppFrame::OnGlobalKeyUp(wxKeyEvent &event) {
    if (!this->IsActive()) {
        return -1;
    }

    if (shell != nullptr) {
        shell->feedDialogKey(event, false);
    }
    if (anyOverlayOpen()) {
        return 1;
    }
    if (menuState().dropdownOpen) {
        return 1;
    }
    
#ifdef USE_HAMLIB
    if (rigPortDialog != nullptr) {
        return -1;
    }
#endif
    
    if (modemProps && (modemProps->hasFocus() || modemProps->isMouseInView() || modemProps->capturesKeys())) {
        return 1;
    }

    if (bookmarkView && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())) {
        return -1;
    }

    if (event.ControlDown()) {
        return 1;
    }

    DemodulatorInstancePtr lastDemod = wxGetApp().getDemodMgr().getCurrentModem();
    //V/M/R prefer the hovered demodulator but always fall back to the selection.
    DemodulatorInstancePtr actionDemod = waterfallCanvas ? waterfallCanvas->getHoverDemod() : nullptr;
    if (!actionDemod) {
        actionDemod = lastDemod;
    }

    // Last mode key pressed; D advances its sideband cycle only when
    // pressed in streak, otherwise it homes straight to DSB.
    static char lastModeKey = 0;
    
    switch (event.GetKeyCode()) {
        case WXK_SPACE:
            if (!demodTuner->isMouseInView()) {
                wxGetApp().showFrequencyInput(getFrequencyDialogTarget());
                return 1;
            }
            break;
        case WXK_UP:
        case WXK_NUMPAD_UP:
        case WXK_DOWN:
        case WXK_NUMPAD_DOWN:
        case WXK_LEFT:
        case WXK_NUMPAD_LEFT:
        case WXK_RIGHT:
        case WXK_NUMPAD_RIGHT:
            waterfallCanvas->OnKeyUp(event);
            return 1;
        case 'V':
            if (actionDemod && actionDemod->isDeltaLock()) {
                actionDemod->setDeltaLock(false);
            } else if (actionDemod) {
                actionDemod->setDeltaLockOfs(deltaLockOffset(actionDemod->getFrequency(), wxGetApp().getFrequency()));
                actionDemod->setDeltaLock(true);
            } else {
                bool locked = !wxGetApp().getDemodMgr().getLastDeltaLock();
                wxGetApp().getDemodMgr().setLastDeltaLock(locked);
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
            wxGetApp().setSoloMode(!wxGetApp().getSoloMode());
            return 1;
            break;
        case 'R':
            if (event.ShiftDown()) {
                toggleAllActiveDemodRecording();
            } else {
                toggleDemodRecording(actionDemod);
            }
            break;
        case 'P':
            wxGetApp().getSpectrumProcessor()->setPeakHold(!wxGetApp().getSpectrumProcessor()->getPeakHold());
            if (wxGetApp().getDemodSpectrumProcessor()) {
                wxGetApp().getDemodSpectrumProcessor()->setPeakHold(wxGetApp().getSpectrumProcessor()->getPeakHold());
            }
            peakHoldButton->setSelection(wxGetApp().getSpectrumProcessor()->getPeakHold()?1:0);
            peakHoldButton->clearModeChanged();
            break;
        case 'M':
            if (event.ShiftDown()) {
                toggleAllDemodMuted();
            } else if (actionDemod) {
                actionDemod->setMuted(!actionDemod->isMuted());
            } else {
                bool muted = !wxGetApp().getDemodMgr().isLastMuted();
                wxGetApp().getDemodMgr().setLastMuted(muted);
                demodMuteButton->setSelection(muted ? 1 : -1);
            }
            break;
        case WXK_DELETE:
        case WXK_BACK:
        case WXK_NUMPAD_DELETE:
            if (actionDemod) {
                wxGetApp().removeDemodulator(actionDemod);
                wxGetApp().getDemodMgr().deleteThread(actionDemod);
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
    if (demodTuner->isMouseInView()) {
        demodTuner->OnKeyUp(event);
    }
    else if (waterfallCanvas->isMouseInView()) {
        waterfallCanvas->OnKeyUp(event);
    }
    else if (spectrumCanvas->isMouseInView()) {
        spectrumCanvas->OnKeyUp(event);
    }
    else if (scopeCanvas->isMouseInView()) {
        scopeCanvas->OnKeyUp(event);
    }
    else if (demodWaterfallCanvas && demodWaterfallCanvas->isMouseInView()) {
        demodWaterfallCanvas->OnKeyUp(event);
    }
    else if (demodSpectrumCanvas && demodSpectrumCanvas->isMouseInView()) {
        demodSpectrumCanvas->OnKeyUp(event);
    }
    
    // TODO: Catch key-ups outside of original target

    return 1;
}

int AppFrame::OnGlobalChar(wxKeyEvent &event) {
    if (!this->IsActive()) {
        return -1;
    }

    if (anyOverlayOpen()) {
        if (dialogState().suppressCharOnce) {
            dialogState().suppressCharOnce = false;
        } else if (shell != nullptr && !event.ControlDown() && !event.AltDown()) {
            int uni = event.GetUnicodeKey();
            if (uni >= 32 && uni != WXK_NONE) {
                wxString ch((wxChar)uni, 1);
                shell->feedDialogText(ch.ToUTF8().data());
            }
        }
        return 1;
    }
    if (menuState().dropdownOpen) {
        return 1;
    }

#ifdef USE_HAMLIB
    if (rigPortDialog != nullptr) {
        return -1;
    }
#endif

    if (modemProps && (modemProps->hasFocus() || modemProps->isMouseInView() || modemProps->capturesKeys())) {
        if (!event.ControlDown() && !event.AltDown()) {
            int uni = event.GetUnicodeKey();
            if (uni >= 32 && uni != WXK_NONE) {
                wxString ch((wxChar)uni, 1);
                modemProps->queueText(ch.ToUTF8().data());
            }
        }
        modemProps->requestRefresh();
        return 1;
    }

    if (bookmarkView && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())) {
        if (!event.ControlDown() && !event.AltDown()) {
            int uni = event.GetUnicodeKey();
            if (uni >= 32 && uni != WXK_NONE) {
                wxString ch((wxChar)uni, 1);
                bookmarkView->queueText(ch.ToUTF8().data());
            }
        }
        bookmarkView->requestRefresh();
        return 1;
    }

    // Translated characters only exist here: key down/up codes are
    // untranslated, so layout-dependent brackets match on CHAR.
    // Anything unhandled filters below.
    int keyCode = event.GetKeyCode();
    int snap = wxGetApp().getFrequencySnap();
    DemodulatorInstancePtr actionDemod = wxGetApp().getDemodMgr().getCurrentModem();

    switch (keyCode) {
        case '[':
            gkNudge(actionDemod, -snap);
            return 1;
        case ']':
            gkNudge(actionDemod, snap);
            return 1;
        case '{':
            gkNudge(actionDemod, -(snap != 1 ? snap / 2 : snap));
            return 1;
        case '}':
            gkNudge(actionDemod, (snap != 1 ? snap / 2 : snap));
            return 1;
        default:
            break;
    }

    // Unhandled characters filter here: reaching native focus unhandled
    // beeps on macOS, and every text entry in the app is either modal
    // or guarded above, so none of them need CHAR events.
    return 1;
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
    bool noPath = !wxGetApp().getConfig()->isRecordingPathValid();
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
    if (!wxGetApp().getConfig()->verifyRecordingPath()) {
        return;
    }

    if (demod) {
        demod->setRecording(!demod->isRecording());
        wxGetApp().getBookmarkMgr().updateActiveList();
    }
}

void AppFrame::toggleAllActiveDemodRecording() {
    if (!wxGetApp().getConfig()->verifyRecordingPath()) {
        return;
    }

    //In-range demods only; a partial set completes, all-recording clears.
    auto activeDemods = wxGetApp().getDemodMgr().getOrderedDemodulators(true);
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
    wxGetApp().getBookmarkMgr().updateActiveList();
}

void AppFrame::toggleAllDemodMuted() {
    //In-range demods only; a partial set completes, all-muted clears.
    auto activeDemods = wxGetApp().getDemodMgr().getOrderedDemodulators(true);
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
    wxGetApp().getBookmarkMgr().updateActiveList();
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
    spectrumCanvas->setCenterFrequency(wxGetApp().getFrequency());
    waterfallCanvas->setCenterFrequency(wxGetApp().getFrequency());
    spectrumCanvas->disableView();
    waterfallCanvas->disableView();
}


long long AppFrame::getViewCenterFreq() {
    return waterfallCanvas->getCenterFrequency();

}


int AppFrame::getViewBandwidth() {
    return waterfallCanvas->getBandwidth();
}


void AppFrame::setStatusText(wxWindow* window, const std::string& statusText) {
    menuState().statusText = statusText;
    if (wxGetApp().getConfig()->getShowTips()) {
        if (statusText != lastToolTip) {
            wxToolTip::Enable(false);
            window->SetToolTip(statusText);
            lastToolTip = statusText;
            wxToolTip::SetDelay(1000);
            wxToolTip::Enable(true);
        }
    }
    else {
        window->SetToolTip("");
        lastToolTip = "";
    }
}

void AppFrame::setStatusText(const std::string& statusText, int value) {
    menuState().statusText =
        wxString::Format(statusText.c_str(), wxNumberFormatter::ToString((long)value, wxNumberFormatter::Style_WithThousandsSep))
            .ToStdString();
}

wxString AppFrame::getSettingsLabel(const std::string& settingsName,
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

    return wxString(full_label.str());
}
