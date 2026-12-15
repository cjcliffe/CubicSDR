// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "viewmodel/BookmarkTree.h"

using namespace BookmarkTree;

namespace {

EntryIn makeEntry(ItemType type, const std::string &token, const std::wstring &label) {
    EntryIn e;
    e.type = type;
    e.token = token;
    e.label = label;
    e.matchText = label;
    return e;
}

TreeInput makeInput() {
    TreeInput in;
    EntryIn a = makeEntry(ItemType::Active, "d1", L"146.52 FM");
    in.active.push_back(a);
    GroupIn g;
    g.name = "Ham";
    g.expanded = true;
    g.entries.push_back(makeEntry(ItemType::Bookmark, "b1", L"146.52 FM"));
    g.entries.push_back(makeEntry(ItemType::Bookmark, "b2", L"446.00 FM"));
    in.groups.push_back(g);
    GroupIn g2;
    g2.name = "Air";
    g2.expanded = false;
    g2.entries.push_back(makeEntry(ItemType::Bookmark, "b3", L"121.50 AM"));
    in.groups.push_back(g2);
    in.recent.push_back(makeEntry(ItemType::Recent, "r1", L"146.52 FM"));
    EntryIn range;
    range.type = ItemType::Range;
    range.token = "rg1";
    range.label = L"2m Band";
    range.matchText = L"2m Band";
    in.ranges.push_back(range);
    return in;
}

} // namespace

TEST_SUITE("BookmarkTree") {
    TEST_CASE("rows list branches in fixed order") {
        TreeInput in = makeInput();
        in.branchExpanded[0] = false;
        in.branchExpanded[1] = false;
        in.branchExpanded[2] = false;
        in.branchExpanded[3] = false;
        in.branchExpanded[4] = false;
        std::vector<TreeRow> rows = buildRows(in);
        CHECK(rows.size() == 5);
        CHECK(rows[0].token == "branch:active");
        CHECK(rows[1].token == "branch:bookmarks");
        CHECK(rows[2].token == "branch:recent");
        CHECK(rows[3].token == "branch:ranges");
        CHECK(rows[4].token == "branch:bands");
        CHECK(rows[0].depth == 0);
    }

    TEST_CASE("rows nest groups and entries by depth") {
        std::vector<TreeRow> rows = buildRows(makeInput());
        CHECK(rows.size() == 12);
        CHECK(rows[0].type == ItemType::Branch);
        CHECK(rows[1].type == ItemType::Active);
        CHECK(rows[1].depth == 1);
        CHECK(rows[3].type == ItemType::Group);
        CHECK(rows[3].depth == 1);
        CHECK(rows[4].type == ItemType::Bookmark);
        CHECK(rows[4].depth == 2);
        CHECK(rows[4].group == "Ham");
        CHECK(rows[6].type == ItemType::Group);
        CHECK(rows[6].label == L"Air");
        CHECK(rows[7].type == ItemType::Branch);
        CHECK(rows[8].type == ItemType::Recent);
        CHECK(rows[10].type == ItemType::Range);
    }

    TEST_CASE("collapsed groups hide entries") {
        TreeInput in = makeInput();
        in.groups[0].expanded = false;
        std::vector<TreeRow> rows = buildRows(in);
        for (size_t i = 0; i < rows.size(); i++) {
            CHECK(rows[i].token != "b1");
        }
    }

    TEST_CASE("search filters leaves") {
        TreeInput in = makeInput();
        in.keywords.push_back(L"446");
        std::vector<TreeRow> rows = buildRows(in);
        bool saw446 = false;
        bool saw146 = false;
        for (size_t i = 0; i < rows.size(); i++) {
            if (rows[i].token == "b2") {
                saw446 = true;
            }
            if (rows[i].token == "b1") {
                saw146 = true;
            }
        }
        CHECK(saw446);
        CHECK(!saw146);
    }

    TEST_CASE("bands branch lists entries") {
        TreeInput in = makeInput();
        EntryIn band = makeEntry(ItemType::Band, "bd1", L"2 Meters");
        in.bands.push_back(band);
        std::vector<TreeRow> rows = buildRows(in);
        bool sawBand = false;
        for (size_t i = 0; i < rows.size(); i++) {
            if (rows[i].token == "bd1") {
                sawBand = true;
                CHECK(rows[i].type == ItemType::Band);
                CHECK(rows[i].depth == 1);
            }
        }
        CHECK(sawBand);
    }

    TEST_CASE("search filters bands branch") {
        TreeInput in = makeInput();
        EntryIn band = makeEntry(ItemType::Band, "bd1", L"2 Meters");
        in.bands.push_back(band);
        in.branchExpanded[4] = false;
        in.keywords.push_back(L"meters");
        std::vector<TreeRow> rows = buildRows(in);
        bool sawBranch = false;
        bool sawBand = false;
        for (size_t i = 0; i < rows.size(); i++) {
            if (rows[i].token == "branch:bands") {
                sawBranch = true;
                CHECK(rows[i].expanded);
            }
            if (rows[i].token == "bd1") {
                sawBand = true;
            }
        }
        CHECK(sawBranch);
        CHECK(sawBand);
    }

    TEST_CASE("leaf rows cover selectable types") {
        CHECK(isLeafRow(ItemType::Active));
        CHECK(isLeafRow(ItemType::Bookmark));
        CHECK(isLeafRow(ItemType::Recent));
        CHECK(isLeafRow(ItemType::Range));
        CHECK(isLeafRow(ItemType::Band));
        CHECK(!isLeafRow(ItemType::Branch));
        CHECK(!isLeafRow(ItemType::Group));
    }

    TEST_CASE("search filters range branch") {
        TreeInput in = makeInput();
        in.branchExpanded[3] = false;
        in.keywords.push_back(L"2m");
        std::vector<TreeRow> rows = buildRows(in);
        bool sawBranch = false;
        bool sawRange = false;
        for (size_t i = 0; i < rows.size(); i++) {
            if (rows[i].token == "branch:ranges") {
                sawBranch = true;
                CHECK(rows[i].expanded);
            }
            if (rows[i].token == "rg1") {
                sawRange = true;
            }
        }
        CHECK(sawBranch);
        CHECK(sawRange);
    }

    TEST_CASE("search expands bookmark branches") {
        TreeInput in = makeInput();
        in.groups[1].expanded = false;
        in.branchExpanded[1] = false;
        in.keywords.push_back(L"121");
        std::vector<TreeRow> rows = buildRows(in);
        bool saw121 = false;
        for (size_t i = 0; i < rows.size(); i++) {
            if (rows[i].token == "b3") {
                saw121 = true;
            }
            if (rows[i].token == "branch:bookmarks") {
                CHECK(rows[i].expanded);
            }
        }
        CHECK(saw121);
    }

    TEST_CASE("keyword match requires every word case-insensitively") {
        std::vector<std::wstring> keys;
        keys.push_back(L"146");
        keys.push_back(L"fm");
        CHECK(isKeywordMatch(L"146.52 FM", keys));
        CHECK(!isKeywordMatch(L"446.00 FM", keys));
        CHECK(!isKeywordMatch(L"146.52 AM", keys));
        std::vector<std::wstring> empty;
        CHECK(isKeywordMatch(L"anything", empty));
    }

    TEST_CASE("keyword parse splits and drops placeholder") {
        std::vector<std::wstring> keys = parseKeywords(L"  146 FM  ");
        CHECK(keys.size() == 2);
        CHECK(keys[0] == L"146");
        CHECK(keys[1] == L"fm");
        std::vector<std::wstring> none = parseKeywords(L"Search..");
        CHECK(none.empty());
        std::vector<std::wstring> blank = parseKeywords(L"   ");
        CHECK(blank.empty());
    }

    TEST_CASE("selection prefers focus then previous then auto") {
        std::vector<TreeRow> rows = buildRows(makeInput());
        SelectionHints hints;
        hints.focusToken = "b2";
        hints.prevToken = "b1";
        hints.autoToken = "d1";
        CHECK(resolveSelection(rows, hints) == 5);
        hints.focusToken = "gone";
        CHECK(resolveSelection(rows, hints) == 4);
        hints.prevToken = "gone";
        CHECK(resolveSelection(rows, hints) == 1);
        hints.autoToken = "gone";
        CHECK(resolveSelection(rows, hints) == -1);
    }

    TEST_CASE("buttons match selection type") {
        std::vector<PropButton> active = buttonsFor(ItemType::Active, Branch::Active, false);
        CHECK(active.size() == 3);
        CHECK(active[0] == PropButton::GroupChoice);
        CHECK(active[1] == PropButton::StartRecording);
        CHECK(active[2] == PropButton::RemoveActive);
        std::vector<PropButton> rec = buttonsFor(ItemType::Active, Branch::Active, true);
        CHECK(rec[1] == PropButton::StopRecording);
        std::vector<PropButton> bm = buttonsFor(ItemType::Bookmark, Branch::Bookmarks, false);
        CHECK(bm.size() == 3);
        CHECK(bm[1] == PropButton::ActivateBookmark);
        CHECK(bm[2] == PropButton::RemoveBookmark);
        std::vector<PropButton> grp = buttonsFor(ItemType::Group, Branch::Bookmarks, false);
        CHECK(grp.size() == 1);
        CHECK(grp[0] == PropButton::RemoveGroup);
        std::vector<PropButton> range = buttonsFor(ItemType::Range, Branch::Ranges, false);
        CHECK(range.size() == 3);
        CHECK(range[0] == PropButton::GoToRange);
        CHECK(range[1] == PropButton::UpdateRange);
        CHECK(range[2] == PropButton::RemoveRange);
        std::vector<PropButton> bb = buttonsFor(ItemType::Branch, Branch::Bookmarks, false);
        CHECK(bb.size() == 1);
        CHECK(bb[0] == PropButton::AddGroup);
        std::vector<PropButton> rb = buttonsFor(ItemType::Branch, Branch::Recent, false);
        CHECK(rb.size() == 1);
        CHECK(rb[0] == PropButton::ClearRecents);
        std::vector<PropButton> ab = buttonsFor(ItemType::Branch, Branch::Active, false);
        CHECK(ab.empty());
        std::vector<PropButton> ranges = buttonsFor(ItemType::Branch, Branch::Ranges, false);
        CHECK(ranges.size() == 2);
        CHECK(ranges[0] == PropButton::AddRange);
        CHECK(ranges[1] == PropButton::ClearRanges);
        std::vector<PropButton> bands = buttonsFor(ItemType::Branch, Branch::Bands, false);
        CHECK(bands.empty());
        std::vector<PropButton> band = buttonsFor(ItemType::Band, Branch::Bands, false);
        CHECK(band.size() == 1);
        CHECK(band[0] == PropButton::GoToRange);
    }

    TEST_CASE("props fields match selection type") {
        PropsFields active = propsFieldsFor(ItemType::Active, Branch::Active);
        CHECK(active.showLabel);
        CHECK(active.labelEditable);
        CHECK(active.showFreq);
        CHECK(active.freqClickable);
        CHECK(active.showBw);
        CHECK(active.bwClickable);
        CHECK(active.showMode);
        PropsFields bm = propsFieldsFor(ItemType::Bookmark, Branch::Bookmarks);
        CHECK(bm.showLabel);
        CHECK(!bm.freqClickable);
        CHECK(!bm.bwClickable);
        PropsFields group = propsFieldsFor(ItemType::Group, Branch::Bookmarks);
        CHECK(group.showLabel);
        CHECK(!group.showFreq);
        PropsFields range = propsFieldsFor(ItemType::Range, Branch::Ranges);
        CHECK(range.showLabel);
        CHECK(range.showFreq);
        CHECK(range.showBw);
        PropsFields branch = propsFieldsFor(ItemType::Branch, Branch::Active);
        CHECK(!branch.showLabel);
        PropsFields rangeBranch = propsFieldsFor(ItemType::Branch, Branch::Ranges);
        CHECK(rangeBranch.showLabel);
        CHECK(rangeBranch.labelEditable);
        CHECK(!rangeBranch.showFreq);
        PropsFields band = propsFieldsFor(ItemType::Band, Branch::Bands);
        CHECK(!band.showLabel);
        CHECK(!band.showFreq);
        CHECK(!band.showBw);
        CHECK(!band.showMode);
    }

    TEST_CASE("button labels match selection") {
        CHECK(buttonLabel(PropButton::GroupChoice, ItemType::Active) == "Bookmark..");
        CHECK(buttonLabel(PropButton::GroupChoice, ItemType::Bookmark) == "Move to..");
        CHECK(buttonLabel(PropButton::StartRecording, ItemType::Active) == "Start Recording");
        CHECK(buttonLabel(PropButton::AddRange, ItemType::Branch) == "Add Active");
        CHECK(buttonLabel(PropButton::ClearRanges, ItemType::Branch) == "Clear");
    }

    TEST_CASE("button layout flows and wraps once") {
        std::vector<PropButton> buttons;
        buttons.push_back(PropButton::GroupChoice);
        buttons.push_back(PropButton::ActivateBookmark);
        buttons.push_back(PropButton::RemoveBookmark);
        ButtonRect out[4];
        int n = layoutButtons(buttons, ItemType::Bookmark, 0.0f, 1000.0f, 15.0f, out, 4);
        CHECK(n == 3);
        CHECK(out[0].row == 0);
        CHECK(out[1].x0 > out[0].x1);
        int tight = layoutButtons(buttons, ItemType::Bookmark, 0.0f, 120.0f, 15.0f, out, 4);
        CHECK(tight == 3);
        CHECK(out[0].row == 0);
        CHECK(out[1].row == 1);
        CHECK(out[1].x0 == 0.0f);
    }

    TEST_CASE("drops resolve by source and target") {
        CHECK(resolveDrop(ItemType::Active, ItemType::Group, Branch::Bookmarks) == DropAction::BookmarkActive);
        CHECK(resolveDrop(ItemType::Recent, ItemType::Bookmark, Branch::Bookmarks) == DropAction::BookmarkRecent);
        CHECK(resolveDrop(ItemType::Bookmark, ItemType::Branch, Branch::Bookmarks) == DropAction::MoveBookmark);
        CHECK(resolveDrop(ItemType::Active, ItemType::Branch, Branch::Recent) == DropAction::None);
        CHECK(resolveDrop(ItemType::Range, ItemType::Group, Branch::Bookmarks) == DropAction::None);
        CHECK(resolveDrop(ItemType::Active, ItemType::Active, Branch::Active) == DropAction::None);
        CHECK(dropDeletesSource(ItemType::Recent));
        CHECK(!dropDeletesSource(ItemType::Active));
        CHECK(!dropDeletesSource(ItemType::Bookmark));
        CHECK(dragSourceAllowed(ItemType::Active));
        CHECK(!dragSourceAllowed(ItemType::Range));
        CHECK(!dragSourceAllowed(ItemType::Group));
    }
}
