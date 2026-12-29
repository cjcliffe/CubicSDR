// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <memory>
#include <thread>

#include <SDL3/SDL.h>

#include "ThreadBlockingQueue.h"
#include "SoapySDRThread.h"
#include "SDREnumerator.h"
#include "SDRPostThread.h"
#include "SDRPacerThread.h"
#include "IQRecorderThread.h"
#include "AudioThread.h"
#include "DemodulatorMgr.h"
#include "AppConfig.h"
#include "AppFrame.h"
#include "ui/imgui/DialogState.h"
#include "BookmarkMgr.h"
#include "SessionMgr.h"
#include "AppServices.h"
#include "core/CoreState.h"

#include "ScopeVisualProcessor.h"
#include "SpectrumVisualProcessor.h"
#include "SpectrumVisualDataThread.h"
#include "ui/imgui/DeviceDialogState.h"
#include "Modem.h"

#include "ModemFM.h"
#include "ModemNBFM.h"
#include "ModemFMStereo.h"
#include "ModemCW.h"
#include "ModemAM.h"
#include "ModemUSB.h"
#include "ModemLSB.h"
#include "ModemDSB.h"
#include "ModemIQ.h"
#include "ModemFT8.h"

#ifdef ENABLE_DIGITAL_LAB
#include "ModemAPSK.h"
#include "ModemASK.h"
#include "ModemBPSK.h"
#include "ModemDPSK.h"
#include "ModemFSK.h"
#include "ModemGMSK.h"
#include "ModemOOK.h"
#include "ModemPSK.h"
#include "ModemQAM.h"
#include "ModemQPSK.h"
#include "ModemSQAM.h"
#include "ModemST.h"
#endif

#ifdef USE_HAMLIB
class RigThread;
#endif

#define NUM_DEMODULATORS 1

class CubicSDR : public AppServices, public CoreState {
public:
    CubicSDR();

    bool init(int argc, char **argv);
    int run();
    void shutdown();

    void deviceSelector(bool dismissOnStart = false);
    void sdrThreadNotify(SDRThread::SDRThreadState state, const std::string& message) override;
    void sdrEnumThreadNotify(SDREnumerator::SDREnumState state, std::string message) override;
    
    void setFrequency(long long freq) override;
    long long getFrequency() override;
    
    void lockFrequency(long long freq);
    bool isFrequencyLocked();
    void unlockFrequency();

    void setOffset(long long ofs) override;
    long long getOffset() override;

    void setAntennaName(const std::string& name);
    const std::string& getAntennaName();

    void setChannelizerType(SDRPostThreadChannelizerType chType);
    SDRPostThreadChannelizerType getChannelizerType();

    void setStreamPacing(bool enabled);
   

    void setSampleRate(long long rate_in) override;
    long long getSampleRate() override;

   
    std::vector<SDRDeviceInfo *> *getDevices();
    void setDevice(SDRDeviceInfo *dev, int waitMsForTermination);
    void stopDevice(bool store, int waitMsForTermination);
    bool isDeviceRunning();

    // Shows a message and returns false when recording cannot start.
    bool startIQRecording();
    void stopIQRecording();
    // nullptr when not recording.
    std::shared_ptr<IQRecorderThread> getIQRecorder();

    // Plays a SigMF recording in place of a device. Shows a message and keeps
    // the current device when the file cannot be played.
    void startIQPlayback(const std::string &path);
    void stopIQPlayback();
    bool isPlayingIQ();
    std::string getIQPlaybackName();
    // Follows the frequency changes stored in the recording.
    void updateIQPlayback();

    SDRDeviceInfo * getDevice();
    // Display name for the active device: custom settings name, hardware id fallback.
    std::string getDeviceName();

    ScopeVisualProcessor *getScopeProcessor();
    SpectrumVisualProcessor *getSpectrumProcessor();
    SpectrumVisualProcessor *getDemodSpectrumProcessor();
    
    DemodulatorThreadOutputQueuePtr getAudioVisualQueue() override;
    DemodulatorThreadInputQueuePtr getIQVisualQueue();
    DemodulatorThreadInputQueuePtr getWaterfallVisualQueue();
    
    DemodulatorMgr &getDemodMgr() override;
    BookmarkMgr &getBookmarkMgr() override;
    SessionMgr &getSessionMgr();

    SDRPostThread *getSDRPostThread();
    SDRThread *getSDRThread() override;

    void notifyDemodulatorsChanged() override;
   
    void removeDemodulator(const DemodulatorInstancePtr& demod);

    void setFrequencySnap(int snap_in) override;
    int getFrequencySnap() override;

    AppConfig *getConfig() override;

    void setPPM(int ppm_in) override;
    int getPPM() override;

    void showFrequencyInput(FrequencyDialogTarget targetMode = FDIALOG_TARGET_DEFAULT,
        DemodulatorInstancePtr demod = nullptr);
    void showLabelInput(DemodulatorInstancePtr demod);
    AppFrame *getAppFrame();
    
    bool areDevicesReady();
    bool areDevicesEnumerating();
    bool areModulesMissing();
    std::string getNotification();

    void notifyMainUIOfDeviceChange(bool forceRefreshOfGains = false) override;
    std::string getExecutableDir() override;
    bool getMainViewWindow(long long &centerHz, long long &spanHz) override;
    bool isUserDemodBusy() override;
    void notifyUpdateModemProperties() override;
    std::string getUserDataDir() override;
    void showMessage(const std::string &title, const std::string &message) override;
    std::string getClipboardText() override;
    void setClipboardText(const std::string &text) override;
    bool getBookmarkBranchExpandState(const std::string &branch) override;
    void setBookmarkBranchExpandState(const std::string &branch, bool expanded) override;
    void refreshBookmarkActiveList() override;
    void refreshBookmarkActiveLabels() override;
    void refreshBookmarks() override;
    void refreshBookmarks(const std::string &group) override;
    bool getMainZoomedView(long long &centerFreq, long long &bandwidth) override;
    void setMainZoomedView(long long centerFreq, long long bandwidth) override;
    void resetMainZoomedView() override;
    
    void addRemote(const std::string& remoteAddr);
    void removeRemote(const std::string& remoteAddr);

    void setDeviceSelectorClosed();
    void reEnumerateDevices();
    bool isDeviceSelectorOpen();
    void closeDeviceSelector();
    
    void setAGCMode(bool mode);
    bool getAGCMode();

    void setGain(const std::string& name, float gain_in);
    float getGain(const std::string& name);

    void setStreamArgs(SoapySDR::Kwargs streamArgs_in);
    void setDeviceArgs(SoapySDR::Kwargs settingArgs_in);

    bool getUseLocalMod() override;
    std::string getModulePath() override;
    
    void setActiveGainEntry(std::string gainName);
    std::string getActiveGainEntry();

    void setSoloMode(bool solo) override;
    bool getSoloMode() override;

    bool isShuttingDown() override;
    
#ifdef USE_HAMLIB
    RigThread *getRigThread() override;
    void initRig(int rigModel, std::string rigPort, int rigSerialRate);
    void stopRig();
    bool rigIsActive() override;
#endif
    
private:
    bool parseArgs(int argc, char **argv);
    void pumpEvents(bool &running);
    void startEnumThread();

    AppFrame *appframe = nullptr;
    AppConfig config;

    std::vector<SDRDeviceInfo *> *devs = nullptr;

    DemodulatorMgr demodMgr;
    BookmarkMgr bookmarkMgr;
    SessionMgr sessionMgr;

    CoreStateImpl coreState;
    std::string antennaName;
    std::atomic_bool agcMode;
    std::atomic_bool shuttingDown;

    std::unique_ptr<SDRThread> sdrThread;
    std::unique_ptr<SDREnumerator> sdrEnum;
    std::unique_ptr<SDRPostThread> sdrPostThread;
    std::unique_ptr<SDRPacerThread> sdrPacerThread;
    std::unique_ptr<SpectrumVisualDataThread> spectrumVisualThread;
    std::unique_ptr<SpectrumVisualDataThread> demodVisualThread;

    SDRThreadIQDataQueuePtr pipeSDRIQData;
    SDRThreadIQDataQueuePtr pipePacedIQData;
    DemodulatorThreadInputQueuePtr pipeIQVisualData;
    DemodulatorThreadOutputQueuePtr pipeAudioVisualData;
    DemodulatorThreadInputQueuePtr pipeDemodIQVisualData;
    DemodulatorThreadInputQueuePtr pipeWaterfallIQVisualData;
    DemodulatorThreadInputQueuePtr pipeActiveDemodIQVisualData;

    ScopeVisualProcessor scopeProcessor;

    SoapySDR::Kwargs streamArgs;
    SoapySDR::Kwargs settingArgs;
    
    std::unique_ptr<std::thread> t_SDR;
    std::unique_ptr<std::thread> t_SDREnum;
    std::unique_ptr<std::thread> t_PostSDR;
    std::shared_ptr<IQRecorderThread> iqRecorder;
    std::unique_ptr<std::thread> t_IQRecorder;
    std::unique_ptr<SDRDeviceInfo> playbackDevice;
    std::string playbackName;
    long long playbackFrequency = 0;
    std::unique_ptr<std::thread> t_PacerSDR;
    std::unique_ptr<std::thread> t_SpectrumVisual;
    std::unique_ptr<std::thread> t_DemodVisual;
    std::atomic_bool devicesReady;
    std::atomic_bool devicesFailed;
    std::atomic_bool deviceSelectorOpen;
    std::atomic_bool sampleRateInitialized;
    std::atomic_bool useLocalMod;
    std::string notifyMessage;
    std::string modulePath;
    
    std::mutex notify_busy;
    
    std::atomic_bool frequency_locked;
    std::atomic_llong lock_freq;
    FrequencyDialogTarget fdlgTarget;
    std::string activeGain;
    std::atomic_bool soloMode;
    SDRDeviceInfo *stoppedDev;
#ifdef USE_HAMLIB
    std::unique_ptr<RigThread> rigThread;
    std::unique_ptr<std::thread> t_Rig;
#endif

    void initAudioDevices() const;
};

CubicSDR &GetCubicSDR();
