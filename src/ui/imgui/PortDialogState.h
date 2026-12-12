// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#ifdef USE_HAMLIB

#include "ui/imgui/DialogState.h"

#include <string>
#include <vector>

#include "SerialPorts.h"

struct PortState {
    bool open = false;
    bool justOpened = false;
    std::vector<SerialPort> ports;
    int enumerated = 0;
    int selected = -1;
    char fieldBuf[256] = {0};
    bool focusField = false;
};

PortState &portState();

inline bool portDialogOpen() {
    return portState().open;
}

void openPortDialog(const std::string &defaultPort);
void closePortDialog();
DialogAction drawPortOverlay(PortState &ps, float ww, float wh);

#endif
