// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include <SDL3/SDL.h>
#ifdef _WIN32
#include <SDL3/SDL_system.h>
#endif

#include "ui/imgui/KeyEvent.h"
#include "ui/imgui/ShellCanvas.h"
#include "ScopeCanvas.h"
#include "SpectrumCanvas.h"
#include "WaterfallCanvas.h"
#include "MeterCanvas.h"
#include "TuningCanvas.h"
#include "ModeSelectorCanvas.h"
#include "GainCanvas.h"
#include "FFTVisualDataThread.h"
#include "SDRDeviceInfo.h"
#include "ModemPropsCanvas.h"
#include "ui/imgui/DialogState.h"
#include "BookmarkCanvas.h"
#include "ui/imgui/AboutDialogState.h"
#include "DemodulatorInstance.h"
#include "DemodulatorThread.h"
#include <map>
#include <vector>


#ifdef USE_HAMLIB
#include <hamlib/rig.h>
#endif

enum class MenuActionKind {
    About,
    SdrStartStop,
    FrameRate,
    FftSize,
    DspMode,
    Pacing,
    LatencyFrames,
    Tips,
    DemodPopups,
    IqSwap,
    FreqOffset,
    DbOffset,
    Agc,
    SdrDevices,
    SetPpm,
    SessionOpen,
    SessionSave,
    SessionSaveAs,
    SessionReset,
    BookmarksOpen,
    BookmarksSave,
    BookmarksSaveAs,
    BookmarksReset,
    Close,
    Setting,
    Antenna,
    SampleRateIndex,
    SampleRateManual,
    SampleRateManualDialog,
    AudioRate,
    RecordingPath,
    IQRecord,
    IQPlay,
    SquelchSilence,
    SquelchSkip,
    SquelchAlways,
    FileTimeLimit,
    Theme,
    FontScale,
    ToggleBookmarks,
    RigToggle,
    RigPort,
    RigSdrIf,
    RigControl,
    RigFollow,
    RigCenterLock,
    RigFollowModem,
    RigModel,
    RigSerial
};

struct MenuAction {
    MenuActionKind kind;
    int value = 0;
    int aux = -1;
    std::string text;
    MenuAction(MenuActionKind kind, int value = 0, int aux = -1)
        : kind(kind), value(value), aux(aux) {
    }
    static MenuAction setting(const std::string &key, int option = -1) {
        MenuAction action{MenuActionKind::Setting, option};
        action.text = key;
        return action;
    }
    static MenuAction antenna(const std::string &name) {
        MenuAction action{MenuActionKind::Antenna};
        action.text = name;
        return action;
    }
};

enum ShellPanels {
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
    SP_IQ_RECORD,
    SP_AVG,
    SP_WATERFALL,
    SP_SPEED,
    SP_BOOKMARKS
};

// Define a new frame type
class AppFrame {
public:
    AppFrame();
    ~AppFrame();

    SDL_Window *getWindow();
    ShellCanvas *getShell();
    void runFrame();
    void requestClose();
    bool isCloseRequested();
    void close();
    void onWindowResized(int w, int h);
    void trackWindowGeometry();
    void setActive(bool active);

    // Rebuild the title bar from the active device and session file.
    void updateTitle();

    void initDeviceParams(SDRDeviceInfo *devInfo_in);
    void clearDeviceParams();

    FFTVisualDataThread *getWaterfallDataThread();
	WaterfallCanvas *getWaterfallCanvas();
    SpectrumCanvas *getSpectrumCanvas();

    void notifyUpdateModemProperties();
    void setMainWaterfallFFTSize(int fftSize);
    void setScopeDeviceName(std::string deviceName);

    int OnGlobalKeyDown(KeyEvent &event);
    int OnGlobalKeyUp(KeyEvent &event);
    void OnGlobalTextInput(const char *utf8);

    void setWaterfallLinesPerSecond(int lps);
    void setSpectrumAvgSpeed(double avg);
    
    FrequencyDialogTarget getFrequencyDialogTarget();
    void refreshGainUI();
    void setViewState(long long center_freq, int bandwidth);
    void setViewState();

    long long getViewCenterFreq();
    int getViewBandwidth();
    bool isUserDemodBusy();
    bool computeUserDemodBusy();
    
    BookmarkCanvas *getBookmarkView();
    void disableSave(bool state);

    //call this in case the main UI is not 
    //the origin of device changes / sample rate by operator,
    //and must be notified back to update its UI elements
    //(ex: SDR Devices dialog changing the configuration)
    void notifyDeviceChanged();
    
    void dispatchMenuAction(MenuAction action);
    std::string getSettingsLabel(const std::string& settingsName,
                                 const std::string& settingsValue,
                                 const std::string& settingsSuffix = "");
    bool isBookmarksPanelVisible();
    int getFrameIntervalMs();
    SDRDeviceInfo *getMenuDeviceInfo();
    const SoapySDR::ArgInfoList &getMenuSettingArgs();
    const std::vector<long> &getMenuSampleRates();
    long getMenuManualSampleRate();
    const std::vector<std::string> &getMenuAntennaNames();


#ifdef USE_HAMLIB
	void setRigControlPort(const std::string& portName);
    rig_model_t getMenuRigModel();
    int getMenuRigSerialRate();
    const std::vector<int> &getMenuRigSerialRates();
    bool getMenuRigEnableWanted();
#endif


private:
	/***
	 * UI Elements
	 */
    ScopeCanvas *scopeCanvas;
    SpectrumCanvas *spectrumCanvas, *demodSpectrumCanvas;
    WaterfallCanvas *waterfallCanvas, *demodWaterfallCanvas;
    TuningCanvas *demodTuner;
    MeterCanvas *demodSignalMeter, *demodGainMeter, *spectrumAvgMeter, *waterfallSpeedMeter;
    ModeSelectorCanvas *demodModeSelector, *demodMuteButton, *peakHoldButton, *soloModeButton, *deltaLockButton, *demodRecordButton, *iqRecordButton;
    GainCanvas *gainCanvas;
    BookmarkCanvas *bookmarkView;

    //Use a raw pointer here to prevent a dangling reference
    DemodulatorInstance* lastHandledDemod;

    SDL_Window *window = nullptr;
    bool windowActive = true;
    bool closeRequested = false;
    bool closed = false;
#ifdef _WIN32
    static bool SDLCALL sizeMoveHook(void *userdata, MSG *msg);
    int sizeMoveDepth = 0;
#endif

    // Recording-path check state: the filesystem check runs at most every
    // few dozen ticks, and the button only updates when the verdict flips.
    int lastRecordPathState = -1;
    unsigned recordPathCheckTick = 0;
    unsigned long long lastIQStatusMs = 0;

    struct FilePickState {
        std::mutex mutex;
        bool done = false;
        bool picked = false;
        std::string path;
    };
    std::shared_ptr<FilePickState> pendingPick;
    std::function<void(std::string)> pendingPickHandler;
    static void SDLCALL filePickCallback(void *userdata, const char *const *filelist, int filter);
    void pollFilePick();
    void pickOpenFile(
        const char *filterName, const char *filterExt, std::function<void(std::string)> handler);
    void pickSaveFile(
        const char *filterName, const char *filterExt, std::function<void(std::string)> handler);
    void pickOpenFolder(const std::string &start, std::function<void(std::string)> handler);

    void tickFrame();
    // Cached busy gate for the squelch steal: computed live on the UI tick
    // so a stuck tracker flag can never silence steals, read from any thread.
    std::atomic<bool> userDemodBusy{ false };
    std::unique_ptr<ShellCanvas> shell;
    int splitMain = -1;
    int splitBookmark = -1;
    int splitVis = -1;
    int splitProps = -1;
    int splitGain = -1;
    int propsAppliedWidth = -1;
    bool bookmarksAppliedCollapsed = false;
    void buildShellLayout();
    void restoreShellSplits();

	/***
	 * Waterfall Data Thread
	 */
	FFTVisualDataThread *waterfallDataThread;
	std::thread *t_FFTData;


	/***
	 * Active Settings
	 */
	bool saveDisabled = false;

	std::string currentSessionFile;
	std::string currentBookmarkFile;

	SoapySDR::ArgInfoList settingArgs;

    std::vector<long> sampleRates;
    long manualSampleRate = -1;

	SDRDeviceInfo *devInfo = nullptr;
	std::atomic_bool deviceChanged;

	ModemPropsCanvas *modemProps;
	std::atomic_bool modemPropertiesUpdated;

	std::vector<std::string> antennaNames;


#ifdef ENABLE_DIGITAL_LAB
    ModeSelectorCanvas *demodModeSelectorAdv;
#endif


    void processFrame();

    /**
     * Session Management
     */
    void saveSession(const std::string& fileName);
    bool loadSession(const std::string& fileName);

	/**
	 * Keyboard handlers
	 */
	void gkNudge(const DemodulatorInstancePtr& demod, int snap);

	void toggleDemodRecording(const DemodulatorInstancePtr& demod);
	void updateRecordButtonState(ModeSelectorCanvas *recordButton);
	void toggleBookmarks();
	void toggleAllActiveDemodRecording();
	void toggleAllDemodMuted();

	/**
	 * UI init functions
	 */
    ModeSelectorCanvas *makeModemSelectorPanel();
	WaterfallCanvas *makeWaterfallCanvas();
	SpectrumCanvas *makeDemodSpectrumCanvas();
	MeterCanvas *makeSignalMeter();
	ModeSelectorCanvas *makeDeltaLockButton();
	ModeSelectorCanvas *makeDemodRecordButton();
	TuningCanvas *makeModemTuner();
	MeterCanvas *makeModemGainMeter();
	ModeSelectorCanvas *makeSoloModeButton();
	ModeSelectorCanvas *makeModemMuteButton();
	ModeSelectorCanvas *makePeakHoldButton();
	ModeSelectorCanvas *makeIQRecordButton();
	SpectrumCanvas *makeSpectrumCanvas();
	MeterCanvas *makeSpectrumAvgMeter();
	WaterfallCanvas *makeWaterfall();
	MeterCanvas *makeWaterfallSpeedMeter();
    ScopeCanvas *makeScopeCanvas();
    ModeSelectorCanvas *makeModemAdvSelectorPanel();
    ModemPropsCanvas *makeModemProperties();

    void initConfigurationSettings();


	/**
	 * Menu Action Handlers
	 */
	//actionXXXX manage menu actions, return true if the event has been
	//treated.
	void actionOnMenuAbout();
	void actionOnMenuReset();
	void actionOnMenuSettings(const MenuAction &action);
	void actionOnMenuAGC();
	void actionOnMenuSampleRate(const MenuAction &action);
	void actionOnMenuAudioSampleRate(const MenuAction &action);
	void actionOnMenuDisplay(const MenuAction &action);
	void actionOnMenuLoadSave(const MenuAction &action);
	void actionOnMenuRecording(const MenuAction &action);
	void actionOnMenuRig(const MenuAction &action);
	void actionOnMenuSDRStartStop();
	void actionOnMenuFrameRate(const MenuAction &action);
	void actionOnMenuFftSize(const MenuAction &action);
	void actionOnMenuDsp(const MenuAction &action);
	void actionOnMenuPacing(const MenuAction &action);
	void actionOnMenuLatency(const MenuAction &action);
	void actionOnMenuTips();
	void actionOnMenuDemodPopups();
	void actionOnMenuIQSwap();
	void actionOnMenuFreqOffset();
	void actionOnMenuDBOffset();
	void actionOnMenuSDRDevices();
	void actionOnMenuSetPPM();
	void actionOnMenuClose();


	/**
	 * UI Activity Handlers
	 */
	void handleUpdateDeviceParams();
    void handleCurrentModem();
    void handleModeSelector();
    void handleGainMeter();
    void handleDemodWaterfallSpectrum();
    void handleSpectrumWaterfall();
    void handleMuteButton();
    void handleDeltaLockButton();
    void handleSoloButton();
    void handleScopeProcessor();
    void handleScopeSpectrumProcessors();
    void handleModemProperties();
    void handleBookmarkPanel();
    void handlePeakHold();
    void toggleIQRecording();
    void handleIQRecording();


    /**
     * Hamlib/Rig specific
     */
#ifdef USE_HAMLIB
    rig_model_t rigModel;
    int rigSerialRate;
    long long rigSDRIF;
    std::vector<int> rigSerialRates{1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 128000,
        256000};
    std::string rigPort;
    bool rigEnableWanted = false;


    void enableRig();
    void disableRig();

    void handleRigMenu();
#endif
};



