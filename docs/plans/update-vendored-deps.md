# Plan: Use Git Submodules for Vendored Dependencies

See also: [RECOMMENDATIONS.md](../RECOMMENDATIONS.md) | [PLAN.md](../PLAN.md) | [Modem System](../design/modem-system.md) | [Signal Flow](../design/signal-flow.md)

## Current State

The `external/` directory contains full copies of several third-party libraries with no version tracking:

| Dependency | Vendored Version | Latest Upstream | Status |
|-----------|-----------------|-----------------|--------|
| lodepng | — | — | Removed; PNG decode moved to bimg |
| TinyXML | — | — | Removed; TinyXML-2 via FetchContent pinned 11.0.0 |
| RtAudio | — | — | FetchContent pinned 6.0.1; backend options mirror the previous defines |
| RS-232 | 0.21 | 0.21 | Unmaintained since 2015 |
| hamlib | — | — | Fetch-on-demand; Windows archive pinned in build.py, system packages elsewhere |

## Implementation Plan

This is a large, risky change. Recommend doing it incrementally:

### Phase 1: Update actively-maintained dependencies

1. **lodepng**: done — removed; icon PNG decoding moved to `bimg::imageParse` via a shared helper, and the vendored tree is deleted.

2. **liquid-dsp**: done — un-vendored; builds from source at tag v1.8.3 on all platforms, via the VS-bundled clang-cl on Windows.

3. **RtAudio**: done — un-vendored; `FetchContent` pins upstream 6.0.1 and the `RTAUDIO_API_*` options mirror the previous backend defines exactly (upstream defaults differ on every platform and its defines are target-private, so the mirror is load-bearing).
   - Used by `AudioThread` (`src/audio/AudioThread.cpp`) — `RtAudio` class, `openStream()`, `startStream()`, `stopStream()`, `closeStream()`, callback-based API
   - Breaking changes handled: stream calls return `RtAudioErrorType` instead of throwing `RtAudioError` (call sites check codes; warnings still print to stderr), and device IDs are opaque (start at 129, must come from `getDeviceIds()` — the old index-as-ID scheme would address no device)
   - Callback signature, `DeviceInfo` fields used, `StreamOptions`/`StreamParameters`, and backend compile guards are unchanged
   - `enumerateDevices()` iterates `getDeviceIds()`; the modem-props dropdown and startup device maps key by `DeviceInfo::ID`; session files match devices by name so old sessions load correctly

4. **hamlib**: done — removed the vendored Windows binaries; `build.py` fetches the pinned release archive on demand and CMake takes the runtime DLL from the fetched tree. Linux and macOS use system packages.
   - Used by `RigThread` (`src/rig/RigThread.h`) for CAT control
   - Upstream has no MSVC build, so Windows stays on the release archive rather than building from source

### Phase 2: Replace abandoned dependencies

5. **TinyXML → TinyXML-2**: done — un-vendored; `FetchContent` pins upstream 11.0.0, sources compile directly (upstream's own CMake breaks multi-config generators and would leak install rules into packages), and `DataTree.cpp` is migrated to the new API behind characterization tests.

   **TinyXML usage migrated** (all in `src/util/DataTree.cpp`):
   - `TiXmlDocument` — load/save XML files
   - `TiXmlNode` — traverse child nodes, switch on node types
   - `TiXmlElement` — create elements, read/write attributes
   - `TiXmlText` — create text content nodes
   - `TiXmlAttribute` — iterate element attributes
   - `TiXmlDeclaration` — XML declaration header

   **TinyXML-2 API mapping:**

   | TinyXML | TinyXML-2 |
   |---------|-----------|
   | `TiXmlDocument` | `tinyxml2::XMLDocument` |
   | `TiXmlNode` | `tinyxml2::XMLNode` |
   | `TiXmlElement` | `tinyxml2::XMLElement` |
   | `TiXmlText` | `tinyxml2::XMLText` (via `XMLElement::SetText()`) |
   | `TiXmlAttribute` | `tinyxml2::XMLAttribute` |
   | `TiXmlDeclaration` | `tinyxml2::XMLDeclaration` (or `XMLDocument` constructor) |
   | `element->SetAttribute(name, val)` | `element->SetAttribute(name, val)` (same) |
   | `element->Attribute(name)` | `element->Attribute(name)` (returns `const char*`) |
   | `node->ToText()->Value()` | `node->ToText()->Value()` (similar) |
   | `doc.LoadFile(filename)` | `doc.LoadFile(filename)` (returns `XMLError`) |
   | `doc.SaveFile(filename)` | `doc.SaveFile(filename)` (returns `XMLError`) |
   | `element->LinkEndChild(child)` | `element->InsertEndChild(child)` |

   **Files to modify:**
   - `src/util/DataTree.h` — change `#include "tinyxml.h"` to `#include <tinyxml2.h>`
   - `src/util/DataTree.cpp` — update all TinyXML calls to TinyXML-2 equivalents
   - `CMakeLists.txt` — change tinyxml include path to tinyxml2

   **Indirect consumers** (use DataTree API, no direct changes needed):
   - `src/AppConfig.cpp` — save/load application config
   - `src/BookmarkMgr.cpp` — save/load bookmarks
   - `src/demod/DemodulatorMgr.cpp` — serialize demodulator instances

6. **wglext**: done — deleted the unreferenced vendored tree.

### Phase 3: Convert to git submodules (optional)

7. For each dependency that has an active GitHub repo, convert to a git submodule:
   ```bash
   git submodule add https://github.com/lvandeve/lodepng.git external/lodepng
   ```
8. Document the pinned commit/tag for each submodule.
9. Update CI to initialize submodules: `git submodule update --init --recursive`.

### Phase 4: Evaluate removing unmaintained deps

10. **CubicVR2 Math**: done — deleted the unreferenced vendored tree.

11. **RS-232** (`external/rs232/`): Evaluate alternatives.

    **Current usage:**
    - `src/ui/imgui/PortDialogState.cpp` — uses `comEnumerate()`, `comGetNoPorts()`, `comGetPortName()`, `comGetInternalName()`, `comTerminate()` for serial port enumeration only
    - Actual serial I/O (`comOpen`/`comRead`/`comWrite`/`comClose`) may be unused or used via rig control

    **Options:**
    - Keep as-is (stable, works, minimal maintenance needed for enumeration-only usage)
    - Replace with platform-native APIs (`QueryDosDevice` on Windows, `/dev/tty*` glob on Linux/macOS)
    - Replace with `asio::serial_port` if Boost/Asio is already a dependency

## Files to Modify

| File | Action |
|------|--------|
| `external/` directory | Update/replace libraries |
| `src/util/DataTree.h` | Update tinyxml include |
| `src/util/DataTree.cpp` | Migrate TinyXML → TinyXML-2 API calls |
| `CMakeLists.txt` | Update include paths, link targets |
| `.gitmodules` | Create if using submodules |

## Rollback Strategy

Each dependency update should be done in a separate commit to enable granular rollback:

1. **Commit per dependency** — Update one library at a time (e.g., "Update lodepng to 20240326"). If a build breaks or DSP behavior changes, `git revert` that single commit without affecting other updates.
2. **Pin before updating** — Record the current vendored version in the commit message before replacing. Example: "Update RtAudio from 5.2.0 to 6.0.1" makes the diff in `git log` self-documenting.
3. **Build and smoke-test after each update** — Compile on all three platforms (or at least the primary dev platform) and run a quick manual smoke test (open a device, verify demodulation) before moving to the next dependency.
4. **TinyXML-2 migration is the highest-risk step** — The API change affects `DataTree.cpp` and `AppConfig.cpp`. Consider doing this in a feature branch with CI builds on all platforms before merging. If the migration fails, revert the branch merge.
5. **Submodule conversion (Phase 3) should be a single atomic commit** — Converting multiple libraries to submodules in separate commits creates confusing history. Do it all at once after all updates are stable.

## Verification Criteria

- Each dependency update compiles cleanly on all three platforms.
- lodepng: PNG save/load round-trip produces identical output.
- liquid-dsp: Demodulation of a known signal produces expected output (manual smoke test).
- RtAudio: Audio output works on at least one device.
- TinyXML-2: Config and bookmark files load and save correctly; round-trip produces identical XML.
- CubicVR2→glm: All OpenGL rendering (spectrum, waterfall, scope, meters) displays correctly.
- No new compiler warnings from updated dependencies.
