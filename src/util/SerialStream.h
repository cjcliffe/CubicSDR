// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Raw 8N1 serial input without flow control.
class SerialStream {
public:
    SerialStream() = default;
    ~SerialStream();

    SerialStream(const SerialStream &) = delete;
    SerialStream &operator=(const SerialStream &) = delete;

    // Both throw std::runtime_error with a readable reason.
    void open(const std::string &path, int baud);
    void setBaud(int baud);

    void close();
    bool isOpen() const;

    // Drops buffered input while DTR is off, then raises DTR. Radios that
    // wait for DTR restart their stream here, on a sample boundary.
    void restart();

    // Waits for the first bytes only. Returns the number of bytes read, 0 on
    // timeout, or -1 when the port is gone.
    int read(uint8_t *data, size_t size, int timeoutMs);

    // True once after the system reported lost input.
    bool takeOverrun();

private:
#ifdef _WIN32
    void *handle = nullptr;
    int readTimeoutMs = -1;
#else
    int fd = -1;
    long long lastOverrunCount = 0;
#endif
    std::string portPath;
    bool overrun = false;
};
