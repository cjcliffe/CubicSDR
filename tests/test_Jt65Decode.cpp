// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"

extern "C" {
#include <wsjtx/jt65code.h>
#include <wsjtx/jt65slot.h>
#include <wsjtx/mod.h>
}

#include "modules/modem/soundcard/Jt65Slot.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {
const int SLOT_RATE = 12000;
const size_t SLOT_SAMPLES = 720000;
const double JT65_BAUD = 11025.0 / 4096.0;
const int HEAD_SAMPLES = 12000;

struct TxChain {
    wsjtx_jt65code_t *code = nullptr;
    wsjtx_mod_t *mod = nullptr;

    TxChain() {
        code = wsjtx_jt65code_alloc();
        mod = wsjtx_mod_alloc();
    }

    ~TxChain() {
        wsjtx_jt65code_free(code);
        wsjtx_mod_free(mod);
    }
};

float nextNoise(uint32_t &lcg, float amp) {
    lcg = lcg * 1664525u + 1013904223u;
    return ((float)(lcg >> 8) / 8388608.0f - 1.0f) * amp;
}

std::vector<float> synthSlot(TxChain &tx, const std::string &text, double baseHz, int mode65, float sigAmp, float noiseAmp,
    uint32_t seed) {
    REQUIRE(tx.code != nullptr);
    REQUIRE(tx.mod != nullptr);
    char msgsent[23];
    int itone[126];
    int itype = 0;
    wsjtx_jt65code_gen(tx.code, text.c_str(), 0, msgsent, itone, &itype);
    std::vector<float> audio(SLOT_SAMPLES);
    uint32_t lcg = seed;
    for (size_t i = 0; i < audio.size(); i++) {
        audio[i] = nextNoise(lcg, noiseAmp);
    }
    std::vector<wsjtx_complex_f> wave(126 * 5000);
    int nsamp = wsjtx_mod_fsk_frac(itone, 126, 12000.0 / JT65_BAUD, 12000.0, JT65_BAUD * mode65, baseHz, wave.data());
    REQUIRE(nsamp > 0);
    for (int i = 0; i < nsamp && HEAD_SAMPLES + i < (int)audio.size(); i++) {
        audio[HEAD_SAMPLES + i] += wave[i].im * sigAmp;
    }
    return audio;
}

std::vector<Jt65Message> decodeAudio(Jt65Slot &slot, const std::vector<float> &audio, int rate, int mode65) {
    slot.configure(rate, mode65);
    size_t pos = 0;
    while (pos < audio.size()) {
        size_t chunk = audio.size() - pos > 4096 ? 4096 : audio.size() - pos;
        slot.pushAudio(audio.data() + pos, chunk);
        pos += chunk;
    }
    CHECK(slot.slotComplete());
    Jt65SlotData data;
    CHECK(slot.takeSlot(data));
    std::vector<Jt65Message> messages;
    slot.decodeSlot(data, messages);
    return messages;
}

bool containsText(const std::vector<Jt65Message> &messages, const std::string &text, double baseHz) {
    for (auto &message : messages) {
        if (message.text == text) {
            CHECK(std::fabs(message.freqHz - baseHz) < 25.0);
            return true;
        }
    }
    return false;
}
}

TEST_SUITE("Jt65Decode") {
    TEST_CASE("slot lifecycle accumulates and resets") {
        Jt65Slot slot;
        CHECK(!slot.slotComplete());
        CHECK(slot.samplesAccumulated() == 0);
        Jt65SlotData data;
        CHECK(!slot.takeSlot(data));
        slot.configure(SLOT_RATE, 1);
        std::vector<float> audio(SLOT_SAMPLES / 2, 0.0f);
        slot.pushAudio(audio.data(), audio.size());
        CHECK(!slot.slotComplete());
        CHECK(slot.samplesAccumulated() == audio.size());
        CHECK(!slot.takeSlot(data));
        slot.reset();
        CHECK(slot.samplesAccumulated() == 0);
        CHECK(!slot.slotComplete());
    }

    TEST_CASE("submode change resets accumulation") {
        Jt65Slot slot;
        slot.configure(SLOT_RATE, 1);
        std::vector<float> audio(4096, 0.0f);
        slot.pushAudio(audio.data(), audio.size());
        CHECK(slot.samplesAccumulated() == audio.size());
        slot.configure(SLOT_RATE, 2);
        CHECK(slot.samplesAccumulated() == 0);
    }

    TEST_CASE("jt65a round trip is exact") {
        TxChain tx;
        Jt65Slot slot;
        std::vector<float> audio = synthSlot(tx, "KA1ABC WB9XYZ EN34", 1500.0, 1, 0.033f, 0.05f, 1234);
        std::vector<Jt65Message> messages = decodeAudio(slot, audio, SLOT_RATE, 1);
        CHECK(containsText(messages, "KA1ABC WB9XYZ EN34", 1500.0));
    }

    TEST_CASE("jt65b round trip is exact") {
        TxChain tx;
        Jt65Slot slot;
        std::vector<float> audio = synthSlot(tx, "KA1ABC WB9XYZ EN34", 1500.0, 2, 0.033f, 0.05f, 1234);
        std::vector<Jt65Message> messages = decodeAudio(slot, audio, SLOT_RATE, 2);
        CHECK(containsText(messages, "KA1ABC WB9XYZ EN34", 1500.0));
    }

    TEST_CASE("jt65c round trip is exact") {
        TxChain tx;
        Jt65Slot slot;
        std::vector<float> audio = synthSlot(tx, "KA1ABC WB9XYZ EN34", 1500.0, 4, 0.033f, 0.05f, 1234);
        std::vector<Jt65Message> messages = decodeAudio(slot, audio, SLOT_RATE, 4);
        CHECK(containsText(messages, "KA1ABC WB9XYZ EN34", 1500.0));
    }

    TEST_CASE("noise only decodes nothing") {
        Jt65Slot slot;
        slot.configure(SLOT_RATE, 1);
        std::vector<float> pad(16384);
        uint32_t lcg = 99;
        while (!slot.slotComplete()) {
            for (size_t i = 0; i < pad.size(); i++) {
                pad[i] = nextNoise(lcg, 0.3f);
            }
            slot.pushAudio(pad.data(), pad.size());
        }
        CHECK(slot.slotComplete());
        Jt65SlotData data;
        CHECK(slot.takeSlot(data));
        std::vector<Jt65Message> messages;
        slot.decodeSlot(data, messages);
        CHECK(messages.empty());
    }

    TEST_CASE("native 48k rate round trip is exact") {
        TxChain tx;
        std::vector<float> narrow = synthSlot(tx, "KA1ABC WB9XYZ EN34", 1500.0, 1, 0.033f, 0.05f, 1234);
        std::vector<float> audio(narrow.size() * 4);
        for (size_t i = 0; i < narrow.size(); i++) {
            float next = narrow[i + 1 < narrow.size() ? i + 1 : i];
            for (int k = 0; k < 4; k++) {
                audio[i * 4 + k] = narrow[i] + (next - narrow[i]) * (float)k / 4.0f;
            }
        }
        Jt65Slot slot;
        std::vector<Jt65Message> messages = decodeAudio(slot, audio, 48000, 1);
        CHECK(containsText(messages, "KA1ABC WB9XYZ EN34", 1500.0));
    }
}
