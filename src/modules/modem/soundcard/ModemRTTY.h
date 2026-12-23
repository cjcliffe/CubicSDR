// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once
#include "ModemAnalog.h"

#include <atomic>

class ModemRTTY : public ModemAnalog {
public:
    ModemRTTY();
    ~ModemRTTY() override;

    std::string getName() override;

    static ModemBase *factory();

    int checkSampleRate(long long sampleRate, int audioSampleRate) override;
    int getDefaultSampleRate() override;

    void demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) override;

    ModemArgInfoList getSettings() override;
    void writeSetting(std::string setting, std::string value) override;
    std::string readSetting(std::string setting) override;

    void setTextSink(DemodTextSink *sink) override;

private:
    iirfilt_crcf ssbFilt;
    firhilbf c2rFilt;
    nco_crcf ssbShift;
    std::atomic_bool mDecode;
    std::atomic_int mBaudMill;
    std::atomic_int mShiftHz;
    std::atomic_int mMarkHz;
    std::atomic_bool mReverse;
    std::atomic_bool mUsos;
    bool decodeIdle;
};
