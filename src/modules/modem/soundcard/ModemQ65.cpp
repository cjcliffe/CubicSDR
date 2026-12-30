// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemQ65.h"

#include <chrono>
#include <cstdio>

ModemQ65::ModemQ65()
    : ModemAnalog(), mDecode(true), mPeriod(30), mSubmode(0), workerStop(false), lastSlot(-1), lastRate(0),
      lastPeriod(-1), lastSubmode(-1), decodeIdle(true), mSinkGen(0) {
    ssbFilt = iirfilt_crcf_create_lowpass(6, 0.25);
    ssbShift = nco_crcf_create(LIQUID_NCO);
    nco_crcf_set_frequency(ssbShift, (float)((2.0 * M_PI) * 0.24));
    c2rFilt = firhilbf_create(5, 90.0);
    slotQueue.set_max_num_items(2);
}

ModemQ65::~ModemQ65() {
    workerStop.store(true);
    if (worker.joinable()) {
        worker.join();
    }
    iirfilt_crcf_destroy(ssbFilt);
    nco_crcf_destroy(ssbShift);
    firhilbf_destroy(c2rFilt);
}

ModemBase *ModemQ65::factory() {
    return new ModemQ65;
}

std::string ModemQ65::getName() {
    return "Q65";
}

int ModemQ65::checkSampleRate(long long sampleRate, int /* audioSampleRate */) {
    if (sampleRate < 12000) {
        return 12000;
    }
    if (sampleRate % 2 == 0) {
        return (int)sampleRate;
    }
    return (int)(sampleRate + 1);
}

int ModemQ65::getDefaultSampleRate() {
    return 12000;
}

void ModemQ65::demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) {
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

    if (!mDecode.load()) {
        if (!decodeIdle && textSink != nullptr) {
            textSink->clear();
        }
        decodeIdle = true;
        slot.reset();
    } else {
        decodeIdle = false;
        if (textSink != nullptr && textSink->generation() != mSinkGen) {
            mSinkGen = textSink->generation();
            slot.reset();
            slotQueue.flush();
        }
        int rate = (int)kit->sampleRate;
        int period = mPeriod.load();
        int submode = mSubmode.load();
        if (rate != lastRate || period != lastPeriod || submode != lastSubmode) {
            slot.reset();
            slotQueue.flush();
            lastRate = rate;
            lastPeriod = period;
            lastSubmode = submode;
        }
        slot.configure(rate, period, submode);
        slot.pushAudio(demodOutputData.data(), bufSize);
        int slotSecs = slot.slotSeconds();
        if (slotSecs > 0) {
            long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                                  .count();
            long long slotIdx = nowMs / (long long)(slotSecs * 1000);
            if (lastSlot >= 0 && slotIdx != lastSlot) {
                auto data = std::make_shared<Q65SlotData>();
                if (slot.takeSlot(*data)) {
                    std::call_once(workerOnce, [this]() { worker = std::thread(&ModemQ65::decodeWorker, this); });
                    data->slotUnix = lastSlot * (long long)slotSecs;
                    slotQueue.try_push(data);
                } else {
                    slot.reset();
                }
            }
            lastSlot = slotIdx;
        }
    }

    buildAudioOutput(akit, audioOut, true);
}

void ModemQ65::decodeWorker() {
    std::shared_ptr<Q65SlotData> data;
    while (!workerStop.load()) {
        if (!slotQueue.pop(data, 100000)) {
            continue;
        }
        if (data == nullptr) {
            continue;
        }
        std::vector<Q65Message> messages;
        slot.decodeSlot(*data, messages);
        if (textSink == nullptr || messages.empty()) {
            continue;
        }
        long long daySecs = data->slotUnix % 86400;
        for (auto &message : messages) {
            char line[128];
            snprintf(line, sizeof(line), "%02d:%02d:%02dZ %s %+.0fdB", (int)(daySecs / 3600), (int)((daySecs / 60) % 60),
                (int)(daySecs % 60), message.text.c_str(), message.snr);
            textSink->writeLine(line);
            textSink->writeHistory(line);
        }
        textSink->writeHistorySeparator();
    }
}

ModemArgInfoList ModemQ65::getSettings() {
    ModemArgInfoList args;

    ModemArgInfo decode;
    decode.key = "decode";
    decode.name = "Q65 Decoder";
    decode.value = mDecode.load() ? "on" : "off";
    decode.description = "Decode Q65 messages and show them in the popup and history.";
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

    ModemArgInfo period;
    period.key = "q65period";
    period.name = "Period";
    period.value = std::to_string(mPeriod.load());
    period.description = "Q65 transmit/receive period in seconds.";
    period.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> periodOptNames;
    periodOptNames.push_back("15 s");
    periodOptNames.push_back("30 s");
    periodOptNames.push_back("60 s");
    periodOptNames.push_back("120 s");
    periodOptNames.push_back("300 s");
    period.optionNames = periodOptNames;

    std::vector<std::string> periodOpts;
    periodOpts.push_back("15");
    periodOpts.push_back("30");
    periodOpts.push_back("60");
    periodOpts.push_back("120");
    periodOpts.push_back("300");
    period.options = periodOpts;

    args.push_back(period);

    ModemArgInfo mode;
    mode.key = "q65submode";
    mode.name = "Submode";
    mode.value = std::to_string(mSubmode.load());
    mode.description = "Q65 submode to decode.";
    mode.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> modeOptNames;
    modeOptNames.push_back("A");
    modeOptNames.push_back("B");
    modeOptNames.push_back("C");
    modeOptNames.push_back("D");
    modeOptNames.push_back("E");
    mode.optionNames = modeOptNames;

    std::vector<std::string> modeOpts;
    modeOpts.push_back("0");
    modeOpts.push_back("1");
    modeOpts.push_back("2");
    modeOpts.push_back("3");
    modeOpts.push_back("4");
    mode.options = modeOpts;

    args.push_back(mode);

    return args;
}

void ModemQ65::writeSetting(std::string setting, std::string value) {
    if (setting == "decode") {
        mDecode.store(value == "on");
    } else if (setting == "q65period") {
        int next = std::stoi(value);
        if (next == 15 || next == 30 || next == 60 || next == 120 || next == 300) {
            mPeriod.store(next);
        }
    } else if (setting == "q65submode") {
        int next = std::stoi(value);
        if (next >= 0 && next <= 4) {
            mSubmode.store(next);
        }
    }
}

std::string ModemQ65::readSetting(std::string setting) {
    if (setting == "decode") {
        return mDecode.load() ? "on" : "off";
    } else if (setting == "q65period") {
        return std::to_string(mPeriod.load());
    } else if (setting == "q65submode") {
        return std::to_string(mSubmode.load());
    }
    return "";
}

void ModemQ65::setTextSink(DemodTextSink *sink) {
    Modem::setTextSink(sink);
    if (sink != nullptr) {
        DemodSinkConfig config;
        config.maxLines = 8;
        config.keepHistory = true;
        config.clearOnRetune = false;
        sink->configure(config);
    }
}
