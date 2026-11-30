// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <string>

#include "DemodulatorInstance.h"

enum FrequencyDialogTarget {
    FDIALOG_TARGET_DEFAULT,
    FDIALOG_TARGET_CENTERFREQ,
    FDIALOG_TARGET_FREQ,
    FDIALOG_TARGET_BANDWIDTH,
    FDIALOG_TARGET_WATERFALL_LPS,
    FDIALOG_TARGET_SPECTRUM_AVG,
    FDIALOG_TARGET_GAIN
};

struct DialogState {
    bool open = false;
    bool isLabel = false;
    FrequencyDialogTarget target = FDIALOG_TARGET_DEFAULT;
    std::string title;
    DemodulatorInstancePtr demod;
    char buf[256] = {0};
    bool focusField = false;
    bool suppressCharOnce = false;
    float openWidth = 0.0f;
};

DialogState &dialogState();

void openDialog(FrequencyDialogTarget target, bool isLabel, DemodulatorInstancePtr demod,
    const std::string &title, const std::string &initial);
void closeDialog();

enum class DialogAction { None, Submitted, Cancelled };
DialogAction drawDialogOverlay(DialogState &ds, float ww, float wh);
void applyDialogSubmit(const DialogState &ds);
