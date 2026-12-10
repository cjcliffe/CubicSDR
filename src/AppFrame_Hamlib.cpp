// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "AppFrame.h"
#include "SplitUtil.h"
#include "lodepng.h"
#include "ui/imgui/ShellCanvas.h"
#include "ui/imgui/cubicsdr_icon_png.h"

#include <vector>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include "AudioSinkFileThread.h"
#include "CubicSDR.h"
#include "FontScale.h"
#include "Frequency.h"
#include "DataTree.h"
#include "ColorTheme.h"
#include "DemodulatorMgr.h"
#include "ui/imgui/DeviceDialogState.h"
#include "ui/imgui/DialogState.h"
#include "ui/imgui/MenuState.h"

#if ENABLE_DIGITAL_LAB
#include "ui/imgui/DigitalConsoleState.h"
#endif
#include "TuneRange.h"
#include "SpectrumDsp.h"
#include "WaterfallLps.h"

#include <thread>
#include <iostream>
#include <iomanip>

#include <cstddef>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifdef USE_HAMLIB
#include "RigThread.h"
#include "rs232.h"
#include "ui/imgui/PortDialogState.h"
#endif

#ifdef USE_HAMLIB
void AppFrame::enableRig() {
    GetCubicSDR().stopRig();
    GetCubicSDR().initRig(rigModel, rigPort, rigSerialRate);

    if (devInfo != nullptr) {
        std::string deviceId = devInfo->getDeviceId();
        DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(deviceId);
        rigSDRIF = devConfig->getRigIF(rigModel);
        if (rigSDRIF) {
            GetCubicSDR().lockFrequency(rigSDRIF);
        } else {
            GetCubicSDR().unlockFrequency();
        }
    } else {
        GetCubicSDR().unlockFrequency();
    }
    
    GetCubicSDR().getConfig()->setRigEnabled(true);
}

void AppFrame::disableRig() {
    GetCubicSDR().stopRig();
    GetCubicSDR().unlockFrequency();
    GetCubicSDR().getConfig()->setRigEnabled(false);
}

#ifdef USE_HAMLIB
rig_model_t AppFrame::getMenuRigModel() {
    return rigModel;
}

int AppFrame::getMenuRigSerialRate() {
    return rigSerialRate;
}

const std::vector<int> &AppFrame::getMenuRigSerialRates() {
    return rigSerialRates;
}

bool AppFrame::getMenuRigEnableWanted() {
    return rigEnableWanted;
}
#endif

void AppFrame::setRigControlPort(const std::string& portName) {
    if (!portName.empty()) {
        rigPort = portName;

        GetCubicSDR().stopRig();
        GetCubicSDR().initRig(rigModel, rigPort, rigSerialRate);

    }
}


#endif

void AppFrame::actionOnMenuRig(const MenuAction &action) {
#ifdef USE_HAMLIB
    bool resetRig = false;
    if (action.kind == MenuActionKind::RigModel) {
        rigModel = (rig_model_t)action.value;

        if (devInfo != nullptr) {
            std::string deviceId = devInfo->getDeviceId();
            DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(deviceId);

            rigSDRIF = devConfig->getRigIF(rigModel);
            if (rigSDRIF) {
                GetCubicSDR().lockFrequency(rigSDRIF);
            } else {
                GetCubicSDR().unlockFrequency();
            }
        } else {
            GetCubicSDR().unlockFrequency();
        }

        resetRig = true;
    }

    if (action.kind == MenuActionKind::RigSerial) {
        rigSerialRate = action.value;
        resetRig = true;
    }

    if (action.kind == MenuActionKind::RigPort) {
        if (!portDialogOpen()) {
            openPortDialog(rigPort);
        }
    }

    if (action.kind == MenuActionKind::RigToggle) {
        resetRig = false;
        if (!GetCubicSDR().rigIsActive()) {
            enableRig();
            rigEnableWanted = true;
        } else {
            disableRig();
            rigEnableWanted = false;
        }
    }

    if (action.kind == MenuActionKind::RigSdrIf) {
        if (devInfo != nullptr) {
            std::string deviceId = devInfo->getDeviceId();
            DeviceConfig *devConfig = GetCubicSDR().getConfig()->getDevice(deviceId);
            openPrompt("Frequency", "Rig SDR-IF Frequency (Hz)",
                std::to_string(devConfig->getRigIF(rigModel)), true, 0, 2000000000,
                [this](const std::string &value) {
                    rigSDRIF = std::stoll(value);
                    std::string devId = devInfo != nullptr ? devInfo->getDeviceId() : "";
                    if (!devId.empty()) {
                        GetCubicSDR().getConfig()->getDevice(devId)->setRigIF(rigModel, rigSDRIF);
                    }
                    if (rigSDRIF && GetCubicSDR().rigIsActive()) {
                        GetCubicSDR().lockFrequency(rigSDRIF);
                    } else {
                        GetCubicSDR().unlockFrequency();
                    }
                });
        }
    }

    if (action.kind == MenuActionKind::RigControl) {
        if (GetCubicSDR().rigIsActive()) {
            RigThread *rt = GetCubicSDR().getRigThread();
            rt->setControlMode(!rt->getControlMode());
            GetCubicSDR().getConfig()->setRigControlMode(rt->getControlMode());
        } else {
            GetCubicSDR().getConfig()->setRigControlMode(!GetCubicSDR().getConfig()->getRigControlMode());
        }
    }

    if (action.kind == MenuActionKind::RigFollow) {
        if (GetCubicSDR().rigIsActive()) {
            RigThread *rt = GetCubicSDR().getRigThread();
            rt->setFollowMode(!rt->getFollowMode());
            GetCubicSDR().getConfig()->setRigFollowMode(rt->getFollowMode());
        } else {
            GetCubicSDR().getConfig()->setRigFollowMode(!GetCubicSDR().getConfig()->getRigFollowMode());
        }
    }

    if (action.kind == MenuActionKind::RigCenterLock) {
        if (GetCubicSDR().rigIsActive()) {
            RigThread *rt = GetCubicSDR().getRigThread();
            rt->setCenterLock(!rt->getCenterLock());
            GetCubicSDR().getConfig()->setRigCenterLock(rt->getCenterLock());
        } else {
            GetCubicSDR().getConfig()->setRigCenterLock(!GetCubicSDR().getConfig()->getRigCenterLock());
        }
    }

    if (action.kind == MenuActionKind::RigFollowModem) {
        if (GetCubicSDR().rigIsActive()) {
            RigThread *rt = GetCubicSDR().getRigThread();
            rt->setFollowModem(!rt->getFollowModem());
            GetCubicSDR().getConfig()->setRigFollowModem(rt->getFollowModem());
        } else {
            GetCubicSDR().getConfig()->setRigFollowModem(!GetCubicSDR().getConfig()->getRigFollowModem());
        }
    }

    if (GetCubicSDR().rigIsActive() && resetRig) {
        GetCubicSDR().stopRig();
        GetCubicSDR().initRig(rigModel, rigPort, rigSerialRate);
    }
#endif
}

#if USE_HAMLIB
void AppFrame::handleRigMenu() {
    if (rigEnableWanted && !GetCubicSDR().rigIsActive()) {
        rigEnableWanted = false;
        GetCubicSDR().stopRig();
        GetCubicSDR().getConfig()->setRigEnabled(false);
    }
}
#endif
