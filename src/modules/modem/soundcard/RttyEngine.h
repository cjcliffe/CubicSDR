// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <minimodem/fsk.h>
#include <minimodem/baudot.h>

#include <string>
#include <vector>

class RttyEngine {
public:
    RttyEngine();
    ~RttyEngine();

    RttyEngine(const RttyEngine &) = delete;
    RttyEngine &operator=(const RttyEngine &) = delete;

    void setSampleRate(double sampleRate);
    void setBaud(double baud);
    void setShiftHz(double shiftHz);
    void setMarkHz(double markHz);
    void setReverse(bool reverse);
    void setReverseAuto(bool enabled);
    void setUsos(bool usos);

    void process(const float *samples, size_t count, std::string &out);
    void reset();
    bool carrier() const;
    double lockedBaud() const;
    double lockedShiftHz() const;
    bool lockedReverse() const;

private:
    void rebuild();
    void dropCarrier();
    void consume(size_t count);
    bool acquire();
    bool confirmLock(unsigned int frameStart0, float spb);
    bool frameTonesAlive(unsigned int frameStart, float spb);

    double mRate;
    double mBaud;
    double mShift;
    double mMark;
    bool mReverse;
    bool mReverseAuto;
    int mSlideCount;
    double mLockBaud;
    double mLockShift;
    bool mLockReverse;
    fsk_plan *mPlan;
    struct baudot_state mBaudot;
    std::vector<float> mFifo;
    bool mCarrier;
    int mCarrierBand;
    float mTrackAmplitude;
    float mPeakConfidence;
    unsigned int mNoConfidence;
    float mSpb;
    unsigned int mFrameN;
    unsigned int mExpectN;
    unsigned int mOverscan;
};
