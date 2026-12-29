// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <chrono>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

struct IQBlockTag {
    long long sampleRate = 0;
    long long frequency = 0;
    // Position in the device stream, counting samples that were dropped
    // before they could be written.
    long long streamIndex = 0;
    // Samples were lost ahead of this block, in an unknown amount.
    bool discontinuity = false;
    std::chrono::system_clock::time_point time;
};

// Writes I/Q blocks as SigMF recordings: a .sigmf-data file of interleaved
// 16-bit samples plus a .sigmf-meta JSON file. Retunes and gaps start a new
// capture segment in the same recording; a sample rate change or the file
// time limit starts a new recording.
class SigMFRecorder {
public:
    SigMFRecorder(const std::string &directory, const std::string &hardware, const std::string &software,
        int fileTimeLimitSeconds);
    ~SigMFRecorder();

    SigMFRecorder(const SigMFRecorder &) = delete;
    SigMFRecorder &operator=(const SigMFRecorder &) = delete;

    static int16_t toSample(float value);

    // iq holds interleaved I and Q values. Returns false when the files
    // cannot be written.
    bool write(const IQBlockTag &tag, const std::vector<int16_t> &iq);
    bool close();

    // Path of the current or last recording, without the SigMF extensions.
    const std::string &getBasePath() const;

private:
    struct Capture {
        long long sampleStart;
        long long globalIndex;
        long long frequency;
        std::string datetime;
    };

    bool open(const IQBlockTag &tag);
    bool writeMeta() const;

    std::string directory;
    std::string hardware;
    std::string software;
    long long fileTimeLimit;

    std::ofstream dataFile;
    std::string basePath;
    std::vector<Capture> captures;
    long long sampleRate = 0;
    long long samplesInFile = 0;
    long long fileStreamStart = 0;
    long long nextStreamIndex = 0;
};
