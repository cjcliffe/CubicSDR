// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemWSPR.h"
#include "ResampleGuard.h"

#include <chrono>
#include <cstdio>

ModemWSPR::ModemWSPR() : ModemAnalog(), feedShift(nullptr), feedResamp(nullptr), feedRate(0), feedRatio(0), feedValid(false), mDecode(true), workerStop(false), lastSlot(-1), lastRate(0), decodeIdle(true), mSinkGen(0) {
    ssbFilt = iirfilt_crcf_create_lowpass(6, 0.25);
    ssbShift = nco_crcf_create(LIQUID_NCO);
    nco_crcf_set_frequency(ssbShift, (float)((2.0 * M_PI) * 0.24));
    c2rFilt = firhilbf_create(5, 90.0);
    slotQueue.set_max_num_items(2);
}

ModemWSPR::~ModemWSPR() {
    workerStop.store(true);
    if (worker.joinable()) {
        worker.join();
    }
    iirfilt_crcf_destroy(ssbFilt);
    nco_crcf_destroy(ssbShift);
    firhilbf_destroy(c2rFilt);
    if (feedShift != nullptr) {
        nco_crcf_destroy(feedShift);
    }
    if (feedResamp != nullptr) {
        msresamp_crcf_destroy(feedResamp);
    }
}

ModemBase *ModemWSPR::factory() {
    return new ModemWSPR;
}

std::string ModemWSPR::getName() {
    return "WSPR";
}

int ModemWSPR::checkSampleRate(long long sampleRate, int /* audioSampleRate */) {
    if (sampleRate < 4000) {
        return 4000;
    }
    if (sampleRate % 2 == 0) {
        return (int)sampleRate;
    }
    return (int)(sampleRate + 1);
}

int ModemWSPR::getDefaultSampleRate() {
    return 6000;
}

void ModemWSPR::rebuildFeed(int rate) {
    if (feedShift != nullptr) {
        nco_crcf_destroy(feedShift);
        feedShift = nullptr;
    }
    if (feedResamp != nullptr) {
        msresamp_crcf_destroy(feedResamp);
        feedResamp = nullptr;
    }
    feedShift = nco_crcf_create(LIQUID_NCO);
    nco_crcf_set_frequency(feedShift, (float)((2.0 * M_PI) * 1500.0 / (double)rate));
    feedRatio = clampResampleRatio(375.0 / (double)rate);
    feedResamp = msresamp_crcf_create((float)feedRatio, 60.0f);
    double feedSps = feedRatio * (double)rate;
    feedValid = feedSps > 374.0 && feedSps < 376.0;
    feedRate = rate;
}

void ModemWSPR::demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut) {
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
        if (rate > 0) {
            if (rate != feedRate) {
                rebuildFeed(rate);
            }
            if (feedResamp != nullptr && feedValid) {
                if (feedBuf.size() < bufSize) {
                    feedBuf.resize(bufSize);
                }
                size_t want = (size_t)ceil((double)bufSize * feedRatio) + 512;
                if (feedOut.size() < want) {
                    feedOut.resize(want);
                    feedI.resize(want);
                    feedQ.resize(want);
                }
                nco_crcf_mix_block_down(feedShift, input->data.data(), feedBuf.data(), (unsigned int)bufSize);
                unsigned int numWritten = 0;
                msresamp_crcf_execute(feedResamp, feedBuf.data(), (unsigned int)bufSize, feedOut.data(), &numWritten);
                for (unsigned int k = 0; k < numWritten; k++) {
                    feedI[k] = feedOut[k].real;
                    feedQ[k] = feedOut[k].imag;
                }
                slot.pushIQ(feedI.data(), feedQ.data(), numWritten);
            }
        }
        long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        long long slotIdx = nowMs / 120000;
        if (lastSlot >= 0 && slotIdx != lastSlot) {
            WsprSlotData data;
            if (slot.takeSlot(data)) {
                std::call_once(workerOnce, [this]() { worker = std::thread(&ModemWSPR::decodeWorker, this); });
                auto slotData = std::make_shared<WsprSlotData>(std::move(data));
                slotData->slotUnix = lastSlot * 120;
                slotQueue.try_push(slotData);
            } else {
                slot.reset();
            }
        }
        lastSlot = slotIdx;
    }

    buildAudioOutput(akit, audioOut, true);
}

void ModemWSPR::decodeWorker() {
    std::shared_ptr<WsprSlotData> data;
    while (!workerStop.load()) {
        if (!slotQueue.pop(data, 100000)) {
            continue;
        }
        if (data == nullptr) {
            continue;
        }
        std::vector<WsprMessage> messages;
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

ModemArgInfoList ModemWSPR::getSettings() {
    ModemArgInfoList args;

    ModemArgInfo decode;
    decode.key = "decode";
    decode.name = "WSPR Decoder";
    decode.value = mDecode.load() ? "on" : "off";
    decode.description = "Decode WSPR spots and show them in the popup and history.";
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

void ModemWSPR::writeSetting(std::string setting, std::string value) {
    if (setting == "decode") {
        mDecode.store(value == "on");
    }
}

std::string ModemWSPR::readSetting(std::string setting) {
    if (setting == "decode") {
        return mDecode.load() ? "on" : "off";
    }
    return "";
}

void ModemWSPR::setTextSink(DemodTextSink *sink) {
    Modem::setTextSink(sink);
    if (sink != nullptr) {
        DemodSinkConfig config;
        config.maxLines = 8;
        config.keepHistory = true;
        config.clearOnRetune = false;
        sink->configure(config);
    }
}
