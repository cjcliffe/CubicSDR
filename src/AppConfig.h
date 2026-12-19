// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <atomic>
#include <mutex>

#include "DataTree.h"
#include "CubicSDRDefs.h"
#include "SDRDeviceInfo.h"

typedef std::map<std::string, std::string> ConfigSettings;
typedef std::map<std::string, float> ConfigGains;

class DeviceConfig {
public:
    DeviceConfig();
    explicit DeviceConfig(std::string deviceId_in);

    void setPPM(int ppm_in);
    int getPPM();
    
    void setOffset(long long offset_in);
    long long getOffset();

    void setSampleRate(long sampleRate_in);
    long getSampleRate();

    void setAntennaName(const std::string& name);
    const std::string& getAntennaName();

    void setAGCMode(bool agcMode_in);
    bool getAGCMode();
    void setIQSwap(bool iqSwap_in);
    bool getIQSwap();
    
    void setDeviceId(std::string deviceId_in);
    std::string getDeviceId();

    void setDeviceName(std::string deviceName_in);
    std::string getDeviceName();

    void setStreamOpts(ConfigSettings opts);
    ConfigSettings getStreamOpts();
    void setStreamOpt(const std::string& key, std::string value);
    std::string getStreamOpt(const std::string& key, std::string defaultValue);
    
    void setSettings(ConfigSettings settings_in);
    ConfigSettings getSettings();
    void setSetting(const std::string& key, std::string value);
    std::string getSetting(const std::string& key, std::string defaultValue);

    void setGains(ConfigGains gains_in);
    ConfigGains getGains();
    void setGain(const std::string& key, float value);
    float getGain(const std::string& key, float defaultValue);

    void setRigIF(int rigType, long long freq);
    long long getRigIF(int rigType);

    // Restore factory state; keeps the device id since it keys this entry.
    void resetToDefaults();

    void save(DataNode *node);
    void load(DataNode *node);

private:
    std::string deviceId;
    std::string deviceName;

    std::mutex busy_lock;

    std::atomic_int ppm{};
    std::atomic_llong offset{};
    std::atomic_bool agcMode{};
    std::atomic_bool iqSwap{};
    std::atomic_long sampleRate{};
    std::string antennaName;
    ConfigSettings streamOpts;
    ConfigGains gains;
    std::map<std::string, std::string> settings;
    std::map<int, long long> rigIF;
};

class AppConfig {
public:

    enum FrameRateEnum {
        FRAME_LOW = 0,
        FRAME_NORMAL = 1,
        FRAME_HIGH = 2
    };

    enum DspModeEnum {
        DSP_NORMAL = 0,
        DSP_ENHANCED = 1
    };


    AppConfig();
    ~AppConfig();
    std::string getConfigDir();
    DeviceConfig *getDevice(const std::string& deviceId);

    void setWindow(int x, int y, int w, int h);
    bool getWindowRect(int &x, int &y, int &w, int &h);
    
    void setWindowMaximized(bool max);
    bool getWindowMaximized();

    void setModemPropsCollapsed(bool collapse);
    bool getModemPropsCollapsed();
    void setBookmarksCollapsed(bool collapse);
    bool getBookmarksCollapsed();

    void setShowTips(bool show);
    bool getShowTips();
    void setShowDemodPopups(bool show);
    bool getShowDemodPopups();

    void setFrameRate(FrameRateEnum mode);
    FrameRateEnum getFrameRate();

    void setDspMode(DspModeEnum mode);
    DspModeEnum getDspMode();

    void setStreamPacing(bool enabled);
    bool getStreamPacing();
    
    void setTheme(int themeId_in);
    int getTheme();

    void setFontScale(int fontScale_in);
    int getFontScale();

    void setSnap(long long snapVal);
    long long getSnap();
    
    void setCenterFreq(long long freqVal);
    long long getCenterFreq();

    void setViewCenterFreq(long long freqVal);
    long long getViewCenterFreq();

    void setViewBandwidth(long long bandwidthVal);
    long long getViewBandwidth();

    void setViewZoomed(bool zoomed);
    bool getViewZoomed();

    void setWaterfallLinesPerSec(int lps);
    int getWaterfallLinesPerSec();
    
    void setSpectrumAvgSpeed(float avgSpeed);
    float getSpectrumAvgSpeed();
    
    void setDBOffset(int offset);
    int getDBOffset();
    void setSpectrumFFTSize(int fftSize);
    int getSpectrumFFTSize();
    
    void setManualDevices(std::vector<SDRManualDef> manuals);
    std::vector<SDRManualDef> getManualDevices();
    
    void setMainSplit(float value);
    float getMainSplit();
    
    void setVisSplit(float value);
    float getVisSplit();
    
    void setBookmarkSplit(float value);
    float getBookmarkSplit();
    
    void setBookmarksVisible(bool state);
    bool getBookmarksVisible();
    
	//Recording settings:
    void setRecordingPath(std::string recPath);
    std::string getRecordingPath();
    void setLastDeviceId(std::string deviceId_in);
    std::string getLastDeviceId();
    void setLastDemodType(std::string type_in);
    std::string getLastDemodType();
	bool isRecordingPathValid();
	bool verifyRecordingPath();

	void setRecordingSquelchOption(int enumChoice);
	int getRecordingSquelchOption() const;
    
	void setRecordingFileTimeLimit(int nbSeconds);
	int getRecordingFileTimeLimit() const;

	void setAudioBufferFrames(int frames);
	int getAudioBufferFrames() const;
    
#if USE_HAMLIB
    int getRigModel();
    void setRigModel(int rigModel_in);

    int getRigRate();
    void setRigRate(int rigRate_in);
    
    std::string getRigPort();
    void setRigPort(std::string rigPort_in);
    
    void setRigControlMode(bool cMode);
    bool getRigControlMode();

    void setRigFollowMode(bool fMode);
    bool getRigFollowMode();
    
    void setRigCenterLock(bool cLock);
    bool getRigCenterLock();
    
    void setRigFollowModem(bool fMode);
    bool getRigFollowModem();

    void setRigEnabled(bool enabled);
    bool getRigEnabled();
#endif
    
    void setConfigName(std::string configName_in);
    std::string getConfigFileName(bool ignoreName=false);
    bool save();
    bool load();
    bool reset();

private:
    std::string configName;
    std::map<std::string, DeviceConfig *> deviceConfig;
    std::atomic_int winX{},winY{},winW{},winH{};
    std::atomic_bool winMax{}, showTips{}, modemPropsCollapsed{};
    std::atomic_bool showDemodPopups{};
    std::atomic_int themeId{};
    std::atomic_int fontScale{};
    std::atomic_llong snap{};
    std::atomic_llong centerFreq{};
    std::atomic_llong viewCenterFreq{};
    std::atomic_llong viewBandwidth{};
    std::atomic_bool viewZoomed{};
    std::atomic_int waterfallLinesPerSec{};
    std::atomic<float> spectrumAvgSpeed{}, mainSplit{}, visSplit{}, bookmarkSplit{};
    std::atomic_int dbOffset{};
    std::atomic_int spectrumFFTSize{};
    std::vector<SDRManualDef> manualDevices;
    std::atomic_bool bookmarksVisible{};
    std::atomic_bool bookmarksCollapsed{};

    std::atomic<FrameRateEnum> frameRate{};
    std::atomic<DspModeEnum> dspMode{};
    std::atomic_bool streamPacing{true};

    std::string recordingPath;
    std::string lastDeviceId;
    std::string lastDemodType;
	int recordingSquelchOption = 0;
	int recordingFileTimeLimitSeconds = 0;
	int audioBufferFrames = 1024;
#if USE_HAMLIB
    std::atomic_int rigModel{}, rigRate{};
    std::string rigPort;
    std::atomic_bool rigEnabled{}, rigFollowMode{}, rigControlMode{}, rigCenterLock{}, rigFollowModem{};
#endif
};
