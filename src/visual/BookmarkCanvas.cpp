// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "BookmarkCanvas.h"

#include <imgui.h>

#include "ui/imgui/imgui_draw_util.h"
#include "CubicSDR.h"
#include "AppFrame.h"
#include "FontScale.h"
#include "Frequency.h"
#include "StringUtil.h"
#include "forms/Dialog/ActionDialog.h"

#include "wx/clipbrd.h"
#include "wx/cursor.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace {

const float kRowH = 22.0f;
const float kSearchH = 28.0f;
const float kPropsH = 166.0f;
const float kIndent = 18.0f;
const float kLabelH = 24.0f;
const float kValH = 20.0f;
const float kBtnH = 26.0f;
const float kFontPx = 15.0f;

BookmarkRangeEntryPtr makeActiveRangeEntry();

class ActionDialogRemoveBookmark : public ActionDialog {
public:
    explicit ActionDialogRemoveBookmark(BookmarkEntryPtr be)
        : ActionDialog(wxGetApp().getAppFrame(), wxID_ANY, wxT("Remove Bookmark?")) {
        subject = be;
        m_questionText->SetLabelText(wxString(L"Are you sure you want to remove the bookmark\n '")
            + wxString(BookmarkMgr::getBookmarkEntryDisplayName(subject)) + wxString("'?"));
    }

    void doClickOK() override {
        wxGetApp().getBookmarkMgr().removeBookmark(subject);
        wxGetApp().getBookmarkMgr().updateBookmarks();
    }

private:
    BookmarkEntryPtr subject;
};

class ActionDialogRemoveGroup : public ActionDialog {
public:
    explicit ActionDialogRemoveGroup(std::string groupName)
        : ActionDialog(wxGetApp().getAppFrame(), wxID_ANY, wxT("Remove Group?")) {
        subject = groupName;
        m_questionText->SetLabelText(wxString(L"Warning: Are you sure you want to remove the group\n '")
            + wxString(subject) + wxString("' AND ALL BOOKMARKS WITHIN IT?"));
    }

    void doClickOK() override {
        wxGetApp().getBookmarkMgr().removeGroup(subject);
        wxGetApp().getBookmarkMgr().updateBookmarks();
        wxGetApp().getBookmarkMgr().updateActiveList();
    }

private:
    std::string subject;
};

class ActionDialogRemoveRange : public ActionDialog {
public:
    explicit ActionDialogRemoveRange(const BookmarkRangeEntryPtr &rangeEnt)
        : ActionDialog(wxGetApp().getAppFrame(), wxID_ANY, wxT("Remove Range?")) {
        subject = rangeEnt;

        std::wstring name = rangeEnt->label;

        if (name.length() == 0) {
            std::string wstr = frequencyToStr(rangeEnt->startFreq) + " - " + frequencyToStr(rangeEnt->endFreq);

            name = wxString(wstr).ToStdWstring();
        }

        m_questionText->SetLabelText(L"Are you sure you want to remove the range\n '" + name + L"'?");
    }

    void doClickOK() override {
        wxGetApp().getBookmarkMgr().removeRange(subject);
        wxGetApp().getBookmarkMgr().updateActiveList();
    }

private:
    BookmarkRangeEntryPtr subject;
};

class ActionDialogUpdateRange : public ActionDialog {
public:
    explicit ActionDialogUpdateRange(const BookmarkRangeEntryPtr &rangeEnt)
        : ActionDialog(wxGetApp().getAppFrame(), wxID_ANY, wxT("Update Range?")) {
        subject = rangeEnt;

        std::wstring name = rangeEnt->label;

        if (name.length() == 0) {
            std::string wstr = frequencyToStr(rangeEnt->startFreq) + " - " + frequencyToStr(rangeEnt->endFreq);

            name = wxString(wstr).ToStdWstring();
        }

        m_questionText->SetLabelText(
            L"Are you sure you want to update the range\n '" + name + L"' to the active range?");
    }

    void doClickOK() override {
        BookmarkRangeEntryPtr ue = makeActiveRangeEntry();

        subject->freq = ue->freq;
        subject->startFreq = ue->startFreq;
        subject->endFreq = ue->endFreq;

        wxGetApp().getBookmarkMgr().updateActiveList();
    }

private:
    BookmarkRangeEntryPtr subject;
};

BookmarkRangeEntryPtr makeActiveRangeEntry() {
    BookmarkRangeEntryPtr re(new BookmarkRangeEntry);

    re->startFreq =
        wxGetApp().getAppFrame()->getViewCenterFreq() - (wxGetApp().getAppFrame()->getViewBandwidth() / 2);
    re->endFreq =
        wxGetApp().getAppFrame()->getViewCenterFreq() + (wxGetApp().getAppFrame()->getViewBandwidth() / 2);

    re->freq = (re->startFreq + re->endFreq) / 2;

    return re;
}

std::string ptrToken(const void *p, char prefix) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%c%llx", prefix, (unsigned long long)(uintptr_t)p);
    return buf;
}

} // namespace

BookmarkCanvas::BookmarkCanvas() : PanelView() {
}

BookmarkCanvas::~BookmarkCanvas() = default;

void BookmarkCanvas::updateActiveList() {
    doUpdate.store(true);
}

void BookmarkCanvas::updateActiveLabels() {
    doUpdate.store(true);
}

void BookmarkCanvas::updateBookmarks() {
    doUpdate.store(true);
}

void BookmarkCanvas::updateBookmarks(const std::string & /*group*/) {
    doUpdate.store(true);
}

bool BookmarkCanvas::getExpandState(const std::string &branch) {
    if (branch == "active") {
        return branchExpanded[(int)BookmarkTree::Branch::Active];
    }
    if (branch == "bookmark") {
        return branchExpanded[(int)BookmarkTree::Branch::Bookmarks];
    }
    if (branch == "recent") {
        return branchExpanded[(int)BookmarkTree::Branch::Recent];
    }
    if (branch == "range") {
        return branchExpanded[(int)BookmarkTree::Branch::Ranges];
    }
    return true;
}

void BookmarkCanvas::setExpandState(const std::string &branch, bool expanded) {
    if (branch == "active") {
        branchExpanded[(int)BookmarkTree::Branch::Active] = expanded;
    } else if (branch == "bookmark") {
        branchExpanded[(int)BookmarkTree::Branch::Bookmarks] = expanded;
    } else if (branch == "recent") {
        branchExpanded[(int)BookmarkTree::Branch::Recent] = expanded;
    } else if (branch == "range") {
        branchExpanded[(int)BookmarkTree::Branch::Ranges] = expanded;
    } else {
        return;
    }
    doUpdate.store(true);
}

void BookmarkCanvas::updateTheme() {
    requestRefresh();
}

void BookmarkCanvas::pollUpdates() {
    if (doUpdate.exchange(false)) {
        rebuild();
        requestRefresh();
    }
}

bool BookmarkCanvas::capturesKeys() const {
    return labelEditing || searchFocused || groupDropOpen || menuOpen;
}

void BookmarkCanvas::commitEditors() {
    if (labelEditing) {
        commitLabel();
    }
    searchFocused = false;
}

void BookmarkCanvas::editCopy() {
    ModemProps::EditState *ed = labelEditing ? &labelEdit : (searchFocused ? &searchEdit : nullptr);
    if (ed == nullptr || !ed->selectAll) {
        return;
    }
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(ed->text.c_str())));
        wxTheClipboard->Close();
    }
    requestRefresh();
}

void BookmarkCanvas::editCut() {
    ModemProps::EditState *ed = labelEditing ? &labelEdit : (searchFocused ? &searchEdit : nullptr);
    if (ed == nullptr || !ed->selectAll) {
        return;
    }
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(ed->text.c_str())));
        wxTheClipboard->Close();
    }
    ed->text.clear();
    ed->cursor = 0;
    ed->selectAll = false;
    if (ed == &searchEdit) {
        rebuild();
    }
    requestRefresh();
}

void BookmarkCanvas::editPaste() {
    ModemProps::EditState *ed = labelEditing ? &labelEdit : (searchFocused ? &searchEdit : nullptr);
    if (ed == nullptr) {
        return;
    }
    if (wxTheClipboard->Open()) {
        if (wxTheClipboard->IsSupported(wxDF_UNICODETEXT)) {
            wxTextDataObject data;
            wxTheClipboard->GetData(data);
            std::string clip = data.GetText().ToStdString();
            ModemProps::editInsertText(*ed, clip.c_str(), nullptr);
        }
        wxTheClipboard->Close();
    }
    if (ed == &searchEdit) {
        rebuild();
    }
    requestRefresh();
}

void BookmarkCanvas::editSelectAll() {
    ModemProps::EditState *ed = labelEditing ? &labelEdit : (searchFocused ? &searchEdit : nullptr);
    if (ed == nullptr) {
        return;
    }
    ModemProps::editSelectAll(*ed);
    requestRefresh();
}

void BookmarkCanvas::rebuild() {
    using namespace BookmarkTree;
    input = TreeInput();
    demods.clear();
    bookmarks.clear();
    recents.clear();
    ranges.clear();

    BookmarkMgr &mgr = wxGetApp().getBookmarkMgr();
    for (const auto &demod : wxGetApp().getDemodMgr().getOrderedDemodulators(false)) {
        EntryIn e;
        e.type = ItemType::Active;
        e.token = ptrToken(demod.get(), 'd');
        e.label = BookmarkMgr::getActiveDisplayName(demod);
        std::string freqStr = frequencyToStr(demod->getFrequency());
        std::string bwStr = frequencyToStr(demod->getBandwidth());
        e.matchText = e.label + L" " + demod->getDemodulatorUserLabel() + L" "
            + std::to_wstring(demod->getFrequency()) + L" " + utf8ToWstring(freqStr) + L" "
            + utf8ToWstring(bwStr) + L" " + utf8ToWstring(demod->getDemodulatorType());
        e.recording = demod->isRecording();
        input.active.push_back(e);
        demods[e.token] = demod;
    }

    BookmarkNames groupNames;
    mgr.getGroups(groupNames);
    for (const auto &name : groupNames) {
        GroupIn g;
        g.name = name;
        g.expanded = mgr.getExpandState(name);
        BookmarkList list = mgr.getBookmarks(name);
        for (const auto &be : list) {
            EntryIn e;
            e.type = ItemType::Bookmark;
            e.token = ptrToken(be.get(), 'b');
            e.label = BookmarkMgr::getBookmarkEntryDisplayName(be);
            std::string freqStr = frequencyToStr(be->frequency);
            std::string bwStr = frequencyToStr(be->bandwidth);
            e.matchText = e.label + L" " + be->label + L" " + std::to_wstring(be->frequency) + L" "
                + utf8ToWstring(freqStr) + L" " + utf8ToWstring(bwStr) + L" " + utf8ToWstring(be->type);
            g.entries.push_back(e);
            bookmarks[e.token] = be;
        }
        input.groups.push_back(g);
    }

    BookmarkList recentList = mgr.getRecents();
    for (const auto &be : recentList) {
        EntryIn e;
        e.type = ItemType::Recent;
        e.token = ptrToken(be.get(), 'r');
        std::wstring labelVal;
        be->node->child("user_label")->element()->get(labelVal);
        if (labelVal.empty()) {
            labelVal = utf8ToWstring(frequencyToStr(be->frequency) + " " + be->type);
        }
        e.label = labelVal;
        std::string freqStr = frequencyToStr(be->frequency);
        std::string bwStr = frequencyToStr(be->bandwidth);
        e.matchText = e.label + L" " + std::to_wstring(be->frequency) + L" " + utf8ToWstring(freqStr)
            + L" " + utf8ToWstring(bwStr) + L" " + utf8ToWstring(be->type);
        input.recent.push_back(e);
        recents[e.token] = be;
    }

    BookmarkRangeList rangeList = mgr.getRanges();
    for (const auto &re : rangeList) {
        EntryIn e;
        e.type = ItemType::Range;
        e.token = ptrToken(re.get(), 'g');
        e.label = re->label;
        if (e.label.empty()) {
            e.label = utf8ToWstring(frequencyToStr(re->startFreq) + " - " + frequencyToStr(re->endFreq));
        }
        input.ranges.push_back(e);
        ranges[e.token] = re;
    }

    for (int i = 0; i < 4; i++) {
        input.branchExpanded[i] = branchExpanded[i];
    }
    std::string searchUtf8 = searchEdit.text;
    input.keywords = parseKeywords(std::wstring(searchUtf8.begin(), searchUtf8.end()));
    if (sel >= 0 && sel < (int)rows.size()) {
        hints.prevToken = rows[(size_t)sel].token;
    } else {
        hints.prevToken.clear();
    }
    DemodulatorInstancePtr current = wxGetApp().getDemodMgr().getCurrentModem();
    hints.autoToken = current ? ptrToken(current.get(), 'd') : "";
    rows = buildRows(input);
    sel = resolveSelection(rows, hints);
    hints.focusToken.clear();
    hints.prevToken.clear();
}

std::wstring BookmarkCanvas::labelFor(const std::string &token, BookmarkTree::ItemType type) const {
    using namespace BookmarkTree;
    if (type == ItemType::Active) {
        auto it = demods.find(token);
        return it != demods.end() ? it->second->getDemodulatorUserLabel() : L"";
    }
    if (type == ItemType::Bookmark) {
        auto it = bookmarks.find(token);
        return it != bookmarks.end() ? it->second->label : L"";
    }
    if (type == ItemType::Recent) {
        auto it = recents.find(token);
        if (it == recents.end()) {
            return L"";
        }
        std::wstring label;
        it->second->node->child("user_label")->element()->get(label);
        return label;
    }
    if (type == ItemType::Range) {
        auto it = ranges.find(token);
        return it != ranges.end() ? it->second->label : L"";
    }
    return L"";
}

std::string BookmarkCanvas::freqFor(const std::string &token, BookmarkTree::ItemType type) const {
    using namespace BookmarkTree;
    if (type == ItemType::Active) {
        auto it = demods.find(token);
        return it != demods.end() ? frequencyToStr(it->second->getFrequency()) : "";
    }
    if (type == ItemType::Bookmark) {
        auto it = bookmarks.find(token);
        return it != bookmarks.end() ? frequencyToStr(it->second->frequency) : "";
    }
    if (type == ItemType::Recent) {
        auto it = recents.find(token);
        return it != recents.end() ? frequencyToStr(it->second->frequency) : "";
    }
    if (type == ItemType::Range) {
        auto it = ranges.find(token);
        if (it == ranges.end()) {
            return "";
        }
        return frequencyToStr(it->second->startFreq) + " - " + frequencyToStr(it->second->endFreq);
    }
    return "";
}

std::string BookmarkCanvas::bwFor(const std::string &token, BookmarkTree::ItemType type) const {
    using namespace BookmarkTree;
    if (type == ItemType::Active) {
        auto it = demods.find(token);
        return it != demods.end() ? frequencyToStr(it->second->getBandwidth()) : "";
    }
    if (type == ItemType::Bookmark) {
        auto it = bookmarks.find(token);
        return it != bookmarks.end() ? frequencyToStr(it->second->bandwidth) : "";
    }
    if (type == ItemType::Recent) {
        auto it = recents.find(token);
        return it != recents.end() ? frequencyToStr(it->second->bandwidth) : "";
    }
    return "";
}

std::string BookmarkCanvas::modeFor(const std::string &token, BookmarkTree::ItemType type) const {
    using namespace BookmarkTree;
    if (type == ItemType::Active) {
        auto it = demods.find(token);
        return it != demods.end() ? it->second->getDemodulatorType() : "";
    }
    if (type == ItemType::Bookmark) {
        auto it = bookmarks.find(token);
        return it != bookmarks.end() ? it->second->type : "";
    }
    if (type == ItemType::Recent) {
        auto it = recents.find(token);
        return it != recents.end() ? it->second->type : "";
    }
    return "";
}

void BookmarkCanvas::selectRow(int row) {
    using namespace BookmarkTree;
    sel = row;
    labelEditing = false;
    groupDropOpen = false;
    if (row < 0 || row >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)row];
    PropsFields f = propsFieldsFor(r.type, r.branch);
    if (f.showLabel) {
        std::wstring initial;
        if (r.type == ItemType::Group) {
            initial = std::wstring(r.group.begin(), r.group.end());
        } else if (r.type != ItemType::Branch) {
            initial = labelFor(r.token, r.type);
        }
        labelEdit.text = wstringToUtf8(initial);
        labelEdit.cursor = labelEdit.text.size();
        labelEdit.selectAll = false;
    }
}

void BookmarkCanvas::activateRow(int row) {
    using namespace BookmarkTree;
    if (row < 0 || row >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)row];
    if (r.type == ItemType::Active) {
        auto it = demods.find(r.token);
        if (it != demods.end() && !it->second->isActive()) {
            wxGetApp().setFrequency(it->second->getFrequency());
            wxGetApp().getDemodMgr().setActiveDemodulator(it->second);
        }
    } else if (r.type == ItemType::Bookmark || r.type == ItemType::Recent) {
        auto it = r.type == ItemType::Bookmark ? bookmarks.find(r.token) : recents.find(r.token);
        auto &map = r.type == ItemType::Bookmark ? bookmarks : recents;
        if (it != map.end()) {
            if (r.type == ItemType::Recent) {
                wxGetApp().getBookmarkMgr().removeRecent(it->second);
            }
            activateBookmark(it->second);
        }
    } else if (r.type == ItemType::Range) {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            activateRange(it->second);
        }
    }
}

void BookmarkCanvas::activateBookmark(const BookmarkEntryPtr &bmEnt) {
    DemodulatorInstancePtr matchingDemod = wxGetApp().getDemodMgr().getLastDemodulatorWith(
        bmEnt->type, bmEnt->label, bmEnt->frequency, bmEnt->bandwidth);
    if (matchingDemod == nullptr) {
        matchingDemod = wxGetApp().getDemodMgr().loadInstance(bmEnt->node);
        matchingDemod->run();
        wxGetApp().notifyDemodulatorsChanged();
    }
    matchingDemod->setActive(true);
    long long freq = matchingDemod->getFrequency();
    long long currentFreq = wxGetApp().getFrequency();
    long long currentRate = wxGetApp().getSampleRate();
    if ((abs(freq - currentFreq) > currentRate / 2) || (abs(currentFreq - freq) > currentRate / 2)) {
        wxGetApp().setFrequency(freq);
    }
    hints.focusToken = ptrToken(matchingDemod.get(), 'd');
    wxGetApp().getDemodMgr().setActiveDemodulator(matchingDemod);
    updateActiveList();
}

void BookmarkCanvas::activateRange(const BookmarkRangeEntryPtr &rangeEnt) {
    wxGetApp().setFrequency(rangeEnt->freq);
    long long rangeCenter = rangeEnt->startFreq + (rangeEnt->endFreq - rangeEnt->startFreq) / 2;
    long long rangeWidth = rangeEnt->endFreq - rangeEnt->startFreq;
    long long maxViewWidth = wxGetApp().getSampleRate();
    if (maxViewWidth > 0 && rangeWidth > maxViewWidth) {
        rangeWidth = maxViewWidth;
    }
    wxGetApp().getAppFrame()->setViewState(rangeCenter, (int)rangeWidth);
}

void BookmarkCanvas::removeRow(int row) {
    using namespace BookmarkTree;
    if (row < 0 || row >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)row];
    if (r.type == ItemType::Active) {
        auto it = demods.find(r.token);
        if (it != demods.end()) {
            wxGetApp().getBookmarkMgr().removeActive(it->second);
            wxGetApp().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Bookmark) {
        auto it = bookmarks.find(r.token);
        if (it != bookmarks.end()) {
            BookmarkEntryPtr entry = it->second;
            deferAction([entry]() { ActionDialog::showDialog(new ActionDialogRemoveBookmark(entry)); });
        }
    } else if (r.type == ItemType::Recent) {
        auto it = recents.find(r.token);
        if (it != recents.end()) {
            wxGetApp().getBookmarkMgr().removeRecent(it->second);
            wxGetApp().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Group) {
        std::string group = r.group;
        deferAction([group]() { ActionDialog::showDialog(new ActionDialogRemoveGroup(group)); });
    } else if (r.type == ItemType::Range) {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            BookmarkRangeEntryPtr entry = it->second;
            deferAction([entry]() { ActionDialog::showDialog(new ActionDialogRemoveRange(entry)); });
        }
    }
}

void BookmarkCanvas::commitLabel() {
    using namespace BookmarkTree;
    if (!labelEditing || sel < 0 || sel >= (int)rows.size()) {
        labelEditing = false;
        return;
    }
    const TreeRow &r = rows[(size_t)sel];
    if (r.type == ItemType::Branch) {
        labelEditing = false;
        return;
    }
    std::wstring value = utf8ToWstring(labelEdit.text);
    if (r.type == ItemType::Active) {
        auto it = demods.find(r.token);
        if (it != demods.end()) {
            it->second->setDemodulatorUserLabel(value);
            wxGetApp().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Bookmark || r.type == ItemType::Recent) {
        auto &map = r.type == ItemType::Bookmark ? bookmarks : recents;
        auto it = map.find(r.token);
        if (it != map.end()) {
            it->second->label = value;
            it->second->node->child("user_label")->element()->set(value);
            if (r.type == ItemType::Bookmark) {
                wxGetApp().getBookmarkMgr().updateBookmarks();
            } else {
                wxGetApp().getBookmarkMgr().updateActiveList();
            }
        }
    } else if (r.type == ItemType::Range) {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            it->second->label = value;
            wxGetApp().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Group) {
        if (!labelEdit.text.empty() && labelEdit.text != r.group) {
            wxGetApp().getBookmarkMgr().renameGroup(r.group, labelEdit.text);
            hints.focusToken = "group:" + labelEdit.text;
            wxGetApp().getBookmarkMgr().updateBookmarks();
        }
    }
    labelEditing = false;
}

void BookmarkCanvas::pressButton(BookmarkTree::PropButton id) {
    using namespace BookmarkTree;
    if (sel < 0 || sel >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)sel];
    switch (id) {
    case PropButton::GroupChoice:
        groupDropOpen = !groupDropOpen;
        groupDropScroll = 0.0f;
        break;
    case PropButton::StartRecording: {
        auto it = demods.find(r.token);
        if (it != demods.end() && !it->second->isRecording() && wxGetApp().getConfig()->verifyRecordingPath()) {
            it->second->setRecording(true);
            wxGetApp().getBookmarkMgr().updateActiveList();
        }
        break;
    }
    case PropButton::StopRecording: {
        auto it = demods.find(r.token);
        if (it != demods.end() && it->second->isRecording()) {
            it->second->setRecording(false);
            wxGetApp().getBookmarkMgr().updateActiveList();
        }
        break;
    }
    case PropButton::RemoveActive:
    case PropButton::RemoveBookmark:
    case PropButton::RemoveRecent:
    case PropButton::RemoveGroup:
    case PropButton::RemoveRange:
        removeRow(sel);
        break;
    case PropButton::ActivateBookmark:
    case PropButton::ActivateRecent:
        activateRow(sel);
        break;
    case PropButton::AddGroup:
        addGroupHere("Group " + std::to_string(rows.size() + 1));
        break;
    case PropButton::ClearRecents:
        wxGetApp().getBookmarkMgr().clearRecents();
        wxGetApp().getBookmarkMgr().updateActiveList();
        break;
    case PropButton::GoToRange:
        activateRow(sel);
        break;
    case PropButton::UpdateRange: {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            BookmarkRangeEntryPtr entry = it->second;
            deferAction([entry]() { ActionDialog::showDialog(new ActionDialogUpdateRange(entry)); });
        }
        break;
    }
    case PropButton::AddRange: {
        BookmarkRangeEntryPtr re = makeActiveRangeEntry();
        std::string name = labelEdit.text.empty() ? "Unnamed" : labelEdit.text;
        re->label = std::wstring(name.begin(), name.end());
        wxGetApp().getBookmarkMgr().addRange(re);
        hints.focusToken = ptrToken(re.get(), 'g');
        labelEditing = false;
        wxGetApp().getBookmarkMgr().updateActiveList();
        break;
    }
    }
    requestRefresh();
}

void BookmarkCanvas::bookmarkInto(const std::string &srcToken, const std::string &group) {
    using namespace BookmarkTree;
    for (const auto &row : rows) {
        if (row.token == srcToken) {
            if (row.type == ItemType::Active) {
                auto it = demods.find(srcToken);
                if (it == demods.end()) {
                    return;
                }
                wxGetApp().getBookmarkMgr().addBookmark(group, it->second);
                wxGetApp().getBookmarkMgr().updateBookmarks();
                wxGetApp().getBookmarkMgr().updateActiveList();
                return;
            }
            if (row.type == ItemType::Recent) {
                auto it = recents.find(srcToken);
                if (it == recents.end()) {
                    return;
                }
                wxGetApp().getBookmarkMgr().addBookmark(group, it->second);
                hints.focusToken = srcToken;
                wxGetApp().getBookmarkMgr().removeRecent(it->second);
                wxGetApp().getBookmarkMgr().updateBookmarks();
                return;
            }
            if (row.type == ItemType::Bookmark) {
                auto it = bookmarks.find(srcToken);
                if (it == bookmarks.end()) {
                    return;
                }
                wxGetApp().getBookmarkMgr().moveBookmark(it->second, group);
                hints.focusToken = srcToken;
                wxGetApp().getBookmarkMgr().updateBookmarks();
                return;
            }
            return;
        }
    }
}

void BookmarkCanvas::addGroupHere(const std::string &name) {
    wxGetApp().getBookmarkMgr().addGroup(name);
    hints.focusToken = "group:" + name;
    wxGetApp().getBookmarkMgr().updateBookmarks();
    wxGetApp().getBookmarkMgr().updateActiveList();
    rebuild();
    labelEditing = true;
    ModemProps::editSelectAll(labelEdit);
}

void BookmarkCanvas::drawView(const BgfxEdges &edges, float mx, float my) {
    using namespace BookmarkTree;
    ViewSize size = viewSize();
    ImGui::SetNextWindowPos(viewOrigin(), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2((float)size.x, (float)size.y), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0.0f, 0.0f));
    ImGui::Begin("Bookmarks", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
            | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus
            | ImGuiWindowFlags_NoFocusOnAppearing);
    ImVec2 origin = ImGui::GetWindowPos();
    ImVec2 wsize = ImGui::GetWindowSize();
    ImDrawList *dl = ImGui::GetWindowDrawList();

    const RGBA4f &bg = ThemeMgr::mgr.currentTheme->generalBackground;
    const RGBA4f &text = ThemeMgr::mgr.currentTheme->text;
    const RGBA4f &btn = ThemeMgr::mgr.currentTheme->button;
    ImU32 bgCol = packColor(bg.r, bg.g, bg.b);
    ImU32 lineCol = packColor(btn.r, btn.g, btn.b);
    ImU32 hoverCol = packColor(bg.r + 0.06f, bg.g + 0.06f, bg.b + 0.06f);
    ImU32 dimCol = packColor(text.r * 0.65f, text.g * 0.65f, text.b * 0.65f);
    ImU32 textCol = packColor(text.r, text.g, text.b);
    ImU32 selectCol = IM_COL32(51, 102, 168, 255);
    ImU32 fieldCol = packColor(bg.r * 0.6f, bg.g * 0.6f, bg.b * 0.6f);
    ImU32 recCol = IM_COL32(255, 60, 60, 255);

    float fs = (float)FontScale::getScaleFactor();
    float fontPx = kFontPx * fs;
    float rowH = kRowH * fs;
    float searchH = kSearchH * fs;
    float propsH = kPropsH * fs;
    float indent = kIndent * fs;
    float labelH = kLabelH * fs;
    float valH = kValH * fs;
    float btnH = kBtnH * fs;
    float ox = origin.x;
    float oy = origin.y;
    float w = wsize.x;
    float h = wsize.y;
    float lx = mx - ox;
    float ly = my - oy;
    bool inPanel = isMouseInView();
    float pTop = oy + h - propsH;
    float treeY = oy + searchH + 2.0f * fs;
    float treeH = pTop - treeY;
    bool inTree = inPanel && ly >= treeY - oy && ly < treeY - oy + treeH;
    int n = (int)rows.size();

    bool searchHasText = !searchEdit.text.empty();
    if (edges.leftPressed && inPanel && ly < searchH) {
        float dx = lx - (w - 14.0f * fs);
        float dy = ly - searchH * 0.5f;
        float rr = 10.0f * fs;
        if (searchHasText && dx * dx + dy * dy <= rr * rr) {
            searchEdit.text.clear();
            searchEdit.cursor = 0;
            searchEdit.selectAll = false;
            rebuild();
            n = (int)rows.size();
        } else {
            commitLabel();
            labelEditing = false;
            searchFocused = true;
            ModemProps::editSelectAll(searchEdit);
        }
    }

    auto editKeys = [&](ModemProps::EditState &ed, bool &focused) {
        for (int i = 0; i < edges.numKeys; i++) {
            switch (edges.keys[i]) {
            case EditKey::Left:
                ModemProps::editMoveLeft(ed);
                break;
            case EditKey::Right:
                ModemProps::editMoveRight(ed);
                break;
            case EditKey::Home:
                ModemProps::editMoveHome(ed);
                break;
            case EditKey::End:
                ModemProps::editMoveEnd(ed);
                break;
            case EditKey::Backspace:
                ModemProps::editBackspace(ed);
                break;
            case EditKey::Delete:
                ModemProps::editDelete(ed);
                break;
            case EditKey::Escape:
                focused = false;
                break;
            default:
                break;
            }
        }
        if (focused && edges.text[0] != '\0') {
            ModemProps::editInsertText(ed, edges.text, nullptr);
        }
    };

    if (searchFocused) {
        editKeys(searchEdit, searchFocused);
        if (searchEdit.text != lastSearch) {
            lastSearch = searchEdit.text;
            rebuild();
            n = (int)rows.size();
        }
    }

    bool showLabel = false;
    PropsFields fields;
    if (sel >= 0 && sel < n) {
        const TreeRow &r = rows[(size_t)sel];
        fields = propsFieldsFor(r.type, r.branch);
        showLabel = fields.showLabel;
    }
    float labelY = pTop + 6.0f * fs;
    float labelX = 68.0f * fs;
    if (showLabel && edges.leftPressed && inPanel && ly >= labelY - oy && ly < labelY - oy + labelH
        && lx >= labelX) {
        searchFocused = false;
        labelEditing = true;
        labelEdit.cursor = labelEdit.text.size();
        labelEdit.selectAll = false;
    } else if (labelEditing && edges.leftPressed && inPanel) {
        commitLabel();
    }

    bool labelWasEditing = labelEditing;
    bool searchWasFocused = searchFocused;
    if (labelEditing) {
        for (int i = 0; i < edges.numKeys; i++) {
            switch (edges.keys[i]) {
            case EditKey::Left:
                ModemProps::editMoveLeft(labelEdit);
                break;
            case EditKey::Right:
                ModemProps::editMoveRight(labelEdit);
                break;
            case EditKey::Home:
                ModemProps::editMoveHome(labelEdit);
                break;
            case EditKey::End:
                ModemProps::editMoveEnd(labelEdit);
                break;
            case EditKey::Backspace:
                ModemProps::editBackspace(labelEdit);
                break;
            case EditKey::Delete:
                ModemProps::editDelete(labelEdit);
                break;
            case EditKey::Enter:
                commitLabel();
                break;
            case EditKey::Escape:
                labelEditing = false;
                break;
            default:
                break;
            }
            if (!labelEditing) {
                break;
            }
        }
        if (labelEditing && edges.text[0] != '\0') {
            ModemProps::editInsertText(labelEdit, edges.text, nullptr);
        }
    }

    ButtonRect rects[4];
    int nBtn = 0;
    float btnBaseY = pTop + propsH - 58.0f * fs;
    if (sel >= 0 && sel < n) {
        const TreeRow &r = rows[(size_t)sel];
        bool rec = r.recording;
        std::vector<PropButton> buttons = buttonsFor(r.type, r.branch, rec);
        nBtn = layoutButtons(buttons, r.type, 8.0f * fs, w - 16.0f * fs, fontPx, rects, 4);
    }

    std::vector<std::string> dropItems;
    float dropX = 0.0f;
    float dropY = 0.0f;
    float dropW = 0.0f;
    float dropH = 0.0f;
    bool dropWasOpen = groupDropOpen;
    bool menuWasOpen = menuOpen;
    if (groupDropOpen) {
        dropX = 8.0f * fs;
        dropW = 200.0f * fs;
        std::vector<std::string> items;
        bool isBookmark = sel >= 0 && rows[(size_t)sel].type == ItemType::Bookmark;
        items.push_back(isBookmark ? "Move to.." : "Bookmark..");
        BookmarkNames groupNames;
        wxGetApp().getBookmarkMgr().getGroups(groupNames);
        for (size_t g = 0; g < groupNames.size(); g++) {
            items.push_back(groupNames[g]);
        }
        items.push_back("(New Group..)");
        float listH = (float)items.size() * rowH;
        float maxH = 8.0f * rowH;
        if (listH > maxH) {
            listH = maxH;
        }
        float choiceTop = btnBaseY - oy;
        for (int i = 0; i < nBtn; i++) {
            if (rects[i].id == PropButton::GroupChoice) {
                choiceTop = btnBaseY - oy + (float)rects[i].row * (btnH + 6.0f * fs);
            }
        }
        dropY = choiceTop - 4.0f * fs - listH;
        if (dropY < searchH + 4.0f * fs) {
            dropY = searchH + 4.0f * fs;
        }
        if (inPanel && edges.wheelRotV != 0) {
            groupDropScroll -= (float)edges.wheelRotV / 120.0f * rowH;
        }
        float maxDrop = (float)items.size() * rowH - listH;
        if (groupDropScroll < 0.0f) {
            groupDropScroll = 0.0f;
        }
        if (groupDropScroll > maxDrop) {
            groupDropScroll = maxDrop > 0.0f ? maxDrop : 0.0f;
        }
        dropItems = items;
        dropH = listH;
        if (edges.leftPressed && inPanel) {
            int opt = -1;
            if (lx >= dropX && lx < dropX + dropW && ly >= dropY && ly < dropY + listH) {
                opt = (int)((ly - dropY + groupDropScroll) / rowH);
            }
            if (opt >= 1 && opt < (int)items.size() - 1) {
                if (sel >= 0) {
                    bookmarkInto(rows[(size_t)sel].token, items[(size_t)opt]);
                }
                groupDropOpen = false;
            } else if (opt == (int)items.size() - 1) {
                std::string src;
                if (sel >= 0) {
                    src = rows[(size_t)sel].token;
                }
                BookmarkNames names;
                wxGetApp().getBookmarkMgr().getGroups(names);
                std::string name = "Group " + std::to_string(names.size() + 1);
                wxGetApp().getBookmarkMgr().addGroup(name);
                if (!src.empty()) {
                    bookmarkInto(src, name);
                }
                groupDropOpen = false;
            } else {
                bool onButton = false;
                for (int i = 0; i < nBtn; i++) {
                    if (rects[i].id == PropButton::GroupChoice) {
                        float by = btnBaseY + (float)rects[i].row * (btnH + 6.0f * fs);
                        if (lx >= rects[i].x0 && lx < rects[i].x1 && ly >= by && ly < by + btnH) {
                            onButton = true;
                        }
                    }
                }
                if (!onButton) {
                    groupDropOpen = false;
                }
            }
        }
        for (int i = 0; i < edges.numKeys; i++) {
            if (edges.keys[i] == EditKey::Escape) {
                groupDropOpen = false;
            }
        }
    }

    if (edges.leftPressed && inPanel && !dropWasOpen && !menuOpen) {
        for (int i = 0; i < nBtn; i++) {
            float by = btnBaseY + (float)rects[i].row * (btnH + 6.0f * fs);
            if (lx >= rects[i].x0 && lx < rects[i].x1 && ly >= by - oy && ly < by - oy + btnH) {
                pressButton(rects[i].id);
                n = (int)rows.size();
                break;
            }
        }
    }

    if (!dropWasOpen && !menuOpen) {
        float contentH = (float)n * rowH;
        if (scrollY < 0.0f) {
            scrollY = 0.0f;
        }
        float maxScroll = contentH - treeH;
        if (maxScroll < 0.0f) {
            maxScroll = 0.0f;
        }
        if (scrollY > maxScroll) {
            scrollY = maxScroll;
        }
        if (inTree && edges.wheelRotV != 0) {
            scrollY -= (float)edges.wheelRotV / 120.0f * rowH * 3.0f;
            if (scrollY < 0.0f) {
                scrollY = 0.0f;
            }
            if (scrollY > maxScroll) {
                scrollY = maxScroll;
            }
        }
        bool onScrollBar = contentH > treeH && inPanel && lx >= w - 12.0f * fs
            && ly >= treeY - oy && ly < treeY - oy + treeH;
        if (contentH > treeH) {
            float thumbH = treeH * treeH / contentH;
            if (thumbH < 20.0f) {
                thumbH = 20.0f;
            }
            float thumbTop = treeY - oy + scrollY / contentH * treeH;
            if (edges.leftPressed && onScrollBar) {
                if (ly >= thumbTop && ly < thumbTop + thumbH) {
                    dragScroll = true;
                    dragGrabY = ly - thumbTop;
                } else {
                    scrollY = (ly - (treeY - oy)) / treeH * contentH - treeH * 0.5f;
                    if (scrollY < 0.0f) {
                        scrollY = 0.0f;
                    }
                    if (scrollY > maxScroll) {
                        scrollY = maxScroll;
                    }
                }
            }
        }
        if (dragScroll) {
            if (edges.leftReleased) {
                dragScroll = false;
            } else if (contentH > treeH) {
                scrollY = (ly - (treeY - oy) - dragGrabY) / treeH * contentH;
                if (scrollY < 0.0f) {
                    scrollY = 0.0f;
                }
                if (scrollY > maxScroll) {
                    scrollY = maxScroll;
                }
            }
        }
        int hover = -1;
        if (inTree) {
            int row = (int)((ly - (treeY - oy) + scrollY) / rowH);
            if (row >= 0 && row < n) {
                hover = row;
            }
        }
        bool doublePressed = edges.leftPressed && edges.leftClicks >= 2;
        if (doublePressed && inTree && hover >= 0 && !onScrollBar) {
            const TreeRow &r = rows[(size_t)hover];
            if (r.type == ItemType::Branch) {
                branchExpanded[(int)r.branch] = !branchExpanded[(int)r.branch];
                rebuild();
                n = (int)rows.size();
            } else if (r.type == ItemType::Group) {
                bool exp = wxGetApp().getBookmarkMgr().getExpandState(r.group);
                wxGetApp().getBookmarkMgr().setExpandState(r.group, !exp);
                rebuild();
                n = (int)rows.size();
            } else {
                activateRow(hover);
            }
        } else if (edges.leftPressed && inTree && hover >= 0 && !onScrollBar) {
            const TreeRow &r = rows[(size_t)hover];
            float twistX = 12.0f * fs + (float)r.depth * (18.0f * fs);
            bool expandable = r.type == ItemType::Branch || r.type == ItemType::Group;
            if (expandable && lx < twistX + 8.0f * fs) {
                if (r.type == ItemType::Branch) {
                    branchExpanded[(int)r.branch] = !branchExpanded[(int)r.branch];
                } else {
                    bool exp = wxGetApp().getBookmarkMgr().getExpandState(r.group);
                    wxGetApp().getBookmarkMgr().setExpandState(r.group, !exp);
                }
                rebuild();
                n = (int)rows.size();
            } else {
                selectRow(hover);
                if (dragSourceAllowed(r.type)) {
                    dragArmed = true;
                    dragRow = hover;
                    pressX = lx;
                    pressY = ly;
                }
            }
        }
        if (dragArmed && !dragging && edges.leftReleased) {
            dragArmed = false;
            dragRow = -1;
        }
    }

    if (dragArmed && !dragging && (lx != pressX || ly != pressY)) {
        float dx = lx - pressX;
        float dy = ly - pressY;
        if (dx * dx + dy * dy > 16.0f * fs * fs) {
            dragging = true;
        }
    }
    if (dragging && edges.leftReleased) {
        dragging = false;
        dragArmed = false;
        int target = -1;
        if (inTree) {
            int row = (int)((ly - (treeY - oy) + scrollY) / rowH);
            if (row >= 0 && row < n) {
                target = row;
            }
        }
        if (target >= 0 && dragRow >= 0 && dragRow < n) {
            const TreeRow &src = rows[(size_t)dragRow];
            const TreeRow &dst = rows[(size_t)target];
            if (resolveDrop(src.type, dst.type, dst.branch) != DropAction::None) {
                std::string group = dst.group;
                if (group.empty() && dst.type == ItemType::Branch) {
                    group = "Unnamed";
                }
                bookmarkInto(src.token, group);
            }
        }
        dragRow = -1;
    }

    if (edges.rightPressed && inTree && !menuWasOpen && !dropWasOpen
        && ((float)n * rowH <= treeH || lx < w - 12.0f * fs)) {
        int row = (int)((ly - (treeY - oy) + scrollY) / rowH);
        if (row >= 0 && row < n) {
            const TreeRow &r = rows[(size_t)row];
            if (r.type == ItemType::Branch && r.branch == Branch::Bookmarks) {
                selectRow(row);
                menuOpen = true;
                menuX = lx;
                menuY = ly;
            }
        }
    }
    if (menuOpen) {
        if ((edges.leftPressed || edges.rightPressed) && inPanel) {
            if (edges.leftPressed && lx >= menuX && lx < menuX + 160.0f * fs && ly >= menuY
                && ly < menuY + rowH) {
                addGroupHere("Group " + std::to_string(rows.size() + 1));
            }
            menuOpen = false;
        }
        for (int i = 0; i < edges.numKeys; i++) {
            if (edges.keys[i] == EditKey::Escape) {
                menuOpen = false;
            }
        }
    }

    bool takeTreeKeys =
        !searchWasFocused && !labelWasEditing && !dropWasOpen && !menuWasOpen;
    if (takeTreeKeys) {
        for (int i = 0; i < edges.numKeys; i++) {
            if (edges.keys[i] == EditKey::Delete) {
                removeRow(sel);
            } else if (edges.keys[i] == EditKey::Enter) {
                activateRow(sel);
            } else if (edges.keys[i] == EditKey::Escape) {
                dragging = false;
                dragArmed = false;
                dragRow = -1;
            }
        }
    }

    double nowS =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    bool blink = std::fmod(nowS * 2.0, 1.0) < 0.6;

    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), bgCol);
    dl->PushClipRect(ImVec2(ox, oy), ImVec2(ox + w, oy + h), true);

    float clearX = ox + w - 14.0f * fs;
    float clearY = oy + searchH * 0.5f;
    dl->AddRectFilled(ImVec2(ox, oy + 2.0f * fs), ImVec2(ox + w, oy + searchH - 2.0f * fs), fieldCol);
    dl->AddRect(ImVec2(ox, oy + 2.0f * fs), ImVec2(ox + w, oy + searchH - 2.0f * fs), lineCol);
    float textRight = searchHasText ? clearX - 12.0f * fs : ox + w;
    dl->PushClipRect(ImVec2(ox, oy), ImVec2(textRight, oy + searchH), true);
    if (searchFocused) {
        float tx = ox + 6.0f * fs;
        if (searchEdit.selectAll && !searchEdit.text.empty()) {
            float tw = (float)utf8CountChars(searchEdit.text.c_str(), searchEdit.text.size()) * fontPx * 0.5f;
            dl->AddRectFilled(
                ImVec2(tx, oy + 5.0f * fs), ImVec2(tx + tw, oy + searchH - 5.0f * fs), selectCol);
            drawTrackedText(
                dl, searchEdit.text.c_str(), tx, clearY, fontPx, IM_COL32_WHITE, TextAlign::Left);
        } else {
            drawTrackedText(
                dl, searchEdit.text.c_str(), tx, clearY, fontPx, textCol, TextAlign::Left);
            if (blink) {
                float cx = tx
                    + (float)utf8CountChars(searchEdit.text.c_str(), searchEdit.cursor) * fontPx * 0.5f;
                dl->AddLine(ImVec2(cx, oy + 5.0f * fs), ImVec2(cx, oy + searchH - 5.0f * fs), textCol);
            }
        }
    } else if (searchHasText) {
        drawTrackedText(
            dl, searchEdit.text.c_str(), ox + 6.0f * fs, clearY, fontPx, textCol, TextAlign::Left);
    } else {
        drawTrackedText(dl, "Search..", ox + 6.0f * fs, clearY, fontPx, dimCol, TextAlign::Left);
    }
    dl->PopClipRect();
    if (searchHasText) {
        float dx = lx + ox - clearX;
        float dy = ly + oy - clearY;
        float rr = 10.0f * fs;
        bool hovX = inPanel && dx * dx + dy * dy <= rr * rr;
        dl->AddCircleFilled(ImVec2(clearX, clearY), 8.0f * fs, hovX ? textCol : dimCol);
        dl->AddLine(ImVec2(clearX - 3.5f * fs, clearY - 3.5f * fs),
            ImVec2(clearX + 3.5f * fs, clearY + 3.5f * fs), bgCol, 2.0f);
        dl->AddLine(ImVec2(clearX + 3.5f * fs, clearY - 3.5f * fs),
            ImVec2(clearX - 3.5f * fs, clearY + 3.5f * fs), bgCol, 2.0f);
    }
    dl->AddLine(ImVec2(ox, oy + searchH), ImVec2(ox + w, oy + searchH), lineCol);

    int hover = -1;
    if (inTree && !groupDropOpen && !menuOpen) {
        int row = (int)((ly - (treeY - oy) + scrollY) / rowH);
        if (row >= 0 && row < n) {
            hover = row;
        }
    }
    dl->PushClipRect(ImVec2(ox, treeY), ImVec2(ox + w, treeY + treeH), true);
    for (int i = 0; i < n; i++) {
        const TreeRow &r = rows[(size_t)i];
        float ry = treeY - scrollY + (float)i * rowH;
        if (ry + rowH < treeY || ry > treeY + treeH) {
            continue;
        }
        if (i == sel) {
            dl->AddRectFilled(ImVec2(ox, ry), ImVec2(ox + w, ry + rowH), selectCol);
        } else if (i == hover) {
            dl->AddRectFilled(ImVec2(ox, ry), ImVec2(ox + w, ry + rowH), hoverCol);
        }
        float baseIndent = (float)r.depth * indent;
        if (r.type == ItemType::Branch || r.type == ItemType::Group) {
            float tx = ox + 12.0f * fs + baseIndent;
            float ty = ry + rowH * 0.5f;
            if (r.expanded) {
                dl->AddTriangleFilled(ImVec2(tx - 5.0f, ty - 3.0f), ImVec2(tx + 5.0f, ty - 3.0f),
                    ImVec2(tx, ty + 4.0f), dimCol);
            } else {
                dl->AddTriangleFilled(ImVec2(tx - 3.0f, ty - 5.0f), ImVec2(tx - 3.0f, ty + 5.0f),
                    ImVec2(tx + 4.0f, ty), dimCol);
            }
        }
        float lx0 = ox + 24.0f * fs + baseIndent;
        if (r.recording) {
            dl->AddCircleFilled(ImVec2(lx0 + 4.0f * fs, ry + rowH * 0.5f), 4.0f * fs, recCol);
            lx0 += 14.0f * fs;
        }
        drawTrackedText(
            dl, wstringToUtf8(r.label).c_str(), lx0, ry + rowH * 0.5f, fontPx, textCol, TextAlign::Left);
    }
    dl->PopClipRect();

    if (dragging && dragRow >= 0 && dragRow < n && inPanel) {
        std::string utf8 = wstringToUtf8(rows[(size_t)dragRow].label);
        float gw = (float)utf8.size() * fontPx * 0.5f + 16.0f * fs;
        float gx = ox + lx + 8.0f * fs;
        float gy = oy + ly;
        dl->AddRectFilled(ImVec2(gx, gy - 11.0f * fs), ImVec2(gx + gw, gy + 11.0f * fs), fieldCol);
        dl->AddRect(ImVec2(gx, gy - 11.0f * fs), ImVec2(gx + gw, gy + 11.0f * fs), lineCol);
        drawTrackedText(dl, utf8.c_str(), gx + 6.0f * fs, gy, fontPx, textCol, TextAlign::Left);
    }

    float contentH = (float)n * rowH;
    if (contentH > treeH) {
        float thumbH = treeH * treeH / contentH;
        if (thumbH < 20.0f) {
            thumbH = 20.0f;
        }
        float thumbY = treeY + scrollY / contentH * treeH;
        dl->AddRectFilled(ImVec2(ox + w - 12.0f * fs, treeY), ImVec2(ox + w, treeY + treeH), hoverCol);
        dl->AddRectFilled(ImVec2(ox + w - 10.0f * fs, thumbY), ImVec2(ox + w - 2.0f * fs, thumbY + thumbH),
            dimCol);
    }
    dl->AddLine(ImVec2(ox, pTop), ImVec2(ox + w, pTop), lineCol);

    if (showLabel) {
        drawTrackedText(
            dl, "Label", ox + 8.0f * fs, labelY + labelH * 0.5f, fontPx, dimCol, TextAlign::Left);
        dl->AddRectFilled(
            ImVec2(ox + 68.0f * fs, labelY), ImVec2(ox + w - 8.0f * fs, labelY + labelH), fieldCol);
        dl->AddRect(ImVec2(ox + 68.0f * fs, labelY), ImVec2(ox + w - 8.0f * fs, labelY + labelH), lineCol);
        if (labelEditing) {
            float tx = ox + 74.0f * fs;
            if (labelEdit.selectAll && !labelEdit.text.empty()) {
                float tw =
                    (float)utf8CountChars(labelEdit.text.c_str(), labelEdit.text.size()) * fontPx * 0.5f;
                dl->AddRectFilled(
                    ImVec2(tx, labelY + 3.0f * fs), ImVec2(tx + tw, labelY + labelH - 3.0f * fs), selectCol);
                drawTrackedText(dl, labelEdit.text.c_str(), tx, labelY + labelH * 0.5f, fontPx,
                    IM_COL32_WHITE, TextAlign::Left);
            } else {
                drawTrackedText(dl, labelEdit.text.c_str(), tx, labelY + labelH * 0.5f, fontPx, textCol,
                    TextAlign::Left);
                if (blink) {
                    float cx = tx
                        + (float)utf8CountChars(labelEdit.text.c_str(), labelEdit.cursor) * fontPx * 0.5f;
                    dl->AddLine(ImVec2(cx, labelY + 3.0f * fs), ImVec2(cx, labelY + labelH - 3.0f * fs),
                        textCol);
                }
            }
        } else {
            drawTrackedText(dl, labelEdit.text.c_str(), ox + 74.0f * fs, labelY + labelH * 0.5f, fontPx,
                textCol, TextAlign::Left);
        }
    }
    bool anyBtnHover = false;
    if (sel >= 0 && sel < n) {
        const TreeRow &r = rows[(size_t)sel];
        float vy = pTop + 34.0f * fs;
        auto valueAt = [&](const std::string &text) {
            drawTrackedText(
                dl, text.c_str(), ox + 68.0f * fs, vy + valH * 0.5f, fontPx, textCol, TextAlign::Left);
        };
        if (fields.showFreq) {
            drawTrackedText(
                dl, "Freq", ox + 8.0f * fs, vy + valH * 0.5f, fontPx, dimCol, TextAlign::Left);
            valueAt(freqFor(r.token, r.type));
            vy += valH;
        }
        if (fields.showBw) {
            drawTrackedText(dl, "BW", ox + 8.0f * fs, vy + valH * 0.5f, fontPx, dimCol, TextAlign::Left);
            valueAt(bwFor(r.token, r.type));
            vy += valH;
        }
        if (fields.showMode) {
            drawTrackedText(
                dl, "Type", ox + 8.0f * fs, vy + valH * 0.5f, fontPx, dimCol, TextAlign::Left);
            valueAt(modeFor(r.token, r.type));
        }
        for (int i = 0; i < nBtn; i++) {
            float by = btnBaseY + (float)rects[i].row * (btnH + 6.0f * fs);
            bool hovBtn = inPanel && lx >= rects[i].x0 && lx < rects[i].x1 && ly >= by - oy
                && ly < by - oy + btnH;
            anyBtnHover = anyBtnHover || hovBtn;
            dl->AddRectFilled(ImVec2(ox + rects[i].x0, by), ImVec2(ox + rects[i].x1, by + btnH),
                hovBtn ? hoverCol : fieldCol);
            dl->AddRect(ImVec2(ox + rects[i].x0, by), ImVec2(ox + rects[i].x1, by + btnH), lineCol);
            drawTrackedText(dl, buttonLabel(rects[i].id, r.type).c_str(),
                ox + (rects[i].x0 + rects[i].x1) * 0.5f, by + btnH * 0.5f, fontPx, textCol,
                TextAlign::Center);
        }
    }

    if (groupDropOpen) {
        dl->AddRectFilled(ImVec2(ox + dropX, oy + dropY), ImVec2(ox + dropX + dropW, oy + dropY + dropH),
            fieldCol);
        dl->AddRect(ImVec2(ox + dropX, oy + dropY), ImVec2(ox + dropX + dropW, oy + dropY + dropH), lineCol);
        dl->PushClipRect(ImVec2(ox + dropX, oy + dropY), ImVec2(ox + dropX + dropW, oy + dropY + dropH),
            true);
        for (size_t i = 0; i < dropItems.size(); i++) {
            float iy = oy + dropY - groupDropScroll + (float)i * rowH;
            if (iy + rowH < oy + dropY || iy > oy + dropY + dropH) {
                continue;
            }
            bool hovOpt = inPanel && lx >= dropX && lx < dropX + dropW && ly >= iy - oy
                && ly < iy - oy + rowH;
            if (hovOpt) {
                dl->AddRectFilled(
                    ImVec2(ox + dropX, iy), ImVec2(ox + dropX + dropW, iy + rowH), hoverCol);
            }
            drawTrackedText(dl, dropItems[i].c_str(), ox + dropX + 8.0f * fs, iy + rowH * 0.5f, fontPx,
                i == 0 ? dimCol : textCol, TextAlign::Left);
        }
        dl->PopClipRect();
    }

    if (menuOpen) {
        float mX = ox + menuX;
        float mY = oy + menuY;
        dl->AddRectFilled(ImVec2(mX, mY), ImVec2(mX + 160.0f * fs, mY + rowH), fieldCol);
        dl->AddRect(ImVec2(mX, mY), ImVec2(mX + 160.0f * fs, mY + rowH), lineCol);
        bool hovItem = inPanel && lx >= menuX && lx < menuX + 160.0f * fs && ly >= menuY
            && ly < menuY + rowH;
        if (hovItem) {
            dl->AddRectFilled(ImVec2(mX, mY), ImVec2(mX + 160.0f * fs, mY + rowH), hoverCol);
        }
        drawTrackedText(
            dl, "Add Group", mX + 8.0f * fs, mY + rowH * 0.5f, fontPx, textCol, TextAlign::Left);
    }
    bool hovSearch = inPanel && ly >= 0.0f && ly < searchH;
    bool hovLabel = showLabel && inPanel && lx >= labelX && lx < w - 8.0f * fs && ly >= labelY - oy
        && ly < labelY - oy + labelH;
    if (anyBtnHover) {
        requestCursor(wxCURSOR_HAND);
    } else if (hovSearch || hovLabel) {
        requestCursor(wxCURSOR_IBEAM);
    } else {
        requestCursor(wxCURSOR_ARROW);
    }
    dl->PopClipRect();

    ImGui::End();
    ImGui::PopStyleVar(2);
}
