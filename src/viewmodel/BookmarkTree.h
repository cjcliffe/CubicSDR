// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

// Pure bookmark tree state: flattened rows, search filter, selection
// restore, per-selection buttons and props, and drag-drop resolution.

#pragma once

#include <cwctype>
#include <string>
#include <vector>

namespace BookmarkTree {

enum class ItemType { Branch, Group, Active, Bookmark, Recent, Range, Band };

enum class Branch { Active, Bookmarks, Recent, Ranges, Bands };

inline std::string branchToken(Branch branch) {
    switch (branch) {
    case Branch::Active:
        return "branch:active";
    case Branch::Bookmarks:
        return "branch:bookmarks";
    case Branch::Recent:
        return "branch:recent";
    case Branch::Ranges:
        return "branch:ranges";
    case Branch::Bands:
        return "branch:bands";
    }
    return "branch:ranges";
}

inline std::string branchName(Branch branch) {
    switch (branch) {
    case Branch::Active:
        return "Active";
    case Branch::Bookmarks:
        return "Bookmarks";
    case Branch::Recent:
        return "Recent";
    case Branch::Ranges:
        return "Ranges";
    case Branch::Bands:
        return "Bands";
    }
    return "Ranges";
}

inline bool isLeafRow(ItemType type) {
    return type == ItemType::Active || type == ItemType::Bookmark || type == ItemType::Recent
        || type == ItemType::Range || type == ItemType::Band;
}

struct EntryIn {
    ItemType type = ItemType::Bookmark;
    std::string token;
    std::wstring label;
    std::wstring matchText;
    bool recording = false;
};

struct GroupIn {
    std::string name;
    bool expanded = true;
    std::vector<EntryIn> entries;
};

struct TreeInput {
    std::vector<EntryIn> active;
    std::vector<GroupIn> groups;
    std::vector<EntryIn> recent;
    std::vector<EntryIn> ranges;
    std::vector<EntryIn> bands;
    bool branchExpanded[5] = {true, true, true, true, true};
    std::vector<std::wstring> keywords;
};

struct TreeRow {
    ItemType type = ItemType::Branch;
    Branch branch = Branch::Active;
    std::string token;
    std::wstring label;
    std::string group;
    int depth = 0;
    bool expanded = false;
    bool recording = false;
};

inline bool isKeywordMatch(const std::wstring &searchStr, const std::vector<std::wstring> &keywords) {
    std::wstring str = searchStr;
    for (size_t i = 0; i < str.size(); i++) {
        str[i] = std::towlower(str[i]);
    }
    for (size_t i = 0; i < keywords.size(); i++) {
        if (str.find(keywords[i]) == std::wstring::npos) {
            return false;
        }
    }
    return true;
}

inline std::vector<std::wstring> parseKeywords(const std::wstring &text) {
    std::vector<std::wstring> keywords;
    std::wstring lower = text;
    for (size_t i = 0; i < lower.size(); i++) {
        lower[i] = std::towlower(lower[i]);
    }
    size_t i = 0;
    while (i < lower.size()) {
        while (i < lower.size() && lower[i] == L' ') {
            i++;
        }
        size_t beg = i;
        while (i < lower.size() && lower[i] != L' ') {
            i++;
        }
        if (i > beg) {
            std::wstring word = lower.substr(beg, i - beg);
            if (word.find(L"search.") == std::wstring::npos) {
                keywords.push_back(word);
            }
        }
    }
    return keywords;
}

inline std::vector<TreeRow> buildRows(const TreeInput &in) {
    std::vector<TreeRow> rows;
    bool searching = !in.keywords.empty();
    const Branch order[5] = {
        Branch::Active, Branch::Bookmarks, Branch::Recent, Branch::Ranges, Branch::Bands};
    for (int b = 0; b < 5; b++) {
        TreeRow branch;
        branch.type = ItemType::Branch;
        branch.branch = order[b];
        branch.token = branchToken(order[b]);
        std::string branchLabel = branchName(order[b]);
        branch.label = std::wstring(branchLabel.begin(), branchLabel.end());
        branch.depth = 0;
        bool stored = in.branchExpanded[b];
        if (order[b] == Branch::Active) {
            branch.expanded = stored;
        } else {
            branch.expanded = searching || stored;
        }
        rows.push_back(branch);
        if (!branch.expanded) {
            continue;
        }
        if (order[b] == Branch::Active) {
            for (size_t i = 0; i < in.active.size(); i++) {
                const EntryIn &e = in.active[i];
                if (searching && !isKeywordMatch(e.matchText, in.keywords)) {
                    continue;
                }
                TreeRow row;
                row.type = ItemType::Active;
                row.branch = order[b];
                row.token = e.token;
                row.label = e.label;
                row.depth = 1;
                row.recording = e.recording;
                rows.push_back(row);
            }
        } else if (order[b] == Branch::Bookmarks) {
            for (size_t g = 0; g < in.groups.size(); g++) {
                const GroupIn &grp = in.groups[g];
                TreeRow grow;
                grow.type = ItemType::Group;
                grow.branch = order[b];
                grow.token = "group:" + grp.name;
                grow.label = std::wstring(grp.name.begin(), grp.name.end());
                grow.group = grp.name;
                grow.depth = 1;
                grow.expanded = searching || grp.expanded;
                rows.push_back(grow);
                if (!grow.expanded) {
                    continue;
                }
                for (size_t i = 0; i < grp.entries.size(); i++) {
                    const EntryIn &e = grp.entries[i];
                    if (searching && !isKeywordMatch(e.matchText, in.keywords)) {
                        continue;
                    }
                    TreeRow row;
                    row.type = ItemType::Bookmark;
                    row.branch = order[b];
                    row.token = e.token;
                    row.label = e.label;
                    row.group = grp.name;
                    row.depth = 2;
                    rows.push_back(row);
                }
            }
        } else if (order[b] == Branch::Recent) {
            for (size_t i = 0; i < in.recent.size(); i++) {
                const EntryIn &e = in.recent[i];
                if (searching && !isKeywordMatch(e.matchText, in.keywords)) {
                    continue;
                }
                TreeRow row;
                row.type = ItemType::Recent;
                row.branch = order[b];
                row.token = e.token;
                row.label = e.label;
                row.depth = 1;
                rows.push_back(row);
            }
        } else if (order[b] == Branch::Ranges) {
            for (size_t i = 0; i < in.ranges.size(); i++) {
                const EntryIn &e = in.ranges[i];
                if (searching && !isKeywordMatch(e.matchText, in.keywords)) {
                    continue;
                }
                TreeRow row;
                row.type = ItemType::Range;
                row.branch = order[b];
                row.token = e.token;
                row.label = e.label;
                row.depth = 1;
                rows.push_back(row);
            }
        } else if (order[b] == Branch::Bands) {
            for (size_t i = 0; i < in.bands.size(); i++) {
                const EntryIn &e = in.bands[i];
                if (searching && !isKeywordMatch(e.matchText, in.keywords)) {
                    continue;
                }
                TreeRow row;
                row.type = ItemType::Band;
                row.branch = order[b];
                row.token = e.token;
                row.label = e.label;
                row.depth = 1;
                rows.push_back(row);
            }
        }
    }
    return rows;
}

struct SelectionHints {
    std::string focusToken;
    std::string prevToken;
    std::string autoToken;
};

inline int resolveSelection(const std::vector<TreeRow> &rows, const SelectionHints &hints) {
    if (!hints.focusToken.empty()) {
        for (size_t i = 0; i < rows.size(); i++) {
            if (rows[i].token == hints.focusToken) {
                return (int)i;
            }
        }
    }
    if (!hints.prevToken.empty()) {
        for (size_t i = 0; i < rows.size(); i++) {
            if (rows[i].token == hints.prevToken) {
                return (int)i;
            }
        }
    }
    if (!hints.autoToken.empty()) {
        for (size_t i = 0; i < rows.size(); i++) {
            if (rows[i].token == hints.autoToken) {
                return (int)i;
            }
        }
    }
    return -1;
}

enum class PropButton {
    GroupChoice,
    StartRecording,
    StopRecording,
    RemoveActive,
    ActivateBookmark,
    RemoveBookmark,
    ActivateRecent,
    RemoveRecent,
    AddGroup,
    RemoveGroup,
    GoToRange,
    UpdateRange,
    RemoveRange,
    AddRange,
    ClearRanges,
    ClearRecents
};

inline std::vector<PropButton> buttonsFor(ItemType type, Branch branch, bool recording) {
    std::vector<PropButton> buttons;
    switch (type) {
    case ItemType::Active:
        buttons.push_back(PropButton::GroupChoice);
        buttons.push_back(recording ? PropButton::StopRecording : PropButton::StartRecording);
        buttons.push_back(PropButton::RemoveActive);
        break;
    case ItemType::Bookmark:
        buttons.push_back(PropButton::GroupChoice);
        buttons.push_back(PropButton::ActivateBookmark);
        buttons.push_back(PropButton::RemoveBookmark);
        break;
    case ItemType::Recent:
        buttons.push_back(PropButton::GroupChoice);
        buttons.push_back(PropButton::ActivateRecent);
        buttons.push_back(PropButton::RemoveRecent);
        break;
    case ItemType::Group:
        buttons.push_back(PropButton::RemoveGroup);
        break;
    case ItemType::Range:
        buttons.push_back(PropButton::GoToRange);
        buttons.push_back(PropButton::UpdateRange);
        buttons.push_back(PropButton::RemoveRange);
        break;
    case ItemType::Band:
        buttons.push_back(PropButton::GoToRange);
        break;
    case ItemType::Branch:
        if (branch == Branch::Bookmarks) {
            buttons.push_back(PropButton::AddGroup);
        } else if (branch == Branch::Recent) {
            buttons.push_back(PropButton::ClearRecents);
        } else if (branch == Branch::Ranges) {
            buttons.push_back(PropButton::AddRange);
            buttons.push_back(PropButton::ClearRanges);
        }
        break;
    }
    return buttons;
}

struct PropsFields {
    bool showLabel = false;
    bool labelEditable = false;
    bool showFreq = false;
    bool freqClickable = false;
    bool showBw = false;
    bool bwClickable = false;
    bool showMode = false;
};

inline PropsFields propsFieldsFor(ItemType type, Branch branch) {
    PropsFields fields;
    if (type == ItemType::Branch && branch == Branch::Ranges) {
        fields.showLabel = true;
        fields.labelEditable = true;
        return fields;
    }
    switch (type) {
    case ItemType::Active:
        fields.showLabel = true;
        fields.labelEditable = true;
        fields.showFreq = true;
        fields.freqClickable = true;
        fields.showBw = true;
        fields.bwClickable = true;
        fields.showMode = true;
        break;
    case ItemType::Bookmark:
    case ItemType::Recent:
        fields.showLabel = true;
        fields.labelEditable = true;
        fields.showFreq = true;
        fields.showBw = true;
        fields.showMode = true;
        break;
    case ItemType::Group:
        fields.showLabel = true;
        fields.labelEditable = true;
        break;
    case ItemType::Range:
        fields.showLabel = true;
        fields.labelEditable = true;
        fields.showFreq = true;
        fields.showBw = true;
        break;
    case ItemType::Band:
    case ItemType::Branch:
        break;
    }
    return fields;
}

enum class DropAction { None, BookmarkActive, BookmarkRecent, MoveBookmark, DeleteRecent };

inline DropAction resolveDrop(ItemType src, ItemType target, Branch targetBranch) {
    bool onBookmarkBranch = target == ItemType::Branch && targetBranch == Branch::Bookmarks;
    bool targetAccepts = target == ItemType::Group || target == ItemType::Bookmark || onBookmarkBranch;
    if (!targetAccepts) {
        return DropAction::None;
    }
    if (src == ItemType::Active) {
        return DropAction::BookmarkActive;
    }
    if (src == ItemType::Recent) {
        return DropAction::BookmarkRecent;
    }
    if (src == ItemType::Bookmark) {
        return DropAction::MoveBookmark;
    }
    return DropAction::None;
}

inline bool dropDeletesSource(ItemType src) {
    return src == ItemType::Recent;
}

inline bool dragSourceAllowed(ItemType type) {
    return type == ItemType::Active || type == ItemType::Recent || type == ItemType::Bookmark;
}

inline std::string buttonLabel(PropButton button, ItemType selType) {
    switch (button) {
    case PropButton::GroupChoice:
        return selType == ItemType::Bookmark ? "Move to.." : "Bookmark..";
    case PropButton::StartRecording:
        return "Start Recording";
    case PropButton::StopRecording:
        return "Stop Recording";
    case PropButton::RemoveActive:
        return "Remove";
    case PropButton::ActivateBookmark:
        return "Activate";
    case PropButton::RemoveBookmark:
        return "Remove";
    case PropButton::ActivateRecent:
        return "Activate";
    case PropButton::RemoveRecent:
        return "Remove";
    case PropButton::AddGroup:
        return "Add Group";
    case PropButton::RemoveGroup:
        return "Remove";
    case PropButton::GoToRange:
        return "Go to";
    case PropButton::UpdateRange:
        return "Update";
    case PropButton::RemoveRange:
        return "Remove";
    case PropButton::AddRange:
        return "Add Active";
    case PropButton::ClearRanges:
        return "Clear";
    case PropButton::ClearRecents:
        return "Clear";
    }
    return "";
}

struct ButtonRect {
    PropButton id = PropButton::AddGroup;
    float x0 = 0.0f;
    float x1 = 0.0f;
    int row = 0;
};

inline int layoutButtons(const std::vector<PropButton> &buttons, ItemType selType, float x0, float maxW,
    float fontPx, ButtonRect *out, int cap) {
    int count = 0;
    float x = x0;
    int row = 0;
    for (size_t i = 0; i < buttons.size() && count < cap; i++) {
        float w = (float)buttonLabel(buttons[i], selType).size() * fontPx * 0.5f + 20.0f;
        if (buttons[i] == PropButton::GroupChoice) {
            w += 16.0f;
        }
        if (x + w > x0 + maxW && x > x0 && row == 0) {
            x = x0;
            row = 1;
        }
        if (row > 1) {
            break;
        }
        out[count].id = buttons[i];
        out[count].x0 = x;
        out[count].x1 = x + w;
        out[count].row = row;
        count++;
        x += w + 8.0f;
    }
    return count;
}

} // namespace BookmarkTree
