// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"

#include <wsprd/wsprd.h>
#include <wsprd/wsprsim_utils.h>

#include "modules/modem/soundcard/WsprSlot.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {
const int WSPR_SAMPLES = 45000;
const int WSPR_SYMBOLS = 162;
const int WSPR_SYM_SAMPLES = 256;
const double WSPR_DF = 375.0 / 256.0;

std::vector<unsigned char> encodeSymbols(const std::string &text) {
    std::vector<char> hashtab(32768 * 13, 0);
    std::vector<char> loctab(32768 * 5, 0);
    std::vector<unsigned char> symbols(WSPR_SYMBOLS, 0);
    std::string message = text;
    CHECK(get_wspr_channel_symbols(&message[0], hashtab.data(), loctab.data(), symbols.data()) == 1);
    return symbols;
}

void synthSignal(const std::vector<unsigned char> &symbols, double baseHz, std::vector<float> &idat, std::vector<float> &qdat) {
    idat.assign(WSPR_SAMPLES, 0.0f);
    qdat.assign(WSPR_SAMPLES, 0.0f);
    double phase = 0.0;
    uint32_t lcg = 1234;
    for (int s = 0; s < WSPR_SYMBOLS; s++) {
        double freq = baseHz + symbols[s] * WSPR_DF;
        double step = 2.0 * 3.141592653589793 * freq / 375.0;
        for (int i = 0; i < WSPR_SYM_SAMPLES; i++) {
            phase += step;
            lcg = lcg * 1664525u + 1013904223u;
            float noise = ((float)(lcg >> 8) / 8388608.0f - 1.0f) * 0.05f;
            idat[s * WSPR_SYM_SAMPLES + i] = (float)(0.5 * cos(phase)) + noise;
            qdat[s * WSPR_SYM_SAMPLES + i] = (float)(0.5 * sin(phase)) + noise;
        }
    }
}

int decodeAudio(const std::vector<float> &idat, const std::vector<float> &qdat, std::vector<decoder_results> &out) {
    struct decoder_options options = {};
    options.freq = 14095600;
    options.npasses = 1;
    out.resize(MAX_UNIQUES);
    int nResults = 0;
    int rc = wspr_decode(const_cast<float *>(idat.data()), const_cast<float *>(qdat.data()), WSPR_SAMPLES, options,
        out.data(), &nResults);
    CHECK(rc == 0);
    return nResults;
}
}

TEST_SUITE("WsprDecode") {
    TEST_CASE("silence decodes nothing") {
        std::vector<float> idat(WSPR_SAMPLES, 0.0f);
        std::vector<float> qdat(WSPR_SAMPLES, 0.0f);
        std::vector<decoder_results> decodes;
        CHECK(decodeAudio(idat, qdat, decodes) == 0);
    }

    TEST_CASE("sim round trip is exact") {
        std::vector<unsigned char> symbols = encodeSymbols("K1JT FN42 37");
        std::vector<float> idat;
        std::vector<float> qdat;
        synthSignal(symbols, 1500.0, idat, qdat);
        std::vector<decoder_results> decodes;
        int nResults = decodeAudio(idat, qdat, decodes);
        bool found = false;
        for (int i = 0; i < nResults; i++) {
            if (std::string(decodes[i].call) == "K1JT" && std::string(decodes[i].loc) == "FN42"
                && std::string(decodes[i].pwr) == "37") {
                found = true;
                CHECK(std::fabs(decodes[i].freq - 14.0971) < 0.00001);
            }
        }
        CHECK(found);
    }

    TEST_CASE("slot accumulates across pushes") {
        WsprSlot slot;
        std::vector<float> zeros(15000, 0.0f);
        CHECK(slot.samplesAccumulated() == 0);
        CHECK(!slot.slotComplete());
        slot.pushIQ(zeros.data(), zeros.data(), 0);
        CHECK(slot.samplesAccumulated() == 0);
        slot.pushIQ(zeros.data(), zeros.data(), zeros.size());
        CHECK(slot.samplesAccumulated() == 15000);
        CHECK(!slot.slotComplete());
        slot.pushIQ(zeros.data(), zeros.data(), zeros.size());
        slot.pushIQ(zeros.data(), zeros.data(), zeros.size());
        CHECK(slot.samplesAccumulated() == (size_t)WSPR_SAMPLES);
        CHECK(slot.slotComplete());
        WsprSlotData data;
        CHECK(slot.takeSlot(data));
        CHECK(data.idat.size() == (size_t)WSPR_SAMPLES);
        CHECK(data.qdat.size() == (size_t)WSPR_SAMPLES);
        CHECK(slot.samplesAccumulated() == 0);
        CHECK(!slot.slotComplete());
        CHECK(!slot.takeSlot(data));
    }

    TEST_CASE("slot caps overfill") {
        WsprSlot slot;
        std::vector<float> zeros(50000, 0.0f);
        slot.pushIQ(zeros.data(), zeros.data(), zeros.size());
        CHECK(slot.samplesAccumulated() == (size_t)WSPR_SAMPLES);
        CHECK(slot.slotComplete());
        slot.reset();
        CHECK(slot.samplesAccumulated() == 0);
        CHECK(!slot.slotComplete());
    }

    TEST_CASE("decodeSlot rejects partial") {
        WsprSlot slot;
        WsprSlotData data;
        data.idat.assign(1000, 0.0f);
        data.qdat.assign(1000, 0.0f);
        std::vector<WsprMessage> messages;
        slot.decodeSlot(data, messages);
        CHECK(messages.empty());
    }

    TEST_CASE("engine round trip decodes") {
        std::vector<unsigned char> symbols = encodeSymbols("K1JT FN42 37");
        std::vector<float> idat;
        std::vector<float> qdat;
        synthSignal(symbols, 1500.0, idat, qdat);
        WsprSlot slot;
        size_t ofs = 0;
        while (ofs < idat.size()) {
            size_t chunk = idat.size() - ofs > 4096 ? 4096 : idat.size() - ofs;
            slot.pushIQ(idat.data() + ofs, qdat.data() + ofs, chunk);
            ofs += chunk;
        }
        CHECK(slot.slotComplete());
        WsprSlotData data;
        CHECK(slot.takeSlot(data));
        std::vector<WsprMessage> messages;
        slot.decodeSlot(data, messages);
        bool found = false;
        for (auto &message : messages) {
            if (message.text == "K1JT FN42 37") {
                found = true;
                CHECK(std::fabs(message.freqHz - 1500.0) < 10.0);
            }
        }
        CHECK(found);
    }
}
