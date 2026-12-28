// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "IOThread.h"
#include "ThreadBlockingQueue.h"
#include "sdr/SigMFRecorder.h"

// Writes the device stream to disk away from the SDR thread. When the disk
// falls behind, blocks are dropped and counted instead of stalling the radio.
class IQRecorderThread : public IOThread {
public:
    IQRecorderThread(const std::string &directory, const std::string &hardware, const std::string &software,
        int fileTimeLimitSeconds, unsigned int maxQueuedBlocks = 240);

    void run() override;
    // Writes what is already queued, then ends the thread.
    void terminate() override;

    // Called from the SDR thread; never blocks. iq points at count I/Q float
    // pairs that stay valid and unchanged for as long as owner is held.
    void record(const std::shared_ptr<const void> &owner, const float *iq, size_t count, long long sampleRate,
        long long frequency);
    // The device reported lost samples ahead of the next block.
    void noteDeviceOverflow();

    long long getBytesWritten() const;
    long long getDroppedSamples() const;
    long long getDeviceOverflows() const;
    bool hasFailed() const;
    // Only valid once the thread has ended.
    const std::string &getBasePath() const;

private:
    struct Block {
        std::shared_ptr<const void> owner;
        const float *iq = nullptr;
        size_t count = 0;
        IQBlockTag tag;
    };

    void writeBlock(const Block &block);

    SigMFRecorder recorder;
    ThreadBlockingQueue<Block> queue;
    std::vector<int16_t> samples;

    // Touched by the SDR thread only.
    long long streamIndex = 0;
    bool pendingDiscontinuity = false;

    std::atomic_bool finishing;
    std::atomic_bool failed;
    std::atomic_llong bytesWritten;
    std::atomic_llong droppedSamples;
    std::atomic_llong deviceOverflows;
};
