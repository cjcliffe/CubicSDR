// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemJS8.h"

#include <chrono>
#include <cstdio>

ModemJS8::ModemJS8()
    : ModemAnalog(), mDecode(true), mSubmode(0), workerStop(false), lastSlot(-1), lastRate(0), lastSubmode(-1),
      decodeIdle(true), mSinkGen(0) {
    ssbFilt = iirfilt_crcf_create_lowpass(6, 0.25);
    ssbShift = nco_crcf_create(LIQUID_NCO);
    nco_crcf_set_frequency(ssbShift, (float)((2.0 * M_PI) * 0.24));
    c2rFilt = firhilbf_create(5, 90.0);
    slotQueue.set_max_num_items(2);
}

ModemJS8::~ModemJS8() {
    workerStop.store(true);
    if (worker.joinable()) {
        worker.join();
    }
    iirfilt_crcf_destroy(ssbFilt);
    nco_crcf_destroy(ssbShift);
    firhilbf_destroy(c2rFilt);
}

ModemBase *ModemJS8::factory() {
    return new ModemJS8;
}

std::string ModemJS8::getName() {
    return "JS8";
}

int ModemJS8::checkSampleRate(long long sampleRate, int /* audioSampleRate */) {
    if (sampleRate < 12000) {
        return 12000;
    }
    if (sampleRate % 2 == 0) {
        return (int)sampleRate;
    }
    return (int)(sampleRate + 1);
}

int ModemJS8::getDefaultSampleRate() {
    return 12000;
}

void ModemJS8::demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) {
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
        int submode = mSubmode.load();
        if (rate != lastRate || submode != lastSubmode) {
            slot.reset();
            slotQueue.flush();
            lastRate = rate;
            lastSubmode = submode;
        }
        slot.configure(rate, submode);
        slot.pushAudio(demodOutputData.data(), bufSize);
        int slotSecs = slot.slotSeconds();
        if (slotSecs > 0) {
            long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                                  .count();
            long long slotIdx = nowMs / (long long)(slotSecs * 1000);
            if (lastSlot >= 0 && slotIdx != lastSlot) {
                auto data = std::make_shared<Js8SlotData>();
                if (slot.takeSlot(*data)) {
                    std::call_once(workerOnce, [this]() { worker = std::thread(&ModemJS8::decodeWorker, this); });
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

void ModemJS8::decodeWorker() {
    std::shared_ptr<Js8SlotData> data;
    while (!workerStop.load()) {
        if (!slotQueue.pop(data, 100000)) {
            continue;
        }
        if (data == nullptr) {
            continue;
        }
        std::vector<Js8Message> messages;
        slot.decodeSlot(*data, messages);
        if (textSink == nullptr || messages.empty()) {
            continue;
        }
        long long daySecs = data->slotUnix % 86400;
        for (auto &message : messages) {
            char line[512];
            snprintf(line, sizeof(line), "%02d:%02d:%02dZ %s %+.0fdB", (int)(daySecs / 3600), (int)((daySecs / 60) % 60),
                (int)(daySecs % 60), message.text.c_str(), message.snr);
            textSink->writeLine(line);
            textSink->writeHistory(line);
        }
        textSink->writeHistorySeparator();
    }
}

ModemArgInfoList ModemJS8::getSettings() {
    ModemArgInfoList args;

    ModemArgInfo decode;
    decode.key = "decode";
    decode.name = "JS8 Decoder";
    decode.value = mDecode.load() ? "on" : "off";
    decode.description = "Decode JS8 messages and show them in the popup and history.";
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

    ModemArgInfo mode;
    mode.key = "js8submode";
    mode.name = "Submode";
    mode.value = std::to_string(mSubmode.load());
    mode.description = "JS8 submode to decode.";
    mode.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> modeOptNames;
    modeOptNames.push_back("A (normal)");
    modeOptNames.push_back("B (fast)");
    modeOptNames.push_back("C (turbo)");
    modeOptNames.push_back("E (slow)");
    modeOptNames.push_back("I (ultra)");
    mode.optionNames = modeOptNames;

    std::vector<std::string> modeOpts;
    modeOpts.push_back("0");
    modeOpts.push_back("1");
    modeOpts.push_back("2");
    modeOpts.push_back("4");
    modeOpts.push_back("8");
    mode.options = modeOpts;

    args.push_back(mode);

    return args;
}

void ModemJS8::writeSetting(std::string setting, std::string value) {
    if (setting == "decode") {
        mDecode.store(value == "on");
    } else if (setting == "js8submode") {
        int next = std::stoi(value);
        if (next == 0 || next == 1 || next == 2 || next == 4 || next == 8) {
            mSubmode.store(next);
        }
    }
}

std::string ModemJS8::readSetting(std::string setting) {
    if (setting == "decode") {
        return mDecode.load() ? "on" : "off";
    } else if (setting == "js8submode") {
        return std::to_string(mSubmode.load());
    }
    return "";
}

void ModemJS8::setTextSink(DemodTextSink *sink) {
    Modem::setTextSink(sink);
    if (sink != nullptr) {
        DemodSinkConfig config;
        config.maxLines = 8;
        config.keepHistory = true;
        config.clearOnRetune = false;
        sink->configure(config);
    }
}
