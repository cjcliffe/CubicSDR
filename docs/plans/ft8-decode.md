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

A spike of the vendored candidate (Karlis Goba's ft8lib, MIT)
confirmed the fit: pure C with C++ linkage, reentrant across
instances, no dependencies beyond libc and math, modest memory
per slot, and a streaming waterfall API feeding a top-N candidate
finder plus LDPC/unpack with message field offsets. FT4 shares
the same engine behind a protocol flag. Vendoring needs two
small documented patches: heap buffers for a pair of variable
length arrays MSVC rejects, and silencing the forced stderr
logging.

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

- `external/ft8lib`: vendored decoder plus patch notes.
- `soundcard/ModemFT8`: modem, slot engine, worker, settings.
- Mode picker registration; test registration.
- `ModemTextSink.h`: explicit history writes plus batch
  separators, with popup output no longer auto-recording.

## Risks

- Upstream API drift; the pin plus patch notes contain it.
- LDPC burst CPU on weak machines; candidate count and
  iteration caps tune it.
- Slot alignment wants a roughly accurate system clock for QSO
  rhythm, though correlation tolerates drift for passive decode.
- Message bursts may fit the prose display poorly; the panel
  fallback is scoped but not scheduled.
- Vendored-code patches need re-application on version bumps.

## Rollback

Removing the modem restores prior behavior while keeping the
vendored decoder. The decode toggle provides a runtime
off-switch without rebuilding.

## Decided

- New `soundcard/` modem category for audio-carried modes.
- Vendor route over clean-room implementation.
- Native channel rate into the library with no resampling.
- Wall-clock-aligned slots decoded on a worker thread.
- Existing sink, popup, and history for display first.
