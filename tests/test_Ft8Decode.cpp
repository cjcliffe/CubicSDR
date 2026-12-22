// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"

#include <common/monitor.h>
#include <ft8/decode.h>

#include <vector>

TEST_SUITE("Ft8Decode") {
    TEST_CASE("monitor lifecycle links from C++") {
        monitor_t mon;
        monitor_config_t cfg;
        cfg.f_min = 200.0f;
        cfg.f_max = 3000.0f;
        cfg.sample_rate = 12000;
        cfg.time_osr = 2;
        cfg.freq_osr = 2;
        cfg.protocol = FTX_PROTOCOL_FT8;
        monitor_init(&mon, &cfg);
        CHECK(mon.wf.max_blocks > 0);
        std::vector<float> frame(mon.block_size, 0.0f);
        monitor_process(&mon, frame.data());
        CHECK(mon.wf.num_blocks == 1);
        ftx_candidate_t heap[4];
        CHECK(ftx_find_candidates(&mon.wf, 4, heap, 10) == 0);
        monitor_reset(&mon);
        CHECK(mon.wf.num_blocks == 0);
        monitor_free(&mon);
    }
}
