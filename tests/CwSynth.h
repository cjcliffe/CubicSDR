// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

// Synthetic CW audio for the decoder tests: a key timeline from text, then
// a keyed tone with noise and optional fading. Noise and jitter come from
// a local LCG so results match across standard libraries.
namespace cwsynth {

const double PI = 3.14159265358979323846;

struct Lcg {
    unsigned state;

    explicit Lcg(unsigned seed) : state(seed) {}

    double uniform() {
        state = state * 1103515245u + 12345u;
        return ((state >> 8) & 0xffffffu) / 16777216.0;
    }

    double gauss() {
        double u1 = std::max(uniform(), 1e-12);
        double u2 = uniform();
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * PI * u2);
    }
};

inline std::string encode(char c) {
    static const std::map<char, std::string> table = {
        {'A', ".-"},    {'B', "-..."},  {'C', "-.-."},  {'D', "-.."},   {'E', "."},
        {'F', "..-."},  {'G', "--."},   {'H', "...."},  {'I', ".."},    {'J', ".---"},
        {'K', "-.-"},   {'L', ".-.."},  {'M', "--"},    {'N', "-."},    {'O', "---"},
        {'P', ".--."},  {'Q', "--.-"},  {'R', ".-."},   {'S', "..."},   {'T', "-"},
        {'U', "..-"},   {'V', "...-"},  {'W', ".--"},   {'X', "-..-"},  {'Y', "-.--"},
        {'Z', "--.."},  {'0', "-----"}, {'1', ".----"}, {'2', "..---"}, {'3', "...--"},
        {'4', "....-"}, {'5', "....."}, {'6', "-...."}, {'7', "--..."}, {'8', "---.."},
        {'9', "----."}, {'.', ".-.-.-"}, {',', "--..--"}, {'?', "..--.."}, {'\'', ".----."},
        {'!', "-.-.--"}, {'/', "-..-."}, {'(', "-.--."}, {')', "-.--.-"}, {'&', ".-..."},
        {':', "---..."}, {';', "-.-.-."}, {'=', "-...-"}, {'+', ".-.-."}, {'-', "-....-"},
        {'_', "..--.-"}, {'"', ".-..-."}, {'$', "...-..-"}, {'@', ".--.-."},
    };
    auto it = table.find(c);
    return it == table.end() ? std::string() : it->second;
}

struct Segment {
    bool down;
    double ms;
};

struct Keying {
    double wpm = 20.0;
    // Uniform random length change per element, as a fraction.
    double jitter = 0.0;
    unsigned seed = 1;
    double leadMs = 500.0;
    double tailMs = 1500.0;
};

// Text may contain raw codes in square brackets, e.g. "[...-.-]".
inline std::vector<Segment> keying(const std::string &text, const Keying &opt) {
    std::vector<Segment> out;
    Lcg rng(opt.seed);
    double dot = 1200.0 / opt.wpm;
    auto len = [&](double units) {
        double j = opt.jitter > 0.0 ? 1.0 + opt.jitter * (2.0 * rng.uniform() - 1.0) : 1.0;
        return units * dot * j;
    };
    out.push_back({false, opt.leadMs});
    bool pendingWord = false;
    bool first = true;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == ' ') {
            pendingWord = !first;
            continue;
        }
        std::string code;
        if (text[i] == '[') {
            size_t end = text.find(']', i);
            code = text.substr(i + 1, end - i - 1);
            i = end;
        } else {
            code = encode(text[i]);
        }
        if (!first) {
            out.push_back({false, len(pendingWord ? 7.0 : 3.0)});
        }
        pendingWord = false;
        first = false;
        for (size_t k = 0; k < code.size(); k++) {
            if (k > 0) {
                out.push_back({false, len(1.0)});
            }
            out.push_back({true, len(code[k] == '.' ? 1.0 : 3.0)});
        }
    }
    out.push_back({false, opt.tailMs});
    return out;
}

struct Channel {
    double rate = 48000.0;
    double toneHz = 650.0;
    double amp = 0.5;
    double noiseRms = 0.0;
    unsigned seed = 1;
    // Slow sinusoidal fading (QSB): the level swings down by this fraction.
    double fadeDepth = 0.0;
    double fadePeriodMs = 2000.0;
};

// Keyed tone with 5 ms raised-cosine edges plus white Gaussian noise.
inline std::vector<float> audio(const std::vector<Segment> &timeline, const Channel &ch) {
    std::vector<float> out;
    Lcg rng(ch.seed);
    double ramp = 0.005 * ch.rate;
    double w = 2.0 * PI * ch.toneHz / ch.rate;
    double fadeW = 2.0 * PI / (ch.fadePeriodMs * ch.rate / 1000.0);
    size_t n = 0;
    for (size_t i = 0; i < timeline.size(); i++) {
        size_t count = (size_t)std::lround(timeline[i].ms * ch.rate / 1000.0);
        for (size_t k = 0; k < count; k++) {
            double env = 0.0;
            if (timeline[i].down) {
                double edge = std::min((double)k, (double)(count - k)) / ramp;
                env = edge >= 1.0 ? 1.0 : 0.5 - 0.5 * std::cos(PI * edge);
            }
            double fade = 1.0 - ch.fadeDepth * 0.5 * (1.0 - std::cos(fadeW * (double)n));
            double s = ch.amp * fade * env * std::sin(w * (double)n) + ch.noiseRms * rng.gauss();
            out.push_back((float)s);
            n++;
        }
    }
    return out;
}

} // namespace cwsynth
