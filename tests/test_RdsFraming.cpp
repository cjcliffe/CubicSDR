// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "modules/modem/analog/RdsFraming.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace {

unsigned lcgNext(unsigned &state) {
    state = state * 1103515245u + 12345u;
    return (state >> 16) & 0x7fffu;
}

uint32_t encodeBlock(uint16_t info, uint16_t offset) {
    return ((uint32_t)info << 10) | rdsCheckBits(info, offset);
}

void pushBlock(std::vector<bool> &bits, uint16_t info, uint16_t offset) {
    uint32_t block = encodeBlock(info, offset);
    for (int i = 25; i >= 0; --i) {
        bits.push_back(((block >> i) & 1u) != 0);
    }
}

void pushGroup(std::vector<bool> &bits, const uint16_t info[4], bool useCp) {
    pushBlock(bits, info[0], RDS_OFFSET_A);
    pushBlock(bits, info[1], RDS_OFFSET_B);
    pushBlock(bits, info[2], useCp ? RDS_OFFSET_CP : RDS_OFFSET_C);
    pushBlock(bits, info[3], RDS_OFFSET_D);
}

struct Decoded {
    std::vector<RdsGroupData> groups;
    RdsBlockSync sync;
};

Decoded decodeAll(const std::vector<bool> &bits, bool dual = true) {
    Decoded out;
    out.sync = RdsBlockSync(dual);
    for (size_t i = 0; i < bits.size(); i++) {
        RdsGroupData group;
        if (out.sync.push(bits[i], group)) {
            out.groups.push_back(group);
        }
    }
    return out;
}

uint16_t block2Of(uint8_t type, bool versionB, bool tp, uint8_t pty, uint8_t low5) {
    return (uint16_t)(((uint16_t)(type & 0xFu) << 12) | (versionB ? 0x0800u : 0u) | (tp ? 0x0400u : 0u)
        | ((uint16_t)(pty & 0x1Fu) << 5) | (low5 & 0x1Fu));
}

void flipBits(std::vector<bool> &bits, size_t base, std::initializer_list<int> offsets) {
    for (int off : offsets) {
        bits[base + (size_t)off] = !bits[base + (size_t)off];
    }
}

} // namespace

TEST_SUITE("RdsFraming") {
    TEST_CASE("syndrome identifies encoded offset words") {
        const uint16_t offsets[5] = {RDS_OFFSET_A, RDS_OFFSET_B, RDS_OFFSET_C, RDS_OFFSET_CP, RDS_OFFSET_D};
        unsigned rng = 42;
        for (int o = 0; o < 5; o++) {
            for (int i = 0; i < 40; i++) {
                uint16_t info = (uint16_t)((lcgNext(rng) << 1) ^ lcgNext(rng));
                CHECK(rdsSyndrome(encodeBlock(info, offsets[o])) == offsets[o]);
            }
        }
    }

    TEST_CASE("syndrome is linear over xor") {
        unsigned rng = 7;
        for (int i = 0; i < 60; i++) {
            uint32_t a = ((uint32_t)lcgNext(rng) << 11) ^ lcgNext(rng);
            uint32_t b = ((uint32_t)lcgNext(rng) << 11) ^ lcgNext(rng);
            a &= 0x3FFFFFFu;
            b &= 0x3FFFFFFu;
            CHECK(rdsSyndrome(a ^ b) == (rdsSyndrome(a) ^ rdsSyndrome(b)));
        }
    }

    TEST_CASE("single-bit error syndromes are all distinct") {
        bool seen[1024] = {false};
        for (int p = 0; p < 26; p++) {
            uint16_t s = rdsSyndrome(1u << p);
            CHECK(!seen[s]);
            seen[s] = true;
        }
    }

    TEST_CASE("single-bit errors correct exactly") {
        const uint16_t offsets[5] = {RDS_OFFSET_A, RDS_OFFSET_B, RDS_OFFSET_C, RDS_OFFSET_CP, RDS_OFFSET_D};
        unsigned rng = 99;
        for (int o = 0; o < 5; o++) {
            for (int i = 0; i < 30; i++) {
                uint16_t info = (uint16_t)((lcgNext(rng) << 3) ^ (lcgNext(rng) >> 2));
                uint32_t clean = encodeBlock(info, offsets[o]);
                int pos = (int)(lcgNext(rng) % 26);
                uint32_t damaged = clean ^ (1u << pos);
                REQUIRE(rdsSyndrome(damaged) != offsets[o]);
                CHECK(rdsTryCorrect(damaged, offsets[o]));
                CHECK(damaged == clean);
            }
        }
    }

    TEST_CASE("short bursts correct with margin") {
        unsigned rng = 1234;
        int exact = 0;
        const int trials = 200;
        for (int i = 0; i < trials; i++) {
            uint16_t info = (uint16_t)((lcgNext(rng) << 5) ^ lcgNext(rng));
            uint32_t clean = encodeBlock(info, RDS_OFFSET_B);
            int len = (lcgNext(rng) & 1u) ? 2 : 1;
            int pos = (int)(lcgNext(rng) % (27 - len));
            uint32_t pat = (1u << (len - 1)) | (lcgNext(rng) & ((1u << (len - 1)) - 1u));
            uint32_t damaged = clean ^ (pat << (26 - pos - len));
            if (damaged != clean && rdsTryCorrect(damaged, RDS_OFFSET_B) && damaged == clean) {
                exact++;
            } else if (damaged == clean) {
                exact++;
            }
        }
        CHECK(exact >= 180);
    }

    TEST_CASE("heavy corruption is usually declined") {
        unsigned rng = 777;
        int declined = 0;
        const int trials = 200;
        for (int i = 0; i < trials; i++) {
            uint16_t info = (uint16_t)((lcgNext(rng) << 7) ^ lcgNext(rng));
            uint32_t clean = encodeBlock(info, RDS_OFFSET_D);
            uint32_t damaged = clean ^ 0x3FFu;
            if (!rdsTryCorrect(damaged, RDS_OFFSET_D)) {
                declined++;
            }
        }
        CHECK(declined >= 180);
    }

    TEST_CASE("locks onto scripted groups") {
        uint16_t g1[4] = {0xD316, block2Of(0, false, true, 10, 0x10), 0x0303, 0x4142};
        uint16_t g2[4] = {0xD316, block2Of(2, false, true, 10, 0x05), 0x4344, 0x4546};
        std::vector<bool> bits;
        unsigned rng = 5;
        for (int i = 0; i < 40; i++) {
            bits.push_back((lcgNext(rng) & 1u) != 0);
        }
        pushGroup(bits, g1, false);
        pushGroup(bits, g2, false);
        pushGroup(bits, g1, false);
        Decoded out = decodeAll(bits, false);
        REQUIRE(out.groups.size() == 3);
        CHECK(out.sync.synced());
        CHECK(out.sync.correctedBlockCount() == 0);
        CHECK(out.groups[0].info[0] == 0xD316);
        CHECK(out.groups[0].type == 0);
        CHECK(!out.groups[0].versionB);
        CHECK(out.groups[1].type == 2);
        CHECK(out.groups[1].info[2] == 0x4344);
        CHECK(out.groups[2].info[3] == 0x4142);
    }

    TEST_CASE("version B groups use the C prime offset") {
        uint16_t g[4] = {0xD316, block2Of(0, true, false, 3, 0x01), 0xD316, 0x4748};
        std::vector<bool> bits;
        pushGroup(bits, g, true);
        pushGroup(bits, g, true);
        Decoded out = decodeAll(bits, false);
        REQUIRE(out.groups.size() == 2);
        CHECK(out.groups[0].versionB);
        CHECK(out.groups[0].type == 0);
    }

    TEST_CASE("inverted stream locks the flipped lane") {
        uint16_t g[4] = {0xD316, block2Of(0, false, true, 7, 0x02), 0x0909, 0x494A};
        std::vector<bool> bits;
        pushGroup(bits, g, false);
        pushGroup(bits, g, false);
        for (size_t i = 0; i < bits.size(); i++) {
            bits[i] = !bits[i];
        }
        Decoded out = decodeAll(bits, true);
        REQUIRE(out.groups.size() == 2);
        CHECK(out.groups[0].info[0] == 0xD316);
        CHECK(out.groups[0].inverted);
        CHECK(out.sync.lastGroupInverted());
        Decoded single = decodeAll(bits, false);
        CHECK(single.groups.empty());
    }

    TEST_CASE("single-bit stream errors correct in band") {
        uint16_t g[4] = {0xD316, block2Of(2, false, false, 4, 0x00), 0x4B4C, 0x4D4E};
        std::vector<bool> bits;
        pushGroup(bits, g, false);
        pushGroup(bits, g, false);
        bits[30] = !bits[30];
        bits[104 + 40] = !bits[104 + 40];
        Decoded out = decodeAll(bits, false);
        REQUIRE(out.groups.size() == 2);
        CHECK(out.groups[0].info[0] == 0xD316);
        CHECK(out.groups[1].info[2] == 0x4B4C);
        CHECK(out.sync.correctedBlockCount() == 2);
        CHECK(out.groups[0].correctedMask == 0x02);
        CHECK(out.groups[1].correctedMask == 0x02);
    }

    TEST_CASE("corrupted opening block delays lock by one group") {
        uint16_t g[4] = {0xD316, block2Of(0, false, true, 9, 0x00), 0x0101, 0x5152};
        std::vector<bool> bits;
        pushGroup(bits, g, false);
        pushGroup(bits, g, false);
        bits[10] = !bits[10];
        Decoded out = decodeAll(bits, false);
        REQUIRE(out.groups.size() == 1);
        CHECK(out.groups[0].info[0] == 0xD316);
        CHECK(out.sync.synced());
    }

    TEST_CASE("flywheel drops and relocks around a silent gap") {
        uint16_t g[4] = {0xD316, block2Of(0, false, true, 10, 0x03), 0x0202, 0x4F50};
        std::vector<bool> bits;
        pushGroup(bits, g, false);
        for (int i = 0; i < 312; i++) {
            bits.push_back(false);
        }
        pushGroup(bits, g, false);
        pushGroup(bits, g, false);
        Decoded out = decodeAll(bits, false);
        REQUIRE(out.groups.size() == 3);
        CHECK(out.sync.synced());
        CHECK(out.sync.resyncCount() == 1);
        CHECK(out.sync.uncorrectableBlockCount() > 0);
        CHECK(out.groups[2].validMask == 0x0F);
        CHECK(out.groups[2].info[3] == 0x4F50);
    }

    TEST_CASE("random garbage never corrupts the clean tail") {
        uint16_t g[4] = {0xD316, block2Of(0, false, true, 10, 0x03), 0x0202, 0x4F50};
        std::vector<bool> bits;
        pushGroup(bits, g, false);
        unsigned rng = 31337;
        for (int i = 0; i < 1248; i++) {
            bits.push_back((lcgNext(rng) & 1u) != 0);
        }
        pushGroup(bits, g, false);
        pushGroup(bits, g, false);
        pushGroup(bits, g, false);
        Decoded out = decodeAll(bits, false);
        CHECK(out.sync.synced());
        CHECK(out.sync.uncorrectableBlockCount() > 0);
        REQUIRE(out.groups.size() >= 3);
        size_t n = out.groups.size();
        CHECK(out.groups[0].info[0] == 0xD316);
        CHECK(out.groups[n - 2].validMask == 0x0F);
        CHECK(out.groups[n - 2].info[3] == 0x4F50);
        CHECK(out.groups[n - 1].validMask == 0x0F);
        CHECK(out.groups[n - 1].info[3] == 0x4F50);
    }

    TEST_CASE("flywheel coasts a bad text block without mixing groups") {
        uint16_t g1[4] = {0xD316, block2Of(0, false, true, 10, 0x00), 0x0101, 0x4142};
        uint16_t g2[4] = {0xD316, block2Of(0, false, true, 10, 0x01), 0x0202, 0x4344};
        uint16_t g3[4] = {0xD316, block2Of(0, false, true, 10, 0x02), 0x0303, 0x4546};
        std::vector<bool> bits;
        pushGroup(bits, g1, false);
        pushGroup(bits, g2, false);
        pushGroup(bits, g3, false);
        flipBits(bits, 104 + 78, {0, 3, 7, 11, 15, 20});
        Decoded out = decodeAll(bits, false);
        REQUIRE(out.groups.size() == 3);
        CHECK(out.sync.synced());
        CHECK(out.groups[0].validMask == 0x0F);
        CHECK(out.groups[1].validMask == 0x07);
        CHECK(out.groups[1].info[0] == 0xD316);
        CHECK(out.groups[1].info[1] == g2[1]);
        CHECK(out.groups[1].info[2] == 0x0202);
        CHECK(out.groups[2].validMask == 0x0F);
        CHECK(out.groups[2].info[3] == 0x4546);
    }

    TEST_CASE("bad address blocks skip one group but hold sync") {
        uint16_t g1[4] = {0xD316, block2Of(0, false, true, 10, 0x00), 0x0101, 0x4142};
        uint16_t g2[4] = {0xD316, block2Of(0, false, true, 10, 0x01), 0x0202, 0x4344};
        uint16_t g3[4] = {0xD316, block2Of(0, false, true, 10, 0x02), 0x0303, 0x4546};
        std::vector<bool> bits;
        pushGroup(bits, g1, false);
        pushGroup(bits, g2, false);
        pushGroup(bits, g3, false);
        flipBits(bits, 104 + 26, {1, 5, 9, 13, 17, 22});
        Decoded out = decodeAll(bits, false);
        REQUIRE(out.groups.size() == 2);
        CHECK(out.sync.synced());
        CHECK(out.sync.resyncCount() == 0);
        CHECK(out.groups[0].info[3] == 0x4142);
        CHECK(out.groups[1].info[3] == 0x4546);
        CHECK(out.sync.uncorrectableBlockCount() > 0);
    }

    TEST_CASE("partial groups feed only validated segments") {
        RdsGroups groups;
        RdsGroupData partial;
        partial.info[0] = 0xD316;
        partial.info[1] = block2Of(0, false, false, 0, 0x00);
        partial.info[2] = 0x0000;
        partial.info[3] = 0x4142;
        partial.type = 0;
        partial.versionB = false;
        partial.validMask = 0x07;
        groups.feed(partial);
        groups.feed(partial);
        CHECK(groups.dataRef().psMask == 0x00);
        partial.validMask = 0x0F;
        groups.feed(partial);
        groups.feed(partial);
        CHECK(groups.dataRef().psMask == 0x01);
        CHECK(groups.dataRef().ps.substr(0, 2) == "AB");

        RdsGroups rt;
        RdsGroupData rtPartial;
        rtPartial.info[0] = 0xD316;
        rtPartial.info[1] = block2Of(2, false, false, 5, 0x00);
        rtPartial.info[2] = 0x4343;
        rtPartial.info[3] = 0x4444;
        rtPartial.type = 2;
        rtPartial.versionB = false;
        rtPartial.validMask = 0x03;
        rt.feed(rtPartial);
        rt.feed(rtPartial);
        CHECK(rt.dataRef().rtMask == 0x0000);
        rtPartial.validMask = 0x0F;
        rt.feed(rtPartial);
        rt.feed(rtPartial);
        CHECK(rt.dataRef().rt.substr(0, 4) == "CCDD");
    }

    TEST_CASE("noise never yields groups") {
        std::vector<bool> bits;
        unsigned rng = 2026;
        for (int i = 0; i < 4000; i++) {
            bits.push_back((lcgNext(rng) & 1u) != 0);
        }
        Decoded out = decodeAll(bits, true);
        CHECK(out.groups.empty());
        CHECK(!out.sync.synced());
    }

    TEST_CASE("truncated tail emits nothing partial") {
        uint16_t g[4] = {0xD316, block2Of(0, false, true, 10, 0x00), 0x0101, 0x5152};
        std::vector<bool> bits;
        pushGroup(bits, g, false);
        pushBlock(bits, g[0], RDS_OFFSET_A);
        pushBlock(bits, g[1], RDS_OFFSET_B);
        Decoded out = decodeAll(bits, false);
        CHECK(out.groups.size() == 1);
    }

    TEST_CASE("ps assembles across segments") {
        RdsGroups groups;
        const char *seg[4] = {"ST", "AT", "IO", "N "};
        for (int rep = 0; rep < 2; rep++) {
            for (unsigned s = 0; s < 4; s++) {
                RdsGroupData group;
                group.info[0] = 0xD316;
                group.info[1] = block2Of(0, false, true, 10, (uint8_t)(0x18 | s));
                group.info[2] = 0x0000;
                group.info[3] = (uint16_t)(((uint16_t)(uint8_t)seg[s][0] << 8) | (uint8_t)seg[s][1]);
                group.type = 0;
                group.versionB = false;
                groups.feed(group);
            }
        }
        const RdsData &data = groups.dataRef();
        CHECK(data.ps == "STATION ");
        CHECK(data.psMask == 0x0F);
        CHECK(data.pi == 0xD316);
        CHECK(data.havePi);
        CHECK(data.pty == 10);
        CHECK(data.ta);
        CHECK(data.ms);
    }

    TEST_CASE("ps segments need confirmation") {
        RdsGroups groups;
        auto feedSeg = [&groups](uint16_t chars) {
            RdsGroupData group;
            group.info[0] = 0xD316;
            group.info[1] = block2Of(0, false, false, 0, 0x00);
            group.info[2] = 0x0000;
            group.info[3] = chars;
            group.type = 0;
            group.versionB = false;
            group.correctedMask = 0x0F;
            groups.feed(group);
        };
        feedSeg(0x4142);
        CHECK(groups.dataRef().psMask == 0x00);
        feedSeg(0x4158);
        CHECK(groups.dataRef().psMask == 0x00);
        CHECK(groups.dataRef().ps.substr(0, 2) == "  ");
        feedSeg(0x4158);
        CHECK(groups.dataRef().psMask == 0x01);
        CHECK(groups.dataRef().ps.substr(0, 2) == "AX");
    }

    TEST_CASE("exact blocks display without a repeat") {
        RdsGroups ps;
        RdsGroupData seg;
        seg.info[0] = 0xD316;
        seg.info[1] = block2Of(0, false, false, 0, 0x00);
        seg.info[2] = 0x0000;
        seg.info[3] = 0x4142;
        seg.type = 0;
        seg.versionB = false;
        seg.validMask = 0x0F;
        seg.correctedMask = 0x00;
        ps.feed(seg);
        CHECK(ps.dataRef().psMask == 0x01);
        CHECK(ps.dataRef().ps.substr(0, 2) == "AB");

        RdsGroups rt;
        RdsGroupData chunk;
        chunk.info[0] = 0xD316;
        chunk.info[1] = block2Of(2, false, false, 5, 0x00);
        chunk.info[2] = 0x4343;
        chunk.info[3] = 0x4444;
        chunk.type = 2;
        chunk.versionB = false;
        chunk.validMask = 0x0F;
        chunk.correctedMask = 0x00;
        rt.feed(chunk);
        CHECK(rt.dataRef().rtMask == 0x0001);
        CHECK(rt.dataRef().rt.substr(0, 4) == "CCDD");
    }

    TEST_CASE("corrected blocks still need confirmation") {
        RdsGroups ps;
        RdsGroupData seg;
        seg.info[0] = 0xD316;
        seg.info[1] = block2Of(0, false, false, 0, 0x00);
        seg.info[2] = 0x0000;
        seg.info[3] = 0x4142;
        seg.type = 0;
        seg.versionB = false;
        seg.validMask = 0x0F;
        seg.correctedMask = 0x0F;
        ps.feed(seg);
        CHECK(ps.dataRef().psMask == 0x00);
        ps.feed(seg);
        CHECK(ps.dataRef().psMask == 0x01);

        RdsGroups rt;
        RdsGroupData chunk;
        chunk.info[0] = 0xD316;
        chunk.info[1] = block2Of(2, false, false, 5, 0x00);
        chunk.info[2] = 0x4343;
        chunk.info[3] = 0x4444;
        chunk.type = 2;
        chunk.versionB = false;
        chunk.validMask = 0x0F;
        chunk.correctedMask = 0x0F;
        rt.feed(chunk);
        CHECK(rt.dataRef().rtMask == 0x0000);
        rt.feed(chunk);
        CHECK(rt.dataRef().rtMask == 0x0001);
    }

    TEST_CASE("radiotext assembles and ab flag resets") {
        RdsGroups groups;
        for (int rep = 0; rep < 2; rep++) {
            for (unsigned addr = 0; addr < 16; addr++) {
                RdsGroupData group;
                group.info[0] = 0xD316;
                group.info[1] = block2Of(2, false, false, 5, (uint8_t)addr);
                group.info[2] = 0x4141;
                group.info[3] = 0x4242;
                group.type = 2;
                group.versionB = false;
                groups.feed(group);
            }
        }
        std::string expect;
        for (int i = 0; i < 16; i++) {
            expect += "AABB";
        }
        CHECK(groups.dataRef().rt == expect);
        CHECK(groups.dataRef().rtMask == 0xFFFF);
        RdsGroupData flip;
        flip.info[0] = 0xD316;
        flip.info[1] = block2Of(2, false, false, 5, 0x10);
        flip.info[2] = 0x4343;
        flip.info[3] = 0x4444;
        flip.type = 2;
        flip.versionB = false;
        groups.feed(flip);
        groups.feed(flip);
        CHECK(groups.dataRef().rt.substr(0, 4) == "CCDD");
        CHECK(groups.dataRef().rt.substr(4) == std::string(60, ' '));
    }

    TEST_CASE("radiotext 2b uses short segments") {
        RdsGroups groups;
        for (int rep = 0; rep < 2; rep++) {
            for (unsigned addr = 0; addr < 8; addr++) {
                RdsGroupData group;
                group.info[0] = 0xD316;
                group.info[1] = block2Of(2, true, false, 5, (uint8_t)addr);
                group.info[2] = 0x0000;
                group.info[3] = 0x4545;
                group.type = 2;
                group.versionB = true;
                groups.feed(group);
            }
        }
        CHECK(groups.dataRef().rt.substr(0, 16) == std::string(16, 'E'));
        CHECK(groups.dataRef().rtMask == 0x00FF);
        RdsGroupData bad;
        bad.info[0] = 0xD316;
        bad.info[1] = block2Of(2, true, false, 5, 0x0F);
        bad.info[2] = 0x0000;
        bad.info[3] = 0x4646;
        bad.type = 2;
        bad.versionB = true;
        groups.feed(bad);
        CHECK(groups.dataRef().rt.substr(16) == std::string(48, ' '));
    }

    TEST_CASE("clock time decodes and validates") {
        RdsGroups groups;
        RdsGroupData group;
        group.info[0] = 0xD316;
        group.info[1] = 0x4001;
        group.info[2] = 0x92B0;
        group.info[3] = 0xC884;
        group.type = 4;
        group.versionB = false;
        groups.feed(group);
        const RdsData &data = groups.dataRef();
        CHECK(data.haveCt);
        CHECK(data.ctMjd == 51544);
        CHECK(data.ctHour == 12);
        CHECK(data.ctMinute == 34);
        CHECK(!data.ctSense);
        CHECK(data.ctOffset == 4);
        int y = 0;
        int m = 0;
        int d = 0;
        rdsMjdToDate(51544, y, m, d);
        CHECK(y == 2000);
        CHECK(m == 1);
        CHECK(d == 1);
        rdsMjdToDate(50000, y, m, d);
        CHECK(y == 1995);
        CHECK(m == 10);
        CHECK(d == 10);
        RdsGroupData bad;
        bad.info[0] = 0xD316;
        bad.info[1] = 0x4001;
        bad.info[2] = 0x92B1;
        bad.info[3] = 0xF884;
        bad.type = 4;
        bad.versionB = false;
        groups.feed(bad);
        CHECK(groups.dataRef().ctHour == 12);
    }

    TEST_CASE("af list assembles method a") {
        RdsGroups groups;
        RdsGroupData first;
        first.info[0] = 0xD316;
        first.info[1] = block2Of(0, false, false, 0, 0x00);
        first.info[2] = 0x025F;
        first.info[3] = 0x2020;
        first.type = 0;
        first.versionB = false;
        groups.feed(first);
        RdsGroupData second;
        second.info[0] = 0xD316;
        second.info[1] = block2Of(0, false, false, 0, 0x01);
        second.info[2] = 0x6500;
        second.info[3] = 0x2020;
        second.type = 0;
        second.versionB = false;
        groups.feed(second);
        const RdsData &data = groups.dataRef();
        REQUIRE(data.afList.size() == 2);
        CHECK(data.afList[0] == 95);
        CHECK(data.afList[1] == 101);
        CHECK(rdsAfMhz(95) == doctest::Approx(97.0));
        CHECK(rdsAfMhz(0) == doctest::Approx(0.0));
        CHECK(rdsAfMhz(205) == doctest::Approx(0.0));
        CHECK(rdsAfMhz(255) == doctest::Approx(0.0));
    }

    TEST_CASE("eon collects other network pis") {
        RdsGroups groups;
        for (uint16_t onPi : {0x1234, 0x5678, 0x1234}) {
            RdsGroupData group;
            group.info[0] = 0xD316;
            group.info[1] = block2Of(14, false, false, 0, 0x00);
            group.info[2] = 0x0000;
            group.info[3] = onPi;
            group.type = 14;
            group.versionB = false;
            groups.feed(group);
        }
        const RdsData &data = groups.dataRef();
        REQUIRE(data.onPis.size() == 2);
        CHECK(data.onPis[0] == 0x1234);
        CHECK(data.onPis[1] == 0x5678);
    }

    TEST_CASE("counters and passthrough cover all types") {
        RdsGroups groups;
        for (uint8_t type = 0; type < 16; type++) {
            RdsGroupData group;
            group.info[0] = 0xD316;
            group.info[1] = block2Of(type, false, false, 0, 0x00);
            group.info[2] = (uint16_t)(0x1000 | type);
            group.info[3] = (uint16_t)(0x2000 | type);
            group.type = type;
            group.versionB = false;
            groups.feed(group);
        }
        const RdsData &data = groups.dataRef();
        for (uint8_t type = 0; type < 16; type++) {
            CHECK(data.countByType[type] == 1);
        }
        CHECK(data.lastInfo[7][2] == 0x1007);
        CHECK(data.lastInfo[7][3] == 0x2007);
    }

    TEST_CASE("pty names cover both regions") {
        CHECK(std::string(rdsPtyNameEU(0)) == "Undefined");
        CHECK(std::string(rdsPtyNameEU(10)) == "Pop Music");
        CHECK(std::string(rdsPtyNameEU(16)) == "Weather");
        CHECK(std::string(rdsPtyNameEU(31)) == "Alarm");
        CHECK(std::string(rdsPtyNameNA(0)) == "Undefined");
        CHECK(std::string(rdsPtyNameNA(5)) == "Rock");
        CHECK(std::string(rdsPtyNameNA(10)) == "Country");
        CHECK(std::string(rdsPtyNameNA(31)) == "Emergency");
    }

    TEST_CASE("charset maps printable and falls back") {
        CHECK(rdsMapChar(0x41) == 'A');
        CHECK(rdsMapChar(0x20) == ' ');
        CHECK(rdsMapChar(0x7E) == '~');
        CHECK(rdsMapChar(0x0D) == '\r');
        CHECK(rdsMapChar(0x80) == '?');
        CHECK(rdsMapChar(0x1F) == '?');
    }
}
