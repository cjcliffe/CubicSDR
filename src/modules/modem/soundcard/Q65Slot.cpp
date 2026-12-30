// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "Q65Slot.h"

#include <cstring>

namespace {
const int WSJTX_RATE = 12000;
const float PCM_SCALE = 32768.0f;

bool validPeriod(int period) {
    return period == 15 || period == 30 || period == 60 || period == 120 || period == 300;
}

void trimRight(std::string &text) {
    size_t end = text.find_last_not_of(' ');
    if (end == std::string::npos) {
        text.clear();
    } else {
        text.resize(end + 1);
    }
}

struct DecodeSink {
    std::vector<Q65Message> *out;
};

void onDecode(void *ctx, int /* nutc */, float /* snr1 */, int nsnr, float /* dt */, float freq, float /* snr2 */,
    const char decoded[WSJTX_Q65DECODE_MSG + 1], int /* idec */, int /* nused */, int /* ntrperiod */) {
    auto *sink = (DecodeSink *)ctx;
    Q65Message message;
    message.text.assign(decoded, strnlen(decoded, WSJTX_Q65DECODE_MSG));
    trimRight(message.text);
    message.freqHz = (double)freq;
    message.snr = (float)nsnr;
    sink->out->push_back(message);
}
}

Q65Slot::Q65Slot() {
}

Q65Slot::~Q65Slot() {
    wsjtx_resample_free(resamp);
    wsjtx_q65slot_free(ws);
}

void Q65Slot::configure(int sampleRate, int periodSecs, int submodeId) {
    if (sampleRate <= 0 || !validPeriod(periodSecs) || submodeId < 0 || submodeId > 4) {
        return;
    }
    if (haveConfig && sampleRate == rate && periodSecs == period && submodeId == submode) {
        return;
    }
    reset();
    wsjtx_resample_free(resamp);
    resamp = nullptr;
    if (sampleRate != WSJTX_RATE) {
        resamp = wsjtx_resample_alloc(sampleRate, WSJTX_RATE);
    }
    rate = sampleRate;
    period = periodSecs;
    submode = submodeId;
    slotSamples = (size_t)periodSecs * WSJTX_RATE;
    haveConfig = true;
}

void Q65Slot::pushAudio(const float *samples, size_t count) {
    if (!haveConfig || samples == nullptr || count == 0) {
        return;
    }
    if (fifo.size() >= slotSamples) {
        return;
    }
    if (resamp == nullptr) {
        if (rate != WSJTX_RATE) {
            return;
        }
        size_t room = slotSamples - fifo.size();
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
        size_t room = slotSamples - fifo.size();
        size_t take = (size_t)nout > room ? room : (size_t)nout;
        fifo.insert(fifo.end(), rsBuf.data(), rsBuf.data() + take);
        samples += step;
        count -= (size_t)step;
        if (take < (size_t)nout) {
            return;
        }
    }
}

bool Q65Slot::slotComplete() const {
    return haveConfig && slotSamples > 0 && fifo.size() >= slotSamples;
}

size_t Q65Slot::samplesAccumulated() const {
    return fifo.size();
}

int Q65Slot::slotSeconds() const {
    return period;
}

bool Q65Slot::takeSlot(Q65SlotData &out) {
    if (!slotComplete()) {
        return false;
    }
    out.audio.resize(slotSamples);
    for (size_t i = 0; i < slotSamples; i++) {
        float v = fifo[i] * PCM_SCALE;
        if (v > 32767.0f) {
            v = 32767.0f;
        } else if (v < -32768.0f) {
            v = -32768.0f;
        }
        out.audio[i] = v;
    }
    fifo.erase(fifo.begin(), fifo.begin() + slotSamples);
    return true;
}

void Q65Slot::decodeSlot(const Q65SlotData &data, std::vector<Q65Message> &out) {
    out.clear();
    if (!haveConfig || data.audio.size() < slotSamples) {
        return;
    }
    if (ws == nullptr) {
        ws = wsjtx_q65slot_alloc();
        if (ws == nullptr) {
            return;
        }
    }
    DecodeSink sink;
    sink.out = &out;
    wsjtx_q65slot_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.ntrperiod = period;
    opts.nsubmode = submode;
    opts.nfqso = 1500;
    opts.ntol = 100;
    opts.ndepth = 1;
    opts.nfa = 200;
    opts.nfb = 4000;
    pcmBuf.resize(slotSamples);
    for (size_t i = 0; i < slotSamples; i++) {
        float v = data.audio[i];
        long q = (long)(v + (v >= 0.0f ? 0.5f : -0.5f));
        if (q > 32767) {
            q = 32767;
        } else if (q < -32768) {
            q = -32768;
        }
        pcmBuf[i] = (int16_t)q;
    }
    wsjtx_q65slot_decode(ws, pcmBuf.data(), (int)slotSamples, &opts, onDecode, nullptr, &sink);
}

void Q65Slot::reset() {
    fifo.clear();
    if (resamp != nullptr) {
        wsjtx_resample_reset(resamp);
    }
}
