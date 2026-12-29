// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once
#include "ModemAnalog.h"
#include "JttySlot.h"
#include "ThreadBlockingQueue.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

class ModemJTTY : public ModemAnalog {
public:
    ModemJTTY();
    ~ModemJTTY() override;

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
    void decodeWorker();

    iirfilt_crcf ssbFilt;
    firhilbf c2rFilt;
    nco_crcf ssbShift;
    std::atomic_bool mDecode;
    JttySlot slot;
    ThreadBlockingQueue<std::shared_ptr<JttyIntake>> slotQueue;
    std::thread worker;
    std::atomic_bool workerStop;
    std::once_flag workerOnce;
    int lastRate;
    bool decodeIdle;
    unsigned long long mSinkGen;
};
