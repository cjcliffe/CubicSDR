// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ModemPropsCanvas.h"

#include <imgui.h>

#include "ui/imgui/imgui_draw_util.h"
#include "CubicSDR.h"
#include "AppFrame.h"
#include "AudioThread.h"
#include "FontScale.h"

#include "wx/clipbrd.h"
#include "wx/cursor.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace {

const float kRowH = 22.0f;
const float kHeaderH = 24.0f;
const float kFontPx = 15.0f;
const float kScrollW = 12.0f;

ModemProps::ArgKind kindFor(const ModemArgInfo &arg) {
    using Type = ModemArgInfo::Type;
    switch (arg.type) {
    case Type::BOOL:
        return ModemProps::ArgKind::Bool;
    case Type::INT:
        return ModemProps::ArgKind::Int;
    case Type::FLOAT:
        return ModemProps::ArgKind::Float;
    case Type::STRING:
        return arg.options.empty() ? ModemProps::ArgKind::Text : ModemProps::ArgKind::Enum;
    default:
        return ModemProps::ArgKind::None;
    }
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

} // namespace

ModemPropsCanvas::ModemPropsCanvas() : PanelView() {
}

ModemPropsCanvas::~ModemPropsCanvas() = default;

void ModemPropsCanvas::initProperties(ModemArgInfoList newArgs, const DemodulatorInstancePtr &demodInstance) {
    demodContext = demodInstance;
    rows.clear();
    editRow = -1;
    dropRow = -1;
    scrollY = 0.0f;
    tipRow = -2;

    if (!demodInstance) {
        title = "Modem Settings";
        requestRefresh();
        return;
    }
    title = demodInstance->getDemodulatorType() + " Settings";

    if (!audioEnumerated) {
        audioEnumerated = true;
        std::vector<RtAudio::DeviceInfo> devices;
        AudioThread::enumerateDevices(devices);
        for (const auto &dev : devices) {
            if (dev.outputChannels) {
                audioOutputs.push_back({std::to_string(dev.ID), dev.name});
            }
        }
    }

    ModemProps::GridRow audio;
    audio.key = "._audio_output";
    audio.name = "Audio Out";
    audio.value = std::to_string(demodInstance->getOutputDevice());
    audio.description = "Set the current modem's audio output device.";
    audio.kind = ModemProps::ArgKind::Enum;
    for (const auto &dev : audioOutputs) {
        audio.options.push_back(dev.first);
        audio.optionNames.push_back(dev.second);
    }
    rows.push_back(audio);

    for (const auto &arg : newArgs) {
        ModemProps::ArgKind kind = kindFor(arg);
        if (kind == ModemProps::ArgKind::None) {
            continue;
        }
        ModemProps::GridRow row;
        row.key = arg.key;
        row.name = arg.name;
        row.value = arg.value;
        row.description = arg.description;
        row.kind = kind;
        row.hasRange = arg.range.minimum() != arg.range.maximum();
        row.rangeMin = arg.range.minimum();
        row.rangeMax = arg.range.maximum();
        row.options = arg.options;
        row.optionNames = arg.optionNames;
        rows.push_back(row);
    }

    fitColumns();
    requestRefresh();
}

void ModemPropsCanvas::setCollapsed(bool state) {
    collapsed = state;
    editRow = -1;
    dropRow = -1;
    requestRefresh();
}

bool ModemPropsCanvas::isCollapsed() const {
    return collapsed;
}

void ModemPropsCanvas::fitColumns(int widthPx) {
    int width = widthPx > 0 ? widthPx : viewSize().x;
    if (width <= 0) {
        return;
    }
    float fontPx = kFontPx * (float)FontScale::getScaleFactor();
    size_t maxChars = 0;
    for (const auto &row : rows) {
        maxChars = std::max(maxChars, row.name.size());
    }
    float frac = (float)((double)maxChars * 0.5 * fontPx + 32.0) / (float)width;
    if (frac < 0.25f) {
        frac = 0.25f;
    }
    if (frac > 0.65f) {
        frac = 0.65f;
    }
    labelFrac = frac;
    requestRefresh();
}

void ModemPropsCanvas::updateTheme() {
    requestRefresh();
}

int ModemPropsCanvas::collapsedWidth() const {
    double fs = FontScale::getScaleFactor();
    return (int)(28.0 * fs + 0.5);
}

int ModemPropsCanvas::expandedWidth() const {
    int steps = (int)FontScale::getScale() - (int)FontScale::Scale::SCALE_NORMAL;
    if (steps < 0) {
        steps = 0;
    }
    return 320 + 80 * steps;
}

void ModemPropsCanvas::editCopy() {
    if (editRow < 0 || !edit.selectAll) {
        return;
    }
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(edit.text.c_str())));
        wxTheClipboard->Close();
    }
    requestRefresh();
}

void ModemPropsCanvas::editCut() {
    if (editRow < 0 || !edit.selectAll) {
        return;
    }
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(edit.text.c_str())));
        wxTheClipboard->Close();
    }
    edit.text.clear();
    edit.cursor = 0;
    edit.selectAll = false;
    requestRefresh();
}

void ModemPropsCanvas::editPaste() {
    if (editRow < 0 || editRow >= (int)rows.size()) {
        return;
    }
    if (wxTheClipboard->Open()) {
        if (wxTheClipboard->IsSupported(wxDF_UNICODETEXT)) {
            wxTextDataObject data;
            wxTheClipboard->GetData(data);
            std::string clip = data.GetText().ToStdString();
            ModemProps::editInsertText(edit, clip.c_str(), allowedFor(rows[(size_t)editRow].kind));
        }
        wxTheClipboard->Close();
    }
    requestRefresh();
}

void ModemPropsCanvas::editSelectAll() {
    if (editRow < 0) {
        return;
    }
    ModemProps::editSelectAll(edit);
    requestRefresh();
}

void ModemPropsCanvas::commitEditRow() {
    if (editRow < 0 || editRow >= (int)rows.size()) {
        editRow = -1;
        return;
    }
    ModemProps::GridRow &row = rows[(size_t)editRow];
    ModemProps::CommitResult r = ModemProps::commitValue(row, edit.text);
    if (r.ok) {
        row.value = r.value;
        applyWrite(row.key, r.value);
    }
    editRow = -1;
}

void ModemPropsCanvas::commitEditors() {
    commitEditRow();
}

void ModemPropsCanvas::applyWrite(const std::string &key, const std::string &value) {
    if (!demodContext || !demodContext->isActive()) {
        return;
    }
    if (key == "._audio_output") {
        try {
            demodContext->setOutputDevice(std::stoi(value));
        } catch (const std::exception &) {
            return;
        }
        for (const auto &row : rows) {
            if (row.key == key) {
                int sel = ModemProps::enumIndexForValue(row, value);
                if (sel >= 0 && (size_t)sel < row.optionNames.size()) {
                    wxGetApp().getAppFrame()->setScopeDeviceName(row.optionNames[(size_t)sel]);
                }
                break;
            }
        }
        return;
    }
    demodContext->writeModemSetting(key, value);
}

void ModemPropsCanvas::drawView(const BgfxEdges &edges, float mx, float my) {
    using namespace ModemProps;
    ViewSize size = viewSize();
    ImGui::SetNextWindowPos(viewOrigin(), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)size.x, (float)size.y), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
    ImGui::Begin("ModemProps", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus
            | ImGuiWindowFlags_NoFocusOnAppearing);
    ImVec2 origin = ImGui::GetWindowPos();
    ImVec2 wsize = ImGui::GetWindowSize();
    ImDrawList *dl = ImGui::GetWindowDrawList();

    const RGBA4f &bg = ThemeMgr::mgr.currentTheme->generalBackground;
    const RGBA4f &text = ThemeMgr::mgr.currentTheme->text;
    const RGBA4f &btn = ThemeMgr::mgr.currentTheme->button;
    const RGBA4f &btnHl = ThemeMgr::mgr.currentTheme->buttonHighlight;
    ImU32 bgCol = packColor(bg.r, bg.g, bg.b);
    ImU32 headerCol = packColor(btn.r, btn.g, btn.b);
    ImU32 hoverCol = packColor(bg.r + 0.06f, bg.g + 0.06f, bg.b + 0.06f);
    ImU32 selectCol = packColor(btnHl.r, btnHl.g, btnHl.b);
    ImU32 lineCol = packColor(btn.r, btn.g, btn.b);
    ImU32 textCol = packColor(text.r, text.g, text.b);
    ImU32 dimCol = packColor(text.r * 0.65f, text.g * 0.65f, text.b * 0.65f);
    ImU32 darkCol = packColor(bg.r, bg.g, bg.b);
    ImU32 bandCol = IM_COL32(51, 102, 168, 255);

    float fs = (float)FontScale::getScaleFactor();
    float fontPx = kFontPx * fs;
    float rowH = kRowH * fs;
    float headerH = kHeaderH * fs;
    float ox = origin.x;
    float oy = origin.y;
    float w = wsize.x;
    float h = wsize.y;
    float lx = mx - ox;
    float ly = my - oy;
    bool inPanel = isMouseInView();
    int n = (int)rows.size();
    float contentH = contentHeight(n, rowH, headerH, collapsed);
    scrollY = clampScroll(scrollY, contentH, h);
    float splitX = ox + w * labelFrac;

    if (inPanel && edges.wheelRotV != 0 && !collapsed) {
        float notches = (float)edges.wheelRotV / 120.0f;
        if (dropRow >= 0) {
            dropScroll -= notches * rowH;
        } else {
            scrollY = clampScroll(scrollY - notches * rowH * 3.0f, contentH, h);
        }
    }

    float listY = 0.0f;
    float listH = 0.0f;
    int numOpts = 0;
    if (dropRow >= 0 && dropRow < n) {
        numOpts = (int)rows[(size_t)dropRow].options.size();
        listY = oy + headerH + (float)(dropRow + 1) * rowH - scrollY;
        listH = (float)numOpts * rowH;
        float maxH = 8.0f * rowH;
        if (listH > maxH) {
            listH = maxH;
        }
        float maxScroll = (float)numOpts * rowH - listH;
        if (dropScroll < 0.0f) {
            dropScroll = 0.0f;
        }
        if (dropScroll > maxScroll) {
            dropScroll = maxScroll > 0.0f ? maxScroll : 0.0f;
        }
    }

    auto commitEdit = [&]() { commitEditRow(); };

    if (dropRow >= 0) {
        for (int i = 0; i < edges.numKeys; i++) {
            if (edges.keys[i] == EditKey::Escape) {
                dropRow = -1;
            }
        }
        if (edges.leftPressed && inPanel) {
            int opt = -1;
            if (my >= listY && my < listY + listH) {
                opt = (int)((my - listY + dropScroll) / rowH);
            }
            if (opt >= 0 && opt < numOpts) {
                GridRow &row = rows[(size_t)dropRow];
                row.value = row.options[(size_t)opt];
                applyWrite(row.key, row.value);
                dropRow = -1;
            } else {
                float rowTop = oy + headerH + (float)dropRow * rowH - scrollY;
                bool onRow = my >= rowTop && my < rowTop + rowH && mx >= splitX;
                if (!onRow) {
                    dropRow = -1;
                }
            }
        }
    } else if (edges.leftPressed && inPanel && !(contentH > h && lx >= w - kScrollW)) {
        if (collapsed) {
            collapsed = false;
        } else if (hitHeader(ly, 0.0f, headerH, scrollY)) {
            commitEdit();
            dropRow = -1;
            collapsed = !collapsed;
        } else {
            int row = hitRow(ly, 0.0f, headerH, rowH, n, scrollY, collapsed);
            if (row < 0 || lx < splitX) {
                commitEdit();
            } else {
                GridRow &r = rows[(size_t)row];
                if (r.kind == ArgKind::Bool) {
                    commitEdit();
                    r.value = toggleBoolValue(r.value);
                    applyWrite(r.key, r.value);
                } else if (r.kind == ArgKind::Enum) {
                    commitEdit();
                    dropRow = row;
                    int sel = enumIndexForValue(r, r.value);
                    dropScroll = sel > 0 ? (float)sel * rowH : 0.0f;
                } else if (r.kind == ArgKind::Int || r.kind == ArgKind::Float || r.kind == ArgKind::Text) {
                    if (editRow != row) {
                        commitEdit();
                        editBegin(edit, r.value);
                        editRow = row;
                    }
                } else {
                    commitEdit();
                }
            }
        }
    }

    if (contentH > h) {
        float thumbH = h * h / contentH;
        if (thumbH < 20.0f) {
            thumbH = 20.0f;
        }
        float thumbY = oy + scrollY / contentH * h;
        if (edges.leftPressed && inPanel && lx >= w - kScrollW) {
            if (my >= thumbY && my < thumbY + thumbH) {
                dragScroll = true;
                dragGrabY = my - thumbY;
            } else {
                scrollY = clampScroll((ly / h) * contentH - h * 0.5f, contentH, h);
            }
        }
    }
    if (dragScroll) {
        if (edges.leftReleased) {
            dragScroll = false;
        } else if (contentH > h) {
            scrollY = clampScroll((my - dragGrabY) / h * contentH, contentH, h);
        }
    }

    if (editRow >= 0 && editRow < n) {
        GridRow &row = rows[(size_t)editRow];
        for (int i = 0; i < edges.numKeys; i++) {
            switch (edges.keys[i]) {
            case EditKey::Left:
                editMoveLeft(edit);
                break;
            case EditKey::Right:
                editMoveRight(edit);
                break;
            case EditKey::Home:
                editMoveHome(edit);
                break;
            case EditKey::End:
                editMoveEnd(edit);
                break;
            case EditKey::Backspace:
                editBackspace(edit);
                break;
            case EditKey::Delete:
                editDelete(edit);
                break;
            case EditKey::Enter:
                commitEdit();
                break;
            case EditKey::Escape:
                editRow = -1;
                break;
            case EditKey::Tab: {
                int from = editRow;
                commitEdit();
                int next = -1;
                for (int step = 1; step <= n; step++) {
                    int cand = (from + step) % n;
                    ArgKind k = rows[(size_t)cand].kind;
                    if (k == ArgKind::Int || k == ArgKind::Float || k == ArgKind::Text) {
                        next = cand;
                        break;
                    }
                }
                if (next >= 0) {
                    editBegin(edit, rows[(size_t)next].value);
                    editRow = next;
                }
                break;
            }
            }
            if (editRow < 0) {
                break;
            }
        }
        if (editRow >= 0 && edges.text[0] != '\0') {
            editInsertText(edit, edges.text, allowedFor(row.kind));
        }
    }

    int hover = -1;
    if (inPanel) {
        hover = hitRow(ly, 0.0f, headerH, rowH, n, scrollY, collapsed);
    }
    if (hover != tipRow) {
        tipRow = hover;
        if (hover >= 0 && !rows[(size_t)hover].description.empty()) {
            showHelpTip(rows[(size_t)hover].description);
        }
    }
    if (editRow >= 0) {
        requestCursor(wxCURSOR_IBEAM);
    } else if (hover >= 0 && hover < n) {
        ModemProps::ArgKind kind = rows[(size_t)hover].kind;
        if (kind == ModemProps::ArgKind::Enum || kind == ModemProps::ArgKind::Bool) {
            requestCursor(wxCURSOR_HAND);
        } else if (kind == ModemProps::ArgKind::None) {
            requestCursor(wxCURSOR_ARROW);
        } else {
            requestCursor(wxCURSOR_IBEAM);
        }
    } else {
        requestCursor(wxCURSOR_ARROW);
    }

    double nowS =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    bool blink = std::fmod(nowS * 2.0, 1.0) < 0.6;

    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), bgCol);
    dl->PushClipRect(ImVec2(ox, oy), ImVec2(ox + w, oy + h), true);
    if (collapsed) {
        dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), headerCol);
        float triCx = ox + 11.0f * fs;
        float triCy = oy + 12.0f * fs;
        dl->AddTriangleFilled(ImVec2(triCx - 4.0f, triCy - 5.0f), ImVec2(triCx - 4.0f, triCy + 5.0f),
            ImVec2(triCx + 4.0f, triCy), darkCol);
        drawVerticalText(dl, title.c_str(), ox + 7.0f * fs, oy + 24.0f * fs, fontPx, darkCol);
    } else {
        dl->AddRectFilled(ImVec2(ox, oy - scrollY), ImVec2(ox + w, oy - scrollY + headerH), headerCol);
        float triCx = ox + 12.0f * fs;
        float triCy = oy - scrollY + headerH * 0.5f;
        dl->AddTriangleFilled(ImVec2(triCx - 5.0f, triCy - 3.0f), ImVec2(triCx + 5.0f, triCy - 3.0f),
            ImVec2(triCx, triCy + 4.0f), darkCol);
        drawTrackedText(dl, title.c_str(), ox + 24.0f * fs, oy - scrollY + headerH * 0.5f, fontPx, darkCol,
            TextAlign::Left);
    }

    if (!collapsed) {
        for (int i = 0; i < n; i++) {
            const GridRow &row = rows[(size_t)i];
            float ry = oy - scrollY + headerH + (float)i * rowH;
            if (ry + rowH < oy || ry > oy + h) {
                continue;
            }
            if (i == hover) {
                dl->AddRectFilled(ImVec2(ox, ry), ImVec2(ox + w, ry + rowH), hoverCol);
            }
            drawTrackedText(
                dl, row.name.c_str(), ox + 8.0f * fs, ry + rowH * 0.5f, fontPx, dimCol, TextAlign::Left);
            float vx = splitX + 8.0f * fs;
            if (row.kind == ArgKind::Bool) {
                float bx = vx;
                float by = ry + (rowH - 12.0f * fs) * 0.5f;
                dl->AddRect(ImVec2(bx, by), ImVec2(bx + 12.0f * fs, by + 12.0f * fs), dimCol);
                if (row.value == "true") {
                    dl->AddRectFilled(ImVec2(bx + 2.0f * fs, by + 2.0f * fs),
                        ImVec2(bx + 10.0f * fs, by + 10.0f * fs), textCol);
                }
                drawTrackedText(dl, row.value.c_str(), bx + 18.0f * fs, ry + rowH * 0.5f, fontPx, textCol,
                    TextAlign::Left);
            } else if (row.kind == ArgKind::Enum) {
                int sel = enumIndexForValue(row, row.value);
                std::string disp = sel >= 0 ? enumDisplayAt(row, sel) : row.value;
                drawTrackedText(dl, disp.c_str(), vx, ry + rowH * 0.5f, fontPx, textCol, TextAlign::Left);
                float ax = ox + w - kScrollW - 14.0f * fs;
                float ay = ry + rowH * 0.5f;
                dl->AddTriangleFilled(ImVec2(ax - 5.0f, ay - 3.0f), ImVec2(ax + 5.0f, ay - 3.0f),
                    ImVec2(ax, ay + 4.0f), dimCol);
            } else {
                bool editing = (i == editRow);
                const std::string &shown = editing ? edit.text : row.value;
                if (editing) {
                    dl->AddRectFilled(ImVec2(splitX, ry), ImVec2(ox + w, ry + rowH), selectCol);
                    ImU32 editTextCol = darkCol;
                    if (edit.selectAll) {
                        float tw = (float)utf8CountChars(shown.c_str(), shown.size()) * fontPx * 0.5f;
                        dl->AddRectFilled(ImVec2(vx, ry + 3.0f), ImVec2(vx + tw, ry + rowH - 3.0f), bandCol);
                        editTextCol = textCol;
                    }
                    drawTrackedText(dl, shown.c_str(), vx, ry + rowH * 0.5f, fontPx, editTextCol,
                        TextAlign::Left);
                    if (blink && !edit.selectAll) {
                        float cx = vx + (float)utf8CountChars(shown.c_str(), edit.cursor) * fontPx * 0.5f;
                        dl->AddLine(ImVec2(cx, ry + 3.0f), ImVec2(cx, ry + rowH - 3.0f), darkCol);
                    }
                } else {
                    drawTrackedText(
                        dl, shown.c_str(), vx, ry + rowH * 0.5f, fontPx, textCol, TextAlign::Left);
                }
            }
            dl->AddLine(ImVec2(ox, ry + rowH), ImVec2(ox + w, ry + rowH), lineCol);
        }
        dl->AddLine(ImVec2(splitX, oy), ImVec2(splitX, oy + h), lineCol);
    }

    if (contentH > h) {
        float thumbH = h * h / contentH;
        if (thumbH < 20.0f) {
            thumbH = 20.0f;
        }
        float thumbY = oy + scrollY / contentH * h;
        dl->AddRectFilled(ImVec2(ox + w - kScrollW, oy), ImVec2(ox + w, oy + h), hoverCol);
        dl->AddRectFilled(ImVec2(ox + w - kScrollW + 2.0f, thumbY), ImVec2(ox + w - 2.0f, thumbY + thumbH),
            dimCol);
    }

    if (dropRow >= 0 && dropRow < n) {
        const GridRow &row = rows[(size_t)dropRow];
        int numOpts = (int)row.options.size();
        float listY = oy + headerH + (float)(dropRow + 1) * rowH - scrollY;
        float listH = (float)numOpts * rowH;
        float maxH = 8.0f * rowH;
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
            float iy = listY - dropScroll + (float)i * rowH;
            if (iy + rowH < listY || iy > listY + listH) {
                continue;
            }
            bool hovOpt = inPanel && mx >= listX && mx < listX + listW && my >= iy && my < iy + rowH;
            if (hovOpt) {
                dl->AddRectFilled(ImVec2(listX, iy), ImVec2(listX + listW, iy + rowH), hoverCol);
            }
            ImU32 col = (i == sel) ? selectCol : textCol;
            if (i == sel) {
                dl->AddRectFilled(ImVec2(listX, iy), ImVec2(listX + 3.0f, iy + rowH), selectCol);
            }
            drawTrackedText(
                dl, enumDisplayAt(row, i).c_str(), listX + 8.0f * fs, iy + rowH * 0.5f, fontPx, col,
                TextAlign::Left);
        }
        dl->PopClipRect();
    }
    dl->PopClipRect();

    ImGui::End();
    ImGui::PopStyleVar(2);
}
