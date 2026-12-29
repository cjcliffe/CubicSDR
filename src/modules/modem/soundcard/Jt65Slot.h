// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

extern "C" {
#include <wsjtx/jt65slot.h>
#include <wsjtx/resample.h>
}

#include <cstddef>
#include <string>
#include <vector>

struct Jt65Message {
    std::string text;
    double freqHz = 0.0;
    float snr = 0.0f;
};

struct Jt65SlotData {
    std::vector<float> audio;
    long long slotUnix = 0;
    int mode65 = 1;
};

class Jt65Slot {
public:
    Jt65Slot();
    ~Jt65Slot();

    Jt65Slot(const Jt65Slot &) = delete;
    Jt65Slot &operator=(const Jt65Slot &) = delete;

    void configure(int sampleRate, int mode65);
    void pushAudio(const float *samples, size_t count);
    bool slotComplete() const;
    size_t samplesAccumulated() const;
    bool takeSlot(Jt65SlotData &out);
    void decodeSlot(const Jt65SlotData &data, std::vector<Jt65Message> &out);
    void reset();

private:
    wsjtx_resample_t *resamp = nullptr;
    wsjtx_jt65slot_t *ws = nullptr;
    int rate = 0;
    int submode = 1;
    bool haveConfig = false;
    std::vector<float> fifo;
    std::vector<float> rsBuf;
};
