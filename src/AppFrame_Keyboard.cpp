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

void AppFrame::gkNudge(const DemodulatorInstancePtr& demod, int snap) {
    if (demod) {
        //A delta-locked demod rides the center: slide the assembly instead of
        //setting a frequency the post thread snaps straight back (GH#629).
        //The post thread advances the demod and its label exactly once.
        if (demod->isDeltaLock()) {
            GetCubicSDR().setFrequency(GetCubicSDR().getFrequency()+snap);
            return;
        }

        auto demodFreq = demod->getFrequency()+snap;
        auto demodBw = demod->getBandwidth();

        auto ctr = GetCubicSDR().getFrequency();
        auto bw = GetCubicSDR().getSampleRate();

        // Don't let it get nudged out of view.
        if (ctr - (bw / 2) > (demodFreq - demodBw / 2) || ctr + (bw / 2) < (demodFreq + demodBw / 2)) {
            GetCubicSDR().setFrequency(ctr+(snap*2));
        }

        demod->setFrequency(demod->getFrequency()+snap);
        demod->updateLabel(demod->getFrequency());
    }
}

static bool panelNavKey(int code, EditKey &key) {
    switch (code) {
    case SHELL_KEY_DELETE:
        key = EditKey::Delete;
        return true;
    case SHELL_KEY_RETURN:
    case SHELL_KEY_NUMPAD_ENTER:
        key = EditKey::Enter;
        return true;
    case SHELL_KEY_ESCAPE:
        key = EditKey::Escape;
        return true;
    default:
        break;
    }
    return false;
}

static void forwardNavKey(KeyEvent &event, PanelView *target) {
    EditKey navKey;
    if (panelNavKey(event.code, navKey)) {
        target->queueKey(navKey);
    }
}

int AppFrame::OnGlobalKeyDown(KeyEvent &event) {
    if (!windowActive) {
        return -1;
    }

    if (shell != nullptr) {
        shell->feedBackendKey(event, true);
    }
    if (anyOverlayOpen()) {
        if (!event.ctrl && !event.alt) {
            int code = event.code;
            bool controlKey = (code >= SHELL_KEY_F1 && code <= SHELL_KEY_F24);
            switch (code) {
            case SHELL_KEY_BACK:
            case SHELL_KEY_TAB:
            case SHELL_KEY_RETURN:
            case SHELL_KEY_ESCAPE:
            case SHELL_KEY_DELETE:
            case SHELL_KEY_INSERT:
            case SHELL_KEY_HOME:
            case SHELL_KEY_END:
            case SHELL_KEY_PAGEUP:
            case SHELL_KEY_PAGEDOWN:
            case SHELL_KEY_LEFT:
            case SHELL_KEY_RIGHT:
            case SHELL_KEY_UP:
            case SHELL_KEY_DOWN:
            case SHELL_KEY_SHIFT:
            case SHELL_KEY_CONTROL:
            case SHELL_KEY_MENU:
            case SHELL_KEY_WINDOWS_MENU:
            case SHELL_KEY_NUMPAD_ENTER:
            case SHELL_KEY_NUMPAD_LEFT:
            case SHELL_KEY_NUMPAD_RIGHT:
            case SHELL_KEY_NUMPAD_UP:
            case SHELL_KEY_NUMPAD_DOWN:
            case SHELL_KEY_NUMPAD_INSERT:
            case SHELL_KEY_NUMPAD_DELETE:
            case SHELL_KEY_NUMPAD_HOME:
            case SHELL_KEY_NUMPAD_END:
            case SHELL_KEY_NUMPAD_PAGEUP:
            case SHELL_KEY_NUMPAD_PAGEDOWN:
                controlKey = true;
                break;
            default:
                break;
            }
            if (!controlKey) {
                return -1;
            }
        }
        return 1;
    }
    if (menuState().dropdownOpen) {
        return 1;
    }
#if ENABLE_DIGITAL_LAB
    if (digitalConsoleFocused()) {
        return 1;
    }
#endif

    
    if (modemProps && (modemProps->hasFocus() || modemProps->isMouseInView() || modemProps->capturesKeys())) {
        bool ctrlChord = event.ctrl && !event.alt;
        forwardNavKey(event, modemProps);
        return ctrlChord ? 1 : -1;
    }

    if (bookmarkView && isBookmarksPanelVisible()
        && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())) {
        forwardNavKey(event, bookmarkView);
        return -1;
    }

    // Ctrl+B shares the bookmark menu toggle path, Ctrl+D the device
    // selector path. Session chords replace the old accelerator table.
    if (event.ctrl && !event.alt) {
        int keyCode = event.code;
        if (keyCode == 'B' || keyCode == 'b' || keyCode == 2) {
            toggleBookmarks();
            return 1;
        }
        if (keyCode == 'D' || keyCode == 'd' || keyCode == 4) {
            GetCubicSDR().deviceSelector();
            return 1;
        }
        if (keyCode == 'O' || keyCode == 'o' || keyCode == 15) {
            dispatchMenuAction(MenuAction{MenuActionKind::SessionOpen});
            return 1;
        }
        if (keyCode == 'S' || keyCode == 's' || keyCode == 19) {
            dispatchMenuAction(MenuAction{MenuActionKind::SessionSave});
            return 1;
        }
        if (keyCode == 'A' || keyCode == 'a' || keyCode == 1) {
            dispatchMenuAction(MenuAction{MenuActionKind::SessionSaveAs});
            return 1;
        }
    }
    
    DemodulatorInstancePtr demod = nullptr;
     
    DemodulatorInstancePtr lastDemod = GetCubicSDR().getDemodMgr().getCurrentModem();
    //Nudge always acts on the selection.
    DemodulatorInstancePtr actionDemod = lastDemod;
    
    int snap = GetCubicSDR().getFrequencySnap();

    // AltGr chords claim no shortcuts; their text still arrives separately.
    if (event.ctrl && event.alt) {
        return -1;
    }
    
    if (event.ctrl) {
        return 1;
    }
    
    if (event.shift) {
        if (snap != 1) {
            snap /= 2;
        }
    }
    
    switch (event.code) {
        case SHELL_KEY_UP:
        case SHELL_KEY_NUMPAD_UP:
        case SHELL_KEY_DOWN:
        case SHELL_KEY_NUMPAD_DOWN:
        case SHELL_KEY_LEFT:
        case SHELL_KEY_NUMPAD_LEFT:
        case SHELL_KEY_RIGHT:
        case SHELL_KEY_NUMPAD_RIGHT:
            waterfallCanvas->OnKeyDown(event);  // TODO: Move the stuff from there to here
            return 1;
        case 'V':
            return 1;
        case 'A':
        case 'F':
        case 'L':
        case 'U':
        case 'S':
        case 'P':
        case 'M':
        case 'R':
        case 'D':
        case 'I':
        case 'N':
        case 'W':
            return 1;
        case SHELL_KEY_TAB:
            lastDemod = GetCubicSDR().getDemodMgr().getCurrentModem();
            if (event.shift) {
                demod = GetCubicSDR().getDemodMgr().getPreviousDemodulator(lastDemod);
            } else if (GetCubicSDR().getSoloMode()) {
                demod = GetCubicSDR().getDemodMgr().takeMostRecentBreaker(lastDemod);
                if (!demod) {
                    demod = GetCubicSDR().getDemodMgr().getNextDemodulator(lastDemod);
                }
            } else {
                demod = GetCubicSDR().getDemodMgr().getNextDemodulator(lastDemod);
            }
            if (demod) {
                GetCubicSDR().getDemodMgr().setActiveDemodulator(demod);
            }
            return 1;
        default:
            break;
    }
    
    //Re-dispatch the key events if the mouse cursor is within a given
    //widget region, effectively activating its specific key shortcuts,
    //which else are overridden by this global key handler.
    PanelView *keyTargets[] = {demodTuner, waterfallCanvas, spectrumCanvas, scopeCanvas, demodWaterfallCanvas,
        demodSpectrumCanvas};
    for (PanelView *target : keyTargets) {
        if (target != nullptr && target->isMouseInView()) {
            target->OnKeyDown(event);
            break;
        }
    }

    // Unmatched keys pass through so their CHAR event still generates;
    // translated brackets match in OnGlobalChar.
    return -1;
}

int AppFrame::OnGlobalKeyUp(KeyEvent &event) {
    if (!windowActive) {
        return -1;
    }

    if (shell != nullptr) {
        shell->feedBackendKey(event, false);
        shell->broadcastModifiers(event.shift, event.alt);
    }
    if (anyOverlayOpen()) {
        return 1;
    }
    if (menuState().dropdownOpen) {
        return 1;
    }
#if ENABLE_DIGITAL_LAB
    if (digitalConsoleFocused()) {
        return 1;
    }
#endif
    
    
    if (modemProps && (modemProps->hasFocus() || modemProps->isMouseInView() || modemProps->capturesKeys())) {
        return 1;
    }

    if (bookmarkView && isBookmarksPanelVisible()
        && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())) {
        return -1;
    }

    if (event.ctrl) {
        return 1;
    }

    DemodulatorInstancePtr lastDemod = GetCubicSDR().getDemodMgr().getCurrentModem();
    //V/M/R prefer the hovered demodulator but always fall back to the selection.
    DemodulatorInstancePtr actionDemod = waterfallCanvas ? waterfallCanvas->getHoverDemod() : nullptr;
    if (!actionDemod) {
        actionDemod = lastDemod;
    }

    // Last mode key pressed; D advances its sideband cycle only when
    // pressed in streak, otherwise it homes straight to DSB.
    static char lastModeKey = 0;
    
    switch (event.code) {
        case SHELL_KEY_SPACE:
            if (!demodTuner->isMouseInView()) {
                GetCubicSDR().showFrequencyInput(getFrequencyDialogTarget());
                return 1;
            }
            break;
        case SHELL_KEY_UP:
        case SHELL_KEY_NUMPAD_UP:
        case SHELL_KEY_DOWN:
        case SHELL_KEY_NUMPAD_DOWN:
        case SHELL_KEY_LEFT:
        case SHELL_KEY_NUMPAD_LEFT:
        case SHELL_KEY_RIGHT:
        case SHELL_KEY_NUMPAD_RIGHT:
            waterfallCanvas->OnKeyUp(event);
            return 1;
        case 'V':
            if (actionDemod && actionDemod->isDeltaLock()) {
                actionDemod->setDeltaLock(false);
            } else if (actionDemod) {
                actionDemod->setDeltaLockOfs(deltaLockOffset(actionDemod->getFrequency(), GetCubicSDR().getFrequency()));
                actionDemod->setDeltaLock(true);
            } else {
                bool locked = !GetCubicSDR().getDemodMgr().getLastDeltaLock();
                GetCubicSDR().getDemodMgr().setLastDeltaLock(locked);
                deltaLockButton->setSelection(locked ? 1 : -1);
            }
            break;
        case 'A':
            demodModeSelector->setSelection("AM");
            lastModeKey = 'A';
            return 1;
            break;
        case 'W':
            demodModeSelector->setSelection("CW");
            lastModeKey = 'W';
            return 1;
            break;
        case 'F':
            if (demodModeSelector->getSelectionLabel() == "FM") {
                demodModeSelector->setSelection("FMS");
            } else {
                demodModeSelector->setSelection("FM");
            }
            lastModeKey = 'F';
            return 1;
            break;
        case 'N':
            demodModeSelector->setSelection("NBFM");
            lastModeKey = 'N';
            return 1;
            break;
        case 'L':
            demodModeSelector->setSelection("LSB");
            lastModeKey = 'L';
            return 1;
            break;
        case 'U':
            demodModeSelector->setSelection("USB");
            lastModeKey = 'U';
            return 1;
            break;
        case 'D':
            if (lastModeKey == 'D') {
                if (demodModeSelector->getSelectionLabel() == "DSB") {
                    demodModeSelector->setSelection("LSB");
                } else if (demodModeSelector->getSelectionLabel() == "LSB") {
                    demodModeSelector->setSelection("USB");
                } else {
                    demodModeSelector->setSelection("DSB");
                }
            } else {
                demodModeSelector->setSelection("DSB");
            }
            lastModeKey = 'D';
            return 1;
            break;
        case 'I':
            demodModeSelector->setSelection("I/Q");
            lastModeKey = 'I';
            return 1;
            break;
        case 'S':
            GetCubicSDR().setSoloMode(!GetCubicSDR().getSoloMode());
            return 1;
            break;
        case 'R':
            if (event.shift) {
                toggleAllActiveDemodRecording();
            } else {
                toggleDemodRecording(actionDemod);
            }
            break;
        case 'P':
            GetCubicSDR().getSpectrumProcessor()->setPeakHold(!GetCubicSDR().getSpectrumProcessor()->getPeakHold());
            if (GetCubicSDR().getDemodSpectrumProcessor()) {
                GetCubicSDR().getDemodSpectrumProcessor()->setPeakHold(GetCubicSDR().getSpectrumProcessor()->getPeakHold());
            }
            peakHoldButton->setSelection(GetCubicSDR().getSpectrumProcessor()->getPeakHold()?1:0);
            peakHoldButton->clearModeChanged();
            break;
        case 'M':
            if (event.shift) {
                toggleAllDemodMuted();
            } else if (actionDemod) {
                actionDemod->setMuted(!actionDemod->isMuted());
            } else {
                bool muted = !GetCubicSDR().getDemodMgr().isLastMuted();
                GetCubicSDR().getDemodMgr().setLastMuted(muted);
                demodMuteButton->setSelection(muted ? 1 : -1);
            }
            break;
        case SHELL_KEY_DELETE:
        case SHELL_KEY_BACK:
        case SHELL_KEY_NUMPAD_DELETE:
            if (actionDemod) {
                GetCubicSDR().removeDemodulator(actionDemod);
                GetCubicSDR().getDemodMgr().deleteThread(actionDemod);
                if (waterfallCanvas && waterfallCanvas->getHoverDemod() == actionDemod) {
                    waterfallCanvas->clearHoverDemod();
                }
            }
            break;
        default:
            break;
    }

    //Re-dispatch the key events if the mouse cursor is within a given
    //widget region, effectively activating its specific key shortcuts,
    //which else are overridden by this global key handler.
    PanelView *keyTargets[] = {demodTuner, waterfallCanvas, spectrumCanvas, scopeCanvas, demodWaterfallCanvas,
        demodSpectrumCanvas};
    for (PanelView *target : keyTargets) {
        if (target != nullptr && target->isMouseInView()) {
            target->OnKeyUp(event);
            break;
        }
    }

    return 1;
}

void AppFrame::OnGlobalTextInput(const char *utf8) {
    if (!windowActive || utf8 == nullptr || utf8[0] == '\0') {
        return;
    }

    if (anyOverlayOpen()) {
        if (dialogState().suppressCharOnce) {
            dialogState().suppressCharOnce = false;
        } else if (shell != nullptr) {
            shell->feedBackendText(utf8);
        }
        return;
    }
    if (menuState().dropdownOpen) {
        return;
    }
#if ENABLE_DIGITAL_LAB
    if (digitalConsoleFocused()) {
        return;
    }
#endif

    if (shell != nullptr
        && ((modemProps
                && (modemProps->hasFocus() || modemProps->isMouseInView()
                    || modemProps->capturesKeys()))
            || (bookmarkView
                && (bookmarkView->isMouseInView() || bookmarkView->capturesKeys())))) {
        shell->feedBackendText(utf8);
        return;
    }

    // Translated characters only exist here: key down/up codes are
    // untranslated, so layout-dependent brackets match on text input.
    int snap = GetCubicSDR().getFrequencySnap();
    DemodulatorInstancePtr actionDemod = GetCubicSDR().getDemodMgr().getCurrentModem();

    switch (utf8[0]) {
        case '[':
            gkNudge(actionDemod, -snap);
            break;
        case ']':
            gkNudge(actionDemod, snap);
            break;
        case '{':
            gkNudge(actionDemod, -(snap != 1 ? snap / 2 : snap));
            break;
        case '}':
            gkNudge(actionDemod, (snap != 1 ? snap / 2 : snap));
            break;
        default:
            break;
    }
}

void AppFrame::toggleDemodRecording(const DemodulatorInstancePtr& demod) {
    if (!GetCubicSDR().getConfig()->verifyRecordingPath()) {
        return;
    }

    if (demod) {
        demod->setRecording(!demod->isRecording());
        GetCubicSDR().getBookmarkMgr().updateActiveList();
    }
}

void AppFrame::toggleAllActiveDemodRecording() {
    if (!GetCubicSDR().getConfig()->verifyRecordingPath()) {
        return;
    }

    //In-range demods only; a partial set completes, all-recording clears.
    auto activeDemods = GetCubicSDR().getDemodMgr().getOrderedDemodulators(true);
    if (activeDemods.empty()) {
        return;
    }

    bool allRecording = true;
    for (const auto& i : activeDemods) {
        if (!i->isRecording()) {
            allRecording = false;
            break;
        }
    }

    for (const auto& i : activeDemods) {

        i->setRecording(!allRecording);
    }
    //this effectively refresh the BookmarkView buttons, including Recording buttons.
    GetCubicSDR().getBookmarkMgr().updateActiveList();
}

void AppFrame::toggleAllDemodMuted() {
    //In-range demods only; a partial set completes, all-muted clears.
    auto activeDemods = GetCubicSDR().getDemodMgr().getOrderedDemodulators(true);
    if (activeDemods.empty()) {
        return;
    }

    bool allMuted = true;
    for (const auto& i : activeDemods) {
        if (!i->isMuted()) {
            allMuted = false;
            break;
        }
    }

    for (const auto& i : activeDemods) {
        i->setMuted(!allMuted);
    }
    GetCubicSDR().getBookmarkMgr().updateActiveList();
}
