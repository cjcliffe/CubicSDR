# RTTY Decoding and Display

Decode RTTY radioteletype in a streaming modem, sending
recovered text through the per-demodulator text sink into
the pinned popups and history dialog.

## Background

RTTY keys 5-bit Baudot (ITA-2) frames at 45.45 baud with
a 170 Hz shift in the amateur narrow convention, plus
wider shifts and faster bauds on commercial and press
circuits. Frames carry a start bit, five data bits, and
a stop bit and a half; letter/figure shift state rides
in-band, and the stream has no slots or preambles.

A spike of the vendoring candidate (minimodem's FSK
core, GPL-3.0) confirmed the fit: plain C frame-search
and carrier-detect primitives plus Baudot tables, with
a small extraction surface and libc-only includes.
Vendoring needs documented patches, starting with
swapping the FFTW usage for the vendored FFT. The
stdio main loop and
audio backends stay upstream as reference; the engine
reimplements the receive loop against the primitives.

## Units

1. Vendor the FSK core with its version pinned, apply
   the FFT patch, wire the sources into the build, and
   prove C++ linkage with synth round-trip vectors
   (two-tone FSK plus Baudot framing with shift state).
2. Scaffold the modem beside the existing categories,
   with a mode-picker entry, decode toggle, RTTY
   settings (baud, shift, mark tone, reverse,
   unshift-on-space), an audio feed, and a confidence
   monitor.
3. Build the streaming engine: carrier detect, frame
   stepping with confidence tracking, Baudot decode
   with shift state, and line assembly into the sink,
   following the CW streaming shape.
4. Display through the existing sink: running text as
   popup lines, every completed line as a history line.
5. Verify with synth vectors across the baud and shift
   matrix plus live contest and met copy, and confirm
   CI.

## Verification

Doctest suite over synth vectors: exact text recovery,
shift-state tracking through FIGS and LTRS runs,
unshift-on-space behavior, graceful degradation under
noise and mistuning, and streaming continuity across
block boundaries. Live: contest or met copy with sane
error rates and no audio dropouts.

## Files

- `external/minimodem`: FSK core plus Baudot tables and
  patch notes.
- Soundcard modem, streaming engine, settings.
- Mode picker registration; test registration.
- Upstream main loop and audio backends stay reference
  and are not vendored.

## Risks

- GPL-3.0 under the same accepted terms; audit
  per-file headers during verification.
- The frame-search API assumes preamble-style framing;
  preamble-less continuous RX is engine work, scoped in
  Unit 3.
- Mark and space defaults versus where users tune;
  carrier autodetect plus settings cover it.
- The FFT swap must validate against the upstream
  vectors before and after.
- Crowded-band copy degrades; confidence gating keeps
  garbage out of the sink.

## Rollback

Removing the modem restores prior behavior while keeping
the vendored core. The decode toggle provides a runtime
off-switch without rebuilding.

## Decided

- Vendor route over clean-room implementation.
- Extract the FSK core; reimplement the receive loop in
  the engine rather than driving the program shape.
- CW streaming display shape for running text.
- Decode requires both tones alive in the frame, a
  liveness gate beyond upstream confidence; it keeps
  wrong-setting decode silent and lets auto-trial
  discriminate.
- Default settings are all automatic; manual
  values pin their dimension of the trial search.
- The front end follows the CW shape, not USB: a
  narrow channel centered on the pair, interpolated
  to a fixed engine rate, shifted so the pair lands
  on fixed tones. The default channel fits the
  widest shift; tuning is center-of-pair.
- Signal autodetect is per-setting: each of baud,
  shift, mark tone, and reverse offers Auto, and the
  engine trials the cross product of the automatic
  dimensions while pinning the manual ones, covering
  values beyond the dropdowns. A manual mark anchors
  the trial tones; an automatic mark scans for the
  carrier first. Trial search runs at quarter-bit
  steps, and the winner must repeat frames at its own
  grid twice more before locking, which rejects
  noise-driven flukes without biasing any baud.
  Unverified windows carrying energy slide forward
  for a prompt retry while dead air skips ahead.
- The vendored bit analyzer zeroes its FFT input on
  every call; upstream skips this and assumes a fixed
  window size, which the baud trial loop violates.
