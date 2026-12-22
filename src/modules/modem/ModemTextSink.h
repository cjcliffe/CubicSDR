// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

// Unconditional per-demodulator text sink: the standard output any
// modem (analog or digital) writes decoded text through. The DSP
// thread appends under a mutex; the UI thread reads snapshots.
// Content presence drives pinned-popup visibility; output is live
// data with no persistence.
struct DemodCardRow {
    std::string label;
    std::string value;

    bool operator==(const DemodCardRow &other) const {
        return label == other.label && value == other.value;
    }
};

struct DemodCard {
    std::string title;
    std::string body;
    std::vector<DemodCardRow> rows;

    bool empty() const {
        return title.empty() && body.empty() && rows.empty();
    }

    bool operator==(const DemodCard &other) const {
        return title == other.title && body == other.body && rows == other.rows;
    }

    bool operator!=(const DemodCard &other) const {
        return !(*this == other);
    }

    std::string flatten() const {
        std::string out;
        if (!title.empty()) {
            out += title;
            out += '\n';
        }
        if (!body.empty()) {
            out += body;
            out += '\n';
        }
        for (size_t i = 0; i < rows.size(); i++) {
            if (!rows[i].label.empty()) {
                out += rows[i].label;
                out += ": ";
            }
            out += rows[i].value;
            out += '\n';
        }
        return out;
    }
};

struct DemodSinkConfig {
    size_t maxLines = 100;
    bool clearBeforeWrite = false;
    bool keepHistory = false;
    size_t historyCap = 200;
    // Decoders whose text outlives a retune keep it; the generation
    // still bumps so they restart their decode state.
    bool clearOnRetune = true;
};

struct DemodHistoryEntry {
    unsigned long long seq = 0;
    std::string text;
};

struct DemodSinkSnapshot {
    std::vector<std::string> lines;
    DemodCard card;
    bool hasContent = false;
};

class DemodTextSink {
public:
    DemodTextSink() = default;

    void configure(const DemodSinkConfig &config) {
        std::lock_guard<std::mutex> lock(busy);
        cfg = config;
        trimLocked();
    }

    void writeLine(const std::string &line) {
        std::lock_guard<std::mutex> lock(busy);
        if (cfg.clearBeforeWrite) {
            lines.clear();
        }
        lines.push_back(line);
        trimLinesLocked();
        rev++;
    }

    void writeCard(const DemodCard &card) {
        std::lock_guard<std::mutex> lock(busy);
        current = card;
        rev++;
    }

    void writeHistory(const std::string &text) {
        std::lock_guard<std::mutex> lock(busy);
        if (!cfg.keepHistory || text.empty()) {
            return;
        }
        if (!hist.empty() && hist.back().text == text) {
            return;
        }
        DemodHistoryEntry entry;
        entry.seq = nextSeq++;
        entry.text = text;
        hist.push_back(entry);
        while (hist.size() > cfg.historyCap) {
            hist.erase(hist.begin());
        }
        rev++;
    }

    void writeHistorySeparator() {
        std::lock_guard<std::mutex> lock(busy);
        if (!cfg.keepHistory) {
            return;
        }
        if (!hist.empty() && hist.back().text.empty()) {
            return;
        }
        DemodHistoryEntry entry;
        entry.seq = nextSeq++;
        hist.push_back(entry);
        while (hist.size() > cfg.historyCap) {
            hist.erase(hist.begin());
        }
        rev++;
    }

    void clear() {
        std::lock_guard<std::mutex> lock(busy);
        clearLocked();
    }

    void retune() {
        std::lock_guard<std::mutex> lock(busy);
        if (cfg.clearOnRetune) {
            clearLocked();
        } else {
            gen++;
            rev++;
        }
    }

    unsigned long long generation() const {
        std::lock_guard<std::mutex> lock(busy);
        return gen;
    }

    unsigned long long revision() const {
        std::lock_guard<std::mutex> lock(busy);
        return rev;
    }

    bool historyAllowed() const {
        std::lock_guard<std::mutex> lock(busy);
        return cfg.keepHistory;
    }

    bool hasContent() const {
        std::lock_guard<std::mutex> lock(busy);
        return !lines.empty() || !current.empty();
    }

    DemodSinkSnapshot snapshot() const {
        std::lock_guard<std::mutex> lock(busy);
        DemodSinkSnapshot snap;
        snap.lines = lines;
        snap.card = current;
        snap.hasContent = !lines.empty() || !current.empty();
        return snap;
    }

    std::vector<DemodHistoryEntry> history() const {
        std::lock_guard<std::mutex> lock(busy);
        return hist;
    }

private:
    void clearLocked() {
        lines.clear();
        current = DemodCard();
        hist.clear();
        gen++;
        rev++;
    }

    void trimLinesLocked() {
        while (lines.size() > cfg.maxLines) {
            lines.erase(lines.begin());
        }
    }

    void trimLocked() {
        trimLinesLocked();
        while (hist.size() > cfg.historyCap) {
            hist.erase(hist.begin());
        }
    }

    mutable std::mutex busy;
    DemodSinkConfig cfg;
    std::vector<std::string> lines;
    DemodCard current;
    std::vector<DemodHistoryEntry> hist;
    unsigned long long nextSeq = 0;
    unsigned long long gen = 0;
    unsigned long long rev = 0;
};
