// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include "DemodulatorInstance.h"

#include <string>
#include <vector>

void drawDemodPopups(float ww, float wh, double nowS);
bool demodPopupHit(float x, float y);

struct DemodHistoryState {
    bool open = false;
    DemodulatorInstancePtr demod;
    std::string text;
    std::vector<char> buf;
    unsigned long long textRev = 0;
    bool tailPinned = true;
    float tailMaxY = 0.0f;
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 0.0f;
    float maxY = 0.0f;
    bool hasRect = false;
};

DemodHistoryState &demodHistoryState();
void openDemodHistory(const DemodulatorInstancePtr &demod);
void drawDemodHistoryOverlay(float ww, float wh);
bool demodHistoryHit(float x, float y);
