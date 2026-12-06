# Plan: Split AppFrame.cpp

See also: [RECOMMENDATIONS.md](../RECOMMENDATIONS.md) | [PLAN.md](../PLAN.md) | [Architecture Overview](../design/README.md)

## Current State

- `AppFrame.cpp`: thousands of lines in a single file
- `AppFrame.h`: several hundred lines
- Handles menus, keyboard, device management, UI layout, hamlib, sessions, file picking, frame tick handlers, and accessors

## Implementation Plan

Split into 5 compilation units (same class, multiple `.cpp` files — no header changes needed):

| New File | Content |
|----------|---------|
| `AppFrame.cpp` (kept) | Constructor, destructor, init*, make* factory methods, file-pick launchers, session management, shell layout, accessors, utilities |
| `AppFrame_Menus.cpp` | `dispatchMenuAction`, all `actionOnMenu*` methods, `getSettingsLabel`, `toggleBookmarks` |
| `AppFrame_Handlers.cpp` | `tickFrame`, `processFrame`, all `handle*` methods, `handleUpdateDeviceParams`, `updateTitle`, `trackWindowGeometry` |
| `AppFrame_Keyboard.cpp` | `OnGlobalKeyDown`, `OnGlobalKeyUp`, `OnGlobalTextInput`, `gkNudge`, `toggleDemodRecording`, `toggleAllActiveDemodRecording`, `toggleAllDemodMuted` |
| `AppFrame_Hamlib.cpp` | All `#ifdef USE_HAMLIB` methods: `enableRig`, `disableRig`, `setRigControlPort`, `actionOnMenuRig`, `handleRigMenu`, rig menu accessors |

### Steps

1. Create the 4 new `.cpp` files, each including `AppFrame.h`.
2. Move the method implementations (not declarations) to the new files.
3. Update `CMakeLists.txt` to add the new source files to `cubicsdr_sources`.
4. Build and verify no regressions.
5. This is a low-risk change — the header stays the same, only the implementation is split across compilation units.

## Verification Criteria

- `python build.py` succeeds with the 4 new `.cpp` files in the source list.
- Application starts and all menu items, keyboard shortcuts, tick handlers, and hamlib functions work identically.
- No linker errors (each method appears in exactly one `.cpp` file).
- `AppFrame.cpp` is significantly reduced in size.

## Files to Create/Modify

| File | Action |
|------|--------|
| `src/AppFrame_Menus.cpp` | Create |
| `src/AppFrame_Handlers.cpp` | Create |
| `src/AppFrame_Keyboard.cpp` | Create |
| `src/AppFrame_Hamlib.cpp` | Create |
| `src/AppFrame.cpp` | Remove moved methods |
| `CMakeLists.txt` | Add new source files |
