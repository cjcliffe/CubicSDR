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
    void editCopy() override;
    void editCut() override;
    void editPaste() override;
    void editSelectAll() override;

private:
    void drawView(const BgfxEdges &edges, float mx, float my) override;
    void rebuild();
    void selectRow(int row);
    void activateRow(int row);
    void activateBookmark(const BookmarkEntryPtr &bmEnt);
    void activateRange(const BookmarkRangeEntryPtr &rangeEnt);
    void removeRow(int row);
    void commitLabel();
    void pressButton(BookmarkTree::PropButton id);
    void bookmarkInto(const std::string &srcToken, const std::string &group);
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
    bool branchExpanded[4] = {true, true, true, true};

    int sel = -1;
    float scrollY = 0.0f;
    ModemProps::EditState searchEdit;
    bool searchFocused = false;
    std::string lastSearch;
    ModemProps::EditState labelEdit;
    bool labelEditing = false;
    bool groupDropOpen = false;
    float groupDropScroll = 0.0f;
    bool dragging = false;
    bool dragArmed = false;
    bool dragScroll = false;
    float dragGrabY = 0.0f;
    float pressX = 0.0f;
    float pressY = 0.0f;
    int dragRow = -1;
    bool menuOpen = false;
    float menuX = 0.0f;
    float menuY = 0.0f;

    std::atomic<bool> doUpdate{false};
};
