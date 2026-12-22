// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <imgui.h>

#include <glm/glm.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "Utf8.h"
#include "imgui_bgfx.h"
#include "FontScale.h"
#include "PanelView.h"

bool decodePngRgba(const void *png, size_t pngSize, std::vector<uint8_t> &rgba, unsigned &w,
    unsigned &h);

struct ThemeColor {
    float r, g, b;
    float a = 1.0f;
};

inline uint8_t clampByte(float v) {
    if (v < 0.0f) {
        v = 0.0f;
    }
    if (v > 1.0f) {
        v = 1.0f;
    }
    return (uint8_t)(v * 255.0f);
}

inline ImU32 packColor(float r, float g, float b, float a = 1.0f) {
    return IM_COL32(clampByte(r), clampByte(g), clampByte(b), clampByte(a));
}

inline int inputCharFilter(ImGuiInputTextCallbackData *data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCharFilter) {
        const char *allowed = (const char *)data->UserData;
        if (allowed == nullptr) {
            return 0;
        }
        if (data->EventChar < 256 && std::strchr(allowed, (char)data->EventChar) != nullptr) {
            return 0;
        }
        return 1;
    }
    return 0;
}

enum class TextAlign { Left, Center, Right };

inline void drawTrackedText(ImDrawList *dl, const char *text, float xPx, float cyPx, float fontPx, ImU32 col,
    TextAlign align) {
    ImGui::PushFont(imguiMonoFont(), fontPx);
    float adv = fontPx * 0.5f;
    const char *end = text + std::strlen(text);
    int count = 0;
    for (const char *p = text; p < end;) {
        int bytes = utf8CharBytes(p, end);
        count++;
        p += bytes;
    }
    float x = xPx;
    if (align == TextAlign::Right) {
        x = xPx - adv * (float)count;
    } else if (align == TextAlign::Center) {
        x = xPx - adv * (float)count * 0.5f;
    }
    float y = cyPx - fontPx * 0.5f;
    for (const char *p = text; p < end;) {
        int bytes = utf8CharBytes(p, end);
        dl->AddText(ImVec2(x, y), col, p, p + bytes);
        x += adv;
        p += bytes;
    }
    ImGui::PopFont();
}

inline void drawCenterText(
    ImDrawList *dl, const char *text, float cxPx, float cyPx, float fontPx, ImU32 col) {
    drawTrackedText(dl, text, cxPx, cyPx, fontPx, col, TextAlign::Center);
}

inline void drawProportionalText(ImDrawList *dl, const char *text, float xPx, float cyPx, float fontPx,
    ImU32 col, TextAlign align) {
    ImFont *font = imguiSansFont();
    ImGui::PushFont(font, fontPx);
    ImVec2 size = font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, text);
    float x = xPx;
    if (align == TextAlign::Right) {
        x = xPx - size.x;
    } else if (align == TextAlign::Center) {
        x = xPx - size.x * 0.5f;
    }
    dl->AddText(ImVec2(x, cyPx - fontPx * 0.5f), col, text);
    ImGui::PopFont();
}

inline void drawCardBox(const char *id, const ImVec2 &pos, const ImVec2 &pivot, float alpha,
    const HoverTip &tip, const char *footer, ImGuiWindowFlags flags, ImVec2 *outMin, ImVec2 *outMax) {
    bool haveTitle = !tip.title.empty();
    bool haveBody = !tip.body.empty();
    bool haveRows = !tip.rows.empty();
    bool haveFooter = footer != nullptr && footer[0] != '\0';
    const float fs = (float)FontScale::getScaleFactor();
    const float titlePx = 16.0f * fs;
    const float bodyPx = 14.0f * fs;
    const float rowsPx = 13.0f * fs;
    const float footerPx = 12.0f * fs;
    ImGui::PushFont(imguiSansFont(), titlePx);
    ImVec2 titleSize = haveTitle ? ImGui::CalcTextSize(tip.title.c_str()) : ImVec2(0.0f, 0.0f);
    ImGui::PopFont();
    ImGui::PushFont(imguiSansFont(), bodyPx);
    ImVec2 bodySize = haveBody ? ImGui::CalcTextSize(tip.body.c_str()) : ImVec2(0.0f, 0.0f);
    ImGui::PopFont();
    ImGui::PushFont(imguiSansFont(), footerPx);
    ImVec2 footerSize = haveFooter ? ImGui::CalcTextSize(footer) : ImVec2(0.0f, 0.0f);
    ImGui::PopFont();
    float padX = 14.0f;
    float padY = 10.0f;
    float keysColW = 0.0f;
    if (haveRows) {
        ImGui::PushFont(imguiSansFont(), rowsPx);
        for (const HoverTipRow &row : tip.rows) {
            ImVec2 ks = ImGui::CalcTextSize(row.keys.c_str());
            if (ks.x > keysColW) {
                keysColW = ks.x;
            }
        }
        ImGui::PopFont();
        if (keysColW > 200.0f) {
            keysColW = 200.0f;
        }
    }
    const float rowGapX = 12.0f;
    float contentMax = footerSize.x;
    if (titleSize.x > contentMax) {
        contentMax = titleSize.x;
    }
    if (bodySize.x > contentMax) {
        contentMax = bodySize.x;
    }
    if (haveRows && keysColW + rowGapX + 160.0f > contentMax) {
        contentMax = keysColW + rowGapX + 160.0f;
    }
    float boxW = contentMax + padX * 2.0f;
    const float maxBoxW = 560.0f;
    if (boxW > maxBoxW) {
        boxW = maxBoxW;
    }
    float contentW = boxW - padX * 2.0f;
    ImGui::PushFont(imguiSansFont(), titlePx);
    float titleH = haveTitle ? ImGui::CalcTextSize(tip.title.c_str(), nullptr, false, contentW).y : 0.0f;
    ImGui::PopFont();
    ImGui::PushFont(imguiSansFont(), bodyPx);
    float bodyH = haveBody ? ImGui::CalcTextSize(tip.body.c_str(), nullptr, false, contentW).y : 0.0f;
    ImGui::PopFont();
    ImGui::PushFont(imguiSansFont(), footerPx);
    float footerH = haveFooter ? ImGui::CalcTextSize(footer, nullptr, false, contentW).y : 0.0f;
    ImGui::PopFont();
    float rowsH = 0.0f;
    const float rowGapY = 2.0f;
    std::vector<float> rowH;
    if (haveRows) {
        ImGui::PushFont(imguiSansFont(), rowsPx);
        float actionW = contentW - keysColW - rowGapX;
        if (actionW < 40.0f) {
            actionW = 40.0f;
        }
        for (size_t i = 0; i < tip.rows.size(); i++) {
            const HoverTipRow &row = tip.rows[i];
            float kh = ImGui::CalcTextSize(row.keys.c_str()).y;
            float ah = ImGui::CalcTextSize(row.action.c_str(), nullptr, false, actionW).y;
            float rh = kh > ah ? kh : ah;
            rowH.push_back(rh);
            rowsH += rh;
            if (i + 1 < tip.rows.size()) {
                rowsH += rowGapY;
            }
        }
        ImGui::PopFont();
    }
    float spacingY = ImGui::GetStyle().ItemSpacing.y;
    float boxH = padY * 2.0f + 6.0f + footerH;
    if (haveTitle) {
        boxH += titleH + spacingY;
    }
    if (haveBody) {
        boxH += bodyH + spacingY;
    }
    if (haveRows) {
        boxH += rowsH + spacingY;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(18, 18, 26, 205));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 48));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(240, 240, 245, 255));
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
    ImGui::SetNextWindowSize(ImVec2(boxW, boxH), ImGuiCond_Always);
    bool begun = ImGui::Begin(id, nullptr, flags);
    if (begun) {
        if (haveTitle) {
            ImGui::PushFont(imguiSansFont(), titlePx);
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 255, 255));
            ImGui::TextWrapped("%s", tip.title.c_str());
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::Spacing();
        }
        if (haveBody) {
            ImGui::PushFont(imguiSansFont(), bodyPx);
            ImGui::TextWrapped("%s", tip.body.c_str());
            ImGui::PopFont();
            ImGui::Spacing();
        }
        if (haveRows) {
            float baseX = ImGui::GetCursorPosX();
            float y = ImGui::GetCursorPosY();
            ImGui::PushFont(imguiSansFont(), rowsPx);
            for (size_t i = 0; i < tip.rows.size(); i++) {
                const HoverTipRow &row = tip.rows[i];
                ImVec2 ks = ImGui::CalcTextSize(row.keys.c_str());
                ImGui::SetCursorPos(ImVec2(baseX + keysColW - ks.x, y));
                ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 214, 140, 255));
                ImGui::TextUnformatted(row.keys.c_str());
                ImGui::PopStyleColor();
                ImGui::SetCursorPos(ImVec2(baseX + keysColW + rowGapX, y));
                ImGui::PushTextWrapPos(baseX + contentW);
                ImGui::TextUnformatted(row.action.c_str());
                ImGui::PopTextWrapPos();
                y += rowH[i];
                if (i + 1 < tip.rows.size()) {
                    y += rowGapY;
                }
            }
            ImGui::PopFont();
            ImGui::SetCursorPosY(y);
            ImGui::Spacing();
        }
        if (haveFooter) {
            ImGui::PushFont(imguiSansFont(), footerPx);
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(150, 150, 160, 255));
            ImGui::TextWrapped("%s", footer);
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }
        if (outMin != nullptr) {
            *outMin = ImGui::GetWindowPos();
        }
        if (outMax != nullptr) {
            *outMax = ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x,
                ImGui::GetWindowPos().y + ImGui::GetWindowSize().y);
        }
    }
    ImGui::End();
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(4);
}

struct SpecFrame {
    ImDrawList *dl;
    float ox, oy, w, h;
    float nx(float ndcX) const {
        return ox + (ndcX + 1.0f) * 0.5f * w;
    }
    float ny(float ndcY) const {
        return oy + (1.0f - ndcY) * 0.5f * h;
    }
    float px(float x01) const {
        return ox + x01 * w;
    }
    float py(float y01) const {
        return ny(-0.75f + y01 * 1.5f);
    }
};

struct Proj {
    glm::mat4 mvp;
    glm::mat4 invMvp;
    float ox, oy, w, h;
    bool project(float lx, float ly, float &sx, float &sy) const {
        glm::vec4 c = mvp * glm::vec4(lx, ly, 0.0f, 1.0f);
        if (c.w <= 0.0f) {
            return false;
        }
        float nx = c.x / c.w;
        float ny = c.y / c.w;
        sx = ox + (nx + 1.0f) * 0.5f * w;
        sy = oy + (1.0f - ny) * 0.5f * h;
        return true;
    }
    bool unprojectX(float cx, float &lx) const {
        float nx = (cx - ox) / w * 2.0f - 1.0f;
        glm::vec4 a = invMvp * glm::vec4(nx, 0.0f, -1.0f, 1.0f);
        glm::vec4 b = invMvp * glm::vec4(nx, 0.0f, 1.0f, 1.0f);
        if (a.w == 0.0f || b.w == 0.0f) {
            return false;
        }
        a /= a.w;
        b /= b.w;
        float dz = b.z - a.z;
        if (fabsf(dz) < 1e-6f) {
            return false;
        }
        float t = -a.z / dz;
        lx = a.x + t * (b.x - a.x);
        return true;
    }
};

inline void drawPanelText(ImDrawList *dl, const Proj &f, const char *text, float ax, float ay, float fontPx,
    ImU32 col, TextAlign align, float vpW, float vpH) {
    ImFont *font = imguiMonoFont();
    ImFontBaked *baked = font->GetFontBaked(fontPx);
    const ImFontGlyph *ref = baked->FindGlyph('0');
    float refW = font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, "0", nullptr).x;
    float sc = (ref && ref->AdvanceX > 0.0f) ? refW / ref->AdvanceX : fontPx / 32.0f;
    float advPx = fontPx * 0.5f;
    const char *end = text + std::strlen(text);
    int count = 0;
    for (const char *p = text; p < end;) {
        int bytes = utf8CharBytes(p, end);
        count++;
        p += bytes;
    }
    float penX = 0.0f;
    if (align == TextAlign::Right) {
        penX = -advPx * (float)count;
    } else if (align == TextAlign::Center) {
        penX = -advPx * (float)count * 0.5f;
    }
    float penTop = -fontPx * 0.5f;
    ImTextureRef texRef = ImGui::GetIO().Fonts->TexRef;
    for (const char *p = text; p < end;) {
        int bytes = 0;
        unsigned int c = utf8Decode(p, end, bytes);
        const ImFontGlyph *g = baked->FindGlyph((ImWchar)c);
        if (g && g->Visible) {
            float qx0 = penX + g->X0 * sc;
            float qy0 = penTop + g->Y0 * sc;
            float qx1 = penX + g->X1 * sc;
            float qy1 = penTop + g->Y1 * sc;
            float p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y;
            if (f.project(ax + qx0 * 2.0f / vpW, ay - qy0 * 2.0f / vpH, p0x, p0y)
                && f.project(ax + qx1 * 2.0f / vpW, ay - qy0 * 2.0f / vpH, p1x, p1y)
                && f.project(ax + qx1 * 2.0f / vpW, ay - qy1 * 2.0f / vpH, p2x, p2y)
                && f.project(ax + qx0 * 2.0f / vpW, ay - qy1 * 2.0f / vpH, p3x, p3y)) {
                dl->AddImageQuad(texRef, ImVec2(p0x, p0y), ImVec2(p1x, p1y), ImVec2(p2x, p2y),
                    ImVec2(p3x, p3y), ImVec2(g->U0, g->V0), ImVec2(g->U1, g->V0), ImVec2(g->U1, g->V1),
                    ImVec2(g->U0, g->V1), col);
            }
        }
        penX += advPx;
        p += bytes;
    }
}

inline void drawVerticalText(
    ImDrawList *dl, const char *text, float xPx, float topY, float fontPx, ImU32 col) {
    ImFont *font = imguiMonoFont();
    ImFontBaked *baked = font->GetFontBaked(fontPx);
    const ImFontGlyph *ref = baked->FindGlyph('0');
    float refW = font->CalcTextSizeA(fontPx, FLT_MAX, 0.0f, "0", nullptr).x;
    float sc = (ref && ref->AdvanceX > 0.0f) ? refW / ref->AdvanceX : fontPx / 32.0f;
    float advPx = fontPx * 0.5f;
    const char *end = text + std::strlen(text);
    float penTop = -fontPx * 0.5f;
    float refBottom = penTop;
    if (ref) {
        refBottom = penTop + ref->Y1 * sc;
    }
    float baseX = xPx + refBottom;
    float baseY = topY;
    float penX = 0.0f;
    ImTextureRef texRef = ImGui::GetIO().Fonts->TexRef;
    for (const char *p = text; p < end;) {
        int bytes = 0;
        unsigned int c = utf8Decode(p, end, bytes);
        const ImFontGlyph *g = baked->FindGlyph((ImWchar)c);
        if (g && g->Visible) {
            float qx0 = penX + g->X0 * sc;
            float qy0 = penTop + g->Y0 * sc;
            float qx1 = penX + g->X1 * sc;
            float qy1 = penTop + g->Y1 * sc;
            dl->AddImageQuad(texRef, ImVec2(baseX - qy0, baseY + qx0), ImVec2(baseX - qy0, baseY + qx1),
                ImVec2(baseX - qy1, baseY + qx1), ImVec2(baseX - qy1, baseY + qx0), ImVec2(g->U0, g->V0),
                ImVec2(g->U1, g->V0), ImVec2(g->U1, g->V1), ImVec2(g->U0, g->V1), col);
        }
        penX += advPx;
        p += bytes;
    }
}

inline void drawBarBgColumn(ImDrawList *dl, const Proj &f, float cx, const ThemeColor &c0,
    const ThemeColor &c1, float yLo, float yHi, float alpha) {
    float lx;
    if (!f.unprojectX(f.ox + cx + 0.5f, lx) || lx < -1.0f || lx > 1.0f) {
        return;
    }
    float x0, yBot, x1, yMid, x2, yTop;
    if (!f.project(lx, yLo, x0, yBot) || !f.project(lx, (yLo + yHi) * 0.5f, x1, yMid)
        || !f.project(lx, yHi, x2, yTop)) {
        return;
    }
    ImU32 edge = packColor(c0.r, c0.g, c0.b, alpha);
    ImU32 mid = packColor(c1.r, c1.g, c1.b, alpha);
    float top = yBot < yTop ? yBot : yTop;
    float bottom = yBot < yTop ? yTop : yBot;
    if (yMid < top) {
        yMid = top;
    }
    if (yMid > bottom) {
        yMid = bottom;
    }
    dl->AddRectFilledMultiColor(
        ImVec2(f.ox + cx, yMid), ImVec2(f.ox + cx + 1.0f, bottom), mid, mid, edge, edge);
    dl->AddRectFilledMultiColor(ImVec2(f.ox + cx, top), ImVec2(f.ox + cx + 1.0f, yMid), edge, edge, mid, mid);
}

inline float plotX(float x01) {
    return x01 * 2.0f - 1.0f;
}

inline float plotY(float y01) {
    return -0.75f + y01 * 1.5f;
}

inline float labelFontSize(float bandPx) {
    if (bandPx <= 16.0f) {
        return 12.0f;
    }
    if (bandPx <= 18.0f) {
        return 16.0f;
    }
    if (bandPx <= 24.0f) {
        return 18.0f;
    }
    if (bandPx <= 32.0f) {
        return 24.0f;
    }
    if (bandPx <= 48.0f) {
        return 32.0f;
    }
    return 48.0f;
}

inline void centerText(const SpecFrame &f, const char *text, float cxPx, float cyPx, float fontPx) {
    ImGui::PushFont(imguiMonoFont(), fontPx);
    ImVec2 sz = ImGui::CalcTextSize(text);
    f.dl->AddText(ImVec2(cxPx - sz.x * 0.5f, cyPx - sz.y * 0.5f), IM_COL32_WHITE, text);
    ImGui::PopFont();
}

inline void emitHBar(const SpecFrame &f, float x0, float x1, float yTopPx, float yBotPx, ImU32 edgeL,
    ImU32 mid, ImU32 edgeR) {
    float xc = (x0 + x1) * 0.5f;
    f.dl->AddRectFilledMultiColor(ImVec2(x0, yTopPx), ImVec2(xc, yBotPx), edgeL, mid, mid, edgeL);
    f.dl->AddRectFilledMultiColor(ImVec2(xc, yTopPx), ImVec2(x1, yBotPx), mid, edgeR, edgeR, mid);
}

inline void emitVGradient(const SpecFrame &f, float ndx0, float ndx1, ImU32 edge, ImU32 full, bool drawTop,
    bool drawBottom) {
    float x0 = f.nx(ndx0);
    float x1 = f.nx(ndx1);
    if (drawTop) {
        f.dl->AddRectFilledMultiColor(ImVec2(x0, f.ny(1.0f)), ImVec2(x1, f.ny(0.0f)), edge, edge, full, full);
    }
    if (drawBottom) {
        f.dl->AddRectFilledMultiColor(ImVec2(x0, f.ny(0.0f)), ImVec2(x1, f.ny(-1.0f)), full, full, edge, edge);
    }
}
