// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "JttySlot.h"

extern "C" {
#include <wsjtx/jttyslot.h>
}

#include <cstdint>
#include <cstring>

namespace {
const int WSJTX_RATE = 12000;
const float PCM_SCALE = 32768.0f;
const int TAKE_CAP = 32;

void trimRight(std::string &text) {
    size_t end = text.find_last_not_of(' ');
    if (end == std::string::npos) {
        text.clear();
    } else {
        text.resize(end + 1);
    }
}
}

JttySlot::JttySlot() {
}

JttySlot::~JttySlot() {
    wsjtx_resample_free(resamp);
    wsjtx_jttyrx_free(rx);
}

void JttySlot::configure(int sampleRate, int nsps) {
    if (nsps != 240 && nsps != 320 && nsps != 384 && nsps != 480) {
        nsps = 384;
    }
    if (haveConfig && sampleRate == rate && nsps == speed) {
        return;
    }
    reset();
    wsjtx_resample_free(resamp);
    resamp = nullptr;
    if (sampleRate > 0 && sampleRate != WSJTX_RATE) {
        resamp = wsjtx_resample_alloc(sampleRate, WSJTX_RATE);
    }
    rate = sampleRate;
    speed = nsps;
    haveConfig = true;
    if (rx == nullptr) {
        rx = wsjtx_jttyrx_alloc();
    }
    if (rx != nullptr) {
        wsjtx_jttyrx_begin(rx, 1, 1, speed);
    }
}

void JttySlot::pushAudio(const float *samples, size_t count) {
    if (!haveConfig || samples == nullptr || count == 0) {
        return;
    }
    if (resamp == nullptr) {
        if (rate != WSJTX_RATE) {
            return;
        }
        for (size_t i = 0; i < count; i++) {
            float v = samples[i] * PCM_SCALE;
            long q = (long)(v + (v >= 0.0f ? 0.5f : -0.5f));
            if (q > 32767) {
                q = 32767;
            } else if (q < -32768) {
                q = -32768;
            }
            fifo.push_back((int16_t)q);
        }
        return;
    }
    while (count > 0) {
        int step = count > 32768 ? 32768 : (int)count;
        int maxout = wsjtx_resample_max_out(resamp, step);
        if ((size_t)maxout > rsBuf.size()) {
            rsBuf.resize((size_t)maxout);
        }
        int nout = wsjtx_resample_process(resamp, samples, step, rsBuf.data(), maxout);
        if (nout <= 0) {
            return;
        }
        for (int i = 0; i < nout; i++) {
            float v = rsBuf[i] * PCM_SCALE;
            long q = (long)(v + (v >= 0.0f ? 0.5f : -0.5f));
            if (q > 32767) {
                q = 32767;
            } else if (q < -32768) {
                q = -32768;
            }
            fifo.push_back((int16_t)q);
        }
        samples += step;
        count -= (size_t)step;
    }
}

void JttySlot::pump(std::vector<JttyMessage> &out) {
    out.clear();
    if (!haveConfig || rx == nullptr || fifo.empty()) {
        return;
    }
    long long required = wsjtx_jttyrx_next_required(rx);
    if (required > fifoBase) {
        size_t drop = (size_t)(required - fifoBase);
        if (drop > fifo.size()) {
            drop = fifo.size();
        }
        fifo.erase(fifo.begin(), fifo.begin() + drop);
        fifoBase += (long long)drop;
    }
    if (fifo.empty()) {
        return;
    }
    int count = (int)fifo.size();
    wsjtx_jttyrx_process(rx, fifo.data(), count, fifoBase, fifoBase + count - 1, 1000000, 200, 2800, 1500.0f,
        100.0f);
    required = wsjtx_jttyrx_next_required(rx);
    if (required > fifoBase) {
        size_t drop = (size_t)(required - fifoBase);
        if (drop > fifo.size()) {
            drop = fifo.size();
        }
        fifo.erase(fifo.begin(), fifo.begin() + drop);
        fifoBase += (long long)drop;
    }
    char text[TAKE_CAP * 80];
    long long ids[TAKE_CAP];
    float freqs[TAKE_CAP];
    double starts[TAKE_CAP];
    double latest[TAKE_CAP];
    int terminals[TAKE_CAP];
    int snrs[TAKE_CAP];
    int got = 0;
    do {
        got = wsjtx_jttyrx_take(rx, TAKE_CAP, text, ids, freqs, starts, latest, terminals, snrs);
        for (int i = 0; i < got; i++) {
            if (terminals[i] == WSJTX_JTTYSLOT_GROWING) {
                continue;
            }
            JttyMessage message;
            message.text.assign(text + i * 80, 80);
            trimRight(message.text);
            message.freqHz = (double)freqs[i];
            message.snr = (float)snrs[i];
            message.complete = terminals[i] == WSJTX_JTTYSLOT_COMPLETE;
            out.push_back(message);
        }
    } while (got == TAKE_CAP);
}

void JttySlot::reset() {
    fifo.clear();
    fifoBase = 1;
    if (resamp != nullptr) {
        wsjtx_resample_reset(resamp);
    }
    if (rx != nullptr) {
        wsjtx_jttyrx_end(rx, WSJTX_JTTYSLOT_RECEPTION_ENDED);
        wsjtx_jttyrx_begin(rx, 1, 1, speed);
    }
}

size_t JttySlot::samplesBuffered() const {
    return fifo.size();
}
