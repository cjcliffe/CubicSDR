// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "viewmodel/ModeSelector.h"

using namespace ModeSelector;

TEST_SUITE("ModeSelector") {
    TEST_CASE("release selects clicked choice") {
        ReleaseResult picked = resolveRelease(0, 2, false, true, false);
        CHECK(picked.selection == 2);
        CHECK(picked.changed);
        ReleaseResult reclick = resolveRelease(2, 2, false, true, false);
        CHECK(reclick.selection == 2);
        CHECK(reclick.changed);
        ReleaseResult drag = resolveRelease(2, 0, false, false, false);
        CHECK(drag.selection == 2);
        CHECK(!drag.changed);
    }

    TEST_CASE("release toggles off on reselect") {
        ReleaseResult off = resolveRelease(2, 2, true, true, false);
        CHECK(off.selection == -1);
        CHECK(off.changed);
        ReleaseResult switchChoice = resolveRelease(2, 1, true, true, false);
        CHECK(switchChoice.selection == 1);
        CHECK(switchChoice.changed);
        ReleaseResult stillOff = resolveRelease(-1, 0, true, false, false);
        CHECK(stillOff.selection == -1);
        CHECK(!stillOff.changed);
    }

    TEST_CASE("release ignores disabled control") {
        ReleaseResult held = resolveRelease(2, 0, false, true, true);
        CHECK(held.selection == 2);
        CHECK(!held.changed);
    }

    TEST_CASE("pulse phase follows wall clock") {
        CHECK(pulsePhaseAt(0) == 0.0f);
        CHECK(pulsePhaseAt(500) == doctest::Approx(1.5707963).epsilon(1e-5));
        CHECK(pulsePhaseAt(1000) == doctest::Approx(3.1415927).epsilon(1e-5));
        CHECK(pulsePhaseAt(2000) == 0.0f);
        CHECK(pulsePhaseAt(2500) == doctest::Approx(1.5707963).epsilon(1e-5));
    }

    TEST_CASE("pulse blend breathes between off and on") {
        CHECK(pulseBlend(0.0f) == doctest::Approx(0.5));
        CHECK(pulseBlend(1.5707963f) == doctest::Approx(1.0));
        CHECK(pulseBlend(3.1415927f) == doctest::Approx(0.5));
        CHECK(pulseBlend(4.7123890f) == doctest::Approx(0.0));
    }

    TEST_CASE("minimum row height shrinks with the panel") {
        CHECK(minRowHeight(18.0f, 400.0f) == doctest::Approx(32.0f));
        CHECK(minRowHeight(18.0f, 320.0f) == doctest::Approx(32.0f));
        CHECK(minRowHeight(16.0f, 160.0f) == doctest::Approx(23.0f));
        CHECK(minRowHeight(16.0f, 80.0f) == doctest::Approx(20.0f));
        CHECK(minRowHeight(16.0f, 0.0f) == doctest::Approx(20.0f));
    }

    TEST_CASE("scroll engages only when crowded with room for arrows") {
        CHECK(!needsScroll(11, 32.0f, 400.0f, 20.0f));
        CHECK(needsScroll(11, 32.0f, 300.0f, 20.0f));
        CHECK(!needsScroll(11, 32.0f, 70.0f, 20.0f));
        CHECK(!needsScroll(0, 32.0f, 100.0f, 20.0f));
        CHECK(!needsScroll(11, 32.0f, 352.0f, 20.0f));
    }

    TEST_CASE("crowded page holds whole rows at minimum height") {
        CHECK(scrollVisibleCount(300.0f, 20.0f, 32.0f) == 8);
        CHECK(scrollVisibleCount(296.0f, 20.0f, 32.0f) == 8);
        CHECK(scrollVisibleCount(72.0f, 20.0f, 32.0f) == 1);
        CHECK(scrollVisibleCount(40.0f, 20.0f, 32.0f) == 1);
        CHECK(scrollVisibleCount(300.0f, 20.0f, 0.0f) == 0);
    }

    TEST_CASE("first row clamps to content") {
        CHECK(maxFirstRow(11, 8) == 3);
        CHECK(maxFirstRow(4, 4) == 0);
        CHECK(clampFirstRow(-1, 11, 8) == 0);
        CHECK(clampFirstRow(9, 11, 8) == 3);
        CHECK(clampFirstRow(2, 11, 8) == 2);
    }

    TEST_CASE("arrow steps move one row and stop at ends") {
        CHECK(stepFirstRow(0, 1, 11, 8) == 1);
        CHECK(stepFirstRow(0, -1, 11, 8) == 0);
        CHECK(stepFirstRow(3, 1, 11, 8) == 3);
    }

    TEST_CASE("wheel notches become row steps with the rest kept") {
        WheelSteps whole = consumeWheel(1.7f);
        CHECK(whole.steps == 1);
        CHECK(whole.rest == doctest::Approx(0.7f));
        WheelSteps down = consumeWheel(-2.3f);
        CHECK(down.steps == -2);
        CHECK(down.rest == doctest::Approx(-0.3f));
        WheelSteps partial = consumeWheel(0.5f);
        CHECK(partial.steps == 0);
        CHECK(partial.rest == doctest::Approx(0.5f));
    }

    TEST_CASE("ensure visible reveals the selection") {
        CHECK(ensureFirstVisible(5, 1, 11, 8) == 1);
        CHECK(ensureFirstVisible(0, 10, 11, 8) == 3);
        CHECK(ensureFirstVisible(2, 5, 11, 8) == 2);
        CHECK(ensureFirstVisible(99, -1, 11, 8) == 3);
    }

    TEST_CASE("visible rows cover whole rows only") {
        ScrollRange top = visibleScrollRows(0, 11, 8);
        CHECK(top.first == 0);
        CHECK(top.last == 8);
        ScrollRange end = visibleScrollRows(3, 11, 8);
        CHECK(end.first == 3);
        CHECK(end.last == 11);
        ScrollRange past = visibleScrollRows(99, 11, 8);
        CHECK(past.first == 3);
        CHECK(past.last == 11);
        ScrollRange empty = visibleScrollRows(0, 0, 0);
        CHECK(empty.first == 0);
        CHECK(empty.last == 0);
    }
}
