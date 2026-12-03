// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <bgfx/bgfx.h>

struct AboutState {
    bool open = false;
    bool justOpened = false;
    bgfx::TextureHandle iconTex = BGFX_INVALID_HANDLE;
    bool iconAttempted = false;
};

AboutState &aboutState();

inline bool aboutDialogOpen() {
    return aboutState().open;
}

void openAboutDialog();
void closeAboutDialog();
void drawAboutOverlay(AboutState &as, float ww, float wh);
