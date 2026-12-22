// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"

#include <common/monitor.h>
#include <ft8/decode.h>
#include <ft8/encode.h>
#include <ft8/message.h>

#include "modules/modem/soundcard/Ft8Slot.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {
bool testLookup(ftx_callsign_hash_type_t /* type */, uint32_t /* hash */, char *callsign) {
    callsign[0] = '\0';
    return false;
}

void testSave(const char * /* callsign */, uint32_t /* n22 */) {
}

std::vector<uint8_t> encodeTones(const std::string &text, bool ft4) {
    ftx_callsign_hash_interface_t hashIf = { testLookup, testSave };
    ftx_message_t message;
    CHECK(ftx_message_encode(&message, &hashIf, text.c_str()) == FTX_MESSAGE_RC_OK);
    std::vector<uint8_t> tones(ft4 ? FT4_NN : FT8_NN);
    if (ft4) {
        ft4_encode(message.payload, tones.data());
    } else {
        ft8_encode(message.payload, tones.data());
    }
    return tones;
}

std::vector<float> synthSignal(const std::vector<uint8_t> &tones, double baseHz, int rate, double period, float amp, float noiseAmp,
    uint32_t seed) {
    size_t perSymbol = (size_t)(rate * period + 0.5);
    std::vector<float> audio(tones.size() * perSymbol);
    double spacing = 1.0 / period;
    double phase = 0.0;
    uint32_t lcg = seed;
    for (size_t s = 0; s < tones.size(); s++) {
        double freq = baseHz + tones[s] * spacing;
        double step = 2.0 * 3.141592653589793 * freq / rate;
        for (size_t i = 0; i < perSymbol; i++) {
            phase += step;
            lcg = lcg * 1664525u + 1013904223u;
            float noise = ((float)(lcg >> 8) / 8388608.0f - 1.0f) * noiseAmp;
            audio[s * perSymbol + i] = (float)(amp * sin(phase)) + noise;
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
    std::vector<float> pad(4096);
    uint32_t lcg = 4242;
    while (!slot.slotComplete()) {
        for (size_t i = 0; i < pad.size(); i++) {
            lcg = lcg * 1664525u + 1013904223u;
            pad[i] = ((float)(lcg >> 8) / 8388608.0f - 1.0f) * 0.02f;
        }
        slot.pushAudio(pad.data(), pad.size());
    }
    CHECK(slot.slotComplete());
    Ft8Waterfall wf;
    CHECK(slot.takeWaterfall(wf));
    std::vector<Ft8Message> messages;
    slot.decodeWaterfall(&wf.wf, messages);
    return messages;
}
}

TEST_SUITE("Ft8Decode") {
    TEST_CASE("monitor lifecycle links from C++") {
        monitor_t mon;
        monitor_config_t cfg;
        cfg.f_min = 200.0f;
        cfg.f_max = 3000.0f;
        cfg.sample_rate = 12000;
        cfg.time_osr = 2;
        cfg.freq_osr = 2;
        cfg.protocol = FTX_PROTOCOL_FT8;
        monitor_init(&mon, &cfg);
        CHECK(mon.wf.max_blocks > 0);
        std::vector<float> frame(mon.block_size, 0.0f);
        monitor_process(&mon, frame.data());
        CHECK(mon.wf.num_blocks == 1);
        ftx_candidate_t heap[4];
        CHECK(ftx_find_candidates(&mon.wf, 4, heap, 10) == 0);
        monitor_reset(&mon);
        CHECK(mon.wf.num_blocks == 0);
        monitor_free(&mon);
    }

    TEST_CASE("ft8 round trip is exact") {
        Ft8Slot slot;
        std::vector<uint8_t> tones = encodeTones("CQ OE2FOX FN42", false);
        std::vector<float> audio = synthSignal(tones, 1000.0, 12000, FT8_SYMBOL_PERIOD, 0.5f, 0.02f, 1234);
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, 12000, false);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].text == "CQ OE2FOX FN42");
        CHECK(std::fabs(messages[0].freqHz - 1000.0) < 15.0);
    }

    TEST_CASE("two offset signals both decode") {
        std::vector<uint8_t> tonesA = encodeTones("CQ OE2FOX FN42", false);
        std::vector<uint8_t> tonesB = encodeTones("W1AW OE2FOX -05", false);
        std::vector<float> sigA = synthSignal(tonesA, 800.0, 12000, FT8_SYMBOL_PERIOD, 0.35f, 0.0f, 11);
        std::vector<float> sigB = synthSignal(tonesB, 1800.0, 12000, FT8_SYMBOL_PERIOD, 0.35f, 0.0f, 22);
        size_t offset = 200;
        std::vector<float> audio(sigA.size() + offset, 0.0f);
        uint32_t lcg = 33;
        for (size_t i = 0; i < audio.size(); i++) {
            lcg = lcg * 1664525u + 1013904223u;
            audio[i] = ((float)(lcg >> 8) / 8388608.0f - 1.0f) * 0.02f;
        }
        for (size_t i = 0; i < sigA.size(); i++) {
            audio[i] += sigA[i];
        }
        for (size_t i = 0; i < sigB.size(); i++) {
            audio[i + offset] += sigB[i];
        }
        Ft8Slot slot;
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, 12000, false);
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
        slot.configure(12000, false);
        std::vector<float> pad(4096);
        uint32_t lcg = 99;
        while (!slot.slotComplete()) {
            for (size_t i = 0; i < pad.size(); i++) {
                lcg = lcg * 1664525u + 1013904223u;
                pad[i] = ((float)(lcg >> 8) / 8388608.0f - 1.0f) * 0.3f;
            }
            slot.pushAudio(pad.data(), pad.size());
        }
        CHECK(slot.slotComplete());
        Ft8Waterfall wf;
        CHECK(slot.takeWaterfall(wf));
        std::vector<Ft8Message> messages;
        slot.decodeWaterfall(&wf.wf, messages);
        CHECK(messages.empty());
    }

    TEST_CASE("ft4 round trip is exact") {
        Ft8Slot slot;
        std::vector<uint8_t> tones = encodeTones("CQ OE2FOX FN42", true);
        std::vector<float> audio = synthSignal(tones, 1000.0, 12000, FT4_SYMBOL_PERIOD, 0.5f, 0.02f, 1234);
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, 12000, true);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].text == "CQ OE2FOX FN42");
        CHECK(std::fabs(messages[0].freqHz - 1000.0) < 25.0);
    }

    TEST_CASE("partial slot is not complete") {
        Ft8Slot slot;
        slot.configure(12000, false);
        std::vector<float> audio((size_t)FT8_NN * 1920 / 2, 0.0f);
        slot.pushAudio(audio.data(), audio.size());
        CHECK(!slot.slotComplete());
        Ft8Waterfall wf;
        CHECK(!slot.takeWaterfall(wf));
        CHECK(slot.blocksAccumulated() == audio.size() / 1920);
    }

    TEST_CASE("native 48k rate round trip is exact") {
        Ft8Slot slot;
        std::vector<uint8_t> tones = encodeTones("CQ OE2FOX FN42", false);
        std::vector<float> audio = synthSignal(tones, 1000.0, 48000, FT8_SYMBOL_PERIOD, 0.5f, 0.02f, 1234);
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, 48000, false);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].text == "CQ OE2FOX FN42");
    }

    TEST_CASE("weak signal decodes") {
        Ft8Slot slot;
        std::vector<uint8_t> tones = encodeTones("CQ OE2FOX FN42", false);
        std::vector<float> audio = synthSignal(tones, 1000.0, 12000, FT8_SYMBOL_PERIOD, 0.3f, 0.3f, 777);
        std::vector<Ft8Message> messages = decodeAudio(slot, audio, 12000, false);
        bool found = false;
        for (auto &message : messages) {
            found = found || message.text == "CQ OE2FOX FN42";
        }
        CHECK(found);
    }
}
