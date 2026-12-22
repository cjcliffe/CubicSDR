// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "WaterfallCanvas.h"

#include <imgui.h>

#include "ui/imgui/imgui_draw_util.h"
#include "DemodMarkers.h"
#include "WaterfallDrag.h"
#include "WaterfallHover.h"
#include "TuneRange.h"
#include "FontScale.h"
#include "CubicSDR.h"
#include "CubicSDRDefs.h"
#include "AppFrame.h"
#include "SpectrumCanvas.h"
#include "ui/imgui/BgfxBackend.h"
#include "ui/imgui/MenuState.h"
#include "Frequency.h"
#include "StringUtil.h"


#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef USE_HAMLIB
#include "RigThread.h"
#endif

namespace {

void drawCenterWText(
    const SpecFrame &f, const std::wstring &text, float cxPx, float cyPx, float fontPx, ImU32 col) {
    std::string utf8 = wstringToUtf8(text);
    drawCenterText(f.dl, utf8.c_str(), cxPx, cyPx, fontPx, col);
}

} // namespace

WaterfallCanvas::WaterfallCanvas(const std::string &windowName)
    : PanelView(), spectrumCanvas(nullptr), viewName(windowName), activeTheme(nullptr), texReady(false),
      isView(false), centerFreq(0), bandwidth(0), lastBandwidth(0), dragState(WF_DRAG_NONE),
      nextDragState(WF_DRAG_NONE), hoverDemod(nullptr), fft_size(0), new_fft_size(0), waterfall_lines(0),
      dragOfs(0), mouseZoom(1.0f), zoom(1.0f), freqMoving(false), freqMove(0.0), hoverAlpha(1.0f),
      rightDragDist(0.0f), midZooming(false), midZoomStartY(0), dragBW(0), shiftDown(false), altDown(false),
      leftDown(false), rightDown(false), originX01(0.0f), originY01(0.0f), lastX01(0.0f),
      lastY01(0.0f), lastDragX01(0.0f), mouseX01(0.0f), lastHoverShift(false), lastHoverAlt(false),
      minBandwidth(30000), fft_size_changed(false) {
    tex[0] = BGFX_INVALID_HANDLE;
    tex[1] = BGFX_INVALID_HANDLE;
    pacer.setLinesPerSecond(DEFAULT_WATERFALL_LPS);
    requestCursor(SHELL_CURSOR_CROSS);
}

WaterfallCanvas::~WaterfallCanvas() {
    if (bgfx::isValid(tex[0])) {
        bgfx::destroy(tex[0]);
    }
    if (bgfx::isValid(tex[1])) {
        bgfx::destroy(tex[1]);
    }
}

void WaterfallCanvas::setup(unsigned int fft_size_in, int waterfall_lines_in) {
    if (fft_size == fft_size_in && waterfall_lines_in == waterfall_lines) {
        return;
    }
    fft_size = fft_size_in;
    waterfall_lines = waterfall_lines_in;

    ring.setup(fft_size, waterfall_lines);
    texReady = false;
    lastFrameTime = std::chrono::steady_clock::now();
}

void WaterfallCanvas::setFFTSize(unsigned int fft_size_in) {
    if (fft_size_in == fft_size) {
        return;
    }
    new_fft_size = fft_size_in;
    fft_size_changed.store(true);
}

WaterfallCanvas::DragState WaterfallCanvas::getDragState() {
    return dragState;
}

WaterfallCanvas::DragState WaterfallCanvas::getNextDragState() {
    return nextDragState;
}

void WaterfallCanvas::attachSpectrumCanvas(SpectrumCanvas *canvas_in) {
    spectrumCanvas = canvas_in;
}

SpectrumVisualDataQueuePtr WaterfallCanvas::getVisualDataQueue() {
    return visualDataQueue;
}

DemodulatorInstancePtr WaterfallCanvas::getHoverDemod() {
    return hoverDemod;
}

void WaterfallCanvas::clearHoverDemod() {
    hoverDemod = nullptr;
}

float WaterfallCanvas::hoverX01() const {
    return mouseX01;
}

bool WaterfallCanvas::isShiftHeld() const {
    return shiftDown || isShiftDown();
}

void WaterfallCanvas::setView(long long center_freq_in, long long bandwidth_in) {
    isView = true;
    centerFreq = center_freq_in;
    bandwidth = bandwidth_in;
    lastBandwidth = 0;
}

void WaterfallCanvas::disableView() {
    isView = false;
    centerFreq = GetCubicSDR().getFrequency();
    bandwidth = GetCubicSDR().getSampleRate();
    lastBandwidth = 0;
}

bool WaterfallCanvas::getViewState() const {
    return isView;
}

void WaterfallCanvas::setCenterFrequency(long long center_freq_in) {
    centerFreq = center_freq_in;
}

long long WaterfallCanvas::getCenterFrequency() const {
    if (isView) {
        return centerFreq;
    }
    return GetCubicSDR().getFrequency();
}

void WaterfallCanvas::setBandwidth(long long bandwidth_in) {
    bandwidth = bandwidth_in;
}

long long WaterfallCanvas::getBandwidth() const {
    if (isView) {
        return bandwidth;
    }
    return GetCubicSDR().getSampleRate();
}

long long WaterfallCanvas::getFrequencyAt(float x) const {
    return WaterfallDrag::freqAtX(x, getCenterFrequency(), getBandwidth());
}

long long WaterfallCanvas::getFrequencyAt(float x, long long iqCenterFreq, long long iqBandwidth) const {
    return WaterfallDrag::freqAtX(x, iqCenterFreq, iqBandwidth);
}

void WaterfallCanvas::frameUpdate() {
    processInputQueue();
}

void WaterfallCanvas::processInputQueue() {
    std::lock_guard<std::mutex> lock(tex_update);

    auto now = std::chrono::steady_clock::now();
    std::chrono::duration<double> dt = now - lastFrameTime;
    lastFrameTime = now;

    size_t depth = visualDataQueue ? visualDataQueue->size() : 0;
    WaterfallPacer::Plan plan = pacer.plan(dt.count(), depth);

    SpectrumVisualDataPtr dropData;
    for (int d = 0; d < plan.dropBefore && visualDataQueue; d++) {
        if (!visualDataQueue->try_pop(dropData)) {
            break;
        }
    }

    for (int s = 0; s < plan.insert; s++) {
        SpectrumVisualDataPtr vData;
        if (!visualDataQueue || !visualDataQueue->try_pop(vData)) {
            break;
        }

        if (vData) {
            if (vData->spectrum_points.size() == fft_size * 2) {
                ring.setPoints(vData->spectrum_points);
            }
            ring.step();
        }
    }

    for (int d = 0; d < plan.dropAfter && visualDataQueue; d++) {
        if (!visualDataQueue->try_pop(dropData)) {
            break;
        }
    }

    updateTextures();
}

void WaterfallCanvas::updateTextures() {
    if (!bgfxBackendIsReady()) {
        return;
    }
    unsigned int half = fft_size / 2;

    if (!texReady) {
        for (int i = 0; i < 2; i++) {
            if (bgfx::isValid(tex[i])) {
                bgfx::destroy(tex[i]);
                tex[i] = BGFX_INVALID_HANDLE;
            }
        }
        if (half == 0 || waterfall_lines <= 0) {
            return;
        }
        for (int i = 0; i < 2; i++) {
            tex[i] = bgfx::createTexture2D(
                (uint16_t)half, (uint16_t)waterfall_lines, false, 1, bgfx::TextureFormat::RGBA8, 0, NULL);
            shadow[i].assign((size_t)half * (size_t)waterfall_lines, 0);
        }
        lut.assign(256 * 4, 0);
        activeTheme = nullptr;
        texReady = true;
        ring.setReady(true);
    }

    if (activeTheme != ThemeMgr::mgr.currentTheme) {
        activeTheme = ThemeMgr::mgr.currentTheme;
        std::vector<float> &lr = activeTheme->waterfallGradient.getRed();
        std::vector<float> &lg = activeTheme->waterfallGradient.getGreen();
        std::vector<float> &lb = activeTheme->waterfallGradient.getBlue();
        for (int i = 0; i < 256; i++) {
            lut[(size_t)i * 4] = clampByte(lr[(size_t)i]);
            lut[(size_t)i * 4 + 1] = clampByte(lg[(size_t)i]);
            lut[(size_t)i * 4 + 2] = clampByte(lb[(size_t)i]);
            lut[(size_t)i * 4 + 3] = 255;
        }
        for (int t = 0; t < 2; t++) {
            staging.resize((size_t)half * (size_t)waterfall_lines * 4);
            for (int i = 0; i < (int)half * waterfall_lines; i++) {
                const uint8_t *entry = &lut[(size_t)shadow[t][(size_t)i] * 4];
                staging[(size_t)i * 4] = entry[0];
                staging[(size_t)i * 4 + 1] = entry[1];
                staging[(size_t)i * 4 + 2] = entry[2];
                staging[(size_t)i * 4 + 3] = 255;
            }
            const bgfx::Memory *mem = bgfx::copy(staging.data(), (uint32_t)staging.size());
            bgfx::updateTexture2D(
                tex[t], 0, 0, 0, 0, (uint16_t)half, (uint16_t)waterfall_lines, mem);
        }
    }

    WaterfallRing::UploadPlan up = ring.planUpload();
    for (const auto &op : up.ops) {
        const unsigned char *src = ring.reversedLine(op.texture) + op.srcOffset;
        std::memcpy(&shadow[op.texture][(size_t)op.y * (size_t)half], src,
            (size_t)op.height * (size_t)half);
        staging.resize((size_t)half * (size_t)op.height * 4);
        for (int i = 0; i < (int)half * op.height; i++) {
            const uint8_t *entry = &lut[(size_t)src[(size_t)i] * 4];
            staging[(size_t)i * 4] = entry[0];
            staging[(size_t)i * 4 + 1] = entry[1];
            staging[(size_t)i * 4 + 2] = entry[2];
            staging[(size_t)i * 4 + 3] = 255;
        }
        const bgfx::Memory *mem = bgfx::copy(staging.data(), (uint32_t)staging.size());
        bgfx::updateTexture2D(tex[op.texture], 0, 0, 0, (uint16_t)op.y, (uint16_t)half,
            (uint16_t)op.height, mem);
    }
    ring.commitUpload(up);
}

void WaterfallCanvas::setLinesPerSecond(int lps) {
    std::lock_guard<std::mutex> lock(tex_update);

    pacer.setLinesPerSecond(lps);

    visualDataQueue->flush();
}

void WaterfallCanvas::setMinBandwidth(int min) {
    minBandwidth = min;
}

void WaterfallCanvas::updateCenterFrequency(long long freq) {
    if (isView) {
        setView(freq, getBandwidth());
        if (spectrumCanvas) {
            spectrumCanvas->setView(freq, getBandwidth());
        }

        long long minFreq = GetCubicSDR().getFrequency() - (GetCubicSDR().getSampleRate() / 2);
        long long maxFreq = GetCubicSDR().getFrequency() + (GetCubicSDR().getSampleRate() / 2);

        if (freq - bandwidth / 2 < minFreq) {
            GetCubicSDR().setFrequency(GetCubicSDR().getFrequency() - (minFreq - (freq - bandwidth / 2)));
        }
        if (freq + bandwidth / 2 > maxFreq) {
            GetCubicSDR().setFrequency(GetCubicSDR().getFrequency() + ((freq + bandwidth / 2) - maxFreq));
        }

        long long pinned =
            pinViewCenter(freq, getBandwidth(), GetCubicSDR().getFrequency(), GetCubicSDR().getSampleRate());
        if (pinned != freq) {
            freq = pinned;
            setView(freq, getBandwidth());
            if (spectrumCanvas) {
                spectrumCanvas->setView(freq, getBandwidth());
            }
        }
    } else {
        if (spectrumCanvas) {
            spectrumCanvas->setCenterFrequency(freq);
        }
        GetCubicSDR().setFrequency(freq);
    }
}

namespace {

HoverTip hoveredDemodTip(const char *title, const char *body) {
    return {title,
        body,
        {{"SPACE", "Direct input"},
            {"[ / ]", "Nudge"},
            {"M", "Mute"},
            {"V", "Delta-lock (pin)"},
            {"DEL", "Delete"},
            {"C", "Center"},
            {"E", "Edit label"},
            {"R", "Record"},
            {"TAB", "Cycle selection"}}};
}

} // namespace

void WaterfallCanvas::updateHoverState(float mx01) {
    long long freqPos = getFrequencyAt(mx01);

    auto demodsHover = GetCubicSDR().getDemodMgr().getDemodulatorsAt(freqPos, 15000);

    hoverDemod = nullptr;

    if (altDown || isAltDown()) {
        nextDragState = WF_DRAG_RANGE;
        if (shiftDown || isShiftDown()) {
            showHelpTip(HoverTip{"New Range", "Click and drag to create a new demodulator by range.", {}});
        } else {
            showHelpTip(HoverTip{"Set Range", "Click and drag to set the current demodulator range.", {}});
        }
    } else if (!demodsHover.empty() && !(shiftDown || isShiftDown())) {
        std::vector<WaterfallHover::HoverCandidate> candidates;
        for (auto demod : demodsHover) {
            WaterfallHover::HoverCandidate cand;
            cand.freqHz = demod->getFrequency();
            cand.bandwidthHz = demod->getBandwidth();
            cand.sideband = DemodMarkers::sidebandForType(demod->getDemodulatorType());
            candidates.push_back(cand);
        }
        WaterfallHover::HoverPick pick =
            WaterfallHover::pickHover(candidates, freqPos, getBandwidth(), GetCubicSDR().getSampleRate());

        if (pick.zone == WaterfallHover::DragZone::None) {
            nextDragState = WF_DRAG_NONE;
            requestCursor(SHELL_CURSOR_CROSS);
            return;
        }

        hoverDemod = demodsHover[(size_t)pick.index];

        if (pick.zone == WaterfallHover::DragZone::Frequency) {
            requestCursor(SHELL_CURSOR_SIZING);
            nextDragState = WF_DRAG_FREQUENCY;

            showHelpTip(hoveredDemodTip("Demodulator", "Drag to change frequency."));
        } else {
            if (pick.zone == WaterfallHover::DragZone::BandwidthLeft) {
                nextDragState = WF_DRAG_BANDWIDTH_LEFT;
                requestCursor(SHELL_CURSOR_SIZEWE);
            } else if (pick.zone == WaterfallHover::DragZone::BandwidthRight) {
                nextDragState = WF_DRAG_BANDWIDTH_RIGHT;
                requestCursor(SHELL_CURSOR_SIZEWE);
            }

            showHelpTip(hoveredDemodTip("Bandwidth", "Drag to change bandwidth."));
        }
    } else {
        requestCursor(SHELL_CURSOR_CROSS);
        nextDragState = WF_DRAG_NONE;
        if (shiftDown || isShiftDown()) {
            showHelpTip(HoverTip{"Waterfall",
                "",
                {{"Click", "Create a new demodulator"}, {"ALT-drag", "Draw a new range"}}});
        } else {
            showHelpTip(HoverTip{"Waterfall",
                "",
                {{"Click", "Set demodulator frequency"},
                    {"ALT-drag", "Draw a range"},
                    {"SHIFT-click", "Create new"},
                    {"Arrows / wheel", "Navigate / zoom"},
                    {"C", "Center"},
                    {"TAB", "Cycle selection"},
                    {"Right-drag", "Adjust visual gain"},
                    {"Right-click", "Reset visual gain"},
                    {"Middle-drag up/down", "Glide-zoom"},
                    {"SHIFT-R / SHIFT-M", "Record / mute all"}}});
        }
    }
}

void WaterfallCanvas::onEnterView() {
    PanelView::onEnterView();
    requestCursor(SHELL_CURSOR_CROSS);
    requestFocus();
}

void WaterfallCanvas::syncModifiers(bool shift, bool alt) {
    PanelView::syncModifiers(shift, alt);
    shiftDown = shiftDown && shift;
    altDown = altDown && alt;
}

void WaterfallCanvas::onLeaveView() {
    requestCursor(SHELL_CURSOR_CROSS);
    hoverDemod = nullptr;
    hoverAlpha = 0.0f;
    mouseZoom = 1.0f;
    leftDown = false;
    rightDown = false;
    shiftDown = false;
    altDown = false;
    freqMoving = false;
    if (midZooming) {
        midZooming = false;
        zoom = 1.0f;
    }
}

void WaterfallCanvas::setMouseZoom(float mouseZoom_in) {
    mouseZoom = mouseZoom_in;
}

void WaterfallCanvas::OnKeyUp(KeyEvent& event) {
    shiftDown = event.shift;
    altDown = event.alt;
    PanelView::syncModifiers(event.shift, event.alt);
    switch (event.code) {
    case SHELL_KEY_UP:
    case SHELL_KEY_NUMPAD_UP:
        zoom = 1.0;
        if (mouseZoom != 1.0) {
            mouseZoom = 0.95f;
        }
        break;
    case SHELL_KEY_DOWN:
    case SHELL_KEY_NUMPAD_DOWN:
        zoom = 1.0;
        if (mouseZoom != 1.0) {
            mouseZoom = 1.05f;
        }
        break;
    case SHELL_KEY_LEFT:
    case SHELL_KEY_NUMPAD_LEFT:
    case SHELL_KEY_RIGHT:
    case SHELL_KEY_NUMPAD_RIGHT:
        freqMoving = false;
        break;
    }
}

void WaterfallCanvas::OnKeyDown(KeyEvent& event) {
    shiftDown = event.shift;
    altDown = event.alt;
    PanelView::syncModifiers(event.shift, event.alt);

    long long originalFreq = getCenterFrequency();
    long long freq = originalFreq;

    switch (event.code) {
    case SHELL_KEY_UP:
    case SHELL_KEY_NUMPAD_UP:
        mouseZoom = 1.0;
        zoom = shiftDown ? 0.95f : 0.9875f;
        break;
    case SHELL_KEY_DOWN:
    case SHELL_KEY_NUMPAD_DOWN:
        mouseZoom = 1.0;
        zoom = shiftDown ? 1.05f : 1.0125f;
        break;
    case SHELL_KEY_RIGHT:
    case SHELL_KEY_NUMPAD_RIGHT:
        if (isView) {
            freqMove = shiftDown ? 5.0 : 1.0;
            freqMoving = true;
        } else {
            freq += shiftDown ? (getBandwidth() * 10) : (getBandwidth() / 2);
        }
        break;
    case SHELL_KEY_LEFT:
    case SHELL_KEY_NUMPAD_LEFT:
        if (isView) {
            freqMove = shiftDown ? -5.0 : -1.0;
            freqMoving = true;
        } else {
            freq -= shiftDown ? (getBandwidth() * 10) : (getBandwidth() / 2);
        }
        break;
    case SHELL_KEY_SPACE:
        if (hoverDemod) {
            GetCubicSDR().showFrequencyInput(FDIALOG_TARGET_DEFAULT, hoverDemod);
        } else if (isView) {
            GetCubicSDR().showFrequencyInput();
        } else {
            GetCubicSDR().showFrequencyInput(FDIALOG_TARGET_CENTERFREQ);
        }
        break;
    case 'E':
        {
            DemodulatorInstancePtr labelDemod =
                hoverDemod ? hoverDemod : GetCubicSDR().getDemodMgr().getCurrentModem();
            GetCubicSDR().showLabelInput(labelDemod);
        }
        break;
    case 'C':
        if (hoverDemod) {
            GetCubicSDR().setFrequency(hoverDemod->getFrequency());
        } else if (isMouseInView()) {
            long long nfreq = getFrequencyAt(mouseX01);

            int snap = GetCubicSDR().getFrequencySnap();

            if (snap > 1) {
                nfreq = (long long)(roundf((float)nfreq / (float)snap) * (float)snap);
            }

            GetCubicSDR().setFrequency(nfreq);
        }
#ifdef USE_HAMLIB
        if (GetCubicSDR().rigIsActive()
            && (!GetCubicSDR().getRigThread()->getControlMode() || GetCubicSDR().getRigThread()->getCenterLock())) {
            GetCubicSDR().getRigThread()->setFrequency(GetCubicSDR().getFrequency(), true);
        }
#endif
        break;
    default:
        return;
    }

    if (freq != originalFreq) {
        updateCenterFrequency(freq);
    }
}

void WaterfallCanvas::drawView(const BgfxEdges &edges, float mx, float my) {
    ImVec2 origin;
    ImVec2 wsize;
    ImDrawList *dl = nullptr;
    beginPanelView(viewName.c_str(), origin, wsize, dl);
    SpecFrame f{dl, origin.x, origin.y, wsize.x, wsize.y};
    float lx = mx - origin.x;
    float ly = my - origin.y;
    bool hovered = isMouseInView() && lx >= 0.0f && ly >= 0.0f && lx < wsize.x && ly < wsize.y;
    float mx01 = lx / wsize.x;
    float my01 = 1.0f - ly / wsize.y;
    if (hovered) {
        mouseX01 = mx01;
    }

    if (edges.mouseLeft) {
        hoverDemod = nullptr;
        hoverAlpha = 0.0f;
        mouseZoom = 1.0f;
        leftDown = false;
        rightDown = false;
        if (midZooming) {
            midZooming = false;
            zoom = 1.0f;
        }
    }

    if (edges.leftPressed && hovered && !rightDown) {
        leftDown = true;
        originX01 = mx01;
        originY01 = my01;
        lastDragX01 = mx01;
        updateHoverState(mx01);
        dragState = nextDragState;
        GetCubicSDR().getDemodMgr().updateLastState();

        if (dragState && dragState != WF_DRAG_RANGE) {
            GetCubicSDR().getDemodMgr().setActiveDemodulator(
                hoverDemod ? hoverDemod : GetCubicSDR().getDemodMgr().getCurrentModem());
            auto demod = GetCubicSDR().getDemodMgr().getCurrentModem();
            if (demod) {
                dragOfs = (int)WaterfallDrag::dragOffset(mx01, getBandwidth(), getCenterFrequency(),
                    demod->getFrequency());
                dragBW = demod->getBandwidth();
            }
        }
    }

    auto demod = GetCubicSDR().getDemodMgr().getCurrentModem();
    if (leftDown && hovered && demod != nullptr) {
        if (dragState == WF_DRAG_BANDWIDTH_LEFT || dragState == WF_DRAG_BANDWIDTH_RIGHT) {
            int currentBW = WaterfallDrag::bandwidthDragStep(mx01 - lastDragX01, getBandwidth(),
                dragState == WF_DRAG_BANDWIDTH_LEFT, dragBW, MIN_BANDWIDTH, CHANNELIZER_RATE_MAX);
            demod->setBandwidth(currentBW);
            dragBW = currentBW;
            lastDragX01 = mx01;
        } else if (dragState == WF_DRAG_FREQUENCY) {
            long long bwTarget = getFrequencyAt(mx01) - dragOfs;
            long long currentFreq = demod->getFrequency();
            long long bwDiff =
                WaterfallDrag::snapDelta(bwTarget - currentFreq, GetCubicSDR().getFrequencySnap());

            if (bwDiff) {
                demod->setFrequency(pinDemodCenter(currentFreq + bwDiff, getCenterFrequency(), getBandwidth()));
                if (demod->isDeltaLock()) {
                    demod->setDeltaLockOfs(deltaLockOffset(demod->getFrequency(), GetCubicSDR().getFrequency()));
                }
                currentFreq = demod->getFrequency();
                demod->updateLabel(currentFreq);
            }
            lastDragX01 = mx01;
        }
    }

    if (edges.leftReleased) {
        GetCubicSDR().getDemodMgr().updateLastState();

        bool relIsNew = (shiftDown || isShiftDown()) || (GetCubicSDR().getDemodMgr().getCurrentModem() == nullptr)
            || (GetCubicSDR().getDemodMgr().getCurrentModem() && !GetCubicSDR().getDemodMgr().getCurrentModem()->isActive());

        DemodulatorInstancePtr relDemod =
            relIsNew ? nullptr : GetCubicSDR().getDemodMgr().getCurrentModem();

        DemodulatorMgr *mgr = &GetCubicSDR().getDemodMgr();

        if ((mx01 - originX01) == 0.0f && (my01 - originY01) == 0.0f) {
            long long freq = WaterfallDrag::clickPlaceFreq(mx01, getCenterFrequency(), getBandwidth(),
                relDemod != nullptr, relDemod ? relDemod->getFrequency() : 0, GetCubicSDR().getFrequencySnap());

            if (dragState == WF_DRAG_NONE) {
                if (!relIsNew && !GetCubicSDR().getDemodMgr().getDemodulators().empty()) {
                    mgr->updateLastState();
                    relDemod = GetCubicSDR().getDemodMgr().getCurrentModem();
                } else {
                    relIsNew = true;
                    relDemod = GetCubicSDR().getDemodMgr().newThread();
                    relDemod->setFrequency(freq);

                    relDemod->setDemodulatorType(mgr->getLastDemodulatorType());
                    relDemod->setBandwidth(mgr->getLastBandwidth());
                    relDemod->setSquelchLevel(mgr->getLastSquelchLevel());
                    relDemod->setSquelchEnabled(mgr->isLastSquelchEnabled());
                    relDemod->setGain(mgr->getLastGain());
                    relDemod->setMuted(mgr->isLastMuted());
                    if (mgr->getLastDeltaLock()) {
                        relDemod->setDeltaLock(true);
                        relDemod->setDeltaLockOfs(deltaLockOffset(freq, GetCubicSDR().getFrequency()));
                    } else {
                        relDemod->setDeltaLock(false);
                    }
                    relDemod->writeModemSettings(mgr->getLastModemSettings(mgr->getLastDemodulatorType()));
                    relDemod->run();

                    GetCubicSDR().notifyDemodulatorsChanged();
                }

                if (relDemod) {
                    relDemod->updateLabel(freq);
                    relDemod->setFrequency(freq);
                    if (relDemod->isDeltaLock()) {
                        relDemod->setDeltaLockOfs(
                            deltaLockOffset(relDemod->getFrequency(), GetCubicSDR().getFrequency()));
                    }

                    if (relIsNew) {
                        menuState().statusText = "New demodulator at frequency: " + frequencyToStr(freq);
                    } else {
                        menuState().statusText = "Moved demodulator to frequency: " + frequencyToStr(freq);
                    }

                    GetCubicSDR().getDemodMgr().setActiveDemodulator(relDemod);
                    requestCursor(SHELL_CURSOR_SIZING);
                    nextDragState = WF_DRAG_FREQUENCY;
                }
                dragState = WF_DRAG_NONE;
            } else {
                if (relDemod) {
                    GetCubicSDR().getDemodMgr().setActiveDemodulator(relDemod);
                    mgr->updateLastState();
                    relDemod->setTracking(true);
                    nextDragState = WF_DRAG_FREQUENCY;
                } else {
                    nextDragState = WF_DRAG_NONE;
                }
                dragState = WF_DRAG_NONE;
            }
        } else if (dragState == WF_DRAG_RANGE) {
            WaterfallDrag::RangeDrag range = WaterfallDrag::rangeDrag(originX01, mx01, mx01 - originX01,
                DemodMarkers::sidebandForType(mgr->getLastDemodulatorType()), getCenterFrequency(),
                getBandwidth(), GetCubicSDR().getFrequencySnap(), MIN_BANDWIDTH);

            if (range.bandwidthHz) {
                long long freq = pinDemodCenter(range.freqHz, getCenterFrequency(), getBandwidth());
                unsigned int bw = range.bandwidthHz;

                if (!relIsNew && !GetCubicSDR().getDemodMgr().getDemodulators().empty()) {
                    mgr->updateLastState();
                    relDemod = GetCubicSDR().getDemodMgr().getCurrentModem();
                } else {
                    relDemod = GetCubicSDR().getDemodMgr().newThread();
                    relDemod->setFrequency(freq);
                    relDemod->setDemodulatorType(mgr->getLastDemodulatorType());
                    relDemod->setBandwidth(bw);
                    relDemod->setSquelchLevel(mgr->getLastSquelchLevel());
                    relDemod->setSquelchEnabled(mgr->isLastSquelchEnabled());
                    relDemod->setGain(mgr->getLastGain());
                    relDemod->setMuted(mgr->isLastMuted());
                    if (mgr->getLastDeltaLock()) {
                        relDemod->setDeltaLock(true);
                        relDemod->setDeltaLockOfs(deltaLockOffset(freq, GetCubicSDR().getFrequency()));
                    } else {
                        relDemod->setDeltaLock(false);
                    }
                    relDemod->writeModemSettings(mgr->getLastModemSettings(mgr->getLastDemodulatorType()));

                    relDemod->run();

                    GetCubicSDR().notifyDemodulatorsChanged();
                }

                if (relDemod != nullptr) {
                    menuState().statusText = "New demodulator at frequency: " + frequencyToStr(freq);

                    relDemod->updateLabel(freq);
                    relDemod->setFrequency(freq);
                    if (relDemod->isDeltaLock()) {
                        relDemod->setDeltaLockOfs(
                            deltaLockOffset(relDemod->getFrequency(), GetCubicSDR().getFrequency()));
                    }
                    relDemod->setBandwidth(bw);
                    mgr->setActiveDemodulator(relDemod);
                    mgr->updateLastState();
                }
            }

            dragState = WF_DRAG_NONE;
        } else {
            dragState = WF_DRAG_NONE;
        }

        leftDown = false;
    }

    if (edges.rightPressed && hovered && !leftDown) {
        rightDown = true;
        rightDragDist = 0.0f;
        lastY01 = my01;
        requestCursor(SHELL_CURSOR_SIZENS);
    }
    if (rightDown && hovered && spectrumCanvas) {
        float dy = my01 - lastY01;
        spectrumCanvas->updateScaleFactorFromYMove(dy);
        rightDragDist += fabsf(dy);
        lastY01 = my01;
    }
    if (edges.rightReleased) {
        if (rightDragDist < 0.01f && spectrumCanvas) {
            spectrumCanvas->resetScaleFactorFromClick();
        }
        rightDown = false;
        requestCursor(SHELL_CURSOR_CROSS);
    }

    if (edges.middlePressed && hovered) {
        midZooming = true;
        midZoomStartY = (int)my;
        requestCursor(SHELL_CURSOR_SIZENS);
    }
    if (midZooming) {
        int height = (int)wsize.y;
        if (height > 0) {
            zoom = WaterfallDrag::glideZoom(midZoomStartY, (int)my, height);
        }
    }
    if (edges.middleReleased) {
        if (midZooming) {
            midZooming = false;
            zoom = 1.0f;
        }
        requestCursor(SHELL_CURSOR_CROSS);
    }

    if (edges.wheelRotV != 0 && hovered) {
        mouseZoom = WaterfallDrag::wheelZoom(edges.wheelRotV, 120);
    }

    if (hovered && !leftDown && !rightDown && !midZooming && (mx01 != lastX01 || my01 != lastY01)) {
        lastX01 = mx01;
        lastY01 = my01;
        updateHoverState(mx01);
    }
    bool shiftNow = shiftDown || isShiftDown();
    bool altNow = altDown || isAltDown();
    if (hovered && !leftDown && !rightDown && !midZooming
        && (shiftNow != lastHoverShift || altNow != lastHoverAlt)) {
        updateHoverState(mx01);
    }
    lastHoverShift = shiftNow;
    lastHoverAlt = altNow;

    long double currentZoom = zoom;

    if (mouseZoom != 1) {
        currentZoom = mouseZoom;
        mouseZoom = mouseZoom + (1.0 - mouseZoom) * 0.2;
        if (fabs(mouseZoom - 1.0) < 0.01) {
            mouseZoom = 1;
        }
    }

    if (freqMove != 0.0) {
        long long newFreq = getCenterFrequency() + (long long)((long double)getBandwidth() * freqMove) * 0.01;

        updateCenterFrequency(newFreq);

        if (!freqMoving) {
            freqMove -= (freqMove * 0.2);
            if (fabs(freqMove) < 0.01) {
                freqMove = 0.0;
            }
        }
    }

    long long bw;
    if (currentZoom != 1) {
        long long freq = GetCubicSDR().getFrequency();
        bw = getBandwidth();

        double mpos = 0;
        float mouseInView = false;

        if (isMouseInView()) {
            mpos = mouseX01;
            mouseInView = true;
        } else if (spectrumCanvas && spectrumCanvas->isMouseInView()) {
            mpos = spectrumCanvas->hoverX01();
            mouseInView = true;
        }

        if (currentZoom < 1) {
            bw = (long long)ceil((long double)bw * currentZoom);
            if (bw < minBandwidth) {
                bw = minBandwidth;
            }
            if (mouseInView) {
                long long mfreqA = getFrequencyAt((float)mpos, centerFreq, getBandwidth());
                long long mfreqB = getFrequencyAt((float)mpos, centerFreq, bw);
                centerFreq += mfreqA - mfreqB;
            }

            setView(centerFreq, bw);
        } else {
            if (isView) {
                bw = (long long)ceil((long double)bw * currentZoom);

                if (bw >= GetCubicSDR().getSampleRate()) {
                    disableView();
                    if (spectrumCanvas) {
                        spectrumCanvas->disableView();
                    }
                    bw = GetCubicSDR().getSampleRate();
                    centerFreq = GetCubicSDR().getFrequency();
                } else {
                    if (mouseInView) {
                        long long mfreqA = getFrequencyAt((float)mpos, centerFreq, getBandwidth());
                        long long mfreqB = getFrequencyAt((float)mpos, centerFreq, bw);
                        centerFreq += mfreqA - mfreqB;
                        setBandwidth(bw);
                    } else {
                        setBandwidth(bw);
                    }
                }
            }
        }
        if (centerFreq < freq && (centerFreq - bandwidth / 2) < (freq - GetCubicSDR().getSampleRate() / 2)) {
            centerFreq = (freq - GetCubicSDR().getSampleRate() / 2) + bandwidth / 2;
        }
        if (centerFreq > freq && (centerFreq + bandwidth / 2) > (freq + GetCubicSDR().getSampleRate() / 2)) {
            centerFreq = (freq + GetCubicSDR().getSampleRate() / 2) - bandwidth / 2;
        }

        if (spectrumCanvas) {
            if ((spectrumCanvas->getCenterFrequency() != centerFreq) || (spectrumCanvas->getBandwidth() != bw)) {
                if (getViewState()) {
                    spectrumCanvas->setView(centerFreq, bw);
                } else {
                    spectrumCanvas->disableView();
                    spectrumCanvas->setCenterFrequency(centerFreq);
                    spectrumCanvas->setBandwidth(bw);
                }
            }
        }
    }

    if (fft_size_changed.load()) {
        fft_size = new_fft_size;
        ring.setup(fft_size, waterfall_lines);
        texReady = false;
        fft_size_changed.store(false);
    }

    std::lock_guard<std::mutex> lock(tex_update);

    ImGui::GetWindowDrawList()->AddRectFilled(
        origin, ImVec2(origin.x + wsize.x, origin.y + wsize.y), IM_COL32(0, 0, 0, 255));
    ColorTheme *currentTheme = ThemeMgr::mgr.currentTheme;

    if (texReady) {
        int halfW = (int)fft_size / 2;
        int lines = waterfall_lines;
        int offset = ring.rowOffset();
        float u0 = 0.5f / (float)halfW;
        float u1 = 1.0f - 0.5f / (float)halfW;
        float splitY = f.oy + wsize.y * (float)(lines - offset) / (float)lines;
        float vTopA = ((float)offset + 0.5f) / (float)lines;
        float vBotA = ((float)lines - 0.5f) / (float)lines;
        ImTextureID texId0 = imguiTextureId(tex[0]);
        ImTextureID texId1 = imguiTextureId(tex[1]);
        f.dl->AddImage(texId0, ImVec2(f.ox, f.oy), ImVec2(f.ox + wsize.x * 0.5f + 0.5f, splitY),
            ImVec2(u0, vTopA), ImVec2(u1, vBotA));
        f.dl->AddImage(texId1, ImVec2(f.ox + wsize.x * 0.5f - 0.5f, f.oy), ImVec2(f.ox + wsize.x, splitY),
            ImVec2(u0, vTopA), ImVec2(u1, vBotA));
        if (offset > 0) {
            float vTopB = 0.5f / (float)lines;
            float vBotB = ((float)offset - 0.5f) / (float)lines;
            f.dl->AddImage(texId0, ImVec2(f.ox, splitY), ImVec2(f.ox + wsize.x * 0.5f + 0.5f, f.oy + wsize.y),
                ImVec2(u0, vTopB), ImVec2(u1, vBotB));
            f.dl->AddImage(texId1, ImVec2(f.ox + wsize.x * 0.5f - 0.5f, splitY),
                ImVec2(f.ox + wsize.x, f.oy + wsize.y), ImVec2(u0, vTopB), ImVec2(u1, vBotB));
        }
    }

    auto demods = GetCubicSDR().getDemodMgr().getDemodulators();
    auto selectedDemodulator = GetCubicSDR().getDemodMgr().getCurrentModem();
    if (hoverDemod && std::find(demods.begin(), demods.end(), hoverDemod) == demods.end()) {
        hoverDemod = nullptr;
    }

    bool paintIsNew = (shiftDown || isShiftDown())
        || (selectedDemodulator && !selectedDemodulator->isActive());

    bool dimSelection = selectedDemodulator
        && ((hoverDemod && hoverDemod != selectedDemodulator) || (!hoverDemod && paintIsNew));

    int currentBandwidth = (int)getBandwidth();
    std::string last_type = GetCubicSDR().getDemodMgr().getLastDemodulatorType();
    DemodMarkers::Sideband lastSideband = DemodMarkers::sidebandForType(last_type);
    int viewW = (int)wsize.x;
    int viewH = (int)wsize.y;

    if (hovered || hoverDemod) {
        hoverAlpha += (1.0f - hoverAlpha) * 0.1f;
        if (hoverAlpha > 1.5f) {
            hoverAlpha = 1.5f;
        }
        if (nextDragState == WF_DRAG_RANGE) {
            float width = 1.0f / wsize.x;
            float rangeWidth = mx01 - originX01;
            float centerPos;

            if (leftDown) {
                if (rangeWidth) {
                    width = rangeWidth;
                }
                centerPos = originX01 + width / 2.0f;
            } else {
                centerPos = mx01;
            }

            drawDemodEdges(f.dl, f.ox, f.oy, wsize.x, wsize.y, selectedDemodulator,
                paintIsNew ? currentTheme->waterfallHighlight : currentTheme->waterfallDestroy,
                viewW, viewH, 0.0f);

            if (lastSideband != DemodMarkers::Sideband::Both && leftDown) {
                centerPos = mx01;
                float p1 = centerPos;
                float p2 = centerPos - width;
                if (p2 < p1) {
                    float tmp = p1;
                    p1 = p2;
                    p2 = tmp;
                }
                ImU32 rangeCol = paintIsNew ? packColor(currentTheme->waterfallNew.r,
                                                  currentTheme->waterfallNew.g, currentTheme->waterfallNew.b,
                                                  0.51f)
                                            : packColor(currentTheme->waterfallHover.r,
                                                  currentTheme->waterfallHover.g, currentTheme->waterfallHover.b,
                                                  0.51f);
                float w1 = lastSideband == DemodMarkers::Sideband::UpperOnly ? 2.0f : 1.0f;
                float w2 = lastSideband == DemodMarkers::Sideband::LowerOnly ? 2.0f : 1.0f;
                f.dl->PushTexture(imguiAdditiveTexture());
                f.dl->AddLine(ImVec2(f.nx((p1 - 0.5f) * 2.0f), f.ny(1.0f)),
                    ImVec2(f.nx((p1 - 0.5f) * 2.0f), f.ny(-1.0f)), rangeCol, w1);
                f.dl->AddLine(ImVec2(f.nx((p2 - 0.5f) * 2.0f), f.ny(1.0f)),
                    ImVec2(f.nx((p2 - 0.5f) * 2.0f), f.ny(-1.0f)), rangeCol, w2);
                f.dl->PopTexture();
            } else {
                float centerNDC = (centerPos - 0.5f) * 2.0f;
                ImU32 rangeCol = paintIsNew ? packColor(currentTheme->waterfallNew.r,
                                                  currentTheme->waterfallNew.g, currentTheme->waterfallNew.b,
                                                  0.51f)
                                            : packColor(currentTheme->waterfallHover.r,
                                                  currentTheme->waterfallHover.g, currentTheme->waterfallHover.b,
                                                  0.51f);
                f.dl->PushTexture(imguiAdditiveTexture());
                f.dl->AddLine(ImVec2(f.nx(centerNDC), f.ny(1.0f)), ImVec2(f.nx(centerNDC), f.ny(-1.0f)),
                    rangeCol, 1.0f);
                f.dl->AddLine(ImVec2(f.nx(centerNDC - width), f.ny(1.0f)),
                    ImVec2(f.nx(centerNDC - width), f.ny(-1.0f)), rangeCol, 1.0f);
                f.dl->AddLine(ImVec2(f.nx(centerNDC + width), f.ny(1.0f)),
                    ImVec2(f.nx(centerNDC + width), f.ny(-1.0f)), rangeCol, 1.0f);
                f.dl->PopTexture();
            }
        } else {
            if (selectedDemodulator && !dimSelection) {
                bool lit = (paintIsNew && hoverDemod == nullptr) || (hoverDemod != nullptr);
                drawDemodEdges(f.dl, f.ox, f.oy, wsize.x, wsize.y, selectedDemodulator,
                    lit ? currentTheme->waterfallHighlight : currentTheme->waterfallDestroy, viewW, viewH,
                    hoverAlpha);
            }
            if (hoverDemod == nullptr) {
                long long bw = selectedDemodulator ? selectedDemodulator->getBandwidth()
                                                   : GetCubicSDR().getDemodMgr().getLastBandwidth();
                float ofs = (float)bw / (float)currentBandwidth;
                ImU32 selCol = ((paintIsNew && selectedDemodulator) || (!selectedDemodulator))
                    ? packColor(currentTheme->waterfallNew.r, currentTheme->waterfallNew.g,
                          currentTheme->waterfallNew.b, 0.51f)
                    : packColor(currentTheme->waterfallHover.r, currentTheme->waterfallHover.g,
                          currentTheme->waterfallHover.b, 0.51f);
                float cx = f.nx((mx01 - 0.5f) * 2.0f);
                f.dl->PushTexture(imguiAdditiveTexture());
                f.dl->AddLine(ImVec2(cx, f.ny(1.0f)), ImVec2(cx, f.ny(-1.0f)), selCol, 1.0f);
                if (lastSideband != DemodMarkers::Sideband::UpperOnly) {
                    f.dl->AddLine(ImVec2(f.nx((mx01 - 0.5f) * 2.0f - ofs), f.ny(1.0f)),
                        ImVec2(f.nx((mx01 - 0.5f) * 2.0f - ofs), f.ny(-1.0f)), selCol, 1.0f);
                }
                if (lastSideband != DemodMarkers::Sideband::LowerOnly) {
                    f.dl->AddLine(ImVec2(f.nx((mx01 - 0.5f) * 2.0f + ofs), f.ny(1.0f)),
                        ImVec2(f.nx((mx01 - 0.5f) * 2.0f + ofs), f.ny(-1.0f)), selCol, 1.0f);
                }
                f.dl->PopTexture();
            } else if (hoverDemod != selectedDemodulator) {
                drawDemodEdges(f.dl, f.ox, f.oy, wsize.x, wsize.y, hoverDemod, currentTheme->waterfallHover,
                    viewW, viewH, hoverAlpha);
            }
        }
    } else {
        hoverAlpha += (0.0f - hoverAlpha) * 0.05f;
        if (hoverAlpha < 1.0e-5f) {
            hoverAlpha = 0.0f;
        }
        if (selectedDemodulator) {
            drawDemodEdges(f.dl, f.ox, f.oy, wsize.x, wsize.y, selectedDemodulator,
                currentTheme->waterfallHighlight, viewW, viewH, 0.0f);
        }
    }

    for (auto &loopDemod : demods) {
        if (!loopDemod->isActive() && loopDemod != selectedDemodulator) {
            continue;
        }
        if (hoverDemod == loopDemod || (selectedDemodulator == loopDemod && !dimSelection)) {
            continue;
        }
        drawDemodEdges(f.dl, f.ox, f.oy, wsize.x, wsize.y, loopDemod, currentTheme->waterfallHighlight, viewW,
            viewH, 0.0f);
    }

    for (auto &loopDemod : demods) {
        loopDemod->getVisualCue()->step();

        int squelchBreak = loopDemod->getVisualCue()->getSquelchBreak();
        if (squelchBreak) {
            drawDemodEdges(f.dl, f.ox, f.oy, wsize.x, wsize.y, loopDemod, currentTheme->waterfallHover, viewW,
                viewH, (float)squelchBreak / 60.0f);
        }
    }

    endPanelView();
}

void WaterfallCanvas::drawDemodEdges(ImDrawList *dl, float ox, float oy, float w, float h,
    const DemodulatorInstancePtr &demod, const RGBA4f &color, int viewW, int viewH, float washAlpha) {
    if (!demod) {
        return;
    }
    SpecFrame f{dl, ox, oy, w, h};
    long long centerFreqHz = getCenterFrequency();
    long long spanHz = getBandwidth();
    long long demodFreq = demod->getFrequency();
    if (demod->isDeltaLock()) {
        demodFreq = GetCubicSDR().getFrequency() + demod->getDeltaLockOfs();
    }
    float uxUnit = (float)(demodFreq - (centerFreqHz - spanHz / 2)) / (float)spanHz;

    DemodMarkers::MarkerInput in;
    in.freqHz = demodFreq;
    in.bandwidthHz = demod->getBandwidth();
    in.sideband = DemodMarkers::sidebandForType(demod->getDemodulatorType());
    in.viewCenterHz = centerFreqHz;
    in.viewSpanHz = spanHz;
    in.viewWidthPx = viewW;
    in.viewHeightPx = viewH;
    DemodMarkers::MarkerGeometry geo = DemodMarkers::markerGeometry(in);

    ImU32 edgeCol = packColor(color.r, color.g, color.b, 0.51f);
    dl->PushTexture(imguiAdditiveTexture());
    float cx = f.nx(geo.uxPos);
    dl->AddLine(ImVec2(cx, f.ny(1.0f)), ImVec2(cx, f.ny(-1.0f)), edgeCol, 1.0f);
    float lx = f.nx(geo.uxPos - geo.ofsLeft);
    dl->AddLine(ImVec2(lx, f.ny(1.0f)), ImVec2(lx, f.ny(-1.0f)), edgeCol, 1.0f);
    float rx = f.nx(geo.uxPos + geo.ofsRight);
    dl->AddLine(ImVec2(rx, f.ny(1.0f)), ImVec2(rx, f.ny(-1.0f)), edgeCol, 1.0f);
    if (washAlpha > 0.0f) {
        ImU32 washCol = packColor(color.r, color.g, color.b, 0.2f * washAlpha);
        dl->AddRectFilled(ImVec2(f.nx(geo.uxPos - geo.ofsLeft), f.ny(1.0f)),
            ImVec2(f.nx(geo.uxPos + geo.ofsRight), f.ny(-1.0f)), washCol);
    }
    dl->PopTexture();

    double fontScale = FontScale::getScaleFactor();
    float labelFontPx = 16.0f * (float)fontScale;
    float xOfs = 2.0f / (float)viewW;
    float hPos = 20.0f / (float)viewH;
    std::string demodStr(
        DemodMarkers::demodTypeLabel(demod->getDemodulatorType(), demod->getDemodulatorLock() != 0));
    if (demodStr == "LSB") {
        uxUnit -= xOfs;
    } else if (demodStr == "USB") {
        uxUnit += xOfs;
    }
    float labelX = f.nx(2.0f * (uxUnit - 0.5f));
    if (!demod->getDemodulatorUserLabel().empty()) {
        float typeY = f.ny(-1.0f + hPos * 1.2f + hPos * 1.2f * (float)fontScale);
        float userY = f.ny(-1.0f + hPos * 1.2f);
        drawCenterWText(f, utf8ToWstring(demodStr), labelX + 1.0f, typeY + 1.0f, labelFontPx,
            IM_COL32(0, 0, 0, 255));
        drawCenterWText(
            f, utf8ToWstring(demodStr), labelX, typeY, labelFontPx, IM_COL32_WHITE);
        drawCenterWText(f, demod->getDemodulatorUserLabel(), labelX + 1.0f, userY + 1.0f, labelFontPx,
            IM_COL32(0, 0, 0, 255));
        drawCenterWText(f, demod->getDemodulatorUserLabel(), labelX, userY, labelFontPx, IM_COL32_WHITE);
    } else {
        float labelY = f.ny(-1.0f + hPos * 1.2f);
        drawCenterWText(f, utf8ToWstring(demodStr), labelX + 1.0f, labelY + 1.0f, labelFontPx,
            IM_COL32(0, 0, 0, 255));
        drawCenterWText(f, utf8ToWstring(demodStr), labelX, labelY, labelFontPx, IM_COL32_WHITE);
    }
}

WaterfallCanvas::PopupAnchor WaterfallCanvas::demodPopupAnchor(
    const DemodulatorInstancePtr &demod) const {
    PopupAnchor out;
    ViewSize vsz = viewSize();
    ImVec2 vorg = viewOrigin();
    float vw = (float)vsz.x;
    float vh = (float)vsz.y;
    if (!demod || vw <= 0.0f || vh <= 0.0f) {
        return out;
    }
    long long spanHz = getBandwidth();
    if (spanHz <= 0) {
        return out;
    }
    long long demodFreq = demod->getFrequency();
    if (demod->isDeltaLock()) {
        demodFreq = GetCubicSDR().getFrequency() + demod->getDeltaLockOfs();
    }
    float uxUnit = (float)(demodFreq - (getCenterFrequency() - spanHz / 2)) / (float)spanHz;
    if (uxUnit < 0.0f || uxUnit > 1.0f) {
        return out;
    }
    float xOfs = 2.0f / vw;
    std::string demodStr(
        DemodMarkers::demodTypeLabel(demod->getDemodulatorType(), demod->getDemodulatorLock() != 0));
    if (demodStr == "LSB") {
        uxUnit -= xOfs;
    } else if (demodStr == "USB") {
        uxUnit += xOfs;
    }
    double fontScale = FontScale::getScaleFactor();
    float labelFontPx = 16.0f * (float)fontScale;
    float hPos = 20.0f / vh;
    float topNdc = -1.0f + hPos * 1.2f;
    if (!demod->getDemodulatorUserLabel().empty()) {
        topNdc += hPos * 1.2f * (float)fontScale;
    }
    SpecFrame f{nullptr, vorg.x, vorg.y, vw, vh};
    out.x = f.nx(2.0f * (uxUnit - 0.5f));
    if (out.x < vorg.x + 4.0f) {
        out.x = vorg.x + 4.0f;
    } else if (out.x > vorg.x + vw - 4.0f) {
        out.x = vorg.x + vw - 4.0f;
    }
    out.yTop = f.ny(topNdc) - labelFontPx * 0.5f - 6.0f;
    out.visible = true;
    return out;
}
