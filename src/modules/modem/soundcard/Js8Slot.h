// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

extern "C" {
#include <wsjtx/js8code.h>
#include <wsjtx/js8msg.h>
#include <wsjtx/js8slot.h>
#include <wsjtx/resample.h>
}

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct Js8Message {
    std::string text;
    double freqHz = 0.0;
    float snr = 0.0f;
};

struct Js8SlotData {
    std::vector<float> audio;
    long long slotUnix = 0;
};

class Js8Slot {
public:
    Js8Slot();
    ~Js8Slot();

    Js8Slot(const Js8Slot &) = delete;
    Js8Slot &operator=(const Js8Slot &) = delete;

    void configure(int sampleRate, int submode);
    void pushAudio(const float *samples, size_t count);
    bool slotComplete() const;
    size_t samplesAccumulated() const;
    int slotSeconds() const;
    bool takeSlot(Js8SlotData &out);
    void decodeSlot(const Js8SlotData &data, std::vector<Js8Message> &out);
    void reset();

private:
    wsjtx_resample_t *resamp = nullptr;
    wsjtx_js8slot_t *ws = nullptr;
    int rate = 0;
    int submode = -1;
    int setupSubmode = -1;
    int chunkSecs = 0;
    size_t slotSamples = 0;
    bool haveConfig = false;
    std::vector<float> fifo;
    std::vector<float> rsBuf;
    std::vector<int16_t> pcmBuf;
};
