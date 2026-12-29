// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include "doctest.h"
#include "sdr/SigMFReader.h"
#include "sdr/SigMFRecorder.h"
#include "util/FileUtil.h"

namespace {

const std::string kBase = "sigmf_reader_test_tmp";

void writeFile(const std::string &path, const std::string &content) {
    std::ofstream out(path.c_str(), std::ios::binary);
    out << content;
}

void removeRecording(const std::string &base) {
    std::remove((base + ".sigmf-data").c_str());
    std::remove((base + ".sigmf-meta").c_str());
}

std::string metaWith(const std::string &global, const std::string &captures = "") {
    return "{\"global\": {" + global + "}, \"captures\": [" + captures + "], \"annotations\": []}";
}

} // namespace

TEST_SUITE("SigMFReader") {
    TEST_CASE("our own recordings play back unchanged, including a retune") {
        IQBlockTag tag;
        tag.sampleRate = 48000;
        tag.frequency = 14074000;
        tag.time = std::chrono::system_clock::now();
        SigMFRecorder recorder(".", "Radio \"one\"", "test", 0);
        REQUIRE(recorder.write(tag, {32767, -32767, 0, 16384}));
        tag.streamIndex = 2;
        tag.frequency = 7074000;
        REQUIRE(recorder.write(tag, {1, 2}));
        REQUIRE(recorder.close());

        {
            SigMFReader reader(recorder.getBasePath() + ".sigmf-data");
            CHECK(reader.getSampleRate() == 48000.0);
            CHECK(reader.getSampleCount() == 3);

            float out[16];
            for (int pass = 0; pass < 2; pass++) {
                CHECK(reader.getFrequency() == 14074000.0);
                REQUIRE(reader.read(out, 8) == 2);
                CHECK(out[0] == doctest::Approx(1.0).epsilon(0.001));
                CHECK(out[1] == doctest::Approx(-1.0).epsilon(0.001));
                CHECK(out[2] == 0.0f);
                CHECK(out[3] == doctest::Approx(0.5).epsilon(0.001));
                CHECK(reader.getFrequency() == 7074000.0);
                CHECK(reader.read(out, 8) == 1);
                CHECK(reader.read(out, 8) == 0);
                reader.rewind();
            }
        }
        removeRecording(recorder.getBasePath());
    }

    TEST_CASE("folders with umlauts work for recording and playback") {
        const std::string directory = "sigmf_test_M\xc3\xbcller";
        REQUIRE(FileUtil::makeDir(directory));
#ifdef _WIN32
        CHECK(_waccess(L"sigmf_test_M\u00fcller", 0) == 0);
#endif
        IQBlockTag tag;
        tag.sampleRate = 48000;
        tag.frequency = 14074000;
        tag.time = std::chrono::system_clock::now();
        SigMFRecorder recorder(directory, "Radio", "test", 0);
        REQUIRE(recorder.write(tag, {1, 2, 3, 4}));
        REQUIRE(recorder.close());
        CHECK(SigMFReader(recorder.getBasePath() + ".sigmf-meta").getSampleCount() == 2);

        removeRecording(recorder.getBasePath());
#ifdef _WIN32
        _rmdir(directory.c_str());
#else
        rmdir(directory.c_str());
#endif
    }

    TEST_CASE("recordings from other programs can be 8-bit or float") {
        writeFile(kBase + ".sigmf-data", std::string("\x40\x80\x00\x20", 4));
        writeFile(kBase + ".sigmf-meta",
            metaWith("\"core:datatype\":\"ci8\",\"core:sample_rate\":2.4e6,\"x\":[1,{\"y\":null}],\"z\":\"a\\\"}\""));
        {
            SigMFReader reader(kBase + ".sigmf-meta");
            CHECK(reader.getSampleRate() == 2400000.0);
            CHECK(reader.getFrequency() == 0.0);
            float out[4];
            REQUIRE(reader.read(out, 2) == 2);
            CHECK(out[0] == doctest::Approx(0.5));
            CHECK(out[1] == doctest::Approx(-1.0));
            CHECK(out[3] == doctest::Approx(0.25));
        }
        writeFile(kBase + ".sigmf-data", std::string("\x00\x00\x00\x3f\x00\x00\x80\xbe", 8));
        writeFile(kBase + ".sigmf-meta", metaWith("\"core:datatype\":\"cf32_le\",\"core:sample_rate\":48000"));
        {
            SigMFReader reader(kBase);
            float out[2];
            REQUIRE(reader.read(out, 1) == 1);
            CHECK(out[0] == doctest::Approx(0.5));
            CHECK(out[1] == doctest::Approx(-0.25));
        }
        removeRecording(kBase);
    }

    TEST_CASE("unusable recordings are refused") {
        CHECK_THROWS_AS(SigMFReader("no_such_recording.sigmf-meta"), std::runtime_error);

        const std::string good = "\"core:datatype\":\"ci16_le\",\"core:sample_rate\":48000";
        writeFile(kBase + ".sigmf-data", "1234");
        for (const std::string &meta : {std::string(""), std::string("{\"global\": {"), std::string("[,]"),
                 std::string(1000, '['), metaWith(good) + "x", metaWith("\"core:datatype\":\"ci16_le\""),
                 metaWith("\"core:datatype\":\"rf32_le\",\"core:sample_rate\":48000"),
                 metaWith(good + ",\"core:num_channels\":2")}) {
            writeFile(kBase + ".sigmf-meta", meta);
            CHECK_THROWS_AS(SigMFReader(kBase + ".sigmf-meta"), std::runtime_error);
        }

        writeFile(kBase + ".sigmf-meta", metaWith(good));
        CHECK_NOTHROW(SigMFReader(kBase + ".sigmf-meta"));
        writeFile(kBase + ".sigmf-data", "");
        CHECK_THROWS_AS(SigMFReader(kBase + ".sigmf-meta"), std::runtime_error);
        removeRecording(kBase);
    }
}
