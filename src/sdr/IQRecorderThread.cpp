// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include "sdr/IQRecorderThread.h"

#include <chrono>

//50 ms
#define HEARTBEAT_CHECK_PERIOD_MICROS (50 * 1000)

IQRecorderThread::IQRecorderThread(const std::string &directory, const std::string &hardware,
    const std::string &software, int fileTimeLimitSeconds, unsigned int maxQueuedBlocks)
    : recorder(directory, hardware, software, fileTimeLimitSeconds), finishing(false), failed(false),
      bytesWritten(0), droppedSamples(0), deviceOverflows(0) {
    queue.set_max_num_items(maxQueuedBlocks);
}

void IQRecorderThread::run() {
    Block block;
    // IOThread resets its own stop flag when the thread starts, so a stop
    // requested before that needs a separate one.
    while (!finishing.load()) {
        if (queue.pop(block, HEARTBEAT_CHECK_PERIOD_MICROS)) {
            writeBlock(block);
            block = Block();
        }
    }
    while (queue.try_pop(block)) {
        writeBlock(block);
    }
    if (!recorder.close()) {
        failed.store(true);
    }
}

void IQRecorderThread::terminate() {
    finishing.store(true);
    IOThread::terminate();
}

void IQRecorderThread::record(const std::shared_ptr<const void> &owner, const float *iq, size_t count,
    long long sampleRate, long long frequency) {
    if (failed.load() || count == 0 || sampleRate <= 0) {
        return;
    }
    Block block;
    block.owner = owner;
    block.iq = iq;
    block.count = count;
    block.tag.sampleRate = sampleRate;
    block.tag.frequency = frequency;
    block.tag.streamIndex = streamIndex;
    block.tag.discontinuity = pendingDiscontinuity;
    // The block just finished arriving, so its first sample is one block
    // length in the past.
    block.tag.time = std::chrono::system_clock::now()
        - std::chrono::microseconds((long long)count * 1000000 / sampleRate);

    streamIndex += (long long)count;
    if (queue.try_push(block)) {
        pendingDiscontinuity = false;
    } else {
        droppedSamples.fetch_add((long long)count);
    }
}

void IQRecorderThread::noteDeviceOverflow() {
    pendingDiscontinuity = true;
    deviceOverflows.fetch_add(1);
}

long long IQRecorderThread::getBytesWritten() const {
    return bytesWritten.load();
}

long long IQRecorderThread::getDroppedSamples() const {
    return droppedSamples.load();
}

long long IQRecorderThread::getDeviceOverflows() const {
    return deviceOverflows.load();
}

bool IQRecorderThread::hasFailed() const {
    return failed.load();
}

const std::string &IQRecorderThread::getBasePath() const {
    return recorder.getBasePath();
}

void IQRecorderThread::writeBlock(const Block &block) {
    if (failed.load()) {
        return;
    }
    samples.resize(block.count * 2);
    for (size_t i = 0; i < samples.size(); i++) {
        samples[i] = SigMFRecorder::toSample(block.iq[i]);
    }
    if (recorder.write(block.tag, samples)) {
        bytesWritten.fetch_add((long long)(samples.size() * sizeof(int16_t)));
    } else {
        failed.store(true);
    }
}
