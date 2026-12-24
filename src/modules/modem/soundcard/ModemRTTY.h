// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once
#include "ModemAnalog.h"
#include "RttyEngine.h"

#include <atomic>
#include <string>

class ModemKitRTTY : public ModemKitAnalog {
public:
    ModemKitRTTY() : ModemKitAnalog(), mInputResampler(nullptr), inputResampleRatio(0) {
    };

    msresamp_cccf mInputResampler;
    double inputResampleRatio;
};

class ModemRTTY : public ModemAnalog {
public:
    ModemRTTY();
    ~ModemRTTY() override;

    std::string getName() override;

    static ModemBase *factory();

    int checkSampleRate(long long sampleRate, int audioSampleRate) override;
    int getDefaultSampleRate() override;

    ModemKit *buildKit(long long sampleRate, int audioSampleRate) override;
    void disposeKit(ModemKit *kit) override;
    void initOutputBuffers(ModemKitAnalog *akit, ModemIQData *input) override;

    void demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) override;

    ModemArgInfoList getSettings() override;
    void writeSetting(std::string setting, std::string value) override;
    std::string readSetting(std::string setting) override;

    void setTextSink(DemodTextSink *sink) override;

private:
    void decodeText(const float *data, size_t count);
    void appendDecoded(char c);
    void commitLine();
    double toneShiftUp();

    nco_crcf mLO;
    firhilbf mToReal;
    std::vector<liquid_float_complex> mInput;
    std::atomic_bool mDecode;
    std::atomic_int mBaudMill;
    std::atomic_int mShiftHz;
    std::atomic_int mMarkHz;
    std::atomic_bool mReverse;
    std::atomic_bool mReverseAuto;
    std::atomic_bool mUsos;
    bool decodeIdle;
    RttyEngine mEngine;
    std::string mLine;
    std::string mRecent;
    std::string mDecoded;
    DemodCard mCard;
    unsigned long long mSinkGen;
};
