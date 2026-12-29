// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include "sdr/SerialIQDevice.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

#include <SoapySDR/Errors.hpp>
#include <SoapySDR/Formats.hpp>
#include <SoapySDR/Registry.hpp>

#include "sdr/SoundCardIQ.h"
#include "util/SerialPorts.h"

#define DEFAULT_BAUD 2000000
#define STREAM_MTU 8192
// Bounds each read so a silent radio cannot hold up stopping the device.
#define MAX_READ_WAIT_US (250 * 1000)

namespace {

const SoapySDR::Registry registerSerialIQ(
    SERIAL_IQ_DRIVER, &SerialIQDevice::find, &SerialIQDevice::make, SOAPY_SDR_ABI_VERSION);

// Linux always lists its built-in UARTs, connected or not.
bool isBuiltInPort(const std::string &path) {
    return path.compare(0, 9, "/dev/ttyS") == 0 || path.compare(0, 11, "/dev/ttyAMA") == 0;
}

SoapySDR::Kwargs describePort(const std::string &path) {
    SoapySDR::Kwargs result;
    result["port"] = path;
    result["label"] = "Serial I/Q (" + path + ")";
    return result;
}

} // namespace

SoapySDR::KwargsList SerialIQDevice::find(const SoapySDR::Kwargs &args) {
    SoapySDR::KwargsList results;
    auto wanted = args.find("port");
    if (wanted != args.end()) {
        SoapySDR::Kwargs result = args;
        for (const auto &entry : describePort(wanted->second)) {
            result[entry.first] = entry.second;
        }
        results.push_back(result);
        return results;
    }
    for (const SerialPort &found : enumerateSerialPorts()) {
        if (!found.path.empty() && !isBuiltInPort(found.path)) {
            results.push_back(describePort(found.path));
        }
    }
    return results;
}

SoapySDR::Device *SerialIQDevice::make(const SoapySDR::Kwargs &args) {
    return new SerialIQDevice(args);
}

SerialIQDevice::SerialIQDevice(const SoapySDR::Kwargs &args)
    : format(SerialIQFormat::S16), baud(DEFAULT_BAUD), skip(0), centerFrequency(0.0),
      sampleRate(SOUND_CARD_IQ_SAMPLE_RATE) {
    auto wanted = args.find("port");
    if (wanted == args.end() || wanted->second.empty()) {
        throw std::runtime_error("Serial I/Q needs a port, for example port=COM5");
    }
    path = wanted->second;
    for (const SoapySDR::ArgInfo &setting : getSettingInfo()) {
        auto value = args.find(setting.key);
        if (value != args.end()) {
            writeSetting(setting.key, value->second);
        }
    }
}

std::string SerialIQDevice::getDriverKey() const {
    return SERIAL_IQ_DRIVER;
}

std::string SerialIQDevice::getHardwareKey() const {
    return "Serial I/Q";
}

size_t SerialIQDevice::getNumChannels(const int direction) const {
    return direction == SOAPY_SDR_RX ? 1 : 0;
}

std::vector<std::string> SerialIQDevice::getStreamFormats(const int, const size_t) const {
    return {SOAPY_SDR_CF32};
}

std::string SerialIQDevice::getNativeStreamFormat(const int, const size_t, double &fullScale) const {
    fullScale = 1.0;
    return SOAPY_SDR_CF32;
}

SoapySDR::Stream *SerialIQDevice::setupStream(const int direction, const std::string &streamFormat,
    const std::vector<size_t> &, const SoapySDR::Kwargs &) {
    if (direction != SOAPY_SDR_RX || streamFormat != SOAPY_SDR_CF32) {
        throw std::runtime_error("Serial I/Q only receives CF32");
    }
    appliedBaud = baud.load();
    port.open(path, appliedBaud);
    return reinterpret_cast<SoapySDR::Stream *>(this);
}

void SerialIQDevice::closeStream(SoapySDR::Stream *) {
    active = false;
    port.close();
}

size_t SerialIQDevice::getStreamMTU(SoapySDR::Stream *) const {
    return STREAM_MTU;
}

int SerialIQDevice::activateStream(SoapySDR::Stream *, const int, const long long, const size_t) {
    if (!port.isOpen()) {
        return SOAPY_SDR_STREAM_ERROR;
    }
    port.restart();
    decoder.reset();
    appliedSkip = 0;
    active = true;
    return 0;
}

int SerialIQDevice::deactivateStream(SoapySDR::Stream *, const int, const long long) {
    active = false;
    return 0;
}

void SerialIQDevice::applySettings() {
    int wantedBaud = baud.load();
    if (wantedBaud != appliedBaud) {
        port.setBaud(wantedBaud);
        appliedBaud = wantedBaud;
    }
    decoder.setFormat(format.load());
    int wantedSkip = skip.load();
    if (wantedSkip != appliedSkip) {
        int frame = (int)decoder.frameBytes();
        decoder.skipBytes((size_t)(((wantedSkip - appliedSkip) % frame + frame) % frame));
        appliedSkip = wantedSkip;
    }
}

int SerialIQDevice::readStream(SoapySDR::Stream *, void *const *buffs, const size_t numElems, int &flags,
    long long &, const long timeoutUs) {
    flags = 0;
    if (!active || numElems == 0) {
        return SOAPY_SDR_TIMEOUT;
    }
    try {
        applySettings();
    } catch (const std::exception &e) {
        std::cout << "SerialIQDevice: " << e.what() << std::endl;
        return SOAPY_SDR_NOT_SUPPORTED;
    }

    int timeoutMs = (int)(std::min(timeoutUs, (long)MAX_READ_WAIT_US) / 1000);
    bytes.resize(decoder.bytesFor(numElems));
    float *out = static_cast<float *>(buffs[0]);
    for (;;) {
        int count = port.read(bytes.data(), decoder.bytesFor(numElems), timeoutMs);
        if (count < 0) {
            std::cout << "SerialIQDevice: lost " << path << std::endl;
            return SOAPY_SDR_NOT_SUPPORTED;
        }
        if (count == 0) {
            return SOAPY_SDR_TIMEOUT;
        }
        size_t samples = decoder.decode(bytes.data(), (size_t)count, out);
        if (port.takeOverrun()) {
            return SOAPY_SDR_OVERFLOW;
        }
        if (samples > 0) {
            return (int)samples;
        }
    }
}

std::vector<std::string> SerialIQDevice::listFrequencies(const int, const size_t) const {
    return {"RF"};
}

void SerialIQDevice::setFrequency(
    const int, const size_t, const std::string &, const double frequency, const SoapySDR::Kwargs &) {
    centerFrequency.store(frequency);
}

double SerialIQDevice::getFrequency(const int, const size_t, const std::string &) const {
    return centerFrequency.load();
}

SoapySDR::RangeList SerialIQDevice::getFrequencyRange(const int, const size_t, const std::string &) const {
    return {SoapySDR::Range(0.0, 10e9)};
}

void SerialIQDevice::setSampleRate(const int, const size_t, const double rate) {
    if (rate <= 0.0) {
        throw std::runtime_error("Serial I/Q needs a positive sample rate");
    }
    sampleRate.store(rate);
}

double SerialIQDevice::getSampleRate(const int, const size_t) const {
    return sampleRate.load();
}

std::vector<double> SerialIQDevice::listSampleRates(const int, const size_t) const {
    return {8000, 12000, 16000, 24000, 32000, 44100, 48000, 96000, 125000, 192000, 250000, 384000, 500000,
        1000000, 2000000};
}

SoapySDR::ArgInfoList SerialIQDevice::getSettingInfo() const {
    SoapySDR::ArgInfo formatInfo;
    formatInfo.key = "format";
    formatInfo.value = "CS16";
    formatInfo.name = "Sample Format";
    formatInfo.description = "How the radio sends each I and Q value.";
    formatInfo.type = SoapySDR::ArgInfo::STRING;
    formatInfo.options = {"CF32", "CS16", "CS8", "CU8"};
    formatInfo.optionNames = {"32-bit float", "16-bit", "8-bit signed", "8-bit unsigned"};

    SoapySDR::ArgInfo baudInfo;
    baudInfo.key = "baud";
    baudInfo.value = std::to_string(DEFAULT_BAUD);
    baudInfo.name = "Baud Rate";
    baudInfo.description = "Must match the radio. Radios with their own USB port usually ignore it.";
    baudInfo.type = SoapySDR::ArgInfo::STRING;
    baudInfo.options = {
        "115200", "230400", "460800", "921600", "1000000", "1500000", "2000000", "3000000", "4000000"};

    SoapySDR::ArgInfo skipInfo;
    skipInfo.key = "skip";
    skipInfo.value = "0";
    skipInfo.name = "Skip Bytes";
    skipInfo.description = "The stream does not mark where a sample starts. If the spectrum is only noise or "
                           "mirrored, try the other values.";
    skipInfo.type = SoapySDR::ArgInfo::STRING;
    skipInfo.options = {"0", "1", "2", "3", "4", "5", "6", "7"};

    return {formatInfo, baudInfo, skipInfo};
}

void SerialIQDevice::writeSetting(const std::string &key, const std::string &value) {
    if (key == "format") {
        SerialIQFormat wanted;
        if (!parseSerialIQFormat(value, wanted)) {
            throw std::invalid_argument("Unknown serial I/Q format " + value);
        }
        format.store(wanted);
    } else if (key == "baud") {
        baud.store(std::stoi(value));
    } else if (key == "skip") {
        skip.store(std::stoi(value));
    }
}

std::string SerialIQDevice::readSetting(const std::string &key) const {
    if (key == "format") {
        return serialIQFormatName(format.load());
    }
    if (key == "baud") {
        return std::to_string(baud.load());
    }
    if (key == "skip") {
        return std::to_string(skip.load());
    }
    return "";
}
