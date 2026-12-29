// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

extern "C" {
#include <wsjtx/jt9slot.h>
#include <wsjtx/resample.h>
}

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct Jt9Message {
    std::string text;
    double freqHz = 0.0;
    float snr = 0.0f;
};

struct Jt9SlotData {
    std::vector<float> audio;
    long long slotUnix = 0;
};

class Jt9Slot {
public:
    Jt9Slot();
    ~Jt9Slot();

    Jt9Slot(const Jt9Slot &) = delete;
    Jt9Slot &operator=(const Jt9Slot &) = delete;

    void configure(int sampleRate);
    void pushAudio(const float *samples, size_t count);
    bool slotComplete() const;
    size_t samplesAccumulated() const;
    bool takeSlot(Jt9SlotData &out);
    void decodeSlot(const Jt9SlotData &data, std::vector<Jt9Message> &out);
    void reset();

private:
    wsjtx_resample_t *resamp = nullptr;
    wsjtx_jt9slot_t *ws = nullptr;
    int rate = 0;
    bool haveConfig = false;
    std::vector<float> fifo;
    std::vector<float> rsBuf;
    std::vector<int16_t> pcmBuf;
};
