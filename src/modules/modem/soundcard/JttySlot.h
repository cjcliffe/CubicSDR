// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

extern "C" {
#include <wsjtx/jttyrx.h>
#include <wsjtx/resample.h>
}

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct JttyMessage {
    std::string text;
    double freqHz = 0.0;
    float snr = 0.0f;
    bool complete = false;
};

struct JttyIntake {
    std::vector<float> audio;
    int rate = 0;
};

class JttySlot {
public:
    JttySlot();
    ~JttySlot();

    JttySlot(const JttySlot &) = delete;
    JttySlot &operator=(const JttySlot &) = delete;

    void configure(int sampleRate, int nsps);
    void pushAudio(const float *samples, size_t count);
    void pump(std::vector<JttyMessage> &out);
    void reset();
    size_t samplesBuffered() const;

private:
    wsjtx_resample_t *resamp = nullptr;
    wsjtx_jttyrx_t *rx = nullptr;
    int rate = 0;
    int speed = 384;
    bool haveConfig = false;
    std::vector<int16_t> fifo;
    long long fifoBase = 1;
    std::vector<float> rsBuf;
};
