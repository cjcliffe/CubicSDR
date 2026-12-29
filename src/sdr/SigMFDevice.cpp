// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include "sdr/SigMFDevice.h"

#include <algorithm>
#include <stdexcept>
#include <thread>

#include <SoapySDR/Errors.hpp>
#include <SoapySDR/Formats.hpp>
#include <SoapySDR/Registry.hpp>

#define STREAM_MTU 65536
// Bounds each read so stopping the device never waits long.
#define MAX_READ_SECONDS 0.1
// After a longer stall, carry on from now instead of rushing to catch up.
#define MAX_LAG_SECONDS 0.5

namespace {

const SoapySDR::Registry registerSigMF(SIGMF_DRIVER, &SigMFDevice::find, &SigMFDevice::make, SOAPY_SDR_ABI_VERSION);

} // namespace

SoapySDR::KwargsList SigMFDevice::find(const SoapySDR::Kwargs &args) {
    if (args.count("file") == 0) {
        return {};
    }
    return {args};
}

SoapySDR::Device *SigMFDevice::make(const SoapySDR::Kwargs &args) {
    auto file = args.find("file");
    if (file == args.end()) {
        throw std::runtime_error("Playback needs a file");
    }
    return new SigMFDevice(file->second);
}

SigMFDevice::SigMFDevice(const std::string &path) : reader(path), frequency(reader.getFrequency()), loop(true) {
}

std::string SigMFDevice::getDriverKey() const {
    return SIGMF_DRIVER;
}

std::string SigMFDevice::getHardwareKey() const {
    return "SigMF recording";
}

size_t SigMFDevice::getNumChannels(const int direction) const {
    return direction == SOAPY_SDR_RX ? 1 : 0;
}

std::vector<std::string> SigMFDevice::getStreamFormats(const int, const size_t) const {
    return {SOAPY_SDR_CF32};
}

std::string SigMFDevice::getNativeStreamFormat(const int, const size_t, double &fullScale) const {
    fullScale = 1.0;
    return SOAPY_SDR_CF32;
}

SoapySDR::Stream *SigMFDevice::setupStream(const int direction, const std::string &format,
    const std::vector<size_t> &, const SoapySDR::Kwargs &) {
    if (direction != SOAPY_SDR_RX || format != SOAPY_SDR_CF32) {
        throw std::runtime_error("Playback only provides CF32");
    }
    reader.rewind();
    return reinterpret_cast<SoapySDR::Stream *>(this);
}

void SigMFDevice::closeStream(SoapySDR::Stream *) {
    active = false;
}

size_t SigMFDevice::getStreamMTU(SoapySDR::Stream *) const {
    return STREAM_MTU;
}

int SigMFDevice::activateStream(SoapySDR::Stream *, const int, const long long, const size_t) {
    clockStart = Clock::now();
    samplesSinceStart = 0;
    active = true;
    return 0;
}

int SigMFDevice::deactivateStream(SoapySDR::Stream *, const int, const long long) {
    active = false;
    return 0;
}

int SigMFDevice::readStream(SoapySDR::Stream *, void *const *buffs, const size_t numElems, int &flags,
    long long &, const long timeoutUs) {
    flags = 0;
    // Non-blocking reads only ever drain stale samples, which a file has none of.
    if (!active || numElems == 0 || timeoutUs <= 0) {
        return SOAPY_SDR_TIMEOUT;
    }

    const double rate = reader.getSampleRate();
    const size_t count = std::max((size_t)1, std::min(numElems, (size_t)(rate * MAX_READ_SECONDS)));
    const Clock::time_point now = Clock::now();
    const double elapsed = std::chrono::duration<double>(now - clockStart).count();
    if (elapsed - (double)samplesSinceStart / rate > MAX_LAG_SECONDS) {
        clockStart = now;
        samplesSinceStart = 0;
    }

    float *out = static_cast<float *>(buffs[0]);
    double blockFrequency = reader.getFrequency();
    size_t samples = reader.read(out, count);
    if (samples == 0) {
        if (!loop.load()) {
            return SOAPY_SDR_NOT_SUPPORTED;
        }
        reader.rewind();
        blockFrequency = reader.getFrequency();
        samples = reader.read(out, count);
        if (samples == 0) {
            return SOAPY_SDR_NOT_SUPPORTED;
        }
    }

    samplesSinceStart += (long long)samples;
    std::this_thread::sleep_until(clockStart
        + std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>((double)samplesSinceStart / rate)));
    frequency.store(blockFrequency);
    return (int)samples;
}

std::vector<std::string> SigMFDevice::listFrequencies(const int, const size_t) const {
    return {"RF"};
}

void SigMFDevice::setFrequency(
    const int, const size_t, const std::string &, const double, const SoapySDR::Kwargs &) {
}

double SigMFDevice::getFrequency(const int, const size_t, const std::string &) const {
    return frequency.load();
}

SoapySDR::RangeList SigMFDevice::getFrequencyRange(const int, const size_t, const std::string &) const {
    return {SoapySDR::Range(frequency.load(), frequency.load())};
}

void SigMFDevice::setSampleRate(const int, const size_t, const double) {
}

double SigMFDevice::getSampleRate(const int, const size_t) const {
    return reader.getSampleRate();
}

std::vector<double> SigMFDevice::listSampleRates(const int, const size_t) const {
    return {reader.getSampleRate()};
}

SoapySDR::ArgInfoList SigMFDevice::getSettingInfo() const {
    SoapySDR::ArgInfo loopInfo;
    loopInfo.key = "loop";
    loopInfo.value = "true";
    loopInfo.name = "Repeat Recording";
    loopInfo.description = "Start again from the beginning at the end of the recording.";
    loopInfo.type = SoapySDR::ArgInfo::BOOL;
    return {loopInfo};
}

void SigMFDevice::writeSetting(const std::string &key, const std::string &value) {
    if (key == "loop") {
        loop.store(value == "true");
    }
}

std::string SigMFDevice::readSetting(const std::string &key) const {
    if (key == "loop") {
        return loop.load() ? "true" : "false";
    }
    return "";
}
