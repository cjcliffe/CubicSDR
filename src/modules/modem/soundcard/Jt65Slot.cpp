// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "Jt65Slot.h"

#include <cstring>

namespace {
const int WSJTX_RATE = 12000;
const size_t SLOT_SAMPLES = (size_t)WSJTX_JT65SLOT_NMAX;
const float PCM_SCALE = 32768.0f;

void trimRight(std::string &text) {
    size_t end = text.find_last_not_of(' ');
    if (end == std::string::npos) {
        text.clear();
    } else {
        text.resize(end + 1);
    }
}

struct DecodeSink {
    std::vector<Jt65Message> *out;
};

void onDecode(void *ctx, float /* sync */, int snr, float /* dt */, int freq, int /* drift */, int /* nflip */,
    float /* width */, const char *decoded, int /* ft */, int /* qual */, int /* nsmo */, int /* nsum */,
    int /* minsync */) {
    auto *sink = (DecodeSink *)ctx;
    Jt65Message message;
    message.text.assign(decoded, strnlen(decoded, 22));
    trimRight(message.text);
    message.freqHz = (double)freq;
    message.snr = (float)snr;
    sink->out->push_back(message);
}
}

Jt65Slot::Jt65Slot() {
}

Jt65Slot::~Jt65Slot() {
    wsjtx_resample_free(resamp);
    wsjtx_jt65slot_free(ws);
}

void Jt65Slot::configure(int sampleRate, int mode65) {
    if (haveConfig && sampleRate == rate && mode65 == submode) {
        return;
    }
    reset();
    wsjtx_resample_free(resamp);
    resamp = nullptr;
    if (sampleRate > 0 && sampleRate != WSJTX_RATE) {
        resamp = wsjtx_resample_alloc(sampleRate, WSJTX_RATE);
    }
    rate = sampleRate;
    submode = mode65;
    haveConfig = true;
}

void Jt65Slot::pushAudio(const float *samples, size_t count) {
    if (!haveConfig || samples == nullptr || count == 0) {
        return;
    }
    if (fifo.size() >= SLOT_SAMPLES) {
        return;
    }
    if (resamp == nullptr) {
        if (rate != WSJTX_RATE) {
            return;
        }
        size_t room = SLOT_SAMPLES - fifo.size();
        if (count > room) {
            count = room;
        }
        fifo.insert(fifo.end(), samples, samples + count);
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
        size_t room = SLOT_SAMPLES - fifo.size();
        size_t take = (size_t)nout > room ? room : (size_t)nout;
        fifo.insert(fifo.end(), rsBuf.data(), rsBuf.data() + take);
        samples += step;
        count -= (size_t)step;
        if (take < (size_t)nout) {
            return;
        }
    }
}

bool Jt65Slot::slotComplete() const {
    return haveConfig && fifo.size() >= SLOT_SAMPLES;
}

size_t Jt65Slot::samplesAccumulated() const {
    return fifo.size();
}

bool Jt65Slot::takeSlot(Jt65SlotData &out) {
    if (!slotComplete()) {
        return false;
    }
    out.audio.resize(SLOT_SAMPLES);
    for (size_t i = 0; i < SLOT_SAMPLES; i++) {
        float v = fifo[i] * PCM_SCALE;
        if (v > 32767.0f) {
            v = 32767.0f;
        } else if (v < -32768.0f) {
            v = -32768.0f;
        }
        out.audio[i] = v;
    }
    out.mode65 = submode;
    fifo.erase(fifo.begin(), fifo.begin() + SLOT_SAMPLES);
    return true;
}

void Jt65Slot::decodeSlot(const Jt65SlotData &data, std::vector<Jt65Message> &out) {
    out.clear();
    if (data.audio.size() < SLOT_SAMPLES) {
        return;
    }
    if (ws == nullptr) {
        ws = wsjtx_jt65slot_alloc();
        if (ws == nullptr) {
            return;
        }
    }
    DecodeSink sink;
    sink.out = &out;
    wsjtx_jt65slot_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.nf1 = 200;
    opts.nf2 = 4000;
    opts.minsync = 1;
    opts.mode65 = data.mode65;
    opts.ntrials = 1000;
    opts.naggressive = 10;
    opts.npass = 1;
    wsjtx_jt65slot_decode(ws, data.audio.data(), (int)SLOT_SAMPLES, &opts, onDecode, &sink);
}

void Jt65Slot::reset() {
    fifo.clear();
    if (resamp != nullptr) {
        wsjtx_resample_reset(resamp);
    }
}
