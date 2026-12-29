// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

#include "sdr/SerialIQDecoder.h"

// Reads single-channel SigMF recordings as float I/Q pairs.
class SigMFReader {
public:
    // Accepts either file of the recording. Throws std::runtime_error with a
    // readable reason.
    explicit SigMFReader(const std::string &path);

    double getSampleRate() const;
    long long getSampleCount() const;
    // Center frequency at the current position; 0 when the file has none.
    double getFrequency() const;

    // Returns the number of I/Q pairs written to out, 0 at the end. Stops
    // early where the frequency changes.
    size_t read(float *out, size_t count);
    void rewind();

private:
    struct Capture {
        long long sampleStart;
        double frequency;
    };

    std::ifstream dataFile;
    SerialIQDecoder decoder;
    std::vector<uint8_t> bytes;
    std::vector<Capture> captures;
    double sampleRate = 0.0;
    long long sampleCount = 0;
    long long position = 0;
};
