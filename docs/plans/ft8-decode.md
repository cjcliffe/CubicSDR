# FT8 Decoding and Display

Decode FT8 (and later FT4) in a new soundcard modem category,
streaming decoded messages through the per-demodulator text sink
into the pinned popups and history dialog.

## Background

Soundcard modes encode data as audio tones inside a voice
channel (FT8, PSK31, SSTV, Olivia), as opposed to the direct
baseband symbol modems in `digital/` that map symbols onto the
carrier. They decode second-order: voice audio out, then digital
decode. The CW modem already works this shape (beep audio plus an
internal Morse decoder), so FT8 follows that precedent with its
own category, `soundcard/`, rather than stretching either
existing one. Shared boilerplate de-duplicates once more modes
land.

FT8 itself is 8-FSK on a 6.25 Hz tone grid with 160 ms symbols in
15 s slots, Costas sync blocks, LDPC forward error correction,
and packed 77-bit message payloads. Decoding needs slot
accumulation, multi-candidate sync search, per-candidate LDPC
plus CRC, and payload unpacking with callsign-hash resolution.

The engine first shipped on a vendored snapshot (Karlis
Goba's ft8lib, MIT) behind a streaming waterfall API; it
now decodes through libwsjtx, built from source by
`build.py` into the dependency prefix and linked
statically. FT8 and FT4 share the same engine behind a
protocol flag, with channel audio resampled to the
library rate inside the slot engine.

## Units

1. Vendor ft8lib under `external/ft8lib` with its version
   pinned, apply the documented patches, wire the sources into
   the build, and prove C++ linkage with a smoke caller.
2. Scaffold the soundcard modem: `ModemFT8` beside the existing
   categories, a mode-picker entry with a voice-width channel,
   decode-toggle and FT8/FT4-mode settings, and audio
   pass-through as a confidence monitor.
3. Build the slot engine: feed channel audio at its native
   rate, accumulate waterfall blocks across each slot on a
   wall-clock-aligned timer, and decode on a worker thread at
   slot end (candidate search, LDPC attempts, duplicate
   suppression, callsign-hash table), keeping DSP callbacks
   free of burst CPU.
4. Display through the existing sink: recent messages as popup
   lines, every decoded message as a history line with blank
   separators between slot batches. No new UI unless live use
   proves the prose-oriented display wrong for message bursts,
   in which case a message-list panel becomes its own unit.
5. Verify with library-generated round-trip vectors in the
   doctest suite plus live band checks, and confirm CI.

## Verification

Doctest suite over encoder-generated vectors: exact text
round-trip, multi-signal slots, noise-only silence, slot
boundary behavior, and both protocols. Live: several passing
slots on a busy band with sane message rates and no audio
dropouts.

## Files

- libwsjtx built into the prefix by `build.py`
  (`WSJTX_TAG` pins the release).
- `soundcard/ModemFT8`: modem, slot engine, worker, settings.
- Mode picker registration; test registration.
- `ModemTextSink.h`: explicit history writes plus batch
  separators, with popup output no longer auto-recording.

## Risks

- Upstream API drift; the release tag contains it.
- LDPC burst CPU on weak machines; candidate count and
  iteration caps tune it.
- Slot alignment wants a roughly accurate system clock for QSO
  rhythm, though correlation tolerates drift for passive decode.
- Message bursts may fit the prose display poorly; the panel
  fallback is scoped but not scheduled.
- Tag bumps rebuild the prefix copy automatically.

## Rollback

Removing the modem restores prior behavior while keeping the
vendored decoder. The decode toggle provides a runtime
off-switch without rebuilding.

## Decided

- New `soundcard/` modem category for audio-carried modes.
- Vendor route over clean-room implementation.
- libwsjtx over the ft8lib snapshot: one maintained
  decoder backend for every K1JT mode.
- Native channel rate into the library with no resampling.
- Wall-clock-aligned slots decoded on a worker thread.
- Existing sink, popup, and history for display first.
