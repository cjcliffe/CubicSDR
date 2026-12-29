// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include "doctest.h"
#include "sdr/SoundCardIQ.h"

TEST_SUITE("SoundCardIQ") {
    TEST_CASE("sound cards default to the common radio I/Q rate") {
        CHECK(defaultDeviceSampleRate("audio", 2500000) == 48000);
    }

    TEST_CASE("serial radios default to the common radio I/Q rate") {
        CHECK(defaultDeviceSampleRate(SERIAL_IQ_DRIVER, 2500000) == 48000);
    }

    TEST_CASE("other drivers keep the preferred rate") {
        CHECK(defaultDeviceSampleRate("rtlsdr", 2500000) == 2500000);
        CHECK(defaultDeviceSampleRate("remote", 2500000) == 2500000);
        CHECK(defaultDeviceSampleRate("", 2500000) == 2500000);
    }

    TEST_CASE("stereo inputs default to I/Q") {
        CHECK(defaultSoundCardChannels(2, "mono_l") == "stereo_iq");
        CHECK(defaultSoundCardChannels(8, "mono_l") == "stereo_iq");
    }

    TEST_CASE("mono and unknown inputs keep the driver default") {
        CHECK(defaultSoundCardChannels(1, "mono_l") == "mono_l");
        CHECK(defaultSoundCardChannels(0, "mono_l") == "mono_l");
    }
}
