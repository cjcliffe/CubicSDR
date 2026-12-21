// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include "CwDecoder.h"
#include "Modem.h"
#include "ModemAnalog.h"

#include <atomic>
#include <string>

class ModemKitCW : public ModemKitAnalog {
public:
    ModemKitCW() : ModemKitAnalog() {
    };
    msresamp_cccf mInputResampler{};
};

class ModemCW : public ModemAnalog {
public:
    ModemCW();

    ~ModemCW() override;

    std::string getName() override;

    static ModemBase *factory();

    int checkSampleRate(long long srate, int arate) override;

    ModemKit *buildKit(long long srate, int arate) override;

    void disposeKit(ModemKit *kit) override;

    void initOutputBuffers(ModemKitAnalog *akit, ModemIQData *input) override;

    int getDefaultSampleRate() override;

    void demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) override;

    ModemArgInfoList getSettings() override;

    void writeSetting(std::string setting, std::string value) override;

    std::string readSetting(std::string setting) override;

    void setTextSink(DemodTextSink *sink) override;

    // No resampling required.
    std::vector<float> *getResampledOutputData() override { return &demodOutputData; }

private:
    void decodeText(int audioSampleRate, const float *data, size_t count);
    void appendDecoded(char c);
    void commitLine();

    float mBeepFrequency;
    float mGain;
    bool mAutoGain;
    bool mLowerSide;
    nco_crcf mLO;
    firhilbf mToReal;
    ToneLevelDetector toneLevel;
    std::vector<liquid_float_complex> mInput;

    // Written by the settings path, read by the demodulator thread.
    std::atomic<bool> mDecode{true};
    std::atomic<int> mDecodeWpm{20};
    std::atomic<bool> mAutoWpm{true};

    // Decoder text state lives in the modem, not the kit, so a kit rebuild
    // on a rate change does not drop the text on screen.
    CwDecoder mDecoder;
    unsigned long long mSinkGen = 0;
    bool mDecodeIdle = true;
    std::string mDecoded;
    std::string mLine;
    std::string mRecent;
    size_t mIdleSamples = 0;
    DemodCard mCard;
};
