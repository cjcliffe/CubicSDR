// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"

#include <minimodem/fsk.h>
#include <minimodem/baudot.h>
#include <minimodem/databits.h>

#include "modules/modem/soundcard/RttyEngine.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {
const float RTTY_BAUD = 45.45f;
const float RTTY_MARK = 1585.0f;
const float RTTY_SPACE = 1415.0f;
const float RTTY_BW = 10.0f;
const float TEST_RATE = 8000.0f;

std::vector<unsigned char> encodeText(const std::string &text) {
    struct baudot_state enc;
    baudot_state_reset(&enc);
    enc.usos = 1;
    std::vector<unsigned char> codes;
    for (size_t i = 0; i < text.size(); i++) {
        unsigned int words[2] = {0, 0};
        int n = baudot_encode_st(&enc, words, text[i]);
        for (int k = 0; k < n; k++) {
            codes.push_back((unsigned char)(words[k] & 0x1F));
        }
    }
    return codes;
}

std::vector<float> synthRttyEx(const std::vector<unsigned char> &codes, float rate, float baud, float mark, float space, float noiseAmp = 0.02f, bool fade = false, float fadeHz = 1.7f) {
    float spb = rate / baud;
    struct Seg {
        float start;
        float len;
        int bit;
    };
    std::vector<Seg> segs;
    segs.push_back(Seg{0.0f, 1.0f, 1});
    float cur = 1.0f;
    for (size_t i = 0; i < codes.size(); i++) {
        segs.push_back(Seg{cur, 1.0f, 0});
        cur += 1.0f;
        for (int b = 0; b < 5; b++) {
            segs.push_back(Seg{cur, 1.0f, (codes[i] >> b) & 1});
            cur += 1.0f;
        }
        segs.push_back(Seg{cur, 1.5f, 1});
        cur += 1.5f;
    }
    segs.push_back(Seg{cur, 2.0f, 1});
    cur += 2.0f;
    std::vector<float> out((size_t)(cur * spb + 0.5f), 0.0f);
    double phase = 0.0;
    uint32_t lcg = 777;
    size_t segIdx = 0;
    for (size_t n = 0; n < out.size(); n++) {
        float t = (float)n / spb;
        while (segIdx + 1 < segs.size() && t >= segs[segIdx].start + segs[segIdx].len) {
            segIdx++;
        }
        double freq = segs[segIdx].bit ? mark : space;
        phase += 2.0 * 3.141592653589793 * freq / rate;
        lcg = lcg * 1664525u + 1013904223u;
        float noise = ((float)(lcg >> 8) / 8388608.0f - 1.0f) * noiseAmp;
        float gain = fade ? (0.65f + 0.35f * (float)sin(2.0 * 3.141592653589793 * (double)fadeHz * (double)n / rate)) : 1.0f;
        out[n] = (float)(0.5 * gain * sin(phase)) + noise;
    }
    return out;
}

std::vector<float> synthRtty(const std::vector<unsigned char> &codes) {
    return synthRttyEx(codes, TEST_RATE, RTTY_BAUD, RTTY_MARK, RTTY_SPACE);
}

std::string runEngine(RttyEngine &engine, const std::vector<float> &samples, size_t block) {
    std::string out;
    std::string chunk;
    for (size_t ofs = 0; ofs < samples.size(); ofs += block) {
        size_t n = samples.size() - ofs > block ? block : samples.size() - ofs;
        chunk.clear();
        engine.process(samples.data() + ofs, n, chunk);
        out += chunk;
    }
    return out;
}
}

TEST_SUITE("RttyDecode") {
    TEST_CASE("plan rejects out-of-range tones") {
        fsk_plan *bad = fsk_plan_new(TEST_RATE, RTTY_MARK, 9000.0f, RTTY_BW);
        CHECK(bad == nullptr);
        fsk_plan *plan = fsk_plan_new(TEST_RATE, RTTY_MARK, RTTY_SPACE, RTTY_BW);
        REQUIRE(plan != nullptr);
        CHECK(plan->nbands == 401);
        CHECK(plan->b_mark == 159);
        CHECK(plan->b_space == 142);
        fsk_plan_destroy(plan);
    }

    TEST_CASE("bit mags ignore previous longer windows") {
        fsk_plan *plan = fsk_plan_new(12000.0f, 1275.0f, 1105.0f, RTTY_BW);
        REQUIRE(plan != nullptr);
        fsk_plan *fresh = fsk_plan_new(12000.0f, 1275.0f, 1105.0f, RTTY_BW);
        REQUIRE(fresh != nullptr);
        std::vector<float> markTone(264);
        std::vector<float> spaceTone(264);
        for (size_t n = 0; n < markTone.size(); n++) {
            markTone[n] = (float)(0.5 * sin(2.0 * 3.141592653589793 * 1275.0 * (double)n / 12000.0));
            spaceTone[n] = (float)(0.5 * sin(2.0 * 3.141592653589793 * 1105.0 * (double)n / 12000.0));
        }
        float mm = 0.0f;
        float ms = 0.0f;
        float fm = 0.0f;
        float fs = 0.0f;
        fsk_bit_mags(plan, spaceTone.data(), 264, &mm, &ms);
        fsk_bit_mags(plan, markTone.data(), 160, &mm, &ms);
        fsk_bit_mags(fresh, markTone.data(), 160, &fm, &fs);
        CHECK(mm == doctest::Approx(fm));
        CHECK(ms == doctest::Approx(fs));
        fsk_plan_destroy(plan);
        fsk_plan_destroy(fresh);
    }

    TEST_CASE("baudot state keeps independent shift") {
        struct baudot_state a;
        baudot_state_reset(&a);
        a.usos = 1;
        struct baudot_state b;
        baudot_state_reset(&b);
        b.usos = 1;
        char ch = 0;
        CHECK(baudot_decode_st(&a, &ch, 0x0A) == 1);
        CHECK(ch == 'R');
        CHECK(baudot_decode_st(&a, &ch, 0x1B) == 0);
        CHECK(baudot_decode_st(&a, &ch, 0x17) == 1);
        CHECK(ch == '1');
        CHECK(baudot_decode_st(&b, &ch, 0x17) == 1);
        CHECK(ch == 'Q');
    }

    TEST_CASE("legacy baudot api still works") {
        databits_decode_baudot(nullptr, 0, 0, 0);
        char out[2] = {0, 0};
        CHECK(databits_decode_baudot(out, sizeof(out), 0x0A, 5) == 1);
        CHECK(out[0] == 'R');
    }

    TEST_CASE("rtty round trip is exact") {
        std::vector<unsigned char> codes = encodeText("RYRY 123");
        REQUIRE(codes.size() > 0);
        std::vector<float> samples = synthRtty(codes);
        fsk_plan *plan = fsk_plan_new(TEST_RATE, RTTY_MARK, RTTY_SPACE, RTTY_BW);
        REQUIRE(plan != nullptr);
        struct baudot_state st;
        baudot_state_reset(&st);
        st.usos = 1;
        float spb = TEST_RATE / RTTY_BAUD;
        unsigned int frameN = (unsigned int)(8.0f * spb + 0.5f);
        unsigned int tryMax = (unsigned int)(spb + 0.5f);
        unsigned int tryStep = (unsigned int)(spb / 4.0f + 0.5f);
        std::string text;
        for (size_t i = 0; i < codes.size(); i++) {
            size_t start = (size_t)((float)i * 7.5f * spb + 0.5f);
            REQUIRE(start + frameN + tryMax < samples.size());
            unsigned long long bits = 0;
            float ampl = 0.0f;
            unsigned int frameStart = 0;
            float conf = fsk_find_frame(plan, samples.data() + start, frameN, 0, tryMax, tryStep, 2.0f,
                "10ddddd1", &bits, &ampl, &frameStart);
            CHECK(conf > 0.0f);
            CHECK(frameStart == 0);
            CHECK(ampl > 0.2f);
            unsigned char code = (unsigned char)((bits >> 2) & 0x1F);
            CHECK(code == codes[i]);
            char ch = 0;
            if (baudot_decode_st(&st, &ch, code)) {
                text += ch;
            }
        }
        fsk_plan_destroy(plan);
        CHECK(text == "RYRY 123");
    }
}

TEST_SUITE("RttyEngine") {
    TEST_CASE("streams exact text across block splits") {
        std::vector<float> samples = synthRtty(encodeText("RYRY 123\r\nHELLO WORLD"));
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(RTTY_BAUD);
        engine.setShiftHz(170.0);
        engine.setMarkHz(RTTY_MARK);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "RYRY 123\r\nHELLO WORLD");
        CHECK(engine.carrier());
    }

    TEST_CASE("reacquires after a silence gap") {
        std::vector<float> first = synthRtty(encodeText("RYRY"));
        std::vector<float> gap(8000, 0.0f);
        std::vector<float> second = synthRtty(encodeText("TEST"));
        std::vector<float> samples = first;
        samples.insert(samples.end(), gap.begin(), gap.end());
        samples.insert(samples.end(), second.begin(), second.end());
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(RTTY_BAUD);
        engine.setShiftHz(170.0);
        engine.setMarkHz(RTTY_MARK);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "RYRYTEST");
        CHECK(engine.carrier());
    }

    TEST_CASE("auto mark finds off-default tones") {
        std::vector<unsigned char> codes = encodeText("RYRY");
        std::vector<float> samples = synthRttyEx(codes, TEST_RATE, RTTY_BAUD, 1275.0f, 1105.0f);
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(RTTY_BAUD);
        engine.setShiftHz(170.0);
        engine.setMarkHz(0.0);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "RYRY");
        CHECK(engine.carrier());
    }

    TEST_CASE("reverse decodes swapped tones") {
        std::vector<unsigned char> codes = encodeText("RYRY");
        std::vector<float> samples = synthRttyEx(codes, TEST_RATE, RTTY_BAUD, RTTY_SPACE, RTTY_MARK);
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(RTTY_BAUD);
        engine.setShiftHz(170.0);
        engine.setMarkHz(RTTY_MARK);
        engine.setReverse(true);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "RYRY");
    }

    TEST_CASE("decodes oddball baud and shift") {
        std::vector<unsigned char> codes = encodeText("RYRY");
        std::vector<float> fast = synthRttyEx(codes, TEST_RATE, 135.0f, RTTY_MARK, RTTY_SPACE);
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(135.0);
        engine.setShiftHz(170.0);
        engine.setMarkHz(RTTY_MARK);
        CHECK(runEngine(engine, fast, 1000) == "RYRY");
        std::vector<float> wide = synthRttyEx(codes, TEST_RATE, RTTY_BAUD, RTTY_MARK, 585.0f);
        RttyEngine engineWide;
        engineWide.setSampleRate(TEST_RATE);
        engineWide.setBaud(RTTY_BAUD);
        engineWide.setShiftHz(1000.0);
        engineWide.setMarkHz(RTTY_MARK);
        CHECK(runEngine(engineWide, wide, 1000) == "RYRY");
    }

    TEST_CASE("auto locks standard signal") {
        std::vector<float> samples = synthRtty(encodeText("RYRY 123"));
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(0.0);
        engine.setShiftHz(0.0);
        engine.setMarkHz(0.0);
        engine.setReverseAuto(true);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "RYRY 123");
        CHECK(engine.lockedBaud() == doctest::Approx(RTTY_BAUD));
        CHECK(engine.lockedShiftHz() == doctest::Approx(170.0));
        CHECK(!engine.lockedReverse());
    }

    TEST_CASE("auto locks oddball reversed signal") {
        std::vector<unsigned char> codes = encodeText("HELLO WORLD");
        std::vector<float> samples = synthRttyEx(codes, TEST_RATE, 75.0f, 735.0f, 1585.0f);
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(0.0);
        engine.setShiftHz(0.0);
        engine.setMarkHz(0.0);
        engine.setReverseAuto(true);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "HELLO WORLD");
        CHECK(engine.lockedBaud() == doctest::Approx(75.0));
        CHECK(engine.lockedShiftHz() == doctest::Approx(850.0));
        CHECK(engine.lockedReverse());
    }

    TEST_CASE("baud auto pins shift mark and polarity") {
        std::vector<float> samples = synthRttyEx(encodeText("RYRY 1234"), TEST_RATE, 75.0f, RTTY_MARK, RTTY_SPACE);
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(0.0);
        engine.setShiftHz(170.0);
        engine.setMarkHz(RTTY_MARK);
        engine.setReverseAuto(false);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "RYRY 1234");
        CHECK(engine.lockedBaud() == doctest::Approx(75.0));
        CHECK(engine.lockedShiftHz() == doctest::Approx(170.0));
        CHECK(!engine.lockedReverse());
    }

    TEST_CASE("shift auto pins baud mark and polarity") {
        std::vector<float> samples = synthRttyEx(encodeText("RYRY 1234"), TEST_RATE, RTTY_BAUD, RTTY_MARK, 1160.0f);
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(RTTY_BAUD);
        engine.setShiftHz(0.0);
        engine.setMarkHz(RTTY_MARK);
        engine.setReverseAuto(false);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "RYRY 1234");
        CHECK(engine.lockedBaud() == doctest::Approx(RTTY_BAUD));
        CHECK(engine.lockedShiftHz() == doctest::Approx(425.0));
        CHECK(!engine.lockedReverse());
    }

    TEST_CASE("reverse auto pins baud shift and mark") {
        std::vector<float> samples = synthRttyEx(encodeText("RYRY 1234"), TEST_RATE, RTTY_BAUD, RTTY_SPACE, RTTY_MARK);
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(RTTY_BAUD);
        engine.setShiftHz(170.0);
        engine.setMarkHz(RTTY_MARK);
        engine.setReverseAuto(true);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "RYRY 1234");
        CHECK(engine.lockedReverse());
    }

    TEST_CASE("manual mark anchors auto baud shift and polarity") {
        std::vector<unsigned char> codes = encodeText("HELLO WORLD");
        std::vector<float> samples = synthRttyEx(codes, TEST_RATE, 75.0f, 425.0f, 1275.0f);
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(0.0);
        engine.setShiftHz(0.0);
        engine.setMarkHz(1275.0);
        engine.setReverseAuto(true);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out == "HELLO WORLD");
        CHECK(engine.lockedBaud() == doctest::Approx(75.0));
        CHECK(engine.lockedShiftHz() == doctest::Approx(850.0));
        CHECK(engine.lockedReverse());
    }

    TEST_CASE("auto locks every candidate baud at 12 kHz") {
        const double bauds[] = {45.45, 50.0, 75.0, 100.0, 135.0};
        for (size_t i = 0; i < sizeof(bauds) / sizeof(bauds[0]); i++) {
            SUBCASE(("baud " + std::to_string(bauds[i])).c_str()) {
                std::vector<float> samples = synthRttyEx(encodeText("RYRY 1234 TEST"), 12000.0f, (float)bauds[i], 1275.0f, 1105.0f);
                RttyEngine engine;
                engine.setSampleRate(12000.0);
                engine.setBaud(0.0);
                engine.setShiftHz(0.0);
                engine.setMarkHz(0.0);
                engine.setReverseAuto(true);
                std::string out = runEngine(engine, samples, 1000);
                CHECK(out == "RYRY 1234 TEST");
                CHECK(engine.lockedBaud() == doctest::Approx(bauds[i]));
                CHECK(engine.lockedShiftHz() == doctest::Approx(170.0));
                CHECK(!engine.lockedReverse());
            }
        }
    }

    TEST_CASE("auto tells 45.45 from 50 in noise and fading") {
        const double bauds[] = {45.45, 50.0};
        for (size_t i = 0; i < sizeof(bauds) / sizeof(bauds[0]); i++) {
            SUBCASE(("baud " + std::to_string(bauds[i])).c_str()) {
                std::vector<float> samples = synthRttyEx(encodeText("RYRY 1234"), 12000.0f, (float)bauds[i], 1275.0f, 1105.0f, 0.15f, true);
                RttyEngine engine;
                engine.setSampleRate(12000.0);
                engine.setBaud(0.0);
                engine.setShiftHz(0.0);
                engine.setMarkHz(0.0);
                engine.setReverseAuto(true);
                std::string out = runEngine(engine, samples, 1000);
                CHECK(engine.lockedBaud() == doctest::Approx(bauds[i]));
                CHECK(engine.lockedShiftHz() == doctest::Approx(170.0));
                CHECK(!engine.lockedReverse());
                REQUIRE(out.size() >= 4);
                CHECK(out.substr(0, 4) == "RYRY");
            }
        }
    }

    TEST_CASE("auto locks fluttered 50 baud stream") {
        std::vector<float> samples = synthRttyEx(encodeText("RYRY 1234"), 12000.0f, 50.0f, 1275.0f, 1105.0f, 0.15f, true, 9.0f);
        RttyEngine engine;
        engine.setSampleRate(12000.0);
        engine.setBaud(0.0);
        engine.setShiftHz(0.0);
        engine.setMarkHz(0.0);
        engine.setReverseAuto(true);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(engine.lockedBaud() == doctest::Approx(50.0));
        CHECK(engine.lockedShiftHz() == doctest::Approx(170.0));
        CHECK(!engine.lockedReverse());
        CHECK(!out.empty());
    }

    TEST_CASE("auto locks one of two signals without stalling") {
        std::vector<float> a = synthRttyEx(encodeText("RYRY 1234"), 12000.0f, 45.45f, 1275.0f, 1105.0f);
        std::vector<float> b = synthRttyEx(encodeText("HELLO WORLD"), 12000.0f, 50.0f, 2170.0f, 2000.0f);
        if (b.size() < a.size()) {
            b.resize(a.size(), 0.0f);
        } else {
            a.resize(b.size(), 0.0f);
        }
        for (size_t n = 0; n < a.size(); n++) {
            a[n] += 0.5f * b[n];
        }
        RttyEngine engine;
        engine.setSampleRate(12000.0);
        engine.setBaud(0.0);
        engine.setShiftHz(0.0);
        engine.setMarkHz(0.0);
        engine.setReverseAuto(true);
        std::string out = runEngine(engine, a, 1000);
        CHECK(engine.carrier());
        CHECK(engine.lockedBaud() == doctest::Approx(45.45));
        CHECK(out == "RYRY 1234");
    }

    TEST_CASE("wrong shift stays silent instead of garbage") {
        std::vector<float> samples = synthRtty(encodeText("RYRYRYRYRY"));
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(RTTY_BAUD);
        engine.setShiftHz(850.0);
        engine.setMarkHz(RTTY_MARK);
        std::string out = runEngine(engine, samples, 1000);
        CHECK(out.empty());
        CHECK(!engine.carrier());
    }

    TEST_CASE("silence and invalid tones stay silent") {
        RttyEngine fresh;
        std::string out;
        std::vector<float> quiet(2048, 0.0f);
        fresh.process(quiet.data(), quiet.size(), out);
        CHECK(out.empty());
        CHECK(!fresh.carrier());
        RttyEngine engine;
        engine.setSampleRate(TEST_RATE);
        engine.setBaud(RTTY_BAUD);
        engine.setShiftHz(170.0);
        engine.setMarkHz(RTTY_MARK);
        out = runEngine(engine, quiet, 1000);
        CHECK(out.empty());
        CHECK(!engine.carrier());
        engine.setMarkHz(7000.0);
        out = runEngine(engine, quiet, 1000);
        CHECK(out.empty());
        CHECK(!engine.carrier());
    }
}
