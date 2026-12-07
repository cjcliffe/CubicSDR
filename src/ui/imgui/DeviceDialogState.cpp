// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/DeviceDialogState.h"

#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include <chrono>
#include <cstdio>
#include <cstring>

#include <SDL3/SDL.h>

#include "AppConfig.h"
#include "ColorTheme.h"
#include "CubicSDR.h"
#include "CubicSDRDefs.h"
#include "Frequency.h"
#include "SDREnumerator.h"

namespace {

struct BusyCursor {
    BusyCursor() {
        waitCursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_WAIT);
        arrowCursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
        if (waitCursor != nullptr) {
            SDL_SetCursor(waitCursor);
        }
    }
    ~BusyCursor() {
        if (arrowCursor != nullptr) {
            SDL_SetCursor(arrowCursor);
            SDL_DestroyCursor(arrowCursor);
        }
        if (waitCursor != nullptr) {
            SDL_DestroyCursor(waitCursor);
        }
    }
    SDL_Cursor *waitCursor = nullptr;
    SDL_Cursor *arrowCursor = nullptr;
};

const char *kNoModulesTitle =
    "(\xE2\x95\xAF\xC2\xB0\xE2\x96\xA1\xC2\xB0\xEF\xBC\x89\xE2\x95\xAF\xEF\xB5\xB5 \xE2\x94\xBB\xE2\x94\x81\xE2\x94\xBB)";
const char *kNoModulesMsg =
    "\nNo SoapySDR modules were found.\n\nCubicSDR requires at least one SoapySDR device support module to be installed.\n\nPlease visit https://github.com/cjcliffe/CubicSDR/wiki and in the build instructions for your platform read the 'Support Modules' section for more information.";

long long steadyMs() {
    return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

DevicePropRow *findProp(DeviceDialogState &ds, const std::string &key) {
    for (auto &row : ds.props) {
        if (row.key == key) {
            return &row;
        }
    }
    return nullptr;
}

void setRowText(DevicePropRow &row, const std::string &value) {
    std::strncpy(row.textBuf, value.c_str(), sizeof(row.textBuf) - 1);
    row.textBuf[sizeof(row.textBuf) - 1] = '\0';
    row.committedText = value;
}

ImVec4 themeVec(const RGBA4f &c) {
    return ImVec4(c.r, c.g, c.b, c.a);
}

ImVec4 themeScaled(const RGBA4f &c, float s) {
    float r = c.r * s;
    float g = c.g * s;
    float b = c.b * s;
    if (r > 1.0f) {
        r = 1.0f;
    }
    if (g > 1.0f) {
        g = 1.0f;
    }
    if (b > 1.0f) {
        b = 1.0f;
    }
    return ImVec4(r, g, b, c.a);
}

ImVec4 themeHoverBg(const RGBA4f &c) {
    float s = 1.0f;
    for (int i = 0; i < 8; i++) {
        float lum = 0.2126f * c.r * s + 0.7152f * c.g * s + 0.0722f * c.b * s;
        if (lum <= 0.55f) {
            break;
        }
        s *= 0.75f;
    }
    return themeScaled(c, s);
}

int pushDialogTheme() {
    const ColorTheme &th = *ThemeMgr::mgr.currentTheme;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, themeVec(th.generalBackground));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, themeVec(th.generalBackground));
    ImGui::PushStyleColor(ImGuiCol_Border, themeVec(th.uiBorder));
    ImGui::PushStyleColor(ImGuiCol_Text, themeVec(th.text));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, themeScaled(th.text, 0.55f));
    ImGui::PushStyleColor(ImGuiCol_Button, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, themeVec(th.uiActive));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, themeVec(th.uiField));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, themeScaled(th.uiField, 1.35f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, themeScaled(th.uiField, 1.7f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg, themeScaled(th.uiField, 1.5f));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, themeScaled(th.uiField, 1.5f));
    ImGui::PushStyleColor(ImGuiCol_Header, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_CheckMark, themeVec(th.text));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, themeScaled(th.generalBackground, 2.0f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, themeHoverBg(th.uiHover));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, themeVec(th.uiActive));
    ImGui::PushStyleColor(ImGuiCol_Separator, themeVec(th.uiButton));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, themeVec(th.uiField));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg,
        ImVec4(th.uiHover.r, th.uiHover.g, th.uiHover.b, 0.35f));
    return 24;
}

void addTextRow(DeviceDialogState &ds, const std::string &section, const std::string &key,
    const std::string &label, const std::string &value, const std::string &help) {
    DevicePropRow row;
    row.key = key;
    row.label = label;
    row.help = help;
    row.section = section;
    row.kind = DevicePropKind::Text;
    ds.props.push_back(row);
    setRowText(ds.props.back(), value);
}

void addIntRow(DeviceDialogState &ds, const std::string &section, const std::string &key,
    const std::string &label, int value, const std::string &help, double rangeMin = 0.0,
    double rangeMax = 0.0) {
    DevicePropRow row;
    row.key = key;
    row.label = label;
    row.help = help;
    row.section = section;
    row.kind = DevicePropKind::Int;
    row.rangeMin = rangeMin;
    row.rangeMax = rangeMax;
    row.intValue = value;
    row.committedInt = value;
    ds.props.push_back(row);
}

void addDoubleRow(DeviceDialogState &ds, const std::string &section, const std::string &key,
    const std::string &label, double value, const std::string &help, double rangeMin = 0.0,
    double rangeMax = 0.0) {
    DevicePropRow row;
    row.key = key;
    row.label = label;
    row.help = help;
    row.section = section;
    row.kind = DevicePropKind::Double;
    row.rangeMin = rangeMin;
    row.rangeMax = rangeMax;
    row.doubleValue = value;
    row.committedDouble = value;
    ds.props.push_back(row);
}

void addBoolRow(DeviceDialogState &ds, const std::string &section, const std::string &key,
    const std::string &label, bool value, const std::string &help) {
    DevicePropRow row;
    row.key = key;
    row.label = label;
    row.help = help;
    row.section = section;
    row.kind = DevicePropKind::Bool;
    row.boolValue = value;
    ds.props.push_back(row);
}

void addChoiceRow(DeviceDialogState &ds, const std::string &section, const std::string &key,
    const std::string &label, const std::vector<std::string> &options,
    const std::vector<std::string> &optionNames, const std::string &value, const std::string &help) {
    DevicePropRow row;
    row.key = key;
    row.label = label;
    row.help = help;
    row.section = section;
    row.kind = DevicePropKind::Choice;
    row.options = options;
    row.optionNames = optionNames.empty() ? options : optionNames;
    row.choiceIndex = 0;
    for (size_t i = 0; i < options.size(); i++) {
        if (options[i] == value) {
            row.choiceIndex = (int)i;
            break;
        }
    }
    ds.props.push_back(row);
}

void addArgRow(DeviceDialogState &ds, const std::string &section, const SoapySDR::ArgInfo &arg) {
    std::string help = arg.key + ": " + arg.description;
    switch (arg.type) {
    case SoapySDR::ArgInfo::INT: {
        int intVal = 0;
        try {
            intVal = std::stoi(arg.value);
        } catch (const std::invalid_argument &) {
        }
        double rangeMin = 0.0;
        double rangeMax = 0.0;
        if (arg.range.minimum() != arg.range.maximum()) {
            rangeMin = arg.range.minimum();
            rangeMax = arg.range.maximum();
        }
        addIntRow(ds, section, arg.key, arg.name, intVal, help, rangeMin, rangeMax);
        break;
    }
    case SoapySDR::ArgInfo::FLOAT: {
        double floatVal = 0.0;
        try {
            floatVal = std::stod(arg.value);
        } catch (const std::invalid_argument &) {
        }
        double rangeMin = 0.0;
        double rangeMax = 0.0;
        if (arg.range.minimum() != arg.range.maximum()) {
            rangeMin = arg.range.minimum();
            rangeMax = arg.range.maximum();
        }
        addDoubleRow(ds, section, arg.key, arg.name, floatVal, help, rangeMin, rangeMax);
        break;
    }
    case SoapySDR::ArgInfo::BOOL:
        addBoolRow(ds, section, arg.key, arg.name, arg.value == "true", help);
        break;
    case SoapySDR::ArgInfo::STRING:
        if (!arg.options.empty()) {
            addChoiceRow(ds, section, arg.key, arg.name, arg.options, arg.optionNames, arg.value, help);
        } else {
            addTextRow(ds, section, arg.key, arg.name, arg.value, help);
        }
        break;
    }
}

std::string choiceValue(DevicePropRow &row) {
    if (row.options.empty()) {
        return "";
    }
    if (row.choiceIndex < 0 || row.choiceIndex >= (int)row.options.size()) {
        row.choiceIndex = 0;
    }
    return row.options[(size_t)row.choiceIndex];
}

std::string doubleText(double value) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%g", value);
    return std::string(buf);
}

void probeDevice(DeviceDialogState &ds, SDRDeviceInfo *selDev) {
    ds.props.clear();
    if (selDev != nullptr && selDev->isAvailable()) {
        BusyCursor busyCursor;
        ds.dev = selDev;
        ds.selectedDevice = selDev;
        ds.removeDevice = selDev->isManual() ? selDev : nullptr;
        DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(selDev->getDeviceId());

        SoapySDR::Device *soapyDev = selDev->getSoapyDevice();
        SoapySDR::ArgInfoList args = soapyDev->getSettingInfo();

        addTextRow(ds, "General Settings", "name", "Name", devConfig->getDeviceName(), "");
        addIntRow(ds, "General Settings", "offset", "Offset (kHz)", (int)(devConfig->getOffset() / 1000),
            "");

        const std::string &currentSetAntenna = devConfig->getAntennaName();
        std::vector<std::string> antennaOpts = selDev->getAntennaNames(SOAPY_SDR_RX, 0);
        if (antennaOpts.size() > 1) {
            std::string antennaToSelect = antennaOpts.front();
            if (std::find(antennaOpts.begin(), antennaOpts.end(), currentSetAntenna)
                != antennaOpts.end()) {
                antennaToSelect = currentSetAntenna;
            } else {
                devConfig->setAntennaName(antennaToSelect);
            }
            addChoiceRow(ds, "General Settings", "antenna", "Antenna", antennaOpts, antennaOpts,
                antennaToSelect, "antenna: ");
        } else {
            devConfig->setAntennaName("");
        }

        long deviceSampleRate = devConfig->getSampleRate();
        if (!deviceSampleRate) {
            deviceSampleRate = selDev->getSampleRateNear(SOAPY_SDR_RX, 0, GetCubicSDR().getSampleRate());
        }
        std::vector<long> rateOpts = selDev->getSampleRates(SOAPY_SDR_RX, 0);
        std::vector<std::string> rateValues;
        std::vector<std::string> rateNames;
        for (long rate : rateOpts) {
            rateValues.push_back(std::to_string(rate));
            rateNames.push_back(frequencyToStr(rate));
        }
        addChoiceRow(ds, "General Settings", "sample_rate", "Sample Rate", rateValues, rateNames,
            std::to_string(deviceSampleRate), "sample_rate: ");

        addIntRow(ds, "General Settings", "ppm", "PPM", devConfig->getPPM(), "");
        addBoolRow(ds, "General Settings", "agc", "Automatic Gain", devConfig->getAGCMode(), "");

        if (!args.empty()) {
            for (auto args_i : args) {
                SoapySDR::ArgInfo arg = args_i;
                DeviceConfig *runtimeConfig =
                    GetCubicSDR().getConfig()->getDevice(selDev->getDeviceId());
                arg.value = runtimeConfig->getSetting(arg.key, soapyDev->readSetting(arg.key));
                addArgRow(ds, "Run-time Settings", arg);
            }
        }

        args = selDev->getSoapyDevice()->getStreamArgsInfo(SOAPY_SDR_RX, 0);
        ConfigSettings devStreamOpts = devConfig->getStreamOpts();
        if (!devStreamOpts.empty()) {
            for (auto &arg : args) {
                if (devStreamOpts.find(arg.key) != devStreamOpts.end()) {
                    arg.value = devStreamOpts[arg.key];
                }
            }
        }
        for (const SoapySDR::ArgInfo &arg : args) {
            addArgRow(ds, "Stream Settings", arg);
        }
    } else if (selDev != nullptr && !selDev->isAvailable() && selDev->isManual()) {
        ds.dev = nullptr;
        ds.selectedDevice = selDev;
        ds.removeDevice = selDev;
    }
    ds.statusMsg = "";
}

void commitRow(DeviceDialogState &ds, const std::string &key) {
    DevicePropRow *row = findProp(ds, key);
    if (ds.dev == nullptr || row == nullptr) {
        return;
    }
    DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(ds.dev->getDeviceId());
    if (key == "name") {
        std::string devName(row->textBuf);
        devConfig->setDeviceName(devName);
        for (auto &treeRow : ds.rows) {
            if (treeRow.device == ds.dev) {
                treeRow.label = devConfig->getDeviceName();
            }
        }
        if (ds.dev->isActive()) {
            GetCubicSDR().getAppFrame()->updateTitle();
        }
        if (devName.empty()) {
            setRowText(*row, devConfig->getDeviceName());
        } else {
            row->committedText = devName;
        }
        return;
    }
    if (key == "offset") {
        long long offsetHz = (long long)row->intValue * 1000;
        devConfig->setOffset(offsetHz);
        if (ds.dev->isActive() || !GetCubicSDR().getDevice()) {
            GetCubicSDR().setOffset(offsetHz);
        }
        row->committedInt = row->intValue;
        return;
    }
    if (key == "sample_rate") {
        long srate = 0;
        try {
            srate = std::stol(choiceValue(*row));
            devConfig->setSampleRate(srate);
            if (ds.dev->isActive() || !GetCubicSDR().getDevice()) {
                GetCubicSDR().setSampleRate(srate);
            }
        } catch (const std::invalid_argument &) {
        }
        return;
    }
    if (key == "antenna") {
        try {
            std::string antennaName = choiceValue(*row);
            devConfig->setAntennaName(antennaName);
            if (ds.dev->isActive() || !GetCubicSDR().getDevice()) {
                GetCubicSDR().setAntennaName(antennaName);
            }
        } catch (const std::invalid_argument &) {
        }
        return;
    }
    if (key == "ppm") {
        devConfig->setPPM(row->intValue);
        if (ds.dev->isActive() || !GetCubicSDR().getDevice()) {
            GetCubicSDR().setPPM(row->intValue);
        }
        row->committedInt = row->intValue;
        return;
    }
    if (key == "agc") {
        devConfig->setAGCMode(row->boolValue);
        if (ds.dev->isActive() || !GetCubicSDR().getDevice()) {
            GetCubicSDR().setAGCMode(row->boolValue);
        }
        return;
    }
    if (row->section == "Run-time Settings") {
        SoapySDR::Device *soapyDev = ds.dev->getSoapyDevice();
        std::string settingValue;
        if (row->kind == DevicePropKind::Choice) {
            settingValue = choiceValue(*row);
        } else if (row->kind == DevicePropKind::Bool) {
            settingValue = row->boolValue ? "true" : "false";
        } else if (row->kind == DevicePropKind::Int) {
            settingValue = std::to_string(row->intValue);
            row->committedInt = row->intValue;
        } else if (row->kind == DevicePropKind::Double) {
            settingValue = doubleText(row->doubleValue);
            row->committedDouble = row->doubleValue;
        } else {
            settingValue = std::string(row->textBuf);
            row->committedText = settingValue;
        }
        soapyDev->writeSetting(row->key, settingValue);
        if (ds.dev->isActive()) {
            GetCubicSDR().getSDRThread()->writeSetting(row->key, settingValue);
        }
    }
}

void doStartDevice(DeviceDialogState &ds) {
    if (ds.dev == nullptr) {
        return;
    }
    long long nowMs = steadyMs();
    if (nowMs - ds.lastStartMs < 500) {
        return;
    }
    ds.lastStartMs = nowMs;
    BusyCursor busyCursor;

    SoapySDR::Kwargs settingArgs;
    SoapySDR::Kwargs streamArgs;
    SoapySDR::ArgInfoList args = ds.dev->getSoapyDevice()->getSettingInfo();
    for (const SoapySDR::ArgInfo &arg : args) {
        DevicePropRow *row = findProp(ds, arg.key);
        if (row == nullptr) {
            continue;
        }
        if (row->kind == DevicePropKind::Choice) {
            settingArgs[arg.key] = choiceValue(*row);
        } else if (row->kind == DevicePropKind::Bool) {
            settingArgs[arg.key] = row->boolValue ? "true" : "false";
        } else if (row->kind == DevicePropKind::Int) {
            settingArgs[arg.key] = std::to_string(row->intValue);
        } else if (row->kind == DevicePropKind::Double) {
            settingArgs[arg.key] = doubleText(row->doubleValue);
        } else {
            settingArgs[arg.key] = std::string(row->textBuf);
        }
    }

    args = ds.dev->getSoapyDevice()->getStreamArgsInfo(SOAPY_SDR_RX, 0);
    for (const SoapySDR::ArgInfo &arg : args) {
        DevicePropRow *row = findProp(ds, arg.key);
        if (row == nullptr) {
            continue;
        }
        if (row->kind == DevicePropKind::Choice) {
            streamArgs[arg.key] = choiceValue(*row);
        } else if (row->kind == DevicePropKind::Bool) {
            streamArgs[arg.key] = row->boolValue ? "true" : "false";
        } else if (row->kind == DevicePropKind::Int) {
            streamArgs[arg.key] = std::to_string(row->intValue);
        } else if (row->kind == DevicePropKind::Double) {
            streamArgs[arg.key] = doubleText(row->doubleValue);
        } else {
            streamArgs[arg.key] = std::string(row->textBuf);
        }
    }

    AppConfig *cfg = GetCubicSDR().getConfig();
    DeviceConfig *devConfig = cfg->getDevice(ds.dev->getDeviceId());
    devConfig->setSettings(settingArgs);
    devConfig->setStreamOpts(streamArgs);
    GetCubicSDR().setDeviceArgs(settingArgs);
    GetCubicSDR().setStreamArgs(streamArgs);
    GetCubicSDR().setDevice(ds.dev, 0);
    GetCubicSDR().getAppFrame()->updateTitle();
    ds.statusMsg = "";
}

void doStopDevice(DeviceDialogState &ds) {
    if (ds.dev == nullptr) {
        return;
    }
    long long nowMs = steadyMs();
    if (nowMs - ds.lastStartMs < 500) {
        return;
    }
    ds.lastStartMs = nowMs;
    BusyCursor busyCursor;
    GetCubicSDR().stopDevice(true, 2000);
    ds.statusMsg = "";
}

void doResetDefaults(DeviceDialogState &ds) {
    if (ds.dev == nullptr) {
        return;
    }
    BusyCursor busyCursor;
    DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(ds.dev->getDeviceId());
    devConfig->resetToDefaults();
    long defaultRate = ds.dev->getSampleRateNear(SOAPY_SDR_RX, 0, DEFAULT_SAMPLE_RATE);
    devConfig->setSampleRate(defaultRate);
    if (ds.dev->isActive() || !GetCubicSDR().getDevice()) {
        GetCubicSDR().setOffset(0);
        GetCubicSDR().setPPM(0);
        GetCubicSDR().setAGCMode(true);
        GetCubicSDR().setSampleRate(defaultRate);

        std::vector<std::string> antennaOpts = ds.dev->getAntennaNames(SOAPY_SDR_RX, 0);
        if (antennaOpts.size() > 1) {
            GetCubicSDR().setAntennaName(antennaOpts.front());
        }

        if (ds.dev->isActive()) {
            GetCubicSDR().getAppFrame()->updateTitle();
        }
    }
    SDRDeviceInfo *selDev = ds.dev;
    for (auto &treeRow : ds.rows) {
        if (treeRow.device == selDev) {
            treeRow.label = devConfig->getDeviceName();
        }
    }
    ds.collapseReset = true;
    probeDevice(ds, selDev);
}

void doRefreshDevices(DeviceDialogState &ds) {
    ds.selectedDevice = nullptr;
    ds.removeDevice = nullptr;
    ds.dev = nullptr;
    ds.props.clear();
    GetCubicSDR().stopDevice(false, 2000);
    GetCubicSDR().reEnumerateDevices();
    ds.ready = false;
    ds.refresh = true;
    ds.statusMsg = "";
}

void rebuildTree(DeviceDialogState &ds) {
    ds.rows.clear();
    ds.rows.push_back({"Detected", 0, true, nullptr});
    size_t localAt = ds.rows.size();
    ds.rows.push_back({"Local Net", 0, true, nullptr});
    size_t dsAt = ds.rows.size();
    ds.rows.push_back({"Remote", 0, true, nullptr});
    size_t remoteAt = ds.rows.size();
    ds.rows.push_back({"Manual", 0, true, nullptr});
    size_t manualAt = ds.rows.size();

    std::vector<DeviceTreeRow> localRows;
    std::vector<DeviceTreeRow> dsRows;
    std::vector<DeviceTreeRow> remoteRows;
    std::vector<DeviceTreeRow> manualRows;

    std::vector<SDRDeviceInfo *> *found = SDREnumerator::enumerate_devices("", true);
    if (found != nullptr) {
        for (auto devs_i = found->begin(); devs_i != found->end(); devs_i++) {
            if ((*devs_i)->isManual()) {
                std::string devName = "Unknown";
                if ((*devs_i)->isAvailable()) {
                    DeviceConfig *devConfig =
                        GetCubicSDR().getConfig()->getDevice((*devs_i)->getDeviceId());
                    devName = devConfig->getDeviceName();
                } else {
                    devName = (*devs_i)->getDeviceId();
                }
                manualRows.push_back({devName, 1, false, *devs_i});
            } else if ((*devs_i)->isRemote()) {
                DeviceConfig *devConfig =
                    GetCubicSDR().getConfig()->getDevice((*devs_i)->getDeviceId());
                dsRows.push_back({devConfig->getDeviceName(), 1, false, *devs_i});
            } else {
                DeviceConfig *devConfig =
                    GetCubicSDR().getConfig()->getDevice((*devs_i)->getDeviceId());
                localRows.push_back({devConfig->getDeviceName(), 1, false, *devs_i});
            }
        }
    }

    std::vector<std::string> remotes = SDREnumerator::getRemotes();
    if (!remotes.empty()) {
        for (const std::string &remote : remotes) {
            std::vector<SDRDeviceInfo *> *foundRemote = SDREnumerator::enumerate_devices(remote, true);
            DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(remote);
            remoteRows.push_back({devConfig->getDeviceName(), 1, true, nullptr});
            if (foundRemote != nullptr) {
                for (auto remoteDevs_i = foundRemote->begin(); remoteDevs_i != foundRemote->end();
                     remoteDevs_i++) {
                    remoteRows.push_back({(*remoteDevs_i)->getName(), 2, false, *remoteDevs_i});
                }
            }
        }
    }

    ds.rows.insert(ds.rows.begin() + manualAt, manualRows.begin(), manualRows.end());
    ds.rows.insert(ds.rows.begin() + remoteAt, remoteRows.begin(), remoteRows.end());
    ds.rows.insert(ds.rows.begin() + dsAt, dsRows.begin(), dsRows.end());
    ds.rows.insert(ds.rows.begin() + localAt, localRows.begin(), localRows.end());

    ds.expandAll = true;
    ds.ready = true;
    ds.refresh = false;
    ds.statusMsg = "";

    SDRDeviceInfo *activeDev = GetCubicSDR().getDevice();
    std::string targetId =
        activeDev ? activeDev->getDeviceId() : GetCubicSDR().getConfig()->getLastDeviceId();
    if (!targetId.empty() && ds.selectedDevice == nullptr) {
        for (auto &row : ds.rows) {
            if (row.device != nullptr && !row.branch && row.device->getDeviceId() == targetId) {
                probeDevice(ds, row.device);
                if (!row.device->isActive()) {
                    ds.focusStart = true;
                }
                break;
            }
        }
    } else if (ds.selectedDevice != nullptr) {
        probeDevice(ds, ds.selectedDevice);
    }
}

} // namespace

DeviceDialogState &deviceDialogState() {
    static DeviceDialogState state;
    return state;
}

void openDeviceDialog(bool dismissOnStart) {
    DeviceDialogState &ds = deviceDialogState();
    ds.open = true;
    ds.dismissOnStart = dismissOnStart;
    ds.justOpened = true;
    ds.ready = false;
    ds.refresh = true;
    ds.failed = false;
    ds.expandAll = false;
    ds.focusStart = false;
    ds.editingText = false;
    ds.statusMsg = "";
    ds.rows.clear();
    ds.rows.push_back({"Initializing", 0, true, nullptr});
    ds.selectedDevice = nullptr;
    ds.dev = nullptr;
    ds.removeDevice = nullptr;
    ds.props.clear();
    ds.lastStartMs = 0;
    ds.collapseReset = false;
    ds.addOpen = false;
}

void closeDeviceDialog() {
    DeviceDialogState &ds = deviceDialogState();
    ds.open = false;
    ds.addOpen = false;
    ds.dev = nullptr;
    ds.selectedDevice = nullptr;
    ds.removeDevice = nullptr;
    ds.rows.clear();
    ds.props.clear();
    GetCubicSDR().setDeviceSelectorClosed();
}

void serviceDeviceDialog() {
    DeviceDialogState &ds = deviceDialogState();
    if (!ds.open) {
        return;
    }
    if (ds.dismissOnStart && ds.dev != nullptr && ds.dev->isActive()) {
        closeDeviceDialog();
        return;
    }
    if (!ds.refresh) {
        return;
    }
    if (GetCubicSDR().areModulesMissing()) {
        if (!ds.failed) {
            ds.failed = true;
            openConfirm(kNoModulesTitle, kNoModulesMsg, nullptr);
        }
        return;
    }
    if (GetCubicSDR().areDevicesEnumerating() || !GetCubicSDR().areDevicesReady()) {
        ds.statusMsg = GetCubicSDR().getNotification();
        if (ds.rows.size() != 1 || ds.rows[0].label != "Initializing") {
            ds.rows.clear();
            ds.rows.push_back({"Initializing", 0, true, nullptr});
        }
        return;
    }
    rebuildTree(ds);
}

using DeferSink = std::function<void(std::function<void()>)>;

static std::string trimCopy(const std::string &value) {
    size_t b = value.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) {
        return "";
    }
    size_t e = value.find_last_not_of(" \t\r\n");
    return value.substr(b, e - b + 1);
}

static std::string treeRowId(const DeviceTreeRow &row) {
    if (row.branch) {
        return "##devbr" + std::to_string(row.depth) + " " + row.label;
    }
    std::string id = row.device != nullptr ? row.device->getDeviceId() : std::to_string((long long)&row);
    return "##dev " + id;
}

static void drawTree(DeviceDialogState &ds, const DeferSink &defer) {
    int depth = 0;
    for (size_t i = 0; i < ds.rows.size();) {
        DeviceTreeRow &row = ds.rows[i];
        while (depth > row.depth) {
            ImGui::TreePop();
            depth--;
        }
        std::string nodeLabel = row.label + treeRowId(row);
        if (row.branch) {
            if (ds.expandAll) {
                ImGui::SetNextItemOpen(true);
            }
            if (ImGui::TreeNodeEx(nodeLabel.c_str(), ImGuiTreeNodeFlags_SpanFullWidth)) {
                depth = row.depth + 1;
                i++;
            } else {
                int closedDepth = row.depth;
                do {
                    i++;
                } while (i < ds.rows.size() && ds.rows[i].depth > closedDepth);
            }
        } else {
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen
                | ImGuiTreeNodeFlags_SpanFullWidth;
            if (row.device != nullptr && row.device == ds.selectedDevice) {
                flags |= ImGuiTreeNodeFlags_Selected;
            }
            ImGui::TreeNodeEx(nodeLabel.c_str(), flags);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                if (row.device != ds.selectedDevice) {
                    ds.selectedDevice = row.device;
                    SDRDeviceInfo *selDev = row.device;
                    defer([selDev]() {
                        DeviceDialogState &live = deviceDialogState();
                        for (auto &liveRow : live.rows) {
                            if (!liveRow.branch && liveRow.device == selDev) {
                                probeDevice(live, selDev);
                                break;
                            }
                        }
                    });
                }
            }
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                defer([]() {
                    DeviceDialogState &live = deviceDialogState();
                    if (live.dev == nullptr) {
                        return;
                    }
                    if (live.dev->isActive()) {
                        closeDeviceDialog();
                        return;
                    }
                    live.dismissOnStart = true;
                    doStartDevice(live);
                });
            }
            i++;
        }
    }
    while (depth > 0) {
        ImGui::TreePop();
        depth--;
    }
    ds.expandAll = false;
}

static bool choiceCombo(const char *id, int *index, std::vector<std::string> &names) {
    return ImGui::Combo(
        id, index,
        [](void *data, int idx) -> const char * {
            auto *list = (std::vector<std::string> *)data;
            if (idx < 0 || idx >= (int)list->size()) {
                return "";
            }
            return (*list)[(size_t)idx].c_str();
        },
        &names, (int)names.size());
}

static void drawProps(DeviceDialogState &ds, bool escNow, bool &editingNow, bool &ctrlFocused,
    const DeferSink &defer) {
    if (ds.dev == nullptr || ds.props.empty()) {
        ImGui::TextDisabled("Select a device to view settings.");
        return;
    }
    for (size_t i = 0; i < ds.props.size();) {
        const std::string &section = ds.props[i].section;
        ImGui::SetNextItemOpen(true, ImGuiCond_Once);
        if (!ImGui::CollapsingHeader(section.c_str())) {
            do {
                i++;
            } while (i < ds.props.size() && ds.props[i].section == section);
            continue;
        }
        if (ImGui::BeginTable(("##props" + section).c_str(), 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthFixed);
            ImGui::TableSetupColumn("##control", ImGuiTableColumnFlags_WidthStretch);
            while (i < ds.props.size() && ds.props[i].section == section) {
                DevicePropRow &row = ds.props[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(row.label.c_str());
                if (!row.help.empty() && ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", row.help.c_str());
                }
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-FLT_MIN);
                std::string id = "##prop" + row.key;
                std::string key = row.key;
                if (row.kind == DevicePropKind::Text) {
                    bool done = ImGui::InputText(
                        id.c_str(), row.textBuf, sizeof(DevicePropRow::textBuf),
                        ImGuiInputTextFlags_EnterReturnsTrue);
                    if (ImGui::IsItemActive()) {
                        editingNow = true;
                    }
                    if (done || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
                        defer([key]() { commitRow(deviceDialogState(), key); });
                    }
                    if (!row.help.empty() && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", row.help.c_str());
                    }
                } else if (row.kind == DevicePropKind::Int) {
                    bool done = ImGui::InputInt(
                        id.c_str(), &row.intValue, 1, 10, ImGuiInputTextFlags_EnterReturnsTrue);
                    if (ImGui::IsItemActive()) {
                        editingNow = true;
                    }
                    if (done || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
                        defer([key]() {
                            DeviceDialogState &live = deviceDialogState();
                            DevicePropRow *liveRow = findProp(live, key);
                            if (liveRow != nullptr && liveRow->rangeMin != liveRow->rangeMax) {
                                if (liveRow->intValue < (int)liveRow->rangeMin) {
                                    liveRow->intValue = (int)liveRow->rangeMin;
                                }
                                if (liveRow->intValue > (int)liveRow->rangeMax) {
                                    liveRow->intValue = (int)liveRow->rangeMax;
                                }
                            }
                            commitRow(live, key);
                        });
                    }
                    if (!row.help.empty() && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", row.help.c_str());
                    }
                } else if (row.kind == DevicePropKind::Double) {
                    bool done = ImGui::InputDouble(
                        id.c_str(), &row.doubleValue, 0.0, 0.0, "%g",
                        ImGuiInputTextFlags_EnterReturnsTrue);
                    if (ImGui::IsItemActive()) {
                        editingNow = true;
                    }
                    if (done || (ImGui::IsItemDeactivatedAfterEdit() && !escNow)) {
                        defer([key]() {
                            DeviceDialogState &live = deviceDialogState();
                            DevicePropRow *liveRow = findProp(live, key);
                            if (liveRow != nullptr && liveRow->rangeMin != liveRow->rangeMax) {
                                if (liveRow->doubleValue < liveRow->rangeMin) {
                                    liveRow->doubleValue = liveRow->rangeMin;
                                }
                                if (liveRow->doubleValue > liveRow->rangeMax) {
                                    liveRow->doubleValue = liveRow->rangeMax;
                                }
                            }
                            commitRow(live, key);
                        });
                    }
                    if (!row.help.empty() && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", row.help.c_str());
                    }
                } else if (row.kind == DevicePropKind::Bool) {
                    if (ImGui::Checkbox(id.c_str(), &row.boolValue)) {
                        defer([key]() { commitRow(deviceDialogState(), key); });
                    }
                    if (ImGui::IsItemFocused()) {
                        ctrlFocused = true;
                    }
                    if (!row.help.empty() && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", row.help.c_str());
                    }
                } else {
                    if (choiceCombo(id.c_str(), &row.choiceIndex, row.optionNames)) {
                        defer([key]() { commitRow(deviceDialogState(), key); });
                    }
                    if (ImGui::IsItemFocused()) {
                        ctrlFocused = true;
                    }
                    if (!row.help.empty() && ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", row.help.c_str());
                    }
                }
                i++;
            }
            ImGui::EndTable();
        }
    }
    ImGui::SetNextItemOpen(false, ds.collapseReset ? ImGuiCond_Always : ImGuiCond_Once);
    ds.collapseReset = false;
    if (ImGui::CollapsingHeader("Reset Device")) {
        ImGui::BeginDisabled(!ds.ready);
        if (ImGui::Button("Reset", ImVec2(140.0f, 0.0f))) {
            defer([]() { doResetDefaults(deviceDialogState()); });
        }
        if (ImGui::IsItemFocused()) {
            ctrlFocused = true;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Reset the selected device's stored settings to defaults");
        }
        ImGui::EndDisabled();
    }
}

static void drawAddForm(DeviceDialogState &ds, const DeferSink &defer) {
    if (!ds.addOpen) {
        return;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(460.0f, 0.0f), ImGuiCond_FirstUseEver);
    bool keepOpen = true;
    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoSavedSettings;
    bool begun = ImGui::Begin("Add SoapySDR Device", &keepOpen, flags);
    if (begun) {
        ImGui::TextWrapped(
            "Manually add a SoapyRemote or SoapySDR device.\n\nUseful for a device that is not detected automatically.");
        if (ds.addModuleIndex < 0 || ds.addModuleIndex >= (int)ds.addModules.size()) {
            ds.addModuleIndex = 0;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        choiceCombo("##addmodule", &ds.addModuleIndex, ds.addModules);
        std::string module =
            ds.addModules.empty() ? "" : ds.addModules[(size_t)ds.addModuleIndex];
        if (module == "SoapyRemote") {
            ImGui::TextUnformatted("Remote Address (address[:port])");
        } else {
            ImGui::TextUnformatted("SoapySDR Device Parameters, i.e. 'addr=192.168.1.105'");
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##addparam", ds.addParam, sizeof(DeviceDialogState::addParam));
        float btnW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        bool cancelPressed = ImGui::Button("Cancel", ImVec2(btnW, 0.0f));
        ImGui::SameLine();
        bool okPressed = ImGui::Button("OK", ImVec2(btnW, 0.0f));
        if (okPressed) {
            std::string param(ds.addParam);
            ds.addOpen = false;
            defer([module, param]() {
                if (module == "SoapyRemote") {
                    if (!SDREnumerator::hasRemoteModule()) {
                        openConfirm("SoapyRemote not found.",
                            "Install SoapyRemote module to add remote servers.\n\nhttps://github.com/pothosware/SoapyRemote",
                            nullptr);
                        return;
                    }
                    std::string addr = trimCopy(param);
                    if (!addr.empty()) {
                        GetCubicSDR().addRemote(addr);
                    }
                    DeviceDialogState &live = deviceDialogState();
                    live.ready = false;
                    live.refresh = true;
                    live.statusMsg = "";
                } else {
                    SDREnumerator::addManual(module, param);
                    doRefreshDevices(deviceDialogState());
                }
            });
        } else if (cancelPressed || !keepOpen) {
            ds.addOpen = false;
        }
    }
    ImGui::End();
}

void drawDeviceOverlay(DeviceDialogState &ds, float ww, float wh, const DeferSink &defer) {
    if (!ds.open) {
        return;
    }
    bool wasEditing = ds.editingText;
    bool editingNow = false;
    bool ctrlFocused = false;
    bool covered = dialogState().open || confirmState().open;
    ImGui::PushFont(imguiSansFont(), 15.0f);
    int themeColors = pushDialogTheme();
    float w = ww - 80.0f;
    if (w > 750.0f) {
        w = 750.0f;
    }
    if (w < 400.0f) {
        w = ww - 40.0f;
    }
    float h = wh - 80.0f;
    if (h > 500.0f) {
        h = 500.0f;
    }
    if (h < 300.0f) {
        h = wh - 40.0f;
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(500.0f, 350.0f), ImVec2(ww - 20.0f, wh - 20.0f));
    if (ds.justOpened) {
        ImGui::SetNextWindowPos(ImVec2((ww - w) * 0.5f, (wh - h) * 0.5f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
        ImGui::SetNextWindowFocus();
        ds.justOpened = false;
    }
    bool keepOpen = true;
    bool *pOpen = ds.addOpen ? nullptr : &keepOpen;
    ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
    bool begun = ImGui::Begin("CubicSDR :: SDR Devices", pOpen, flags);
    ImVec2 modalPos(0.0f, 0.0f);
    ImVec2 modalSize(0.0f, 0.0f);
    if (begun) {
        modalPos = ImGui::GetWindowPos();
        modalSize = ImGui::GetWindowSize();
        float contentW = ImGui::GetContentRegionAvail().x;
        float footerH = ImGui::GetFrameHeightWithSpacing() * 2.0f + ImGui::GetStyle().ItemSpacing.y;
        ImGui::BeginChild("##devtree", ImVec2(contentW * 0.4f, -footerH), ImGuiChildFlags_Borders,
            ImGuiWindowFlags_HorizontalScrollbar);
        drawTree(ds, defer);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##devprops", ImVec2(0.0f, -footerH), ImGuiChildFlags_Borders);
        bool escNow = ImGui::IsKeyPressed(ImGuiKey_Escape, false)
            && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        drawProps(ds, escNow, editingNow, ctrlFocused, defer);
        ImGui::EndChild();

        bool devActive = ds.dev != nullptr && ds.dev->isActive();
        float treeW = contentW * 0.4f;
        float pairW = (treeW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        float startW = 160.0f;
        ImGui::BeginDisabled(!ds.ready);
        if (ImGui::Button("Refresh", ImVec2(pairW, 0.0f))) {
            defer([]() { doRefreshDevices(deviceDialogState()); });
        }
        if (ImGui::IsItemFocused()) {
            ctrlFocused = true;
        }
        ImGui::SameLine();
        const char *addLabel = ds.removeDevice != nullptr ? "Remove" : "Add";
        if (ImGui::Button(addLabel, ImVec2(pairW, 0.0f))) {
            if (ds.removeDevice != nullptr) {
                SDRDeviceInfo *gone = ds.removeDevice;
                defer([gone]() {
                    DeviceDialogState &live = deviceDialogState();
                    SDREnumerator::removeManual(gone->getDriver(), gone->getManualParams());
                    for (auto it = live.rows.begin(); it != live.rows.end();) {
                        if (!it->branch && it->device == gone) {
                            it = live.rows.erase(it);
                        } else {
                            it++;
                        }
                    }
                    live.props.clear();
                    live.dev = nullptr;
                    live.selectedDevice = nullptr;
                    live.removeDevice = nullptr;
                });
            } else {
                ds.addModules.clear();
                ds.addModules.push_back("SoapyRemote");
                for (const std::string &factory : SDREnumerator::getFactories()) {
                    if (factory != "remote" && factory != "null") {
                        ds.addModules.push_back(factory);
                    }
                }
                ds.addModuleIndex = 0;
                ds.addParam[0] = '\0';
                ds.addOpen = true;
            }
        }
        if (ImGui::IsItemFocused()) {
            ctrlFocused = true;
        }
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - startW);
        if (ds.focusStart) {
            ImGui::SetKeyboardFocusHere();
            ds.focusStart = false;
        }
        const char *startLabel = devActive ? "Stop" : "Start";
        if (ImGui::Button(startLabel, ImVec2(startW, 0.0f))) {
            if (ds.dev != nullptr) {
                if (devActive) {
                    ds.statusMsg = "Stopping " + ds.dev->getName() + "...";
                    defer([]() { doStopDevice(deviceDialogState()); });
                } else {
                    ds.statusMsg = "Starting " + ds.dev->getName() + "...";
                    defer([]() { doStartDevice(deviceDialogState()); });
                }
            }
        }
        ImGui::EndDisabled();

        std::string derivedStatus;
        const char *statusText = nullptr;
        if (!ds.statusMsg.empty()) {
            statusText = ds.statusMsg.c_str();
        } else if (devActive) {
            derivedStatus = "Streaming " + ds.dev->getName() + ".";
            statusText = derivedStatus.c_str();
        } else {
            statusText = "Ready.";
        }
        ImGui::TextDisabled("%s", statusText);
    }
    ImGui::End();
    ds.editingText = editingNow;
    if (ds.addOpen) {
        drawAddForm(ds, defer);
        if (begun && !covered && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ds.addOpen = false;
        }
        ImGui::PopStyleColor(themeColors);
        ImGui::PopFont();
        return;
    }
    bool enterStarts = begun && !covered && ImGui::IsKeyPressed(ImGuiKey_Enter, false) && !wasEditing
        && !ctrlFocused && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && ds.ready
        && ds.dev != nullptr && !ds.dev->isActive();
    if (!keepOpen && !covered) {
        closeDeviceDialog();
    } else if (enterStarts) {
        ds.statusMsg = "Starting " + ds.dev->getName() + "...";
        defer([]() { doStartDevice(deviceDialogState()); });
    } else if (begun && !covered && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !wasEditing
        && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        closeDeviceDialog();
    } else if (begun && !covered && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && wasEditing) {
        defer([]() {
            DeviceDialogState &live = deviceDialogState();
            for (auto &row : live.props) {
                if (row.kind == DevicePropKind::Text) {
                    setRowText(row, row.committedText);
                } else if (row.kind == DevicePropKind::Int) {
                    row.intValue = row.committedInt;
                } else if (row.kind == DevicePropKind::Double) {
                    row.doubleValue = row.committedDouble;
                }
            }
        });
    } else if (begun && !covered && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false)) {
        ImVec2 mp = ImGui::GetIO().MousePos;
        if (mp.x < modalPos.x || mp.y < modalPos.y || mp.x >= modalPos.x + modalSize.x
            || mp.y >= modalPos.y + modalSize.y) {
            closeDeviceDialog();
        }
    }
    ImGui::PopStyleColor(themeColors);
    ImGui::PopFont();
}
