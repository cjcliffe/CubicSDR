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
    bool capturesKeys() const { return editingUI; }
    void updateTheme();
    int collapsedWidth() const;
    int expandedWidth() const;

private:
    void drawView(const BgfxEdges &edges, float mx, float my) override;
    void applyWrite(const std::string &key, const std::string &value);
    void commitRowValue(ModemProps::GridRow &row);
    void drawPropRow(ModemProps::GridRow &row, bool escNow, bool &anyHover);
    void commitEditors() override;

    std::string title = "Modem Settings";
    std::vector<ModemProps::GridRow> rows;
    DemodulatorInstancePtr demodContext;
    bool collapsed = false;
    int rebuildEpoch = 0;
    bool editingUI = false;

    bool audioEnumerated = false;
    std::vector<std::pair<std::string, std::string>> audioOutputs;
};
