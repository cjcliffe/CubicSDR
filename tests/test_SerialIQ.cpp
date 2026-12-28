// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include <cstdint>
#include <stdexcept>
#include <vector>

#include "doctest.h"
#include "sdr/SerialIQDecoder.h"
#include "util/SerialStream.h"

#ifdef __linux__
#include <cstdlib>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

std::vector<float> decodeAll(SerialIQDecoder &decoder, const std::vector<uint8_t> &bytes) {
    std::vector<float> out(bytes.size() + 2);
    out.resize(2 * decoder.decode(bytes.data(), bytes.size(), out.data()));
    return out;
}

} // namespace

TEST_SUITE("SerialIQ") {
    TEST_CASE("16-bit samples are little-endian I then Q") {
        SerialIQDecoder decoder;
        std::vector<float> out = decodeAll(decoder, {0x00, 0x40, 0x00, 0x80});
        REQUIRE(out.size() == 2);
        CHECK(out[0] == doctest::Approx(0.5));
        CHECK(out[1] == doctest::Approx(-1.0));
    }

    TEST_CASE("32-bit float samples are little-endian I then Q") {
        SerialIQDecoder decoder;
        decoder.setFormat(SerialIQFormat::F32);
        CHECK(decodeAll(decoder, {0x00, 0x00, 0x00, 0x3f, 0x00}).empty());
        CHECK(decoder.bytesFor(1) == 3);
        std::vector<float> out = decodeAll(decoder, {0x00, 0x80, 0xbe});
        REQUIRE(out.size() == 2);
        CHECK(out[0] == doctest::Approx(0.5));
        CHECK(out[1] == doctest::Approx(-0.25));
    }

    TEST_CASE("32-bit float garbage becomes silence") {
        SerialIQDecoder decoder;
        decoder.setFormat(SerialIQFormat::F32);
        std::vector<float> out = decodeAll(decoder, {0x00, 0x00, 0xc0, 0x7f, 0xff, 0xff, 0x7f, 0x7f});
        REQUIRE(out.size() == 2);
        CHECK(out[0] == 0.0f);
        CHECK(out[1] == 0.0f);
    }

    TEST_CASE("8-bit samples decode signed or unsigned") {
        SerialIQDecoder decoder;
        decoder.setFormat(SerialIQFormat::S8);
        std::vector<float> out = decodeAll(decoder, {0x40, 0x80});
        REQUIRE(out.size() == 2);
        CHECK(out[0] == doctest::Approx(0.5));
        CHECK(out[1] == doctest::Approx(-1.0));

        decoder.setFormat(SerialIQFormat::U8);
        out = decodeAll(decoder, {0xff, 0x00});
        REQUIRE(out.size() == 2);
        CHECK(out[0] == doctest::Approx(127.5 / 128));
        CHECK(out[1] == doctest::Approx(-127.5 / 128));
    }

    TEST_CASE("samples split across reads are joined") {
        SerialIQDecoder decoder;
        CHECK(decodeAll(decoder, {0x00, 0x40, 0x00}).empty());
        CHECK(decoder.bytesFor(1) == 1);
        std::vector<float> out = decodeAll(decoder, {0x20, 0x00});
        REQUIRE(out.size() == 2);
        CHECK(out[0] == doctest::Approx(0.5));
        CHECK(out[1] == doctest::Approx(0.25));
        CHECK(decoder.bytesFor(2) == 7);
    }

    TEST_CASE("skipping bytes realigns the stream") {
        SerialIQDecoder decoder;
        decoder.skipBytes(3);
        std::vector<float> out = decodeAll(decoder, {1, 2, 3, 0x00, 0x40, 0x00, 0x20});
        REQUIRE(out.size() == 2);
        CHECK(out[0] == doctest::Approx(0.5));
        CHECK(out[1] == doctest::Approx(0.25));
    }

    TEST_CASE("changing to 8-bit keeps I and Q in place") {
        SerialIQDecoder decoder;
        CHECK(decodeAll(decoder, {1, 2, 0x40}).empty());
        decoder.setFormat(SerialIQFormat::S8);
        std::vector<float> out = decodeAll(decoder, {0x20});
        REQUIRE(out.size() == 2);
        CHECK(out[0] == doctest::Approx(0.5));
        CHECK(out[1] == doctest::Approx(0.25));
    }

    TEST_CASE("format names round trip and unknown ones are refused") {
        for (const char *name : {"CF32", "CS16", "CS8", "CU8"}) {
            SerialIQFormat format;
            REQUIRE(parseSerialIQFormat(name, format));
            CHECK(serialIQFormatName(format) == name);
        }
        SerialIQFormat format;
        CHECK_FALSE(parseSerialIQFormat("CS32", format));
    }

    TEST_CASE("a missing port is reported") {
        SerialStream stream;
        CHECK_THROWS_AS(stream.open("no_such_serial_port", 115200), std::runtime_error);
        CHECK_FALSE(stream.isOpen());
    }

#ifdef __linux__
    TEST_CASE("bytes arrive unchanged and a closed port is noticed") {
        int radio = posix_openpt(O_RDWR | O_NOCTTY);
        REQUIRE(radio >= 0);
        REQUIRE(grantpt(radio) == 0);
        REQUIRE(unlockpt(radio) == 0);

        SerialStream stream;
        stream.open(ptsname(radio), 2000000);
        CHECK_THROWS_AS(stream.setBaud(12345), std::runtime_error);
        stream.restart();
        uint8_t in[256];
        CHECK(stream.read(in, sizeof(in), 0) == 0);

        uint8_t sent[256];
        for (int i = 0; i < 256; i++) {
            sent[i] = (uint8_t)i;
        }
        REQUIRE(write(radio, sent, sizeof(sent)) == (ssize_t)sizeof(sent));
        size_t got = 0;
        while (got < sizeof(in)) {
            int count = stream.read(in + got, sizeof(in) - got, 1000);
            REQUIRE(count > 0);
            got += (size_t)count;
        }
        CHECK(std::vector<uint8_t>(in, in + 256) == std::vector<uint8_t>(sent, sent + 256));
        CHECK_FALSE(stream.takeOverrun());

        close(radio);
        CHECK(stream.read(in, sizeof(in), 1000) == -1);
    }
#endif
}
