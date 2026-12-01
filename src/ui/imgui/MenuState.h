// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <functional>
#include <map>
#include <string>

constexpr float kMenuStripH = 30.0f;
constexpr float kStatusStripH = 24.0f;

extern const unsigned int kLatencyFrameLevels[];
extern const int kLatencyFrameCount;
int latencyIndexForFrames(int frames);
int latencyLabelRate();

struct DeviceMenuSnapshot {
    std::map<std::string, std::string> settingValues;
    std::string txCurrent;
    bool txVisible = false;
    bool hasCorr = false;
    bool hasGains = false;
};

struct MenuState {
    bool dropdownOpen = false;
    std::string statusText;
    DeviceMenuSnapshot settingsSnap;
    bool settingsWasOpen = false;
};

MenuState &menuState();

void drawMenuStrip(float x, float y, float w, float h,
    const std::function<void(std::function<void()>)> &defer);
void drawStatusStrip(float x, float y, float w, float h);
