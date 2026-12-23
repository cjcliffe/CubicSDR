// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once
#include "ModemAnalog.h"
#include "WsprSlot.h"
#include "ThreadBlockingQueue.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class ModemWSPR : public ModemAnalog {
public:
    ModemWSPR();
    ~ModemWSPR() override;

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
    void rebuildFeed(int rate);
    void decodeWorker();

    iirfilt_crcf ssbFilt;
    firhilbf c2rFilt;
    nco_crcf ssbShift;
    nco_crcf feedShift;
    msresamp_crcf feedResamp;
    int feedRate;
    double feedRatio;
    bool feedValid;
    std::vector<liquid_float_complex> feedBuf;
    std::vector<liquid_float_complex> feedOut;
    std::vector<float> feedI;
    std::vector<float> feedQ;
    std::atomic_bool mDecode;
    WsprSlot slot;
    ThreadBlockingQueue<std::shared_ptr<WsprSlotData>> slotQueue;
    std::thread worker;
    std::atomic_bool workerStop;
    std::once_flag workerOnce;
    long long lastSlot;
    int lastRate;
    bool decodeIdle;
    unsigned long long mSinkGen;
};
