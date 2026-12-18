// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <map>
#include <vector>

namespace SizerLayout {

constexpr float DIVIDER_GAP = 1.0f;

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct Node {
    bool isSplit = false;
    bool vertical = true;
    float frac = 0.5f;
    float minFirst = 40.0f;
    float minSecond = 40.0f;
    float fixedFirst = -1.0f;
    float fixedSecond = -1.0f;
    bool hidden = false;
    int panel = -1;
    int first = -1;
    int second = -1;
};

class Layout {
public:
    int addPanel(int panelId) {
        Node node;
        node.panel = panelId;
        nodes.push_back(node);
        return (int)nodes.size() - 1;
    }

    int addSplit(bool vertical, int first, int second, float frac) {
        Node node;
        node.isSplit = true;
        node.vertical = vertical;
        node.frac = frac;
        node.first = first;
        node.second = second;
        nodes.push_back(node);
        return (int)nodes.size() - 1;
    }

    void setRoot(int id) {
        root = id;
    }

    float getFrac(int id) const {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return -1.0f;
        }
        return nodes[(size_t)id].frac;
    }

    bool isVertical(int id) const {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return true;
        }
        return nodes[(size_t)id].vertical;
    }

    bool isFixed(int id) const {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return false;
        }
        return nodes[(size_t)id].fixedFirst >= 0.0f || nodes[(size_t)id].fixedSecond >= 0.0f;
    }

    bool setFixed(int id, float firstPx) {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return false;
        }
        nodes[(size_t)id].fixedFirst = firstPx;
        return true;
    }

    bool setFixedSecond(int id, float secondPx) {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return false;
        }
        nodes[(size_t)id].fixedSecond = secondPx;
        return true;
    }

    bool clearFixed(int id) {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return false;
        }
        nodes[(size_t)id].fixedFirst = -1.0f;
        nodes[(size_t)id].fixedSecond = -1.0f;
        return true;
    }

    bool setSplitMins(int id, float minFirst, float minSecond) {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return false;
        }
        nodes[(size_t)id].minFirst = minFirst;
        nodes[(size_t)id].minSecond = minSecond;
        return true;
    }

    bool setPanelVisible(int panelId, bool visible) {
        for (size_t i = 0; i < nodes.size(); i++) {
            if (!nodes[i].isSplit && nodes[i].panel == panelId) {
                nodes[i].hidden = !visible;
                return true;
            }
        }
        return false;
    }

    bool panelVisible(int panelId) const {
        for (size_t i = 0; i < nodes.size(); i++) {
            if (!nodes[i].isSplit && nodes[i].panel == panelId) {
                return !nodes[i].hidden;
            }
        }
        return false;
    }

    std::vector<int> splitIds() const {
        std::vector<int> ids;
        for (size_t i = 0; i < nodes.size(); i++) {
            if (nodes[i].isSplit) {
                ids.push_back((int)i);
            }
        }
        return ids;
    }

    bool splitActive(int id) const {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return false;
        }
        const Node &node = nodes[(size_t)id];
        return subtreeVisible(node.first) && subtreeVisible(node.second);
    }

    bool setFrac(int id, float frac) {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return false;
        }
        if (frac < 0.0f) {
            frac = 0.0f;
        }
        if (frac > 1.0f) {
            frac = 1.0f;
        }
        nodes[(size_t)id].frac = frac;
        return true;
    }

    std::map<int, Rect> layout(const Rect &container) {
        std::map<int, Rect> out;
        splitRects.clear();
        splitFirst.clear();
        if (root >= 0 && root < (int)nodes.size()) {
            compute(root, container, out);
        }
        return out;
    }

    bool drag(int id, float posPx) {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
            return false;
        }
        if (nodes[(size_t)id].fixedFirst >= 0.0f || nodes[(size_t)id].fixedSecond >= 0.0f) {
            return false;
        }
        auto it = splitRects.find(id);
        if (it == splitRects.end()) {
            return false;
        }
        const Rect &r = it->second;
        const Node &node = nodes[(size_t)id];
        float span = node.vertical ? r.w : r.h;
        float origin = node.vertical ? r.x : r.y;
        float avail = span - DIVIDER_GAP;
        if (avail <= 0.0f) {
            return false;
        }
        float lo = node.minFirst;
        float hi = avail - node.minSecond;
        if (hi < lo) {
            return false;
        }
        float pos = posPx - origin;
        if (pos < lo) {
            pos = lo;
        }
        if (pos > hi) {
            pos = hi;
        }
        nodes[(size_t)id].frac = pos / avail;
        return true;
    }

    Rect splitRect(int id) const {
        auto it = splitRects.find(id);
        if (it == splitRects.end()) {
            return Rect();
        }
        return it->second;
    }

    float splitFirstPx(int id) const {
        auto it = splitFirst.find(id);
        if (it == splitFirst.end()) {
            return 0.0f;
        }
        return it->second;
    }

private:
    bool subtreeVisible(int id) const {
        if (id < 0 || id >= (int)nodes.size()) {
            return false;
        }
        const Node &node = nodes[(size_t)id];
        if (!node.isSplit) {
            return !node.hidden;
        }
        return subtreeVisible(node.first) || subtreeVisible(node.second);
    }

    void compute(int id, const Rect &r, std::map<int, Rect> &out) {
        const Node &node = nodes[(size_t)id];
        if (!node.isSplit) {
            if (node.panel >= 0 && !node.hidden) {
                out[node.panel] = r;
            }
            return;
        }
        splitRects[id] = r;
        bool firstVisible = subtreeVisible(node.first);
        bool secondVisible = subtreeVisible(node.second);
        float span = node.vertical ? r.w : r.h;
        if (!firstVisible || !secondVisible) {
            splitFirst[id] = firstVisible ? span : 0.0f;
            int survivor = firstVisible ? node.first : node.second;
            if (survivor >= 0 && survivor < (int)nodes.size() && (firstVisible || secondVisible)) {
                compute(survivor, r, out);
            }
            return;
        }
        float avail = span - DIVIDER_GAP;
        if (avail < 0.0f) {
            avail = 0.0f;
        }
        float firstPx = node.frac * avail;
        if (node.fixedFirst >= 0.0f) {
            firstPx = node.fixedFirst;
        } else if (node.fixedSecond >= 0.0f) {
            firstPx = avail - node.fixedSecond;
        } else {
            if (firstPx < node.minFirst) {
                firstPx = node.minFirst;
            }
            if (avail - firstPx < node.minSecond) {
                firstPx = avail - node.minSecond;
            }
        }
        if (firstPx < 0.0f) {
            firstPx = 0.0f;
        }
        if (firstPx > avail) {
            firstPx = avail;
        }
        splitFirst[id] = firstPx;
        Rect a = r;
        Rect b = r;
        if (node.vertical) {
            a.w = firstPx;
            b.x = r.x + firstPx + DIVIDER_GAP;
            b.w = r.w - firstPx - DIVIDER_GAP;
        } else {
            a.h = firstPx;
            b.y = r.y + firstPx + DIVIDER_GAP;
            b.h = r.h - firstPx - DIVIDER_GAP;
        }
        if (node.first >= 0 && node.first < (int)nodes.size()) {
            compute(node.first, a, out);
        }
        if (node.second >= 0 && node.second < (int)nodes.size()) {
            compute(node.second, b, out);
        }
    }

    std::vector<Node> nodes;
    int root = -1;
    std::map<int, Rect> splitRects;
    std::map<int, float> splitFirst;
};

} // namespace SizerLayout
