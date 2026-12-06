// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <bgfx/bgfx.h>
#include <imgui.h>

#include <cstdint>

struct ImguiKeyPress {
    ImGuiKey key = ImGuiKey_None;
    bool down = false;
};

struct ImguiInput {
    float mx = 0.0f;
    float my = 0.0f;
    bool left = false;
    bool right = false;
    bool middle = false;
    float wheelX = 0.0f;
    float wheelY = 0.0f;
    ImguiKeyPress keys[16];
    int numKeys = 0;
    char text[64] = {0};
};

typedef const char *(*ImguiClipboardGetFn)(void *userData);
typedef void (*ImguiClipboardSetFn)(void *userData, const char *text);

bool imguiInitBackend();
void imguiShutdownBackend();
void imguiSetClearColor(uint32_t rgba);
void imguiSetClipboardFns(ImguiClipboardGetFn getFn, ImguiClipboardSetFn setFn, void *userData);
void imguiBeginFrame(const ImguiInput &in, int width, int height, float dt, float fbScale = 1.0f);
void imguiEndFrame(bgfx::ViewId view);
ImFont *imguiMonoFont();
ImFont *imguiSansFont();
ImTextureID imguiTextureId(bgfx::TextureHandle handle);
ImTextureRef imguiAdditiveTexture();
