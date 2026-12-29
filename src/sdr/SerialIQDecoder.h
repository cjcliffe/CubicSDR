// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

enum class SerialIQFormat {
    F32, // 32-bit float little-endian
    S16, // signed 16-bit little-endian
    S8,  // signed 8-bit
    U8   // unsigned 8-bit, centred on 127.5
};

// Names follow the SoapySDR stream formats.
inline bool parseSerialIQFormat(const std::string &name, SerialIQFormat &format) {
    if (name == "CF32") {
        format = SerialIQFormat::F32;
    } else if (name == "CS16") {
        format = SerialIQFormat::S16;
    } else if (name == "CS8") {
        format = SerialIQFormat::S8;
    } else if (name == "CU8") {
        format = SerialIQFormat::U8;
    } else {
        return false;
    }
    return true;
}

inline std::string serialIQFormatName(SerialIQFormat format) {
    switch (format) {
    case SerialIQFormat::F32:
        return "CF32";
    case SerialIQFormat::S8:
        return "CS8";
    case SerialIQFormat::U8:
        return "CU8";
    default:
        return "CS16";
    }
}

// Turns a headerless I, Q, I, Q byte stream into float pairs, carrying
// samples that are split across reads.
class SerialIQDecoder {
public:
    static constexpr size_t MAX_FRAME_BYTES = 8;

    void setFormat(SerialIQFormat format_in) {
        format = format_in;
        size_t excess = held - held % frameBytes();
        for (size_t i = excess; i < held; i++) {
            frame[i - excess] = frame[i];
        }
        held -= excess;
    }

    size_t frameBytes() const {
        switch (format) {
        case SerialIQFormat::F32:
            return 8;
        case SerialIQFormat::S16:
            return 4;
        default:
            return 2;
        }
    }

    void reset() {
        held = 0;
        skip = 0;
    }

    void skipBytes(size_t count) {
        skip += count;
    }

    // Reading this many bytes never yields more than count samples.
    size_t bytesFor(size_t count) const {
        return count * frameBytes() - held;
    }

    // Returns the number of I/Q pairs written to out.
    size_t decode(const uint8_t *data, size_t size, float *out) {
        size_t count = 0;
        for (size_t i = 0; i < size; i++) {
            if (skip > 0) {
                skip--;
                continue;
            }
            frame[held++] = data[i];
            if (held == frameBytes()) {
                out[2 * count] = component(0);
                out[2 * count + 1] = component(1);
                count++;
                held = 0;
            }
        }
        return count;
    }

private:
    float component(size_t index) const {
        switch (format) {
        case SerialIQFormat::F32:
            return floatComponent(index);
        case SerialIQFormat::S8:
            return (float)(int8_t)frame[index] / 128.0f;
        case SerialIQFormat::U8:
            return ((float)frame[index] - 127.5f) / 128.0f;
        default:
            return (float)(int16_t)(uint16_t)(frame[2 * index] | (frame[2 * index + 1] << 8)) / 32768.0f;
        }
    }

    // A misaligned stream decodes to NaN and huge values that would stay in
    // the filters after it, so anything far beyond full scale becomes silence.
    float floatComponent(size_t index) const {
        const uint8_t *data = frame + 4 * index;
        uint32_t bits = (uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16)
            | ((uint32_t)data[3] << 24);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return std::fabs(value) <= 16.0f ? value : 0.0f;
    }

    SerialIQFormat format = SerialIQFormat::S16;
    uint8_t frame[MAX_FRAME_BYTES] = {};
    size_t held = 0;
    size_t skip = 0;
};
