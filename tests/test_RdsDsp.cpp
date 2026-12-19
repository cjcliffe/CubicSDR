// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "modules/modem/analog/RdsDsp.h"

#include <cmath>
#include <cstddef>
#include <vector>

namespace {

unsigned lcgNext(unsigned &state) {
    state = state * 1103515245u + 12345u;
    return (state >> 16) & 0x7fffu;
}

// Differential biphase synthesis matching the RdsDemod convention:
// the first-half level toggles when the data bit is 1 and the
// second half is always its inverse, so every bit carries a
// mid-bit transition. startMu begins the stream partway into bit 0;
// genSpb may differ from nominal to emulate clock offset.
std::vector<float> synthRds(const std::vector<bool> &data, double genSpb, double startMu,
    float amp, unsigned seed, float noiseAmp) {
    std::vector<bool> firstHalf(data.size());
    bool level = false;
    for (size_t i = 0; i < data.size(); i++) {
        if (data[i]) {
            level = !level;
        }
        firstHalf[i] = level;
    }
    std::vector<float> out;
    out.reserve((size_t)((double)data.size() * genSpb) + 16);
    double bitPos = startMu;
    unsigned rng = seed;
    size_t total = (size_t)((double)data.size() * genSpb);
    for (size_t n = 0; n < total; n++) {
        size_t k = (size_t)bitPos;
        bool half = false;
        if (k < data.size()) {
            bool first = firstHalf[k];
            half = (bitPos - (double)k) < 0.5 ? first : !first;
        }
        float x = half ? amp : -amp;
        if (noiseAmp > 0.0f) {
            float u = (float)lcgNext(rng) / 32767.0f - 0.5f;
            x += u * 2.0f * noiseAmp;
        }
        out.push_back(x);
        bitPos += 1.0 / genSpb;
    }
    return out;
}

std::vector<bool> pseudoBits(size_t n, unsigned seed) {
    std::vector<bool> bits(n);
    unsigned rng = seed;
    for (size_t i = 0; i < n; i++) {
        bits[i] = (lcgNext(rng) & 1u) != 0;
    }
    return bits;
}

std::vector<bool> demodAll(RdsDemod &demod, const std::vector<float> &samples) {
    std::vector<bool> bits;
    for (size_t i = 0; i < samples.size(); i++) {
        bool bit = false;
        if (demod.push(samples[i], bit)) {
            bits.push_back(bit);
        }
    }
    return bits;
}

// Demodulator bit boundaries align to the signal up to a small
// integer offset after lock-in; accept any alignment that matches
// the whole compared tail exactly.
bool tailMatches(const std::vector<bool> &got, const std::vector<bool> &want, size_t skip) {
    for (int off = -2; off <= 2; off++) {
        bool ok = true;
        for (size_t i = skip; i < got.size(); i++) {
            long wantIdx = (long)i + off;
            if (wantIdx < 0 || wantIdx >= (long)want.size() || got[i] != want[(size_t)wantIdx]) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_SUITE("RdsDsp") {
    TEST_CASE("decodes a known sequence after lock-in") {
        const double sampleRate = 200000.0;
        const double spb = sampleRate / 1187.5;
        for (double startMu : {0.0, 0.37}) {
            RdsDemod demod(sampleRate);
            std::vector<bool> data = pseudoBits(300, 1234);
            std::vector<float> samples = synthRds(data, spb, startMu, 1.0f, 77, 0.0f);
            std::vector<bool> bits = demodAll(demod, samples);
            REQUIRE(bits.size() > 100);
            CHECK(tailMatches(bits, data, 80));
            CHECK(demod.locked());
            CHECK(demod.transitionDensity() > 0.95f);
        }
    }

    TEST_CASE("invert flag flips every decoded bit") {
        const double sampleRate = 200000.0;
        const double spb = sampleRate / 1187.5;
        std::vector<bool> data = pseudoBits(300, 999);
        std::vector<float> samples = synthRds(data, spb, 0.11, 1.0f, 5, 0.0f);
        RdsDemod plain(sampleRate);
        RdsDemod flipped(sampleRate);
        flipped.setInvertOutput(true);
        std::vector<bool> a = demodAll(plain, samples);
        std::vector<bool> b = demodAll(flipped, samples);
        REQUIRE(a.size() == b.size());
        REQUIRE(a.size() > 100);
        for (size_t i = 80; i < a.size(); i++) {
            CHECK(a[i] != b[i]);
        }
    }

    TEST_CASE("tracks sample clock offset") {
        const double sampleRate = 200000.0;
        const double spb = sampleRate / 1187.5;
        for (double ppm : {1000.0, -1000.0}) {
            RdsDemod demod(sampleRate);
            std::vector<bool> data = pseudoBits(400, 4242);
            std::vector<float> samples = synthRds(data, spb * (1.0 + ppm / 1e6), 0.0, 1.0f, 9, 0.0f);
            std::vector<bool> bits = demodAll(demod, samples);
            REQUIRE(bits.size() > 150);
            CHECK(tailMatches(bits, data, 100));
            CHECK(demod.locked());
        }
    }

    TEST_CASE("tolerates noise on the baseband") {
        const double sampleRate = 200000.0;
        const double spb = sampleRate / 1187.5;
        RdsDemod demod(sampleRate);
        std::vector<bool> data = pseudoBits(400, 31337);
        std::vector<float> samples = synthRds(data, spb, 0.23, 1.0f, 55, 0.3f);
        std::vector<bool> bits = demodAll(demod, samples);
        REQUIRE(bits.size() > 150);
        CHECK(tailMatches(bits, data, 100));
    }

    TEST_CASE("noise and silence stay unlocked") {
        RdsDemod demod(200000.0);
        unsigned rng = 7;
        size_t bitsOut = 0;
        for (size_t n = 0; n < 200000; n++) {
            float u = (float)lcgNext(rng) / 32767.0f - 0.5f;
            bool bit = false;
            if (demod.push(u * 2.0f, bit)) {
                bitsOut++;
            }
        }
        CHECK(bitsOut > 64);
        CHECK(!demod.locked());
        CHECK(demod.transitionDensity() < 0.75f);

        RdsDemod quiet(200000.0);
        for (size_t n = 0; n < 200000; n++) {
            bool bit = false;
            quiet.push(0.0f, bit);
        }
        CHECK(!quiet.locked());
        CHECK(quiet.transitionDensity() < 0.1f);
    }

    TEST_CASE("bandpass taps isolate 57 kHz") {
        auto response = [](const std::vector<float> &taps, double freqHz, double rate) {
            double re = 0.0;
            double im = 0.0;
            for (size_t n = 0; n < taps.size(); n++) {
                double ph = 2.0 * 3.14159265358979323846 * freqHz * (double)n / rate;
                re += (double)taps[n] * cos(ph);
                im -= (double)taps[n] * sin(ph);
            }
            return sqrt(re * re + im * im);
        };
        for (double rate : {128000.0, 200000.0}) {
            std::vector<float> taps;
            unsigned count = rdsBandpassTaps(rate, taps);
            REQUIRE(count > 0);
            CHECK(count % 2 == 1);
            REQUIRE(taps.size() == count);
            for (size_t n = 0; n < taps.size(); n++) {
                CHECK(taps[n] == doctest::Approx(taps[taps.size() - 1 - n]));
            }
            CHECK(response(taps, 57000.0, rate) == doctest::Approx(1.0).epsilon(0.05));
            CHECK(response(taps, 56000.0, rate) > 0.85);
            CHECK(response(taps, 58000.0, rate) > 0.85);
            CHECK(response(taps, 53000.0, rate) < 0.18);
            CHECK(response(taps, 38000.0, rate) < 0.01);
            CHECK(response(taps, 19000.0, rate) < 0.01);
            CHECK(response(taps, rate * 0.5 - 1000.0, rate) < 0.01);
        }
        std::vector<float> taps;
        CHECK(rdsBandpassTaps(100000.0, taps) == 0);
        CHECK(taps.empty());
    }

    TEST_CASE("signal level tracks amplitude") {
        RdsDemod demod(200000.0);
        const double spb = 200000.0 / 1187.5;
        std::vector<float> samples = synthRds(pseudoBits(300, 11), spb, 0.0, 0.5f, 3, 0.0f);
        demodAll(demod, samples);
        CHECK(demod.signalLevel() == doctest::Approx(0.5f).epsilon(0.2));
    }

    TEST_CASE("recovers after a dropout") {
        const double sampleRate = 200000.0;
        const double spb = sampleRate / 1187.5;
        std::vector<bool> data = pseudoBits(500, 2024);
        std::vector<float> first = synthRds(data, spb, 0.0, 1.0f, 3, 0.0f);
        size_t cut = first.size() / 2;
        RdsDemod demod(sampleRate);
        bool bit = false;
        for (size_t i = 0; i < cut; i++) {
            demod.push(first[i], bit);
        }
        for (size_t i = 0; i < (size_t)spb * 4; i++) {
            demod.push(0.0f, bit);
        }
        std::vector<bool> tail;
        for (size_t i = cut; i < first.size(); i++) {
            if (demod.push(first[i], bit)) {
                tail.push_back(bit);
            }
        }
        CHECK(demod.locked());
        REQUIRE(tail.size() > 150);
        size_t cutBit = (size_t)((double)cut / spb);
        std::vector<bool> want(data.begin() + (long)cutBit, data.end());
        CHECK(tailMatches(tail, want, 100));
    }
}
