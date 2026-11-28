// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "imgui_bgfx.h"
#include "imgui_draw_util.h"

#include <imgui.h>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <bgfx/bgfx.h>

#include <ModemProps.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

enum class GridKey { Left, Right, Home, End, Backspace, Delete, Enter, Escape, Tab };

struct FrameEdges {
    bool leftPressed = false;
    bool leftReleased = false;
    bool mouseLeft = false;
    int wheel = 0;
    GridKey keys[8];
    int numKeys = 0;
    char text[64] = {0};
};

struct AppState {
    std::string title = "FMS Settings";
    std::vector<ModemProps::GridRow> rows;
    bool collapsed = false;
    float scrollY = 0.0f;
    int editRow = -1;
    ModemProps::EditState edit;
    int dropRow = -1;
    float dropScroll = 0.0f;
    bool dragScroll = false;
    float dragGrabY = 0.0f;
    std::vector<std::string> commits;
    std::string status = "hover a row";
};

GridKey sdlGridKey(SDL_Keycode code) {
    switch (code) {
    case SDLK_LEFT:
        return GridKey::Left;
    case SDLK_RIGHT:
        return GridKey::Right;
    case SDLK_HOME:
        return GridKey::Home;
    case SDLK_END:
        return GridKey::End;
    case SDLK_BACKSPACE:
        return GridKey::Backspace;
    case SDLK_DELETE:
        return GridKey::Delete;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        return GridKey::Enter;
    case SDLK_ESCAPE:
        return GridKey::Escape;
    case SDLK_TAB:
        return GridKey::Tab;
    default:
        break;
    }
    return (GridKey)-1;
}

ModemProps::GridRow makeRow(const char *key, const char *name, const char *value, const char *desc,
    ModemProps::ArgKind kind) {
    ModemProps::GridRow row;
    row.key = key;
    row.name = name;
    row.value = value;
    row.description = desc;
    row.kind = kind;
    return row;
}

void loadFms(AppState &s) {
    s.title = "FMS Settings";
    s.rows.clear();
    ModemProps::GridRow audio = makeRow("._audio_output", "Audio Out", "2", "Set the output device.",
        ModemProps::ArgKind::Enum);
    audio.options = {"0", "1", "2", "3"};
    audio.optionNames = {"Speakers", "Headphones", "USB DAC", "HDMI"};
    s.rows.push_back(audio);
    ModemProps::GridRow demph = makeRow("demph", "De-emphasis", "75", "De-emphasis in microseconds.",
        ModemProps::ArgKind::Enum);
    demph.options = {"50", "75"};
    demph.optionNames = {"50us", "75us"};
    s.rows.push_back(demph);
    ModemProps::GridRow bw = makeRow("bw", "Bandwidth", "200000", "Filter bandwidth in Hz.",
        ModemProps::ArgKind::Float);
    bw.hasRange = true;
    bw.rangeMin = 1000.0;
    bw.rangeMax = 500000.0;
    s.rows.push_back(bw);
    ModemProps::GridRow gain =
        makeRow("gain", "Gain", "12", "Extra gain in dB.", ModemProps::ArgKind::Int);
    gain.hasRange = true;
    gain.rangeMin = 0.0;
    gain.rangeMax = 60.0;
    s.rows.push_back(gain);
    s.rows.push_back(makeRow("stereo", "Stereo", "true", "Decode stereo.", ModemProps::ArgKind::Bool));
    s.rows.push_back(makeRow("label", "Label", "FMS-1", "Display label.", ModemProps::ArgKind::Text));
    s.editRow = -1;
    s.dropRow = -1;
    s.scrollY = 0.0f;
    s.collapsed = false;
}

void loadCw(AppState &s) {
    s.title = "CW Settings";
    s.rows.clear();
    ModemProps::GridRow audio = makeRow("._audio_output", "Audio Out", "1", "Set the output device.",
        ModemProps::ArgKind::Enum);
    audio.options = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
    audio.optionNames = {"Speakers", "Headphones", "USB DAC", "HDMI", "BT-1", "BT-2", "SPDIF", "Line",
        "Monitor", "Null"};
    s.rows.push_back(audio);
    ModemProps::GridRow offset =
        makeRow("offset", "Offset", "700.0", "Pitch offset in Hz.", ModemProps::ArgKind::Float);
    s.rows.push_back(offset);
    ModemProps::GridRow sps =
        makeRow("sps", "Symbols", "8", "Samples per symbol.", ModemProps::ArgKind::Int);
    s.rows.push_back(sps);
    ModemProps::GridRow cons = makeRow("cons", "Constellation", "4", "Pattern index.",
        ModemProps::ArgKind::Enum);
    cons.options = {"2", "4", "8"};
    s.rows.push_back(cons);
    s.editRow = -1;
    s.dropRow = -1;
    s.scrollY = 0.0f;
    s.collapsed = false;
}

void loadNone(AppState &s) {
    s.title = "Modem Settings";
    s.rows.clear();
    s.editRow = -1;
    s.dropRow = -1;
    s.scrollY = 0.0f;
}

const float kRowH = 22.0f;
const float kHeaderH = 24.0f;
const float kSplitFrac = 0.45f;
const float kScrollW = 12.0f;

void pushCommit(AppState &s, const std::string &key, const std::string &value) {
    s.commits.push_back(key + "=" + value);
    if (s.commits.size() > 8) {
        s.commits.erase(s.commits.begin());
    }
    s.status = "wrote " + key;
}

void commitEdit(AppState &s) {
    if (s.editRow < 0 || s.editRow >= (int)s.rows.size()) {
        s.editRow = -1;
        return;
    }
    ModemProps::GridRow &row = s.rows[(size_t)s.editRow];
    ModemProps::CommitResult r = ModemProps::commitValue(row, s.edit.text);
    if (r.ok) {
        row.value = r.value;
        pushCommit(s, row.key, r.value);
    } else {
        s.status = "invalid, reverted";
    }
    s.editRow = -1;
}

int nextEditable(AppState &s, int from) {
    int n = (int)s.rows.size();
    for (int step = 1; step <= n; step++) {
        int i = (from + step) % n;
        ModemProps::ArgKind k = s.rows[(size_t)i].kind;
        if (k == ModemProps::ArgKind::Int || k == ModemProps::ArgKind::Float
            || k == ModemProps::ArgKind::Text) {
            return i;
        }
    }
    return -1;
}

const char *allowedFor(ModemProps::ArgKind kind) {
    if (kind == ModemProps::ArgKind::Int) {
        return "0123456789+-";
    }
    if (kind == ModemProps::ArgKind::Float) {
        return "0123456789.+-eE";
    }
    return nullptr;
}

void updateGrid(
    AppState &s, const FrameEdges &edges, float mx, float my, bool leftDown, bool inPanel, float w, float h) {
    using namespace ModemProps;
    int n = (int)s.rows.size();
    float contentH = contentHeight(n, kRowH, kHeaderH, s.collapsed);
    s.scrollY = clampScroll(s.scrollY, contentH, h);
    float splitX = w * kSplitFrac;

    if (inPanel && edges.wheel != 0 && !s.collapsed) {
        if (s.dropRow >= 0) {
            s.dropScroll -= (float)edges.wheel * kRowH;
        } else {
            s.scrollY = clampScroll(s.scrollY - (float)edges.wheel * kRowH * 3.0f, contentH, h);
        }
    }

    float listY = 0.0f;
    float listH = 0.0f;
    int numOpts = 0;
    if (s.dropRow >= 0 && s.dropRow < n) {
        numOpts = (int)s.rows[(size_t)s.dropRow].options.size();
        listY = kHeaderH + (float)(s.dropRow + 1) * kRowH - s.scrollY;
        listH = (float)numOpts * kRowH;
        float maxH = 8.0f * kRowH;
        if (listH > maxH) {
            listH = maxH;
        }
        float maxScroll = (float)numOpts * kRowH - listH;
        if (s.dropScroll < 0.0f) {
            s.dropScroll = 0.0f;
        }
        if (s.dropScroll > maxScroll) {
            s.dropScroll = maxScroll > 0.0f ? maxScroll : 0.0f;
        }
    }

    if (s.dropRow >= 0) {
        for (int i = 0; i < edges.numKeys; i++) {
            if (edges.keys[i] == GridKey::Escape) {
                s.dropRow = -1;
                s.status = "cancelled";
            }
        }
        if (edges.leftPressed && inPanel) {
            int opt = -1;
            if (my >= listY && my < listY + listH) {
                opt = (int)((my - listY + s.dropScroll) / kRowH);
            }
            if (opt >= 0 && opt < numOpts) {
                GridRow &row = s.rows[(size_t)s.dropRow];
                row.value = row.options[(size_t)opt];
                pushCommit(s, row.key, row.value);
                s.dropRow = -1;
            } else {
                float rowTop = kHeaderH + (float)s.dropRow * kRowH - s.scrollY;
                bool onRow = my >= rowTop && my < rowTop + kRowH && mx >= splitX;
                if (!onRow) {
                    s.dropRow = -1;
                    s.status = "cancelled";
                }
            }
        }
        return;
    }

    bool onScrollBar = contentH > h && mx >= w - kScrollW;
    if (edges.leftPressed && inPanel && !onScrollBar) {
        if (s.collapsed) {
            s.collapsed = false;
            s.status = "expanded";
            return;
        }
        if (hitHeader(my, 0.0f, kHeaderH, s.scrollY)) {
            commitEdit(s);
            s.dropRow = -1;
            s.collapsed = !s.collapsed;
            s.status = s.collapsed ? "collapsed" : "expanded";
            return;
        }
        int row = hitRow(my, 0.0f, kHeaderH, kRowH, n, s.scrollY, s.collapsed);
        if (row < 0) {
            commitEdit(s);
        } else if (mx < splitX) {
            commitEdit(s);
        } else {
            GridRow &r = s.rows[(size_t)row];
            if (r.kind == ArgKind::Bool) {
                commitEdit(s);
                r.value = toggleBoolValue(r.value);
                pushCommit(s, r.key, r.value);
            } else if (r.kind == ArgKind::Enum) {
                commitEdit(s);
                s.dropRow = row;
                int sel = enumIndexForValue(r, r.value);
                s.dropScroll = sel > 0 ? (float)sel * kRowH : 0.0f;
            } else if (r.kind == ArgKind::Int || r.kind == ArgKind::Float || r.kind == ArgKind::Text) {
                if (s.editRow != row) {
                    commitEdit(s);
                    editBegin(s.edit, r.value);
                    s.editRow = row;
                }
            } else {
                commitEdit(s);
            }
        }
    }

    if (contentH > h) {
        float thumbH = h * h / contentH;
        if (thumbH < 20.0f) {
            thumbH = 20.0f;
        }
        float thumbY = s.scrollY / contentH * h;
        if (edges.leftPressed && inPanel && onScrollBar) {
            if (my >= thumbY && my < thumbY + thumbH) {
                s.dragScroll = true;
                s.dragGrabY = my - thumbY;
            } else {
                s.scrollY = clampScroll((my / h) * contentH - h * 0.5f, contentH, h);
            }
        }
    }
    if (s.dragScroll) {
        if (!leftDown) {
            s.dragScroll = false;
        } else if (contentH > h) {
            s.scrollY = clampScroll((my - s.dragGrabY) / h * contentH, contentH, h);
        }
    }

    if (s.editRow >= 0 && s.editRow < n) {
        GridRow &row = s.rows[(size_t)s.editRow];
        for (int i = 0; i < edges.numKeys; i++) {
            switch (edges.keys[i]) {
            case GridKey::Left:
                editMoveLeft(s.edit);
                break;
            case GridKey::Right:
                editMoveRight(s.edit);
                break;
            case GridKey::Home:
                editMoveHome(s.edit);
                break;
            case GridKey::End:
                editMoveEnd(s.edit);
                break;
            case GridKey::Backspace:
                editBackspace(s.edit);
                break;
            case GridKey::Delete:
                editDelete(s.edit);
                break;
            case GridKey::Enter:
                commitEdit(s);
                break;
            case GridKey::Escape:
                s.editRow = -1;
                s.status = "cancelled";
                break;
            case GridKey::Tab: {
                int from = s.editRow;
                commitEdit(s);
                int next = nextEditable(s, from);
                if (next >= 0) {
                    editBegin(s.edit, s.rows[(size_t)next].value);
                    s.editRow = next;
                }
                break;
            }
            }
            if (s.editRow < 0) {
                break;
            }
        }
        if (s.editRow >= 0 && edges.text[0] != '\0') {
            editInsertText(s.edit, edges.text, allowedFor(row.kind));
        }
    }

    if (inPanel && s.editRow < 0) {
        int hov = hitRow(my, 0.0f, kHeaderH, kRowH, n, s.scrollY, s.collapsed);
        if (hov >= 0 && !s.rows[(size_t)hov].description.empty()) {
            s.status = s.rows[(size_t)hov].description;
        }
    }
}

const ThemeColor kBg{0.1f, 0.1f, 0.1f, 1.0f};
const ThemeColor kHeaderBg{0.65f, 0.65f, 0.65f, 1.0f};
const ThemeColor kHover{0.16f, 0.16f, 0.16f, 1.0f};
const ThemeColor kSelect{1.0f, 1.0f, 0.0f, 1.0f};
const ThemeColor kLine{0.4f, 0.4f, 0.4f, 1.0f};
const ThemeColor kDim{0.65f, 0.65f, 0.65f, 1.0f};

int countChars(const char *text, size_t bytes) {
    int count = 0;
    const char *end = text + bytes;
    for (const char *p = text; p < end;) {
        p += utf8CharBytes(p, end);
        count++;
    }
    return count;
}

void drawGrid(AppState &s, ImDrawList *dl, float ox, float oy, float w, float h, float mx, float my,
    bool inPanel, double timeS) {
    using namespace ModemProps;
    ImU32 bgCol = packColor(kBg.r, kBg.g, kBg.b);
    ImU32 headerCol = packColor(kHeaderBg.r, kHeaderBg.g, kHeaderBg.b);
    ImU32 hoverCol = packColor(kHover.r, kHover.g, kHover.b);
    ImU32 selectCol = packColor(kSelect.r, kSelect.g, kSelect.b);
    ImU32 lineCol = packColor(kLine.r, kLine.g, kLine.b);
    ImU32 textCol = IM_COL32_WHITE;
    ImU32 dimCol = packColor(kDim.r, kDim.g, kDim.b);
    ImU32 darkCol = IM_COL32(20, 20, 20, 255);
    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), bgCol);
    dl->PushClipRect(ImVec2(ox, oy), ImVec2(ox + w, oy + h), true);

    int n = (int)s.rows.size();
    float splitX = ox + w * kSplitFrac;
    float fontPx = 15.0f;

    if (s.collapsed) {
        dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), headerCol);
        float triCx = ox + 11.0f;
        float triCy = oy + 12.0f;
        dl->AddTriangleFilled(ImVec2(triCx - 4.0f, triCy - 5.0f), ImVec2(triCx - 4.0f, triCy + 5.0f),
            ImVec2(triCx + 4.0f, triCy), darkCol);
        drawVerticalText(dl, s.title.c_str(), ox + 7.0f, oy + 24.0f, fontPx, darkCol);
    } else {
        dl->AddRectFilled(ImVec2(ox, oy - s.scrollY), ImVec2(ox + w, oy - s.scrollY + kHeaderH), headerCol);
        float triCx = ox + 12.0f;
        float triCy = oy - s.scrollY + kHeaderH * 0.5f;
        dl->AddTriangleFilled(ImVec2(triCx - 5.0f, triCy - 3.0f), ImVec2(triCx + 5.0f, triCy - 3.0f),
            ImVec2(triCx, triCy + 4.0f), darkCol);
        drawTrackedText(dl, s.title.c_str(), ox + 24.0f, oy - s.scrollY + kHeaderH * 0.5f, fontPx, darkCol,
            TextAlign::Left);
    }

    int hover = -1;
    if (inPanel) {
        hover = hitRow(my - oy, 0.0f, kHeaderH, kRowH, n, s.scrollY, s.collapsed);
    }
    if (!s.collapsed) {
        for (int i = 0; i < n; i++) {
            const GridRow &row = s.rows[(size_t)i];
            float ry = oy - s.scrollY + kHeaderH + (float)i * kRowH;
            if (ry + kRowH < oy || ry > oy + h) {
                continue;
            }
            if (i == hover) {
                dl->AddRectFilled(ImVec2(ox, ry), ImVec2(ox + w, ry + kRowH), hoverCol);
            }
            drawTrackedText(
                dl, row.name.c_str(), ox + 8.0f, ry + kRowH * 0.5f, fontPx, dimCol, TextAlign::Left);
            float vx = splitX + 8.0f;
            if (row.kind == ArgKind::Bool) {
                float bx = vx;
                float by = ry + (kRowH - 12.0f) * 0.5f;
                dl->AddRect(ImVec2(bx, by), ImVec2(bx + 12.0f, by + 12.0f), dimCol);
                if (row.value == "true") {
                    dl->AddRectFilled(
                        ImVec2(bx + 2.0f, by + 2.0f), ImVec2(bx + 10.0f, by + 10.0f), textCol);
                }
                drawTrackedText(dl, row.value.c_str(), bx + 18.0f, ry + kRowH * 0.5f, fontPx, textCol,
                    TextAlign::Left);
            } else if (row.kind == ArgKind::Enum) {
                int sel = enumIndexForValue(row, row.value);
                std::string disp = sel >= 0 ? enumDisplayAt(row, sel) : row.value;
                drawTrackedText(dl, disp.c_str(), vx, ry + kRowH * 0.5f, fontPx, textCol, TextAlign::Left);
                float ax = ox + w - kScrollW - 14.0f;
                float ay = ry + kRowH * 0.5f;
                dl->AddTriangleFilled(ImVec2(ax - 5.0f, ay - 3.0f), ImVec2(ax + 5.0f, ay - 3.0f),
                    ImVec2(ax, ay + 4.0f), dimCol);
            } else {
                bool editing = (i == s.editRow);
                const std::string &shown = editing ? s.edit.text : row.value;
                if (editing) {
                    dl->AddRectFilled(ImVec2(splitX, ry), ImVec2(ox + w, ry + kRowH), selectCol);
                    ImU32 editTextCol = darkCol;
                    if (s.edit.selectAll) {
                        float tw = (float)countChars(shown.c_str(), shown.size()) * fontPx * 0.5f;
                        dl->AddRectFilled(ImVec2(vx, ry + 3.0f), ImVec2(vx + tw, ry + kRowH - 3.0f),
                            IM_COL32(51, 102, 168, 255));
                        editTextCol = textCol;
                    }
                    drawTrackedText(dl, shown.c_str(), vx, ry + kRowH * 0.5f, fontPx, editTextCol,
                        TextAlign::Left);
                    bool blink = std::fmod(timeS * 2.0, 1.0) < 0.6;
                    if (blink && !s.edit.selectAll) {
                        float cx = vx + (float)countChars(shown.c_str(), s.edit.cursor) * fontPx * 0.5f;
                        dl->AddLine(ImVec2(cx, ry + 3.0f), ImVec2(cx, ry + kRowH - 3.0f), darkCol);
                    }
                } else {
                    drawTrackedText(
                        dl, shown.c_str(), vx, ry + kRowH * 0.5f, fontPx, textCol, TextAlign::Left);
                }
            }
            dl->AddLine(ImVec2(ox, ry + kRowH), ImVec2(ox + w, ry + kRowH), lineCol);
        }
        dl->AddLine(ImVec2(splitX, oy), ImVec2(splitX, oy + h), lineCol);
    }

    float contentH = contentHeight(n, kRowH, kHeaderH, s.collapsed);
    if (contentH > h) {
        float thumbH = h * h / contentH;
        if (thumbH < 20.0f) {
            thumbH = 20.0f;
        }
        float thumbY = oy + s.scrollY / contentH * h;
        dl->AddRectFilled(ImVec2(ox + w - kScrollW, oy), ImVec2(ox + w, oy + h), hoverCol);
        dl->AddRectFilled(ImVec2(ox + w - kScrollW + 2.0f, thumbY), ImVec2(ox + w - 2.0f, thumbY + thumbH),
            dimCol);
    }

    if (s.dropRow >= 0 && s.dropRow < n) {
        const GridRow &row = s.rows[(size_t)s.dropRow];
        int numOpts = (int)row.options.size();
        float listY = oy + kHeaderH + (float)(s.dropRow + 1) * kRowH - s.scrollY;
        float listH = (float)numOpts * kRowH;
        float maxH = 8.0f * kRowH;
        if (listH > maxH) {
            listH = maxH;
        }
        float listX = splitX;
        float listW = ox + w - kScrollW - splitX;
        dl->AddRectFilled(ImVec2(listX, listY), ImVec2(listX + listW, listY + listH), bgCol);
        dl->AddRect(ImVec2(listX, listY), ImVec2(listX + listW, listY + listH), lineCol);
        dl->PushClipRect(ImVec2(listX, listY), ImVec2(listX + listW, listY + listH), true);
        int sel = enumIndexForValue(row, row.value);
        for (int i = 0; i < numOpts; i++) {
            float iy = listY - s.dropScroll + (float)i * kRowH;
            if (iy + kRowH < listY || iy > listY + listH) {
                continue;
            }
            bool hovOpt = inPanel && mx >= listX && mx < listX + listW && my >= iy && my < iy + kRowH;
            if (hovOpt) {
                dl->AddRectFilled(ImVec2(listX, iy), ImVec2(listX + listW, iy + kRowH), hoverCol);
            }
            ImU32 col = (i == sel) ? selectCol : textCol;
            if (i == sel) {
                dl->AddRectFilled(ImVec2(listX, iy), ImVec2(listX + 3.0f, iy + kRowH), selectCol);
            }
            drawTrackedText(
                dl, enumDisplayAt(row, i).c_str(), listX + 8.0f, iy + kRowH * 0.5f, fontPx, col,
                TextAlign::Left);
        }
        dl->PopClipRect();
    }
    dl->PopClipRect();
}

void drawControl(AppState &s) {
    ImGui::PushFont(imguiMonoFont(), 15.0f);
    if (ImGui::Button("FMS")) {
        commitEdit(s);
        loadFms(s);
        s.status = "loaded FMS";
    }
    ImGui::SameLine();
    if (ImGui::Button("CW")) {
        commitEdit(s);
        loadCw(s);
        s.status = "loaded CW";
    }
    ImGui::SameLine();
    if (ImGui::Button("None")) {
        commitEdit(s);
        loadNone(s);
        s.status = "no demod";
    }
    if (ImGui::Button("External change")) {
        for (auto &row : s.rows) {
            if (row.kind == ModemProps::ArgKind::Float) {
                row.value = "123456";
                s.status = "external update";
                break;
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Collapse")) {
        commitEdit(s);
        s.dropRow = -1;
        s.collapsed = !s.collapsed;
    }
    ImGui::Text("status: %s", s.status.c_str());
    ImGui::Text("writes:");
    for (auto &c : s.commits) {
        ImGui::Text("  %s", c.c_str());
    }
    ImGui::TextDisabled("click value: edit/toggle/dropdown");
    ImGui::TextDisabled("enter commits, esc cancels, tab advances");
    ImGui::PopFont();
}

} // namespace

const char *spikeClipGet() {
    char *text = SDL_GetClipboardText();
    static std::string cache;
    cache = text != nullptr ? text : "";
    SDL_free(text);
    return cache.c_str();
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "sdl init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("modemprops spike", 960, 640, SDL_WINDOW_RESIZABLE);
    if (win == nullptr) {
        std::fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    int ww = 0;
    int wh = 0;
    SDL_GetWindowSize(win, &ww, &wh);
    void *nwh = nullptr;
    void *ndt = nullptr;
#if defined(_WIN32)
    nwh = SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#elif defined(__linux__)
    const char *driver = SDL_GetCurrentVideoDriver();
    if (driver != nullptr && std::strcmp(driver, "x11") == 0) {
        nwh = (void *)(uintptr_t)SDL_GetNumberProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        ndt = SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
    } else {
        nwh = SDL_GetPointerProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
        ndt = SDL_GetPointerProperty(
            SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
    }
#elif defined(__APPLE__)
    nwh = SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
#endif
    int pxW = 0;
    int pxH = 0;
    SDL_GetWindowSizeInPixels(win, &pxW, &pxH);
    bgfx::Init init;
#if defined(__APPLE__)
    init.type = bgfx::RendererType::Metal;
#else
    init.type = bgfx::RendererType::OpenGL;
#endif
    init.reset = BGFX_RESET_VSYNC;
    init.swapChain.width = (uint32_t)pxW;
    init.swapChain.height = (uint32_t)pxH;
    init.swapChain.nwh = nwh;
    init.swapChain.ndt = ndt;
    if (!bgfx::init(init)) {
        std::fprintf(stderr, "bgfx init failed\n");
        return 1;
    }
    if (!imguiInitBackend()) {
        std::fprintf(stderr, "imgui backend init failed\n");
        return 1;
    }
    imguiSetClearColor(packClear(ThemeColor{0.1f, 0.1f, 0.1f, 1.0f}));
    SDL_StartTextInput(win);

    AppState s;
    loadFms(s);
    bool running = true;
    float mx = 0.0f;
    float my = 0.0f;
    bool left = false;
    bool mouseIn = true;
    uint64_t lastNs = SDL_GetTicksNS();
    double timeS = 0.0;
    while (running) {
        FrameEdges edges;
        char textAccum[64] = {0};
        size_t textLen = 0;
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT:
                running = false;
                break;
            case SDL_EVENT_WINDOW_RESIZED: {
                SDL_GetWindowSize(win, &ww, &wh);
                SDL_GetWindowSizeInPixels(win, &pxW, &pxH);
                bgfx::SwapChain desc{};
                desc.width = (uint32_t)pxW;
                desc.height = (uint32_t)pxH;
                desc.nwh = nwh;
                desc.ndt = ndt;
                bgfx::reset(BGFX_RESET_VSYNC, &desc);
                break;
            }
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
                mouseIn = true;
                break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                mouseIn = false;
                edges.mouseLeft = true;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                mx = ev.motion.x;
                my = ev.motion.y;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    left = true;
                    edges.leftPressed = true;
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    left = false;
                    edges.leftReleased = true;
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                edges.wheel += (int)ev.wheel.y;
                break;
            case SDL_EVENT_KEY_DOWN: {
                bool ctrl = (ev.key.mod & SDL_KMOD_CTRL) != 0;
                bool alt = (ev.key.mod & SDL_KMOD_ALT) != 0;
                if (ctrl && !alt && !ev.key.repeat) {
                    if (s.editRow >= 0) {
                        if (ev.key.key == SDLK_C && s.edit.selectAll) {
                            SDL_SetClipboardText(s.edit.text.c_str());
                        } else if (ev.key.key == SDLK_X && s.edit.selectAll) {
                            SDL_SetClipboardText(s.edit.text.c_str());
                            s.edit.text.clear();
                            s.edit.cursor = 0;
                            s.edit.selectAll = false;
                        } else if (ev.key.key == SDLK_V) {
                            const char *clip = spikeClipGet();
                            ModemProps::ArgKind k = s.rows[(size_t)s.editRow].kind;
                            ModemProps::editInsertText(s.edit, clip, allowedFor(k));
                        } else if (ev.key.key == SDLK_A) {
                            ModemProps::editSelectAll(s.edit);
                        }
                    }
                    break;
                }
                if (ev.key.repeat && (ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER
                        || ev.key.key == SDLK_ESCAPE || ev.key.key == SDLK_TAB)) {
                    break;
                }
                GridKey k = sdlGridKey(ev.key.key);
                if ((int)k >= 0 && edges.numKeys < 8) {
                    edges.keys[edges.numKeys++] = k;
                }
                break;
            }
            case SDL_EVENT_TEXT_INPUT: {
                bool ctrl = (SDL_GetModState() & SDL_KMOD_CTRL) != 0;
                bool alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
                if (!ctrl && !alt) {
                    size_t len = std::strlen(ev.text.text);
                    if (textLen + len < sizeof(textAccum)) {
                        std::memcpy(textAccum + textLen, ev.text.text, len + 1);
                        textLen += len;
                    }
                }
                break;
            }
            default:
                break;
            }
        }
        std::memcpy(edges.text, textAccum, sizeof(edges.text));
        float fbScale = SDL_GetWindowDisplayScale(win);
        if (fbScale <= 0.0f) {
            fbScale = 1.0f;
        }
        uint64_t nowNs = SDL_GetTicksNS();
        float dt = (float)((double)(nowNs - lastNs) / 1000000000.0);
        lastNs = nowNs;
        timeS += dt;

        float gridW = ww < 520 ? (float)ww : 440.0f;
        if (s.collapsed) {
            gridW = 48.0f;
        }
        bool inGrid = mouseIn && mx < gridW;
        updateGrid(s, edges, mx, my, left, inGrid, gridW, (float)wh);

        ImguiInput in;
        in.mx = mx;
        in.my = my;
        in.left = left;
        imguiBeginFrame(in, ww, wh, dt, fbScale);
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(gridW, (float)wh));
        ImGui::Begin("Props", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
                | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        drawGrid(s, ImGui::GetWindowDrawList(), 0.0f, 0.0f, gridW, (float)wh, mx, my, inGrid, timeS);
        ImGui::End();
        ImGui::SetNextWindowPos(ImVec2(gridW, 0.0f));
        ImGui::SetNextWindowSize(ImVec2((float)ww - gridW, (float)wh));
        ImGui::Begin("Control", nullptr,
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
        drawControl(s);
        ImGui::End();
        imguiEndFrame(0);
        bgfx::frame();
    }
    SDL_StopTextInput(win);
    imguiShutdownBackend();
    bgfx::shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
