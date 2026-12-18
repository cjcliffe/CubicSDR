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

}
