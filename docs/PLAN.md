# CubicSDR Improvement Plans

Detailed implementation plans for each recommendation. See [RECOMMENDATIONS.md](RECOMMENDATIONS.md) for the full evaluation and summary.

## Architecture Documentation

Design documents covering the system architecture are in [docs/design/](design/):

### Core Architecture

| Document | Description |
|----------|-------------|
| [Architecture Overview](design/README.md) | Directory layout, key classes, quick reference |
| [Signal Flow](design/signal-flow.md) | Data path from SDR hardware to audio output |
| [Threading Model](design/threading.md) | Thread inventory, synchronization, lifecycle |
| [Modem System](design/modem-system.md) | Plugin architecture, factory pattern, available modems |
| [App Services](design/app-services.md) | Core-to-shell seam interface, service groups, porting notes |

### Subsystem Deep Dives

| Document | Description |
|----------|-------------|
| [Audio Subsystem](design/audio-subsystem.md) | Controller/bound mixing, WAV recording, device management |
| [Visual Rendering](design/visual-rendering.md) | Shell hosting, panel views, overlays, ColorTheme, rendering flow |
| [Visual Data Pipeline](design/visual-data-pipeline.md) | VisualProcessor, distribution modes, FFT/scope processing |
| [Configuration System](design/configuration-system.md) | AppConfig/DeviceConfig, DataTree serialization, sessions |
| [Bookmark System](design/bookmark-system.md) | BookmarkMgr, groups/ranges/recents, persistence |
| [SDR Device Layer](design/sdr-device-layer.md) | SDREnumerator, SDRDeviceInfo, manual devices |
| [Testing](design/testing.md) | Unit test layout, suite runs, scope conventions |

## Plans

| Plan | Risk | Effort | Dependencies |
|------|------|--------|-------------|
| [Adopt Modern C++ (C++17 through C++26)](plans/modernize-cpp.md) | Medium | 1-2 weeks phased, plus future stages | None (later stages gate on CI toolchain coverage) |
| [FM Stereo RDS Decoding and Display](plans/fm-rds.md) | Medium | Phased units; DSP models first, then plumbing and display | None |
| [CW (Morse) Decoding and Display](plans/cw-decode.md) | Low | Engine merged; hardening units on top | FM Stereo RDS Decoding and Display |
| [FT8 Decoding and Display](plans/ft8-decode.md) | Medium | Vendor, modem, slot engine, display, verify | CW (Morse) Decoding and Display |
| [Decoder Library Survey](plans/decoder-libs.md) | Low | Verify, spike two integrations, select next mode | FT8 Decoding and Display |
| [WSPR Decoding and Display](plans/wspr-decode.md) | Medium | Vendor, modem, slot engine, display, verify | Decoder Library Survey |
| [JT65 Decoding and Display](plans/jt65-decode.md) | Medium | Modem, slot engine, display, verify | Decoder Library Survey |
| [RTTY Decoding and Display](plans/rtty-decode.md) | Low | Vendor, modem, streaming engine, display, verify | Decoder Library Survey |

## Source Fixes & Documentation

Discrete tasks not covered by the implementation plans above, tracked here as the single source for their next-step list.

### Documentation Improvements

| # | Action | Risk | Effort | Notes |
|---|--------|------|--------|-------|
| 1 | Add CONTRIBUTING.md | None | 1 hr | Build instructions, code style, PR process. Currently missing. |
| 2 | Add CHANGELOG.md | None | 1 hr | Version history. Currently missing. |
| 3 | Add Doxygen config | None | 2 hr | API docs generation. Currently missing. |

## Recommended Execution Order

Execute in this order to minimize risk and satisfy dependencies:

1. **Adopt Modern C++** — The remaining planned work; phases land incrementally after the trial build proves the floor
2. **FM Stereo RDS Decoding and Display** — Independent feature epic; units land separately behind the DSP gate setting
3. **CW (Morse) Decoding and Display** — Engine merged; hardening lands on top
4. **FT8 Decoding and Display** — Spiked; vendor and units sequenced above
5. **Decoder Library Survey** — Research; picks the next decoder after FT8
6. **WSPR Decoding and Display** — First selection out of the survey; Fano-only engine behind the modem interface
7. **JT65 Decoding and Display** — Soundcard modem on libwsjtx in the FT8 shape
8. **RTTY Decoding and Display** — Streaming Baudot engine on the vendored FSK core
