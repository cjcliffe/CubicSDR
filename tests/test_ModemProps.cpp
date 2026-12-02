// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "viewmodel/ModemProps.h"

using namespace ModemProps;

TEST_SUITE("ModemProps") {
    TEST_CASE("enum index matches value or misses") {
        GridRow row;
        row.options = {"4", "8", "16"};
        CHECK(enumIndexForValue(row, "8") == 1);
        CHECK(enumIndexForValue(row, "32") == -1);
        CHECK(enumIndexForValue(row, "") == -1);
    }

    TEST_CASE("enum display prefers option names") {
        GridRow row;
        row.options = {"4", "8"};
        row.optionNames = {"QPSK", "8PSK"};
        CHECK(enumDisplayAt(row, 0) == "QPSK");
        CHECK(enumDisplayAt(row, 1) == "8PSK");
        CHECK(enumDisplayAt(row, 2) == "");
        CHECK(enumDisplayAt(row, -1) == "");
    }

    TEST_CASE("enum display falls back to raw options") {
        GridRow row;
        row.options = {"4", "8"};
        CHECK(enumDisplayAt(row, 0) == "4");
        GridRow shortNames;
        shortNames.options = {"4", "8"};
        shortNames.optionNames = {"QPSK"};
        CHECK(enumDisplayAt(shortNames, 1) == "8");
    }

    TEST_CASE("bool toggle flips true and false") {
        CHECK(toggleBoolValue("true") == "false");
        CHECK(toggleBoolValue("false") == "true");
        CHECK(toggleBoolValue("") == "true");
        CHECK(toggleBoolValue("True") == "true");
    }

    TEST_CASE("int parse accepts signed digits") {
        int v = 0;
        CHECK(parseIntValue("1200", v));
        CHECK(v == 1200);
        CHECK(parseIntValue("-5", v));
        CHECK(v == -5);
        CHECK(parseIntValue("  42  ", v));
        CHECK(v == 42);
        CHECK(parseIntValue("+7", v));
        CHECK(v == 7);
    }

    TEST_CASE("int parse rejects partial and broken input") {
        int v = 99;
        CHECK(!parseIntValue("", v));
        CHECK(!parseIntValue("12ab", v));
        CHECK(!parseIntValue("1.5", v));
        CHECK(!parseIntValue("--3", v));
        CHECK(!parseIntValue("99999999999999999999", v));
        CHECK(v == 99);
    }

    TEST_CASE("float parse accepts decimals and exponents") {
        double v = 0.0;
        CHECK(parseFloatValue("0.5", v));
        CHECK(v == doctest::Approx(0.5));
        CHECK(parseFloatValue("-2e3", v));
        CHECK(v == doctest::Approx(-2000.0));
        CHECK(parseFloatValue(" 75 ", v));
        CHECK(v == doctest::Approx(75.0));
    }

    TEST_CASE("float parse rejects partial and broken input") {
        double v = 99.0;
        CHECK(!parseFloatValue("", v));
        CHECK(!parseFloatValue("1.5x", v));
        CHECK(!parseFloatValue("abc", v));
        CHECK(!parseFloatValue("nan", v));
        CHECK(v == doctest::Approx(99.0));
    }

    TEST_CASE("range clamp holds bounds") {
        GridRow row;
        row.hasRange = true;
        row.rangeMin = 1.0;
        row.rangeMax = 10.0;
        CHECK(clampIntValue(5, row) == 5);
        CHECK(clampIntValue(-3, row) == 1);
        CHECK(clampIntValue(99, row) == 10);
        CHECK(clampFloatValue(5.0, row) == doctest::Approx(5.0));
        CHECK(clampFloatValue(-3.0, row) == doctest::Approx(1.0));
        CHECK(clampFloatValue(99.0, row) == doctest::Approx(10.0));
        GridRow free;
        CHECK(clampIntValue(-300, free) == -300);
        CHECK(clampFloatValue(1e9, free) == doctest::Approx(1e9));
    }

    TEST_CASE("float format round-trips short values") {
        CHECK(formatFloatValue(0.5) == "0.5");
        CHECK(formatFloatValue(75.0) == "75");
        double back = 0.0;
        CHECK(parseFloatValue(formatFloatValue(0.1 + 0.2), back));
    }

    TEST_CASE("commit validates and canonicalizes per kind") {
        GridRow text;
        text.kind = ArgKind::Text;
        CommitResult t = commitValue(text, "  hello  ");
        CHECK(t.ok);
        CHECK(t.value == "  hello  ");

        GridRow num;
        num.kind = ArgKind::Int;
        num.hasRange = true;
        num.rangeMin = 0.0;
        num.rangeMax = 100.0;
        CommitResult clamped = commitValue(num, "999");
        CHECK(clamped.ok);
        CHECK(clamped.value == "100");
        CommitResult bad = commitValue(num, "abc");
        CHECK(!bad.ok);

        GridRow flt;
        flt.kind = ArgKind::Float;
        CommitResult f = commitValue(flt, "0.50");
        CHECK(f.ok);
        CHECK(f.value == "0.5");

        GridRow en;
        en.kind = ArgKind::Enum;
        CHECK(!commitValue(en, "4").ok);
        GridRow b;
        b.kind = ArgKind::Bool;
        CHECK(!commitValue(b, "true").ok);
    }

    TEST_CASE("edit buffer inserts and filters text") {
        EditState ed;
        editBegin(ed, "12");
        CHECK(ed.selectAll);
        editInsertText(ed, "34", "0123456789");
        CHECK(ed.text == "34");
        CHECK(ed.cursor == 2);
        editInsertText(ed, "a5", "0123456789");
        CHECK(ed.text == "345");
    }

    TEST_CASE("edit buffer moves and deletes across utf8") {
        EditState ed;
        editBegin(ed, "a\xC3\xA9");
        editClearSelection(ed);
        editMoveLeft(ed);
        CHECK(ed.cursor == 1);
        editMoveLeft(ed);
        CHECK(ed.cursor == 0);
        editMoveRight(ed);
        CHECK(ed.cursor == 1);
        editMoveEnd(ed);
        CHECK(ed.cursor == 3);
        editBackspace(ed);
        CHECK(ed.text == "a");
        editMoveHome(ed);
        editDelete(ed);
        CHECK(ed.text == "");
    }

    TEST_CASE("edit select-all replaces on next input") {
        EditState ed;
        editBegin(ed, "hello");
        editBackspace(ed);
        CHECK(ed.text == "");
        editBegin(ed, "hello");
        editMoveRight(ed);
        CHECK(!ed.selectAll);
        CHECK(ed.cursor == 5);
    }

    TEST_CASE("hit rows and header") {
        CHECK(hitRow(10.0f, 0.0f, 24.0f, 22.0f, 4, 0.0f, false) == -1);
        CHECK(hitHeader(10.0f, 0.0f, 24.0f, 0.0f));
        CHECK(hitRow(24.0f, 0.0f, 24.0f, 22.0f, 4, 0.0f, false) == 0);
        CHECK(hitRow(45.0f, 0.0f, 24.0f, 22.0f, 4, 0.0f, false) == 0);
        CHECK(hitRow(46.0f, 0.0f, 24.0f, 22.0f, 4, 0.0f, false) == 1);
        CHECK(hitRow(200.0f, 0.0f, 24.0f, 22.0f, 4, 0.0f, false) == -1);
        CHECK(hitRow(30.0f, 0.0f, 24.0f, 22.0f, 4, 0.0f, true) == -1);
        CHECK(hitRow(30.0f, 0.0f, 24.0f, 22.0f, 4, 22.0f, false) == 1);
    }

    TEST_CASE("scroll clamps to content") {
        CHECK(contentHeight(4, 22.0f, 24.0f, false) == doctest::Approx(112.0f));
        CHECK(contentHeight(4, 22.0f, 24.0f, true) == doctest::Approx(24.0f));
        CHECK(clampScroll(-5.0f, 200.0f, 100.0f) == doctest::Approx(0.0f));
        CHECK(clampScroll(500.0f, 200.0f, 100.0f) == doctest::Approx(100.0f));
        CHECK(clampScroll(30.0f, 200.0f, 100.0f) == doctest::Approx(30.0f));
        CHECK(clampScroll(30.0f, 50.0f, 100.0f) == doctest::Approx(0.0f));
    }
}
