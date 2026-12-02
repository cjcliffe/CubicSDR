// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

struct AboutState {
    bool open = false;
    bool justOpened = false;
};

AboutState &aboutState();

inline bool aboutDialogOpen() {
    return aboutState().open;
}

void openAboutDialog();
void closeAboutDialog();
void drawAboutOverlay(AboutState &as, float ww, float wh);
