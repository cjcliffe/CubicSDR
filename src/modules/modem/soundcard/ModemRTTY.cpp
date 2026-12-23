// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemRTTY.h"

#include "RttyEngine.h"

namespace {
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

ModemRTTY::ModemRTTY() : ModemAnalog(), mDecode(true), mBaudMill(45450), mShiftHz(170), mMarkHz(0), mReverse(false), mUsos(true), decodeIdle(true), mSinkGen(0) {
    ssbFilt = iirfilt_crcf_create_lowpass(6, 0.25);
    ssbShift = nco_crcf_create(LIQUID_NCO);
    nco_crcf_set_frequency(ssbShift, (float)((2.0 * M_PI) * 0.24));
    c2rFilt = firhilbf_create(5, 90.0);
}

ModemRTTY::~ModemRTTY() {
    iirfilt_crcf_destroy(ssbFilt);
    nco_crcf_destroy(ssbShift);
    firhilbf_destroy(c2rFilt);
}

ModemBase *ModemRTTY::factory() {
    return new ModemRTTY;
}

std::string ModemRTTY::getName() {
    return "RTTY";
}

int ModemRTTY::checkSampleRate(long long sampleRate, int /* audioSampleRate */) {
    if (sampleRate < 12000) {
        return 12000;
    }
    if (sampleRate % 2 == 0) {
        return (int)sampleRate;
    }
    return (int)(sampleRate + 1);
}

int ModemRTTY::getDefaultSampleRate() {
    return 12000;
}

void ModemRTTY::demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) {
    auto *akit = (ModemKitAnalog *)kit;

    initOutputBuffers(akit, input);

    if (!bufSize) {
        return;
    }

    liquid_float_complex x, y;
    for (size_t i = 0; i < bufSize; i++) {
        nco_crcf_step(ssbShift);
        nco_crcf_mix_down(ssbShift, input->data[i], &x);
        iirfilt_crcf_execute(ssbFilt, x, &y);
        nco_crcf_mix_up(ssbShift, y, &x);
        float lsb_discard;
        firhilbf_c2r_execute(c2rFilt, x, &lsb_discard, &demodOutputData[i]);
    }

    decodeText((int)kit->sampleRate, demodOutputData.data(), bufSize);

    buildAudioOutput(akit, audioOut, true);
}

void ModemRTTY::decodeText(int sampleRate, const float *data, size_t count) {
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

    mEngine.setSampleRate((double)sampleRate);
    mEngine.setBaud((double)mBaudMill.load() / 1000.0);
    mEngine.setShiftHz((double)mShiftHz.load());
    mEngine.setMarkHz((double)mMarkHz.load());
    mEngine.setReverse(mReverse.load());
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
    card.title = "RTTY " + formatBaud(mBaudMill.load());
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
    baud.value = formatBaud(mBaudMill.load());
    baud.description = "RTTY signaling rate in baud.";
    baud.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> baudOptNames;
    baudOptNames.push_back("45.45");
    baudOptNames.push_back("50");
    baudOptNames.push_back("75");
    baudOptNames.push_back("100");
    baud.optionNames = baudOptNames;

    std::vector<std::string> baudOpts;
    baudOpts.push_back("45.45");
    baudOpts.push_back("50");
    baudOpts.push_back("75");
    baudOpts.push_back("100");
    baud.options = baudOpts;

    args.push_back(baud);

    ModemArgInfo shift;
    shift.key = "shift";
    shift.name = "Shift";
    shift.value = std::to_string(mShiftHz.load());
    shift.description = "Mark/space shift in Hz.";
    shift.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> shiftOptNames;
    shiftOptNames.push_back("170");
    shiftOptNames.push_back("425");
    shiftOptNames.push_back("850");
    shift.optionNames = shiftOptNames;

    std::vector<std::string> shiftOpts;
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
    reverse.value = mReverse.load() ? "on" : "off";
    reverse.description = "Swap mark and space tones.";
    reverse.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> reverseOptNames;
    reverseOptNames.push_back("On");
    reverseOptNames.push_back("Off");
    reverse.optionNames = reverseOptNames;

    std::vector<std::string> reverseOpts;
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
        double baud = std::stod(value);
        if (baud >= 5.0 && baud <= 600.0) {
            mBaudMill.store((int)(baud * 1000.0 + 0.5));
        }
    } else if (setting == "shift") {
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
        mReverse.store(value == "on");
    } else if (setting == "usos") {
        mUsos.store(value == "on");
    }
}

std::string ModemRTTY::readSetting(std::string setting) {
    if (setting == "decode") {
        return mDecode.load() ? "on" : "off";
    } else if (setting == "baud") {
        return formatBaud(mBaudMill.load());
    } else if (setting == "shift") {
        return std::to_string(mShiftHz.load());
    } else if (setting == "mark") {
        int mark = mMarkHz.load();
        return mark == 0 ? "auto" : std::to_string(mark);
    } else if (setting == "reverse") {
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
