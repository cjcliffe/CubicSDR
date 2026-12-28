# JT65 Decoding and Display

Decode JT65 in a soundcard modem on libwsjtx,
streaming decoded messages through the
per-demodulator text sink into the pinned popups
and history dialog.

## Background

JT65 keys 60-second slots of narrow MFSK with an
interleaved sync tone, Reed-Solomon coded,
carrying callsign and grid or free-text payloads
below audibility. Submodes widen the tone
spacing for noisier paths; A is the HF staple
and comes first.

This plan once called for a fresh C port with a
Fortran oracle. libwsjtx now ships that port
verified behind `jt65slot` (candidate loop,
subtraction, averaging, hinted and a-priori
passes, VHF shorthand), and the FT8 and WSPR
engines already proved the prefix-link shape, so
the modem follows their shape: native-rate
channel audio in, 12 kHz float slots out (JT65
takes float, not int16), worker-thread decode,
existing sink for display.

## Units

1. Scaffold the modem beside the soundcard
   modems: a mode-picker entry with a
   voice-width channel, decode toggle and
   submode setting, and audio pass-through as
   a confidence monitor.
2. Build the slot engine: accumulate each
   60-second slot, resample to 12 kHz float,
   and decode on a worker thread at slot end
   (candidate loop, subtraction, duplicate
   suppression in the library), keeping DSP
   callbacks free of burst CPU. Single-period
   decode first; multi-period averaging rides
   the same workspace as a follow-up.
3. Display through the existing sink: recent
   messages as popup lines, every decoded
   message as a history line with batch
   separators.
4. Verify with TX-generated round-trip
   vectors in the doctest suite plus live
   band checks, and confirm CI. Submodes B
   and C follow as verification passes
   behind the submode setting.

## Verification

Doctest suite over TX-generated vectors:
exact message recovery, multi-signal slots,
noise-only silence, slot boundary behavior,
and all three submodes. Live: several slots
on an active band with sane message rates
and no audio dropouts.

## Files

- libwsjtx in the prefix, shared with the
  FT8 and WSPR engines; no new dependency.
- Soundcard modem, slot engine, worker,
  settings.
- Mode picker registration; test registration.

## Risks

- 60-second slots slow live iteration; TX
  vectors and recorded fixtures carry
  development.
- Burst CPU on weak machines; pass count and
  trial caps tune it.
- Slot alignment wants a roughly accurate
  system clock; the decoder's time-offset
  search tolerates moderate drift.
- Upstream API drift; the release tag
  contains it.

## Rollback

Removing the modem restores prior behavior.
The decode toggle provides a runtime
off-switch without rebuilding.

## Decided

- libwsjtx over the planned fresh port; the
  port ships verified upstream of the app.
- Submode A first; B and C follow as
  verification passes, not parallel ports.
- Single-period decode first; averaging
  follows on the same workspace.
- Deep-search callsign correlation stays
  out; it is an app-side feature, not
  decode.
- Test vectors generate from libwsjtx TX;
  no recorded fixtures ship.
