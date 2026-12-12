// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "SerialPorts.h"

#include <algorithm>
#include <cstring>

#ifdef _WIN32
#include <windows.h>

#include <devguid.h>
#include <setupapi.h>

std::vector<SerialPort> enumerateSerialPorts() {
    std::vector<SerialPort> ports;
    HDEVINFO devs = SetupDiGetClassDevs(&GUID_DEVCLASS_PORTS, nullptr, nullptr, DIGCF_PRESENT);
    if (devs == INVALID_HANDLE_VALUE) {
        return ports;
    }
    SP_DEVINFO_DATA info;
    info.cbSize = sizeof(info);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(devs, i, &info); i++) {
        char friendly[256] = {0};
        DWORD needed = 0;
        if (!SetupDiGetDeviceRegistryPropertyA(
                devs, &info, SPDRP_FRIENDLYNAME, nullptr, (BYTE *)friendly, sizeof(friendly) - 1, &needed)) {
            continue;
        }
        std::string path = SerialPorts::parseComPort(friendly);
        SerialPort port;
        port.path = path;
        port.description = friendly;
        size_t paren = port.description.find_last_of('(');
        if (paren != std::string::npos && paren > 0) {
            port.description.erase(port.description[paren - 1] == ' ' ? paren - 1 : paren);
        }
        ports.push_back(port);
    }
    SetupDiDestroyDeviceInfoList(devs);
    std::sort(ports.begin(), ports.end(),
        [](const SerialPort &a, const SerialPort &b) { return SerialPorts::naturalLess(a.path, b.path); });
    return ports;
}

#else

#include <dirent.h>
#include <unistd.h>

namespace {

void appendMatchingPorts(const char *dirPath, const char *const *prefixes, size_t numPrefixes,
    const char *bluetoothSkip, std::vector<SerialPort> &ports) {
    DIR *dirp = opendir(dirPath);
    if (dirp == nullptr) {
        return;
    }
    struct dirent *dp;
    while ((dp = readdir(dirp)) != nullptr) {
        std::string name(dp->d_name);
        if (bluetoothSkip != nullptr && name.find(bluetoothSkip) != std::string::npos) {
            continue;
        }
        for (size_t i = 0; i < numPrefixes; i++) {
            size_t baseLen = std::strlen(prefixes[i]);
            if (name.size() >= baseLen && name.compare(0, baseLen, prefixes[i]) == 0) {
                SerialPort port;
                port.path = std::string(dirPath) + "/" + name;
                ports.push_back(port);
                break;
            }
        }
    }
    closedir(dirp);
}

} // namespace

#ifdef __APPLE__

std::vector<SerialPort> enumerateSerialPorts() {
    std::vector<SerialPort> ports;
    const char *prefixes[] = {"cu."};
    appendMatchingPorts("/dev", prefixes, 1, "Bluetooth", ports);
    std::sort(ports.begin(), ports.end(),
        [](const SerialPort &a, const SerialPort &b) { return SerialPorts::naturalLess(a.path, b.path); });
    return ports;
}

#else

std::vector<SerialPort> enumerateSerialPorts() {
    std::vector<SerialPort> ports;
    const char *prefixes[] = {"ttyACM", "ttyUSB", "ttyS", "rfcomm", "ttyAMA"};
    appendMatchingPorts("/dev", prefixes, 5, nullptr, ports);
    DIR *byId = opendir("/dev/serial/by-id");
    if (byId != nullptr) {
        struct dirent *dp;
        while ((dp = readdir(byId)) != nullptr) {
            std::string name(dp->d_name);
            if (name == "." || name == "..") {
                continue;
            }
            char target[512] = {0};
            std::string linkPath = std::string("/dev/serial/by-id/") + name;
            ssize_t len = readlink(linkPath.c_str(), target, sizeof(target) - 1);
            if (len <= 0) {
                continue;
            }
            std::string targetName(target);
            size_t slash = targetName.find_last_of('/');
            std::string leaf = slash == std::string::npos ? targetName : targetName.substr(slash + 1);
            std::string devPath = std::string("/dev/") + leaf;
            for (size_t i = 0; i < ports.size(); i++) {
                if (ports[i].path == devPath && ports[i].description.empty()) {
                    ports[i].description = SerialPorts::prettifyByIdName(name);
                    break;
                }
            }
        }
        closedir(byId);
    }
    std::sort(ports.begin(), ports.end(),
        [](const SerialPort &a, const SerialPort &b) { return SerialPorts::naturalLess(a.path, b.path); });
    return ports;
}

#endif
#endif
