// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "Ft8Slot.h"

#include <cmath>
#include <cstring>

namespace {
thread_local Ft8Slot *currentSlot = nullptr;

bool hashLookup(ftx_callsign_hash_type_t type, uint32_t hash, char *callsign) {
    return currentSlot != nullptr && currentSlot->lookupHash(type, hash, callsign);
}

void hashSave(const char *callsign, uint32_t n22) {
    if (currentSlot != nullptr) {
        currentSlot->saveHash(callsign, n22);
    }
}
}

Ft8Slot::Ft8Slot() {
    hashIf.lookup_hash = hashLookup;
    hashIf.save_hash = hashSave;
}

Ft8Slot::~Ft8Slot() {
    if (haveMon) {
        monitor_free(&mon);
    }
}

void Ft8Slot::configure(int sampleRate, bool ft4) {
    if (haveMon && sampleRate == monRate && ft4 == monFt4) {
        return;
    }
    if (haveMon) {
        monitor_free(&mon);
        haveMon = false;
    }
    monitor_config_t cfg;
    cfg.f_min = 200.0f;
    cfg.f_max = 3000.0f;
    cfg.sample_rate = sampleRate;
    cfg.time_osr = 2;
    cfg.freq_osr = 2;
    cfg.protocol = ft4 ? FTX_PROTOCOL_FT4 : FTX_PROTOCOL_FT8;
    monitor_init(&mon, &cfg);
    fifo.clear();
    monRate = sampleRate;
    monFt4 = ft4;
    haveMon = true;
}

void Ft8Slot::pushAudio(const float *samples, size_t count) {
    if (!haveMon) {
        return;
    }
    fifo.insert(fifo.end(), samples, samples + count);
    size_t done = 0;
    while (fifo.size() - done >= (size_t)mon.block_size) {
        monitor_process(&mon, fifo.data() + done);
        done += (size_t)mon.block_size;
    }
    if (done > 0) {
        fifo.erase(fifo.begin(), fifo.begin() + done);
    }
}

bool Ft8Slot::slotComplete() const {
    return haveMon && mon.wf.num_blocks >= mon.wf.max_blocks;
}

size_t Ft8Slot::blocksAccumulated() const {
    return haveMon ? (size_t)mon.wf.num_blocks : 0;
}

bool Ft8Slot::takeWaterfall(Ft8Waterfall &out) {
    if (!slotComplete()) {
        return false;
    }
    out.mag.assign(mon.wf.mag, mon.wf.mag + (size_t)mon.wf.max_blocks * (size_t)mon.wf.block_stride);
    out.wf = mon.wf;
    out.wf.mag = out.mag.data();
    monitor_reset(&mon);
    return true;
}

void Ft8Slot::decodeWaterfall(const ftx_waterfall_t *wf, std::vector<Ft8Message> &out) {
    out.clear();
    if (wf == nullptr || wf->mag == nullptr || wf->num_blocks == 0) {
        return;
    }
    currentSlot = this;
    float period = wf->protocol == FTX_PROTOCOL_FT4 ? FT4_SYMBOL_PERIOD : FT8_SYMBOL_PERIOD;
    ftx_candidate_t heap[50];
    int numCandidates = ftx_find_candidates(wf, 50, heap, 10);
    std::map<std::string, bool> seen;
    for (int i = 0; i < numCandidates; i++) {
        ftx_message_t message;
        ftx_decode_status_t status;
        if (!ftx_decode_candidate(wf, &heap[i], 25, &message, &status)) {
            continue;
        }
        char text[FTX_MAX_MESSAGE_LENGTH];
        ftx_message_offsets_t offsets;
        if (ftx_message_decode(&message, &hashIf, text, &offsets) != FTX_MESSAGE_RC_OK) {
            continue;
        }
        if (seen.count(text) > 0) {
            continue;
        }
        seen[text] = true;
        Ft8Message decoded;
        decoded.text = text;
        decoded.freqHz = (double)(mon.min_bin + heap[i].freq_offset + (float)heap[i].freq_sub / (float)wf->freq_osr) / (double)period;
        out.push_back(decoded);
    }
    currentSlot = nullptr;
}

void Ft8Slot::reset() {
    fifo.clear();
    if (haveMon) {
        monitor_reset(&mon);
    }
}

bool Ft8Slot::lookupHash(ftx_callsign_hash_type_t type, uint32_t hash, char *callsign) {
    uint32_t shift = type == FTX_CALLSIGN_HASH_10_BITS ? 12 : (type == FTX_CALLSIGN_HASH_12_BITS ? 10 : 0);
    for (auto &entry : hashes) {
        if ((entry.first >> shift) == hash) {
            strcpy(callsign, entry.second.c_str());
            return true;
        }
    }
    callsign[0] = '\0';
    return false;
}

void Ft8Slot::saveHash(const char *callsign, uint32_t n22) {
    if (hashes.size() >= 512) {
        hashes.clear();
    }
    hashes[n22 & 0x3FFFFFu] = callsign;
}
