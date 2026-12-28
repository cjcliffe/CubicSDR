// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include "sdr/SigMFRecorder.h"

#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>

#include "util/FileUtil.h"

namespace {

std::string formatTime(std::chrono::system_clock::time_point time, bool utc, const char *format) {
    time_t seconds = std::chrono::system_clock::to_time_t(time);
    tm parts{};
#ifdef _WIN32
    if (utc) {
        gmtime_s(&parts, &seconds);
    } else {
        localtime_s(&parts, &seconds);
    }
#else
    if (utc) {
        gmtime_r(&seconds, &parts);
    } else {
        localtime_r(&seconds, &parts);
    }
#endif
    char text[64];
    strftime(text, sizeof(text), format, &parts);
    return text;
}

std::string isoTime(std::chrono::system_clock::time_point time) {
    long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
    std::chrono::system_clock::time_point wholeSecond{
        std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::seconds(ms / 1000))};
    char fraction[16];
    std::snprintf(fraction, sizeof(fraction), ".%03dZ", (int)(ms % 1000));
    return formatTime(wholeSecond, true, "%Y-%m-%dT%H:%M:%S") + fraction;
}

std::string jsonString(const std::string &text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if ((unsigned char)c < 0x20) {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", (unsigned)(unsigned char)c);
            out += escaped;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

} // namespace

SigMFRecorder::SigMFRecorder(const std::string &directory, const std::string &hardware,
    const std::string &software, int fileTimeLimitSeconds)
    : directory(directory), hardware(hardware), software(software), fileTimeLimit(fileTimeLimitSeconds) {
}

SigMFRecorder::~SigMFRecorder() {
    close();
}

int16_t SigMFRecorder::toSample(float value) {
    if (std::isnan(value)) {
        return 0;
    }
    if (value >= 1.0f) {
        return 32767;
    }
    if (value <= -1.0f) {
        return -32767;
    }
    return (int16_t)std::lround(value * 32767.0f);
}

bool SigMFRecorder::write(const IQBlockTag &tag, const std::vector<int16_t> &iq) {
    if (dataFile.is_open()) {
        bool limitReached = fileTimeLimit > 0 && samplesInFile >= fileTimeLimit * sampleRate;
        if ((tag.sampleRate != sampleRate || limitReached) && !close()) {
            return false;
        }
    }
    bool newFile = !dataFile.is_open();
    if (newFile && !open(tag)) {
        return false;
    }

    if (newFile || tag.discontinuity || tag.streamIndex != nextStreamIndex
        || tag.frequency != captures.back().frequency) {
        captures.push_back(
            {samplesInFile, tag.streamIndex - fileStreamStart, tag.frequency, isoTime(tag.time)});
    }
    // Written up front as well as on close, so a crash still leaves a
    // readable recording.
    if (newFile && !writeMeta()) {
        return false;
    }

    dataFile.write(reinterpret_cast<const char *>(iq.data()), (std::streamsize)(iq.size() * sizeof(int16_t)));
    long long count = (long long)(iq.size() / 2);
    samplesInFile += count;
    nextStreamIndex = tag.streamIndex + count;
    return dataFile.good();
}

bool SigMFRecorder::close() {
    if (!dataFile.is_open()) {
        return true;
    }
    dataFile.close();
    bool dataOk = !dataFile.fail();
    return writeMeta() && dataOk;
}

const std::string &SigMFRecorder::getBasePath() const {
    return basePath;
}

bool SigMFRecorder::open(const IQBlockTag &tag) {
    std::ostringstream name;
    name << "IQ_" << formatTime(tag.time, false, "%Y-%m-%d_%H-%M-%S") << "_" << tag.frequency << "Hz_"
         << tag.sampleRate << "sps";
    std::string firstPath = FileUtil::joinPath(directory, name.str());
    basePath = firstPath;
    for (int i = 1; FileUtil::fileExists(basePath + ".sigmf-data"); i++) {
        basePath = firstPath + "-" + std::to_string(i);
    }

    dataFile.clear();
    dataFile.open((basePath + ".sigmf-data").c_str(), std::ios::binary);
    captures.clear();
    sampleRate = tag.sampleRate;
    samplesInFile = 0;
    fileStreamStart = tag.streamIndex;
    nextStreamIndex = tag.streamIndex;
    return dataFile.is_open();
}

bool SigMFRecorder::writeMeta() const {
    std::ofstream meta((basePath + ".sigmf-meta").c_str(), std::ios::binary | std::ios::trunc);
    meta << "{\n"
         << "  \"global\": {\n"
         << "    \"core:datatype\": \"ci16_le\",\n"
         << "    \"core:sample_rate\": " << sampleRate << ",\n"
         << "    \"core:version\": \"1.0.0\",\n"
         << "    \"core:hw\": " << jsonString(hardware) << ",\n"
         << "    \"core:recorder\": " << jsonString(software) << "\n"
         << "  },\n"
         << "  \"captures\": [";
    for (size_t i = 0; i < captures.size(); i++) {
        const Capture &capture = captures[i];
        meta << (i == 0 ? "\n" : ",\n")
             << "    {\"core:sample_start\": " << capture.sampleStart
             << ", \"core:global_index\": " << capture.globalIndex
             << ", \"core:frequency\": " << capture.frequency
             << ", \"core:datetime\": " << jsonString(capture.datetime) << "}";
    }
    meta << "\n  ],\n  \"annotations\": []\n}\n";
    meta.close();
    return !meta.fail();
}
