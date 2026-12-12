# SDR Device Layer

This document describes CubicSDR's SDR hardware abstraction layer, device discovery, device information model, and manual device support.

## Overview

CubicSDR uses SoapySDR as its hardware abstraction layer. The device layer handles:

- **Device discovery:** Enumerating local and remote SDR hardware
- **Device information:** Querying capabilities (sample rates, gains, antennas)
- **Manual devices:** Adding devices not auto-discovered
- **Device configuration:** Per-device settings persistence

```
SDREnumerator (background thread)
    |
    +-- SoapySDR::Device::enumerate()
    |
    v
SDRDeviceInfo (per-device capabilities)
    |
    v
Device overlay (UI selection)
    |
    v
SDRThread (active device usage)
```

## SDREnumerator (`src/sdr/SDREnumerator.h`)

Background `IOThread` that discovers available SDR devices. Results are cached in a static map.

### Enumeration Flow

The static `enumerate_devices(remoteAddr, noInit)` method performs the actual work. When `noInit` is `true`, it returns cached results from `devs[remoteAddr]` (or `nullptr` if empty) without re-initializing SoapySDR — used by the UI to retrieve already-enumerated devices. When `noInit` is `false` (default), it performs full initialization and enumeration if the cache is empty.

The `run()` method drives enumeration in two phases: local then remote. Manual devices are enumerated within each phase, not separately.

1. **SoapySDR initialization** (once, in `enumerate_devices()`):
   - Load SoapySDR modules (system, bundled, or user-specified path)
   - Discover available factory functions (driver names)
   - Detect if `remote` factory is available

2. **Local enumeration** (`enumerate_devices("")`):
   - Call `SoapySDR::Device::enumerate()` with no arguments
   - Append manual device results to the same results vector (see step 4)
   - For each result, create `SDRDeviceInfo` and populate driver/name
   - Attempt `SoapySDR::Device::make()` to query hardware info
   - Apply saved device settings from `DeviceConfig`
   - Store all devices (local + manual) in `devs[""]` (empty string = local)

3. **Remote enumeration** (`enumerate_devices(remoteAddr)` for each remote):
   - Call `SoapySDR::Device::enumerate()` with `driver=remote,remote={addr}`
   - Append manual device results to the same results vector (see step 4)
   - Same device creation and info querying as local
   - Store all devices (remote + manual) in `devs[remoteAddr]`

4. **Manual device enumeration** (inside each `enumerate_devices()` call):
   - For each entry in `manuals` list
   - Call `SoapySDR::Device::enumerate()` with `driver={factory},{params}`
   - If enumeration fails, create device entry marked as unavailable with label "Not Found ({factory})"
   - Results are appended to the current enumeration's results vector, so manual devices appear in both `devs[""]` and `devs[remoteAddr]`

### Static State

| Map/Vector | Type | Purpose |
|------------|------|---------|
| `devs` | `map<string, vector<SDRDeviceInfo*>>` | Devices keyed by remote address ("" = local) |
| `factories` | `vector<string>` | Available SoapySDR driver names |
| `modules` | `vector<string>` | Loaded SoapySDR module paths |
| `remotes` | `vector<string>` | Configured remote server addresses |
| `manuals` | `vector<SDRManualDef>` | Manual device definitions |
| `soapy_initialized` | `bool` | Whether SoapySDR modules have been loaded |
| `has_remote` | `bool` | Whether the `remote` driver factory is available |

The `reset()` method clears `soapy_initialized`, `factories`, `modules`, and `devs` (unmaking each device's SoapySDR pointer first), but does **not** clear `remotes` or `manuals` — these persist across re-enumerations.

### Notification

`SDREnumerator` sends notifications to the UI via the AppServices `sdrEnumThreadNotify()` seam method:

| State | Meaning |
|-------|---------|
| `SDR_ENUM_MESSAGE` | Status message (displayed in UI) |
| `SDR_ENUM_DEVICES_READY` | Enumeration complete, devices available |
| `SDR_ENUM_FAILED` | No modules available (factory list contains exactly one factory named `null` — SoapySDR's null device factory). Sent during `enumerate_devices()` initialization, not after — enumeration continues and `SDR_ENUM_DEVICES_READY` is still sent at the end of `run()` |
| `SDR_ENUM_TERMINATED` | Thread terminated (defined but not currently sent) |

## SDRDeviceInfo (`src/sdr/SDRDeviceInfo.h`)

Represents a discovered or manually defined SDR device.

### Identity

| Property | Type | Description |
|----------|------|-------------|
| `name` | `string` | Display name (from SoapySDR `label` or `device` field); set during enumeration |
| `serial` | `string` | Device serial number (setter exists but is never called) |
| `driver` | `string` | SoapySDR driver name; set during enumeration |
| `hardware` | `string` | Hardware revision (set during enumeration, populated from `getHardwareInfo()`) |
| `tuner` | `string` | Tuner chip type (setter exists but is never called) |
| `manufacturer` | `string` | Device manufacturer (setter exists but is never called) |
| `product` | `string` | Product name (setter exists but is never called) |

### Device ID

`getDeviceId()` returns the device's display name (`getName()`).

### State

| Property | Type | Description |
|----------|------|-------------|
| `available` | `bool` | Device was successfully queried |
| `active` | `atomic_bool` | Device is currently in use |
| `remote` | `bool` | Device is on a remote server |
| `manual` | `bool` | Device was manually defined |
| `manual_params` | `string` | Raw parameter string from `SDRManualDef` (used to match devices during manual removal) |
| `timestamps` | `bool` | Device supports timestamped streaming (setter exists but is never called) |

### Hardware Queries

| Method | Returns | Description |
|--------|---------|-------------|
| `getIndex()` | `int` | Device enumeration index |
| `getSampleRates(direction, channel)` | `vector<long>` | Available sample rates |
| `getSampleRateNear(direction, channel, rate)` | `long` | Nearest supported sample rate |
| `getAntennaNames(direction, channel)` | `vector<string>` | Available antenna ports |
| `getAntennaName(direction, channel)` | `string` | Currently selected antenna |
| `getGains(direction, channel)` | `SDRRangeMap` | Per-stage gain ranges |
| `getCurrentGain(direction, channel, name)` | `double` | Current gain value |
| `hasCORR(direction, channel)` | `bool` | Supports DC offset correction (deprecated) |

### Device and Stream Arguments

| Method | Returns | Description |
|--------|---------|-------------|
| `getDeviceArgs()` | `SoapySDR::Kwargs` | Device identification arguments |
| `setDeviceArgs(kwargs)` | `void` | Set device identification arguments |
| `getStreamArgs()` | `SoapySDR::Kwargs` | Stream configuration arguments |
| `setStreamArgs(kwargs)` | `void` | Set stream configuration arguments |

### SoapySDR Integration

`SDRDeviceInfo` holds a `SoapySDR::Device*` pointer for direct hardware access:
- `getSoapyDevice()` lazily creates the device via `SoapySDR::Device::make()` on first call, caching the pointer
- `setSoapyDevice()` replaces or clears the pointer (unmaking any existing device first)
- Used to query capabilities (sample rates, gains, antennas)
- Released via `SoapySDR::Device::unmake()` in the destructor

## Device Arguments

SoapySDR devices are configured via key-value argument strings:

| Argument | Purpose |
|----------|---------|
| `driver` | SoapySDR driver module name |
| `device` | Device identifier |
| `serial` | Device serial number (not referenced as an argument key in this codebase) |
| `remote` | Remote server address |
| `label` | Human-readable device label |

**Stream arguments** (stored in `streamArgs`):
`SDRThread` carries a `SoapySDR::Kwargs streamArgs` member that stores and applies driver-specific stream configuration (the set of possible arguments is declared by the device's `getStreamArgsInfo()`, not by `SDRThread`). When a device is started in the UI, the overlay start action queries `getStreamArgsInfo(SOAPY_SDR_RX, 0)`, populates the `streamArgs` map from the edited property values, persists them via `DeviceConfig::setStreamOpts()`, and pushes them through `CubicSDR::setStreamArgs()` into `SDRThread::setStreamArgs()`. `SDRThread` itself does not add keys; it applies the selections received from the dialog.

**Device settings** (stored in `DeviceConfig::settings`):
- Driver-specific settings (e.g., `bias_tee` for RTL-SDR)
- Applied during device enumeration and on device open

## Manual Device Definition

`SDRManualDef` allows users to add devices not auto-discovered:

```cpp
struct SDRManualDef {
    std::string factory;  // SoapySDR driver name
    std::string params;   // Comma-separated key=value pairs
};
```

**Example:**
- Factory: `rtlsdr`
- Params: `driver=rtlsdr,bias_tee=1`

Manual devices are:
1. Stored in `AppConfig` under `manual_devices`
2. Loaded into `SDREnumerator::manuals` at startup
3. Enumerated alongside local devices
4. If not found, shown as unavailable with "Not Found" label

## Device Selection UI

The device overlay (`drawDeviceOverlay`) provides:

- List of all discovered devices (local, remote, manual)
- Device properties display (general settings, stream settings, antenna, sample rate)
- Manual device add/remove
- Remote device add (via `CubicSDR::addRemote`); no UI exists to remove a remote device — `removeRemote` is declared but never invoked
- Device activation (triggers `SDRThread` creation)
- Reset Properties restores the selected device's factory defaults
- Start doubles as Stop while the selected device is active, and leaves the dialog open with Starting/Stopping progress on the status line
- ESC closes the dialog; double-clicking a device starts it and closes, or just closes when it is already active
- The startup-shown dialog dismisses on Start; manual re-opens stay open
- Ctrl+D opens the dialog from the main window
- The dialog is modal: the app behind stays visible but takes no input until it closes
- The active device, else the last started one, is pre-selected on open

While modules load, the device tree holds a static "Initializing" placeholder
and only the status line narrates per-module progress, so the tree doesn't
rebuild (and flicker) on every update. Selecting a device repaints the
selection before probing it — `SoapySDR::Device::make` plus the setting queries
block the UI thread — with busy feedback until the properties fill in. The
form gives the device list its minimum width and all extra width to the
property grid, with a minimum dialog width so parameter labels keep room.

Reset defers past click completion via the device timer, then mirrors the
per-field edit path so active devices apply the defaults live; the reset
sample rate is the concrete nearest-to-default rate, since an unset rate
would fall back to the live one. Renaming a device updates its tree row and,
when active, the window title, which uses the custom name. The last started
device id persists in config (`window/last_device`) so the dialog
pre-selects it across restarts.

Starting a device keeps a manually opened dialog open: the status line shows Starting or
Stopping while the blocking call runs, then the button label and status
settle once the stream thread reports active, reconciled on the device
timer. Repeat clicks inside the system double-click window act once, so a
double-click on the button can't start-then-stop. ESC is caught on a
character hook, except while editing a property-grid field, where it still
cancels the edit.

Device start forwards the new sample rate and antenna selection to the SDR
thread object before the thread launches, so hardware setup uses the new
device's values; an empty antenna name keeps the driver default.

## Device Configuration

Per-device settings are persisted in `DeviceConfig` (see [Configuration System](configuration-system.md)):

- Sample rate, frequency offset, PPM correction
- AGC mode, antenna selection
- Per-gain-stage values
- Stream options
- Driver-specific settings
- Rig IF frequencies

## Module Loading

SoapySDR module loading is a mutually exclusive branch, not a sequential chain:

1. **User-specified path** (`-m` command line option): if a module path is set, load modules only from that path via `SoapySDR::listModules()`/`loadModule()`. Bundled and system modules are skipped entirely.
2. **Bundled + system** (no `-m` path, `BUNDLE_SOAPY_MODS` defined):
   - If `BUNDLED_MODS_ONLY` is defined, load only bundled modules from the `modules/` subdirectory next to the executable
   - Otherwise both bundled and system modules are **always** loaded; the `getUseLocalMod()` runtime preference only controls the order. With the default (`getUseLocalMod() == true`) system modules load first, then bundled. With `-b` (`getUseLocalMod() == false`) bundled modules load first, then system.
3. **System modules only** (no `-m` path, `BUNDLE_SOAPY_MODS` not defined): default `SoapySDR::loadModules()`.

Module discovery is controlled by `SoapySDR::listModules()` and `SoapySDR::loadModule()`.
