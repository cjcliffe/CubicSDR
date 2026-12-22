// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemFT8.h"

#include <chrono>
#include <cstdio>

ModemFT8::ModemFT8() : ModemAnalog(), mDecode(true), mMode(0), workerStop(false), lastSlot(-1), lastRate(0), lastFt4(false), decodeIdle(true), mSinkGen(0) {
    ssbFilt = iirfilt_crcf_create_lowpass(6, 0.25);
    ssbShift = nco_crcf_create(LIQUID_NCO);
    nco_crcf_set_frequency(ssbShift, (float)((2.0 * M_PI) * 0.24));
    c2rFilt = firhilbf_create(5, 90.0);
    slotQueue.set_max_num_items(2);
}

ModemFT8::~ModemFT8() {
    workerStop.store(true);
    if (worker.joinable()) {
        worker.join();
    }
    iirfilt_crcf_destroy(ssbFilt);
    nco_crcf_destroy(ssbShift);
    firhilbf_destroy(c2rFilt);
}

ModemBase *ModemFT8::factory() {
    return new ModemFT8;
}

std::string ModemFT8::getName() {
    return "FT8";
}

int ModemFT8::checkSampleRate(long long sampleRate, int /* audioSampleRate */) {
    if (sampleRate < 12000) {
        return 12000;
    }
    if (sampleRate % 2 == 0) {
        return (int)sampleRate;
    }
    return (int)(sampleRate + 1);
}

int ModemFT8::getDefaultSampleRate() {
    return 12000;
}

void ModemFT8::demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) {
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
        bool ft4 = mMode.load() == 1;
        int rate = (int)kit->sampleRate;
        if (rate != lastRate || ft4 != lastFt4) {
            slot.reset();
            slotQueue.flush();
            lastRate = rate;
            lastFt4 = ft4;
        }
        slot.configure(rate, ft4);
        slot.pushAudio(demodOutputData.data(), bufSize);
        double slotLen = ft4 ? 7.5 : 15.0;
        long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        long long slotIdx = nowMs / (long long)(slotLen * 1000.0);
        if (lastSlot >= 0 && slotIdx != lastSlot) {
            Ft8Waterfall wf;
            if (slot.takeWaterfall(wf)) {
                std::call_once(workerOnce, [this]() { worker = std::thread(&ModemFT8::decodeWorker, this); });
                auto data = std::make_shared<Ft8SlotData>();
                data->wf = std::move(wf);
                data->slotUnix = lastSlot * (long long)slotLen;
                slotQueue.try_push(data);
            } else {
                slot.reset();
            }
        }
        lastSlot = slotIdx;
    }

    buildAudioOutput(akit, audioOut, true);
}

void ModemFT8::decodeWorker() {
    std::shared_ptr<Ft8SlotData> data;
    while (!workerStop.load()) {
        if (!slotQueue.pop(data, 100000)) {
            continue;
        }
        if (data == nullptr) {
            continue;
        }
        std::vector<Ft8Message> messages;
        slot.decodeWaterfall(&data->wf.wf, messages);
        if (textSink == nullptr || messages.empty()) {
            continue;
        }
        long long daySecs = data->slotUnix % 86400;
        for (auto &message : messages) {
            char line[128];
            snprintf(line, sizeof(line), "%02d:%02d:%02dZ %s", (int)(daySecs / 3600), (int)((daySecs / 60) % 60),
                (int)(daySecs % 60), message.text.c_str());
            textSink->writeLine(line);
            textSink->writeHistory(line);
        }
        textSink->writeHistorySeparator();
    }
}

ModemArgInfoList ModemFT8::getSettings() {
    ModemArgInfoList args;

    ModemArgInfo decode;
    decode.key = "decode";
    decode.name = "FT8 Decoder";
    decode.value = mDecode.load() ? "on" : "off";
    decode.description = "Decode FT8/FT4 messages and show them in the popup and history.";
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
    mode.key = "ftmode";
    mode.name = "Mode";
    mode.value = std::to_string(mMode.load());
    mode.description = "Weak-signal mode to decode.";
    mode.type = ModemArgInfo::Type::STRING;

    std::vector<std::string> modeOptNames;
    modeOptNames.push_back("FT8");
    modeOptNames.push_back("FT4");
    mode.optionNames = modeOptNames;

    std::vector<std::string> modeOpts;
    modeOpts.push_back("0");
    modeOpts.push_back("1");
    mode.options = modeOpts;

    args.push_back(mode);

    return args;
}

void ModemFT8::writeSetting(std::string setting, std::string value) {
    if (setting == "decode") {
        mDecode.store(value == "on");
    } else if (setting == "ftmode") {
        int next = std::stoi(value);
        if (next == 0 || next == 1) {
            mMode.store(next);
        }
    }
}

std::string ModemFT8::readSetting(std::string setting) {
    if (setting == "decode") {
        return mDecode.load() ? "on" : "off";
    } else if (setting == "ftmode") {
        return std::to_string(mMode.load());
    }
    return "";
}

void ModemFT8::setTextSink(DemodTextSink *sink) {
    Modem::setTextSink(sink);
    if (sink != nullptr) {
        DemodSinkConfig config;
        config.maxLines = 8;
        config.keepHistory = true;
        config.clearOnRetune = false;
        sink->configure(config);
    }
}
