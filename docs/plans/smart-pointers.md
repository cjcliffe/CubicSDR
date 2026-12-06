# Plan: Replace Raw new/delete with Smart Pointers

See also: [RECOMMENDATIONS.md](../RECOMMENDATIONS.md) | [PLAN.md](../PLAN.md) | [Threading Model](../design/threading.md)

## Current State

The original survey predates the SDL port; every target it named is gone. A fresh survey of the current tree finds two groups: several genuine leaks and ownership bugs worth fixing first, and a larger set of correctly paired raw pointers that are conversion candidates.

Confirmed leaks and ownership bugs:

- `CubicSDR::addRemote()` and `CubicSDR::reEnumerateDevices()` overwrite `t_SDREnum` without joining or deleting the previous thread object, and nothing ever deletes it. The enumerator pass is one-shot, so a re-scan while a scan runs also launches a second pass over shared state.
- `SDREnumerator::reset()` clears the device map without deleting the `SDRDeviceInfo` values, leaking the whole device list on every re-enumeration. (`removeRemote()` in the same file deletes correctly.)
- `DemodulatorThread::run()` deletes the previous modem only when switching; the final modem is never freed.
- `AudioSinkFileThread` closes its audio file handler in the destructor but never deletes it, leaking one handler per recording.
- `DemodulatorInstance` exchanges and deletes its label strings on update, but the destructor never frees the final values.
- `AppFrame` joins its FFT thread on teardown but never deletes the thread or visual-data-thread objects.
- `AppConfig` has no destructor, so per-device configs accumulate for the life of the app. `CubicSDR` likewise never deletes `sdrEnum`.

Correctly paired today (join/delete/null across teardown paths, map cleanups, and parent-owned nodes), but verbose enough to benefit from smart pointers:

- `CubicSDR` worker threads and their thread objects
- `DemodulatorInstance` workers, audio threads, and the recording sink
- `DemodulatorPreThread` worker and thread
- `AudioThread` device controllers
- `AppFrame` shell and canvases (via `ShellCanvas` panel ownership)
- `ColorThemeMgr` theme map, owned modem kits, bookmark/data-tree nodes

Deliberately out of scope: TinyXML nodes (ownership transfers to the parent through `LinkEndChild`), already-smart-pointer types (`DemodulatorInstancePtr`, bookmark entry pointers, file-pick state), and documented non-owning observers such as `lastHandledDemod`.

One rule governs the whole conversion: destroying a joinable `std::thread` terminates the process, so a thread object behind a `unique_ptr` must always be joined before the pointer is reset or destroyed. Blindly wrapping the thread members would turn leaks into crashes.

## Implementation Plan

### Phase 1: Fix the enumerator lifecycle (Done)

In `CubicSDR`, join and release any live enumeration before starting a new one in `addRemote()` and `reEnumerateDevices()`, and delete `sdrEnum` plus the final thread object during teardown. Convert both members to `unique_ptr` once the join-before-replace ordering is in place. In `SDREnumerator::reset()`, delete the device values before clearing the map, matching `removeRemote()`.

### Phase 2: Plug the small deterministic leaks (Done)

- Free the final modem at the end of `DemodulatorThread::run()`.
- Delete the file handler in the `AudioSinkFileThread` destructor (or hold it in a `unique_ptr`).
- Free the final label strings in the `DemodulatorInstance` destructor.
- Delete the FFT thread and visual-data thread in the `AppFrame` destructor.
- Give `AppConfig` a destructor that frees its device configs.

### Phase 3: Convert paired worker ownership to unique_ptr (Done)

With lifecycles proven correct, convert the worker/thread members in `CubicSDR` and `DemodulatorPreThread`, the device-controller map in `AudioThread`, and the theme map in `ColorThemeMgr`. Each conversion keeps the existing join call and drops the manual `delete` and null assignment. Convert one owner per commit so a lifecycle regression bisects cleanly.

`DemodulatorInstance` stays raw deliberately: its destructor frees workers only after a bounded termination wait, and on timeout the members intentionally leak while their threads run on. Smart-pointer members would destroy joinable thread objects on that path and terminate the process, so converting adds risk for no lifetime improvement. Its modem and kit members stay raw as well; they are observers of objects owned across the thread boundary.

### Phase 4: Convert UI ownership (Done)

Convert the `AppFrame` shell member and the `ShellCanvas` panel map. Panels are created in the `make*` helpers, attached to the shell, and freed by `ShellCanvas` destruction; unique ownership expresses that chain directly.

## Verification Criteria

- No `new std::thread` result is overwritten or dropped without a preceding join; every replaced thread pointer is joined first.
- A startup/shutdown cycle, a device stop/start round-trip, a re-enumeration, a recording start/stop round-trip, and demodulator create/delete each show no new leaks under LeakSanitizer (Linux CI build or a local ASan build).
- The application starts, streams, and closes cleanly with no thread-related crash on any exercised path.
- No manual `delete` remains for converted owners; remaining deletes are limited to third-party-owned nodes and documented observers.

## Rollback Strategy

If a conversion crashes (typically a join-ordering mistake surfacing as `std::terminate`):

1. `git revert` the single-owner commit.
2. The pre-conversion join/delete code is functional — the revert is safe.
3. Re-land with the join moved ahead of the reset point.

## Files to Modify

| File | Action |
|------|--------|
| `src/CubicSDR.h`, `src/CubicSDR.cpp` | Enumerator lifecycle fix; worker thread conversion |
| `src/sdr/SDREnumerator.cpp` | Free device values in `reset()` |
| `src/demod/DemodulatorThread.cpp` | Free the final modem |
| `src/audio/AudioSinkFileThread.cpp` | Free the file handler |
| `src/demod/DemodulatorInstance.cpp` | Free final labels (workers stay raw; see Phase 3) |
| `src/demod/DemodulatorPreThread.cpp` | Worker conversion |
| `src/audio/AudioThread.cpp` | Controller-map conversion |
| `src/visual/ColorTheme.cpp` | Theme-map conversion |
| `src/AppFrame.cpp` | Free FFT objects; shell conversion |
| `src/ui/imgui/ShellCanvas.cpp` | Panel-map conversion |
| `src/AppConfig.cpp` | Add destructor freeing device configs |
