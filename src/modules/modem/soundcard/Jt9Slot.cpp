// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "Jt9Slot.h"

#include <cstring>

namespace {
const int WSJTX_RATE = 12000;
const size_t SLOT_SAMPLES = 624000;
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
    std::vector<Jt9Message> *out;
};

void onDecode(void *ctx, float /* sync */, int snr, float /* dt */, float freq, int /* drift */,
    const char decoded[23]) {
    auto *sink = (DecodeSink *)ctx;
    Jt9Message message;
    message.text.assign(decoded, strnlen(decoded, 22));
    trimRight(message.text);
    message.freqHz = (double)freq;
    message.snr = (float)snr;
    sink->out->push_back(message);
}
}

Jt9Slot::Jt9Slot() {
}

Jt9Slot::~Jt9Slot() {
    wsjtx_resample_free(resamp);
    wsjtx_jt9slot_free(ws);
}

void Jt9Slot::configure(int sampleRate) {
    if (haveConfig && sampleRate == rate) {
        return;
    }
    reset();
    wsjtx_resample_free(resamp);
    resamp = nullptr;
    if (sampleRate > 0 && sampleRate != WSJTX_RATE) {
        resamp = wsjtx_resample_alloc(sampleRate, WSJTX_RATE);
    }
    rate = sampleRate;
    haveConfig = true;
}

void Jt9Slot::pushAudio(const float *samples, size_t count) {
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

bool Jt9Slot::slotComplete() const {
    return haveConfig && fifo.size() >= SLOT_SAMPLES;
}

size_t Jt9Slot::samplesAccumulated() const {
    return fifo.size();
}

bool Jt9Slot::takeSlot(Jt9SlotData &out) {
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
    fifo.erase(fifo.begin(), fifo.begin() + SLOT_SAMPLES);
    return true;
}

void Jt9Slot::decodeSlot(const Jt9SlotData &data, std::vector<Jt9Message> &out) {
    out.clear();
    if (data.audio.size() < SLOT_SAMPLES) {
        return;
    }
    if (ws == nullptr) {
        ws = wsjtx_jt9slot_alloc();
        if (ws == nullptr) {
            return;
        }
    }
    DecodeSink sink;
    sink.out = &out;
    wsjtx_jt9slot_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.nfqso = 1500;
    opts.ntol = 20;
    opts.nfa = 200;
    opts.nfsplit = 2700;
    opts.nfb = 4000;
    opts.ndepth = 1;
    opts.nmode = 9;
    opts.nagain = 0;
    opts.nsubmode = 0;
    pcmBuf.resize(SLOT_SAMPLES);
    for (size_t i = 0; i < SLOT_SAMPLES; i++) {
        float v = data.audio[i];
        long q = (long)(v + (v >= 0.0f ? 0.5f : -0.5f));
        if (q > 32767) {
            q = 32767;
        } else if (q < -32768) {
            q = -32768;
        }
        pcmBuf[i] = (int16_t)q;
    }
    wsjtx_jt9slot_decode(ws, pcmBuf.data(), (int)SLOT_SAMPLES, &opts, onDecode, &sink);
}

void Jt9Slot::reset() {
    fifo.clear();
    if (resamp != nullptr) {
        wsjtx_resample_reset(resamp);
    }
}
