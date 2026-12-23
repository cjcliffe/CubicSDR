// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

// Pure interaction state for mode selector widgets: release handling
// and record pulse timing. Release only ever sets the change flag,
// and a disabled control is a no-op.

#pragma once

#include <cmath>

namespace ModeSelector {

struct ReleaseResult {
    int selection = -1;
    bool changed = false;
};

inline ReleaseResult resolveRelease(int currentSelection, int hoveredSelection, bool toggleMode, bool isClick, bool disabled) {
    ReleaseResult out;
    if (disabled) {
        out.selection = currentSelection;
        return out;
    }
    int selectedButton = currentSelection;
    if (isClick) {
        selectedButton = hoveredSelection;
    }
    if (toggleMode && (currentSelection == selectedButton)) {
        selectedButton = -1;
    }
    if (currentSelection != selectedButton || (!toggleMode && selectedButton != -1 && isClick)) {
        out.changed = true;
    }
    out.selection = selectedButton;
    return out;
}

inline float pulsePhaseAt(long long milliSeconds) {
    return 6.2831853f * (float)(milliSeconds % 2000) / 2000.0f;
}

inline float pulseBlend(float phase) {
    return 0.5f + 0.5f * sinf(phase);
}

inline float minRowHeight(float fontPx, float height) {
    float pad = 14.0f * height / 320.0f;
    if (pad < 4.0f) {
        pad = 4.0f;
    }
    if (pad > 14.0f) {
        pad = 14.0f;
    }
    return fontPx + pad;
}

inline bool needsScroll(int count, float rowH, float height, float arrowH) {
    return count > 0 && rowH > 0.0f && height > 0.0f && (float)count * rowH > height
        && height >= 2.0f * arrowH + rowH;
}

inline int scrollVisibleCount(float height, float arrowH, float minH) {
    if (minH <= 0.0f) {
        return 0;
    }
    int visible = (int)((height - 2.0f * arrowH) / minH);
    return visible < 1 ? 1 : visible;
}

inline int maxFirstRow(int count, int visible) {
    int maxFirst = count - visible;
    return maxFirst > 0 ? maxFirst : 0;
}

inline int clampFirstRow(int first, int count, int visible) {
    int maxFirst = maxFirstRow(count, visible);
    if (first < 0) {
        return 0;
    }
    if (first > maxFirst) {
        return maxFirst;
    }
    return first;
}

inline int stepFirstRow(int first, int dir, int count, int visible) {
    return clampFirstRow(first + dir, count, visible);
}

struct WheelSteps {
    int steps = 0;
    float rest = 0.0f;
};

inline WheelSteps consumeWheel(float accum) {
    WheelSteps out;
    out.steps = (int)accum;
    out.rest = accum - (float)out.steps;
    return out;
}

inline int ensureFirstVisible(int first, int index, int count, int visible) {
    if (index >= 0 && index < count) {
        if (index < first) {
            first = index;
        } else if (index >= first + visible) {
            first = index - visible + 1;
        }
    }
    return clampFirstRow(first, count, visible);
}

struct ScrollRange {
    int first = 0;
    int last = 0;
};

inline ScrollRange visibleScrollRows(int first, int count, int visible) {
    ScrollRange range;
    range.first = clampFirstRow(first, count, visible);
    range.last = range.first + visible;
    if (range.last > count) {
        range.last = count;
    }
    return range;
}

}
