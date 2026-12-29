// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemJTTY.h"

#include <chrono>
#include <cstdio>

namespace {
const int JTTY_NSPS = 384;
}

ModemJTTY::ModemJTTY()
    : ModemAnalog(), mDecode(true), workerStop(false), lastRate(0), decodeIdle(true), mSinkGen(0) {
    ssbFilt = iirfilt_crcf_create_lowpass(6, 0.25);
    ssbShift = nco_crcf_create(LIQUID_NCO);
    nco_crcf_set_frequency(ssbShift, (float)((2.0 * M_PI) * 0.24));
    c2rFilt = firhilbf_create(5, 90.0);
    slotQueue.set_max_num_items(64);
}

ModemJTTY::~ModemJTTY() {
    workerStop.store(true);
    if (worker.joinable()) {
        worker.join();
    }
    iirfilt_crcf_destroy(ssbFilt);
    nco_crcf_destroy(ssbShift);
    firhilbf_destroy(c2rFilt);
}

ModemBase *ModemJTTY::factory() {
    return new ModemJTTY;
}

std::string ModemJTTY::getName() {
    return "JTTY";
}

int ModemJTTY::checkSampleRate(long long sampleRate, int /* audioSampleRate */) {
    if (sampleRate < 12000) {
        return 12000;
    }
    if (sampleRate % 2 == 0) {
        return (int)sampleRate;
    }
    return (int)(sampleRate + 1);
}

int ModemJTTY::getDefaultSampleRate() {
    return 12000;
}

void ModemJTTY::demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) {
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
    } else {
        decodeIdle = false;
        std::call_once(workerOnce, [this]() { worker = std::thread(&ModemJTTY::decodeWorker, this); });
        auto data = std::make_shared<JttyIntake>();
        data->audio.assign(demodOutputData.begin(), demodOutputData.begin() + bufSize);
        data->rate = (int)kit->sampleRate;
        slotQueue.try_push(data);
    }

    buildAudioOutput(akit, audioOut, true);
}

void ModemJTTY::decodeWorker() {
    std::shared_ptr<JttyIntake> data;
    while (!workerStop.load()) {
        if (!slotQueue.pop(data, 100000)) {
            continue;
        }
        if (data == nullptr) {
            continue;
        }
        if (textSink != nullptr && textSink->generation() != mSinkGen) {
            mSinkGen = textSink->generation();
            slot.reset();
        }
        if (data->rate != lastRate) {
            slot.reset();
            lastRate = data->rate;
        }
        slot.configure(data->rate, JTTY_NSPS);
        slot.pushAudio(data->audio.data(), data->audio.size());
        std::vector<JttyMessage> messages;
        slot.pump(messages);
        if (textSink == nullptr || messages.empty()) {
            continue;
        }
        long long nowSecs =
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
                .count();
        long long daySecs = nowSecs % 86400;
        for (auto &message : messages) {
            char line[192];
            snprintf(line, sizeof(line), message.complete ? "%02d:%02d:%02dZ %s %+.0fdB" : "%02d:%02d:%02dZ %s %+.0fdB (partial)",
                (int)(daySecs / 3600), (int)((daySecs / 60) % 60), (int)(daySecs % 60), message.text.c_str(),
                message.snr);
            textSink->writeLine(line);
            textSink->writeHistory(line);
        }
        textSink->writeHistorySeparator();
    }
}

ModemArgInfoList ModemJTTY::getSettings() {
    ModemArgInfoList args;

    ModemArgInfo decode;
    decode.key = "decode";
    decode.name = "JTTY Decoder";
    decode.value = mDecode.load() ? "on" : "off";
    decode.description = "Decode JTTY messages and show them in the popup and history.";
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

void ModemJTTY::writeSetting(std::string setting, std::string value) {
    if (setting == "decode") {
        mDecode.store(value == "on");
    }
}

std::string ModemJTTY::readSetting(std::string setting) {
    if (setting == "decode") {
        return mDecode.load() ? "on" : "off";
    }
    return "";
}

void ModemJTTY::setTextSink(DemodTextSink *sink) {
    Modem::setTextSink(sink);
    if (sink != nullptr) {
        DemodSinkConfig config;
        config.maxLines = 8;
        config.keepHistory = true;
        config.clearOnRetune = false;
        sink->configure(config);
    }
}
