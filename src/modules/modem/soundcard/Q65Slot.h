// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

extern "C" {
#include <wsjtx/q65slot.h>
#include <wsjtx/resample.h>
}

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct Q65Message {
    std::string text;
    double freqHz = 0.0;
    float snr = 0.0f;
};

struct Q65SlotData {
    std::vector<float> audio;
    long long slotUnix = 0;
};

class Q65Slot {
public:
    Q65Slot();
    ~Q65Slot();

    Q65Slot(const Q65Slot &) = delete;
    Q65Slot &operator=(const Q65Slot &) = delete;

    void configure(int sampleRate, int period, int submode);
    void pushAudio(const float *samples, size_t count);
    bool slotComplete() const;
    size_t samplesAccumulated() const;
    int slotSeconds() const;
    bool takeSlot(Q65SlotData &out);
    void decodeSlot(const Q65SlotData &data, std::vector<Q65Message> &out);
    void reset();

private:
    wsjtx_resample_t *resamp = nullptr;
    wsjtx_q65slot_t *ws = nullptr;
    int rate = 0;
    int period = 0;
    int submode = 0;
    size_t slotSamples = 0;
    bool haveConfig = false;
    std::vector<float> fifo;
    std::vector<float> rsBuf;
    std::vector<int16_t> pcmBuf;
};
