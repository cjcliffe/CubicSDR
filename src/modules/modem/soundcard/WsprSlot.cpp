// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "WsprSlot.h"

namespace {
const int WSPR_SLOT_SECONDS = 120;
const int WSPR_SLOT_RATE = 375;
const int WSPR_SLOT_SAMPLES = WSPR_SLOT_SECONDS * WSPR_SLOT_RATE;
}

WsprSlot::WsprSlot() {
    hashtab.assign(HASHTAB_SIZE * HASHTAB_ENTRY_LEN, 0);
    loctab.assign(HASHTAB_SIZE * LOCTAB_ENTRY_LEN, 0);
}

WsprSlot::~WsprSlot() {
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
    struct decoder_options options = {};
    options.freq = 0;
    options.npasses = 2;
    options.subtraction = 1;
    std::vector<decoder_results> decodes(MAX_UNIQUES);
    int nResults = 0;
    int rc = wspr_decode_with_tables(data.idat.data(), data.qdat.data(), WSPR_SLOT_SAMPLES, options,
        decodes.data(), &nResults, hashtab.data(), loctab.data());
    if (rc != 0) {
        return;
    }
    for (int i = 0; i < nResults; i++) {
        WsprMessage decoded;
        decoded.text = decodes[i].message;
        decoded.freqHz = decodes[i].freq * 1e6;
        decoded.snr = decodes[i].snr;
        out.push_back(decoded);
    }
}

void WsprSlot::reset() {
    fifoI.clear();
    fifoQ.clear();
}
