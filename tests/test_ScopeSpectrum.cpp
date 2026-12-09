// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "viewmodel/ScopeSpectrum.h"

TEST_SUITE("ScopeSpectrum") {
    TEST_CASE("equal rates keep every bin") {
        CHECK(scopeSpectrumOutSize(512, 44100, 44100) == 512);
    }

    TEST_CASE("lower output rate keeps the low bins") {
        CHECK(scopeSpectrumOutSize(512, 22050, 44100) == 256);
        CHECK(scopeSpectrumOutSize(512, 30000, 44100) == 348);
    }

    TEST_CASE("higher output rate never exceeds the bin count") {
        CHECK(scopeSpectrumOutSize(512, 44100, 22050) == 512);
        CHECK(scopeSpectrumOutSize(512, 48000, 8000) == 512);
    }

    TEST_CASE("degenerate rates stay in range") {
        CHECK(scopeSpectrumOutSize(512, 44100, 0) == 512);
        CHECK(scopeSpectrumOutSize(512, 1, 44100) == 1);
        CHECK(scopeSpectrumOutSize(0, 44100, 22050) == 0);
    }

    TEST_CASE("fft size tracks the input rate") {
        CHECK(scopeSpectrumFftSize(8000) == 1024);
        CHECK(scopeSpectrumFftSize(16000) == 2048);
        CHECK(scopeSpectrumFftSize(22050) == 4096);
        CHECK(scopeSpectrumFftSize(44100) == 8192);
        CHECK(scopeSpectrumFftSize(48000) == 8192);
        CHECK(scopeSpectrumFftSize(88200) == 16384);
        CHECK(scopeSpectrumFftSize(96000) == 16384);
    }

    TEST_CASE("fft size stays in range") {
        CHECK(scopeSpectrumFftSize(4000) == 1024);
        CHECK(scopeSpectrumFftSize(192000) == 16384);
        CHECK(scopeSpectrumFftSize(0) == 1024);
        CHECK(scopeSpectrumFftSize(-1) == 1024);
    }

    TEST_CASE("point x spans the full range") {
        CHECK(scopePointX(0, 57) == 0.0);
        CHECK(scopePointX(56, 57) == 1.0);
        CHECK(scopePointX(1, 3) == 0.5);
        CHECK(scopePointX(0, 1) == 0.0);
        CHECK(scopePointX(5, 1) == 0.0);
    }

    TEST_CASE("resample identity reproduces every bin") {
        double values[] = {0.0, 2.5, -1.0, 8.0};
        float out[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        scopeResampleLinear(values, 4, 4, out);
        CHECK(out[0] == 0.0f);
        CHECK(out[1] == 2.5f);
        CHECK(out[2] == -1.0f);
        CHECK(out[3] == 8.0f);
    }

    TEST_CASE("resample upsample hits midpoints") {
        double values[] = {0.0, 10.0, 20.0};
        float out[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        scopeResampleLinear(values, 3, 5, out);
        CHECK(out[0] == 0.0f);
        CHECK(out[1] == 5.0f);
        CHECK(out[2] == 10.0f);
        CHECK(out[3] == 15.0f);
        CHECK(out[4] == 20.0f);
    }

    TEST_CASE("resample downsample spans first to last") {
        double values[] = {0.0, 10.0, 20.0, 30.0};
        float out[2] = {0.0f, 0.0f};
        scopeResampleLinear(values, 4, 2, out);
        CHECK(out[0] == 0.0f);
        CHECK(out[1] == 30.0f);
        float out3[3] = {0.0f, 0.0f, 0.0f};
        scopeResampleLinear(values, 4, 3, out3);
        CHECK(out3[0] == 0.0f);
        CHECK(out3[1] == 15.0f);
        CHECK(out3[2] == 30.0f);
    }

    TEST_CASE("resample single bin stays flat") {
        double values[] = {7.0};
        float out[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        scopeResampleLinear(values, 1, 4, out);
        CHECK(out[0] == 7.0f);
        CHECK(out[1] == 7.0f);
        CHECK(out[2] == 7.0f);
        CHECK(out[3] == 7.0f);
    }

    TEST_CASE("resample degenerate stays in range") {
        double values[] = {4.0};
        float out[3] = {9.0f, 9.0f, 9.0f};
        scopeResampleLinear(values, 0, 3, out);
        CHECK(out[0] == 0.0f);
        CHECK(out[1] == 0.0f);
        CHECK(out[2] == 0.0f);
        scopeResampleLinear(values, 1, 0, out);
        scopeResampleLinear(nullptr, 1, 3, out);
        scopeResampleLinear(values, 1, 3, nullptr);
    }
}
