// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace cwdetail {

const double TWO_PI = 6.28318530717958647692;

// Envelope levels below this are treated as silence.
const double ENV_FLOOR = 1.0e-5;

// Required ratio between tone and noise envelope (about 12 dB).
const double MIN_SNR = 4.0;

// Key-down / key-up thresholds as a fraction of the noise-to-peak span.
const double KEY_DOWN_LEVEL = 0.6;
const double KEY_UP_LEVEL = 0.4;

// Envelope samples above this multiple of the noise level look like signal
// and move the noise level only slowly. Faded marks that stay below the
// key-down threshold would otherwise be averaged into the noise level,
// which raises the threshold and shuts the detector until the signal ends.
const double NOISE_OUTLIER = 3.0;
const double NOISE_OUTLIER_RATE = 0.1;

const size_t MAX_SYMBOLS = 10;

const double AUTO_MIN_WPM = 5.0;
const double AUTO_MAX_WPM = 60.0;
const size_t EST_HISTORY = 16;
const size_t EST_MIN_MARKS = 6;
const size_t EST_MIN_PER_CLUSTER = 2;
const size_t EST_MIN_GAPS = 3;
const double EST_SPLIT_RATIO = 1.6;
const double EST_DASH_RATIO_MIN = 2.0;
const double EST_DASH_RATIO_MAX = 4.5;
const double EST_SMOOTHING = 0.25;
// Glitch length limit in seconds while no estimate exists yet.
const double EST_SEED_MAX_GLITCH = 0.010;

// Keying duty below this never acquires in automatic mode. Noise marks
// are sparse against this; conversational keying sits far above it.
const double KEYING_DUTY_MIN = 0.15;
const double KEYING_DUTY_WINDOW = 3.0;

struct MorseCode {
    const char *code;
    const char *text;
};

const MorseCode MORSE_TABLE[] = {
    {".-", "A"},      {"-...", "B"},    {"-.-.", "C"},    {"-..", "D"},     {".", "E"},
    {"..-.", "F"},    {"--.", "G"},     {"....", "H"},    {"..", "I"},      {".---", "J"},
    {"-.-", "K"},     {".-..", "L"},    {"--", "M"},      {"-.", "N"},      {"---", "O"},
    {".--.", "P"},    {"--.-", "Q"},    {".-.", "R"},     {"...", "S"},     {"-", "T"},
    {"..-", "U"},     {"...-", "V"},    {".--", "W"},     {"-..-", "X"},    {"-.--", "Y"},
    {"--..", "Z"},
    {"-----", "0"},   {".----", "1"},   {"..---", "2"},   {"...--", "3"},   {"....-", "4"},
    {".....", "5"},   {"-....", "6"},   {"--...", "7"},   {"---..", "8"},   {"----.", "9"},
    {".-.-.-", "."},  {"--..--", ","},  {"..--..", "?"},  {".----.", "'"},  {"-.-.--", "!"},
    {"-..-.", "/"},   {"-.--.", "<KN>"}, {"-.--.-", ")"},  {".-...", "&"},   {"---...", ":"},
    {"-.-.-.", ";"},  {"-...-", "="},   {".-.-.", "+"},   {"-....-", "-"},  {"..--.-", "_"},
    {".-..-.", "\""}, {"...-..-", "$"}, {".--.-.", "@"},  {"...-.-", "<SK>"},
};

inline uint64_t toSamples(double samples) {
    if (samples < 1.0) {
        return 1;
    }
    return (uint64_t)std::llround(samples);
}

// Longest mark or gap used as speed evidence: a slow dash with some margin.
// Longer key-down is a carrier, longer key-up is a pause.
inline double maxEvidenceLen(double sampleRate) {
    return 1.5 * 3.0 * sampleRate * 1.2 / AUTO_MIN_WPM;
}

inline double mean(const std::vector<double> &v, size_t begin, size_t end) {
    double sum = 0.0;
    for (size_t i = begin; i < end; i++) {
        sum += v[i];
    }
    return sum / (double)(end - begin);
}

} // namespace cwdetail

// Morse code ('.' and '-') to text; unknown codes read "*".
inline const char *cwLookup(const std::string &symbols) {
    for (const cwdetail::MorseCode &entry : cwdetail::MORSE_TABLE) {
        if (symbols == entry.code) {
            return entry.text;
        }
    }
    return "*";
}

// Streaming Morse (CW) decoder for the demodulated beep tone. It detects a
// single audio tone, measures key-down and key-up durations in samples and
// turns them into text. The dot length comes from the manual speed or, in
// automatic mode, from recent mark and gap durations. All state persists
// across process() calls, so input may be split at any sample boundary.
//
// A character is emitted once the following silence exceeds two and a
// half dot lengths, and one space once it exceeds five.
class CwDecoder {
public:
    explicit CwDecoder(double sampleRate = 48000.0, double toneHz = 650.0, double wpm = 20.0)
        : mSampleRate(sampleRate), mToneHz(toneHz), mWpm(wpm), mAutoWpm(false) {
        configure();
    }

    // Appends the text decoded from these samples to out.
    void process(const float *samples, size_t count, std::string &out) {
        for (size_t i = 0; i < count; i++) {
            updateTiming(detect(samples[i]), out);
        }
    }

    // Starts a new stream: drops detector state, any partial character and
    // the speed evidence. Tone, manual speed and automatic mode are kept.
    void reset() {
        mPhase = 0.0;
        std::fill(mRing.begin(), mRing.end(), std::complex<double>(0.0, 0.0));
        mRingPos = 0;
        mRingFill = 0;
        mSum = std::complex<double>(0.0, 0.0);
        mNoise = 0.0;
        mPeak = 0.0;
        mNoiseCount = 0;
        mKeyDown = false;
        mDuty = 0.0;

        mMarkLen = 0;
        mSpaceLen = 0;
        mGapLen = 0;
        mInMark = false;
        mMarkPending = false;
        mWordPending = false;
        mSymbols.clear();

        mHaveElement = false;
        mMarks.clear();
        mGaps.clear();
        mEstDot = 0.0;
        selectTiming();
    }

    // Each of these resets the decoder when the value changes.
    void setSampleRate(double sampleRate) {
        if (sampleRate != mSampleRate) {
            mSampleRate = sampleRate;
            configure();
        }
    }

    void setTone(double toneHz) {
        if (toneHz != mToneHz) {
            mToneHz = toneHz;
            configure();
        }
    }

    void setWpm(double wpm) {
        if (wpm != mWpm) {
            mWpm = wpm;
            configure();
        }
    }

    // Uses the estimated speed instead of the manual one; the manual speed
    // applies until an estimate exists. Switching keeps the evidence.
    void setAutoWpm(bool enabled) {
        if (enabled != mAutoWpm) {
            mAutoWpm = enabled;
            selectTiming();
        }
    }

    double sampleRate() const { return mSampleRate; }
    double tone() const { return mToneHz; }
    double wpm() const { return mWpm; }
    bool autoWpm() const { return mAutoWpm; }

    // Estimated speed, or 0 while the evidence is insufficient.
    double estimatedWpm() const {
        if (mEstDot <= 0.0) {
            return 0.0;
        }
        return mSampleRate * 1.2 / mEstDot;
    }

    // Fraction of recent time spent key-down; gates automatic acquisition.
    double dutyCycle() const {
        return mDuty;
    }

private:
    void configure() {
        mToneHz = std::max(0.0, std::min(mToneHz, mSampleRate / 2.0));
        mWpm = std::max(1.0, std::min(mWpm, 100.0));

        // PARIS timing: one dot is 1.2 / WPM seconds.
        const double dot = mSampleRate * 1.2 / mWpm;

        // 10 ms (100 Hz wide) moving average, shorter only for very fast Morse.
        mRing.assign(cwdetail::toSamples(std::min(dot / 2.0, mSampleRate / 100.0)),
            std::complex<double>(0.0, 0.0));
        mPhaseInc = cwdetail::TWO_PI * mToneHz / mSampleRate;
        mNoiseAlpha = 1.0 / (0.25 * mSampleRate);
        mPeakDecay = 1.0 / (2.0 * mSampleRate);
        mDutyAlpha = 1.0 / (cwdetail::KEYING_DUTY_WINDOW * mSampleRate);

        reset();
    }

    void selectTiming() {
        if (mAutoWpm && mEstDot > 0.0) {
            applyTiming(mEstDot, mEstDot / 4.0);
            return;
        }

        const double dot = mSampleRate * 1.2 / mWpm;
        double minLen = dot / 4.0;

        // A slow manual setting must not merge the elements auto mode measures.
        if (mAutoWpm) {
            minLen = std::min(minLen, cwdetail::EST_SEED_MAX_GLITCH * mSampleRate);
        }

        applyTiming(dot, minLen);
    }

    void applyTiming(double dot, double minLen) {
        mPeakAttack = 1.0 / dot;
        mMinLen = cwdetail::toSamples(minLen);
        mDashLen = cwdetail::toSamples(2.0 * dot);
        mMaxMarkLen = cwdetail::toSamples(10.0 * dot);
        mCharGap = cwdetail::toSamples(2.5 * dot);
        mWordGap = cwdetail::toSamples(5.0 * dot);
    }

    bool detect(float sample) {
        using namespace cwdetail;
        const double x = (double)sample;
        const std::complex<double> v(x * std::cos(mPhase), -x * std::sin(mPhase));

        mPhase += mPhaseInc;
        if (mPhase >= TWO_PI) {
            mPhase -= TWO_PI;
        }

        mSum += v - mRing[mRingPos];
        mRing[mRingPos] = v;
        if (++mRingPos == mRing.size()) {
            // Recalculated once per window so rounding errors cannot accumulate.
            mRingPos = 0;
            mSum = std::complex<double>(0.0, 0.0);
            for (const std::complex<double> &r : mRing) {
                mSum += r;
            }
        }

        if (mRingFill < mRing.size()) {
            mRingFill++;
            return false;
        }

        const double env = std::abs(mSum) / (double)mRing.size();

        // While the key is down the envelope is the signal level, so the peak
        // follows it down too; otherwise a fade leaves the peak far above the
        // faded marks and the key-down threshold never opens.
        if (env > mPeak || mKeyDown) {
            mPeak += (env - mPeak) * mPeakAttack;
        } else {
            mPeak += (mNoise - mPeak) * mPeakDecay;
        }

        if (!mKeyDown) {
            // Plain average until the time constant is reached, then EMA.
            mNoiseCount++;
            const double rate = (env > NOISE_OUTLIER * mNoise) ? NOISE_OUTLIER_RATE * mNoiseAlpha : mNoiseAlpha;
            const double alpha = std::max(rate, 1.0 / (double)mNoiseCount);
            mNoise += (env - mNoise) * alpha;
        }

        // The noise level follows the envelope until key-down, while the peak
        // rises only over about one dot. Checking the SNR on the peak alone
        // lets the noise level absorb a fast first element so the key never
        // goes down; the current envelope may open the gate on its own.
        const double level = std::max(env, mPeak);
        const double span = mPeak - mNoise;
        if (mKeyDown) {
            mKeyDown = env > mNoise + KEY_UP_LEVEL * span;
        } else {
            mKeyDown = level > ENV_FLOOR && level > MIN_SNR * mNoise && env > mNoise + KEY_DOWN_LEVEL * span;
        }

        return mKeyDown;
    }

    void updateTiming(bool keyDown, std::string &out) {
        mDuty += ((keyDown ? 1.0 : 0.0) - mDuty) * mDutyAlpha;
        if (keyDown) {
            if (!mInMark) {
                mInMark = true;
                if (mMarkPending) {
                    // Dropout too short to be a gap; continue the previous mark.
                    mMarkLen += mSpaceLen;
                    mGapLen -= mSpaceLen;
                    mMarkPending = false;
                } else {
                    mMarkLen = 0;
                }
                mSpaceLen = 0;
            }
            mMarkLen++;
            return;
        }

        if (mInMark) {
            mInMark = false;
            mMarkPending = true;
            mSpaceLen = 0;
        }
        mSpaceLen++;
        mGapLen++;

        if (mMarkPending) {
            if (mSpaceLen < mMinLen) {
                return;
            }
            mMarkPending = false;
            classifyMark();
        }

        if (!mSymbols.empty() && mGapLen >= mCharGap) {
            out += cwLookup(mSymbols);
            mSymbols.clear();
            mWordPending = true;
        }

        if (mWordPending && mGapLen >= mWordGap) {
            out += ' ';
            mWordPending = false;
        }
    }

    void classifyMark() {
        if (mMarkLen < mMinLen || (mAutoWpm && mDuty < cwdetail::KEYING_DUTY_MIN)) {
            // Noise spike, or no keying evidence in automatic mode; count it
            // as part of the surrounding silence.
            mGapLen += mMarkLen;
            return;
        }

        // Speed evidence; the gap is the silence before this mark.
        const double maxLen = cwdetail::maxEvidenceLen(mSampleRate);
        const double gap = (double)(mGapLen - mSpaceLen);
        const double len = (double)mMarkLen;

        if (mHaveElement && gap <= maxLen) {
            mGaps.push_back(gap);
            if (mGaps.size() > cwdetail::EST_HISTORY) {
                mGaps.pop_front();
            }
        }
        mHaveElement = len <= maxLen;
        if (mHaveElement && (mEstDot <= 0.0 || len <= 10.0 * mEstDot)) {
            mMarks.push_back(len);
            if (mMarks.size() > cwdetail::EST_HISTORY) {
                mMarks.pop_front();
            }
        }

        if (mMarkLen > mMaxMarkLen) {
            mSymbols.clear();
        } else if (mSymbols.size() <= cwdetail::MAX_SYMBOLS) {
            mSymbols += (mMarkLen < mDashLen) ? '.' : '-';
        }

        mGapLen = mSpaceLen;

        if (mHaveElement) {
            updateEstimate();
        }
    }

    void updateEstimate() {
        const double dot = estimateDot();
        if (dot <= 0.0) {
            return;
        }

        if (mEstDot <= 0.0) {
            mEstDot = dot;
        } else {
            mEstDot += (dot - mEstDot) * cwdetail::EST_SMOOTHING;
        }

        if (mAutoWpm) {
            selectTiming();
        }
    }

    // Marks split into a dot and a dash cluster at the largest ratio between
    // neighbouring sorted lengths. With both clusters about 3:1 apart, the
    // dot is fitted to both (dash = 3 dots). If all marks are alike they
    // could be dots or dashes, so the gaps decide: one-unit gaps about a
    // third of the mark length mean dashes, gaps similar to the mark length
    // mean dots. Returns 0 when the evidence is insufficient or inconsistent.
    double estimateDot() const {
        using namespace cwdetail;
        if (mMarks.size() < EST_MIN_MARKS) {
            return 0.0;
        }

        std::vector<double> marks(mMarks.begin(), mMarks.end());
        std::sort(marks.begin(), marks.end());

        size_t split = 0;
        double splitRatio = 1.0;
        for (size_t i = 1; i < marks.size(); i++) {
            const double ratio = marks[i] / marks[i - 1];
            if (ratio > splitRatio) {
                splitRatio = ratio;
                split = i;
            }
        }

        double dot = 0.0;
        if (splitRatio >= EST_SPLIT_RATIO) {
            const size_t nDots = split;
            const size_t nDashes = marks.size() - split;
            if (nDots < EST_MIN_PER_CLUSTER || nDashes < EST_MIN_PER_CLUSTER) {
                return 0.0;
            }

            const double dots = mean(marks, 0, split);
            const double dashes = mean(marks, split, marks.size());
            const double ratio = dashes / dots;
            if (ratio < EST_DASH_RATIO_MIN || ratio > EST_DASH_RATIO_MAX) {
                return 0.0;
            }

            dot = (dots * (double)nDots + dashes * (double)nDashes) / (double)(nDots + 3 * nDashes);
        } else {
            const double mark = mean(marks, 0, marks.size());
            size_t dotLike = 0;
            size_t dashLike = 0;

            for (const double gap : mGaps) {
                const double ratio = gap / mark;
                if (ratio >= 0.2 && ratio <= 0.5) {
                    dashLike++;
                } else if (ratio >= 0.6 && ratio <= 1.6) {
                    dotLike++;
                }
            }

            if (dashLike >= EST_MIN_GAPS) {
                dot = mark / 3.0;
            } else if (dotLike >= EST_MIN_GAPS) {
                dot = mark;
            } else {
                return 0.0;
            }
        }

        const double wpm = mSampleRate * 1.2 / dot;
        if (wpm < AUTO_MIN_WPM || wpm > AUTO_MAX_WPM) {
            return 0.0;
        }

        return dot;
    }

    double mSampleRate;
    double mToneHz;
    double mWpm;
    bool mAutoWpm;

    double mPhase;
    double mPhaseInc;
    std::vector<std::complex<double>> mRing;
    size_t mRingPos;
    size_t mRingFill;
    std::complex<double> mSum;
    double mNoise;
    double mPeak;
    uint64_t mNoiseCount;
    double mNoiseAlpha;
    double mPeakAttack;
    double mPeakDecay;
    double mDutyAlpha;
    double mDuty;
    bool mKeyDown;

    // Morse timing, all in samples.
    uint64_t mMinLen;
    uint64_t mDashLen;
    uint64_t mMaxMarkLen;
    uint64_t mCharGap;
    uint64_t mWordGap;
    uint64_t mMarkLen;
    uint64_t mSpaceLen;
    uint64_t mGapLen;
    bool mInMark;
    bool mMarkPending;
    bool mWordPending;
    std::string mSymbols;

    // Speed estimation, all in samples.
    bool mHaveElement;
    std::deque<double> mMarks;
    std::deque<double> mGaps;
    double mEstDot;
};
