// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include "ui/imgui/AboutDialogState.h"
#include "ui/imgui/DialogState.h"

#ifdef USE_HAMLIB
#include "ui/imgui/PortDialogState.h"
#endif

#include "SDRDeviceInfo.h"

#include <functional>
#include <string>
#include <vector>

struct DeviceTreeRow {
    std::string label;
    int depth = 0;
    bool branch = false;
    SDRDeviceInfo *device = nullptr;
};

enum class DevicePropKind { Text, Int, Double, Bool, Choice };

struct DevicePropRow {
    std::string key;
    std::string label;
    std::string help;
    std::string section;
    DevicePropKind kind = DevicePropKind::Text;
    std::vector<std::string> options;
    std::vector<std::string> optionNames;
    double rangeMin = 0.0;
    double rangeMax = 0.0;
    char textBuf[256] = {0};
    std::string committedText;
    int intValue = 0;
    int committedInt = 0;
    double doubleValue = 0.0;
    double committedDouble = 0.0;
    bool boolValue = false;
    int choiceIndex = 0;
};

struct DeviceDialogState {
    bool open = false;
    bool dismissOnStart = false;
    bool justOpened = false;
    bool ready = false;
    bool refresh = false;
    bool failed = false;
    bool expandAll = false;
    bool focusStart = false;
    bool editingText = false;
    std::string statusMsg;
    std::vector<DeviceTreeRow> rows;
    SDRDeviceInfo *selectedDevice = nullptr;
    std::string selectedBranch;
    SDRDeviceInfo *dev = nullptr;
    SDRDeviceInfo *removeDevice = nullptr;
    std::vector<DevicePropRow> props;
    long long lastStartMs = 0;
    bool collapseReset = false;
    bool addOpen = false;
    std::vector<std::string> addModules;
    int addModuleIndex = 0;
    char addParam[256] = {0};
};

DeviceDialogState &deviceDialogState();

inline bool deviceDialogOpen() {
    return deviceDialogState().open;
}

inline bool anyOverlayOpen() {
    bool open = anyDialogOpen() || deviceDialogState().open || deviceDialogState().addOpen
        || aboutState().open;
#ifdef USE_HAMLIB
    open = open || portDialogOpen();
#endif
    return open;
}

void openDeviceDialog(bool dismissOnStart);
void closeDeviceDialog();
void serviceDeviceDialog();
void drawDeviceOverlay(DeviceDialogState &ds, float ww, float wh,
    const std::function<void(std::function<void()>)> &defer);
