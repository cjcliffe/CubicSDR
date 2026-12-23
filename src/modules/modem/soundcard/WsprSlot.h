// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <wsprd/wsprd.h>

#include <string>
#include <vector>

struct WsprMessage {
    std::string text;
    double freqHz = 0.0;
    float snr = 0.0f;
};

struct WsprSlotData {
    std::vector<float> idat;
    std::vector<float> qdat;
    long long slotUnix = 0;
};

class WsprSlot {
public:
    WsprSlot();
    ~WsprSlot();

    WsprSlot(const WsprSlot &) = delete;
    WsprSlot &operator=(const WsprSlot &) = delete;

    void pushIQ(const float *i, const float *q, size_t count);
    bool slotComplete() const;
    size_t samplesAccumulated() const;
    bool takeSlot(WsprSlotData &out);
    void decodeSlot(WsprSlotData &data, std::vector<WsprMessage> &out);
    void reset();

private:
    std::vector<float> fifoI;
    std::vector<float> fifoQ;
    std::vector<char> hashtab;
    std::vector<char> loctab;
};
