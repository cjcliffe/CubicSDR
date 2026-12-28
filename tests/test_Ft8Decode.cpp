// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"

extern "C" {
#include <wsjtx/ft4code.h>
#include <wsjtx/ft4slot.h>
#include <wsjtx/ft8code.h>
#include <wsjtx/ft8slot.h>
#include <wsjtx/jt77code.h>
#include <wsjtx/mod.h>
}

#include "modules/modem/soundcard/Ft8Slot.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {
const int SLOT_RATE = 12000;
const int HEAD_SAMPLES = 6000;

struct TxChain {
    wsjtx_jt77code_t *jc = nullptr;
    wsjtx_ft8code_t *c8 = nullptr;
    wsjtx_ft4code_t *c4 = nullptr;
    wsjtx_mod_t *mod = nullptr;

    TxChain() {
        jc = wsjtx_jt77code_alloc();
        c8 = wsjtx_ft8code_alloc();
        c4 = wsjtx_ft4code_alloc();
        mod = wsjtx_mod_alloc();
    }

    ~TxChain() {
        wsjtx_jt77code_free(jc);
        wsjtx_ft8code_free(c8);
        wsjtx_ft4code_free(c4);
        wsjtx_mod_free(mod);
    }
};

float nextNoise(uint32_t &lcg, float amp) {
    lcg = lcg * 1664525u + 1013904223u;
    return ((float)(lcg >> 8) / 8388608.0f - 1.0f) * amp;
}

std::vector<float> synthSlot(TxChain &tx, const std::string &text, double baseHz, bool ft4, float sigAmp, float noiseAmp,
    uint32_t seed) {
    REQUIRE(tx.jc != nullptr);
    REQUIRE(tx.mod != nullptr);
    char c77[77];
    int i3 = -1;
    int n3 = -1;
    wsjtx_jt77code_pack77(tx.jc, text.c_str(), &i3, &n3, c77);
    size_t slotSamples = ft4 ? (size_t)WSJTX_FT4SLOT_NMAX : (size_t)WSJTX_FT8SLOT_NMAX;
    std::vector<float> audio(slotSamples);
    uint32_t lcg = seed;
    for (size_t i = 0; i < audio.size(); i++) {
        audio[i] = nextNoise(lcg, noiseAmp);
    }
    if (ft4) {
        REQUIRE(tx.c4 != nullptr);
        int tones[103];
        int codeword[174];
        wsjtx_ft4code_encode(tx.c4, c77, tones, codeword);
        std::vector<float> wave((103 + 2) * 576);
        wsjtx_mod_ft4wave(tx.mod, tones, 103, 576, 12000.0f, (float)baseHz, nullptr, wave.data());
        for (size_t i = 0; i < wave.size() && HEAD_SAMPLES + (int)i < (int)audio.size(); i++) {
            audio[HEAD_SAMPLES + i] += wave[i] * sigAmp;
        }
    } else {
        REQUIRE(tx.c8 != nullptr);
        int tones[79];
        int codeword[174];
        wsjtx_ft8code_encode(tx.c8, c77, tones, codeword);
        std::vector<float> wave(79 * 1920);
        wsjtx_mod_ft8wave(tx.mod, tones, 79, 1920, 12000.0f, (float)baseHz, nullptr, wave.data(), 79 * 1920);
        for (size_t i = 0; i < wave.size() && HEAD_SAMPLES + (int)i < (int)audio.size(); i++) {
            audio[HEAD_SAMPLES + i] += wave[i] * sigAmp;
        }
    }
    return audio;
}

std::vector<Ft8Message> decodeAudio(Ft8Slot &slot, const std::vector<float> &audio, int rate, bool ft4) {
    slot.configure(rate, ft4);
    size_t pos = 0;
    while (pos < audio.size()) {
        size_t chunk = audio.size() - pos > 1024 ? 1024 : audio.size() - pos;
        slot.pushAudio(audio.data() + pos, chunk);
        pos += chunk;
    }
    CHECK(slot.slotComplete());
    Ft8SlotData data;
    CHECK(slot.takeSlot(data));
    std::vector<Ft8Message> messages;
    slot.decodeSlot(data, messages);
    return messages;
}
}

TEST_SUITE("Ft8Decode") {
    TEST_CASE("slot lifecycle accumulates and resets") {
        Ft8Slot slot;
        CHECK(!slot.slotComplete());
        CHECK(slot.samplesAccumulated() == 0);
        Ft8SlotData data;
        CHECK(!slot.takeSlot(data));
        slot.configure(SLOT_RATE, false);
        std::vector<float> audio((size_t)WSJTX_FT8SLOT_NMAX / 2, 0.0f);
        slot.pushAudio(audio.data(), audio.size());
        CHECK(!slot.slotComplete());
        CHECK(slot.samplesAccumulated() == audio.size());
        CHECK(!slot.takeSlot(data));
        slot.reset();
        CHECK(slot.samplesAccumulated() == 0);
        CHECK(!slot.slotComplete());
    }

    TEST_CASE("rate change resets accumulation") {
        Ft8Slot slot;
        slot.configure(SLOT_RATE, false);
        std::vector<float> audio(4096, 0.0f);
        slot.pushAudio(audio.data(), audio.size());
        CHECK(slot.samplesAccumulated() == audio.size());
        slot.configure(48000, false);
        CHECK(slot.samplesAccumulated() == 0);
    }

    TEST_CASE("ft8 round trip is exact") {
        TxChain tx;
        Ft8Slot slot;
        std::vector<float> audio = synthSlot(tx, "CQ OE2FOX FN42", 1000.0, false, 0.5f, 0.02f, 1234);
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, SLOT_RATE, false);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].text == "CQ OE2FOX FN42");
        CHECK(std::fabs(messages[0].freqHz - 1000.0) < 15.0);
    }

    TEST_CASE("two offset signals both decode") {
        TxChain tx;
        std::vector<float> sigA = synthSlot(tx, "CQ OE2FOX FN42", 800.0, false, 0.35f, 0.0f, 11);
        std::vector<float> sigB = synthSlot(tx, "W1AW OE2FOX -05", 1800.0, false, 0.35f, 0.0f, 22);
        size_t offset = 200;
        std::vector<float> audio(sigA.size() + offset, 0.0f);
        uint32_t lcg = 33;
        for (size_t i = 0; i < audio.size(); i++) {
            audio[i] = nextNoise(lcg, 0.02f);
        }
        for (size_t i = 0; i < sigA.size(); i++) {
            audio[i] += sigA[i];
        }
        for (size_t i = 0; i < sigB.size(); i++) {
            audio[i + offset] += sigB[i];
        }
        Ft8Slot slot;
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, SLOT_RATE, false);
        bool foundA = false;
        bool foundB = false;
        for (auto &message : messages) {
            foundA = foundA || message.text == "CQ OE2FOX FN42";
            foundB = foundB || message.text == "W1AW OE2FOX -05";
        }
        CHECK(foundA);
        CHECK(foundB);
    }

    TEST_CASE("noise only decodes nothing") {
        Ft8Slot slot;
        slot.configure(SLOT_RATE, false);
        std::vector<float> pad(4096);
        uint32_t lcg = 99;
        while (!slot.slotComplete()) {
            for (size_t i = 0; i < pad.size(); i++) {
                pad[i] = nextNoise(lcg, 0.3f);
            }
            slot.pushAudio(pad.data(), pad.size());
        }
        CHECK(slot.slotComplete());
        Ft8SlotData data;
        CHECK(slot.takeSlot(data));
        std::vector<Ft8Message> messages;
        slot.decodeSlot(data, messages);
        CHECK(messages.empty());
    }

    TEST_CASE("ft4 round trip is exact") {
        TxChain tx;
        Ft8Slot slot;
        std::vector<float> audio = synthSlot(tx, "CQ OE2FOX FN42", 1000.0, true, 0.5f, 0.02f, 1234);
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, SLOT_RATE, true);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].text == "CQ OE2FOX FN42");
        CHECK(std::fabs(messages[0].freqHz - 1000.0) < 25.0);
    }

    TEST_CASE("native 48k rate round trip is exact") {
        TxChain tx;
        std::vector<float> narrow = synthSlot(tx, "CQ OE2FOX FN42", 1000.0, false, 0.5f, 0.02f, 1234);
        std::vector<float> audio(narrow.size() * 4);
        for (size_t i = 0; i < narrow.size(); i++) {
            float next = narrow[i + 1 < narrow.size() ? i + 1 : i];
            for (int k = 0; k < 4; k++) {
                audio[i * 4 + k] = narrow[i] + (next - narrow[i]) * (float)k / 4.0f;
            }
        }
        Ft8Slot slot;
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, 48000, false);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].text == "CQ OE2FOX FN42");
    }

    TEST_CASE("weak signal decodes") {
        TxChain tx;
        Ft8Slot slot;
        std::vector<float> audio = synthSlot(tx, "CQ OE2FOX FN42", 1000.0, false, 0.3f, 0.3f, 777);
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, SLOT_RATE, false);
        bool found = false;
        for (auto &message : messages) {
            found = found || message.text == "CQ OE2FOX FN42";
        }
        CHECK(found);
    }
}
