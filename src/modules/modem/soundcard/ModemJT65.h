// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once
#include "ModemAnalog.h"
#include "Jt65Slot.h"
#include "ThreadBlockingQueue.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

class ModemJT65 : public ModemAnalog {
public:
    ModemJT65();
    ~ModemJT65() override;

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
    std::atomic_int mSubmode;
    Jt65Slot slot;
    ThreadBlockingQueue<std::shared_ptr<Jt65SlotData>> slotQueue;
    std::thread worker;
    std::atomic_bool workerStop;
    std::once_flag workerOnce;
    long long lastSlot;
    int lastRate;
    int lastSubmode;
    bool decodeIdle;
    unsigned long long mSinkGen;
};
