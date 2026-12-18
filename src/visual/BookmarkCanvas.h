// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <atomic>
#include <map>
#include <string>
#include <vector>

#include "ui/imgui/PanelView.h"
#include "BookmarkTree.h"
#include "ModemProps.h"
#include "DemodulatorInstance.h"
#include "BookmarkMgr.h"

class BookmarkCanvas : public PanelView {
public:
    explicit BookmarkCanvas();
    ~BookmarkCanvas() override;

    void updateActiveList();
    void updateActiveLabels();
    void updateBookmarks();
    void updateBookmarks(const std::string &group);
    bool getExpandState(const std::string &branch);
    void setExpandState(const std::string &branch, bool expanded);
    void updateTheme();
    void pollUpdates();
    bool capturesKeys() const;
    void commitEditors() override;
    void setCollapsed(bool state);
    bool isCollapsed() const;
    int collapsedWidth() const;
    float fitWidth() const;

private:
    void drawView(const BgfxEdges &edges, float mx, float my) override;
    void drawTreeRow(int row, bool &ctxOpen);
    void acceptDrop(const BookmarkTree::TreeRow &dst);
    void rebuild();
    void selectRow(int row);
    void seedEditors();
    void activateRow(int row);
    void activateBookmark(const BookmarkEntryPtr &bmEnt);
    void activateRange(const BookmarkRangeEntryPtr &rangeEnt);
    void removeRow(int row);
    void commitLabel();
    void commitFreq();
    void commitBw();
    void commitMode(const std::string &mode);
    void pressButton(BookmarkTree::PropButton id);
    void bookmarkInto(const std::string &srcToken, const std::string &group);
    void groupMenuItems(const std::string &srcToken);
    void addGroupHere(const std::string &name);
    std::wstring labelFor(const std::string &token, BookmarkTree::ItemType type) const;
    std::string freqFor(const std::string &token, BookmarkTree::ItemType type) const;
    std::string bwFor(const std::string &token, BookmarkTree::ItemType type) const;
    std::string modeFor(const std::string &token, BookmarkTree::ItemType type) const;

    BookmarkTree::TreeInput input;
    std::vector<BookmarkTree::TreeRow> rows;
    BookmarkTree::SelectionHints hints;
    std::map<std::string, DemodulatorInstancePtr> demods;
    std::map<std::string, BookmarkEntryPtr> bookmarks;
    std::map<std::string, BookmarkEntryPtr> recents;
    std::map<std::string, BookmarkRangeEntryPtr> ranges;
    bool branchExpanded[5] = {true, true, true, true, true};

    int sel = -1;
    char searchBuf[256] = {0};
    bool searchActive = false;
    int searchEpoch = 0;
    std::string lastSearch;
    int totalLeaves = 0;
    bool jumpToSel = false;
    char labelBuf[256] = {0};
    std::string committedLabel;
    bool labelEditing = false;
    bool focusLabelOnce = false;
    int labelEpoch = 0;
    char freqBuf[64] = {0};
    std::string committedFreq;
    bool freqEditing = false;
    int freqEpoch = 0;
    char bwBuf[64] = {0};
    std::string committedBw;
    bool bwEditing = false;
    int bwEpoch = 0;
    std::string lastSeededToken;

    std::atomic<bool> doUpdate{false};
    bool collapsed = false;
};
