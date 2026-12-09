// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <cmath>

constexpr unsigned int SCOPE_SPECTRUM_DISPLAY_BINS = 512;

inline unsigned int scopeSpectrumFftSize(int inputRate) {
    if (inputRate <= 0) {
        return 1024;
    }
    double want = (double)inputRate * 1024.0 / 8000.0;
    unsigned int size = 1024;
    while ((double)size < want && size < 16384) {
        size *= 2;
    }
    return size;
}

inline unsigned int scopeSpectrumOutSize(unsigned int binCount, int sampleRate, int inputRate) {
    if (binCount == 0 || inputRate <= 0) {
        return binCount;
    }
    if (sampleRate == inputRate) {
        return binCount;
    }
    double scaled = (double)binCount * ((double)sampleRate / (double)inputRate);
    if (scaled >= (double)binCount) {
        return binCount;
    }
    if (scaled < 1.0) {
        return 1;
    }
    return (unsigned int)floor(scaled);
}

inline double scopePointX(size_t index, size_t count) {
    if (count <= 1) {
        return 0.0;
    }
    return (double)index / (double)(count - 1);
}

inline void scopeResampleLinear(const double *values, unsigned int valueCount, unsigned int outCount, float *out) {
    if (outCount == 0 || out == nullptr || values == nullptr) {
        return;
    }
    if (valueCount == 0) {
        for (unsigned int i = 0; i < outCount; i++) {
            out[i] = 0.0f;
        }
        return;
    }
    if (valueCount == 1 || outCount == 1) {
        for (unsigned int i = 0; i < outCount; i++) {
            out[i] = (float)values[0];
        }
        return;
    }
    for (unsigned int i = 0; i < outCount; i++) {
        double pos = (double)i * (double)(valueCount - 1) / (double)(outCount - 1);
        auto i0 = (unsigned int)pos;
        if (i0 >= valueCount - 1) {
            out[i] = (float)values[valueCount - 1];
        } else {
            double u = pos - (double)i0;
            out[i] = (float)(values[i0] + (values[i0 + 1] - values[i0]) * u);
        }
    }
}
