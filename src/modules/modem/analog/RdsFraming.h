// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Pure RDS block sync and group decoding. Bits arrive MSB-first
// from RdsDemod; this layer finds 26-bit blocks via offset-word
// syndromes, assembles four-block groups, and decodes station
// fields. Plain C++ only so the unit-test build can exercise it.
//
// Block sync runs two lanes (normal and inverted polarity) because
// the transmitter differential assignment is resolved empirically:
// whichever lane locks first carries the groups. Acquisition needs
// four consecutive good blocks; once synced, every four-block group
// emits with a per-block validity mask (A and B must be valid, C
// and D coast through fades), and a short run of bad groups drops
// back to hunt.
//
// Codec constants cross-checked against gr-rds (citing EN 50067
// Annex C Table C.1 and the RBDS Annex F PTY tables) and redsea
// (citing IEC 62106 Table B.1 and Kopitz & Marks for the
// one-to-two-bit correction budget).
static constexpr uint16_t RDS_POLY_LOW10 = 0x1B9;
static constexpr uint16_t RDS_OFFSET_A = 0x0FC;
static constexpr uint16_t RDS_OFFSET_B = 0x198;
static constexpr uint16_t RDS_OFFSET_C = 0x168;
static constexpr uint16_t RDS_OFFSET_CP = 0x350;
static constexpr uint16_t RDS_OFFSET_D = 0x1B4;

inline uint16_t rdsRemainderStep(uint16_t reg, bool bit) {
    bool msb = (reg & 0x200u) != 0;
    reg = (uint16_t)(((reg << 1) | (bit ? 1u : 0u)) & 0x3FFu);
    if (msb) {
        reg ^= RDS_POLY_LOW10;
    }
    return reg;
}

// Syndrome of a received 26-bit block (bit 25 first). A valid
// block yields its offset word.
inline uint16_t rdsSyndrome(uint32_t block) {
    uint16_t reg = 0;
    for (int i = 25; i >= 0; --i) {
        reg = rdsRemainderStep(reg, ((block >> i) & 1u) != 0);
    }
    return reg;
}

// Check bits for a 16-bit info word: remainder XOR offset word.
inline uint16_t rdsCheckBits(uint16_t info, uint16_t offset) {
    uint16_t reg = 0;
    for (int i = 15; i >= 0; --i) {
        reg = rdsRemainderStep(reg, ((info >> i) & 1u) != 0);
    }
    for (int i = 0; i < 10; i++) {
        reg = rdsRemainderStep(reg, false);
    }
    return reg ^ offset;
}

// Single-bit error mask for an error syndrome, or zero when no
// single bit (or no unambiguous one) explains it. Error syndrome
// is syndrome(block) XOR offset by linearity of the remainder.
inline uint32_t rdsSingleBitMask(uint16_t errSyndrome) {
    static int32_t table[1024];
    static bool built = false;
    if (!built) {
        for (int i = 0; i < 1024; i++) {
            table[i] = -1;
        }
        for (int p = 0; p < 26; p++) {
            uint16_t s = rdsSyndrome(1u << p);
            if (table[s] != -1) {
                table[s] = -2;
            } else {
                table[s] = (int32_t)(1u << p);
            }
        }
        built = true;
    }
    if (errSyndrome >= 1024) {
        return 0;
    }
    int32_t mask = table[errSyndrome];
    return mask >= 0 ? (uint32_t)mask : 0;
}

// Trial-correct block toward offset: exact single-bit table hit
// first, then bursts of length 2..maxLen shortest-first. Returns
// true with block repaired, or false leaving block untouched.
// Callers check the raw syndrome first; this runs only at tracked
// boundaries, never while hunting.
inline bool rdsTryCorrect(uint32_t &block, uint16_t offset, int maxLen = 2) {
    uint32_t single = rdsSingleBitMask((uint16_t)(rdsSyndrome(block) ^ offset));
    if (single != 0) {
        block ^= single;
        return true;
    }
    for (int len = 2; len <= maxLen; len++) {
        for (int pos = 0; pos + len <= 26; pos++) {
            for (uint32_t pat = 1u << (len - 1); pat < (1u << len); pat++) {
                uint32_t trial = block ^ (pat << (26 - pos - len));
                if (rdsSyndrome(trial) == offset) {
                    block = trial;
                    return true;
                }
            }
        }
    }
    return false;
}

inline double rdsAfMhz(uint8_t code) {
    if (code >= 1 && code <= 204) {
        return 87.5 + (double)code * 0.1;
    }
    return 0.0;
}

inline void rdsMjdToDate(unsigned mjd, int &year, int &month, int &day) {
    long jdn = (long)mjd + 2400001L;
    long l = jdn + 68569L;
    long n = (4L * l) / 146097L;
    l = l - (146097L * n + 3L) / 4L;
    long i = (4000L * (l + 1L)) / 1461001L;
    l = l - (1461L * i) / 4L + 31L;
    long j = (80L * l) / 2447L;
    day = (int)(l - (2447L * j) / 80L);
    l = j / 11L;
    month = (int)(j + 2L - 12L * l);
    year = (int)(100L * (n - 49L) + i + l);
}

inline char rdsMapChar(uint8_t b) {
    if (b == 0x0D) {
        return '\r';
    }
    if (b >= 0x20 && b <= 0x7E) {
        return (char)b;
    }
    return '?';
}

// Program-type names per region (gr-rds Annex F tables: column 0
// Europe, column 1 North America). Callers show both until a
// region can be selected.
inline const char *rdsPtyNameEU(uint8_t pty) {
    static const char *const names[32] = {"Undefined", "News", "Current Affairs", "Information",
        "Sport", "Education", "Drama", "Culture", "Science", "Varied", "Pop Music", "Rock Music",
        "Easy Listening", "Light Classical", "Serious Classical", "Other Music", "Weather", "Finance",
        "Children's Programmes", "Social Affairs", "Religion", "Phone-In", "Travel", "Leisure",
        "Jazz Music", "Country Music", "National Music", "Oldies Music", "Folk Music", "Documentary",
        "Alarm Test", "Alarm"};
    return names[pty & 0x1Fu];
}

inline const char *rdsPtyNameNA(uint8_t pty) {
    static const char *const names[32] = {"Undefined", "News", "Information", "Sports", "Talk", "Rock",
        "Classic Rock", "Adult Hits", "Soft Rock", "Top 40", "Country", "Oldies", "Soft", "Nostalgia",
        "Jazz", "Classical", "Rhythm & Blues", "Soft Rhythm & Blues", "Language", "Religious Music",
        "Religious Talk", "Personality", "Public", "College", "Spanish Talk", "Spanish Music", "Hip Hop",
        "Unassigned", "Unassigned", "Weather", "Emergency Test", "Emergency"};
    return names[pty & 0x1Fu];
}

struct RdsGroupData {
    uint16_t info[4] = {0, 0, 0, 0};
    uint8_t type = 0;
    bool versionB = false;
    uint8_t correctedMask = 0;
    uint8_t validMask = 0x0F;
    bool inverted = false;
};

class RdsBlockSync {
public:
    explicit RdsBlockSync(bool dualPolarity = true) : dual(dualPolarity) {
    }

    void reset() {
        normal = Lane();
        flipped = Lane();
        groupsOut = 0;
        correctedBlocks = 0;
        uncorrectableBlocks = 0;
        resyncs = 0;
        lastInverted = false;
    }

    bool push(bool bit, RdsGroupData &groupOut) {
        RdsGroupData outN;
        RdsGroupData outI;
        bool emitN = pushLane(normal, bit, outN);
        bool emitI = dual && pushLane(flipped, !bit, outI);
        if (emitN && emitI) {
            unsigned validN = 0;
            unsigned validI = 0;
            for (int i = 0; i < 4; i++) {
                if (outN.validMask & (1u << i)) {
                    validN++;
                }
                if (outI.validMask & (1u << i)) {
                    validI++;
                }
            }
            if (validI > validN
                || (validI == validN && flipped.correctedTotal < normal.correctedTotal)) {
                groupOut = outI;
                groupOut.inverted = true;
                lastInverted = true;
            } else {
                groupOut = outN;
                lastInverted = false;
            }
            groupsOut++;
            return true;
        }
        if (emitN) {
            groupOut = outN;
            lastInverted = false;
            groupsOut++;
            return true;
        }
        if (emitI) {
            groupOut = outI;
            groupOut.inverted = true;
            lastInverted = true;
            groupsOut++;
            return true;
        }
        return false;
    }

    bool synced() const {
        return normal.synced || flipped.synced;
    }

    unsigned groupsDecoded() const {
        return groupsOut;
    }

    unsigned correctedBlockCount() const {
        return correctedBlocks;
    }

    unsigned uncorrectableBlockCount() const {
        return uncorrectableBlocks;
    }

    unsigned resyncCount() const {
        return resyncs;
    }

    bool lastGroupInverted() const {
        return lastInverted;
    }

private:
    struct Lane {
        uint32_t reg = 0;
        unsigned filled = 0;
        bool tracking = false;
        unsigned phase = 0;
        unsigned countdown = 0;
        uint16_t collected[4] = {0, 0, 0, 0};
        bool valid[4] = {false, false, false, false};
        bool corrected[4] = {false, false, false, false};
        unsigned acquireCount = 0;
        bool synced = false;
        unsigned badStreak = 0;
        unsigned correctedTotal = 0;
    };

    static uint16_t infoOf(uint32_t block) {
        return (uint16_t)((block >> 10) & 0xFFFFu);
    }

    void enterTrack(Lane &lane) {
        lane.tracking = true;
        lane.phase = 1;
        lane.countdown = 26;
        lane.collected[0] = infoOf(lane.reg);
        lane.valid[0] = true;
        lane.corrected[0] = false;
        lane.acquireCount = 1;
        lane.badStreak = 0;
    }

    void toHunt(Lane &lane) {
        lane.tracking = false;
        lane.phase = 0;
        lane.countdown = 0;
        lane.acquireCount = 0;
        lane.badStreak = 0;
    }

    bool checkBlock(uint32_t &cand, unsigned phase, bool &fixed) {
        bool isC = phase == 2;
        uint16_t want =
            phase == 1 ? RDS_OFFSET_B : (isC ? RDS_OFFSET_C : (phase == 3 ? RDS_OFFSET_D : RDS_OFFSET_A));
        fixed = false;
        if (rdsSyndrome(cand) == want) {
            return true;
        }
        if (isC && rdsSyndrome(cand) == RDS_OFFSET_CP) {
            return true;
        }
        uint32_t trial = cand;
        if (rdsTryCorrect(trial, want)) {
            cand = trial;
            fixed = true;
            return true;
        }
        if (isC) {
            trial = cand;
            if (rdsTryCorrect(trial, RDS_OFFSET_CP)) {
                cand = trial;
                fixed = true;
                return true;
            }
        }
        return false;
    }

    void emitGroup(Lane &lane, RdsGroupData &groupOut) {
        for (int i = 0; i < 4; i++) {
            groupOut.info[i] = lane.collected[i];
        }
        groupOut.type = (uint8_t)((lane.collected[1] >> 12) & 0xFu);
        groupOut.versionB = ((lane.collected[1] >> 11) & 1u) != 0;
        groupOut.correctedMask = 0;
        groupOut.validMask = 0;
        for (int i = 0; i < 4; i++) {
            if (lane.corrected[i]) {
                groupOut.correctedMask |= (uint8_t)(1u << i);
            }
            if (lane.valid[i]) {
                groupOut.validMask |= (uint8_t)(1u << i);
            }
        }
        groupOut.inverted = false;
    }

    bool pushLane(Lane &lane, bool bit, RdsGroupData &groupOut) {
        lane.reg = ((lane.reg << 1) | (bit ? 1u : 0u)) & 0x3FFFFFFu;
        if (lane.filled < 26) {
            lane.filled++;
        }
        if (lane.filled < 26) {
            return false;
        }
        if (!lane.tracking) {
            if (rdsSyndrome(lane.reg) == RDS_OFFSET_A) {
                enterTrack(lane);
            }
            return false;
        }
        if (--lane.countdown != 0) {
            return false;
        }
        lane.countdown = 26;
        uint32_t cand = lane.reg;
        bool fixed = false;
        bool ok = checkBlock(cand, lane.phase, fixed);
        if (!lane.synced) {
            if (!ok) {
                uncorrectableBlocks++;
                toHunt(lane);
                if (rdsSyndrome(lane.reg) == RDS_OFFSET_A) {
                    enterTrack(lane);
                }
                return false;
            }
            lane.collected[lane.phase] = infoOf(cand);
            lane.valid[lane.phase] = true;
            lane.corrected[lane.phase] = fixed;
            if (fixed) {
                lane.correctedTotal++;
                correctedBlocks++;
            }
            lane.phase = (lane.phase + 1) & 3u;
            if (++lane.acquireCount >= 4) {
                lane.synced = true;
                lane.acquireCount = 0;
                lane.badStreak = 0;
                emitGroup(lane, groupOut);
                return true;
            }
            return false;
        }
        if (ok) {
            lane.collected[lane.phase] = infoOf(cand);
            lane.valid[lane.phase] = true;
            lane.corrected[lane.phase] = fixed;
            if (fixed) {
                lane.correctedTotal++;
                correctedBlocks++;
            }
        } else {
            lane.collected[lane.phase] = 0;
            lane.valid[lane.phase] = false;
            lane.corrected[lane.phase] = false;
            uncorrectableBlocks++;
        }
        lane.phase = (lane.phase + 1) & 3u;
        if (lane.phase != 0) {
            return false;
        }
        if (!lane.valid[0] || !lane.valid[1]) {
            if (++lane.badStreak > FLYWHEEL) {
                lane.synced = false;
                resyncs++;
                toHunt(lane);
                if (rdsSyndrome(lane.reg) == RDS_OFFSET_A) {
                    enterTrack(lane);
                }
            }
            return false;
        }
        lane.badStreak = 0;
        emitGroup(lane, groupOut);
        return true;
    }

    static constexpr unsigned FLYWHEEL = 2;

    bool dual = true;
    Lane normal;
    Lane flipped;
    unsigned groupsOut = 0;
    unsigned correctedBlocks = 0;
    unsigned uncorrectableBlocks = 0;
    unsigned resyncs = 0;
    bool lastInverted = false;
};

struct RdsData {
    uint16_t pi = 0;
    bool havePi = false;
    uint8_t pty = 0;
    bool havePty = false;
    bool tp = false;
    bool ta = false;
    bool ms = false;
    bool di[4] = {false, false, false, false};
    std::string ps;
    uint8_t psMask = 0;
    std::string rt;
    uint16_t rtMask = 0;
    bool rtAb = false;
    bool rtModeB = false;
    bool rtModeSet = false;
    uint16_t psVote[4] = {0, 0, 0, 0};
    bool psVoteValid[4] = {false, false, false, false};
    uint32_t rtVote[16] = {0};
    bool rtVoteValid[16] = {false};
    std::vector<uint8_t> afList;
    unsigned afExpect = 0;
    bool haveCt = false;
    unsigned ctMjd = 0;
    unsigned ctHour = 0;
    unsigned ctMinute = 0;
    bool ctSense = false;
    unsigned ctOffset = 0;
    std::vector<uint16_t> onPis;
    uint32_t countByType[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    uint16_t lastInfo[16][4] = {{0}};
};

class RdsGroups {
public:
    RdsGroups() {
        reset();
    }

    void reset() {
        data = RdsData();
        data.ps.assign(8, ' ');
        data.rt.assign(64, ' ');
    }

    void feed(const RdsGroupData &group) {
        uint8_t type = group.type & 0xFu;
        data.countByType[type]++;
        for (int i = 0; i < 4; i++) {
            data.lastInfo[type][i] = group.info[i];
        }
        data.pi = group.info[0];
        data.havePi = true;
        data.tp = ((group.info[1] >> 10) & 1u) != 0;
        switch (type) {
        case 0: {
            data.pty = (uint8_t)((group.info[1] >> 5) & 0x1Fu);
            data.havePty = true;
            data.ta = ((group.info[1] >> 4) & 1u) != 0;
            data.ms = ((group.info[1] >> 3) & 1u) != 0;
            unsigned seg = group.info[1] & 3u;
            data.di[seg] = ((group.info[1] >> 2) & 1u) != 0;
            if (group.validMask & 0x08u) {
                bool exact = (group.correctedMask & 0x08u) == 0;
                if (exact || (data.psVoteValid[seg] && data.psVote[seg] == group.info[3])) {
                    data.ps[(size_t)seg * 2] = rdsMapChar((uint8_t)(group.info[3] >> 8));
                    data.ps[(size_t)seg * 2 + 1] = rdsMapChar((uint8_t)(group.info[3] & 0xFFu));
                    data.psMask |= (uint8_t)(1u << seg);
                }
                data.psVote[seg] = group.info[3];
                data.psVoteValid[seg] = true;
            }
            if (!group.versionB && (group.validMask & 0x04u)) {
                afCode((uint8_t)(group.info[2] >> 8));
                afCode((uint8_t)(group.info[2] & 0xFFu));
            }
            break;
        }
        case 2: {
            data.pty = (uint8_t)((group.info[1] >> 5) & 0x1Fu);
            data.havePty = true;
            bool ab = ((group.info[1] >> 4) & 1u) != 0;
            unsigned addr = group.info[1] & 0xFu;
            if (!data.rtModeSet || data.rtModeB != group.versionB || ab != data.rtAb) {
                data.rt.assign(64, ' ');
                data.rtMask = 0;
                data.rtModeB = group.versionB;
                data.rtAb = ab;
                data.rtModeSet = true;
                for (int i = 0; i < 16; i++) {
                    data.rtVoteValid[i] = false;
                }
            }
            if ((group.validMask & 0x0Cu) != 0x0Cu) {
                break;
            }
            uint32_t chunk = ((uint32_t)group.info[2] << 16) | group.info[3];
            bool exact = (group.correctedMask & 0x0Cu) == 0;
            bool confirmed = exact || (data.rtVoteValid[addr] && data.rtVote[addr] == chunk);
            data.rtVote[addr] = chunk;
            data.rtVoteValid[addr] = true;
            if (!confirmed) {
                break;
            }
            if (!group.versionB) {
                data.rt[(size_t)addr * 4] = rdsMapChar((uint8_t)(group.info[2] >> 8));
                data.rt[(size_t)addr * 4 + 1] = rdsMapChar((uint8_t)(group.info[2] & 0xFFu));
                data.rt[(size_t)addr * 4 + 2] = rdsMapChar((uint8_t)(group.info[3] >> 8));
                data.rt[(size_t)addr * 4 + 3] = rdsMapChar((uint8_t)(group.info[3] & 0xFFu));
                data.rtMask |= (uint16_t)(1u << addr);
            } else if (addr < 8) {
                data.rt[(size_t)addr * 2] = rdsMapChar((uint8_t)(group.info[3] >> 8));
                data.rt[(size_t)addr * 2 + 1] = rdsMapChar((uint8_t)(group.info[3] & 0xFFu));
                data.rtMask |= (uint16_t)(1u << addr);
            }
            break;
        }
        case 4: {
            if (!group.versionB && (group.validMask & 0x0Cu) == 0x0Cu) {
                unsigned mjd = ((unsigned)(group.info[1] & 3u) << 15) | ((unsigned)group.info[2] >> 1);
                unsigned hour = (((unsigned)group.info[2] & 1u) << 4) | ((unsigned)group.info[3] >> 12);
                unsigned minute = ((unsigned)group.info[3] >> 6) & 0x3Fu;
                if (hour < 24 && minute < 60 && mjd >= 30000 && mjd <= 90000) {
                    data.haveCt = true;
                    data.ctMjd = mjd;
                    data.ctHour = hour;
                    data.ctMinute = minute;
                    data.ctSense = ((group.info[3] >> 5) & 1u) != 0;
                    data.ctOffset = (unsigned)group.info[3] & 0x1Fu;
                }
            }
            break;
        }
        case 14: {
            if (!(group.validMask & 0x08u)) {
                break;
            }
            uint16_t onPi = group.info[3];
            bool seen = false;
            for (size_t i = 0; i < data.onPis.size(); i++) {
                if (data.onPis[i] == onPi) {
                    seen = true;
                    break;
                }
            }
            if (!seen && data.onPis.size() < 8) {
                data.onPis.push_back(onPi);
            }
            break;
        }
        default:
            break;
        }
    }

    const RdsData &dataRef() const {
        return data;
    }

private:
    void afCode(uint8_t code) {
        if (data.afExpect == 0) {
            if (code >= 1 && code <= 25) {
                data.afExpect = code;
                data.afList.clear();
            }
            return;
        }
        if (code == 0 || code == 205) {
            return;
        }
        if (code >= 1 && code <= 204) {
            data.afList.push_back(code);
        } else {
            return;
        }
        if (data.afList.size() >= data.afExpect) {
            data.afExpect = 0;
        }
    }

    RdsData data;
};
