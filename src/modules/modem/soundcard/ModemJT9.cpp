// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemJT9.h"

#include <chrono>
#include <cstdio>

namespace {
const double SLOT_SECONDS = 60.0;
}

ModemJT9::ModemJT9()
    : ModemAnalog(), mDecode(true), workerStop(false), lastSlot(-1), lastRate(0), decodeIdle(true), mSinkGen(0) {
    ssbFilt = iirfilt_crcf_create_lowpass(6, 0.25);
    ssbShift = nco_crcf_create(LIQUID_NCO);
    nco_crcf_set_frequency(ssbShift, (float)((2.0 * M_PI) * 0.24));
    c2rFilt = firhilbf_create(5, 90.0);
    slotQueue.set_max_num_items(2);
}

ModemJT9::~ModemJT9() {
    workerStop.store(true);
    if (worker.joinable()) {
        worker.join();
    }
    iirfilt_crcf_destroy(ssbFilt);
    nco_crcf_destroy(ssbShift);
    firhilbf_destroy(c2rFilt);
}

ModemBase *ModemJT9::factory() {
    return new ModemJT9;
}

std::string ModemJT9::getName() {
    return "JT9";
}

int ModemJT9::checkSampleRate(long long sampleRate, int /* audioSampleRate */) {
    if (sampleRate < 12000) {
        return 12000;
    }
    if (sampleRate % 2 == 0) {
        return (int)sampleRate;
    }
    return (int)(sampleRate + 1);
}

int ModemJT9::getDefaultSampleRate() {
    return 12000;
}

void ModemJT9::demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) {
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
        if (rate != lastRate) {
            slot.reset();
            slotQueue.flush();
            lastRate = rate;
        }
        slot.configure(rate);
        slot.pushAudio(demodOutputData.data(), bufSize);
        long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        long long slotIdx = nowMs / (long long)(SLOT_SECONDS * 1000.0);
        if (lastSlot >= 0 && slotIdx != lastSlot) {
            auto data = std::make_shared<Jt9SlotData>();
            if (slot.takeSlot(*data)) {
                std::call_once(workerOnce, [this]() { worker = std::thread(&ModemJT9::decodeWorker, this); });
                data->slotUnix = lastSlot * (long long)SLOT_SECONDS;
                slotQueue.try_push(data);
            } else {
                slot.reset();
            }
        }
        lastSlot = slotIdx;
    }

    buildAudioOutput(akit, audioOut, true);
}

void ModemJT9::decodeWorker() {
    std::shared_ptr<Jt9SlotData> data;
    while (!workerStop.load()) {
        if (!slotQueue.pop(data, 100000)) {
            continue;
        }
        if (data == nullptr) {
            continue;
        }
        std::vector<Jt9Message> messages;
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

ModemArgInfoList ModemJT9::getSettings() {
    ModemArgInfoList args;

    ModemArgInfo decode;
    decode.key = "decode";
    decode.name = "JT9 Decoder";
    decode.value = mDecode.load() ? "on" : "off";
    decode.description = "Decode JT9 messages and show them in the popup and history.";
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

    return args;
}

void ModemJT9::writeSetting(std::string setting, std::string value) {
    if (setting == "decode") {
        mDecode.store(value == "on");
    }
}

std::string ModemJT9::readSetting(std::string setting) {
    if (setting == "decode") {
        return mDecode.load() ? "on" : "off";
    }
    return "";
}

void ModemJT9::setTextSink(DemodTextSink *sink) {
    Modem::setTextSink(sink);
    if (sink != nullptr) {
        DemodSinkConfig config;
        config.maxLines = 8;
        config.keepHistory = true;
        config.clearOnRetune = false;
        sink->configure(config);
    }
}
