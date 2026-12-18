// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#if ENABLE_DIGITAL_LAB

#include "ModemDigital.h"

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

class ModemDigitalOutputConsole : public ModemDigitalOutput {
public:
    ModemDigitalOutputConsole();
    ~ModemDigitalOutputConsole() override;

    void setTitle(const std::string &title);
    bool isShown();

    void write(std::string outp) override;
    void write(char outc) override;

    void Show() override;
    void Hide() override;
    void Close() override;

private:
    friend void drawDigitalConsoles(float ww, float wh);
    friend bool digitalConsoleHit(float x, float y);

    void appendLocked(const char *text, size_t len);

    std::mutex linesBusy;
    std::vector<std::string> lines;
    std::string lineFrag;
    bool linesDirty = false;
    bool closed = false;
    std::atomic<bool> paused{false};
    std::string title;
    bool open = false;
    bool tailPinned = true;
    float tailMaxY = 0.0f;
    float wrapW = 0.0f;
    int cascade = 0;
    float winX = 0.0f;
    float winY = 0.0f;
    float winW = 0.0f;
    float winH = 0.0f;
    std::vector<std::string> drawLines;
};

void drawDigitalConsoles(float ww, float wh);
bool digitalConsoleHit(float x, float y);
bool digitalConsoleFocused();

#endif
