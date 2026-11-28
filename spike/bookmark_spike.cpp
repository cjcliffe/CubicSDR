// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "imgui_bgfx.h"
#include "imgui_draw_util.h"

#include <imgui.h>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <bgfx/bgfx.h>

#include <BookmarkTree.h>
#include <ModemProps.h>
#include <StringUtil.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

enum class GridKey { Left, Right, Home, End, Backspace, Delete, Enter, Escape, Tab };

struct FrameEdges {
    bool leftPressed = false;
    bool leftReleased = false;
    bool doublePressed = false;
    bool rightPressed = false;
    bool mouseLeft = false;
    int wheel = 0;
    GridKey keys[8];
    int numKeys = 0;
    char text[64] = {0};
};

struct EntryDetail {
    std::wstring label;
    std::wstring fallback;
    std::string freq;
    std::string bw;
    std::string mode;
};

struct AppState {
    BookmarkTree::TreeInput input;
    std::vector<BookmarkTree::TreeRow> rows;
    std::map<std::string, EntryDetail> details;
    std::map<std::string, bool> groupExpanded;
    int sel = -1;
    BookmarkTree::SelectionHints hints;
    float scrollY = 0.0f;
    ModemProps::EditState searchEdit;
    bool searchFocused = false;
    ModemProps::EditState labelEdit;
    bool labelEditing = false;
    bool groupDropOpen = false;
    float groupDropScroll = 0.0f;
    bool dragging = false;
    bool dragArmed = false;
    float pressX = 0.0f;
    float pressY = 0.0f;
    int dragRow = -1;
    bool menuOpen = false;
    float menuX = 0.0f;
    float menuY = 0.0f;
    std::vector<std::string> actions;
    std::string status = "hover the tree";
    int groupCounter = 1;
    int copyCounter = 1;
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

BookmarkTree::EntryIn makeEntry(
    BookmarkTree::ItemType type, const std::string &token, const std::wstring &label) {
    BookmarkTree::EntryIn e;
    e.type = type;
    e.token = token;
    e.label = label;
    e.matchText = label;
    return e;
}

void setDetail(AppState &s, const std::string &token, const std::wstring &label, const std::wstring &fallback,
    const std::string &freq, const std::string &bw, const std::string &mode) {
    EntryDetail d;
    d.label = label;
    d.fallback = fallback;
    d.freq = freq;
    d.bw = bw;
    d.mode = mode;
    s.details[token] = d;
}

BookmarkTree::EntryIn *findEntry(AppState &s, const std::string &token) {
    for (size_t i = 0; i < s.input.active.size(); i++) {
        if (s.input.active[i].token == token) {
            return &s.input.active[i];
        }
    }
    for (size_t g = 0; g < s.input.groups.size(); g++) {
        for (size_t i = 0; i < s.input.groups[g].entries.size(); i++) {
            if (s.input.groups[g].entries[i].token == token) {
                return &s.input.groups[g].entries[i];
            }
        }
    }
    for (size_t i = 0; i < s.input.recent.size(); i++) {
        if (s.input.recent[i].token == token) {
            return &s.input.recent[i];
        }
    }
    for (size_t i = 0; i < s.input.ranges.size(); i++) {
        if (s.input.ranges[i].token == token) {
            return &s.input.ranges[i];
        }
    }
    return nullptr;
}

void loadFake(AppState &s) {
    using namespace BookmarkTree;
    s.input = TreeInput();
    s.details.clear();
    s.groupExpanded.clear();
    EntryIn d1 = makeEntry(ItemType::Active, "d1", L"HAM-1");
    d1.matchText = L"146.52 fm 146520000 fms ham-1";
    s.input.active.push_back(d1);
    setDetail(s, "d1", L"HAM-1", L"146.52 FM", "146.520 MHz", "200 kHz", "FMS");
    EntryIn d2 = makeEntry(ItemType::Active, "d2", L"446.00 FM");
    d2.matchText = L"446.00 fm 446000000";
    d2.recording = true;
    s.input.active.push_back(d2);
    setDetail(s, "d2", L"", L"446.00 FM", "446.000 MHz", "200 kHz", "FMS");

    GroupIn ham;
    ham.name = "Ham";
    ham.expanded = true;
    EntryIn b1 = makeEntry(ItemType::Bookmark, "b1", L"Repeater");
    b1.matchText = L"146.52 fm 146520000 repeater";
    ham.entries.push_back(b1);
    setDetail(s, "b1", L"Repeater", L"146.52 FM", "146.520 MHz", "200 kHz", "FMS");
    EntryIn b2 = makeEntry(ItemType::Bookmark, "b2", L"446.00 FM");
    b2.matchText = L"446.00 fm 446000000";
    ham.entries.push_back(b2);
    setDetail(s, "b2", L"", L"446.00 FM", "446.000 MHz", "200 kHz", "FMS");
    s.input.groups.push_back(ham);
    s.groupExpanded["Ham"] = true;
    GroupIn air;
    air.name = "Air";
    air.expanded = false;
    EntryIn b3 = makeEntry(ItemType::Bookmark, "b3", L"Tower");
    b3.matchText = L"121.50 am 121500000 tower";
    air.entries.push_back(b3);
    setDetail(s, "b3", L"Tower", L"121.50 AM", "121.500 MHz", "25 kHz", "AM");
    s.input.groups.push_back(air);
    s.groupExpanded["Air"] = false;

    EntryIn r1 = makeEntry(ItemType::Recent, "r1", L"146.52 FM");
    r1.matchText = L"146.52 fm 146520000";
    s.input.recent.push_back(r1);
    setDetail(s, "r1", L"", L"146.52 FM", "146.520 MHz", "200 kHz", "FMS");

    EntryIn rg1 = makeEntry(ItemType::Range, "rg1", L"2m Band");
    s.input.ranges.push_back(rg1);
    setDetail(s, "rg1", L"2m Band", L"2m Band", "144.00M - 148.00M", "", "");
    EntryIn rg2 = makeEntry(ItemType::Range, "rg2", L"70cm Band");
    s.input.ranges.push_back(rg2);
    setDetail(s, "rg2", L"70cm Band", L"70cm Band", "420.00M - 450.00M", "", "");

    s.input.branchExpanded[0] = true;
    s.input.branchExpanded[1] = true;
    s.input.branchExpanded[2] = true;
    s.input.branchExpanded[3] = true;
    s.sel = -1;
    s.hints = SelectionHints();
    s.hints.autoToken = "d1";
}

void rebuildRows(AppState &s) {
    for (size_t i = 0; i < s.input.groups.size(); i++) {
        auto it = s.groupExpanded.find(s.input.groups[i].name);
        s.input.groups[i].expanded = (it == s.groupExpanded.end()) ? true : it->second;
    }
    std::wstring searchText;
    {
        std::string utf8 = s.searchEdit.text;
        searchText = std::wstring(utf8.begin(), utf8.end());
    }
    s.input.keywords = BookmarkTree::parseKeywords(searchText);
    if (s.sel >= 0 && s.sel < (int)s.rows.size()) {
        s.hints.prevToken = s.rows[(size_t)s.sel].token;
    } else {
        s.hints.prevToken.clear();
    }
    s.rows = BookmarkTree::buildRows(s.input);
    s.sel = BookmarkTree::resolveSelection(s.rows, s.hints);
    s.hints.focusToken.clear();
    s.hints.prevToken.clear();
}

const float kRowH = 22.0f;
const float kSearchH = 28.0f;
const float kPropsH = 166.0f;
const float kIndent = 18.0f;

void pushAction(AppState &s, const std::string &text) {
    s.actions.push_back(text);
    if (s.actions.size() > 10) {
        s.actions.erase(s.actions.begin());
    }
    s.status = text;
}

void selectRow(AppState &s, int row) {
    s.sel = row;
    s.labelEditing = false;
    s.groupDropOpen = false;
    if (row < 0 || row >= (int)s.rows.size()) {
        return;
    }
    const BookmarkTree::TreeRow &r = s.rows[(size_t)row];
    BookmarkTree::PropsFields f = BookmarkTree::propsFieldsFor(r.type, r.branch);
    if (f.showLabel) {
        std::wstring initial;
        if (r.type == BookmarkTree::ItemType::Group) {
            initial = std::wstring(r.group.begin(), r.group.end());
        } else if (r.type == BookmarkTree::ItemType::Branch) {
            initial = L"";
        } else {
            auto it = s.details.find(r.token);
            if (it != s.details.end()) {
                initial = it->second.label;
            }
        }
        std::string utf8(initial.begin(), initial.end());
        ModemProps::editBegin(s.labelEdit, utf8);
    }
}

void activateRow(AppState &s, int row) {
    if (row < 0 || row >= (int)s.rows.size()) {
        return;
    }
    const BookmarkTree::TreeRow &r = s.rows[(size_t)row];
    if (r.type == BookmarkTree::ItemType::Active) {
        pushAction(s, "select demod " + r.token);
    } else if (r.type == BookmarkTree::ItemType::Bookmark || r.type == BookmarkTree::ItemType::Recent) {
        pushAction(s, "activate " + r.token);
    } else if (r.type == BookmarkTree::ItemType::Range) {
        pushAction(s, "goto range " + r.token);
    }
}

bool eraseToken(std::vector<BookmarkTree::EntryIn> &list, const std::string &token) {
    for (size_t i = 0; i < list.size(); i++) {
        if (list[i].token == token) {
            list.erase(list.begin() + (int)i);
            return true;
        }
    }
    return false;
}

void removeRow(AppState &s, int row) {
    if (row < 0 || row >= (int)s.rows.size()) {
        return;
    }
    const BookmarkTree::TreeRow &r = s.rows[(size_t)row];
    if (r.type == BookmarkTree::ItemType::Active) {
        if (eraseToken(s.input.active, r.token)) {
            pushAction(s, "remove demod " + r.token);
        }
    } else if (r.type == BookmarkTree::ItemType::Recent) {
        if (eraseToken(s.input.recent, r.token)) {
            pushAction(s, "remove recent " + r.token);
        }
    } else if (r.type == BookmarkTree::ItemType::Bookmark) {
        for (size_t g = 0; g < s.input.groups.size(); g++) {
            if (eraseToken(s.input.groups[g].entries, r.token)) {
                pushAction(s, "remove bookmark " + r.token);
                break;
            }
        }
    } else if (r.type == BookmarkTree::ItemType::Group) {
        for (size_t g = 0; g < s.input.groups.size(); g++) {
            if (s.input.groups[g].name == r.group) {
                s.input.groups.erase(s.input.groups.begin() + (int)g);
                s.groupExpanded.erase(r.group);
                pushAction(s, "remove group " + r.group);
                break;
            }
        }
    } else if (r.type == BookmarkTree::ItemType::Range) {
        if (eraseToken(s.input.ranges, r.token)) {
            pushAction(s, "remove range " + r.token);
        }
    } else {
        return;
    }
    s.sel = -1;
    rebuildRows(s);
}

void commitLabel(AppState &s) {
    if (!s.labelEditing || s.sel < 0 || s.sel >= (int)s.rows.size()) {
        s.labelEditing = false;
        return;
    }
    const BookmarkTree::TreeRow &r = s.rows[(size_t)s.sel];
    if (r.type == BookmarkTree::ItemType::Branch) {
        s.labelEditing = false;
        return;
    }
    std::string utf8 = s.labelEdit.text;
    std::wstring value(utf8.begin(), utf8.end());
    if (r.type == BookmarkTree::ItemType::Group) {
        std::string name(utf8.begin(), utf8.end());
        if (!name.empty() && name != r.group) {
            for (size_t g = 0; g < s.input.groups.size(); g++) {
                if (s.input.groups[g].name == r.group) {
                    s.input.groups[g].name = name;
                    break;
                }
            }
            bool exp = true;
            auto it = s.groupExpanded.find(r.group);
            if (it != s.groupExpanded.end()) {
                exp = it->second;
                s.groupExpanded.erase(it);
            }
            s.groupExpanded[name] = exp;
            s.hints.focusToken = "group:" + name;
            pushAction(s, "rename group " + name);
        }
        rebuildRows(s);
    } else if (r.type == BookmarkTree::ItemType::Active || r.type == BookmarkTree::ItemType::Bookmark
        || r.type == BookmarkTree::ItemType::Recent || r.type == BookmarkTree::ItemType::Range) {
        auto it = s.details.find(r.token);
        if (it != s.details.end() && it->second.label != value) {
            it->second.label = value;
            BookmarkTree::EntryIn *e = findEntry(s, r.token);
            if (e != nullptr) {
                e->label = value.empty() ? it->second.fallback : value;
            }
            pushAction(s, "set label " + r.token);
            rebuildRows(s);
        }
    }
    s.labelEditing = false;
}

void updateTree(AppState &s, const FrameEdges &edges, float mx, float my, bool leftDown, bool inTree,
    float treeY, float treeH, bool takeKeys) {
    using namespace BookmarkTree;
    int n = (int)s.rows.size();
    float contentH = (float)n * kRowH;
    if (s.scrollY < 0.0f) {
        s.scrollY = 0.0f;
    }
    float maxScroll = contentH - treeH;
    if (maxScroll < 0.0f) {
        maxScroll = 0.0f;
    }
    if (s.scrollY > maxScroll) {
        s.scrollY = maxScroll;
    }

    if (inTree && edges.wheel != 0) {
        s.scrollY -= (float)edges.wheel * kRowH * 3.0f;
        if (s.scrollY < 0.0f) {
            s.scrollY = 0.0f;
        }
        if (s.scrollY > maxScroll) {
            s.scrollY = maxScroll;
        }
    }

    int hover = -1;
    if (inTree) {
        float y = my - treeY + s.scrollY;
        int row = (int)(y / kRowH);
        if (row >= 0 && row < n) {
            hover = row;
        }
    }

    if (edges.doublePressed && inTree && hover >= 0) {
        const TreeRow &r = s.rows[(size_t)hover];
        if (r.type == ItemType::Branch) {
            s.input.branchExpanded[(int)r.branch] = !s.input.branchExpanded[(int)r.branch];
            rebuildRows(s);
        } else if (r.type == ItemType::Group) {
            s.groupExpanded[r.group] = !s.groupExpanded[r.group];
            rebuildRows(s);
        } else {
            activateRow(s, hover);
        }
        return;
    }

    if (edges.leftPressed && inTree && hover >= 0) {
        const TreeRow &r = s.rows[(size_t)hover];
        float twistX = 12.0f + (float)r.depth * kIndent;
        bool expandable = r.type == ItemType::Branch || r.type == ItemType::Group;
        if (expandable && mx < twistX + 8.0f) {
            if (r.type == ItemType::Branch) {
                s.input.branchExpanded[(int)r.branch] = !s.input.branchExpanded[(int)r.branch];
            } else {
                s.groupExpanded[r.group] = !s.groupExpanded[r.group];
            }
            selectRow(s, hover);
            rebuildRows(s);
            return;
        }
        selectRow(s, hover);
        if (dragSourceAllowed(r.type)) {
            s.dragArmed = true;
            s.dragRow = hover;
            s.pressX = mx;
            s.pressY = my;
        }
    }

    if (s.dragArmed && !s.dragging && leftDown) {
        float dx = mx - s.pressX;
        float dy = my - s.pressY;
        if (dx * dx + dy * dy > 16.0f) {
            s.dragging = true;
        }
    }
    if (s.dragging && (!leftDown || !inTree)) {
        if (leftDown && !inTree) {
            return;
        }
        s.dragging = false;
        s.dragArmed = false;
        if (hover >= 0 && s.dragRow >= 0 && s.dragRow < n) {
            const TreeRow &src = s.rows[(size_t)s.dragRow];
            const TreeRow &dst = s.rows[(size_t)hover];
            DropAction action = resolveDrop(src.type, dst.type, dst.branch);
            if (action != DropAction::None) {
                std::string group = dst.group;
                if (group.empty() && dst.type == ItemType::Branch) {
                    group = "Unnamed";
                }
                pushAction(s, "drop " + src.token + " on " + group);
                s.hints.focusToken = src.token;
                if (dropDeletesSource(src.type)) {
                    eraseToken(s.input.recent, src.token);
                }
            }
        }
        s.dragRow = -1;
        rebuildRows(s);
    }
    if (!leftDown) {
        s.dragArmed = false;
        if (!s.dragging) {
            s.dragRow = -1;
        }
    }

    if (!takeKeys) {
        return;
    }
    for (int i = 0; i < edges.numKeys; i++) {
        if (edges.keys[i] == GridKey::Delete) {
            removeRow(s, s.sel);
        } else if (edges.keys[i] == GridKey::Enter) {
            activateRow(s, s.sel);
        } else if (edges.keys[i] == GridKey::Escape) {
            s.dragging = false;
            s.dragArmed = false;
            s.dragRow = -1;
        }
    }
}

const float kLabelH = 24.0f;
const float kValH = 20.0f;
const float kBtnH = 26.0f;

float propsTop(float h) {
    return h - kPropsH;
}

void addGroupHere(AppState &s, const std::string &name) {
    BookmarkTree::GroupIn g;
    g.name = name;
    g.expanded = true;
    s.input.groups.push_back(g);
    s.groupExpanded[name] = true;
    s.hints.focusToken = "group:" + name;
    pushAction(s, "add group " + name);
    rebuildRows(s);
    s.labelEditing = true;
    ModemProps::editSelectAll(s.labelEdit);
}

void bookmarkInto(AppState &s, const std::string &srcToken, const std::string &group) {
    using namespace BookmarkTree;
    EntryIn *src = findEntry(s, srcToken);
    if (src == nullptr) {
        return;
    }
    ItemType srcType = src->type;
    for (size_t g = 0; g < s.input.groups.size(); g++) {
        if (s.input.groups[g].name != group) {
            continue;
        }
        if (srcType == ItemType::Bookmark) {
            EntryIn moved = *src;
            for (size_t h = 0; h < s.input.groups.size(); h++) {
                if (eraseToken(s.input.groups[h].entries, srcToken)) {
                    break;
                }
            }
            s.input.groups[g].entries.push_back(moved);
            pushAction(s, "move " + srcToken + " to " + group);
            s.hints.focusToken = srcToken;
        } else {
            EntryIn copy = *src;
            copy.type = ItemType::Bookmark;
            copy.token = "nb" + std::to_string(s.copyCounter++);
            s.input.groups[g].entries.push_back(copy);
            auto it = s.details.find(srcToken);
            if (it != s.details.end()) {
                s.details[copy.token] = it->second;
            }
            pushAction(s, "bookmark " + srcToken + " in " + group);
            if (srcType == ItemType::Recent) {
                eraseToken(s.input.recent, srcToken);
            }
            s.hints.focusToken = s.input.groups[g].entries.back().token;
        }
        break;
    }
    rebuildRows(s);
}

int layoutPropButtons(AppState &s, float x0, float maxW, float fontPx, BookmarkTree::ButtonRect *out) {
    using namespace BookmarkTree;
    if (s.sel < 0 || s.sel >= (int)s.rows.size()) {
        return 0;
    }
    const TreeRow &r = s.rows[(size_t)s.sel];
    bool rec = r.recording;
    std::vector<PropButton> buttons = buttonsFor(r.type, r.branch, rec);
    return layoutButtons(buttons, r.type, x0, maxW, fontPx, out, 4);
}

void pressButton(AppState &s, BookmarkTree::PropButton id) {
    using namespace BookmarkTree;
    if (s.sel < 0 || s.sel >= (int)s.rows.size()) {
        return;
    }
    const TreeRow &r = s.rows[(size_t)s.sel];
    switch (id) {
    case PropButton::GroupChoice:
        s.groupDropOpen = !s.groupDropOpen;
        s.groupDropScroll = 0.0f;
        break;
    case PropButton::StartRecording:
    case PropButton::StopRecording: {
        EntryIn *e = findEntry(s, r.token);
        if (e != nullptr) {
            e->recording = (id == PropButton::StartRecording);
            pushAction(s, std::string(id == PropButton::StartRecording ? "start rec " : "stop rec ") + r.token);
            rebuildRows(s);
        }
        break;
    }
    case PropButton::RemoveActive:
    case PropButton::RemoveBookmark:
    case PropButton::RemoveRecent:
    case PropButton::RemoveGroup:
    case PropButton::RemoveRange:
        removeRow(s, s.sel);
        break;
    case PropButton::ActivateBookmark:
    case PropButton::ActivateRecent:
        activateRow(s, s.sel);
        break;
    case PropButton::AddGroup:
        addGroupHere(s, "Group " + std::to_string(s.groupCounter++));
        break;
    case PropButton::ClearRecents:
        s.input.recent.clear();
        pushAction(s, "clear recents");
        rebuildRows(s);
        break;
    case PropButton::GoToRange:
        activateRow(s, s.sel);
        break;
    case PropButton::UpdateRange:
        pushAction(s, "update range " + r.token);
        break;
    case PropButton::AddRange: {
        std::string name = s.labelEdit.text.empty() ? "Unnamed" : s.labelEdit.text;
        EntryIn rg = makeEntry(ItemType::Range, "rg" + std::to_string(s.copyCounter++),
            std::wstring(name.begin(), name.end()));
        s.input.ranges.push_back(rg);
        setDetail(s, rg.token, std::wstring(name.begin(), name.end()), std::wstring(name.begin(), name.end()),
            "146.00M - 147.00M", "", "");
        s.hints.focusToken = rg.token;
        s.labelEditing = false;
        pushAction(s, "add range " + name);
        rebuildRows(s);
        break;
    }
    }
}

void updateChrome(AppState &s, const FrameEdges &edges, float mx, float my, bool inPanel, float w, float h) {
    using namespace BookmarkTree;
    float fontPx = 15.0f;
    float pTop = propsTop(h);
    bool searchHasText = !s.searchEdit.text.empty();

    if (edges.leftPressed && inPanel) {
        if (my < kSearchH) {
            float dx = mx - (w - 14.0f);
            float dy = my - kSearchH * 0.5f;
            if (searchHasText && dx * dx + dy * dy <= 100.0f) {
                s.searchEdit.text.clear();
                s.searchEdit.cursor = 0;
                rebuildRows(s);
            } else {
                commitLabel(s);
                s.labelEditing = false;
                s.searchFocused = true;
                ModemProps::editSelectAll(s.searchEdit);
            }
            return;
        }
    }

    if (s.searchFocused) {
        for (int i = 0; i < edges.numKeys; i++) {
            switch (edges.keys[i]) {
            case GridKey::Left:
                ModemProps::editMoveLeft(s.searchEdit);
                break;
            case GridKey::Right:
                ModemProps::editMoveRight(s.searchEdit);
                break;
            case GridKey::Home:
                ModemProps::editMoveHome(s.searchEdit);
                break;
            case GridKey::End:
                ModemProps::editMoveEnd(s.searchEdit);
                break;
            case GridKey::Backspace:
                ModemProps::editBackspace(s.searchEdit);
                break;
            case GridKey::Delete:
                ModemProps::editDelete(s.searchEdit);
                break;
            case GridKey::Escape:
                s.searchFocused = false;
                break;
            default:
                break;
            }
        }
        if (edges.text[0] != '\0') {
            ModemProps::editInsertText(s.searchEdit, edges.text, nullptr);
        }
        static std::string lastSearch;
        if (s.searchEdit.text != lastSearch) {
            lastSearch = s.searchEdit.text;
            rebuildRows(s);
        }
    }

    bool showLabel = false;
    if (s.sel >= 0 && s.sel < (int)s.rows.size()) {
        const TreeRow &r = s.rows[(size_t)s.sel];
        showLabel = propsFieldsFor(r.type, r.branch).showLabel;
    }
    float labelY = pTop + 6.0f;
    float labelX = 68.0f;
    if (showLabel && edges.leftPressed && inPanel && my >= labelY && my < labelY + kLabelH && mx >= labelX) {
        s.searchFocused = false;
        s.labelEditing = true;
        s.labelEdit.cursor = s.labelEdit.text.size();
        s.labelEdit.selectAll = false;
        return;
    }
    if (s.labelEditing && edges.leftPressed && inPanel
        && (my < labelY || my >= labelY + kLabelH || !showLabel)) {
        commitLabel(s);
    }

    if (s.labelEditing) {
        for (int i = 0; i < edges.numKeys; i++) {
            switch (edges.keys[i]) {
            case GridKey::Left:
                ModemProps::editMoveLeft(s.labelEdit);
                break;
            case GridKey::Right:
                ModemProps::editMoveRight(s.labelEdit);
                break;
            case GridKey::Home:
                ModemProps::editMoveHome(s.labelEdit);
                break;
            case GridKey::End:
                ModemProps::editMoveEnd(s.labelEdit);
                break;
            case GridKey::Backspace:
                ModemProps::editBackspace(s.labelEdit);
                break;
            case GridKey::Delete:
                ModemProps::editDelete(s.labelEdit);
                break;
            case GridKey::Enter:
                commitLabel(s);
                break;
            case GridKey::Escape:
                s.labelEditing = false;
                break;
            default:
                break;
            }
            if (!s.labelEditing) {
                break;
            }
        }
        if (s.labelEditing && edges.text[0] != '\0') {
            ModemProps::editInsertText(s.labelEdit, edges.text, nullptr);
        }
    }

    ButtonRect rects[4];
    int nBtn = 0;
    float btnBaseY = pTop + kPropsH - 58.0f;
    if (s.sel >= 0 && s.sel < (int)s.rows.size()) {
        nBtn = layoutPropButtons(s, 8.0f, w - 16.0f, fontPx, rects);
    }
    if (s.groupDropOpen) {
        float dropX = 8.0f;
        float dropW = 200.0f;
        float dropY = btnBaseY - 8.0f * kRowH - 4.0f;
        if (inPanel && edges.wheel != 0) {
            s.groupDropScroll -= (float)edges.wheel * kRowH;
        }
        if (dropY < kSearchH + 4.0f) {
            dropY = kSearchH + 4.0f;
        }
        std::vector<std::string> items;
        bool isBookmark = s.sel >= 0 && s.rows[(size_t)s.sel].type == ItemType::Bookmark;
        items.push_back(isBookmark ? "Move to.." : "Bookmark..");
        for (size_t g = 0; g < s.input.groups.size(); g++) {
            items.push_back(s.input.groups[g].name);
        }
        items.push_back("(New Group..)");
        float listH = (float)items.size() * kRowH;
        float maxH = 8.0f * kRowH;
        if (listH > maxH) {
            listH = maxH;
        }
        if (edges.leftPressed && inPanel) {
            int opt = -1;
            if (mx >= dropX && mx < dropX + dropW && my >= dropY && my < dropY + listH) {
                opt = (int)((my - dropY + s.groupDropScroll) / kRowH);
            }
            if (opt >= 1 && opt < (int)items.size() - 1) {
                if (s.sel >= 0) {
                    bookmarkInto(s, s.rows[(size_t)s.sel].token, items[(size_t)opt]);
                }
                s.groupDropOpen = false;
            } else if (opt == (int)items.size() - 1) {
                std::string src;
                if (s.sel >= 0) {
                    src = s.rows[(size_t)s.sel].token;
                }
                std::string name = "Group " + std::to_string(s.groupCounter++);
                BookmarkTree::GroupIn g;
                g.name = name;
                g.expanded = true;
                s.input.groups.push_back(g);
                s.groupExpanded[name] = true;
                pushAction(s, "add group " + name);
                if (!src.empty()) {
                    bookmarkInto(s, src, name);
                }
                s.groupDropOpen = false;
            } else {
                bool onButton = false;
                for (int i = 0; i < nBtn; i++) {
                    if (rects[i].id == PropButton::GroupChoice) {
                        float by = btnBaseY + (float)rects[i].row * (kBtnH + 6.0f);
                        if (mx >= rects[i].x0 && mx < rects[i].x1 && my >= by && my < by + kBtnH) {
                            onButton = true;
                        }
                    }
                }
                if (!onButton) {
                    s.groupDropOpen = false;
                }
            }
        }
        for (int i = 0; i < edges.numKeys; i++) {
            if (edges.keys[i] == GridKey::Escape) {
                s.groupDropOpen = false;
            }
        }
        return;
    }

    if (edges.leftPressed && inPanel) {
        for (int i = 0; i < nBtn; i++) {
            float by = btnBaseY + (float)rects[i].row * (kBtnH + 6.0f);
            if (mx >= rects[i].x0 && mx < rects[i].x1 && my >= by && my < by + kBtnH) {
                pressButton(s, rects[i].id);
                return;
            }
        }
    }

    if (edges.rightPressed && inPanel && !s.menuOpen) {
        float treeY = kSearchH + 2.0f;
        int row = (int)((my - treeY + s.scrollY) / kRowH);
        if (row >= 0 && row < (int)s.rows.size()) {
            const TreeRow &r = s.rows[(size_t)row];
            if (r.type == ItemType::Branch && r.branch == Branch::Bookmarks) {
                selectRow(s, row);
                s.menuOpen = true;
                s.menuX = mx;
                s.menuY = my;
            }
        }
    }

    if (s.menuOpen) {
        if ((edges.leftPressed || edges.rightPressed) && inPanel) {
            if (edges.leftPressed && mx >= s.menuX && mx < s.menuX + 160.0f && my >= s.menuY
                && my < s.menuY + kRowH) {
                addGroupHere(s, "Group " + std::to_string(s.groupCounter++));
            }
            s.menuOpen = false;
        }
        for (int i = 0; i < edges.numKeys; i++) {
            if (edges.keys[i] == GridKey::Escape) {
                s.menuOpen = false;
            }
        }
    }

    if (edges.doublePressed && inPanel && s.sel >= 0 && s.sel < (int)s.rows.size()) {
        const TreeRow &r = s.rows[(size_t)s.sel];
        if (r.type == ItemType::Active) {
            float vy = pTop + 34.0f;
            int field = (my >= vy) ? (int)((my - vy) / kValH) : -1;
            if (field == 0 || field == 1) {
                pushAction(s, std::string("freq dialog: ") + (field == 0 ? "freq" : "bw"));
            }
        }
    }
}

const ThemeColor kBg{0.1f, 0.1f, 0.1f, 1.0f};
const ThemeColor kLine{0.4f, 0.4f, 0.4f, 1.0f};
const ThemeColor kHover{0.16f, 0.16f, 0.16f, 1.0f};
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

void drawEditField(ImDrawList *dl, const char *text, size_t cursor, bool selectAll, float x, float y, float w,
    float h, float fontPx, ImU32 textCol, ImU32 bandCol, double timeS) {
    float tx = x + 6.0f;
    float ty = y + h * 0.5f;
    if (selectAll && text[0] != '\0') {
        float tw = (float)countChars(text, std::strlen(text)) * fontPx * 0.5f;
        dl->AddRectFilled(ImVec2(tx, y + 3.0f), ImVec2(tx + tw, y + h - 3.0f), bandCol);
        drawTrackedText(dl, text, tx, ty, fontPx, IM_COL32_WHITE, TextAlign::Left);
        return;
    }
    drawTrackedText(dl, text, tx, ty, fontPx, textCol, TextAlign::Left);
    bool blink = std::fmod(timeS * 2.0, 1.0) < 0.6;
    if (blink) {
        size_t clamped = cursor;
        size_t len = std::strlen(text);
        if (clamped > len) {
            clamped = len;
        }
        float cx = tx + (float)countChars(text, clamped) * fontPx * 0.5f;
        dl->AddLine(ImVec2(cx, y + 3.0f), ImVec2(cx, y + h - 3.0f), textCol);
    }
}

void drawPanel(AppState &s, ImDrawList *dl, float ox, float oy, float w, float h, float mx, float my,
    bool inPanel, double timeS) {
    using namespace BookmarkTree;
    ImU32 bgCol = packColor(kBg.r, kBg.g, kBg.b);
    ImU32 lineCol = packColor(kLine.r, kLine.g, kLine.b);
    ImU32 hoverCol = packColor(kHover.r, kHover.g, kHover.b);
    ImU32 dimCol = packColor(kDim.r, kDim.g, kDim.b);
    ImU32 textCol = IM_COL32_WHITE;
    ImU32 selectCol = IM_COL32(51, 102, 168, 255);
    ImU32 fieldCol = IM_COL32(24, 24, 24, 255);
    float fontPx = 15.0f;
    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), bgCol);
    dl->PushClipRect(ImVec2(ox, oy), ImVec2(ox + w, oy + h), true);

    bool searchHasText = !s.searchEdit.text.empty();
    dl->AddRectFilled(ImVec2(ox, oy + 2.0f), ImVec2(ox + w, oy + kSearchH - 2.0f), fieldCol);
    dl->AddRect(ImVec2(ox, oy + 2.0f), ImVec2(ox + w, oy + kSearchH - 2.0f), lineCol);
    float clearX = ox + w - 14.0f;
    float clearY = oy + kSearchH * 0.5f;
    float textRight = searchHasText ? clearX - 12.0f : ox + w;
    dl->PushClipRect(ImVec2(ox, oy), ImVec2(textRight, oy + kSearchH), true);
    if (s.searchFocused) {
        drawEditField(dl, s.searchEdit.text.c_str(), s.searchEdit.cursor, s.searchEdit.selectAll, ox,
            oy + 2.0f, w, kSearchH - 4.0f, fontPx, textCol, selectCol, timeS);
    } else if (searchHasText) {
        drawTrackedText(dl, s.searchEdit.text.c_str(), ox + 6.0f, clearY, fontPx, textCol, TextAlign::Left);
    } else {
        drawTrackedText(dl, "Search..", ox + 6.0f, clearY, fontPx, dimCol, TextAlign::Left);
    }
    dl->PopClipRect();
    if (searchHasText) {
        float dx = mx - clearX;
        float dy = my - clearY;
        bool hovX = inPanel && dx * dx + dy * dy <= 100.0f;
        dl->AddCircleFilled(ImVec2(clearX, clearY), 8.0f, hovX ? textCol : dimCol);
        dl->AddLine(ImVec2(clearX - 3.5f, clearY - 3.5f), ImVec2(clearX + 3.5f, clearY + 3.5f), bgCol, 2.0f);
        dl->AddLine(ImVec2(clearX + 3.5f, clearY - 3.5f), ImVec2(clearX - 3.5f, clearY + 3.5f), bgCol, 2.0f);
    }
    dl->AddLine(ImVec2(ox, oy + kSearchH), ImVec2(ox + w, oy + kSearchH), lineCol);

    float treeY = oy + kSearchH + 2.0f;
    float pTop = oy + h - kPropsH;
    float treeH = pTop - treeY;
    int n = (int)s.rows.size();
    int hover = -1;
    if (inPanel && my >= treeY && my < treeY + treeH) {
        int row = (int)((my - treeY + s.scrollY) / kRowH);
        if (row >= 0 && row < n) {
            hover = row;
        }
    }
    dl->PushClipRect(ImVec2(ox, treeY), ImVec2(ox + w, treeY + treeH), true);
    for (int i = 0; i < n; i++) {
        const TreeRow &r = s.rows[(size_t)i];
        float ry = treeY - s.scrollY + (float)i * kRowH;
        if (ry + kRowH < treeY || ry > treeY + treeH) {
            continue;
        }
        if (i == s.sel) {
            dl->AddRectFilled(ImVec2(ox, ry), ImVec2(ox + w, ry + kRowH), selectCol);
        } else if (i == hover) {
            dl->AddRectFilled(ImVec2(ox, ry), ImVec2(ox + w, ry + kRowH), hoverCol);
        }
        float indent = (float)r.depth * kIndent;
        if (r.type == ItemType::Branch || r.type == ItemType::Group) {
            float tx = ox + 12.0f + indent;
            float ty = ry + kRowH * 0.5f;
            if (r.expanded) {
                dl->AddTriangleFilled(ImVec2(tx - 5.0f, ty - 3.0f), ImVec2(tx + 5.0f, ty - 3.0f),
                    ImVec2(tx, ty + 4.0f), dimCol);
            } else {
                dl->AddTriangleFilled(ImVec2(tx - 3.0f, ty - 5.0f), ImVec2(tx - 3.0f, ty + 5.0f),
                    ImVec2(tx + 4.0f, ty), dimCol);
            }
        }
        float lx = ox + 24.0f + indent;
        if (r.recording) {
            dl->AddCircleFilled(ImVec2(lx + 4.0f, ry + kRowH * 0.5f), 4.0f, IM_COL32(255, 60, 60, 255));
            lx += 14.0f;
        }
        std::string utf8 = wstringToUtf8(r.label);
        drawTrackedText(dl, utf8.c_str(), lx, ry + kRowH * 0.5f, fontPx, textCol, TextAlign::Left);
    }
    dl->PopClipRect();
    if (s.dragging && s.dragRow >= 0 && s.dragRow < n && inPanel) {
        std::string utf8 = wstringToUtf8(s.rows[(size_t)s.dragRow].label);
        float gw = (float)utf8.size() * fontPx * 0.5f + 16.0f;
        dl->AddRectFilled(ImVec2(mx + 8.0f, my - 11.0f), ImVec2(mx + 8.0f + gw, my + 11.0f), fieldCol);
        dl->AddRect(ImVec2(mx + 8.0f, my - 11.0f), ImVec2(mx + 8.0f + gw, my + 11.0f), lineCol);
        drawTrackedText(dl, utf8.c_str(), mx + 14.0f, my, fontPx, textCol, TextAlign::Left);
    }

    float contentH = (float)n * kRowH;
    if (contentH > treeH) {
        float thumbH = treeH * treeH / contentH;
        if (thumbH < 20.0f) {
            thumbH = 20.0f;
        }
        float thumbY = treeY + s.scrollY / contentH * treeH;
        dl->AddRectFilled(ImVec2(ox + w - 12.0f, treeY), ImVec2(ox + w, treeY + treeH), hoverCol);
        dl->AddRectFilled(
            ImVec2(ox + w - 10.0f, thumbY), ImVec2(ox + w - 2.0f, thumbY + thumbH), dimCol);
    }

    dl->AddLine(ImVec2(ox, pTop), ImVec2(ox + w, pTop), lineCol);
    bool showLabel = false;
    PropsFields fields;
    if (s.sel >= 0 && s.sel < n) {
        const TreeRow &r = s.rows[(size_t)s.sel];
        fields = propsFieldsFor(r.type, r.branch);
        showLabel = fields.showLabel;
    }
    float labelY = pTop + 6.0f;
    if (showLabel) {
        drawTrackedText(dl, "Label", ox + 8.0f, labelY + kLabelH * 0.5f, fontPx, dimCol, TextAlign::Left);
        dl->AddRectFilled(
            ImVec2(ox + 68.0f, labelY), ImVec2(ox + w - 8.0f, labelY + kLabelH), fieldCol);
        dl->AddRect(ImVec2(ox + 68.0f, labelY), ImVec2(ox + w - 8.0f, labelY + kLabelH), lineCol);
        if (s.labelEditing) {
            drawEditField(dl, s.labelEdit.text.c_str(), s.labelEdit.cursor, s.labelEdit.selectAll,
                ox + 68.0f, labelY, w - 76.0f, kLabelH, fontPx, textCol, selectCol, timeS);
        } else {
            drawTrackedText(dl, s.labelEdit.text.c_str(), ox + 74.0f, labelY + kLabelH * 0.5f, fontPx,
                textCol, TextAlign::Left);
        }
    }
    if (s.sel >= 0 && s.sel < n) {
        const TreeRow &r = s.rows[(size_t)s.sel];
        auto it = s.details.find(r.token);
        float vy = pTop + 34.0f;
        if (fields.showFreq && it != s.details.end()) {
            drawTrackedText(dl, "Freq", ox + 8.0f, vy + kValH * 0.5f, fontPx, dimCol, TextAlign::Left);
            drawTrackedText(
                dl, it->second.freq.c_str(), ox + 68.0f, vy + kValH * 0.5f, fontPx, textCol, TextAlign::Left);
            vy += kValH;
        }
        if (fields.showBw && it != s.details.end()) {
            drawTrackedText(dl, "BW", ox + 8.0f, vy + kValH * 0.5f, fontPx, dimCol, TextAlign::Left);
            drawTrackedText(
                dl, it->second.bw.c_str(), ox + 68.0f, vy + kValH * 0.5f, fontPx, textCol, TextAlign::Left);
            vy += kValH;
        }
        if (fields.showMode && it != s.details.end()) {
            drawTrackedText(dl, "Type", ox + 8.0f, vy + kValH * 0.5f, fontPx, dimCol, TextAlign::Left);
            drawTrackedText(
                dl, it->second.mode.c_str(), ox + 68.0f, vy + kValH * 0.5f, fontPx, textCol, TextAlign::Left);
        }
        ButtonRect rects[4];
        int nBtn = layoutPropButtons(s, ox + 8.0f, w - 16.0f, fontPx, rects);
        float btnBaseY = pTop + kPropsH - 58.0f;
        for (int i = 0; i < nBtn; i++) {
            float by = btnBaseY + (float)rects[i].row * (kBtnH + 6.0f);
            bool hovBtn = inPanel && mx >= rects[i].x0 && mx < rects[i].x1 && my >= by && my < by + kBtnH;
            dl->AddRectFilled(ImVec2(rects[i].x0, by), ImVec2(rects[i].x1, by + kBtnH),
                hovBtn ? hoverCol : fieldCol);
            dl->AddRect(ImVec2(rects[i].x0, by), ImVec2(rects[i].x1, by + kBtnH), lineCol);
            drawTrackedText(dl, buttonLabel(rects[i].id, r.type).c_str(),
                (rects[i].x0 + rects[i].x1) * 0.5f, by + kBtnH * 0.5f, fontPx, textCol, TextAlign::Center);
        }
    }

    if (s.groupDropOpen) {
        float dropX = ox + 8.0f;
        float dropW = 200.0f;
        float dropY = pTop + kPropsH - 58.0f - 8.0f * kRowH - 4.0f;
        if (dropY < oy + kSearchH + 4.0f) {
            dropY = oy + kSearchH + 4.0f;
        }
        std::vector<std::string> items;
        bool isBookmark =
            s.sel >= 0 && s.rows[(size_t)s.sel].type == BookmarkTree::ItemType::Bookmark;
        items.push_back(isBookmark ? "Move to.." : "Bookmark..");
        for (size_t g = 0; g < s.input.groups.size(); g++) {
            items.push_back(s.input.groups[g].name);
        }
        items.push_back("(New Group..)");
        float listH = (float)items.size() * kRowH;
        float maxH = 8.0f * kRowH;
        if (listH > maxH) {
            listH = maxH;
        }
        dl->AddRectFilled(ImVec2(dropX, dropY), ImVec2(dropX + dropW, dropY + listH), fieldCol);
        dl->AddRect(ImVec2(dropX, dropY), ImVec2(dropX + dropW, dropY + listH), lineCol);
        dl->PushClipRect(ImVec2(dropX, dropY), ImVec2(dropX + dropW, dropY + listH), true);
        for (size_t i = 0; i < items.size(); i++) {
            float iy = dropY - s.groupDropScroll + (float)i * kRowH;
            if (iy + kRowH < dropY || iy > dropY + listH) {
                continue;
            }
            if (inPanel && mx >= dropX && mx < dropX + dropW && my >= iy && my < iy + kRowH) {
                dl->AddRectFilled(ImVec2(dropX, iy), ImVec2(dropX + dropW, iy + kRowH), hoverCol);
            }
            drawTrackedText(dl, items[i].c_str(), dropX + 8.0f, iy + kRowH * 0.5f, fontPx,
                i == 0 ? dimCol : textCol, TextAlign::Left);
        }
        dl->PopClipRect();
    }

    if (s.menuOpen) {
        float mX = ox + s.menuX;
        float mY = oy + s.menuY;
        dl->AddRectFilled(ImVec2(mX, mY), ImVec2(mX + 160.0f, mY + kRowH), fieldCol);
        dl->AddRect(ImVec2(mX, mY), ImVec2(mX + 160.0f, mY + kRowH), lineCol);
        bool hovItem = inPanel && mx >= mX && mx < mX + 160.0f && my >= mY && my < mY + kRowH;
        if (hovItem) {
            dl->AddRectFilled(ImVec2(mX, mY), ImVec2(mX + 160.0f, mY + kRowH), hoverCol);
        }
        drawTrackedText(dl, "Add Group", mX + 8.0f, mY + kRowH * 0.5f, fontPx, textCol, TextAlign::Left);
    }
    dl->PopClipRect();
}

void drawControl(AppState &s) {
    ImGui::PushFont(imguiMonoFont(), 15.0f);
    if (ImGui::Button("Add demod")) {
        BookmarkTree::EntryIn d = makeEntry(BookmarkTree::ItemType::Active, "d3", L"223.50 FM");
        d.matchText = L"223.50 fm 223500000";
        s.input.active.push_back(d);
        setDetail(s, "d3", L"", L"223.50 FM", "223.500 MHz", "200 kHz", "FMS");
        s.hints.focusToken = "d3";
        rebuildRows(s);
    }
    ImGui::SameLine();
    if (ImGui::Button("Remove demod")) {
        if (!s.input.active.empty()) {
            s.details.erase(s.input.active.back().token);
            s.input.active.pop_back();
            rebuildRows(s);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Toggle rec")) {
        if (!s.input.active.empty()) {
            s.input.active[0].recording = !s.input.active[0].recording;
            rebuildRows(s);
        }
    }
    ImGui::Text("status: %s", s.status.c_str());
    if (s.sel >= 0 && s.sel < (int)s.rows.size()) {
        ImGui::Text("sel: %s", s.rows[(size_t)s.sel].token.c_str());
    } else {
        ImGui::Text("sel: none");
    }
    ImGui::Text("actions:");
    for (auto &a : s.actions) {
        ImGui::Text("  %s", a.c_str());
    }
    ImGui::TextDisabled("click: select, twist: expand");
    ImGui::TextDisabled("double-click/enter: activate, del: remove");
    ImGui::TextDisabled("drag rows onto groups, right-click branch");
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

void spikeClipEdit(AppState &s, SDL_Keycode key) {
    ModemProps::EditState *ed = nullptr;
    if (s.labelEditing) {
        ed = &s.labelEdit;
    } else if (s.searchFocused) {
        ed = &s.searchEdit;
    }
    if (ed == nullptr) {
        return;
    }
    if (key == SDLK_C && ed->selectAll) {
        SDL_SetClipboardText(ed->text.c_str());
    } else if (key == SDLK_X && ed->selectAll) {
        SDL_SetClipboardText(ed->text.c_str());
        ed->text.clear();
        ed->cursor = 0;
        ed->selectAll = false;
    } else if (key == SDLK_V) {
        ModemProps::editInsertText(*ed, spikeClipGet(), nullptr);
    } else if (key == SDLK_A) {
        ModemProps::editSelectAll(*ed);
    }
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "sdl init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("bookmark spike", 1000, 640, SDL_WINDOW_RESIZABLE);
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
    loadFake(s);
    rebuildRows(s);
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
                    if (ev.button.clicks >= 2) {
                        edges.doublePressed = true;
                    }
                } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                    edges.rightPressed = true;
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
                    spikeClipEdit(s, ev.key.key);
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

        float panelW = ww < 560 ? (float)ww : 400.0f;
        bool inPanel = mouseIn && mx < panelW;
        float lx = mx;
        float ly = my;
        updateChrome(s, edges, lx, ly, inPanel, panelW, (float)wh);
        float treeY = kSearchH + 2.0f;
        float treeH = (float)wh - kPropsH - treeY;
        bool inTree = inPanel && my >= treeY && my < treeY + treeH;
        FrameEdges treeEdges = edges;
        if (s.groupDropOpen || s.menuOpen) {
            treeEdges.leftPressed = false;
            treeEdges.doublePressed = false;
            treeEdges.wheel = 0;
        }
        updateTree(s, treeEdges, lx, ly, left, inTree, treeY, treeH,
            !s.searchFocused && !s.labelEditing && !s.groupDropOpen && !s.menuOpen);

        ImguiInput in;
        in.mx = mx;
        in.my = my;
        in.left = left;
        imguiBeginFrame(in, ww, wh, dt, fbScale);
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(panelW, (float)wh));
        ImGui::Begin("Bookmarks", nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove
                | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        drawPanel(s, ImGui::GetWindowDrawList(), 0.0f, 0.0f, panelW, (float)wh, mx, my, inPanel, timeS);
        ImGui::End();
        ImGui::SetNextWindowPos(ImVec2(panelW, 0.0f));
        ImGui::SetNextWindowSize(ImVec2((float)ww - panelW, (float)wh));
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
