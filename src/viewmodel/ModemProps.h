// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

// Pure property-grid state for modem settings: row model, value parsing,
// and header hit-testing. No shell, no imgui, no modem dependencies.

#pragma once

#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ModemProps {

enum class ArgKind { Bool, Int, Float, Enum, Text, None };

struct GridRow {
    std::string key;
    std::string name;
    std::string value;
    std::string description;
    ArgKind kind = ArgKind::None;
    double rangeMin = 0.0;
    double rangeMax = 0.0;
    bool hasRange = false;
    std::vector<std::string> options;
    std::vector<std::string> optionNames;
    std::vector<std::string> displayNames;
    char textBuf[256] = {0};
    std::string committedText;
    int intValue = 0;
    int committedInt = 0;
    double doubleValue = 0.0;
    double committedDouble = 0.0;
    bool boolValue = false;
    int choiceIndex = -1;
};

inline int enumIndexForValue(const GridRow &row, const std::string &value) {
    for (size_t i = 0; i < row.options.size(); i++) {
        if (row.options[i] == value) {
            return (int)i;
        }
    }
    return -1;
}

inline std::string enumDisplayAt(const GridRow &row, int index) {
    if (index < 0 || (size_t)index >= row.options.size()) {
        return "";
    }
    if ((size_t)index < row.optionNames.size()) {
        return row.optionNames[(size_t)index];
    }
    return row.options[(size_t)index];
}

inline std::string trimAscii(const std::string &text) {
    size_t beg = 0;
    while (beg < text.size() && (text[beg] == ' ' || text[beg] == '\t')) {
        beg++;
    }
    size_t end = text.size();
    while (end > beg && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
        end--;
    }
    return text.substr(beg, end - beg);
}

inline bool parseIntValue(const std::string &text, int &out) {
    std::string t = trimAscii(text);
    if (t.empty()) {
        return false;
    }
    size_t i = 0;
    if (t[0] == '+' || t[0] == '-') {
        i = 1;
    }
    if (i >= t.size()) {
        return false;
    }
    for (; i < t.size(); i++) {
        if (t[i] < '0' || t[i] > '9') {
            return false;
        }
    }
    try {
        long long v = std::stoll(t);
        if (v > (long long)INT_MAX || v < (long long)INT_MIN) {
            return false;
        }
        out = (int)v;
    } catch (const std::exception &) {
        return false;
    }
    return true;
}

inline bool parseFloatValue(const std::string &text, double &out) {
    std::string t = trimAscii(text);
    if (t.empty()) {
        return false;
    }
    try {
        size_t pos = 0;
        double v = std::stod(t, &pos);
        if (pos != t.size() || v != v) {
            return false;
        }
        out = v;
    } catch (const std::exception &) {
        return false;
    }
    return true;
}

inline int clampIntValue(int v, const GridRow &row) {
    if (!row.hasRange) {
        return v;
    }
    if ((double)v < row.rangeMin) {
        return (int)std::ceil(row.rangeMin);
    }
    if ((double)v > row.rangeMax) {
        return (int)std::floor(row.rangeMax);
    }
    return v;
}

inline double clampFloatValue(double v, const GridRow &row) {
    if (!row.hasRange) {
        return v;
    }
    if (v < row.rangeMin) {
        return row.rangeMin;
    }
    if (v > row.rangeMax) {
        return row.rangeMax;
    }
    return v;
}

inline std::string formatFloatValue(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%g", v);
    return buf;
}

struct CommitResult {
    bool ok = false;
    std::string value;
};

inline CommitResult commitValue(const GridRow &row, const std::string &text) {
    CommitResult result;
    if (row.kind == ArgKind::Text) {
        result.ok = true;
        result.value = text;
        return result;
    }
    if (row.kind == ArgKind::Int) {
        int v = 0;
        if (!parseIntValue(text, v)) {
            return result;
        }
        result.ok = true;
        result.value = std::to_string(clampIntValue(v, row));
        return result;
    }
    if (row.kind == ArgKind::Float) {
        double v = 0.0;
        if (!parseFloatValue(text, v)) {
            return result;
        }
        result.ok = true;
        result.value = formatFloatValue(clampFloatValue(v, row));
        return result;
    }
    return result;
}

inline bool hitHeader(float my, float topY, float headerH, float scrollY) {
    float y = my - topY + scrollY;
    return y >= 0.0f && y < headerH;
}

} // namespace ModemProps
