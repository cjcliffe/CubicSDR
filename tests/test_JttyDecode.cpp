// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"

extern "C" {
#include <wsjtx/jttycode.h>
#include <wsjtx/jttyfec.h>
}

#include "modules/modem/soundcard/JttySlot.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {
const int SLOT_RATE = 12000;
const int SLOT_NSPS = 384;
const int FRAME_TONES = 59;
const int HEAD_SAMPLES = 1200;
const float LEVEL_SCALE = 100.0f / 32768.0f;

struct TxChain {
    wsjtx_jttycode_t *code = nullptr;

    TxChain() {
        code = wsjtx_jttycode_alloc();
    }

    ~TxChain() {
        wsjtx_jttycode_free(code);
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

float gfskPulse(float t, float c) {
    const float bt = 2.0f;
    return 0.5f * ((float)std::erf((double)(c * bt * (t + 0.5f))) - (float)std::erf((double)(c * bt * (t - 0.5f))));
}

std::vector<int> encodeFrames(TxChain &tx, const std::string &text, int frames) {
    REQUIRE(tx.code != nullptr);
    char mbuf[82];
    char packed[16][35];
    int starts[16];
    std::memset(mbuf, 0, sizeof(mbuf));
    std::strncpy(mbuf, text.c_str(), sizeof(mbuf) - 1);
    int got = wsjtx_jttycode_pack(tx.code, mbuf, 0, 1, packed, starts);
    REQUIRE(got >= frames);
    std::vector<int> tones((size_t)frames * FRAME_TONES);
    for (int f = 0; f < frames; f++) {
        int payload[34];
        for (int i = 0; i < 34; i++) {
            payload[i] = packed[f][i] - '0';
        }
        wsjtx_jttyfec_frame(payload, tones.data() + (size_t)f * FRAME_TONES);
    }
    return tones;
}

std::vector<float> synthStream(const std::vector<int> &tones, int shift, size_t total, double baseHz, float snrDb,
    uint32_t seed) {
    const float pi = 4.0f * std::atan(1.0f);
    const float twopi = 2.0f * pi;
    const float dt = 1.0f / (float)SLOT_RATE;
    const float c = pi * std::sqrt(2.0f / std::log(2.0f));
    const float dphiPeak = twopi * ((float)SLOT_RATE / (float)SLOT_NSPS) * dt;
    const int nsym = (int)tones.size();
    std::vector<float> dphi((size_t)(nsym + 2) * SLOT_NSPS, 0.0f);
    for (int j = 0; j < nsym; j++) {
        int ib = j * SLOT_NSPS;
        for (int i = 0; i < 3 * SLOT_NSPS; i++) {
            float tt = ((float)i + 1.0f - 1.5f * (float)SLOT_NSPS) / (float)SLOT_NSPS;
            dphi[ib + i] += dphiPeak * gfskPulse(tt, c) * (float)tones[j];
        }
    }
    for (int i = 0; i < 2 * SLOT_NSPS; i++) {
        float tt = ((float)(SLOT_NSPS + i) + 1.0f - 1.5f * (float)SLOT_NSPS) / (float)SLOT_NSPS;
        dphi[i] += dphiPeak * gfskPulse(tt, c) * (float)tones[0];
    }
    for (int i = 0; i < 2 * SLOT_NSPS; i++) {
        float tt = ((float)i + 1.0f - 1.5f * (float)SLOT_NSPS) / (float)SLOT_NSPS;
        dphi[nsym * SLOT_NSPS + i] += dphiPeak * gfskPulse(tt, c) * (float)tones[nsym - 1];
    }
    for (size_t i = 0; i < dphi.size(); i++) {
        dphi[i] += twopi * (float)baseHz * dt;
    }
    std::vector<float> wave((size_t)nsym * SLOT_NSPS);
    float phi = 0.0f;
    for (size_t n = 0; n < wave.size(); n++) {
        wave[n] = std::sin(phi);
        phi = std::fmod(phi + dphi[SLOT_NSPS + n], twopi);
        if (phi < 0.0f) {
            phi += twopi;
        }
    }
    const int nramp = SLOT_NSPS / 8;
    for (int i = 0; i < nramp; i++) {
        float w = (1.0f - std::cos(twopi * (float)i / (2.0f * (float)nramp))) / 2.0f;
        wave[i] *= w;
        w = (1.0f + std::cos(twopi * (float)i / (2.0f * (float)nramp))) / 2.0f;
        wave[wave.size() - (size_t)nramp + i] *= w;
    }
    float sig = std::sqrt(2.0f * 2500.0f / 6000.0f) * std::pow(10.0f, 0.05f * snrDb);
    std::vector<float> audio(total, 0.0f);
    uint32_t lcg = seed;
    for (size_t n = 0; n < audio.size(); n++) {
        int src = (int)n - shift;
        float v = 0.0f;
        if (src >= 0 && src < (int)wave.size()) {
            v = sig * wave[src];
        }
        v = (v + nextNoise(lcg)) * LEVEL_SCALE;
        audio[n] = v;
    }
    return audio;
}

std::vector<JttyMessage> decodeStream(JttySlot &slot, const std::vector<float> &audio, int rate, size_t feed) {
    std::vector<JttyMessage> all;
    slot.configure(rate, SLOT_NSPS);
    size_t pos = 0;
    while (pos < audio.size()) {
        size_t chunk = audio.size() - pos > feed ? feed : audio.size() - pos;
        slot.pushAudio(audio.data() + pos, chunk);
        pos += chunk;
        std::vector<JttyMessage> messages;
        slot.pump(messages);
        all.insert(all.end(), messages.begin(), messages.end());
    }
    return all;
}

bool containsComplete(const std::vector<JttyMessage> &messages, const std::string &text, double baseHz) {
    for (auto &message : messages) {
        if (message.text == text && message.complete) {
            CHECK(std::fabs(message.freqHz - baseHz) < 25.0);
            return true;
        }
    }
    return false;
}

bool anyPartial(const std::vector<JttyMessage> &messages) {
    for (auto &message : messages) {
        if (!message.complete) {
            return true;
        }
    }
    return false;
}
}

TEST_SUITE("JttyDecode") {
    TEST_CASE("stream lifecycle buffers and resets") {
        JttySlot slot;
        CHECK(slot.samplesBuffered() == 0);
        std::vector<JttyMessage> messages;
        slot.pump(messages);
        CHECK(messages.empty());
        slot.configure(SLOT_RATE, SLOT_NSPS);
        std::vector<float> audio(4096, 0.0f);
        slot.pushAudio(audio.data(), audio.size());
        CHECK(slot.samplesBuffered() == audio.size());
        slot.pump(messages);
        slot.reset();
        CHECK(slot.samplesBuffered() == 0);
    }

    TEST_CASE("single frame round trip is exact") {
        TxChain tx;
        std::vector<int> tones = encodeFrames(tx, "CQ K1ABC CQ", 1);
        std::vector<float> audio = synthStream(tones, HEAD_SAMPLES, 60000, 1500.0, 10.0f, 7);
        JttySlot slot;
        std::vector<JttyMessage> messages = decodeStream(slot, audio, SLOT_RATE, 4096);
        CHECK(containsComplete(messages, "CQ K1ABC CQ", 1500.0));
        CHECK(!anyPartial(messages));
    }

    TEST_CASE("two frames assemble across tiny feeds") {
        TxChain tx;
        std::vector<int> tones = encodeFrames(tx, "WB9XYZ 599 123", 2);
        std::vector<float> audio = synthStream(tones, HEAD_SAMPLES, 90000, 1500.0, 10.0f, 7);
        JttySlot slot;
        std::vector<JttyMessage> messages = decodeStream(slot, audio, SLOT_RATE, 2400);
        CHECK(containsComplete(messages, "WB9XYZ 599 123", 1500.0));
        CHECK(!anyPartial(messages));
    }

    TEST_CASE("alignment does not change completes") {
        TxChain tx;
        std::vector<int> tones = encodeFrames(tx, "WB9XYZ 599 123", 2);
        std::vector<float> burst = synthStream(tones, HEAD_SAMPLES, 70000, 1500.0, 10.0f, 7);
        const size_t pads[] = { 0, 15000, 40000 };
        for (size_t p = 0; p < 3; p++) {
            std::vector<float> audio;
            uint32_t lcg = 1000 + (uint32_t)p;
            audio.reserve(pads[p] + burst.size());
            for (size_t i = 0; i < pads[p]; i++) {
                audio.push_back(nextNoise(lcg) * LEVEL_SCALE);
            }
            audio.insert(audio.end(), burst.begin(), burst.end());
            JttySlot slot;
            std::vector<JttyMessage> messages = decodeStream(slot, audio, SLOT_RATE, 4096);
            CHECK(containsComplete(messages, "WB9XYZ 599 123", 1500.0));
            CHECK(!anyPartial(messages));
        }
    }

    TEST_CASE("noise only decodes nothing") {
        JttySlot slot;
        slot.configure(SLOT_RATE, SLOT_NSPS);
        std::vector<float> pad(16384);
        uint32_t lcg = 99;
        std::vector<JttyMessage> all;
        for (int i = 0; i < 8; i++) {
            for (size_t k = 0; k < pad.size(); k++) {
                pad[k] = nextNoise(lcg) * LEVEL_SCALE;
            }
            slot.pushAudio(pad.data(), pad.size());
            std::vector<JttyMessage> messages;
            slot.pump(messages);
            all.insert(all.end(), messages.begin(), messages.end());
        }
        CHECK(all.empty());
    }

    TEST_CASE("native 48k rate round trip is exact") {
        TxChain tx;
        std::vector<int> tones = encodeFrames(tx, "CQ K1ABC CQ", 1);
        std::vector<float> narrow = synthStream(tones, HEAD_SAMPLES, 60000, 1500.0, 10.0f, 7);
        std::vector<float> audio(narrow.size() * 4);
        for (size_t i = 0; i < narrow.size(); i++) {
            float next = narrow[i + 1 < narrow.size() ? i + 1 : i];
            for (int k = 0; k < 4; k++) {
                audio[i * 4 + k] = narrow[i] + (next - narrow[i]) * (float)k / 4.0f;
            }
        }
        JttySlot slot;
        std::vector<JttyMessage> messages = decodeStream(slot, audio, 48000, 16384);
        CHECK(containsComplete(messages, "CQ K1ABC CQ", 1500.0));
        CHECK(!anyPartial(messages));
    }
}
