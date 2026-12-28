// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <atomic>
#include <chrono>
#include <string>
#include <vector>

#include <SoapySDR/Device.hpp>

#include "sdr/SigMFReader.h"

#define SIGMF_DRIVER "sigmf"

// SoapySDR driver that plays a SigMF recording at its original speed. The
// recording sets the frequency, so tuning is ignored.
class SigMFDevice : public SoapySDR::Device {
public:
    explicit SigMFDevice(const std::string &path);

    static SoapySDR::KwargsList find(const SoapySDR::Kwargs &args);
    static SoapySDR::Device *make(const SoapySDR::Kwargs &args);

    std::string getDriverKey() const override;
    std::string getHardwareKey() const override;
    size_t getNumChannels(const int direction) const override;

    std::vector<std::string> getStreamFormats(const int direction, const size_t channel) const override;
    std::string getNativeStreamFormat(const int direction, const size_t channel, double &fullScale) const override;
    SoapySDR::Stream *setupStream(const int direction, const std::string &format,
        const std::vector<size_t> &channels = std::vector<size_t>(),
        const SoapySDR::Kwargs &args = SoapySDR::Kwargs()) override;
    void closeStream(SoapySDR::Stream *stream) override;
    size_t getStreamMTU(SoapySDR::Stream *stream) const override;
    int activateStream(SoapySDR::Stream *stream, const int flags = 0, const long long timeNs = 0,
        const size_t numElems = 0) override;
    int deactivateStream(SoapySDR::Stream *stream, const int flags = 0, const long long timeNs = 0) override;
    int readStream(SoapySDR::Stream *stream, void *const *buffs, const size_t numElems, int &flags,
        long long &timeNs, const long timeoutUs = 100000) override;

    std::vector<std::string> listFrequencies(const int direction, const size_t channel) const override;
    void setFrequency(const int direction, const size_t channel, const std::string &name, const double frequency,
        const SoapySDR::Kwargs &args = SoapySDR::Kwargs()) override;
    double getFrequency(const int direction, const size_t channel, const std::string &name) const override;
    SoapySDR::RangeList getFrequencyRange(
        const int direction, const size_t channel, const std::string &name) const override;

    void setSampleRate(const int direction, const size_t channel, const double rate) override;
    double getSampleRate(const int direction, const size_t channel) const override;
    std::vector<double> listSampleRates(const int direction, const size_t channel) const override;

    // Settings may be written from the UI thread.
    using SoapySDR::Device::getSettingInfo;
    using SoapySDR::Device::readSetting;
    using SoapySDR::Device::writeSetting;
    SoapySDR::ArgInfoList getSettingInfo() const override;
    void writeSetting(const std::string &key, const std::string &value) override;
    std::string readSetting(const std::string &key) const override;

private:
    typedef std::chrono::steady_clock Clock;

    SigMFReader reader;
    bool active = false;
    Clock::time_point clockStart;
    long long samplesSinceStart = 0;

    std::atomic<double> frequency;
    std::atomic_bool loop;
};
