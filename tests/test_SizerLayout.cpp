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
    CHECK(rects[1].w == doctest::Approx(99.75f));
    CHECK(rects[2].x == doctest::Approx(100.75f));
    CHECK(rects[2].w == doctest::Approx(299.25f));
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
    CHECK(rects[1].h == doctest::Approx(149.5f));
    CHECK(rects[2].y == doctest::Approx(150.5f));
    CHECK(rects[2].h == doctest::Approx(149.5f));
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
    CHECK(rects[1].w == doctest::Approx(199.5f));
    CHECK(rects[2].x == doctest::Approx(200.5f));
    CHECK(rects[2].w == doctest::Approx(199.5f));
    CHECK(rects[2].h == doctest::Approx(199.5f));
    CHECK(rects[3].y == doctest::Approx(200.5f));
    CHECK(rects[3].h == doctest::Approx(199.5f));
}

TEST_CASE("drag moves divider and clamps to minimums") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.5f);
    layout.setRoot(split);
    layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    CHECK(layout.drag(split, 100.0f));
    CHECK(layout.getFrac(split) == doctest::Approx(100.0f / 399.0f));
    CHECK(layout.drag(split, 10000.0f));
    CHECK(layout.getFrac(split) == doctest::Approx(359.0f / 399.0f));
    CHECK(layout.drag(split, -10000.0f));
    CHECK(layout.getFrac(split) == doctest::Approx(40.0f / 399.0f));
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
    CHECK(small[1].w == doctest::Approx(99.75f));
    CHECK(big[1].w == doctest::Approx(199.75f));
}

TEST_CASE("minimums hold under tiny spans") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.5f);
    layout.setRoot(split);
    auto rects = layout.layout(Rect{0.0f, 0.0f, 50.0f, 300.0f});
    REQUIRE(rects.size() == 2);
    CHECK(rects[1].w == doctest::Approx(9.0f));
    CHECK(rects[2].x == doctest::Approx(10.0f));
    CHECK(rects[2].w == doctest::Approx(40.0f));
    CHECK(!layout.drag(split, 25.0f));
}

TEST_CASE("empty layout produces no rects") {
    Layout layout;
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    CHECK(rects.empty());
}

TEST_CASE("hidden leaf yields its space to the sibling") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.25f);
    layout.setRoot(split);
    REQUIRE(layout.setPanelVisible(1, false));
    CHECK(!layout.panelVisible(1));
    CHECK(layout.panelVisible(2));
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    REQUIRE(rects.size() == 1);
    CHECK(rects[2].x == doctest::Approx(0.0f));
    CHECK(rects[2].w == doctest::Approx(400.0f));
    CHECK(!layout.splitActive(split));
    REQUIRE(layout.setPanelVisible(1, true));
    rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    REQUIRE(rects.size() == 2);
    CHECK(rects[1].w == doctest::Approx(99.75f));
    CHECK(layout.splitActive(split));
    CHECK(!layout.setPanelVisible(99, false));
}

TEST_CASE("hidden nested leaf collapses through parents") {
    Layout layout;
    int a = layout.addPanel(1);
    int b = layout.addPanel(2);
    int c = layout.addPanel(3);
    int right = layout.addSplit(false, b, c, 0.5f);
    int root = layout.addSplit(true, a, right, 0.5f);
    layout.setRoot(root);
    REQUIRE(layout.setPanelVisible(2, false));
    REQUIRE(layout.setPanelVisible(3, false));
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 400.0f});
    REQUIRE(rects.size() == 1);
    CHECK(rects[1].w == doctest::Approx(400.0f));
    CHECK(!layout.splitActive(root));
}

TEST_CASE("fixed split sizes in pixels and refuses drags") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.5f);
    layout.setRoot(split);
    layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    REQUIRE(layout.setFixed(split, 28.0f));
    CHECK(layout.isFixed(split));
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    CHECK(rects[1].w == doctest::Approx(28.0f));
    CHECK(rects[2].x == doctest::Approx(29.0f));
    CHECK(rects[2].w == doctest::Approx(371.0f));
    CHECK(layout.splitFirstPx(split) == doctest::Approx(28.0f));
    CHECK(!layout.drag(split, 200.0f));
    CHECK(layout.getFrac(split) == doctest::Approx(0.5f));
    REQUIRE(layout.setFixed(split, -1.0f));
    CHECK(!layout.isFixed(split));
    CHECK(!layout.setFixed(99, 10.0f));
}

TEST_CASE("fixed second pins the trailing pane") {
    Layout layout;
    int top = layout.addPanel(1);
    int bottom = layout.addPanel(2);
    int split = layout.addSplit(false, top, bottom, 0.5f);
    layout.setRoot(split);
    REQUIRE(layout.setFixedSecond(split, 84.0f));
    CHECK(layout.isFixed(split));
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    CHECK(rects[2].h == doctest::Approx(84.0f));
    CHECK(rects[2].y == doctest::Approx(216.0f));
    CHECK(rects[1].h == doctest::Approx(215.0f));
    CHECK(!layout.drag(split, 100.0f));
    CHECK(!layout.setFixedSecond(99, 10.0f));
}

TEST_CASE("split ids enumerate splits only") {
    Layout layout;
    int a = layout.addPanel(1);
    int b = layout.addPanel(2);
    int c = layout.addPanel(3);
    int right = layout.addSplit(false, b, c, 0.5f);
    int root = layout.addSplit(true, a, right, 0.5f);
    layout.setRoot(root);
    std::vector<int> ids = layout.splitIds();
    REQUIRE(ids.size() == 2);
    CHECK(ids[0] == right);
    CHECK(ids[1] == root);
}

TEST_CASE("split minimums override defaults") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.0f);
    layout.setRoot(split);
    REQUIRE(layout.setSplitMins(split, 12.0f, 200.0f));
    auto rects = layout.layout(Rect{0.0f, 0.0f, 400.0f, 300.0f});
    CHECK(rects[1].w == doctest::Approx(12.0f));
    CHECK(!layout.setSplitMins(99, 1.0f, 1.0f));
}

TEST_CASE("clearFixed restores fractional sizing and dragging") {
    Layout layout;
    int left = layout.addPanel(1);
    int right = layout.addPanel(2);
    int split = layout.addSplit(true, left, right, 0.25f);
    layout.setRoot(split);
    Rect container{0.0f, 0.0f, 400.0f, 300.0f};
    REQUIRE(layout.setFixed(split, 28.0f));
    auto fixed = layout.layout(container);
    REQUIRE(fixed[1].w == doctest::Approx(28.0f));
    REQUIRE(layout.setFrac(split, 0.25f));
    auto stuck = layout.layout(container);
    CHECK(stuck[1].w == doctest::Approx(28.0f));
    CHECK(layout.drag(split, 200.0f) == false);
    REQUIRE(layout.clearFixed(split));
    auto freed = layout.layout(container);
    CHECK(freed[1].w == doctest::Approx(99.75f));
    CHECK(layout.drag(split, 200.0f) == true);
    CHECK(!layout.clearFixed(99));
}
