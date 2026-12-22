// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "modules/modem/ModemTextSink.h"

#include <cstddef>
#include <thread>
#include <vector>

TEST_SUITE("DemodTextSink") {
    TEST_CASE("starts empty") {
        DemodTextSink sink;
        CHECK(!sink.hasContent());
        DemodSinkSnapshot snap = sink.snapshot();
        CHECK(!snap.hasContent);
        CHECK(snap.lines.empty());
        CHECK(snap.card.empty());
        CHECK(sink.history().empty());
    }

    TEST_CASE("lines append and age past the cap") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.maxLines = 3;
        sink.configure(cfg);
        sink.writeLine("one");
        sink.writeLine("two");
        sink.writeLine("three");
        sink.writeLine("four");
        DemodSinkSnapshot snap = sink.snapshot();
        REQUIRE(snap.lines.size() == 3);
        CHECK(snap.lines[0] == "two");
        CHECK(snap.lines[2] == "four");
        CHECK(snap.hasContent);
    }

    TEST_CASE("clear-before-write replaces lines") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.clearBeforeWrite = true;
        sink.configure(cfg);
        sink.writeLine("stale");
        sink.writeLine("fresh");
        DemodSinkSnapshot snap = sink.snapshot();
        REQUIRE(snap.lines.size() == 1);
        CHECK(snap.lines[0] == "fresh");
    }

    TEST_CASE("card replaces atomically") {
        DemodTextSink sink;
        DemodCard first;
        first.title = "PS1";
        first.body = "body1";
        sink.writeCard(first);
        DemodCard second;
        second.title = "PS2";
        second.rows.push_back({"PI", "0xD316"});
        sink.writeCard(second);
        DemodSinkSnapshot snap = sink.snapshot();
        CHECK(snap.card.title == "PS2");
        CHECK(snap.card.body.empty());
        REQUIRE(snap.card.rows.size() == 1);
        CHECK(snap.card.rows[0].label == "PI");
        CHECK(snap.hasContent);
    }

    TEST_CASE("card and lines are independent") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.clearBeforeWrite = true;
        sink.configure(cfg);
        DemodCard card;
        card.title = "PS";
        sink.writeCard(card);
        sink.writeLine("stream");
        DemodSinkSnapshot snap = sink.snapshot();
        CHECK(snap.card.title == "PS");
        REQUIRE(snap.lines.size() == 1);
    }

    TEST_CASE("history keeps only changes within cap") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.keepHistory = true;
        cfg.historyCap = 2;
        sink.configure(cfg);
        sink.writeHistory("a");
        sink.writeHistory("a");
        sink.writeHistory("b");
        sink.writeHistory("c");
        std::vector<DemodHistoryEntry> kept = sink.history();
        REQUIRE(kept.size() == 2);
        CHECK(kept[0].text == "b");
        CHECK(kept[1].text == "c");
        CHECK(kept[1].seq == kept[0].seq + 1);
    }

    TEST_CASE("history separators split batches without touching lines") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.keepHistory = true;
        sink.configure(cfg);
        sink.writeLine("a");
        sink.writeHistory("a");
        sink.writeLine("b");
        sink.writeHistory("b");
        sink.writeHistorySeparator();
        sink.writeHistorySeparator();
        sink.writeLine("c");
        sink.writeHistory("c");
        std::vector<DemodHistoryEntry> kept = sink.history();
        REQUIRE(kept.size() == 4);
        CHECK(kept[0].text == "a");
        CHECK(kept[1].text == "b");
        CHECK(kept[2].text.empty());
        CHECK(kept[3].text == "c");
        DemodSinkSnapshot snap = sink.snapshot();
        REQUIRE(snap.lines.size() == 3);
        CHECK(snap.lines[2] == "c");
    }

    TEST_CASE("history takes explicit writes and skips repeats") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.keepHistory = true;
        sink.configure(cfg);
        DemodCard card;
        card.title = "PS";
        card.body = "hello";
        card.rows.push_back({"PI", "0xD316"});
        sink.writeCard(card);
        sink.writeCard(card);
        CHECK(sink.history().empty());
        sink.writeHistory(card.flatten());
        sink.writeHistory(card.flatten());
        std::vector<DemodHistoryEntry> kept = sink.history();
        REQUIRE(kept.size() == 1);
        CHECK(kept[0].text.find("PS") != std::string::npos);
        CHECK(kept[0].text.find("hello") != std::string::npos);
        CHECK(kept[0].text.find("0xD316") != std::string::npos);
    }

    TEST_CASE("history off by default") {
        DemodTextSink sink;
        sink.writeLine("a");
        sink.writeHistory("h");
        DemodCard card;
        card.title = "t";
        sink.writeCard(card);
        CHECK(sink.history().empty());
        CHECK(sink.hasContent());
    }

    TEST_CASE("configure trims retroactively") {
        DemodTextSink sink;
        for (int i = 0; i < 10; i++) {
            sink.writeLine("l" + std::to_string(i));
        }
        DemodSinkConfig cfg;
        cfg.maxLines = 4;
        sink.configure(cfg);
        CHECK(sink.snapshot().lines.size() == 4);
    }

    TEST_CASE("generation bumps on clear") {
        DemodTextSink sink;
        CHECK(sink.generation() == 0);
        sink.writeLine("a");
        CHECK(sink.generation() == 0);
        sink.clear();
        CHECK(sink.generation() == 1);
        sink.clear();
        CHECK(sink.generation() == 2);
    }

    TEST_CASE("revision bumps on write") {
        DemodTextSink sink;
        CHECK(sink.revision() == 0);
        sink.writeLine("a");
        CHECK(sink.revision() == 1);
        DemodCard card;
        card.title = "t";
        sink.writeCard(card);
        CHECK(sink.revision() == 2);
    }

    TEST_CASE("clear bumps revision so readers refresh") {
        DemodTextSink sink;
        sink.writeLine("a");
        unsigned long long rev = sink.revision();
        sink.clear();
        CHECK(sink.revision() != rev);
    }

    TEST_CASE("clear empties everything") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.keepHistory = true;
        sink.configure(cfg);
        sink.writeLine("a");
        sink.writeHistory("h");
        DemodCard card;
        card.title = "t";
        sink.writeCard(card);
        sink.clear();
        CHECK(!sink.hasContent());
        CHECK(sink.snapshot().lines.empty());
        CHECK(sink.history().empty());
    }

    TEST_CASE("concurrent writes stay bounded") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.maxLines = 50;
        cfg.keepHistory = true;
        cfg.historyCap = 60;
        sink.configure(cfg);
        auto hammer = [&sink](int base) {
            for (int i = 0; i < 500; i++) {
                sink.writeLine("w" + std::to_string(base + i));
                sink.writeHistory("h" + std::to_string(base + i));
            }
        };
        std::thread a(hammer, 0);
        std::thread b(hammer, 100000);
        a.join();
        b.join();
        CHECK(sink.snapshot().lines.size() <= 50);
        CHECK(sink.history().size() <= 60);
        CHECK(sink.hasContent());
    }

    TEST_CASE("popup writes stay out of the history") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.keepHistory = true;
        sink.configure(cfg);
        DemodCard card;
        card.body = "CQ C";
        sink.writeCard(card);
        card.body = "CQ CQ";
        sink.writeCard(card);
        sink.writeLine("CQ CQ");
        CHECK(sink.history().empty());
        CHECK(sink.snapshot().card.body == "CQ CQ");
    }

    TEST_CASE("retune clears by default") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.keepHistory = true;
        sink.configure(cfg);
        sink.writeLine("a");
        sink.retune();
        CHECK(!sink.hasContent());
        CHECK(sink.history().empty());
        CHECK(sink.generation() == 1);
    }

    TEST_CASE("retune can keep content while bumping the generation") {
        DemodTextSink sink;
        DemodSinkConfig cfg;
        cfg.keepHistory = true;
        cfg.clearOnRetune = false;
        sink.configure(cfg);
        DemodCard card;
        card.body = "TEST";
        sink.writeCard(card);
        sink.writeLine("TEST");
        sink.writeHistory("TEST");
        unsigned long long rev = sink.revision();
        sink.retune();
        CHECK(sink.generation() == 1);
        CHECK(sink.revision() > rev);
        CHECK(sink.snapshot().card.body == "TEST");
        CHECK(sink.history().size() == 1);
        sink.clear();
        CHECK(!sink.hasContent());
    }
}
