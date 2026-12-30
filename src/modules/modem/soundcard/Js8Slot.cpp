// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "Js8Slot.h"

#include <cstring>

namespace {
const int WSJTX_RATE = 12000;
const float PCM_SCALE = 32768.0f;

int chunkForSubmode(int submode) {
    switch (submode) {
    case 0:
        return 15;
    case 1:
        return 10;
    case 2:
        return 6;
    case 4:
        return 30;
    case 8:
        return 4;
    default:
        return 0;
    }
}

void trimRight(std::string &text) {
    size_t end = text.find_last_not_of(' ');
    if (end == std::string::npos) {
        text.clear();
    } else {
        text.resize(end + 1);
    }
}

void appendUtf8(std::string &out, unsigned long cp) {
    if (cp < 0x80) {
        out += (char)cp;
    } else if (cp < 0x800) {
        out += (char)(0xc0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3f));
    } else {
        out += (char)(0xe0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
}

std::string frameText(const char *frame, int i3) {
    wsjtx_js8msg_decoded_t info;
    uint16_t units[WSJTX_JS8MSG_MESSAGE_MAX];
    std::string raw(frame, 12);
    trimRight(raw);
    if (i3 < 0 || i3 > 7) {
        return raw;
    }
    int n = wsjtx_js8msg_decode(frame, i3, &info, units, WSJTX_JS8MSG_MESSAGE_MAX);
    if (n <= 0) {
        return raw;
    }
    std::string text;
    for (int i = 0; i < n; i++) {
        unsigned long u = units[i];
        if (u >= 0xd800 && u <= 0xdbff) {
            if (i + 1 < n && units[i + 1] >= 0xdc00 && units[i + 1] <= 0xdfff) {
                unsigned long full = 0x10000 + ((u - 0xd800) << 10) + (units[i + 1] - 0xdc00);
                text += (char)(0xf0 | (full >> 18));
                text += (char)(0x80 | ((full >> 12) & 0x3f));
                text += (char)(0x80 | ((full >> 6) & 0x3f));
                text += (char)(0x80 | (full & 0x3f));
                i++;
            } else {
                text += '?';
            }
        } else if (u >= 0xdc00 && u <= 0xdfff) {
            text += '?';
        } else {
            appendUtf8(text, u);
        }
    }
    trimRight(text);
    if (text.empty()) {
        return raw;
    }
    return text;
}

struct DecodeSink {
    std::vector<Js8Message> *out;
};

void onDecode(void *ctx, int nsnr, float /* xdt */, float f1, const char msg[38], int /* nap */, float /* qual */) {
    auto *sink = (DecodeSink *)ctx;
    char frame[13];
    memcpy(frame, msg, 12);
    frame[12] = '\0';
    int i3 = -1;
    if (msg[21] >= '0' && msg[21] <= '7') {
        i3 = msg[21] - '0';
    }
    Js8Message message;
    message.text = frameText(frame, i3);
    message.freqHz = (double)f1;
    message.snr = (float)nsnr;
    sink->out->push_back(message);
}
}

Js8Slot::Js8Slot() {
}

Js8Slot::~Js8Slot() {
    wsjtx_resample_free(resamp);
    wsjtx_js8slot_free(ws);
}

void Js8Slot::configure(int sampleRate, int submodeId) {
    wsjtx_js8sub_t sub;
    int chunk = chunkForSubmode(submodeId);
    if (sampleRate <= 0 || chunk <= 0 || !wsjtx_js8_submode(submodeId, &sub)) {
        return;
    }
    if (haveConfig && sampleRate == rate && submodeId == submode) {
        return;
    }
    reset();
    wsjtx_resample_free(resamp);
    resamp = nullptr;
    if (sampleRate != WSJTX_RATE) {
        resamp = wsjtx_resample_alloc(sampleRate, WSJTX_RATE);
    }
    rate = sampleRate;
    submode = submodeId;
    chunkSecs = chunk;
    slotSamples = (size_t)sub.ntxdur * WSJTX_RATE;
    haveConfig = true;
}

void Js8Slot::pushAudio(const float *samples, size_t count) {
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

bool Js8Slot::slotComplete() const {
    return haveConfig && slotSamples > 0 && fifo.size() >= slotSamples;
}

size_t Js8Slot::samplesAccumulated() const {
    return fifo.size();
}

int Js8Slot::slotSeconds() const {
    return chunkSecs;
}

bool Js8Slot::takeSlot(Js8SlotData &out) {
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

void Js8Slot::decodeSlot(const Js8SlotData &data, std::vector<Js8Message> &out) {
    out.clear();
    if (!haveConfig || data.audio.size() < slotSamples) {
        return;
    }
    if (ws == nullptr) {
        ws = wsjtx_js8slot_alloc();
        if (ws == nullptr) {
            return;
        }
    }
    if (setupSubmode != submode) {
        if (!wsjtx_js8slot_setup(ws, submode)) {
            return;
        }
        setupSubmode = submode;
    }
    DecodeSink sink;
    sink.out = &out;
    wsjtx_js8slot_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.nsubmode = submode;
    opts.nfqso = 1500;
    opts.ndepth = 3;
    opts.nfa = 200;
    opts.nfb = 3000;
    opts.nagain = 0;
    opts.napwid = 500;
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
    wsjtx_js8slot_decode(ws, pcmBuf.data(), &opts, onDecode, nullptr, &sink);
}

void Js8Slot::reset() {
    fifo.clear();
    if (resamp != nullptr) {
        wsjtx_resample_reset(resamp);
    }
}
