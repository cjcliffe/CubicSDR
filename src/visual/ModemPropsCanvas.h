// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <string>
#include <utility>
#include <vector>

#include "ui/imgui/PanelView.h"
#include "DemodulatorInstance.h"
#include "ModemProps.h"
#include "Modem.h"

class ModemPropsCanvas : public PanelView {
public:
    explicit ModemPropsCanvas();
    ~ModemPropsCanvas() override;

    void initProperties(ModemArgInfoList newArgs, const DemodulatorInstancePtr &demodInstance);
    void setCollapsed(bool state);
    bool isCollapsed() const;
    void fitColumns(int widthPx = -1);
    bool capturesKeys() const { return editRow >= 0 || dropRow >= 0; }
    void updateTheme();
    int collapsedWidth() const;
    int expandedWidth() const;
    void editCopy() override;
    void editCut() override;
    void editPaste() override;
    void editSelectAll() override;

private:
    void drawView(const BgfxEdges &edges, float mx, float my) override;
    void applyWrite(const std::string &key, const std::string &value);
    void commitEditRow();
    void commitEditors() override;

    std::string title = "Modem Settings";
    std::vector<ModemProps::GridRow> rows;
    DemodulatorInstancePtr demodContext;
    bool collapsed = false;
    float scrollY = 0.0f;
    float labelFrac = 0.45f;
    int editRow = -1;
    ModemProps::EditState edit;
    int dropRow = -1;
    float dropScroll = 0.0f;
    bool dragScroll = false;
    float dragGrabY = 0.0f;
    int tipRow = -2;

    bool audioEnumerated = false;
    std::vector<std::pair<std::string, std::string>> audioOutputs;
};
