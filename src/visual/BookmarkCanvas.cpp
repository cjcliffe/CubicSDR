// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "BookmarkCanvas.h"

#include "ModeSelector.h"

#include <imgui.h>

#include "ui/imgui/UiTheme.h"
#include "ui/imgui/imgui_draw_util.h"
#include "CubicSDR.h"
#include "AppFrame.h"
#include "DemodMarkers.h"
#include "FontScale.h"
#include "Frequency.h"
#include "StringUtil.h"
#include "ui/imgui/DialogState.h"


#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

const float kSearchH = 28.0f;
const float kIndent = 12.0f;
const float kValH = 20.0f;
const float kBtnH = 26.0f;
const float kFontPx = 15.0f;

BookmarkRangeEntryPtr makeActiveRangeEntry();

std::string rangeConfirmName(const BookmarkRangeEntryPtr &rangeEnt) {
    std::wstring name = rangeEnt->label;

    if (name.length() == 0) {
        return frequencySpanToStr(rangeEnt->startFreq, rangeEnt->endFreq);
    }

    return wstringToUtf8(name);
}

BookmarkRangeEntryPtr makeActiveRangeEntry() {
    BookmarkRangeEntryPtr re(new BookmarkRangeEntry);

    re->startFreq =
        GetCubicSDR().getAppFrame()->getViewCenterFreq() - (GetCubicSDR().getAppFrame()->getViewBandwidth() / 2);
    re->endFreq =
        GetCubicSDR().getAppFrame()->getViewCenterFreq() + (GetCubicSDR().getAppFrame()->getViewBandwidth() / 2);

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
    if (branch == "bands") {
        return branchExpanded[(int)BookmarkTree::Branch::Bands];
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
    } else if (branch == "bands") {
        branchExpanded[(int)BookmarkTree::Branch::Bands] = expanded;
    } else {
        return;
    }
    doUpdate.store(true);
}

void BookmarkCanvas::updateTheme() {
}

void BookmarkCanvas::setCollapsed(bool state) {
    collapsed = state;
}

bool BookmarkCanvas::isCollapsed() const {
    return collapsed;
}

int BookmarkCanvas::collapsedWidth() const {
    double fs = FontScale::getScaleFactor();
    return (int)(28.0 * fs + 0.5);
}

float BookmarkCanvas::fitWidth() const {
    float fs = (float)FontScale::getScaleFactor();
    float stepIndent = kIndent * fs;
    float gap = 24.0f * fs;
    float rightPad = 22.0f * fs;
    float padX = 8.0f * fs;
    ImGui::PushFont(imguiSansFont(), kFontPx * fs);
    float best = 0.0f;
    float labelSpacing = ImGui::GetTreeNodeToLabelSpacing();
    for (size_t i = 0; i < rows.size(); i++) {
        const BookmarkTree::TreeRow &r = rows[i];
        float w = (float)r.depth * stepIndent + labelSpacing
            + ImGui::CalcTextSize(wstringToUtf8(r.label).c_str()).x;
        std::string suffix = freqFor(r.token, r.type);
        if (!suffix.empty()) {
            w += gap + ImGui::CalcTextSize(suffix.c_str()).x;
        }
        if (w > best) {
            best = w;
        }
    }
    ImGui::PopFont();
    best += 2.0f * padX + rightPad;
    float minW = 140.0f * fs;
    if (best < minW) {
        best = minW;
    }
    return best;
}

void BookmarkCanvas::pollUpdates() {
    if (doUpdate.exchange(false)) {
        rebuild();
    }
}

bool BookmarkCanvas::capturesKeys() const {
    return labelEditing || freqEditing || bwEditing || searchActive;
}

void BookmarkCanvas::commitEditors() {
    if (labelEditing) {
        commitLabel();
    }
    if (freqEditing) {
        commitFreq();
    }
    if (bwEditing) {
        commitBw();
    }
    searchActive = false;
}

void BookmarkCanvas::rebuild() {
    using namespace BookmarkTree;
    input = TreeInput();
    demods.clear();
    bookmarks.clear();
    recents.clear();
    ranges.clear();

    BookmarkMgr &mgr = GetCubicSDR().getBookmarkMgr();
    for (const auto &demod : GetCubicSDR().getDemodMgr().getOrderedDemodulators(false)) {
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
            e.label = utf8ToWstring(frequencySpanToStr(re->startFreq, re->endFreq));
        }
        e.matchText = e.label + L" " + std::to_wstring(re->startFreq) + L" "
            + utf8ToWstring(frequencyToStr(re->startFreq)) + L" " + std::to_wstring(re->endFreq) + L" "
            + utf8ToWstring(frequencyToStr(re->endFreq));
        input.ranges.push_back(e);
        ranges[e.token] = re;
    }

    BookmarkRangeList bandList = mgr.getBands();
    for (const auto &re : bandList) {
        EntryIn e;
        e.type = ItemType::Band;
        e.token = ptrToken(re.get(), 'B');
        e.label = re->label;
        if (e.label.empty()) {
            e.label = utf8ToWstring(frequencySpanToStr(re->startFreq, re->endFreq));
        }
        e.matchText = e.label + L" " + std::to_wstring(re->startFreq) + L" "
            + utf8ToWstring(frequencyToStr(re->startFreq)) + L" " + std::to_wstring(re->endFreq) + L" "
            + utf8ToWstring(frequencyToStr(re->endFreq));
        input.bands.push_back(e);
        ranges[e.token] = re;
    }

    for (int i = 0; i < 5; i++) {
        input.branchExpanded[i] = branchExpanded[i];
    }
    std::string searchUtf8 = searchBuf;
    input.keywords = parseKeywords(std::wstring(searchUtf8.begin(), searchUtf8.end()));
    if (sel >= 0 && sel < (int)rows.size()) {
        hints.prevToken = rows[(size_t)sel].token;
    } else {
        hints.prevToken.clear();
    }
    DemodulatorInstancePtr current = GetCubicSDR().getDemodMgr().getCurrentModem();
    hints.autoToken = current ? ptrToken(current.get(), 'd') : "";
    rows = buildRows(input);
    sel = resolveSelection(rows, hints);
    if (sel >= 0 && sel < (int)rows.size() && rows[(size_t)sel].token != lastSeededToken) {
        seedEditors();
    } else if (sel < 0 || sel >= (int)rows.size()) {
        lastSeededToken.clear();
    }
    if (!input.keywords.empty()) {
        TreeInput unfiltered = input;
        unfiltered.keywords.clear();
        totalLeaves = 0;
        std::vector<TreeRow> allRows = buildRows(unfiltered);
        for (size_t i = 0; i < allRows.size(); i++) {
            if (isLeafRow(allRows[i].type)) {
                totalLeaves++;
            }
        }
    } else {
        totalLeaves = 0;
    }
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
    if (type == ItemType::Range || type == ItemType::Band) {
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
    if (type == ItemType::Range || type == ItemType::Band) {
        auto it = ranges.find(token);
        if (it == ranges.end()) {
            return "";
        }
        return frequencySpanToStr(it->second->startFreq, it->second->endFreq);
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

void BookmarkCanvas::seedEditors() {
    using namespace BookmarkTree;
    if (sel < 0 || sel >= (int)rows.size()) {
        lastSeededToken.clear();
        return;
    }
    const TreeRow &r = rows[(size_t)sel];
    PropsFields f = propsFieldsFor(r.type, r.branch);
    if (f.showLabel && !focusLabelOnce) {
        std::wstring initial;
        if (r.type == ItemType::Group) {
            initial = std::wstring(r.group.begin(), r.group.end());
        } else if (r.type != ItemType::Branch) {
            initial = labelFor(r.token, r.type);
        }
        std::string seeded = wstringToUtf8(initial);
        std::strncpy(labelBuf, seeded.c_str(), sizeof(labelBuf) - 1);
        labelBuf[sizeof(labelBuf) - 1] = '\0';
        committedLabel = labelBuf;
        labelEpoch++;
    }
    std::string seededFreq;
    std::string seededBw;
    if (r.type == ItemType::Range) {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            seededFreq = frequencyToStr(it->second->startFreq);
            seededBw = frequencyToStr(it->second->endFreq);
        }
    } else {
        seededFreq = f.showFreq ? freqFor(r.token, r.type) : "";
        seededBw = f.showBw ? bwFor(r.token, r.type) : "";
    }
    std::strncpy(freqBuf, seededFreq.c_str(), sizeof(freqBuf) - 1);
    freqBuf[sizeof(freqBuf) - 1] = '\0';
    committedFreq = freqBuf;
    freqEpoch++;
    std::strncpy(bwBuf, seededBw.c_str(), sizeof(bwBuf) - 1);
    bwBuf[sizeof(bwBuf) - 1] = '\0';
    committedBw = bwBuf;
    bwEpoch++;
    lastSeededToken = r.token;
}

void BookmarkCanvas::selectRow(int row) {
    sel = row;
    seedEditors();
}

void BookmarkCanvas::activateRow(int row) {
    using namespace BookmarkTree;
    if (row < 0 || row >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)row];
    if (r.type == ItemType::Active) {
        auto it = demods.find(r.token);
        if (it != demods.end()
            && it->second != GetCubicSDR().getDemodMgr().getCurrentModem()) {
            it->second->setActive(true);
            long long freq = it->second->getFrequency();
            AppFrame *frame = GetCubicSDR().getAppFrame();
            long long viewCenter = frame->getViewCenterFreq();
            long long halfView = (long long)frame->getViewBandwidth() / 2;
            if (freq < viewCenter - halfView || freq > viewCenter + halfView) {
                GetCubicSDR().setFrequency(freq);
                frame->setViewState(freq, frame->getViewBandwidth());
            }
            GetCubicSDR().getDemodMgr().setActiveDemodulator(it->second);
            updateActiveList();
        }
    } else if (r.type == ItemType::Bookmark || r.type == ItemType::Recent) {
        auto it = r.type == ItemType::Bookmark ? bookmarks.find(r.token) : recents.find(r.token);
        auto &map = r.type == ItemType::Bookmark ? bookmarks : recents;
        if (it != map.end()) {
            if (r.type == ItemType::Recent) {
                GetCubicSDR().getBookmarkMgr().removeRecent(it->second);
            }
            activateBookmark(it->second);
        }
    } else if (r.type == ItemType::Range || r.type == ItemType::Band) {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            activateRange(it->second);
        }
    }
}

void BookmarkCanvas::activateBookmark(const BookmarkEntryPtr &bmEnt) {
    DemodulatorInstancePtr matchingDemod = GetCubicSDR().getDemodMgr().getLastDemodulatorWith(
        bmEnt->type, bmEnt->label, bmEnt->frequency, bmEnt->bandwidth);
    if (matchingDemod == nullptr) {
        matchingDemod = GetCubicSDR().getDemodMgr().loadInstance(bmEnt->node);
        matchingDemod->run();
        GetCubicSDR().notifyDemodulatorsChanged();
    }
    matchingDemod->setActive(true);
    long long freq = matchingDemod->getFrequency();
    long long currentFreq = GetCubicSDR().getFrequency();
    long long currentRate = GetCubicSDR().getSampleRate();
    if ((abs(freq - currentFreq) > currentRate / 2) || (abs(currentFreq - freq) > currentRate / 2)) {
        GetCubicSDR().setFrequency(freq);
    }
    AppFrame *frame = GetCubicSDR().getAppFrame();
    frame->setViewState(freq, frame->getViewBandwidth());
    hints.focusToken = ptrToken(matchingDemod.get(), 'd');
    GetCubicSDR().getDemodMgr().setActiveDemodulator(matchingDemod);
    updateActiveList();
}

void BookmarkCanvas::activateRange(const BookmarkRangeEntryPtr &rangeEnt) {
    GetCubicSDR().setFrequency(rangeEnt->freq);
    long long rangeCenter = rangeEnt->startFreq + (rangeEnt->endFreq - rangeEnt->startFreq) / 2;
    long long rangeWidth = rangeEnt->endFreq - rangeEnt->startFreq;
    long long maxViewWidth = GetCubicSDR().getSampleRate();
    if (maxViewWidth > 0 && rangeWidth > maxViewWidth) {
        rangeWidth = maxViewWidth;
    }
    GetCubicSDR().getAppFrame()->setViewState(rangeCenter, (int)rangeWidth);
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
            GetCubicSDR().getBookmarkMgr().removeActive(it->second);
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Bookmark) {
        auto it = bookmarks.find(r.token);
        if (it != bookmarks.end()) {
            BookmarkEntryPtr entry = it->second;
            deferAction([entry]() {
                std::wstring displayName = BookmarkMgr::getBookmarkEntryDisplayName(entry);
                std::string msg = "Are you sure you want to remove the bookmark\n '"
                    + wstringToUtf8(displayName) + "'?";
                openConfirm("Remove Bookmark?", msg, [entry]() {
                    GetCubicSDR().getBookmarkMgr().removeBookmark(entry);
                    GetCubicSDR().getBookmarkMgr().updateBookmarks();
                });
            });
        }
    } else if (r.type == ItemType::Recent) {
        auto it = recents.find(r.token);
        if (it != recents.end()) {
            GetCubicSDR().getBookmarkMgr().removeRecent(it->second);
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Group) {
        std::string group = r.group;
        deferAction([group]() {
            std::string msg = "Warning: Are you sure you want to remove the group\n '" + group
                + "' AND ALL BOOKMARKS WITHIN IT?";
            openConfirm("Remove Group?", msg, [group]() {
                GetCubicSDR().getBookmarkMgr().removeGroup(group);
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
                GetCubicSDR().getBookmarkMgr().updateActiveList();
            });
        });
    } else if (r.type == ItemType::Range) {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            BookmarkRangeEntryPtr entry = it->second;
            deferAction([entry]() {
                std::string msg = "Are you sure you want to remove the range\n '"
                    + rangeConfirmName(entry) + "'?";
                openConfirm("Remove Range?", msg, [entry]() {
                    GetCubicSDR().getBookmarkMgr().removeRange(entry);
                    GetCubicSDR().getBookmarkMgr().updateActiveList();
                });
            });
        }
    }
}

void BookmarkCanvas::commitLabel() {
    using namespace BookmarkTree;
    if (sel < 0 || sel >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)sel];
    if (r.type == ItemType::Branch) {
        return;
    }
    committedLabel = labelBuf;
    std::wstring value = utf8ToWstring(labelBuf);
    if (r.type == ItemType::Active) {
        auto it = demods.find(r.token);
        if (it != demods.end() && value != it->second->getDemodulatorUserLabel()) {
            it->second->setDemodulatorUserLabel(value);
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Bookmark || r.type == ItemType::Recent) {
        auto &map = r.type == ItemType::Bookmark ? bookmarks : recents;
        auto it = map.find(r.token);
        if (it != map.end() && value != it->second->label) {
            it->second->label = value;
            it->second->node->child("user_label")->element()->set(value);
            if (r.type == ItemType::Bookmark) {
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
            } else {
                GetCubicSDR().getBookmarkMgr().updateActiveList();
            }
        }
    } else if (r.type == ItemType::Range) {
        auto it = ranges.find(r.token);
        if (it != ranges.end() && value != it->second->label) {
            it->second->label = value;
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Group) {
        if (labelBuf[0] != '\0' && labelBuf != r.group) {
            GetCubicSDR().getBookmarkMgr().renameGroup(r.group, labelBuf);
            hints.focusToken = "group:" + std::string(labelBuf);
            GetCubicSDR().getBookmarkMgr().updateBookmarks();
        }
    }
}

void BookmarkCanvas::commitFreq() {
    using namespace BookmarkTree;
    if (sel < 0 || sel >= (int)rows.size()) {
        return;
    }
    long long freq = strToFrequency(freqBuf, FrequencyUnit::Auto);
    if (freq <= 0) {
        std::strncpy(freqBuf, committedFreq.c_str(), sizeof(freqBuf) - 1);
        freqBuf[sizeof(freqBuf) - 1] = '\0';
        freqEpoch++;
        return;
    }
    const TreeRow &r = rows[(size_t)sel];
    if (r.type == ItemType::Active) {
        auto it = demods.find(r.token);
        if (it != demods.end()) {
            it->second->setFrequency(freq);
            it->second->updateLabel(freq);
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Bookmark || r.type == ItemType::Recent) {
        auto &map = r.type == ItemType::Bookmark ? bookmarks : recents;
        auto it = map.find(r.token);
        if (it != map.end()) {
            it->second->frequency = freq;
            if (it->second->node->numChildren("frequency") > 0) {
                it->second->node->child("frequency")->element()->set(freq);
            }
            if (r.type == ItemType::Bookmark) {
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
            } else {
                GetCubicSDR().getBookmarkMgr().updateActiveList();
            }
        }
    } else if (r.type == ItemType::Range) {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            it->second->startFreq = freq;
            it->second->freq = freq + (it->second->endFreq - freq) / 2;
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
    }
    std::string canon = frequencyToStr(freq);
    std::strncpy(freqBuf, canon.c_str(), sizeof(freqBuf) - 1);
    freqBuf[sizeof(freqBuf) - 1] = '\0';
    committedFreq = freqBuf;
    freqEpoch++;
}

void BookmarkCanvas::commitBw() {
    using namespace BookmarkTree;
    if (sel < 0 || sel >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)sel];
    FrequencyUnit bwUnit = r.type == ItemType::Range ? FrequencyUnit::Auto : FrequencyUnit::kHz;
    long long bw = strToFrequency(bwBuf, bwUnit);
    if (bw <= 0) {
        std::strncpy(bwBuf, committedBw.c_str(), sizeof(bwBuf) - 1);
        bwBuf[sizeof(bwBuf) - 1] = '\0';
        bwEpoch++;
        return;
    }
    if (r.type != ItemType::Range) {
        if (bw < MIN_BANDWIDTH) {
            bw = MIN_BANDWIDTH;
        }
        if (bw > CHANNELIZER_RATE_MAX) {
            bw = CHANNELIZER_RATE_MAX;
        }
    }
    if (r.type == ItemType::Active) {
        auto it = demods.find(r.token);
        if (it != demods.end()) {
            int clamped = bw > INT_MAX ? INT_MAX : (int)bw;
            it->second->setBandwidth(clamped);
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
    } else if (r.type == ItemType::Bookmark || r.type == ItemType::Recent) {
        auto &map = r.type == ItemType::Bookmark ? bookmarks : recents;
        auto it = map.find(r.token);
        if (it != map.end()) {
            it->second->bandwidth = bw > INT_MAX ? INT_MAX : (int)bw;
            if (it->second->node->numChildren("bandwidth") > 0) {
                it->second->node->child("bandwidth")->element()->set(it->second->bandwidth);
            }
            if (r.type == ItemType::Bookmark) {
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
            } else {
                GetCubicSDR().getBookmarkMgr().updateActiveList();
            }
        }
    } else if (r.type == ItemType::Range) {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            it->second->endFreq = bw;
            it->second->freq = it->second->startFreq + (bw - it->second->startFreq) / 2;
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
    }
    std::string canon = frequencyToStr(bw);
    std::strncpy(bwBuf, canon.c_str(), sizeof(bwBuf) - 1);
    bwBuf[sizeof(bwBuf) - 1] = '\0';
    committedBw = bwBuf;
    bwEpoch++;
}

void BookmarkCanvas::commitMode(const std::string &mode) {
    using namespace BookmarkTree;
    if (sel < 0 || sel >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)sel];
    if (r.type != ItemType::Bookmark && r.type != ItemType::Recent) {
        return;
    }
    auto &map = r.type == ItemType::Bookmark ? bookmarks : recents;
    auto it = map.find(r.token);
    if (it == map.end()) {
        return;
    }
    it->second->type = mode;
    if (it->second->node->numChildren("type") > 0) {
        it->second->node->child("type")->element()->set(mode);
    }
    if (r.type == ItemType::Bookmark) {
        GetCubicSDR().getBookmarkMgr().updateBookmarks();
    } else {
        GetCubicSDR().getBookmarkMgr().updateActiveList();
    }
}

void BookmarkCanvas::pressButton(BookmarkTree::PropButton id) {
    using namespace BookmarkTree;
    if (sel < 0 || sel >= (int)rows.size()) {
        return;
    }
    const TreeRow &r = rows[(size_t)sel];
    switch (id) {
    case PropButton::GroupChoice:
        break;
    case PropButton::StartRecording: {
        auto it = demods.find(r.token);
        if (it != demods.end() && !it->second->isRecording() && GetCubicSDR().getConfig()->verifyRecordingPath()) {
            it->second->setRecording(true);
            GetCubicSDR().getBookmarkMgr().updateActiveList();
        }
        break;
    }
    case PropButton::StopRecording: {
        auto it = demods.find(r.token);
        if (it != demods.end() && it->second->isRecording()) {
            it->second->setRecording(false);
            GetCubicSDR().getBookmarkMgr().updateActiveList();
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
        GetCubicSDR().getBookmarkMgr().clearRecents();
        GetCubicSDR().getBookmarkMgr().updateActiveList();
        break;
    case PropButton::GoToRange:
        activateRow(sel);
        break;
    case PropButton::UpdateRange: {
        auto it = ranges.find(r.token);
        if (it != ranges.end()) {
            BookmarkRangeEntryPtr entry = it->second;
            deferAction([this, entry]() {
                std::string msg = "Are you sure you want to update the range\n '"
                    + rangeConfirmName(entry) + "' to the active range?";
                openConfirm("Update Range?", msg, [this, entry]() {
                    BookmarkRangeEntryPtr ue = makeActiveRangeEntry();
                    entry->freq = ue->freq;
                    entry->startFreq = ue->startFreq;
                    entry->endFreq = ue->endFreq;
                    GetCubicSDR().getBookmarkMgr().updateActiveList();
                    lastSeededToken.clear();
                });
            });
        }
        break;
    }
    case PropButton::AddRange: {
        BookmarkRangeEntryPtr re = makeActiveRangeEntry();
        std::string name = labelBuf[0] != '\0' ? labelBuf : "Unnamed";
        re->label = std::wstring(name.begin(), name.end());
        GetCubicSDR().getBookmarkMgr().addRange(re);
        hints.focusToken = ptrToken(re.get(), 'g');
        GetCubicSDR().getBookmarkMgr().updateActiveList();
        break;
    }
    case PropButton::ClearRanges: {
        deferAction([]() {
            openConfirm("Clear Ranges?", "Are you sure you want to discard all custom ranges?", []() {
                GetCubicSDR().getBookmarkMgr().clearRanges();
                GetCubicSDR().getBookmarkMgr().updateActiveList();
            });
        });
        break;
    }
    }
}

void BookmarkCanvas::groupMenuItems(const std::string &srcToken) {
    BookmarkNames groupNames;
    GetCubicSDR().getBookmarkMgr().getGroups(groupNames);
    for (size_t g = 0; g < groupNames.size(); g++) {
        if (ImGui::Selectable(groupNames[g].c_str())) {
            bookmarkInto(srcToken, groupNames[g]);
        }
    }
    if (ImGui::Selectable("(New Group..)")) {
        BookmarkNames names;
        GetCubicSDR().getBookmarkMgr().getGroups(names);
        std::string name = "Group " + std::to_string(names.size() + 1);
        GetCubicSDR().getBookmarkMgr().addGroup(name);
        bookmarkInto(srcToken, name);
    }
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
                GetCubicSDR().getBookmarkMgr().addBookmark(group, it->second);
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
                GetCubicSDR().getBookmarkMgr().updateActiveList();
                return;
            }
            if (row.type == ItemType::Recent) {
                auto it = recents.find(srcToken);
                if (it == recents.end()) {
                    return;
                }
                GetCubicSDR().getBookmarkMgr().addBookmark(group, it->second);
                hints.focusToken = srcToken;
                GetCubicSDR().getBookmarkMgr().removeRecent(it->second);
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
                return;
            }
            if (row.type == ItemType::Bookmark) {
                auto it = bookmarks.find(srcToken);
                if (it == bookmarks.end()) {
                    return;
                }
                GetCubicSDR().getBookmarkMgr().moveBookmark(it->second, group);
                hints.focusToken = srcToken;
                GetCubicSDR().getBookmarkMgr().updateBookmarks();
                return;
            }
            return;
        }
    }
}

void BookmarkCanvas::addGroupHere(const std::string &name) {
    GetCubicSDR().getBookmarkMgr().addGroup(name);
    hints.focusToken = "group:" + name;
    GetCubicSDR().getBookmarkMgr().updateBookmarks();
    GetCubicSDR().getBookmarkMgr().updateActiveList();
    doUpdate.store(true);
    labelBuf[0] = '\0';
    committedLabel.clear();
    focusLabelOnce = true;
    labelEpoch++;
}

void BookmarkCanvas::acceptDrop(const BookmarkTree::TreeRow &dst) {
    using namespace BookmarkTree;
    if (!ImGui::BeginDragDropTarget()) {
        return;
    }
    const ImGuiPayload *pl = ImGui::AcceptDragDropPayload("BM_ROW");
    if (pl != nullptr && pl->Data != nullptr) {
        std::string srcToken = (const char *)pl->Data;
        ItemType srcType = ItemType::Branch;
        for (const auto &row : rows) {
            if (row.token == srcToken) {
                srcType = row.type;
                break;
            }
        }
        if (resolveDrop(srcType, dst.type, dst.branch) != DropAction::None) {
            std::string group = dst.group;
            if (group.empty() && dst.type == ItemType::Branch) {
                group = "Unnamed";
            }
            bookmarkInto(srcToken, group);
        }
    }
    ImGui::EndDragDropTarget();
}

void BookmarkCanvas::drawTreeRow(int i, bool &ctxOpen) {
    using namespace BookmarkTree;
    const TreeRow &r = rows[(size_t)i];
    float fs = (float)FontScale::getScaleFactor();
    float stepIndent = kIndent * fs;
    std::string utf8 = wstringToUtf8(r.label);
    ImGui::PushID(r.token.c_str());
    float rowIndent = (float)r.depth * stepIndent;
    if (rowIndent > 0.0f) {
        ImGui::Indent(rowIndent);
    }
    if (r.type == ItemType::Branch || r.type == ItemType::Group) {
        bool branchEmpty = r.expanded && searchBuf[0] == '\0'
            && ((size_t)i + 1 >= rows.size() || rows[(size_t)i + 1].depth <= r.depth);
        ImGui::SetNextItemOpen(r.expanded, ImGuiCond_Always);
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow
            | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_NoTreePushOnOpen
            | ImGuiTreeNodeFlags_SpanFullWidth;
        if (i == sel) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }
        ImGui::TreeNodeEx(utf8.c_str(), flags);
        if (ImGui::IsItemToggledOpen()) {
            if (r.type == ItemType::Branch) {
                branchExpanded[(int)r.branch] = !r.expanded;
            } else {
                GetCubicSDR().getBookmarkMgr().setExpandState(r.group, !r.expanded);
            }
            doUpdate.store(true);
        } else if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            selectRow(i);
        }
        if (r.type == ItemType::Branch && r.branch == Branch::Bookmarks) {
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                selectRow(i);
            }
            if (ImGui::BeginPopupContextItem("##bmctx")) {
                ctxOpen = true;
                if (ImGui::MenuItem("Add Group")) {
                    std::string name = "Group " + std::to_string(rows.size() + 1);
                    deferAction([this, name]() { addGroupHere(name); });
                }
                ImGui::EndPopup();
            }
            acceptDrop(r);
        } else if (r.type == ItemType::Branch && r.branch == Branch::Ranges) {
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                selectRow(i);
            }
            if (ImGui::BeginPopupContextItem("##bmrowctx")) {
                ctxOpen = true;
                if (ImGui::MenuItem(buttonLabel(PropButton::AddRange, r.type).c_str())) {
                    selectRow(i);
                    pressButton(PropButton::AddRange);
                }
                if (ImGui::MenuItem(buttonLabel(PropButton::ClearRanges, r.type).c_str())) {
                    selectRow(i);
                    pressButton(PropButton::ClearRanges);
                }
                ImGui::EndPopup();
            }
        } else if (r.type == ItemType::Branch && r.branch == Branch::Recent) {
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                selectRow(i);
            }
            if (ImGui::BeginPopupContextItem("##bmrowctx")) {
                ctxOpen = true;
                if (ImGui::MenuItem(buttonLabel(PropButton::ClearRecents, r.type).c_str())) {
                    selectRow(i);
                    pressButton(PropButton::ClearRecents);
                }
                ImGui::EndPopup();
            }
        } else if (r.type == ItemType::Group) {
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                selectRow(i);
            }
            if (ImGui::BeginPopupContextItem("##bmrowctx")) {
                ctxOpen = true;
                if (ImGui::MenuItem("Rename")) {
                    selectRow(i);
                    focusLabelOnce = true;
                }
                if (ImGui::MenuItem(buttonLabel(PropButton::RemoveGroup, r.type).c_str())) {
                    selectRow(i);
                    removeRow(i);
                }
                ImGui::EndPopup();
            }
            acceptDrop(r);
        }
        if (branchEmpty) {
            const RGBA4f &emptyText = ThemeMgr::mgr.currentTheme->text;
            ImU32 dimEmpty = packColor(emptyText.r * 0.65f, emptyText.g * 0.65f, emptyText.b * 0.65f);
            ImGui::Indent(stepIndent);
            ImGui::PushStyleColor(ImGuiCol_Text, dimEmpty);
            ImGui::TextUnformatted("(empty)");
            ImGui::PopStyleColor();
            ImGui::Unindent(stepIndent);
        }
    } else {
        ImGuiTreeNodeFlags leafFlags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen
            | ImGuiTreeNodeFlags_SpanFullWidth;
        if (i == sel) {
            leafFlags |= ImGuiTreeNodeFlags_Selected;
        }
        float dotCx = 0.0f;
        if (r.recording) {
            dotCx = ImGui::GetCursorScreenPos().x + 7.0f * fs;
        }
        float labelX = ImGui::GetCursorScreenPos().x;
        ImGui::TreeNodeEx(utf8.c_str(), leafFlags);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
            selectRow(i);
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            activateRow(i);
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            selectRow(i);
        }
        if (ImGui::BeginPopupContextItem("##bmrowctx")) {
            ctxOpen = true;
            if (r.type == ItemType::Active) {
                if (ImGui::BeginMenu(buttonLabel(PropButton::GroupChoice, r.type).c_str())) {
                    groupMenuItems(r.token);
                    ImGui::EndMenu();
                }
                PropButton recButton =
                    r.recording ? PropButton::StopRecording : PropButton::StartRecording;
                if (ImGui::MenuItem(buttonLabel(recButton, r.type).c_str())) {
                    selectRow(i);
                    pressButton(recButton);
                }
                if (ImGui::MenuItem("Rename")) {
                    selectRow(i);
                    focusLabelOnce = true;
                }
                if (ImGui::MenuItem(buttonLabel(PropButton::RemoveActive, r.type).c_str())) {
                    selectRow(i);
                    removeRow(i);
                }
            } else if (r.type == ItemType::Bookmark) {
                if (ImGui::MenuItem(buttonLabel(PropButton::ActivateBookmark, r.type).c_str())) {
                    activateRow(i);
                }
                if (ImGui::BeginMenu(buttonLabel(PropButton::GroupChoice, r.type).c_str())) {
                    groupMenuItems(r.token);
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem("Rename")) {
                    selectRow(i);
                    focusLabelOnce = true;
                }
                if (ImGui::MenuItem(buttonLabel(PropButton::RemoveBookmark, r.type).c_str())) {
                    selectRow(i);
                    removeRow(i);
                }
            } else if (r.type == ItemType::Recent) {
                if (ImGui::MenuItem(buttonLabel(PropButton::ActivateRecent, r.type).c_str())) {
                    activateRow(i);
                }
                if (ImGui::BeginMenu(buttonLabel(PropButton::GroupChoice, r.type).c_str())) {
                    groupMenuItems(r.token);
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem("Rename")) {
                    selectRow(i);
                    focusLabelOnce = true;
                }
                if (ImGui::MenuItem(buttonLabel(PropButton::RemoveRecent, r.type).c_str())) {
                    selectRow(i);
                    removeRow(i);
                }
            } else if (r.type == ItemType::Range) {
                if (ImGui::MenuItem(buttonLabel(PropButton::GoToRange, r.type).c_str())) {
                    activateRow(i);
                }
                if (ImGui::MenuItem(buttonLabel(PropButton::UpdateRange, r.type).c_str())) {
                    selectRow(i);
                    pressButton(PropButton::UpdateRange);
                }
                if (ImGui::MenuItem("Rename")) {
                    selectRow(i);
                    focusLabelOnce = true;
                }
                if (ImGui::MenuItem(buttonLabel(PropButton::RemoveRange, r.type).c_str())) {
                    selectRow(i);
                    removeRow(i);
                }
            }
            ImGui::EndPopup();
        }
        if (r.recording) {
            ImDrawList *rdl = ImGui::GetWindowDrawList();
            ImVec2 rmin = ImGui::GetItemRectMin();
            ImVec2 rmax = ImGui::GetItemRectMax();
            long long timeMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::high_resolution_clock::now().time_since_epoch())
                                   .count();
            float blend = ModeSelector::pulseBlend(ModeSelector::pulsePhaseAt(timeMs));
            int alpha = (int)(90.0f + 165.0f * blend);
            rdl->AddCircleFilled(ImVec2(dotCx, (rmin.y + rmax.y) * 0.5f), 4.0f * fs,
                IM_COL32(255, 60, 60, alpha));
        }
        std::string suffix = freqFor(r.token, r.type);
        if (!suffix.empty()) {
            ImVec2 rmin = ImGui::GetItemRectMin();
            ImVec2 rmax = ImGui::GetItemRectMax();
            ImVec2 labelSize = ImGui::CalcTextSize(utf8.c_str());
            ImVec2 suffixSize = ImGui::CalcTextSize(suffix.c_str());
            float gap = 24.0f * fs;
            float rightPad = 22.0f * fs;
            if (labelX + labelSize.x + gap + suffixSize.x + rightPad <= rmax.x) {
                const RGBA4f &text = ThemeMgr::mgr.currentTheme->text;
                ImU32 dimSuffix = packColor(text.r * 0.65f, text.g * 0.65f, text.b * 0.65f);
                float ty = (rmin.y + rmax.y - suffixSize.y) * 0.5f;
                ImGui::GetWindowDrawList()->AddText(
                    ImVec2(rmax.x - suffixSize.x - rightPad, ty), dimSuffix, suffix.c_str());
            }
        }
        if (dragSourceAllowed(r.type) && ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("BM_ROW", r.token.c_str(), r.token.size() + 1);
            ImGui::TextUnformatted(utf8.c_str());
            ImGui::EndDragDropSource();
        }
        if (r.type == ItemType::Bookmark) {
            acceptDrop(r);
        }
    }
    if (jumpToSel && i == sel) {
        ImGui::SetScrollHereY(0.5f);
        jumpToSel = false;
    }
    if (rowIndent > 0.0f) {
        ImGui::Unindent(rowIndent);
    }
    ImGui::PopID();
}

void BookmarkCanvas::drawView(const BgfxEdges &edges, float /*mx*/, float my) {
    using namespace BookmarkTree;
    ImVec2 origin;
    ImVec2 wsize;
    ImDrawList *dl = nullptr;
    beginPanelView("Bookmarks", origin, wsize, dl,
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const RGBA4f &bg = ThemeMgr::mgr.currentTheme->generalBackground;
    const RGBA4f &text = ThemeMgr::mgr.currentTheme->text;
    const RGBA4f &uiBrd = ThemeMgr::mgr.currentTheme->uiBorder;
    const RGBA4f &uiBtn = ThemeMgr::mgr.currentTheme->uiButton;
    ImU32 bgCol = packColor(bg.r, bg.g, bg.b);
    ImU32 lineCol = packColor(uiBrd.r, uiBrd.g, uiBrd.b);
    ImU32 dimCol = packColor(text.r * 0.65f, text.g * 0.65f, text.b * 0.65f);

    float fs = (float)FontScale::getScaleFactor();
    float fontPx = kFontPx * fs;
    float treeBarH = 24.0f * fs;
    float searchRowH = kSearchH * fs;
    float searchH = searchRowH + treeBarH;
    float btnH = kBtnH * fs;
    float padX = 8.0f * fs;
    float ox = origin.x;
    float oy = origin.y;
    float w = wsize.x;
    float h = wsize.y;

    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), bgCol);

    float ly = my - oy;
    bool inPanel = isMouseInView();
    if (collapsed) {
        ImU32 headerCol = packColor(uiBtn.r, uiBtn.g, uiBtn.b);
        ImU32 textCol = packColor(text.r, text.g, text.b);
        dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), headerCol);
        float triCx = ox + 11.0f * fs;
        float triCy = oy + 12.0f * fs;
        dl->AddTriangleFilled(ImVec2(triCx - 4.0f, triCy - 5.0f), ImVec2(triCx - 4.0f, triCy + 5.0f),
            ImVec2(triCx + 4.0f, triCy), textCol);
        drawVerticalText(dl, "Bookmarks", ox + 7.0f * fs, oy + 24.0f * fs, fontPx, textCol);
        if (edges.leftPressed && inPanel) {
            collapsed = false;
        }
        endPanelView();
        return;
    }
    if (edges.leftPressed && inPanel && ly >= 0.0f && ly < treeBarH) {
        collapsed = !collapsed;
    }

    ImGui::PushFont(imguiSansFont(), fontPx);
    int themeColors = pushUiThemeColors();
    bool anyHand = false;
    bool anyText = false;
    bool comboOpen = false;
    bool ctxOpen = false;
    bool escNow = false;
    for (int i = 0; i < edges.numKeys; i++) {
        if (edges.keys[i] == EditKey::Escape) {
            escNow = true;
        }
    }

    auto countLeaves = [&]() {
        int count = 0;
        for (size_t i = 0; i < rows.size(); i++) {
            if (isLeafRow(rows[i].type)) {
                count++;
            }
        }
        return count;
    };
    int n = (int)rows.size();
    int leafCount = countLeaves();
    bool searching = searchBuf[0] != '\0';
    bool searchHasText = searching;
    float clearW = searchRowH - 8.0f * fs;
    ImGui::SetCursorPos(ImVec2(padX, treeBarH + 4.0f * fs));
    ImGui::SetNextItemWidth(w - 2.0f * padX - clearW - 4.0f * fs);
    ImGui::PushID(searchEpoch);
    bool searchDone = ImGui::InputTextWithHint("##bmsearch", "Search..", searchBuf, sizeof(searchBuf),
        ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
    searchActive = ImGui::IsItemActive() || ImGui::IsItemFocused();
    if (searchDone) {
        for (int i = 0; i < n; i++) {
            if (isLeafRow(rows[(size_t)i].type)) {
                selectRow(i);
                jumpToSel = true;
                break;
            }
        }
    }
    if (ImGui::IsItemHovered()) {
        anyText = true;
    }
    if (searchActive && !anyOverlayOpen() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        std::strncpy(searchBuf, lastSearch.c_str(), sizeof(searchBuf) - 1);
        searchBuf[sizeof(searchBuf) - 1] = '\0';
        searchEpoch++;
    }
    ImGui::PopID();
    ImGui::SetCursorPos(ImVec2(w - padX - clearW, treeBarH + 4.0f * fs));
    ImGui::BeginDisabled(!searchHasText);
    if (ImGui::Button("\xc3\x97", ImVec2(clearW, 0.0f))) {
        searchBuf[0] = '\0';
        searchEpoch++;
    }
    ImGui::EndDisabled();
    if (searchHasText && ImGui::IsItemHovered()) {
        anyHand = true;
    }
    if (searchBuf != lastSearch) {
        lastSearch = searchBuf;
        rebuild();
        n = (int)rows.size();
        leafCount = countLeaves();
    }
    const TreeRow *selPtr = nullptr;
    if (sel >= 0 && sel < n) {
        selPtr = &rows[(size_t)sel];
    }

    PropsFields fields;
    std::string titleText;
    float barH = 0.0f;
    float labelOff = 0.0f;
    float freqOff = 0.0f;
    float bwOff = 0.0f;
    float modeOff = 0.0f;
    float btnOff = 0.0f;
    ButtonRect rects[4];
    int nBtn = 0;
    float frameH = ImGui::GetFrameHeight();
    float editH = frameH + 6.0f * fs;
    float propsH = 0.0f;
    if (selPtr != nullptr) {
        fields = propsFieldsFor(selPtr->type, selPtr->branch);
        if (selPtr->type == ItemType::Branch) {
            titleText = branchName(selPtr->branch);
        } else if (selPtr->type == ItemType::Active) {
            titleText = "Active";
        } else if (selPtr->type == ItemType::Bookmark) {
            titleText = "Bookmark";
        } else if (selPtr->type == ItemType::Recent) {
            titleText = "Recent";
        } else if (selPtr->type == ItemType::Group) {
            titleText = "Group";
        } else if (selPtr->type == ItemType::Range) {
            titleText = "Range";
        } else if (selPtr->type == ItemType::Band) {
            titleText = "Band";
        }
        barH = 24.0f * fs;
        float y = barH + 6.0f * fs;
        if (fields.showLabel) {
            labelOff = y;
            y += frameH + 6.0f * fs;
        }
        if (fields.showFreq) {
            freqOff = y;
            y += editH;
        }
        if (fields.showBw) {
            bwOff = y;
            y += editH;
        }
        if (fields.showMode) {
            modeOff = y;
            y += editH;
        }
        std::vector<PropButton> buttons = buttonsFor(selPtr->type, selPtr->branch, selPtr->recording);
        nBtn = layoutButtons(buttons, selPtr->type, 8.0f * fs, w - 16.0f * fs, fontPx, rects, 4);
        int btnRows = 0;
        for (int i = 0; i < nBtn; i++) {
            if (rects[i].row + 1 > btnRows) {
                btnRows = rects[i].row + 1;
            }
        }
        btnOff = y;
        propsH = y + (float)btnRows * (btnH + 6.0f * fs) + 6.0f * fs;
    }
    float pTop = h - propsH;

    ImU32 treeBarFill = packColor(uiBtn.r, uiBtn.g, uiBtn.b);
    ImU32 treeBarInk = packColor(text.r, text.g, text.b);
    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + treeBarH), treeBarFill);
    float treeTriCx = ox + 12.0f * fs;
    float treeTriCy = oy + treeBarH * 0.5f;
    dl->AddTriangleFilled(ImVec2(treeTriCx - 5.0f, treeTriCy - 3.0f), ImVec2(treeTriCx + 5.0f, treeTriCy - 3.0f),
        ImVec2(treeTriCx, treeTriCy + 4.0f), treeBarInk);
    float treeTitleH = ImGui::GetTextLineHeight();
    dl->AddText(ImVec2(ox + 24.0f * fs, oy + (treeBarH - treeTitleH) * 0.5f), treeBarInk, "Bookmarks");
    dl->AddLine(ImVec2(ox, oy + searchH), ImVec2(ox + w, oy + searchH), lineCol);
    float treeTop = searchH + 2.0f * fs;
    float treeH = pTop - 2.0f * fs - treeTop;
    if (treeH > 0.0f) {
        ImGui::SetCursorPos(ImVec2(0.0f, treeTop));
        if (ImGui::BeginChild("##bmtree", ImVec2(w, treeH), ImGuiChildFlags_None)) {
            if (searching && leafCount == 0) {
                std::string emptyMsg = "No matches for '" + std::string(searchBuf) + "'.";
                ImVec2 emptySize = ImGui::CalcTextSize(emptyMsg.c_str());
                ImGui::SetCursorPos(ImVec2(
                    (w - emptySize.x) * 0.5f > padX ? (w - emptySize.x) * 0.5f : padX,
                    treeH * 0.4f));
                ImGui::PushStyleColor(ImGuiCol_Text, dimCol);
                ImGui::TextUnformatted(emptyMsg.c_str());
                ImGui::PopStyleColor();
            } else {
                ImGui::SetCursorPosX(padX);
                if (ImGui::BeginChild(
                        "##bmrows", ImVec2(w - 2.0f * padX, 0.0f), ImGuiChildFlags_AutoResizeY)) {
                    for (int i = 0; i < n; i++) {
                        drawTreeRow(i, ctxOpen);
                    }
                }
                ImGui::EndChild();
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered()
                    && !ImGui::IsAnyItemHovered()) {
                    selectRow(-1);
                }
            }
        }
        ImGui::EndChild();
    }

    if (selPtr != nullptr) {
        dl->AddLine(ImVec2(ox, oy + pTop), ImVec2(ox + w, oy + pTop), lineCol);
        float titleH = ImGui::GetTextLineHeight();
        ImU32 barFill = packColor(uiBtn.r, uiBtn.g, uiBtn.b);
        ImU32 barInk = packColor(text.r, text.g, text.b);
        dl->AddRectFilled(ImVec2(ox, oy + pTop), ImVec2(ox + w, oy + pTop + barH), barFill);
        float titleX = ox + padX;
        float titleY = oy + pTop + (barH - titleH) * 0.5f;
        dl->AddText(ImVec2(titleX, titleY), barInk, titleText.c_str());
    }
    if (selPtr != nullptr && fields.showLabel) {
        float labelY = pTop + labelOff;
        ImGui::SetCursorPos(ImVec2(padX, labelY + 2.0f * fs));
        ImGui::PushStyleColor(ImGuiCol_Text, dimCol);
        ImGui::TextUnformatted("Label");
        ImGui::PopStyleColor();
        ImGui::SetCursorPos(ImVec2(68.0f * fs, labelY));
        ImGui::SetNextItemWidth(w - 68.0f * fs - padX);
        if (focusLabelOnce) {
            if (!anyOverlayOpen()) {
                ImGui::SetKeyboardFocusHere();
            }
            focusLabelOnce = false;
        }
        ImGui::PushID(labelEpoch);
        bool done =
            ImGui::InputText("##bmlabel", labelBuf, sizeof(labelBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        labelEditing = ImGui::IsItemActive() || ImGui::IsItemFocused();
        if (ImGui::IsItemHovered()) {
            anyText = true;
        }
        if (done || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
            commitLabel();
        }
        if (labelEditing && !anyOverlayOpen() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            std::strncpy(labelBuf, committedLabel.c_str(), sizeof(labelBuf) - 1);
            labelBuf[sizeof(labelBuf) - 1] = '\0';
            labelEpoch++;
        }
        ImGui::PopID();
    } else {
        labelEditing = false;
        focusLabelOnce = false;
    }
    if (selPtr != nullptr && fields.showFreq) {
        float vy = pTop + freqOff;
        ImGui::SetCursorPos(ImVec2(padX, vy + 1.0f * fs));
        ImGui::PushStyleColor(ImGuiCol_Text, dimCol);
        ImGui::TextUnformatted(selPtr->type == ItemType::Range ? "Start" : "Freq");
        ImGui::PopStyleColor();
        ImGui::SetCursorPos(ImVec2(68.0f * fs, vy));
        ImGui::SetNextItemWidth(w - 68.0f * fs - padX);
        ImGui::PushID(freqEpoch);
        bool freqDone = ImGui::InputText(
            "##bmfreq", freqBuf, sizeof(freqBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        freqEditing = ImGui::IsItemActive() || ImGui::IsItemFocused();
        if (ImGui::IsItemHovered()) {
            anyText = true;
        }
        if (freqDone || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
            commitFreq();
        }
        if (freqEditing && !anyOverlayOpen() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            std::strncpy(freqBuf, committedFreq.c_str(), sizeof(freqBuf) - 1);
            freqBuf[sizeof(freqBuf) - 1] = '\0';
            freqEpoch++;
        }
        ImGui::PopID();
    } else {
        freqEditing = false;
    }
    if (selPtr != nullptr && fields.showBw) {
        float vy = pTop + bwOff;
        ImGui::SetCursorPos(ImVec2(padX, vy + 1.0f * fs));
        ImGui::PushStyleColor(ImGuiCol_Text, dimCol);
        ImGui::TextUnformatted(selPtr->type == ItemType::Range ? "End" : "BW");
        ImGui::PopStyleColor();
        ImGui::SetCursorPos(ImVec2(68.0f * fs, vy));
        ImGui::SetNextItemWidth(w - 68.0f * fs - padX);
        ImGui::PushID(bwEpoch);
        bool bwDone = ImGui::InputText(
            "##bmbw", bwBuf, sizeof(bwBuf), ImGuiInputTextFlags_EnterReturnsTrue);
        bwEditing = ImGui::IsItemActive() || ImGui::IsItemFocused();
        if (ImGui::IsItemHovered()) {
            anyText = true;
        }
        if (bwDone || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
            commitBw();
        }
        if (bwEditing && !anyOverlayOpen() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            std::strncpy(bwBuf, committedBw.c_str(), sizeof(bwBuf) - 1);
            bwBuf[sizeof(bwBuf) - 1] = '\0';
            bwEpoch++;
        }
        ImGui::PopID();
    } else {
        bwEditing = false;
    }
    if (selPtr != nullptr && fields.showMode) {
        float vy = pTop + modeOff;
        ImGui::SetCursorPos(ImVec2(padX, vy + 1.0f * fs));
        ImGui::PushStyleColor(ImGuiCol_Text, dimCol);
        ImGui::TextUnformatted("Type");
        ImGui::PopStyleColor();
        ImGui::SetCursorPos(ImVec2(68.0f * fs, vy + 1.0f * fs));
        if (selPtr->type == ItemType::Bookmark || selPtr->type == ItemType::Recent) {
            ImGui::SetCursorPos(ImVec2(68.0f * fs, vy));
            ImGui::SetNextItemWidth(w - 68.0f * fs - padX);
            std::string preview = modeFor(selPtr->token, selPtr->type);
            if (ImGui::BeginCombo("##bmmode", preview.c_str())) {
                comboOpen = true;
                const std::vector<std::string> &modes = DemodMarkers::demodTypeList();
                for (size_t m = 0; m < modes.size(); m++) {
                    bool isCurrent = preview == modes[m];
                    if (ImGui::Selectable(modes[m].c_str(), isCurrent)) {
                        commitMode(modes[m]);
                    }
                    if (isCurrent) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered()) {
                anyHand = true;
            }
        } else {
            ImGui::TextUnformatted(modeFor(selPtr->token, selPtr->type).c_str());
        }
    }

    float btnBaseY = pTop + btnOff;
    for (int i = 0; i < nBtn; i++) {
        float by = btnBaseY + (float)rects[i].row * (btnH + 6.0f * fs);
        ImGui::SetCursorPos(ImVec2(rects[i].x0, by));
        if (rects[i].id == PropButton::GroupChoice && selPtr != nullptr) {
            ImGui::SetNextItemWidth(rects[i].x1 - rects[i].x0);
            std::string preview = buttonLabel(PropButton::GroupChoice, selPtr->type);
            float comboPadY = (btnH - ImGui::GetTextLineHeight()) * 0.5f;
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                ImVec2(ImGui::GetStyle().FramePadding.x, comboPadY > 0.0f ? comboPadY : 0.0f));
            if (ImGui::BeginCombo("##bmgroup", preview.c_str())) {
                comboOpen = true;
                ImGui::Selectable(preview.c_str(), false, ImGuiSelectableFlags_Disabled);
                groupMenuItems(selPtr->token);
                ImGui::EndCombo();
            }
            ImGui::PopStyleVar();
            if (ImGui::IsItemHovered()) {
                anyHand = true;
            }
        } else if (selPtr != nullptr) {
            std::string label = buttonLabel(rects[i].id, selPtr->type);
            if (ImGui::Button(label.c_str(), ImVec2(rects[i].x1 - rects[i].x0, btnH))) {
                pressButton(rects[i].id);
            }
            if (ImGui::IsItemHovered()) {
                anyHand = true;
            }
        }
    }

    if (!searchActive && !labelEditing && !freqEditing && !bwEditing && !comboOpen && !ctxOpen) {
        for (int i = 0; i < edges.numKeys; i++) {
            if (edges.keys[i] == EditKey::Delete) {
                removeRow(sel);
            } else if (edges.keys[i] == EditKey::Enter) {
                activateRow(sel);
            }
        }
    }

    if (anyHand) {
        requestCursor(SHELL_CURSOR_HAND);
    } else if (anyText) {
        requestCursor(SHELL_CURSOR_IBEAM);
    } else {
        requestCursor(SHELL_CURSOR_ARROW);
    }
    ImGui::PopStyleColor(themeColors);
    ImGui::PopFont();
    endPanelView();
}
