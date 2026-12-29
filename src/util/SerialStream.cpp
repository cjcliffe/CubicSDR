// Copyright (c) Charles J. Cliffe
// Copyright (c) 2026 Lukas Kohlfürst
// SPDX-License-Identifier: GPL-2.0+

#include "SerialStream.h"

#include <chrono>
#include <stdexcept>
#include <thread>

// Long enough for a radio to notice DTR going off and stop sending.
#define DTR_OFF_TIME_MS 50

#ifdef _WIN32

#include <windows.h>

#define INPUT_BUFFER_BYTES (1024 * 1024)

SerialStream::~SerialStream() {
    close();
}

void SerialStream::open(const std::string &path, int baud) {
    close();
    portPath = path;
    // COM10 and above need the device namespace prefix.
    HANDLE port = CreateFileA(("\\\\.\\" + path).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_EXISTING, 0, nullptr);
    if (port == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        if (code == ERROR_ACCESS_DENIED) {
            throw std::runtime_error(path + " is in use by another program.");
        }
        if (code == ERROR_FILE_NOT_FOUND) {
            throw std::runtime_error(path + " was not found.");
        }
        throw std::runtime_error("Cannot open " + path + " (error " + std::to_string(code) + ").");
    }
    handle = port;
    readTimeoutMs = -1;
    overrun = false;
    SetupComm(port, INPUT_BUFFER_BYTES, 4096);
    try {
        setBaud(baud);
    } catch (...) {
        close();
        throw;
    }
}

void SerialStream::setBaud(int baud) {
    DCB dcb = {};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(handle, &dcb)) {
        throw std::runtime_error("Cannot read the settings of " + portPath + ".");
    }
    dcb.BaudRate = (DWORD)baud;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fNull = FALSE;
    dcb.fErrorChar = FALSE;
    dcb.fAbortOnError = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    if (!SetCommState(handle, &dcb)) {
        throw std::runtime_error(portPath + " does not support " + std::to_string(baud) + " baud.");
    }
}

void SerialStream::close() {
    if (handle != nullptr) {
        CloseHandle(handle);
        handle = nullptr;
    }
}

bool SerialStream::isOpen() const {
    return handle != nullptr;
}

void SerialStream::restart() {
    // RTS without DTR resets boards such as the ESP32-C3.
    EscapeCommFunction(handle, CLRRTS);
    EscapeCommFunction(handle, CLRDTR);
    std::this_thread::sleep_for(std::chrono::milliseconds(DTR_OFF_TIME_MS));
    PurgeComm(handle, PURGE_RXCLEAR | PURGE_RXABORT);
    DWORD errors = 0;
    ClearCommError(handle, &errors, nullptr);
    overrun = false;
    EscapeCommFunction(handle, SETDTR);
    EscapeCommFunction(handle, SETRTS);
}

int SerialStream::read(uint8_t *data, size_t size, int timeoutMs) {
    DWORD errors = 0;
    COMSTAT status = {};
    if (!ClearCommError(handle, &errors, &status)) {
        return -1;
    }
    if (errors & (CE_RXOVER | CE_OVERRUN)) {
        overrun = true;
    }
    if (timeoutMs <= 0 && status.cbInQue == 0) {
        return 0;
    }
    if (timeoutMs > 0 && timeoutMs != readTimeoutMs) {
        // Return as soon as anything is there, else wait for the timeout.
        COMMTIMEOUTS timeouts = {};
        timeouts.ReadIntervalTimeout = MAXDWORD;
        timeouts.ReadTotalTimeoutMultiplier = MAXDWORD;
        timeouts.ReadTotalTimeoutConstant = (DWORD)timeoutMs;
        if (!SetCommTimeouts(handle, &timeouts)) {
            return -1;
        }
        readTimeoutMs = timeoutMs;
    }
    DWORD wanted = (DWORD)size;
    if (timeoutMs <= 0 && status.cbInQue < wanted) {
        wanted = status.cbInQue;
    }
    DWORD count = 0;
    if (!ReadFile(handle, data, wanted, &count, nullptr)) {
        return -1;
    }
    return (int)count;
}

#else

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#ifdef __APPLE__
#include <IOKit/serial/ioss.h>
#endif
#ifdef __linux__
#include <linux/serial.h>
#endif

namespace {

#ifndef __APPLE__
bool baudConstant(int baud, speed_t &speed) {
    switch (baud) {
    case 115200: speed = B115200; return true;
    case 230400: speed = B230400; return true;
    case 460800: speed = B460800; return true;
    case 921600: speed = B921600; return true;
    case 1000000: speed = B1000000; return true;
    case 1500000: speed = B1500000; return true;
    case 2000000: speed = B2000000; return true;
    case 3000000: speed = B3000000; return true;
    case 4000000: speed = B4000000; return true;
    default: return false;
    }
}
#endif

long long overrunCount(int fd) {
#ifdef __linux__
    struct serial_icounter_struct counters;
    std::memset(&counters, 0, sizeof(counters));
    if (ioctl(fd, TIOCGICOUNT, &counters) == 0) {
        return (long long)counters.overrun + counters.buf_overrun;
    }
#else
    (void)fd;
#endif
    return 0;
}

} // namespace

SerialStream::~SerialStream() {
    close();
}

void SerialStream::open(const std::string &path, int baud) {
    close();
    portPath = path;
    fd = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        std::string reason = "Cannot open " + path + ": " + std::strerror(errno) + ".";
        if (errno == EACCES) {
            reason += " Your user may need to be in the 'dialout' group.";
        }
        throw std::runtime_error(reason);
    }
    ioctl(fd, TIOCEXCL);
    try {
        setBaud(baud);
    } catch (...) {
        close();
        throw;
    }
    lastOverrunCount = overrunCount(fd);
    overrun = false;
}

void SerialStream::setBaud(int baud) {
    struct termios settings;
    if (tcgetattr(fd, &settings) != 0) {
        throw std::runtime_error(portPath + " is not a serial port.");
    }
    cfmakeraw(&settings);
    settings.c_cflag |= CLOCAL | CREAD;
    settings.c_cflag &= ~(CSTOPB | CRTSCTS);
    settings.c_cc[VMIN] = 1;
    settings.c_cc[VTIME] = 0;
    const std::string unsupported = portPath + " does not support " + std::to_string(baud) + " baud.";
#ifdef __APPLE__
    cfsetspeed(&settings, B9600);
    speed_t speed = (speed_t)baud;
    if (tcsetattr(fd, TCSANOW, &settings) != 0 || ioctl(fd, IOSSIOSPEED, &speed) != 0) {
        throw std::runtime_error(unsupported);
    }
#else
    speed_t speed;
    if (!baudConstant(baud, speed) || cfsetispeed(&settings, speed) != 0
        || cfsetospeed(&settings, speed) != 0 || tcsetattr(fd, TCSANOW, &settings) != 0) {
        throw std::runtime_error(unsupported);
    }
#endif
}

void SerialStream::close() {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
}

bool SerialStream::isOpen() const {
    return fd >= 0;
}

void SerialStream::restart() {
    // RTS without DTR resets boards such as the ESP32-C3.
    int dtr = TIOCM_DTR;
    int rts = TIOCM_RTS;
    ioctl(fd, TIOCMBIC, &rts);
    ioctl(fd, TIOCMBIC, &dtr);
    std::this_thread::sleep_for(std::chrono::milliseconds(DTR_OFF_TIME_MS));
    tcflush(fd, TCIFLUSH);
    lastOverrunCount = overrunCount(fd);
    overrun = false;
    ioctl(fd, TIOCMBIS, &dtr);
    ioctl(fd, TIOCMBIS, &rts);
}

int SerialStream::read(uint8_t *data, size_t size, int timeoutMs) {
    struct pollfd request = {fd, POLLIN, 0};
    int ready = poll(&request, 1, timeoutMs > 0 ? timeoutMs : 0);
    if (ready == 0 || (ready < 0 && errno == EINTR)) {
        return 0;
    }
    if (ready < 0 || !(request.revents & POLLIN)) {
        return -1;
    }
    ssize_t count = ::read(fd, data, size);
    if (count < 0 && (errno == EAGAIN || errno == EINTR)) {
        return 0;
    }
    if (count <= 0) {
        return -1;
    }
    long long total = overrunCount(fd);
    if (total != lastOverrunCount) {
        lastOverrunCount = total;
        overrun = true;
    }
    return (int)count;
}

#endif

bool SerialStream::takeOverrun() {
    bool seen = overrun;
    overrun = false;
    return seen;
}
