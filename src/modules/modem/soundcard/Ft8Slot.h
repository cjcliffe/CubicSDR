// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

extern "C" {
#include <wsjtx/ft4slot.h>
#include <wsjtx/ft8slot.h>
#include <wsjtx/resample.h>
}

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct Ft8Message {
    std::string text;
    double freqHz = 0.0;
};

struct Ft8SlotData {
    std::vector<int16_t> pcm;
    long long slotUnix = 0;
    bool ft4 = false;
};

class Ft8Slot {
public:
    Ft8Slot();
    ~Ft8Slot();

    Ft8Slot(const Ft8Slot &) = delete;
    Ft8Slot &operator=(const Ft8Slot &) = delete;

    void configure(int sampleRate, bool ft4);
    void pushAudio(const float *samples, size_t count);
    bool slotComplete() const;
    size_t samplesAccumulated() const;
    bool takeSlot(Ft8SlotData &out);
    void decodeSlot(const Ft8SlotData &data, std::vector<Ft8Message> &out);
    void reset();

private:
    static size_t slotSamples(bool ft4);

    wsjtx_resample_t *resamp = nullptr;
    wsjtx_ft8slot_t *ws8 = nullptr;
    wsjtx_ft4slot_t *ws4 = nullptr;
    int rate = 0;
    bool isFt4 = false;
    bool haveConfig = false;
    std::vector<float> fifo;
    std::vector<float> rsBuf;
};
