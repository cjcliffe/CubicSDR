// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemRTTY.h"

#include "ResampleGuard.h"
#include "RttyEngine.h"

#include <iostream>

namespace {
const double RTTY_ENGINE_RATE = 12000.0;
const double RTTY_TONE_CENTER = 1190.0;

std::string formatBaud(int millibaud) {
    std::string out = std::to_string(millibaud / 1000);
    int frac = millibaud % 1000;
    if (frac != 0) {
        std::string digits = std::to_string(frac + 1000).substr(1);
        while (!digits.empty() && digits.back() == '0') {
            digits.pop_back();
        }
        out += "." + digits;
    }
    return out;
}
}

ModemRTTY::ModemRTTY() : ModemAnalog(), mDecode(true), mBaudMill(0), mShiftHz(0), mMarkHz(0), mReverse(false), mReverseAuto(true), mUsos(true), decodeIdle(true), mSinkGen(0) {
    mLO = nco_crcf_create(LIQUID_NCO);
    mToReal = firhilbf_create(5, 90.0);
}

ModemRTTY::~ModemRTTY() {
    nco_crcf_destroy(mLO);
    firhilbf_destroy(mToReal);
}

ModemBase *ModemRTTY::factory() {
    return new ModemRTTY;
}

std::string ModemRTTY::getName() {
    return "RTTY";
}

int ModemRTTY::checkSampleRate(long long sampleRate, int /* audioSampleRate */) {
    if (sampleRate < MIN_BANDWIDTH) {
        return MIN_BANDWIDTH;
    }
    return (int)sampleRate;
}

int ModemRTTY::getDefaultSampleRate() {
    return 1200;
}

ModemKit *ModemRTTY::buildKit(long long sampleRate, int audioSampleRate) {
    auto *kit = new ModemKitRTTY;
    float As = 60.0f;
    kit->sampleRate = sampleRate;
    kit->audioSampleRate = audioSampleRate;
    autoGainCtl.setSampleRate(RTTY_ENGINE_RATE);
    kit->audioResampleRatio = clampResampleRatio(double(audioSampleRate) / RTTY_ENGINE_RATE);
    kit->audioResampler = msresamp_rrrf_create((float)kit->audioResampleRatio, As);
    if (!kit->audioResampler) {
        std::cout << "ModemRTTY: msresamp_create failed; audio muted." << std::endl << std::flush;
    }
    kit->inputResampleRatio = clampResampleRatio(RTTY_ENGINE_RATE / double(sampleRate));
    kit->mInputResampler = msresamp_cccf_create((float)kit->inputResampleRatio, As);
    if (!kit->mInputResampler) {
        std::cout << "ModemRTTY: msresamp_create failed; decode muted." << std::endl << std::flush;
    }
    return kit;
}

void ModemRTTY::disposeKit(ModemKit *kit) {
    auto *rkit = (ModemKitRTTY *)kit;
    if (rkit->audioResampler) {
        msresamp_rrrf_destroy(rkit->audioResampler);
    }
    if (rkit->mInputResampler) {
        msresamp_cccf_destroy(rkit->mInputResampler);
    }
    delete rkit;
}

void ModemRTTY::initOutputBuffers(ModemKitAnalog *akit, ModemIQData *input) {
    auto *rkit = (ModemKitRTTY *)akit;
    bufSize = input->data.size();

    if (!bufSize) {
        return;
    }

    size_t interp_out_size = (size_t)ceil((double)bufSize * rkit->inputResampleRatio) + 512;

    if (mInput.size() != interp_out_size) {
        if (mInput.capacity() < interp_out_size) {
            mInput.reserve(interp_out_size);
        }
        mInput.resize(interp_out_size);
    }
}

double ModemRTTY::toneShiftUp() {
    double center = mMarkHz.load() == 0 ? RTTY_TONE_CENTER : (double)mMarkHz.load();
    double half = mShiftHz.load() == 0 ? 85.0 : (double)mShiftHz.load() / 2.0;
    double up = center - half;
    if (up < 200.0) {
        up = 200.0;
    } else if (up > 4000.0) {
        up = 4000.0;
    }
    return up;
}

void ModemRTTY::demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) {
    auto *rkit = (ModemKitRTTY *)kit;

    initOutputBuffers(rkit, input);

    if (!bufSize) {
        return;
    }

    unsigned int outSize = 0;
    if (rkit->mInputResampler) {
        msresamp_cccf_execute(rkit->mInputResampler, &input->data[0], (unsigned int)bufSize, &mInput[0], &outSize);
    }
    if (!outSize) {
        return;
    }

    if (demodOutputData.size() != outSize) {
        if (demodOutputData.capacity() < outSize) {
            demodOutputData.reserve(outSize);
        }
        demodOutputData.resize(outSize);
    }
    size_t audio_out_size = (size_t)ceil((double)outSize * rkit->audioResampleRatio) + 512;
    if (resampledOutputData.size() != audio_out_size) {
        if (resampledOutputData.capacity() < audio_out_size) {
            resampledOutputData.reserve(audio_out_size);
        }
        resampledOutputData.resize(audio_out_size);
    }
    bufSize = outSize;

    nco_crcf_set_frequency(mLO, (float)(2.0 * M_PI * toneShiftUp() / RTTY_ENGINE_RATE));

    liquid_float_complex sig;
    for (unsigned int i = 0; i < outSize; i++) {
        nco_crcf_mix_up(mLO, mInput[i], &sig);
        nco_crcf_step(mLO);
        float lsb_discard;
        firhilbf_c2r_execute(mToReal, sig, &lsb_discard, &demodOutputData[i]);
    }

    decodeText(demodOutputData.data(), outSize);

    buildAudioOutput(rkit, audioOut, true);
}

void ModemRTTY::decodeText(const float *data, size_t count) {
    if (textSink == nullptr) {
        return;
    }
    if (!mDecode.load()) {
        if (!decodeIdle) {
            textSink->clear();
            decodeIdle = true;
        }
        return;
    }
    decodeIdle = false;

    if (textSink->generation() != mSinkGen) {
        mSinkGen = textSink->generation();
        mEngine.reset();
        if (!textSink->hasContent()) {
            mLine.clear();
            mRecent.clear();
            mCard = DemodCard();
        }
    }

    mEngine.setSampleRate(RTTY_ENGINE_RATE);
    mEngine.setBaud((double)mBaudMill.load() / 1000.0);
    mEngine.setShiftHz((double)mShiftHz.load());
    mEngine.setMarkHz((double)mMarkHz.load());
    mEngine.setReverse(mReverse.load());
    mEngine.setReverseAuto(mReverseAuto.load());
    mEngine.setUsos(mUsos.load());

    bool hadCarrier = mEngine.carrier();
    mDecoded.clear();
    mEngine.process(data, count, mDecoded);
    for (char c : mDecoded) {
        appendDecoded(c);
    }
    if (hadCarrier && !mEngine.carrier()) {
        commitLine();
    }

    if (mRecent.empty()) {
        return;
    }
    DemodCard card;
    if (mBaudMill.load() == 0 || mShiftHz.load() == 0 || mReverseAuto.load()) {
        card.title = "RTTY " + formatBaud((int)(mEngine.lockedBaud() * 1000.0 + 0.5)) + "/"
            + std::to_string((int)(mEngine.lockedShiftHz() + 0.5));
        if (mEngine.lockedReverse()) {
            card.title += " rev";
        }
    } else {
        card.title = "RTTY " + formatBaud(mBaudMill.load());
    }
    card.body = mRecent;
    if (card != mCard) {
        mCard = card;
        textSink->writeCard(card);
    }
}

void ModemRTTY::appendDecoded(char c) {
    const size_t recentChars = 40;
    const size_t lineChars = 72;

    if (c == '\r' || c == '\n') {
        if (!mRecent.empty() && mRecent[mRecent.size() - 1] != ' ') {
            mRecent += ' ';
            if (mRecent.size() > recentChars) {
                mRecent.erase(0, mRecent.size() - recentChars);
            }
        }
        if (c == '\r' || !mLine.empty()) {
            commitLine();
        }
        return;
    }
    if (c < 0x20 || c == 0x7F) {
        return;
    }
    if (c == ' ' && (mRecent.empty() || mRecent[mRecent.size() - 1] == ' ')) {
        return;
    }
    mRecent += c;
    if (mRecent.size() > recentChars) {
        mRecent.erase(0, mRecent.size() - recentChars);
    }
    if (c == ' ' && mLine.empty()) {
        return;
    }
    mLine += c;
    if (c == ' ' && mLine.size() >= lineChars) {
        commitLine();
    }
}

void ModemRTTY::commitLine() {
    while (!mLine.empty() && mLine[mLine.size() - 1] == ' ') {
        mLine.erase(mLine.size() - 1);
    }
    if (!mLine.empty()) {
        textSink->writeLine(mLine);
        textSink->writeHistory(mLine);
    }
    mLine.clear();
}

ModemArgInfoList ModemRTTY::getSettings() {
    ModemArgInfoList args;

    ModemArgInfo decode;
    decode.key = "decode";
    decode.name = "RTTY Decoder";
    decode.value = mDecode.load() ? "on" : "off";
    decode.description = "Decode RTTY text and show it in the popup and history.";
    decode.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> decodeOptNames;
    decodeOptNames.push_back("On");
    decodeOptNames.push_back("Off");
    decode.optionNames = decodeOptNames;

    std::vector<std::string> decodeOpts;
    decodeOpts.push_back("on");
    decodeOpts.push_back("off");
    decode.options = decodeOpts;

    args.push_back(decode);

    ModemArgInfo baud;
    baud.key = "baud";
    baud.name = "Baud Rate";
    baud.value = mBaudMill.load() == 0 ? "auto" : formatBaud(mBaudMill.load());
    baud.description = "RTTY signaling rate in baud, or auto-detect.";
    baud.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> baudOptNames;
    baudOptNames.push_back("Auto");
    baudOptNames.push_back("45.45");
    baudOptNames.push_back("50");
    baudOptNames.push_back("75");
    baudOptNames.push_back("100");
    baud.optionNames = baudOptNames;

    std::vector<std::string> baudOpts;
    baudOpts.push_back("auto");
    baudOpts.push_back("45.45");
    baudOpts.push_back("50");
    baudOpts.push_back("75");
    baudOpts.push_back("100");
    baud.options = baudOpts;

    args.push_back(baud);

    ModemArgInfo shift;
    shift.key = "shift";
    shift.name = "Shift";
    shift.value = mShiftHz.load() == 0 ? "auto" : std::to_string(mShiftHz.load());
    shift.description = "Mark/space shift in Hz, or auto-detect.";
    shift.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> shiftOptNames;
    shiftOptNames.push_back("Auto");
    shiftOptNames.push_back("170");
    shiftOptNames.push_back("425");
    shiftOptNames.push_back("850");
    shift.optionNames = shiftOptNames;

    std::vector<std::string> shiftOpts;
    shiftOpts.push_back("auto");
    shiftOpts.push_back("170");
    shiftOpts.push_back("425");
    shiftOpts.push_back("850");
    shift.options = shiftOpts;

    args.push_back(shift);

    ModemArgInfo mark;
    mark.key = "mark";
    mark.name = "Mark Tone";
    mark.value = mMarkHz.load() == 0 ? "auto" : std::to_string(mMarkHz.load());
    mark.description = "Mark tone frequency in Hz, or auto-detect.";
    mark.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> markOptNames;
    markOptNames.push_back("Auto");
    markOptNames.push_back("1275");
    markOptNames.push_back("1585");
    markOptNames.push_back("2125");
    mark.optionNames = markOptNames;

    std::vector<std::string> markOpts;
    markOpts.push_back("auto");
    markOpts.push_back("1275");
    markOpts.push_back("1585");
    markOpts.push_back("2125");
    mark.options = markOpts;

    args.push_back(mark);

    ModemArgInfo reverse;
    reverse.key = "reverse";
    reverse.name = "Reverse Shift";
    reverse.value = mReverseAuto.load() ? "auto" : (mReverse.load() ? "on" : "off");
    reverse.description = "Swap mark and space tones, or auto-detect.";
    reverse.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> reverseOptNames;
    reverseOptNames.push_back("Auto");
    reverseOptNames.push_back("On");
    reverseOptNames.push_back("Off");
    reverse.optionNames = reverseOptNames;

    std::vector<std::string> reverseOpts;
    reverseOpts.push_back("auto");
    reverseOpts.push_back("on");
    reverseOpts.push_back("off");
    reverse.options = reverseOpts;

    args.push_back(reverse);

    ModemArgInfo usos;
    usos.key = "usos";
    usos.name = "Unshift On Space";
    usos.value = mUsos.load() ? "on" : "off";
    usos.description = "Return to letters case after a space.";
    usos.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> usosOptNames;
    usosOptNames.push_back("On");
    usosOptNames.push_back("Off");
    usos.optionNames = usosOptNames;

    std::vector<std::string> usosOpts;
    usosOpts.push_back("on");
    usosOpts.push_back("off");
    usos.options = usosOpts;

    args.push_back(usos);

    return args;
}

void ModemRTTY::writeSetting(std::string setting, std::string value) {
    if (setting == "decode") {
        mDecode.store(value == "on");
    } else if (setting == "baud") {
        if (value == "auto") {
            mBaudMill.store(0);
            return;
        }
        double baud = std::stod(value);
        if (baud >= 5.0 && baud <= 600.0) {
            mBaudMill.store((int)(baud * 1000.0 + 0.5));
        }
    } else if (setting == "shift") {
        if (value == "auto") {
            mShiftHz.store(0);
            return;
        }
        int shift = std::stoi(value);
        if (shift >= 50 && shift <= 2000) {
            mShiftHz.store(shift);
        }
    } else if (setting == "mark") {
        if (value == "auto") {
            mMarkHz.store(0);
            return;
        }
        int mark = std::stoi(value);
        if (mark >= 500 && mark <= 3000) {
            mMarkHz.store(mark);
        }
    } else if (setting == "reverse") {
        if (value == "auto") {
            mReverseAuto.store(true);
            return;
        }
        mReverseAuto.store(false);
        mReverse.store(value == "on");
    } else if (setting == "usos") {
        mUsos.store(value == "on");
    }
}

std::string ModemRTTY::readSetting(std::string setting) {
    if (setting == "decode") {
        return mDecode.load() ? "on" : "off";
    } else if (setting == "baud") {
        int mill = mBaudMill.load();
        return mill == 0 ? "auto" : formatBaud(mill);
    } else if (setting == "shift") {
        int shift = mShiftHz.load();
        return shift == 0 ? "auto" : std::to_string(shift);
    } else if (setting == "mark") {
        int mark = mMarkHz.load();
        return mark == 0 ? "auto" : std::to_string(mark);
    } else if (setting == "reverse") {
        if (mReverseAuto.load()) {
            return "auto";
        }
        return mReverse.load() ? "on" : "off";
    } else if (setting == "usos") {
        return mUsos.load() ? "on" : "off";
    }
    return "";
}

void ModemRTTY::setTextSink(DemodTextSink *sink) {
    Modem::setTextSink(sink);
    if (sink != nullptr) {
        DemodSinkConfig config;
        config.maxLines = 1;
        config.keepHistory = true;
        config.clearOnRetune = false;
        sink->configure(config);
    }
}
