// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include <SoapySDR/Device.hpp>

#include "sdr/SerialIQDecoder.h"
#include "util/SerialStream.h"

// SoapySDR driver for radios that send headerless I/Q over a serial port.
// The radio owns its frequency and sample rate, so both only describe the
// incoming stream.
class SerialIQDevice : public SoapySDR::Device {
public:
    explicit SerialIQDevice(const SoapySDR::Kwargs &args);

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

    // Settings may be written from the UI thread; readStream() applies them.
    using SoapySDR::Device::getSettingInfo;
    using SoapySDR::Device::readSetting;
    using SoapySDR::Device::writeSetting;
    SoapySDR::ArgInfoList getSettingInfo() const override;
    void writeSetting(const std::string &key, const std::string &value) override;
    std::string readSetting(const std::string &key) const override;

private:
    void applySettings();

    std::string path;
    SerialStream port;
    SerialIQDecoder decoder;
    std::vector<uint8_t> bytes;
    bool active = false;
    int appliedBaud = 0;
    int appliedSkip = 0;

    std::atomic<SerialIQFormat> format;
    std::atomic_int baud;
    std::atomic_int skip;
    std::atomic<double> centerFrequency;
    std::atomic<double> sampleRate;
};
