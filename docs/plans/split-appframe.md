# Plan: Split AppFrame.cpp

See also: [RECOMMENDATIONS.md](../RECOMMENDATIONS.md) | [PLAN.md](../PLAN.md) | [Architecture Overview](../design/README.md)

## Current State

- `AppFrame.cpp` holds the entire `AppFrame` implementation in a single file
- Covers lifecycle, shell layout, factories, menus, keyboard, device management, hamlib, sessions, file picking, frame tick handlers, and accessors
- File-local helpers live in the same TU: a static bookmark-reset helper, an anonymous-namespace toggle-button block, navigation-key forwarders, and layout constexprs

## Implementation Plan

Split into 5 compilation units implementing the same class. Declarations stay in `AppFrame.h`; only definitions move, so no header changes are needed. Cross-file calls keep working because every method is declared in the shared header.

### `AppFrame.cpp` (kept)

Lifecycle, layout, factories, sessions, file picking, notifiers, and accessors:

- `AppFrame`, `~AppFrame`, `close`, `runFrame`, `requestClose`, `isCloseRequested`, `setActive`, `onWindowResized`, `sizeMoveHook`
- `buildShellLayout`, `restoreShellSplits`, `initConfigurationSettings`, `initDeviceParams`, `clearDeviceParams`
- All `make*` factory methods
- `saveSession`, `loadSession`, `filePickCallback`, `pollFilePick`, `pickOpenFile`, `pickOpenFolder`, `pickSaveFile`
- `disableSave`, `computeUserDemodBusy`, `isUserDemodBusy`, `notifyDeviceChanged`, `notifyUpdateModemProperties`
- `updateRecordButtonState`, `refreshGainUI`
- `setViewState` (both overloads), `getViewCenterFreq`, `getViewBandwidth`, `setSpectrumAvgSpeed`, `setWaterfallLinesPerSecond`, `setMainWaterfallFFTSize`, `setScopeDeviceName`
- `getWindow`, `getShell`, `getSpectrumCanvas`, `getWaterfallCanvas`, `getWaterfallDataThread`, `getBookmarkView`, `isBookmarksPanelVisible`, `getFrequencyDialogTarget`, `getFrameIntervalMs`
- File-local `makeToggleButton` and the layout constexprs stay in this TU

### `AppFrame_Menus.cpp` (create)

Menu dispatch, menu actions, and the accessors that serve menu rendering:

- `dispatchMenuAction`, `toggleBookmarks`, `getSettingsLabel`
- `getMenuDeviceInfo`, `getMenuManualSampleRate`, `getMenuSettingArgs`, `getMenuSampleRates`, `getMenuAntennaNames`
- Every `actionOnMenu*` method except `actionOnMenuRig`: About, AGC, AudioSampleRate, Close, DBOffset, Display, Dsp, FftSize, FrameRate, FreqOffset, IQSwap, Latency, LoadSave, Pacing, Recording, Reset, SampleRate, SDRDevices, SDRStartStop, SetPPM, Settings, Tips
- File-local `showBookmarkReset` moves to this TU

### `AppFrame_Handlers.cpp` (create)

Frame tick and per-frame handlers:

- `tickFrame`, `processFrame`, `updateTitle`, `trackWindowGeometry`, `handleUpdateDeviceParams`
- Every `handle*` method: CurrentModem, DeltaLockButton, DemodWaterfallSpectrum, GainMeter, ModemProperties, ModeSelector, MuteButton, PeakHold, ScopeProcessor, ScopeSpectrumProcessors, SoloButton, SpectrumWaterfall
- File-local `pollToggleButton` moves to this TU (split the anonymous-namespace block: the factory half stays in `AppFrame.cpp`)

### `AppFrame_Keyboard.cpp` (create)

Global key handling and the demod actions reachable from shortcuts:

- `OnGlobalKeyDown`, `OnGlobalKeyUp`, `OnGlobalTextInput`, `gkNudge`
- `toggleDemodRecording`, `toggleAllActiveDemodRecording`, `toggleAllDemodMuted`
- File-local `panelNavKey` and `forwardNavKey` move to this TU

### `AppFrame_Hamlib.cpp` (create)

Everything guarded by `USE_HAMLIB`, moved with its guards intact:

- `enableRig`, `disableRig`, `setRigControlPort`, `actionOnMenuRig`, `handleRigMenu`
- `getMenuRigModel`, `getMenuRigSerialRate`, `getMenuRigSerialRates`, `getMenuRigEnableWanted`

When hamlib is disabled this TU compiles to essentially nothing; the resulting empty-object linker notice is benign.

### Includes

Each new TU starts with the SPDX header and the include block currently at the top of `AppFrame.cpp` (standard library, project, platform, and hamlib sections as needed). Copy the block whole rather than trimming per TU; trimming is optional follow-up.

### Steps

1. Create the 4 new `.cpp` files with CRLF line endings and SPDX headers, each starting with the shared include block.
2. Move each method definition (not declaration) to its new TU per the tables above, preserving surrounding `#ifdef` guards.
3. Move each file-local helper with its users; split the toggle-button anonymous-namespace block between the kept and Handlers TUs.
4. Add the 4 new source files to `cubicsdr_sources` in `CMakeLists.txt` next to `src/AppFrame.cpp`.
5. Build with `python build.py` and verify per the criteria below.

## Verification Criteria

- `python build.py` succeeds; a green link proves every method is defined exactly once and every new TU is in the build.
- Application starts; menus, mode buttons, keyboard shortcuts, tick-driven visuals, device start/stop, and session save/load behave identically.
- With hamlib enabled, rig controls connect and track; with hamlib disabled, the build stays green.
- `AppFrame.cpp` is significantly reduced in size.

## Files to Create/Modify

| File | Action |
|------|--------|
| `src/AppFrame_Menus.cpp` | Create |
| `src/AppFrame_Handlers.cpp` | Create |
| `src/AppFrame_Keyboard.cpp` | Create |
| `src/AppFrame_Hamlib.cpp` | Create |
| `src/AppFrame.cpp` | Remove moved methods and helpers |
| `CMakeLists.txt` | Add new source files |
