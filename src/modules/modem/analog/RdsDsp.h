// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// Windowed-sinc FIR isolating the 57 kHz RDS subcarrier: passband
// plus/minus 2 kHz, Hamming window, linear phase. Tap count scales
// with rate for a constant transition shape; the modem builds a
// liquid-dsp filter from these taps. Returns the tap count, or 0
// when the rate cannot carry the passband.
inline unsigned rdsBandpassTaps(double sampleRate, std::vector<float> &taps) {
    const double f1 = 55000.0 / sampleRate;
    const double f2 = 59000.0 / sampleRate;
    if (f1 <= 0.0 || f2 >= 0.5) {
        taps.clear();
        return 0;
    }
    unsigned count = (unsigned)(3.3 * sampleRate / 2500.0) | 1u;
    if (count < 63) {
        count = 63;
    }
    taps.resize(count);
    double mid = (double)(count - 1) * 0.5;
    double gain = 0.0;
    for (unsigned n = 0; n < count; n++) {
        double k = (double)n - mid;
        double hn;
        if (k == 0.0) {
            hn = 2.0 * (f2 - f1);
        } else {
            hn = (sin(2.0 * M_PI * f2 * k) - sin(2.0 * M_PI * f1 * k)) / (M_PI * k);
        }
        double w = 0.54 - 0.46 * cos(2.0 * M_PI * (double)n / (double)(count - 1));
        taps[n] = (float)(hn * w);
        gain += taps[n] * cos(2.0 * M_PI * 0.5 * (f1 + f2) * k);
    }
    if (gain != 0.0) {
        float inv = (float)(1.0 / gain);
        for (unsigned n = 0; n < count; n++) {
            taps[n] *= inv;
        }
    }
    return count;
}

// Pure RDS baseband demodulator: biphase symbol timing plus
// differential decode. The caller supplies real baseband samples
// (57 kHz coherent downconvert of the MPX, done modem-side with
// liquid-dsp); this class holds no liquid-dsp objects so the
// unit-test build can exercise it directly.
//
// Timing recovery keys on the biphase mid-bit transition, which a
// valid RDS stream guarantees every bit: zero crossings near the
// expected mid-bit phase steer a gated PLL, and an acquisition
// sweep slews the phase while transitions stay absent. Data bits
// compare consecutive first-half levels (change decodes 1); the
// invert flag flips the convention, and block sync tries both
// polarities, so either transmitter assignment decodes.
class RdsDemod {
public:
    explicit RdsDemod(double sampleRate = 200000.0, double bitRate = 1187.5) {
        setRates(sampleRate, bitRate);
    }

    void setRates(double sampleRate, double bitRate = 1187.5) {
        invSpb = bitRate / sampleRate;
        reset();
    }

    void reset() {
        mu = 0.0;
        corr = 0.0;
        sum0 = 0.0f;
        sum1 = 0.0f;
        prevX = 0.0f;
        prevMu = 0.0;
        havePrev = false;
        haveBit = false;
        prevFirst = false;
        invert = false;
        transHist = 0;
        transCount = 0;
        transTotal = 0;
        level = 0.0f;
    }

    void setInvertOutput(bool invertIn) {
        invert = invertIn;
    }

    // Push one baseband sample; returns true with bitOut set when a
    // bit period completes. The first bits after reset/relock are
    // unsettled (timing acquisition plus one differential latency).
    bool push(float x, bool &bitOut) {
        double step = invSpb * (1.0 + corr + acqRate());
        if (havePrev && ((prevX < 0.0f) != (x < 0.0f))) {
            double denom = fabs((double)prevX - (double)x);
            double frac = denom > 0.0 ? fabs((double)prevX) / denom : 0.5;
            if (frac < 0.0) {
                frac = 0.0;
            } else if (frac > 1.0) {
                frac = 1.0;
            }
            double crossMu = prevMu + frac * step;
            if (crossMu >= 1.0) {
                crossMu -= 1.0;
            }
            double err = crossMu - 0.5;
            if (err > 0.5) {
                err -= 1.0;
            } else if (err < -0.5) {
                err += 1.0;
            }
            if (err > -GATE && err < GATE) {
                mu -= PHASE_GAIN * err;
                corr -= FREQ_GAIN * err;
                if (corr > CORR_LIMIT) {
                    corr = CORR_LIMIT;
                } else if (corr < -CORR_LIMIT) {
                    corr = -CORR_LIMIT;
                }
            }
        }
        prevX = x;
        prevMu = mu;
        havePrev = true;

        if (mu < 0.5) {
            sum0 += x;
        } else {
            sum1 += x;
        }
        level += LEVEL_SMOOTH * (fabsf(x) - level);

        mu += step;
        if (mu < 1.0) {
            return false;
        }
        mu -= 1.0;
        bool first = sum0 >= 0.0f;
        bool second = sum1 >= 0.0f;
        sum0 = 0.0f;
        sum1 = 0.0f;
        bool transition = first != second;
        if (transTotal < TRANS_WINDOW) {
            transTotal++;
        } else if ((transHist >> (TRANS_WINDOW - 1)) & 1ULL) {
            transCount--;
        }
        transHist = (transHist << 1) | (transition ? 1ULL : 0ULL);
        if (transition) {
            transCount++;
        }
        bitOut = haveBit && ((first != prevFirst) != invert);
        prevFirst = first;
        haveBit = true;
        return true;
    }

    // Fraction of recent bit periods showing a mid-bit transition;
    // near 1.0 in lock, near 0.5 on noise.
    float transitionDensity() const {
        if (transTotal == 0) {
            return 0.0f;
        }
        return (float)transCount / (float)transTotal;
    }

    float signalLevel() const {
        return level;
    }

    bool locked() const {
        return transTotal >= TRANS_WINDOW && transitionDensity() >= LOCK_DENSITY;
    }

private:
    double acqRate() const {
        if (transTotal >= ACQ_BITS && transCount * 2 < transTotal) {
            return ACQ_SLEW;
        }
        return 0.0;
    }

    static constexpr double GATE = 0.25;
    static constexpr double PHASE_GAIN = 0.03;
    static constexpr double FREQ_GAIN = 0.0004;
    static constexpr double CORR_LIMIT = 0.01;
    static constexpr double ACQ_SLEW = 0.02;
    static constexpr unsigned TRANS_WINDOW = 64;
    static constexpr unsigned ACQ_BITS = 16;
    static constexpr float LOCK_DENSITY = 0.9f;
    static constexpr float LEVEL_SMOOTH = 1.0f / 512.0f;

    double invSpb = 1187.5 / 200000.0;
    double mu = 0.0;
    double corr = 0.0;
    float sum0 = 0.0f;
    float sum1 = 0.0f;
    float prevX = 0.0f;
    double prevMu = 0.0;
    bool havePrev = false;
    bool haveBit = false;
    bool prevFirst = false;
    bool invert = false;
    unsigned long long transHist = 0;
    unsigned transCount = 0;
    unsigned transTotal = 0;
    float level = 0.0f;
};
