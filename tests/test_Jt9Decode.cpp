// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"

extern "C" {
#include <wsjtx/jt65code.h>
#include <wsjtx/jt9code.h>
}

#include "modules/modem/soundcard/Jt9Slot.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {
const int SLOT_RATE = 12000;
const size_t SLOT_SAMPLES = 624000;
const double JT9_BAUD = 12000.0 / 6912.0;
const int JT9_SYMS = 85;
const int JT9_NSPS = 6912;
const int HEAD_SAMPLES = 12000;
const float LEVEL_SCALE = 100.0f / 32768.0f;

struct TxChain {
    wsjtx_jt65code_t *code = nullptr;

    TxChain() {
        code = wsjtx_jt65code_alloc();
    }

    ~TxChain() {
        wsjtx_jt65code_free(code);
    }
};

float nextNoise(uint32_t &lcg) {
    uint32_t a, b;

    lcg = lcg * 1664525u + 1013904223u;
    a = lcg >> 16;
    lcg = lcg * 1664525u + 1013904223u;
    b = lcg >> 16;
    return ((int)a + (int)b - 65535) * 0.05f / 1337.523f;
}

std::vector<float> synthSlot(TxChain &tx, const std::string &text, double baseHz, float snrDb, uint32_t seed) {
    REQUIRE(tx.code != nullptr);
    char msgsent[23];
    int itone[85];
    int itype = 0;
    wsjtx_jt9code_gen9(tx.code, text.c_str(), 0, msgsent, itone, &itype);
    float sig = std::sqrt(2.0f * 2500.0f / 6000.0f) * std::pow(10.0f, 0.05f * snrDb);
    std::vector<float> audio(SLOT_SAMPLES, 0.0f);
    uint32_t lcg = seed;
    double phi = 0.0;
    const double twopi = 8.0 * std::atan(1.0);
    const double dt = 1.0 / (double)SLOT_RATE;
    int k = HEAD_SAMPLES;
    for (int i = 1; i <= JT9_SYMS * JT9_NSPS; i++) {
        int isym = (i - 1) / JT9_NSPS;
        double freq = baseHz + (double)itone[isym] * JT9_BAUD;
        phi += twopi * freq * dt;
        if (phi > twopi) {
            phi -= twopi;
        }
        float v = sig * std::sin((float)phi);
        v += nextNoise(lcg);
        k++;
        if (k >= 1 && k <= (int)audio.size()) {
            audio[k - 1] = v * LEVEL_SCALE;
        }
    }
    return audio;
}

std::vector<Jt9Message> decodeAudio(Jt9Slot &slot, const std::vector<float> &audio, int rate) {
    slot.configure(rate);
    size_t pos = 0;
    while (pos < audio.size()) {
        size_t chunk = audio.size() - pos > 4096 ? 4096 : audio.size() - pos;
        slot.pushAudio(audio.data() + pos, chunk);
        pos += chunk;
    }
    CHECK(slot.slotComplete());
    Jt9SlotData data;
    CHECK(slot.takeSlot(data));
    std::vector<Jt9Message> messages;
    slot.decodeSlot(data, messages);
    return messages;
}

bool containsText(const std::vector<Jt9Message> &messages, const std::string &text, double baseHz) {
    for (auto &message : messages) {
        if (message.text == text) {
            CHECK(std::fabs(message.freqHz - baseHz) < 25.0);
            return true;
        }
    }
    return false;
}
}

TEST_SUITE("Jt9Decode") {
    TEST_CASE("slot lifecycle accumulates and resets") {
        Jt9Slot slot;
        CHECK(!slot.slotComplete());
        CHECK(slot.samplesAccumulated() == 0);
        Jt9SlotData data;
        CHECK(!slot.takeSlot(data));
        slot.configure(SLOT_RATE);
        std::vector<float> audio(SLOT_SAMPLES / 2, 0.0f);
        slot.pushAudio(audio.data(), audio.size());
        CHECK(!slot.slotComplete());
        CHECK(slot.samplesAccumulated() == audio.size());
        CHECK(!slot.takeSlot(data));
        slot.reset();
        CHECK(slot.samplesAccumulated() == 0);
        CHECK(!slot.slotComplete());
    }

    TEST_CASE("jt9 round trip is exact") {
        TxChain tx;
        Jt9Slot slot;
        std::vector<float> audio = synthSlot(tx, "KA1ABC WB9XYZ EN34", 1400.0, 10.0f, 7);
        std::vector<Jt9Message> messages = decodeAudio(slot, audio, SLOT_RATE);
        CHECK(containsText(messages, "KA1ABC WB9XYZ EN34", 1400.0));
    }

    TEST_CASE("weak signal still decodes") {
        TxChain tx;
        Jt9Slot slot;
        std::vector<float> audio = synthSlot(tx, "KA1ABC WB9XYZ EN34", 1500.0, -10.0f, 8);
        std::vector<Jt9Message> messages = decodeAudio(slot, audio, SLOT_RATE);
        CHECK(containsText(messages, "KA1ABC WB9XYZ EN34", 1500.0));
    }

    TEST_CASE("noise only decodes nothing") {
        Jt9Slot slot;
        slot.configure(SLOT_RATE);
        std::vector<float> pad(16384);
        uint32_t lcg = 99;
        while (!slot.slotComplete()) {
            for (size_t i = 0; i < pad.size(); i++) {
                pad[i] = nextNoise(lcg) * LEVEL_SCALE;
            }
            slot.pushAudio(pad.data(), pad.size());
        }
        CHECK(slot.slotComplete());
        Jt9SlotData data;
        CHECK(slot.takeSlot(data));
        std::vector<Jt9Message> messages;
        slot.decodeSlot(data, messages);
        CHECK(messages.empty());
    }

    TEST_CASE("native 48k rate round trip is exact") {
        TxChain tx;
        std::vector<float> narrow = synthSlot(tx, "KA1ABC WB9XYZ EN34", 1400.0, 10.0f, 7);
        std::vector<float> audio(narrow.size() * 4);
        for (size_t i = 0; i < narrow.size(); i++) {
            float next = narrow[i + 1 < narrow.size() ? i + 1 : i];
            for (int k = 0; k < 4; k++) {
                audio[i * 4 + k] = narrow[i] + (next - narrow[i]) * (float)k / 4.0f;
            }
        }
        Jt9Slot slot;
        std::vector<Jt9Message> messages = decodeAudio(slot, audio, 48000);
        CHECK(containsText(messages, "KA1ABC WB9XYZ EN34", 1400.0));
    }
}
