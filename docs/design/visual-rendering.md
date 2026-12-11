# Visual Rendering

The visual system is built on SDL3 plus bgfx plus Dear ImGui hosted in a single native window and uses a **pull-based** architecture: worker threads produce FFT/scope data into queues, and UI panels poll those queues in their `frameUpdate()` or `drawView()` handlers. Worker threads never push data to the UI.

```
SDL3 (window, event pump, clipboard, native dialogs, frame pacing)
bgfx (GPU backend, one view per frame)
ImGui (immediate-mode widgets, fonts, popups)
ShellCanvas (panel hosting, one frame per paint)
PanelView (per-panel custom draw + input contract)
SizerLayout (layout model: splits, fractions, visibility)
```

## Panels (`src/visual/`, hosted by `PanelView`)

Every panel extends `PanelView` (`src/ui/imgui/PanelView.h`), which owns a transparent ImGui window clipped to the panel rect plus the input contract:

- `feedMotion` / `feedButtonDown` / `feedButtonUp` / `feedWheel` / `feedLeave` queue raw input from the shell.
- `takeEdges` hands the queued `BgfxEdges` (press/release transition flags plus button state) to exactly one consumer per frame.
- `requestCursor` / `requestFocus` / `requestRefresh` ask the shell for cursor changes, keyboard focus, and repaints.
- `renderView` draws the panel; `frameUpdate` runs per tick regardless of painting.

Panels and their draw code:

| Panel | Canvas | Draws |
|-------|--------|-------|
| Waterfall | `WaterfallCanvas` | Scrolling spectrum history texture plus demodulator markers, hover tint, selection, ghost target, and the frequency readout |
| Spectrum | `SpectrumCanvas` | Live spectrum line with grid, peak hold, demodulator markers, and center-line readout |
| Demod waterfall/spectrum | `WaterfallCanvas` / `SpectrumCanvas` in view mode | Same canvases zoomed to the active demodulator with its own center and span |
| Scope | `ScopeCanvas` | Two-panel carousel (scope plus spectrum) with inertial slide and positional tilt |
| Tuner | `TuningCanvas` | Center frequency, demodulator frequency, bandwidth, and PPM steppers with hover states |
| Gain | `GainCanvas` | Device gain slider with active-entry label |
| Meters | `MeterCanvas` | Thin level strips: waterfall speed, spectrum averaging, demodulator gain, signal/squelch |
| Mode selector | `ModeSelectorCanvas` | Demodulator mode list plus the mute/solo/record/delta/peak buttons, which are all selector instances |
| Modem properties | `ModemPropsCanvas` | Label/value property grid for the active demodulator with inline editing |
| Bookmarks | `BookmarkCanvas` | Bookmark tree, groups, ranges, and the properties pane |
| Logo header | `LogoPanel` | Optional header image; compiled out of the default build |

## Shell frame (`src/ui/imgui/ShellCanvas.cpp`)

The main loop renders exactly one frame per iteration: one ImGui `NewFrame`, panel draws, chrome, overlays, one `Render`, one `bgfx::frame`. The loop paces itself to the configured frame interval, so input events batch into the next frame and the frame delta spans the gap so animation timing stays correct.

Within a paint, in order:

1. Panels draw into their layout rects, deepest first in attachment order.
2. Hot divider highlights draw on the foreground list. Steady divider lines are not drawn at all: every visible split reserves a 1px model gap, and the framebuffer clear color matches the divider color, so gaps read as lines for free. Only a hovered or dragged tracked divider gets an explicit highlight stroke.
3. The menu strip and status strip draw as borderless fixed-height windows inset from the layout container.
4. Overlays draw last: digital consoles, device dialog, text dialog, confirm, prompt, about, port selector.

Input flows the other way: the SDL pump translates native events to shell feeds, the shell hit-tests the pointer against layout rects and divider handles, feeds at most one panel, and tracks hover, focus transfers (clicking outside a panel commits its editors), per-panel cursors, and divider drags. Anything unconsumed — hotkeys, global keys — continues to `AppFrame` (`OnGlobalKeyDown` / `OnGlobalKeyUp` / `OnGlobalTextInput`).

Mutations requested during a paint never run inline: panels and overlays queue intents into the shell deferred-action list, drained in `tick()` after the paint, so no draw ever mutates the model it reads.

The bgfx backend initializes once (`bgfxBackendAcquire`) with an explicit renderer: Metal on Apple, OpenGL elsewhere. On Linux the acquire also reports the Wayland handle type when SDL runs on Wayland, and holds a `dlopen` reference on `libEGL.so.1` for the session; bgfx unloads EGL during its own teardown while the window surface is still alive, and the held reference keeps the mapping valid until the window is destroyed, when the frame destructor releases it. When OpenGL initialization fails on Linux, the acquire retries once with the OpenGLES renderer; `CUBICSDR_GL_RENDERER` set to `gl` or `gles` pins either side instead. The active renderer is logged at startup.

## Layout model (`src/viewmodel/SizerLayout.h`)

`SizerLayout::Layout` is a binary split tree over panel-id leaves. Splits carry a fraction, optional fixed pixel sizes and minimums, and per-side visibility. Hidden subtrees collapse with no gap; visible splits reserve exactly one divider pixel between children. Split fractions persist across sessions; splits with fixed pixel sizes are not draggable, and the rest drag by fraction.

## Fonts

Text renders through ImGui fonts, not bitmap sheets. The backend bakes DejaVu Sans Mono at 32px from memory plus the default font, with glyph ranges covering Latin, Latin Extended, box drawing, geometric shapes, and fullwidth/CJK-compat forms for contributor names and the table-flip dialog title. Panels and overlays select sizes per draw with `PushFont`, so one atlas serves every scale.

Shared text helpers live in `imgui_draw_util.h` alongside color packing, the `SpecFrame`/`PanelFrame` NDC mappers, and UTF-8 iteration: tracked/aligned/centered text, bar quads, boxes, and the demodulator marker model both spectrum and waterfall share.

## ColorTheme (`src/visual/ColorTheme.h`)

`ThemeMgr::mgr` owns eight `ColorTheme` instances and a `currentTheme` pointer plus an integer id. The id selects the theme; every other file reads colors through `currentTheme`.

| ID | Constant | Name |
|----|----------|------|
| 0 | `COLOR_THEME_DEFAULT` | Default |
| 1 | `COLOR_THEME_DEFAULT_JET` | Default (Jet Waterfall) |
| 2 | `COLOR_THEME_BW` | Black & White |
| 3 | `COLOR_THEME_SHARP` | Sharp |
| 4 | `COLOR_THEME_RAD` | Rad |
| 5 | `COLOR_THEME_TOUCH` | Touch |
| 6 | `COLOR_THEME_HD` | HD |
| 7 | `COLOR_THEME_RADAR` | RADAR |

Theme properties and their consumers:

| Property | Usage |
|----------|-------|
| `waterfallHighlight` | Active demodulator marker on the waterfall |
| `waterfallNew` | Fresh demodulator marker before it settles |
| `wfHighlight` | Waterfall highlight overlay (declared but currently unused) |
| `waterfallHover` | Hovered demodulator / frequency selector; spectrum selection marker |
| `waterfallDestroy` | Demodulator being deleted; selection while a move is pending |
| `fftLine` | Spectrum trace line |
| `fftHighlight` | Active spectrum region / selection |
| `fftFill` | Area fill under the spectrum trace (alpha from `fftFill.a`) |
| `scopeLine` | Scope trace |
| `tuningBarLight` / `tuningBarDark` | Tuner digit foreground/background |
| `tuningBarUp` / `tuningBarDown` | Tuner step-up / step-down regions |
| `meterLevel` | Meter strips: level fill |
| `meterValue` | Meters: user-set value marker band |
| `text` | General text |
| `freqLine` | Center frequency marker lines |
| `button` / `buttonHighlight` | Mode selector and button backgrounds |
| `scopeBackground` / `fftBackground` / `generalBackground` | Panel base fills (each panel paints its own) |
| `waterfallGradient` | Waterfall intensity colormap ramps |

## Waterfall canvas interactions

Mouse-down arms one drag mode per press from the hover context (`WaterfallCanvas::DragState`):

- `WF_DRAG_NONE` — plain click: retune or select, depending on context
- `WF_DRAG_FREQUENCY` — move the hovered demodulator; `dragOfs` preserves the grab offset from the demodulator center
- `WF_DRAG_BANDWIDTH_LEFT` / `WF_DRAG_BANDWIDTH_RIGHT` — resize from an edge, clamped to [`MIN_BANDWIDTH`, `CHANNELIZER_RATE_MAX`] Hz
- `WF_DRAG_RANGE` — Alt-drag draws a range; release creates a demodulator spanning it

```
WF_DRAG_NONE ──(Alt held)──> WF_DRAG_RANGE
WF_DRAG_NONE ──(Shift held)──> WF_DRAG_FREQUENCY
WF_DRAG_NONE ──(near left edge)──> WF_DRAG_BANDWIDTH_LEFT
WF_DRAG_NONE ──(near right edge)──> WF_DRAG_BANDWIDTH_RIGHT
WF_DRAG_NONE ──(over demodulator center)──> WF_DRAG_FREQUENCY
```

Hover resolution (`updateHoverState`) runs on every motion event: Alt forces range mode; otherwise a 15kHz prefilter gathers candidate demodulators, Shift bypasses demodulator hover entirely, and the `WaterfallHover` model picks the winning zone — demodulator center for moves, carrier edges for bandwidth grips, with LSB/USB sideband exclusions and nearest-candidate wins.

Keyboard, in `OnKeyDown` / `OnKeyUp`:

| Key | Condition | Action |
|-----|-----------|--------|
| UP | — | Zoom in: `zoom = 0.95` |
| DOWN | — | Zoom out: `zoom = 1.05` |
| UP | Shift held | Increase visual gain: `scaleMove = 1.0` |
| DOWN | Shift held | Decrease visual gain: `scaleMove = -1.0` |
| LEFT/RIGHT | Main view | Step the center by half the visible bandwidth, or ten bandwidths with Shift |
| LEFT/RIGHT | Demodulator view | Start `freqMove` velocity (±1.0, or ±5.0 with Shift) |
| Space | Hovering a demodulator | Frequency dialog for the hovered demodulator |
| Space | Demodulator view, nothing hovered | Frequency dialog for the current demodulator |
| Space | Main view, nothing hovered | Center frequency dialog |
| E | — | Label dialog for the hovered demodulator, else the current demodulator |
| C | Hovering a demodulator | Center on it |
| C | Elsewhere in view | Center on the cursor frequency, snapped |

Keyboard controls are **momentary**: on key-up, `scaleMove` resets to 0 and `zoom` resets to 1.0 (with UP/DOWN key-up re-arming a mid-flight wheel zoom to 0.95/1.05). `freqMove` is not hard-reset on key-up; it stops by velocity decay — `freqMove -= freqMove * 0.2` per paint, snapping to 0 at 0.01.

Animation integrates per paint in `drawView`: mouse zoom eases toward its target, the shared visual-gain factor steps by `scaleMove * 0.02` (clamped to [0.25, 10]), and the center frequency follows `freqMove`. Because paints are frame-throttled, these rates hold regardless of input event volume.

Mouse extras: middle-drag up/down glide-zooms with distance-proportional acceleration; right-drag adjusts visual gain with right-click reset.

## Spectrum canvas interactions

Left-drag pans the center frequency; the wheel zooms about the cursor. Right-drag adjusts the shared visual-gain factor (sticky until right-click, which resets it).

The canvas tracks cumulative bandwidth change (`bwChange`) and resets the scale factor when bandwidth shifts exceed `BW_RESET_TH` (400,000 Hz), keeping the display readable across large span changes. Demodulator labels go through the shared marker model with the recording pulse: recording demodulators get the wall-clock time so their labels glow in sync with the record button.

## Scope carousel

The demodulator scope shows two sliding panels (scope plus spectrum) driven by the headless `ScopeCarousel` model: drag position integrates `dragAccel` from pointer deltas, release applies momentum with decay, and rest settles `ctr` toward its target with spring easing. Panel tilt skews by horizontal position. Visibility compares the scaled position against the unscaled target index so a settled spectrum position keeps the scope panel drawn.

## Tuner, meters, mode selector

The tuner renders frequency steppers with hover states for center, demodulator frequency, bandwidth, and PPM; Space opens the matching dialog for the hovered region. Meters are level strips with click/drag-to-set, mouse-wheel stepping, and double-click or middle-click reset to the per-meter default (waterfall speed returns to `DEFAULT_WATERFALL_LPS`, spectrum averaging to 0.5, demodulator gain to 1.0, squelch to the meter minimum, which reads as off). The squelch strip also auto-sets above the noise floor on right-click.

The mode selector lists demodulator modes with hover highlight and a recording pulse shared with the spectrum view: a two-second wall-clock cycle drives the record button fade and recording demodulator labels together. Buttons support a disabled state that dims and ignores clicks, used when recording has no path set.

Hovering any panel writes its help tip to the status strip and arms a native tooltip.

## Overlays

Modal dialogs draw after chrome and capture all panel input while open; submissions run through the deferred-action queue outside the paint:

- Frequency/label text dialogs with per-target filters and validation
- Confirm and generic prompt dialogs (Enter submits, Escape cancels)
- The device dialog: tree, property grid, start/stop/reset, nested add-device form
- About credits with tabbed scrolling content
- The rig port picker (hamlib builds)

The digital-lab consoles are the exception: modeless floating windows, one per digital demodulator, streaming decoded output with follow-tail scrolling, pause, clear, and copy. Panels ignore pointer input over console windows, and hotkeys pause only while a console has keyboard focus.

The menu strip and status strip are shell chrome drawn every frame: immediate-mode menus dispatching by id through `dispatchMenuAction`, with an open dropdown swallowing hotkeys and panel input like a light modal. Menu item help shows in the status strip on hover.

## Frame pacing

Rendering paces off the SDL main loop. `getFrameIntervalMs` maps the High/Normal/Low setting to 16/33/66ms and forces 66ms while idle with no device; each iteration pumps SDL events, runs the frame tick, renders once, then sleeps the remaining budget. Input batches into the next frame instead of driving extra frames.

```
SDL pump ──> tick ──> drain deferred ──> service dialogs ──> render ──> sleep remainder
```

## Constants

| Constant | Value | Meaning |
|----------|-------|---------|
| `DEFAULT_FFT_SIZE` | 2048 | Default spectrum FFT size |
| `DEFAULT_WATERFALL_LPS` | 30 | Default waterfall lines per second |
| `MIN_BANDWIDTH` | 500 | Minimum demodulator bandwidth in Hz |
| `CHANNELIZER_RATE_MAX` | 500000 | Maximum channelizer sample rate |

Frequency snap is stored in Hz, clamped to 1,000,000, defaulting to 1 (off); the waterfall center-on-cursor path rounds through it.

## Mouse and keyboard reference

Pointer input lands on exactly one consumer per event: modal overlay, open menu dropdown, digital console window, divider handle, or the hit-tested panel, in that order. Clicking outside a panel commits its editors and moves focus; losing hover alone never steals keys.

Global keys route through `OnGlobalKeyDown` / `OnGlobalKeyUp` / `OnGlobalTextInput`. V/R/M/Delete act on key-up against the hovered demodulator preferred over the current selection (V toggles delta-lock, R toggles recording, M toggles mute, Delete/Backspace removes; Shift+R/M apply to all in-range/active demodulators). Letter keys select demodulator modes, with D cycling DSB sidebands on repeat presses, F toggling FM/FMS, P toggling peak hold, and S toggling solo mode. Tab cycles the selection (Shift for previous, squelch-breaker first in solo mode). The nudge brackets match on text input so they follow the keyboard layout: `[`/`]` move the current demodulator by the snap step (delta-locked demodulators slide the center instead and nudges clamp into view), `{`/`}` move by half the snap. C and E are waterfall shortcuts: C centers on the hovered demodulator or the snapped cursor frequency, E opens the label dialog for the hovered demodulator or the current one. Unmatched keys re-dispatch to the panel under the cursor for its own shortcuts. The macro Ctrl+D opens the device dialog and Ctrl+B toggles bookmarks; Ctrl+O/S/A drive session open/save/save-as.
