// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <map>
#include <vector>

namespace SizerLayout {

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
        if (root >= 0 && root < (int)nodes.size()) {
            compute(root, container, out);
        }
        return out;
    }

    bool drag(int id, float posPx) {
        if (id < 0 || id >= (int)nodes.size() || !nodes[(size_t)id].isSplit) {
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
        if (span <= 0.0f) {
            return false;
        }
        float lo = node.minFirst;
        float hi = span - node.minSecond;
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
        nodes[(size_t)id].frac = pos / span;
        return true;
    }

    Rect splitRect(int id) const {
        auto it = splitRects.find(id);
        if (it == splitRects.end()) {
            return Rect();
        }
        return it->second;
    }

private:
    void compute(int id, const Rect &r, std::map<int, Rect> &out) {
        const Node &node = nodes[(size_t)id];
        if (!node.isSplit) {
            if (node.panel >= 0) {
                out[node.panel] = r;
            }
            return;
        }
        splitRects[id] = r;
        float span = node.vertical ? r.w : r.h;
        float firstPx = node.frac * span;
        if (firstPx < node.minFirst) {
            firstPx = node.minFirst;
        }
        if (span - firstPx < node.minSecond) {
            firstPx = span - node.minSecond;
        }
        if (firstPx < 0.0f) {
            firstPx = 0.0f;
        }
        Rect a = r;
        Rect b = r;
        if (node.vertical) {
            a.w = firstPx;
            b.x = r.x + firstPx;
            b.w = r.w - firstPx;
        } else {
            a.h = firstPx;
            b.y = r.y + firstPx;
            b.h = r.h - firstPx;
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
};

} // namespace SizerLayout
