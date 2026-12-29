# Modem System

This document describes CubicSDR's modem plugin architecture, registration mechanism, and available modem types.

## Architecture Overview

CubicSDR uses a **static factory registration** pattern for modems. All modems are compiled in and registered at startup — there is no dynamic plugin discovery.

```
ModemBase (empty base)
  |
  +-- Modem (abstract, factory methods + pure virtual interface)
        |
        +-- ModemAnalog (analog base, float audio output)
        |     +-- ModemFM, ModemNBFM, ModemAM, ModemCW
        |     +-- ModemLSB, ModemUSB, ModemDSB
        |     +-- ModemFT8 (soundcard category)
        |     +-- ModemWSPR (soundcard category)
        |     +-- ModemJT65 (soundcard category)
        |     +-- ModemJT9 (soundcard category)
        |     +-- ModemJTTY (soundcard category)
        |     +-- ModemRTTY (soundcard category)
        |
        +-- ModemDigital (digital base, symbol output)
        |     +-- ModemAPSK, ModemASK, ModemBPSK, ModemDPSK
        |     +-- ModemFSK, ModemGMSK, ModemOOK, ModemPSK
        |     +-- ModemQAM, ModemQPSK, ModemSQAM, ModemST
        |
        +-- ModemFMStereo (direct Modem subclass, analog but not ModemAnalog)
        +-- ModemIQ (direct Modem subclass, analog but not ModemAnalog)
```

## Registration

### Factory Pattern

**File:** `src/modules/modem/Modem.h`

```cpp
typedef ModemBase *(*ModemFactoryFn)();
typedef std::map<std::string, ModemFactoryFn> ModemFactoryList;
typedef std::map<std::string, int> DefaultRatesList;

class Modem {
    static ModemFactoryList modemFactories;
    static DefaultRatesList modemDefaultRates;
    
    static void addModemFactory(ModemFactoryFn fn, std::string name, int defaultRate);
    static Modem *makeModem(std::string name);
    static ModemFactoryList getFactories();
};
```

Each concrete modem provides a static factory method:
```cpp
static ModemBase *factory() { return new ModemFM; }
```

### Registration Site

**File:** `src/CubicSDR.cpp` (in `CubicSDR::OnInit()`)

All modems are registered at startup:
```cpp
Modem::addModemFactory(ModemFM::factory, "FM", 200000);
Modem::addModemFactory(ModemNBFM::factory, "NBFM", 12500);
Modem::addModemFactory(ModemFMStereo::factory, "FMS", 200000);
// ... etc
```

Digital modems are conditionally compiled with `ENABLE_DIGITAL_LAB` (the CMake option, defaulting to OFF). Factory registration uses `#ifdef ENABLE_DIGITAL_LAB` (`CubicSDR.cpp`), while `ModemDigital.h` and `ModemDigital.cpp` use `#if ENABLE_DIGITAL_LAB` for member and method guards.

## Modem Interface

### Core Virtual Methods

**File:** `src/modules/modem/Modem.h`

| Method | Purpose |
|--------|---------|
| `getType()` | Returns `"analog"` or `"digital"` |
| `getName()` | Returns modem name (e.g., `"FM"`, `"PSK"`) |
| `checkSampleRate(long long, int)` | Returns the modem's desired bandwidth; `DemodulatorWorkerThread` uses this to compute the IQ resample ratio so the modem receives pre-resampled IQ at its requested rate |
| `getDefaultSampleRate()` | Returns modem-specific default rate (base returns 200000) |
| `buildKit(long long sampleRate, int audioSampleRate)` | Creates per-session state (ModemKit) |
| `disposeKit(ModemKit *kit)` | Destroys a kit |
| `demodulate(ModemKit *kit, ModemIQData *input, AudioThreadInput *audioOut)` | Core DSP method |
| `getSettings()` | Returns configurable parameters as `ModemArgInfoList` |
| `writeSetting(string, string)` / `readSetting(string)` | Get/set individual parameters |
| `writeSettings(ModemSettings)` / `readSettings()` | Batch get/set parameters |

### Non-Virtual Public Methods

| Method | Purpose |
|--------|---------|
| `shouldRebuildKit()` / `rebuildKit()` / `clearRebuildKit()` | Kit refresh lifecycle; `writeSetting()` calls `rebuildKit()` when a changed parameter requires recreating the kit (used by ModemCW, ModemFMStereo, ModemFSK, ModemGMSK). `DemodulatorPreThread` detects the flag and sends `DEMOD_WORKER_THREAD_CMD_BUILD_FILTERS` to the worker thread |

### Static Methods

| Method | Purpose |
|--------|---------|
| `addModemFactory(ModemFactoryFn, string, int)` | Registers a modem factory with name and default rate |
| `makeModem(string)` | Creates a modem by registered name |
| `getFactories()` | Returns the factory map |
| `getModemDefaultSampleRate(string)` | Looks up default rate by registered name |

### ModemKit Hierarchy

| Class | File | Contents |
|-------|------|----------|
| `ModemKit` | `Modem.h` | Base: `sampleRate`, `audioSampleRate` |
| `ModemKitAnalog` | `ModemAnalog.h` | `msresamp_rrrf audioResampler`, `audioResampleRatio` |
| `ModemKitCW` | `ModemCW.h` | Extends `ModemKitAnalog` with `msresamp_cccf mInputResampler` |
| `ModemKitFMStereo` | `ModemFMStereo.h` | Extends `ModemKit` directly; `audioResampler`, `stereoResampler`, `firStereoLeft/Right`, `iirStereoPilot`, `firStereoR2C`/`firStereoC2R` (hilbert transforms), `iirDemphL`/`iirDemphR` (de-emphasis), `demph` mode, `nco_crcf stereoPilot`, `stereoRefPhase` (reference calibration), `monoDelay` (path alignment), `blender` (pilot-gated blend) |
| `ModemKitDigital` | `ModemDigital.h` | Empty base; each digital modem defines its own subclass (e.g., `ModemKitFSK`, `ModemKitGMSK`) with liquid-dsp objects |

### ModemDigital Interface

`ModemDigital` adds these virtual methods beyond the `Modem` interface (defined in `ModemDigital.h`):

| Method | Purpose |
|--------|---------|
| `digitalStart(ModemKitDigital*, modemcf, ModemIQData*)` | Called before demodulation; resizes `demodOutputDataDigital` to match input |
| `digitalFinish(ModemKitDigital*, modemcf)` | Called after demodulation; flushes `outStream` to `ModemDigitalOutput` (when `ENABLE_DIGITAL_LAB` is defined) |
| `setDemodulatorLock(bool)` / `getDemodulatorLock()` | Set/get the demodulator lock state (atomic bool); `getDemodulatorLock()` returns `int` |
| `updateDemodulatorLock(modemcf, float)` | Updates lock state based on EVM threshold from liquid-dsp modem |

## Data Processing

### Demodulation Pipeline

```
DemodulatorPreThread
    | (attaches Modem* and ModemKit* to each IQ packet)
    v
DemodulatorThread
    | calls: cModem->demodulate(cModemKit, &modemData, ati.get())
    v
AudioThreadInput (filled for analog; empty data buffer for digital)
```

Squelch is computed within `DemodulatorThread`, with one exception: FM, FMS, and NBFM supply a discriminator noise metric for noise-operated squelch; the decision, hysteresis, and fades stay in the thread. Signal level is computed per buffer from input IQ with asymmetric attack/decay smoothing for the meter; the squelch decision runs a hysteresis, open-delay, and hang-time state machine (`SquelchState.h`) on the per-block level, and muting applies a short raised-cosine fade (`SquelchFade`) instead of dropping buffers. The squelch state is attached to the audio buffer via `ati->is_squelch_active`.

### Analog Modems

- Fill `audioOut->data` with demodulated float audio (mono or stereo)
- `ModemAnalog` base provides `initOutputBuffers()` and `buildAudioOutput()`
- Audio resampling from demod rate to audio rate via `msresamp_rrrf`
- Resample ratios are clamped to a bounded halfband stage budget (`ResampleGuard.h`); bandwidths that would exceed it are raised, and a failed resampler build mutes output instead of crashing
- Output leveling (`buildAudioOutput` with autoGain) runs a peak-follower AGC with fast attack and slow release and a bounded gain ceiling (AM, DSB, LSB, USB; FM/NBFM bypass it, CW runs the same follower on a tone-detector level)
- Only ModemFMStereo and ModemIQ produce stereo output (`channels = 2`); all others are mono
- DSP approaches vary significantly: FM uses `freqdem_demodulate_block`, AM uses manual envelope detection (`sqrt(I*I+Q*Q)` + DC blocker, not `ampmodem`), DSB uses `ampmodem`, SSB uses NCO frequency shift + IIR lowpass + Hilbert transform, CW uses complex input resampling + NCO + Hilbert, FM Stereo has a full PLL-based MPX stereo decoder
- FT8 reuses the USB SSB chain for audio while a slot engine decodes messages from pre-gain channel audio on a worker thread
- WSPR reuses the USB SSB chain for audio while a worker thread Fano-decodes slots from a shifted and decimated feed
- JT65 and JT9 reuse the USB SSB chain for audio while a slot engine decodes minute-long slots from pre-gain channel audio on a worker thread
- JTTY reuses the USB SSB chain for audio while a worker thread feeds a streaming receive context that assembles messages across feed boundaries
- RTTY resamples narrow channel IQ to a fixed engine rate, shifts the pair onto fixed tones with NCO plus Hilbert, and decodes streaming Baudot from pre-gain audio

### FM Stereo Decoder

`ModemFMStereo::demodulate()` runs a PLL-based MPX stereo decoder:

- `freqdem_demodulate_block` recovers the composite MPX signal
- The mono path resamples MPX straight to audio rate through a delay line matching the stereo path latency
- The stereo path isolates the 19 kHz pilot (complex bandpass), locks an NCO PLL to it, mixes the analytic MPX down by twice the NCO frequency, and takes the real baseband as the L-R difference
- The PLL locks at a calibrated offset measured from the pilot filter phase at kit build, so the regenerated 38 kHz reference decodes +S; the matrix is L = M + S, R = M - S
- A pilot-gated blender fades the difference toward mono when the pilot is weak or absent
- De-emphasis (first-order lowpass, bilinear design, 75us default) applies per channel after matrixing, followed by identical lowpass channel filters
- Mono/stereo path balance is unity by construction with a shared output trim; the liquid-free helpers (`StereoDsp.h`) carry doctest coverage

### Digital Modems

- Fill `demodOutputDataDigital` with symbol indices (except FSK and GMSK, which stream decoded symbols directly to the Digital Lab `outStream` instead; the buffer contents are not consumed downstream)
- Produce no audio directly
- `DemodulatorThread` forwards IQ data to visualization instead

## Modem Selection

1. User selects demod type via UI
2. `DemodulatorInstance::setDemodulatorType(string)` called
3. `DemodulatorPreThread` detects `demodTypeChanged`, sends `DEMOD_WORKER_THREAD_CMD_MAKE_DEMOD` to worker
4. `DemodulatorWorkerThread` calls `Modem::makeModem(type)` and `modem->buildKit()`
5. New Modem* and ModemKit* are bundled with IQ packets for DemodulatorThread

Runtime modem switching: PreThread nulls out modem/kit immediately (packets dropped until worker finishes), then adopts new modem/kit when worker responds.

Re-clicking the active type in the demod selector resets it: the saved per-type settings and bandwidth are dropped and the modem rebuilds with defaults.

## Modem Settings

Most modems expose no configurable parameters. The following override `getSettings()`:

**Analog:** ModemCW (offset, sideband, auto gain, gain), ModemFMStereo (de-emphasis time constant, 75us default), ModemFT8 (decode toggle, FT8/FT4 mode), ModemWSPR (decode toggle), ModemJT65 (decode toggle, submode), ModemJT9 (decode toggle), ModemJTTY (decode toggle), ModemRTTY (decode toggle, baud, shift, mark tone, reverse, unshift-on-space).

**Digital:** ModemAPSK, ModemASK, ModemDPSK, ModemPSK, ModemQAM, ModemSQAM (constellation size); ModemFSK (bits/symbol, symbols/second, bandwidth); ModemGMSK (filter delay, samples/symbol, excess bandwidth).

Settings that change the liquid-dsp constellation size take effect in place via `updateDemodulatorCons()` without rebuilding the kit. Settings that change signal processing parameters (ModemFMStereo de-emphasis, ModemFSK/GMSK symbol parameters) call `rebuildKit()` to recreate the kit with new filter state. ModemCW offset and sideband take effect in place.

## Available Modems

### Analog

| Name | Class | File | Default Rate |
|------|-------|------|-------------|
| FM | `ModemFM` | `src/modules/modem/analog/ModemFM.cpp` | 200000 |
| NBFM | `ModemNBFM` | `src/modules/modem/analog/ModemNBFM.cpp` | 12500 |
| FM Stereo | `ModemFMStereo` | `src/modules/modem/analog/ModemFMStereo.cpp` | 200000 |
| AM | `ModemAM` | `src/modules/modem/analog/ModemAM.cpp` | 6000 |
| CW | `ModemCW` | `src/modules/modem/analog/ModemCW.cpp` | 500 |
| FT8 | `ModemFT8` | `src/modules/modem/soundcard/ModemFT8.cpp` | 12000 |
| WSPR | `ModemWSPR` | `src/modules/modem/soundcard/ModemWSPR.cpp` | 6000 |
| JT65 | `ModemJT65` | `src/modules/modem/soundcard/ModemJT65.cpp` | 12000 |
| JT9 | `ModemJT9` | `src/modules/modem/soundcard/ModemJT9.cpp` | 12000 |
| JTTY | `ModemJTTY` | `src/modules/modem/soundcard/ModemJTTY.cpp` | 12000 |
| RTTY | `ModemRTTY` | `src/modules/modem/soundcard/ModemRTTY.cpp` | 1200 |
| LSB | `ModemLSB` | `src/modules/modem/analog/ModemLSB.cpp` | 5400 |
| USB | `ModemUSB` | `src/modules/modem/analog/ModemUSB.cpp` | 5400 |
| DSB | `ModemDSB` | `src/modules/modem/analog/ModemDSB.cpp` | 5400 |
| I/Q | `ModemIQ` | `src/modules/modem/analog/ModemIQ.cpp` | 48000 |

Note: `ModemFMStereo` and `ModemIQ` inherit directly from `Modem`, not from `ModemAnalog`. They are listed here because they produce analog audio output, but they do not use `ModemAnalog`'s resampling infrastructure. Both return `"analog"` from `getType()`, which is how `DemodulatorThread` dispatches them as analog modems despite the non-standard inheritance. `ModemFMStereo` registers under the factory key `"FMS"` (and `getName()` returns `"FMS"`); the mode selector button displays this key directly (the label `"FM Stereo"` appears only in the modem's setting descriptions, e.g. the de-emphasis option).

### Digital (12, conditional on `ENABLE_DIGITAL_LAB`)

| Name | Class | File | Default Rate |
|------|-------|------|-------------|
| APSK | `ModemAPSK` | `src/modules/modem/digital/ModemAPSK.cpp` | 200000 |
| ASK | `ModemASK` | `src/modules/modem/digital/ModemASK.cpp` | 200000 |
| BPSK | `ModemBPSK` | `src/modules/modem/digital/ModemBPSK.cpp` | 200000 |
| DPSK | `ModemDPSK` | `src/modules/modem/digital/ModemDPSK.cpp` | 200000 |
| FSK | `ModemFSK` | `src/modules/modem/digital/ModemFSK.cpp` | 19200 |
| GMSK | `ModemGMSK` | `src/modules/modem/digital/ModemGMSK.cpp` | 19200 |
| OOK | `ModemOOK` | `src/modules/modem/digital/ModemOOK.cpp` | 200000 |
| PSK | `ModemPSK` | `src/modules/modem/digital/ModemPSK.cpp` | 200000 |
| QAM | `ModemQAM` | `src/modules/modem/digital/ModemQAM.cpp` | 200000 |
| QPSK | `ModemQPSK` | `src/modules/modem/digital/ModemQPSK.cpp` | 200000 |
| SQAM | `ModemSQAM` | `src/modules/modem/digital/ModemSQAM.cpp` | 200000 |
| ST | `ModemST` | `src/modules/modem/digital/ModemST.cpp` | 200000 |

## Supporting Types

**File:** `src/modules/modem/Modem.h`

| Type | Definition | Purpose |
|------|-----------|---------|
| `ModemIQData` | `vector<liquid_float_complex> data` + `long long sampleRate` | Input buffer to `demodulate()` |
| `ModemSettings` | `map<string, string>` | Key-value store for modem parameters |
| `ModemRange` | Double min/max pair | Numeric range for setting constraints |
| `ModemArgInfo` | Struct with key, value, name, description, units, type, range, options, optionNames. Type enum: `BOOL`, `INT`, `FLOAT`, `STRING`, `PATH_DIR`, `PATH_FILE`, `COLOR` | Setting descriptor returned by `getSettings()` |
| `ModemArgInfoList` | `vector<ModemArgInfo>` | Collection of setting descriptors |

**File:** `src/modules/modem/ModemDigital.h`

| Type | Purpose |
|------|---------|
| `ModemDigitalOutput` | Abstract interface for Digital Lab console output (`write()`, `Show()`, `Hide()`, `Close()`). The class is always compiled; its integration with `ModemDigital` (`setOutput()`, `digitalOut`/`outStream` members) is guarded by `#if ENABLE_DIGITAL_LAB`. |

## Adding a New Modem

To add a new modem type:

1. Create `src/modules/modem/analog/ModemXXX.h` and `.cpp` (or `digital/`, or `soundcard/` for audio-carried modes)
2. Inherit from `ModemAnalog` or `ModemDigital`
3. Implement the pure virtual methods: `getType()`, `getName()`, `checkSampleRate()`, `buildKit()`, `disposeKit()`, `demodulate()`
4. If the modem needs custom kit state, define a `ModemKitXXX` subclass in the header (inherit from `ModemKitAnalog`, `ModemKitDigital`, or `ModemKit` as appropriate)
5. Add a static `factory()` method
6. Register in `CubicSDR::OnInit()` in `src/CubicSDR.cpp` (inside `#ifdef ENABLE_DIGITAL_LAB` for digital modems)
7. Add to `CMakeLists.txt` source list (inside `IF(ENABLE_DIGITAL_LAB)` for digital modems)
