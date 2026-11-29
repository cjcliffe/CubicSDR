// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include <doctest.h>

#include "SizerLayout.h"

using namespace SizerLayout;

TEST_CASE("single panel fills container") {
    Layout layout;
    int panel = layout.addPanel(7);
    layout.setRoot(panel);
    Rect container{10.0f, 20.0f, 300.0f, 200.0f};
    auto rects = layout.layout(container);
    REQUIRE(rects.count(7) == 1);
    CHECK(rects[7].x == doctest::Approx(10.0f));
    CHECK(rects[7].y == doctest::Approx(20.0f));
    CHECK(rects[7].w == doctest::Approx(300.0f));
    CHECK(rects[7].h == doctest::Approx(200.0f));
}

TEST_CASE("vertical split divides width by fraction") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.25f);
    layout.setRoot(split);
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    REQUIRE(rects.size() == 2);
    CHECK(rects[1].w == doctest::Approx(100.0f));
    CHECK(rects[2].x == doctest::Approx(100.0f));
    CHECK(rects[2].w == doctest::Approx(300.0f));
    CHECK(rects[1].h == doctest::Approx(300.0f));
    CHECK(rects[2].h == doctest::Approx(300.0f));
}

TEST_CASE("horizontal split divides height by fraction") {
    Layout layout;
    int top = layout.addPanel(1);
    int bottom = layout.addPanel(2);
    int split = layout.addSplit(false, top, bottom, 0.5f);
    layout.setRoot(split);
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    REQUIRE(rects.size() == 2);
    CHECK(rects[1].h == doctest::Approx(150.0f));
    CHECK(rects[2].y == doctest::Approx(150.0f));
    CHECK(rects[2].h == doctest::Approx(150.0f));
}

TEST_CASE("nested splits compose") {
    Layout layout;
    int a = layout.addPanel(1);
    int b = layout.addPanel(2);
    int c = layout.addPanel(3);
    int right = layout.addSplit(false, b, c, 0.5f);
    int root = layout.addSplit(true, a, right, 0.5f);
    layout.setRoot(root);
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 400.0f});
    REQUIRE(rects.size() == 3);
    CHECK(rects[1].w == doctest::Approx(200.0f));
    CHECK(rects[2].x == doctest::Approx(200.0f));
    CHECK(rects[2].w == doctest::Approx(200.0f));
    CHECK(rects[2].h == doctest::Approx(200.0f));
    CHECK(rects[3].y == doctest::Approx(200.0f));
    CHECK(rects[3].h == doctest::Approx(200.0f));
}

TEST_CASE("drag moves divider and clamps to minimums") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.5f);
    layout.setRoot(split);
    layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    CHECK(layout.drag(split, 100.0f));
    CHECK(layout.getFrac(split) == doctest::Approx(0.25f));
    CHECK(layout.drag(split, 10000.0f));
    CHECK(layout.getFrac(split) == doctest::Approx(0.9f));
    CHECK(layout.drag(split, -10000.0f));
    CHECK(layout.getFrac(split) == doctest::Approx(0.1f));
}

TEST_CASE("drag before layout and bad ids fail") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.5f);
    layout.setRoot(split);
    CHECK(!layout.drag(split, 100.0f));
    CHECK(!layout.drag(99, 100.0f));
    CHECK(!layout.drag(left, 100.0f));
    CHECK(layout.getFrac(99) == doctest::Approx(-1.0f));
    CHECK(!layout.setFrac(99, 0.5f));
}

TEST_CASE("resize keeps fractions") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.25f);
    layout.setRoot(split);
    auto small = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    auto big = layout.layout(Rect{0.0f, 0.0f, 800.0f, 600.0f});
    CHECK(small[1].w == doctest::Approx(100.0f));
    CHECK(big[1].w == doctest::Approx(200.0f));
}

TEST_CASE("minimums hold under tiny spans") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.5f);
    layout.setRoot(split);
    auto rects = layout.layout(Rect{0.0f, 0.0f, 50.0f, 300.0f});
    REQUIRE(rects.size() == 2);
    CHECK(rects[1].w == doctest::Approx(10.0f));
    CHECK(rects[2].x == doctest::Approx(10.0f));
    CHECK(rects[2].w == doctest::Approx(40.0f));
    CHECK(!layout.drag(split, 25.0f));
}

TEST_CASE("empty layout produces no rects") {
    Layout layout;
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    CHECK(rects.empty());
}
