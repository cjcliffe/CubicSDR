// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <functional>
#include <string>

constexpr float kMenuStripH = 30.0f;
constexpr float kStatusStripH = 24.0f;

struct MenuState {
    bool dropdownOpen = false;
    std::string statusText;
};

MenuState &menuState();

void drawMenuStrip(float x, float y, float w, float h,
    const std::function<void(std::function<void()>)> &defer);
void drawStatusStrip(float x, float y, float w, float h);
