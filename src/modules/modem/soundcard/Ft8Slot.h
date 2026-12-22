// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <common/monitor.h>
#include <ft8/decode.h>
#include <ft8/message.h>

#include <map>
#include <string>
#include <vector>

struct Ft8Message {
    std::string text;
    double freqHz = 0.0;
};

struct Ft8Waterfall {
    ftx_waterfall_t wf{};
    std::vector<uint8_t> mag;
};

struct Ft8SlotData {
    Ft8Waterfall wf;
    long long slotUnix = 0;
};

class Ft8Slot {
public:
    Ft8Slot();
    ~Ft8Slot();

    Ft8Slot(const Ft8Slot &) = delete;
    Ft8Slot &operator=(const Ft8Slot &) = delete;

    void configure(int sampleRate, bool ft4);
    void pushAudio(const float *samples, size_t count);
    bool slotComplete() const;
    size_t blocksAccumulated() const;
    bool takeWaterfall(Ft8Waterfall &out);
    void decodeWaterfall(const ftx_waterfall_t *wf, std::vector<Ft8Message> &out);
    void reset();

    bool lookupHash(ftx_callsign_hash_type_t type, uint32_t hash, char *callsign);
    void saveHash(const char *callsign, uint32_t n22);

private:
    monitor_t mon;
    bool haveMon = false;
    int monRate = 0;
    bool monFt4 = false;
    std::vector<float> fifo;
    ftx_callsign_hash_interface_t hashIf;
    std::map<uint32_t, std::string> hashes;
};
