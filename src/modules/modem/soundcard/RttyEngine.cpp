// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "RttyEngine.h"

#include <minimodem/databits.h>

#include <math.h>

namespace {
const float RTTY_BAND_WIDTH = 10.0f;
const float CONFIDENCE_THRESHOLD = 1.5f;
const float CONFIDENCE_SEARCH_LIMIT = 2.3f;
const float CARRIER_AUTODETECT_THRESHOLD = 0.001f;
const unsigned int MAX_NOCONFIDENCE = 20;
const float FRAME_OVERSCAN_BITS = 0.5f;
const int ANALYZE_STEPS = 3;
const int ANALYZE_STEPS_FINE = 8;
const char *EXPECT_BITS = "10ddddd1";
const double DEFAULT_MARK_HZ = 1585.0;
}

RttyEngine::RttyEngine()
    : mRate(0), mBaud(0), mShift(0), mMark(-1), mReverse(false), mPlan(nullptr), mCarrier(false), mCarrierBand(-1),
      mTrackAmplitude(0), mPeakConfidence(0), mNoConfidence(0), mSpb(0), mFrameN(0), mExpectN(0), mOverscan(0) {
    baudot_state_reset(&mBaudot);
    mBaudot.usos = 1;
}

RttyEngine::~RttyEngine() {
    if (mPlan != nullptr) {
        fsk_plan_destroy(mPlan);
    }
}

void RttyEngine::setSampleRate(double sampleRate) {
    if (sampleRate != mRate) {
        mRate = sampleRate;
        rebuild();
    }
}

void RttyEngine::setBaud(double baud) {
    if (baud != mBaud) {
        mBaud = baud;
        rebuild();
    }
}

void RttyEngine::setShiftHz(double shiftHz) {
    if (shiftHz != mShift) {
        mShift = shiftHz;
        rebuild();
    }
}

void RttyEngine::setMarkHz(double markHz) {
    if (markHz != mMark) {
        mMark = markHz;
        rebuild();
    }
}

void RttyEngine::setReverse(bool reverse) {
    if (reverse != mReverse) {
        mReverse = reverse;
        rebuild();
    }
}

void RttyEngine::setUsos(bool usos) {
    mBaudot.usos = usos ? 1 : 0;
}

void RttyEngine::rebuild() {
    if (mPlan != nullptr) {
        fsk_plan_destroy(mPlan);
        mPlan = nullptr;
    }
    if (mRate > 0.0 && mBaud > 0.0 && mShift > 0.0 && mMark >= 0.0) {
        double nominalMark = mMark > 0.0 ? mMark : DEFAULT_MARK_HZ;
        float space = (float)nominalMark - (float)mShift;
        float fmark = mReverse ? space : (float)nominalMark;
        float fspace = mReverse ? (float)nominalMark : space;
        mPlan = fsk_plan_new((float)mRate, fmark, fspace, RTTY_BAND_WIDTH);
    }
    mSpb = (mRate > 0.0 && mBaud > 0.0) ? (float)(mRate / mBaud) : 0.0f;
    mFrameN = (unsigned int)(mSpb * 7.5f + 0.5f);
    mExpectN = (unsigned int)(mSpb * 8.0f);
    mOverscan = (unsigned int)(mSpb * FRAME_OVERSCAN_BITS + 0.5f);
    if (mOverscan == 0) {
        mOverscan = 1;
    }
    reset();
}

void RttyEngine::reset() {
    mFifo.clear();
    baudot_state_reset(&mBaudot);
    dropCarrier();
}

bool RttyEngine::carrier() const {
    return mCarrier;
}

void RttyEngine::dropCarrier() {
    mCarrier = false;
    mCarrierBand = -1;
    mTrackAmplitude = 0.0f;
    mPeakConfidence = 0.0f;
    mNoConfidence = 0;
}

void RttyEngine::consume(size_t count) {
    if (count > mFifo.size()) {
        count = mFifo.size();
    }
    mFifo.erase(mFifo.begin(), mFifo.begin() + count);
}

void RttyEngine::process(const float *samples, size_t count, std::string &out) {
    if (mPlan == nullptr || samples == nullptr || count == 0 || mExpectN == 0) {
        return;
    }
    mFifo.insert(mFifo.end(), samples, samples + count);
    while (mFifo.size() >= mExpectN) {
        if (mMark <= 0.0 && mCarrierBand < 0) {
            unsigned int scanN = (unsigned int)mSpb;
            if (scanN > (unsigned int)mPlan->fftsize) {
                scanN = (unsigned int)mPlan->fftsize;
            }
            if (scanN == 0) {
                scanN = 1;
            }
            size_t i = 0;
            for (; i + scanN <= mFifo.size(); i += scanN) {
                mCarrierBand = fsk_detect_carrier(mPlan, mFifo.data() + i, scanN, CARRIER_AUTODETECT_THRESHOLD);
                if (mCarrierBand >= 0) {
                    break;
                }
            }
            size_t scanned = i + scanN;
            if (scanned > mFifo.size()) {
                scanned = mFifo.size();
            }
            if (mCarrierBand < 0) {
                consume(scanned);
                break;
            }
            int bShift = (int)(-(mShift + RTTY_BAND_WIDTH / 2.0) / RTTY_BAND_WIDTH);
            if (mReverse) {
                bShift *= -1;
            }
            int bSpace = mCarrierBand + bShift;
            if (bSpace < 1 || bSpace >= (int)mPlan->nbands) {
                mCarrierBand = -1;
                consume(scanned);
                continue;
            }
            fsk_set_tones_by_bandshift(mPlan, (unsigned int)mCarrierBand, bShift);
        }
        unsigned int tryMax = (unsigned int)((mCarrier ? mSpb * 0.75f : mSpb) + 0.5f) + mOverscan;
        unsigned int tryFirst = mCarrier ? mOverscan : 0;
        unsigned int tryStep = tryMax / ANALYZE_STEPS;
        if (tryStep == 0) {
            tryStep = 1;
        }
        unsigned long long bits = 0;
        float ampl = 0.0f;
        unsigned int frameStart = 0;
        float confidence = fsk_find_frame(mPlan, mFifo.data(), mExpectN, tryFirst, tryMax, tryStep,
            CONFIDENCE_SEARCH_LIMIT, EXPECT_BITS, &bits, &ampl, &frameStart);
        bool refine = false;
        if (ampl < mTrackAmplitude * 0.25f) {
            confidence = 0.0f;
        }
        if (confidence < mPeakConfidence * 0.75f) {
            refine = true;
            mPeakConfidence = 0.0f;
        }
        if (confidence <= CONFIDENCE_THRESHOLD) {
            if (++mNoConfidence > MAX_NOCONFIDENCE) {
                dropCarrier();
            }
            consume(tryMax);
            continue;
        }
        if (!mCarrier) {
            mCarrier = true;
            baudot_state_reset(&mBaudot);
            refine = true;
        }
        if (refine && confidence < INFINITY && tryStep > 1) {
            unsigned int fineStep = tryMax / ANALYZE_STEPS_FINE;
            if (fineStep == 0) {
                fineStep = 1;
            }
            unsigned long long bits2 = 0;
            float ampl2 = 0.0f;
            unsigned int frameStart2 = 0;
            float confidence2 = fsk_find_frame(mPlan, mFifo.data(), mExpectN, tryFirst, tryMax, fineStep,
                INFINITY, EXPECT_BITS, &bits2, &ampl2, &frameStart2);
            if (confidence2 > confidence) {
                bits = bits2;
                ampl = ampl2;
                frameStart = frameStart2;
            }
        }
        mTrackAmplitude = (mTrackAmplitude + ampl) / 2.0f;
        if (mPeakConfidence < confidence) {
            mPeakConfidence = confidence;
        }
        mNoConfidence = 0;
        consume(frameStart + mFrameN - mOverscan);
        bits = bits >> 1;
        unsigned char code = (unsigned char)bit_window(bits, 1, 5);
        char ch = 0;
        if (baudot_decode_st(&mBaudot, &ch, code)) {
            out += ch;
        }
    }
}
