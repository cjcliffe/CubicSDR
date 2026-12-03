// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>

#include <SDL3/SDL.h>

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
    
    bool dispatchMenuAction(int id);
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
    int getMenuRigModel();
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
    ModeSelectorCanvas *demodModeSelector, *demodMuteButton, *peakHoldButton, *soloModeButton, *deltaLockButton, *demodRecordButton;
    GainCanvas *gainCanvas;
    BookmarkCanvas *bookmarkView;

    //Use a raw pointer here to prevent a dangling reference
    DemodulatorInstance* lastHandledDemod;

    SDL_Window *window = nullptr;
    bool windowActive = true;
    bool closeRequested = false;
    bool closed = false;

    // Recording-path check state: the filesystem check runs at most every
    // few dozen ticks, and the button only updates when the verdict flips.
    int lastRecordPathState = -1;
    unsigned recordPathCheckTick = 0;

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
    ShellCanvas *shell = nullptr;
    int splitMain = -1;
    int splitBookmark = -1;
    int splitVis = -1;
    int splitProps = -1;
    int splitGain = -1;
    int propsAppliedWidth = -1;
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
    int settingsIdMax;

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
	bool actionOnMenuAbout(int id);
	bool actionOnMenuReset(int id);
	bool actionOnMenuSettings(int id);
	bool actionOnMenuAGC(int id);
	bool actionOnMenuSampleRate(int id);
	bool actionOnMenuAudioSampleRate(int id);
	bool actionOnMenuDisplay(int id);
	bool actionOnMenuLoadSave(int id);
	bool actionOnMenuRecording(int id);
	bool actionOnMenuRig(int id);
	bool actionOnMenuSDRStartStop(int id);
	bool actionOnMenuFrameRate(int id);
	bool actionOnMenuFftSize(int id);
	bool actionOnMenuDsp(int id);
	bool actionOnMenuPacing(int id);
	bool actionOnMenuLatency(int id);
	bool actionOnMenuTips(int id);
	bool actionOnMenuIQSwap(int id);
	bool actionOnMenuFreqOffset(int id);
	bool actionOnMenuDBOffset(int id);
	bool actionOnMenuSDRDevices(int id);
	bool actionOnMenuSetPPM(int id);
	bool actionOnMenuClose(int id);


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
    void handlePeakHold();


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



#define APP_ID_OPEN 1
#define APP_ID_SAVE 2
#define APP_ID_SAVEAS 3
#define APP_ID_CLOSE 4
#define APP_ID_EXIT 5

#define APP_ID_RT_AUDIO_DEVICE 1000
#define APP_ID_SET_FREQ_OFFSET 2001
#define APP_ID_RESET 2002
#define APP_ID_SET_PPM 2003
#define APP_ID_SET_TIPS 2004
#define APP_ID_SET_IQSWAP 2005
#define APP_ID_SDR_DEVICES 2008
#define APP_ID_AGC_CONTROL 2009
#define APP_ID_SDR_START_STOP 2010
#define APP_ID_SET_DB_OFFSET 2012
#define APP_ID_ABOUT_CUBICSDR 2013

#define APP_ID_OPEN_BOOKMARKS 2020
#define APP_ID_SAVE_BOOKMARKS 2021
#define APP_ID_SAVEAS_BOOKMARKS 2022
#define APP_ID_RESET_BOOKMARKS 2023



#define APP_ID_THEME_DEFAULT 2070
#define APP_ID_THEME_DEFAULT_JET 2071
#define APP_ID_THEME_SHARP 2072
#define APP_ID_THEME_BW 2073
#define APP_ID_THEME_RAD 2074
#define APP_ID_THEME_TOUCH 2075
#define APP_ID_THEME_HD 2076
#define APP_ID_THEME_RADAR 2077

#define APP_ID_DISPLAY_BOOKMARKS 2100

#define APP_ID_BANDWIDTH_BASE 2150
#define APP_ID_BANDWIDTH_MANUAL_DIALOG 2199
#define APP_ID_BANDWIDTH_MANUAL 2200

#define APP_ID_DISPLAY_BASE 2250

#define APP_ID_SETTINGS_BASE 2300

#define APP_ID_ANTENNA_CURRENT 2350
#define APP_ID_ANTENNA_CURRENT_TX 2501
#define APP_ID_ANTENNAS_BASE 2352

#define APP_ID_FRAME_CURRENT 2400
#define APP_ID_FRAME_BASE 2401

#define APP_ID_DSP_CURRENT 2410
#define APP_ID_DSP_BASE 2411

#define APP_ID_PACING_CURRENT 2420
#define APP_ID_PACING_BASE 2421

#define APP_ID_LATENCY_CURRENT 2430
#define APP_ID_LATENCY_BASE 2431

#define APP_ID_FFT_CURRENT 2440
#define APP_ID_FFT_BASE 2441

#define APP_ID_DEVICE_ID 3500

#define  APP_ID_RECORDING_PATH 8500
#define  APP_ID_RECORDING_SQUELCH_BASE 8501
#define  APP_ID_RECORDING_SQUELCH_SILENCE 8502
#define  APP_ID_RECORDING_SQUELCH_SKIP 8503
#define  APP_ID_RECORDING_SQUELCH_ALWAYS 8504
#define  APP_ID_RECORDING_FILE_TIME_LIMIT 8505

#define APP_ID_AUDIO_BANDWIDTH_BASE 9000
#define APP_ID_AUDIO_DEVICE_MULTIPLIER 50

#ifdef USE_HAMLIB
#define APP_ID_RIG_TOGGLE 11900
#define APP_ID_RIG_PORT 11901
#define APP_ID_RIG_SDR_IF 11902
#define APP_ID_RIG_CONTROL 11903
#define APP_ID_RIG_FOLLOW 11904
#define APP_ID_RIG_CENTERLOCK 11905
#define APP_ID_RIG_FOLLOW_MODEM 11906
#define APP_ID_RIG_SERIAL_BASE 11950
#define APP_ID_RIG_MODEL_BASE 12000
#endif
