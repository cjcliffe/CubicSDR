// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include "sdr/SigMFReader.h"

#include <algorithm>
#include <iterator>
#include <locale>
#include <map>
#include <sstream>
#include <stdexcept>

namespace {

#define MAX_JSON_DEPTH 64

// Collects every scalar in a JSON document under its path, for example
// "captures/0/core:frequency".
class JsonScalars {
public:
    explicit JsonScalars(const std::string &text) : text(text) {
        parseValue("", 0);
        skipSpace();
        if (at != text.size()) {
            fail();
        }
    }

    bool has(const std::string &path) const {
        return values.count(path) != 0;
    }

    std::string getString(const std::string &path) const {
        auto found = values.find(path);
        return found == values.end() ? "" : found->second;
    }

    double getNumber(const std::string &path) const {
        std::istringstream in(getString(path));
        in.imbue(std::locale::classic());
        double value = 0.0;
        in >> value;
        return in.fail() ? 0.0 : value;
    }

private:
    [[noreturn]] static void fail() {
        throw std::runtime_error("The .sigmf-meta file is damaged.");
    }

    void skipSpace() {
        while (at < text.size() && std::string(" \t\r\n").find(text[at]) != std::string::npos) {
            at++;
        }
    }

    char peek() {
        skipSpace();
        if (at >= text.size()) {
            fail();
        }
        return text[at];
    }

    void expect(char c) {
        if (peek() != c) {
            fail();
        }
        at++;
    }

    std::string parseString() {
        expect('"');
        std::string out;
        while (at < text.size() && text[at] != '"') {
            if (text[at] == '\\') {
                // Only the characters matter here, not what they encode.
                at++;
                if (at >= text.size()) {
                    fail();
                }
            }
            out += text[at++];
        }
        expect('"');
        return out;
    }

    void parseValue(const std::string &path, int depth) {
        if (depth > MAX_JSON_DEPTH) {
            fail();
        }
        const std::string prefix = path.empty() ? "" : path + "/";
        char c = peek();
        if (c == '{') {
            at++;
            if (peek() != '}') {
                for (;;) {
                    peek();
                    std::string key = parseString();
                    expect(':');
                    parseValue(prefix + key, depth + 1);
                    if (peek() != ',') {
                        break;
                    }
                    at++;
                }
            }
            expect('}');
        } else if (c == '[') {
            at++;
            if (peek() != ']') {
                for (size_t i = 0;; i++) {
                    parseValue(prefix + std::to_string(i), depth + 1);
                    if (peek() != ',') {
                        break;
                    }
                    at++;
                }
            }
            expect(']');
        } else if (c == '"') {
            values[path] = parseString();
        } else {
            size_t start = at;
            while (at < text.size() && std::string(" \t\r\n,]}").find(text[at]) == std::string::npos) {
                at++;
            }
            if (at == start) {
                fail();
            }
            values[path] = text.substr(start, at - start);
        }
    }

    const std::string &text;
    size_t at = 0;
    std::map<std::string, std::string> values;
};

std::string withoutExtension(const std::string &path) {
    for (const std::string extension : {".sigmf-meta", ".sigmf-data"}) {
        if (path.size() > extension.size()
            && path.compare(path.size() - extension.size(), extension.size(), extension) == 0) {
            return path.substr(0, path.size() - extension.size());
        }
    }
    return path;
}

SerialIQFormat parseDatatype(const std::string &datatype) {
    if (datatype == "cf32_le") {
        return SerialIQFormat::F32;
    }
    if (datatype == "ci16_le") {
        return SerialIQFormat::S16;
    }
    if (datatype == "ci8") {
        return SerialIQFormat::S8;
    }
    if (datatype == "cu8") {
        return SerialIQFormat::U8;
    }
    throw std::runtime_error("Recordings with the sample type '" + datatype + "' are not supported.");
}

} // namespace

SigMFReader::SigMFReader(const std::string &path) {
    const std::string base = withoutExtension(path);

    std::ifstream metaFile((base + ".sigmf-meta").c_str(), std::ios::binary);
    if (!metaFile) {
        throw std::runtime_error("Cannot open " + base + ".sigmf-meta");
    }
    const std::string text((std::istreambuf_iterator<char>(metaFile)), std::istreambuf_iterator<char>());
    const JsonScalars meta(text);

    decoder.setFormat(parseDatatype(meta.getString("global/core:datatype")));
    if (meta.has("global/core:num_channels") && meta.getNumber("global/core:num_channels") != 1.0) {
        throw std::runtime_error("Recordings with more than one channel are not supported.");
    }
    sampleRate = meta.getNumber("global/core:sample_rate");
    if (!(sampleRate >= 1.0)) {
        throw std::runtime_error("The recording has no usable sample rate.");
    }
    for (size_t i = 0;; i++) {
        const std::string capture = "captures/" + std::to_string(i) + "/core:";
        if (!meta.has(capture + "sample_start")) {
            break;
        }
        captures.push_back(
            {(long long)meta.getNumber(capture + "sample_start"), meta.getNumber(capture + "frequency")});
    }

    dataFile.open((base + ".sigmf-data").c_str(), std::ios::binary | std::ios::ate);
    if (!dataFile) {
        throw std::runtime_error("Cannot open " + base + ".sigmf-data");
    }
    sampleCount = (long long)dataFile.tellg() / (long long)decoder.frameBytes();
    if (sampleCount <= 0) {
        throw std::runtime_error("The recording is empty.");
    }
    rewind();
}

double SigMFReader::getSampleRate() const {
    return sampleRate;
}

long long SigMFReader::getSampleCount() const {
    return sampleCount;
}

double SigMFReader::getFrequency() const {
    double frequency = 0.0;
    for (const Capture &capture : captures) {
        if (capture.sampleStart > position) {
            break;
        }
        frequency = capture.frequency;
    }
    return frequency;
}

size_t SigMFReader::read(float *out, size_t count) {
    long long end = sampleCount;
    for (const Capture &capture : captures) {
        if (capture.sampleStart > position) {
            end = std::min(end, capture.sampleStart);
            break;
        }
    }
    count = (size_t)std::min((long long)count, end - position);
    if (count == 0) {
        return 0;
    }
    bytes.resize(count * decoder.frameBytes());
    dataFile.read(reinterpret_cast<char *>(bytes.data()), (std::streamsize)bytes.size());
    size_t samples = decoder.decode(bytes.data(), (size_t)dataFile.gcount(), out);
    position += (long long)samples;
    return samples;
}

void SigMFReader::rewind() {
    dataFile.clear();
    dataFile.seekg(0);
    decoder.reset();
    position = 0;
}
