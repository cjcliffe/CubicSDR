// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "doctest.h"
#include "sdr/IQRecorderThread.h"
#include "sdr/SigMFRecorder.h"

namespace {

std::string readFile(const std::string &path) {
    std::ifstream in(path.c_str(), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool contains(const std::string &text, const std::string &part) {
    return text.find(part) != std::string::npos;
}

size_t countOf(const std::string &text, const std::string &part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) {
        count++;
    }
    return count;
}

void removeRecording(const std::string &basePath) {
    std::remove((basePath + ".sigmf-data").c_str());
    std::remove((basePath + ".sigmf-meta").c_str());
}

IQBlockTag tagAt(long long streamIndex, long long frequency = 14074000, long long sampleRate = 100) {
    IQBlockTag tag;
    tag.sampleRate = sampleRate;
    tag.frequency = frequency;
    tag.streamIndex = streamIndex;
    // 2021-01-01T00:00:00.250Z
    tag.time = std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::milliseconds(1609459200250LL)));
    return tag;
}

const std::vector<int16_t> kTenSamples(20, 7);

} // namespace

TEST_SUITE("IQRecorder") {
    TEST_CASE("samples scale to 16 bit and clip") {
        CHECK(SigMFRecorder::toSample(0.0f) == 0);
        CHECK(SigMFRecorder::toSample(0.5f) == 16384);
        CHECK(SigMFRecorder::toSample(1.0f) == 32767);
        CHECK(SigMFRecorder::toSample(3.0f) == 32767);
        CHECK(SigMFRecorder::toSample(-3.0f) == -32767);
        CHECK(SigMFRecorder::toSample(std::stof("nan")) == 0);
    }

    TEST_CASE("a recording has interleaved data and matching metadata") {
        SigMFRecorder recorder(".", "My \"radio\"", "CubicSDR test", 0);
        REQUIRE(recorder.write(tagAt(0), {1, -2, 3, -4}));
        std::string base = recorder.getBasePath();
        CHECK(contains(readFile(base + ".sigmf-meta"), "\"core:sample_start\": 0"));
        CHECK(recorder.close());

        std::string data = readFile(base + ".sigmf-data");
        REQUIRE(data.size() == 8);
        CHECK(data == std::string("\x01\x00\xfe\xff\x03\x00\xfc\xff", 8));

        std::string meta = readFile(base + ".sigmf-meta");
        CHECK(contains(meta, "\"core:datatype\": \"ci16_le\""));
        CHECK(contains(meta, "\"core:sample_rate\": 100"));
        CHECK(contains(meta, "\"core:frequency\": 14074000"));
        CHECK(contains(meta, "\"core:datetime\": \"2021-01-01T00:00:00.250Z\""));
        CHECK(contains(meta, "\"core:hw\": \"My \\\"radio\\\"\""));
        removeRecording(base);
    }

    TEST_CASE("contiguous blocks share one capture, a retune adds another") {
        SigMFRecorder recorder(".", "", "", 0);
        REQUIRE(recorder.write(tagAt(0), kTenSamples));
        std::string base = recorder.getBasePath();
        REQUIRE(recorder.write(tagAt(10), kTenSamples));
        REQUIRE(recorder.write(tagAt(20, 7074000), kTenSamples));
        CHECK(recorder.getBasePath() == base);
        CHECK(recorder.close());

        std::string meta = readFile(base + ".sigmf-meta");
        CHECK(countOf(meta, "core:sample_start") == 2);
        CHECK(contains(meta, "\"core:sample_start\": 20, \"core:global_index\": 20, \"core:frequency\": 7074000"));
        removeRecording(base);
    }

    TEST_CASE("dropped samples show up as a jump in the global index") {
        SigMFRecorder recorder(".", "", "", 0);
        REQUIRE(recorder.write(tagAt(1000), kTenSamples));
        REQUIRE(recorder.write(tagAt(1050), kTenSamples));
        CHECK(recorder.close());
        std::string meta = readFile(recorder.getBasePath() + ".sigmf-meta");
        CHECK(contains(meta, "\"core:sample_start\": 0, \"core:global_index\": 0"));
        CHECK(contains(meta, "\"core:sample_start\": 10, \"core:global_index\": 50"));
        removeRecording(recorder.getBasePath());
    }

    TEST_CASE("a rate change starts a new recording") {
        SigMFRecorder recorder(".", "", "", 0);
        REQUIRE(recorder.write(tagAt(0), kTenSamples));
        std::string first = recorder.getBasePath();
        REQUIRE(recorder.write(tagAt(10, 14074000, 200), kTenSamples));
        std::string second = recorder.getBasePath();
        CHECK(first != second);
        CHECK(recorder.close());
        CHECK(contains(readFile(second + ".sigmf-meta"), "\"core:sample_rate\": 200"));
        removeRecording(first);
        removeRecording(second);
    }

    TEST_CASE("the time limit starts a new recording without overwriting") {
        SigMFRecorder recorder(".", "", "", 1);
        const std::vector<int16_t> oneSecond(200, 1);
        REQUIRE(recorder.write(tagAt(0), oneSecond));
        std::string first = recorder.getBasePath();
        REQUIRE(recorder.write(tagAt(100), oneSecond));
        std::string second = recorder.getBasePath();
        CHECK(first != second);
        CHECK(recorder.close());
        CHECK(readFile(first + ".sigmf-data").size() == 400);
        CHECK(readFile(second + ".sigmf-data").size() == 400);
        removeRecording(first);
        removeRecording(second);
    }

    TEST_CASE("an unwritable folder is reported") {
        SigMFRecorder recorder("missing_iq_folder/nested", "", "", 0);
        CHECK_FALSE(recorder.write(tagAt(0), kTenSamples));
    }

    TEST_CASE("the thread writes everything queued before it stops") {
        IQRecorderThread recorder(".", "", "", 0);
        auto block = std::make_shared<std::vector<float>>(200, 0.5f);
        for (int i = 0; i < 50; i++) {
            recorder.record(block, block->data(), 100, 48000, 14074000);
        }
        recorder.terminate();
        std::thread thread(&IQRecorderThread::threadMain, &recorder);
        thread.join();
        CHECK_FALSE(recorder.hasFailed());
        CHECK(recorder.getDroppedSamples() == 0);
        CHECK(recorder.getBytesWritten() == 50 * 100 * 4);
        CHECK(block.use_count() == 1);
        std::string base = recorder.getBasePath();
        CHECK(readFile(base + ".sigmf-data").size() == 50 * 100 * 4);
        removeRecording(base);
    }

    TEST_CASE("a discontinuity starts a new capture") {
        SigMFRecorder recorder(".", "", "", 0);
        REQUIRE(recorder.write(tagAt(0, 1), kTenSamples));
        std::string base = recorder.getBasePath();
        IQBlockTag tag = tagAt(10, 1);
        tag.discontinuity = true;
        REQUIRE(recorder.write(tag, kTenSamples));
        CHECK(recorder.close());
        std::string meta = readFile(base + ".sigmf-meta");
        CHECK(countOf(meta, "core:sample_start") == 2);
        CHECK(contains(meta, "\"core:sample_start\": 10, \"core:global_index\": 10"));
        removeRecording(base);
    }

    TEST_CASE("a full queue drops and counts instead of blocking") {
        IQRecorderThread recorder("missing_iq_folder", "", "", 0, 2);
        auto block = std::make_shared<std::vector<float>>(200, 0.5f);
        for (int i = 0; i < 5; i++) {
            recorder.record(block, block->data(), 100, 48000, 14074000);
        }
        CHECK(recorder.getDroppedSamples() == 300);

        recorder.terminate();
        std::thread thread(&IQRecorderThread::threadMain, &recorder);
        thread.join();
        CHECK(recorder.hasFailed());
        CHECK(recorder.getBytesWritten() == 0);
    }
}
