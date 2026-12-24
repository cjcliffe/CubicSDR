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
const double NOMINAL_BAUD = 45.45;
const double NOMINAL_SHIFT_HZ = 170.0;
const double AUTO_BAUDS[] = {45.45, 50.0, 75.0, 100.0, 135.0};
const double AUTO_SHIFTS[] = {170.0, 425.0, 850.0};
const float LIVENESS_RATIO = 0.25f;
const float WINDOW_SILENCE_LEVEL = 0.002f;
const int MAX_SLIDES = 2;
}

RttyEngine::RttyEngine()
    : mRate(0), mBaud(0), mShift(0), mMark(-1), mReverse(false), mReverseAuto(true), mSlideCount(0), mLockBaud(NOMINAL_BAUD),
      mLockShift(NOMINAL_SHIFT_HZ), mLockReverse(false), mPlan(nullptr), mCarrier(false), mCarrierBand(-1),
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

void RttyEngine::setReverseAuto(bool enabled) {
    if (enabled != mReverseAuto) {
        mReverseAuto = enabled;
        rebuild();
    }
}

double RttyEngine::lockedBaud() const {
    return mLockBaud;
}

double RttyEngine::lockedShiftHz() const {
    return mLockShift;
}

bool RttyEngine::lockedReverse() const {
    return mLockReverse;
}

void RttyEngine::rebuild() {
    if (mPlan != nullptr) {
        fsk_plan_destroy(mPlan);
        mPlan = nullptr;
    }
    double cfgBaud = mBaud <= 0.0 ? NOMINAL_BAUD : mBaud;
    double cfgShift = mShift <= 0.0 ? NOMINAL_SHIFT_HZ : mShift;
    double cfgMark = mMark <= 0.0 ? DEFAULT_MARK_HZ : mMark;
    bool cfgReverse = mReverseAuto ? false : mReverse;
    if (mRate > 0.0 && cfgBaud > 0.0 && cfgShift > 0.0) {
        float space = (float)cfgMark - (float)cfgShift;
        float fmark = cfgReverse ? space : (float)cfgMark;
        float fspace = cfgReverse ? (float)cfgMark : space;
        mPlan = fsk_plan_new((float)mRate, fmark, fspace, RTTY_BAND_WIDTH);
    }
    mLockBaud = cfgBaud;
    mLockShift = cfgShift;
    mLockReverse = cfgReverse;
    mSpb = (mRate > 0.0 && cfgBaud > 0.0) ? (float)(mRate / cfgBaud) : 0.0f;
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
    mSlideCount = 0;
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

bool RttyEngine::frameTonesAlive(unsigned int frameStart, float spb) {
    unsigned int bitN = (unsigned int)(spb + 0.5f);
    if (bitN == 0 || bitN > (unsigned int)mPlan->fftsize) {
        return false;
    }
    float maxSpace = 0.0f;
    float sumMark = 0.0f;
    for (int b = 0; b < 8; b++) {
        unsigned int begin = frameStart + (unsigned int)(spb * (float)b + 0.5f);
        if (begin + bitN > mFifo.size()) {
            return false;
        }
        float magMark = 0.0f;
        float magSpace = 0.0f;
        fsk_bit_mags(mPlan, mFifo.data() + begin, bitN, &magMark, &magSpace);
        if (magSpace > maxSpace) {
            maxSpace = magSpace;
        }
        sumMark += magMark;
    }
    return maxSpace > LIVENESS_RATIO * (sumMark / 8.0f);
}

bool RttyEngine::confirmLock(unsigned int frameStart0, float spb) {
    unsigned int expectN = (unsigned int)(spb * 8.0f);
    unsigned int narrow = (unsigned int)(spb * 0.3f);
    if (narrow < 2) {
        narrow = 2;
    }
    unsigned int step = (unsigned int)(spb * 0.1f);
    if (step == 0) {
        step = 1;
    }
    for (int f = 1; f <= 2; f++) {
        unsigned int pred = frameStart0 + (unsigned int)(spb * 7.5f * (float)f + 0.5f);
        unsigned long long bits = 0;
        float ampl = 0.0f;
        unsigned int frameStart = 0;
        float confidence = fsk_find_frame(mPlan, mFifo.data(), expectN, pred, pred + narrow, step,
            INFINITY, EXPECT_BITS, &bits, &ampl, &frameStart);
        if (confidence <= CONFIDENCE_THRESHOLD || !frameTonesAlive(frameStart, spb)) {
            return false;
        }
    }
    return true;
}

bool RttyEngine::acquire() {
    double baudList[sizeof(AUTO_BAUDS) / sizeof(AUTO_BAUDS[0]) + 1];
    size_t nBaud = 0;
    if (mBaud <= 0.0) {
        for (size_t i = 0; i < sizeof(AUTO_BAUDS) / sizeof(AUTO_BAUDS[0]); i++) {
            baudList[nBaud++] = AUTO_BAUDS[i];
        }
    } else {
        baudList[nBaud++] = mBaud;
    }
    double shiftList[sizeof(AUTO_SHIFTS) / sizeof(AUTO_SHIFTS[0]) + 1];
    size_t nShift = 0;
    if (mShift <= 0.0) {
        for (size_t i = 0; i < sizeof(AUTO_SHIFTS) / sizeof(AUTO_SHIFTS[0]); i++) {
            shiftList[nShift++] = AUTO_SHIFTS[i];
        }
    } else {
        shiftList[nShift++] = mShift;
    }
    int revList[2];
    size_t nRev = 0;
    if (mReverseAuto) {
        revList[nRev++] = 0;
        revList[nRev++] = 1;
    } else {
        revList[nRev++] = mReverse ? 1 : 0;
    }
    size_t need = 0;
    float minSpb = 0.0f;
    for (size_t i = 0; i < nBaud; i++) {
        float spb = (float)(mRate / baudList[i]);
        if (minSpb == 0.0f || spb < minSpb) {
            minSpb = spb;
        }
        unsigned int expectN = (unsigned int)(spb * 8.0f);
        unsigned int frameN = (unsigned int)(spb * 7.5f + 0.5f);
        unsigned int confirmN = (unsigned int)(spb * 15.0f + 0.5f);
        unsigned int slackN = (unsigned int)(spb * 0.5f + 0.5f);
        size_t want = expectN + confirmN + frameN + slackN;
        if (want > need) {
            need = want;
        }
    }
    if (mFifo.size() < need || minSpb <= 0.0f) {
        return false;
    }
    int anchor = -1;
    size_t scanned = 0;
    if (mMark <= 0.0) {
        unsigned int scanN = (unsigned int)minSpb;
        if (scanN > (unsigned int)mPlan->fftsize) {
            scanN = (unsigned int)mPlan->fftsize;
        }
        if (scanN == 0) {
            scanN = 1;
        }
        for (size_t i = 0; i + scanN <= mFifo.size(); i += scanN) {
            anchor = fsk_detect_carrier(mPlan, mFifo.data() + i, scanN, CARRIER_AUTODETECT_THRESHOLD);
            scanned = i + scanN;
            if (anchor >= 0) {
                break;
            }
        }
        if (anchor < 0) {
            consume(scanned);
            return false;
        }
    }
    int manualMarkBand = (int)((mMark + RTTY_BAND_WIDTH / 2.0f) / RTTY_BAND_WIDTH);
    float best = 0.0f;
    bool anyPass = false;
    double winBaud = 0.0;
    double winShift = 0.0;
    bool winReverse = false;
    float winSpb = 0.0f;
    unsigned int winFrameStart = 0;
    for (size_t i = 0; i < nBaud; i++) {
        float spb = (float)(mRate / baudList[i]);
        unsigned int expectN = (unsigned int)(spb * 8.0f);
        unsigned int tryMax = (unsigned int)(spb * 7.5f + 0.5f);
        unsigned int tryStep = (unsigned int)(spb * 0.25f);
        if (tryStep == 0) {
            tryStep = 1;
        }
        for (size_t j = 0; j < nShift; j++) {
            int bWidth = (int)((shiftList[j] + RTTY_BAND_WIDTH / 2.0f) / RTTY_BAND_WIDTH);
            for (size_t k = 0; k < nRev; k++) {
                int r = revList[k];
                int markBand;
                int bSpace;
                if (mMark <= 0.0) {
                    markBand = anchor;
                    bSpace = markBand + (r == 1 ? bWidth : -bWidth);
                } else if (r == 1) {
                    bSpace = manualMarkBand;
                    markBand = bSpace - bWidth;
                } else {
                    markBand = manualMarkBand;
                    bSpace = markBand - bWidth;
                }
                if (markBand < 1 || markBand >= (int)mPlan->nbands) {
                    continue;
                }
                if (bSpace < 1 || bSpace >= (int)mPlan->nbands) {
                    continue;
                }
                fsk_set_tones_by_bandshift(mPlan, (unsigned int)markBand, bSpace - markBand);
                unsigned long long bits = 0;
                float ampl = 0.0f;
                unsigned int frameStart = 0;
                float confidence = fsk_find_frame(mPlan, mFifo.data(), expectN, 0, tryMax, tryStep,
                    INFINITY, EXPECT_BITS, &bits, &ampl, &frameStart);
                if (confidence > CONFIDENCE_THRESHOLD) {
                    anyPass = true;
                }
                if (confidence > best && confidence > CONFIDENCE_THRESHOLD
                    && frameTonesAlive(frameStart, spb)) {
                    best = confidence;
                    winBaud = baudList[i];
                    winShift = shiftList[j];
                    winReverse = r == 1;
                    winSpb = spb;
                    winFrameStart = frameStart;
                }
            }
        }
    }
    if (winBaud <= 0.0) {
        bool silence = !anyPass;
        if (silence) {
            if (mMark <= 0.0) {
                silence = anchor < 0;
            } else {
                float peak = 0.0f;
                for (size_t n = 0; n < mFifo.size(); n++) {
                    float v = fabsf(mFifo[n]);
                    if (v > peak) {
                        peak = v;
                    }
                }
                silence = peak < WINDOW_SILENCE_LEVEL;
            }
        }
        if (silence || ++mSlideCount > MAX_SLIDES) {
            mSlideCount = 0;
            consume(need);
        } else {
            consume(need / 4);
        }
        return false;
    }
    int winWidth = (int)((winShift + RTTY_BAND_WIDTH / 2.0) / RTTY_BAND_WIDTH);
    int winMark;
    int winSpace;
    if (mMark <= 0.0) {
        winMark = anchor;
        winSpace = winMark + (winReverse ? winWidth : -winWidth);
    } else if (winReverse) {
        winSpace = manualMarkBand;
        winMark = winSpace - winWidth;
    } else {
        winMark = manualMarkBand;
        winSpace = winMark - winWidth;
    }
    fsk_set_tones_by_bandshift(mPlan, (unsigned int)winMark, winSpace - winMark);
    if (!confirmLock(winFrameStart, winSpb)) {
        if (++mSlideCount > MAX_SLIDES) {
            mSlideCount = 0;
            consume(need);
        } else {
            consume(need / 4);
        }
        return false;
    }
    mLockBaud = winBaud;
    mLockShift = winShift;
    mLockReverse = winReverse;
    mSpb = winSpb;
    mFrameN = (unsigned int)(winSpb * 7.5f + 0.5f);
    mExpectN = (unsigned int)(winSpb * 8.0f);
    mOverscan = (unsigned int)(winSpb * FRAME_OVERSCAN_BITS + 0.5f);
    if (mOverscan == 0) {
        mOverscan = 1;
    }
    return true;
}

void RttyEngine::process(const float *samples, size_t count, std::string &out) {
    if (mPlan == nullptr || samples == nullptr || count == 0 || mExpectN == 0) {
        return;
    }
    mFifo.insert(mFifo.end(), samples, samples + count);
    bool trials = mBaud <= 0.0 || mShift <= 0.0 || mReverseAuto;
    while (mFifo.size() >= mExpectN) {
        if (trials && !mCarrier) {
            if (!acquire()) {
                break;
            }
        } else if (!trials && mMark <= 0.0 && mCarrierBand < 0) {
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
        if (mFifo.size() < mExpectN + tryMax) {
            break;
        }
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
        if (!frameTonesAlive(frameStart, mSpb)) {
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
