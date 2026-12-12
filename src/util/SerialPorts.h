// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#pragma once

#include <string>
#include <vector>

struct SerialPort {
    std::string path;
    std::string description;
};

namespace SerialPorts {

inline bool naturalLess(const std::string &a, const std::string &b) {
    size_t i = 0;
    size_t j = 0;
    while (i < a.size() && j < b.size()) {
        bool aDigit = a[i] >= '0' && a[i] <= '9';
        bool bDigit = b[j] >= '0' && b[j] <= '9';
        if (aDigit && bDigit) {
            size_t iEnd = i;
            size_t jEnd = j;
            while (iEnd < a.size() && a[iEnd] >= '0' && a[iEnd] <= '9') {
                iEnd++;
            }
            while (jEnd < b.size() && b[jEnd] >= '0' && b[jEnd] <= '9') {
                jEnd++;
            }
            size_t aLen = iEnd - i;
            size_t bLen = jEnd - j;
            if (aLen != bLen) {
                return aLen < bLen;
            }
            if (a.compare(i, aLen, b, j, bLen) != 0) {
                return a.compare(i, aLen, b, j, bLen) < 0;
            }
            i = iEnd;
            j = jEnd;
        } else {
            if (a[i] != b[j]) {
                return a[i] < b[j];
            }
            i++;
            j++;
        }
    }
    return a.size() < b.size();
}

inline std::string parseComPort(const std::string &friendlyName) {
    size_t open = friendlyName.rfind("(COM");
    if (open == std::string::npos) {
        return "";
    }
    size_t numStart = open + 4;
    size_t numEnd = numStart;
    while (numEnd < friendlyName.size() && friendlyName[numEnd] >= '0'
        && friendlyName[numEnd] <= '9') {
        numEnd++;
    }
    if (numEnd == numStart || numEnd >= friendlyName.size() || friendlyName[numEnd] != ')') {
        return "";
    }
    return "COM" + friendlyName.substr(numStart, numEnd - numStart);
}

inline std::string prettifyByIdName(const std::string &byId) {
    std::string out = byId;
    const std::string usbPrefix = "usb-";
    if (out.compare(0, usbPrefix.size(), usbPrefix) == 0) {
        out.erase(0, usbPrefix.size());
    }
    for (size_t i = 0; i < out.size(); i++) {
        if (out[i] == '_') {
            out[i] = ' ';
        }
    }
    return out;
}

inline std::string displayLabel(const SerialPort &port) {
    if (port.description.empty() || port.path.empty()) {
        return port.description.empty() ? port.path : port.description;
    }
    return port.description + " (" + port.path + ")";
}

} // namespace SerialPorts

std::vector<SerialPort> enumerateSerialPorts();
