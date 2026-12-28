// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "Ft8Slot.h"

#include <cstring>

namespace {
const int WSJTX_RATE = 12000;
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
    std::vector<Ft8Message> *out;
};

void pushDecode(DecodeSink *sink, float f1, const char *msg) {
    Ft8Message decoded;
    decoded.text.assign(msg, strnlen(msg, 37));
    trimRight(decoded.text);
    decoded.freqHz = (double)f1;
    sink->out->push_back(decoded);
}

void onDecode8(void *ctx, float /* sync */, int /* nsnr */, float /* xdt */, float f1, const char msg[38], int /* nap */,
    float /* qual */) {
    pushDecode((DecodeSink *)ctx, f1, msg);
}

void onDecode4(void *ctx, float /* sync */, int /* nsnr */, float /* xdt */, float f1, const char msg37[38], int /* nap */,
    float /* qual */) {
    pushDecode((DecodeSink *)ctx, f1, msg37);
}
}

Ft8Slot::Ft8Slot() {
}

Ft8Slot::~Ft8Slot() {
    wsjtx_resample_free(resamp);
    wsjtx_ft8slot_free(ws8);
    wsjtx_ft4slot_free(ws4);
}

size_t Ft8Slot::slotSamples(bool ft4) {
    return ft4 ? (size_t)WSJTX_FT4SLOT_NMAX : (size_t)WSJTX_FT8SLOT_NMAX;
}

void Ft8Slot::configure(int sampleRate, bool ft4) {
    if (haveConfig && sampleRate == rate && ft4 == isFt4) {
        return;
    }
    reset();
    wsjtx_resample_free(resamp);
    resamp = nullptr;
    if (sampleRate > 0 && sampleRate != WSJTX_RATE) {
        resamp = wsjtx_resample_alloc(sampleRate, WSJTX_RATE);
    }
    rate = sampleRate;
    isFt4 = ft4;
    haveConfig = true;
}

void Ft8Slot::pushAudio(const float *samples, size_t count) {
    if (!haveConfig || samples == nullptr || count == 0) {
        return;
    }
    size_t want = slotSamples(isFt4);
    if (fifo.size() >= want) {
        return;
    }
    if (resamp == nullptr) {
        if (rate != WSJTX_RATE) {
            return;
        }
        size_t room = want - fifo.size();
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
        size_t room = want - fifo.size();
        size_t take = (size_t)nout > room ? room : (size_t)nout;
        fifo.insert(fifo.end(), rsBuf.data(), rsBuf.data() + take);
        samples += step;
        count -= (size_t)step;
        if (take < (size_t)nout) {
            return;
        }
    }
}

bool Ft8Slot::slotComplete() const {
    return haveConfig && fifo.size() >= slotSamples(isFt4);
}

size_t Ft8Slot::samplesAccumulated() const {
    return fifo.size();
}

bool Ft8Slot::takeSlot(Ft8SlotData &out) {
    if (!slotComplete()) {
        return false;
    }
    size_t want = slotSamples(isFt4);
    out.pcm.resize(want);
    for (size_t i = 0; i < want; i++) {
        float v = fifo[i] * PCM_SCALE;
        if (v > 32767.0f) {
            v = 32767.0f;
        } else if (v < -32768.0f) {
            v = -32768.0f;
        }
        out.pcm[i] = (int16_t)(v > 0.0f ? v + 0.5f : v - 0.5f);
    }
    out.ft4 = isFt4;
    fifo.erase(fifo.begin(), fifo.begin() + want);
    return true;
}

void Ft8Slot::decodeSlot(const Ft8SlotData &data, std::vector<Ft8Message> &out) {
    out.clear();
    DecodeSink sink;
    sink.out = &out;
    if (data.ft4) {
        if (data.pcm.size() < (size_t)WSJTX_FT4SLOT_NMAX) {
            return;
        }
        if (ws4 == nullptr) {
            ws4 = wsjtx_ft4slot_alloc();
            if (ws4 == nullptr) {
                return;
            }
        }
        wsjtx_ft4slot_opts_t opts;
        memset(&opts, 0, sizeof(opts));
        opts.nfqso = 1500;
        opts.nfa = 200;
        opts.nfb = 4000;
        opts.ndepth = 3;
        wsjtx_ft4slot_decode(ws4, data.pcm.data(), &opts, onDecode4, nullptr, &sink);
    } else {
        if (data.pcm.size() < (size_t)WSJTX_FT8SLOT_NMAX) {
            return;
        }
        if (ws8 == nullptr) {
            ws8 = wsjtx_ft8slot_alloc();
            if (ws8 == nullptr) {
                return;
            }
        }
        wsjtx_ft8slot_opts_t opts;
        memset(&opts, 0, sizeof(opts));
        opts.nfqso = 1500;
        opts.nfa = 200;
        opts.nfb = 3000;
        opts.ndepth = 3;
        opts.napwid = 20;
        wsjtx_ft8slot_decode(ws8, data.pcm.data(), &opts, onDecode8, nullptr, &sink);
    }
}

void Ft8Slot::reset() {
    fifo.clear();
    if (resamp != nullptr) {
        wsjtx_resample_reset(resamp);
    }
}
