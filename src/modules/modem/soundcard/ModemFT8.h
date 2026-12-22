// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once
#include "ModemAnalog.h"
#include "Ft8Slot.h"
#include "ThreadBlockingQueue.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

class ModemFT8 : public ModemAnalog {
public:
    ModemFT8();
    ~ModemFT8() override;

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
    std::atomic_int mMode;
    Ft8Slot slot;
    ThreadBlockingQueue<std::shared_ptr<Ft8SlotData>> slotQueue;
    std::thread worker;
    std::atomic_bool workerStop;
    std::once_flag workerOnce;
    long long lastSlot;
    int lastRate;
    bool lastFt4;
    bool decodeIdle;
    unsigned long long mSinkGen;
};
