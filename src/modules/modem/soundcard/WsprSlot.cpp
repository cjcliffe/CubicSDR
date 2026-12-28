// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "WsprSlot.h"

#include <cstring>

namespace {
const int WSPR_SLOT_SECONDS = 120;
const int WSPR_SLOT_RATE = 375;
const int WSPR_SLOT_SAMPLES = WSPR_SLOT_SECONDS * WSPR_SLOT_RATE;

struct DecodeSink {
    std::vector<WsprMessage> *out;
};

void onDecode(void *ctx, float /* sync */, float snr, float /* dt */, double freq, const char *message, float /* drift */,
    int /* ipass */, int /* blocksize */, int /* jitter */, int /* decodetype */, int /* nhardmin */, unsigned int /* cycles */,
    unsigned int /* metric */) {
    auto *sink = (DecodeSink *)ctx;
    WsprMessage decoded;
    decoded.text = message;
    decoded.freqHz = freq * 1e6;
    decoded.snr = snr;
    sink->out->push_back(decoded);
}
}

WsprSlot::WsprSlot() {
}

WsprSlot::~WsprSlot() {
    wsjtx_wsprslot_free(ws);
}

void WsprSlot::pushIQ(const float *i, const float *q, size_t count) {
    if (i == nullptr || q == nullptr || fifoI.size() >= (size_t)WSPR_SLOT_SAMPLES) {
        return;
    }
    size_t room = (size_t)WSPR_SLOT_SAMPLES - fifoI.size();
    if (count > room) {
        count = room;
    }
    fifoI.insert(fifoI.end(), i, i + count);
    fifoQ.insert(fifoQ.end(), q, q + count);
}

bool WsprSlot::slotComplete() const {
    return fifoI.size() >= (size_t)WSPR_SLOT_SAMPLES;
}

size_t WsprSlot::samplesAccumulated() const {
    return fifoI.size();
}

bool WsprSlot::takeSlot(WsprSlotData &out) {
    if (!slotComplete()) {
        return false;
    }
    out.idat = std::move(fifoI);
    out.qdat = std::move(fifoQ);
    fifoI.clear();
    fifoQ.clear();
    return true;
}

void WsprSlot::decodeSlot(WsprSlotData &data, std::vector<WsprMessage> &out) {
    out.clear();
    if (data.idat.size() < (size_t)WSPR_SLOT_SAMPLES || data.qdat.size() < (size_t)WSPR_SLOT_SAMPLES) {
        return;
    }
    if (ws == nullptr) {
        ws = wsjtx_wsprslot_alloc();
        if (ws == nullptr) {
            return;
        }
    }
    DecodeSink sink;
    sink.out = &out;
    wsjtx_wsprslot_opts_t opts;
    memset(&opts, 0, sizeof(opts));
    opts.fmin = -110.0f;
    opts.fmax = 110.0f;
    opts.npasses = 2;
    opts.subtraction = 1;
    opts.ndepth = -1;
    opts.maxcycles = 10000;
    opts.bias = 0.45f;
    wsjtx_wsprslot_decode(ws, data.idat.data(), data.qdat.data(), (int)data.idat.size(), &opts, onDecode, &sink);
}

void WsprSlot::reset() {
    fifoI.clear();
    fifoQ.clear();
}
