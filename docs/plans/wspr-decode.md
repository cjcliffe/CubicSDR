# WSPR Decoding and Display

Decode WSPR beacons in a weak-signal modem, streaming decoded
spots through the per-demodulator text sink into the pinned
popups and history dialog.

## Background

WSPR probes propagation with beacon-like transmissions
conveying callsign, Maidenhead grid, and power in 50-bit
payloads, convolutionally coded (K=32, rate 1/2) into 162
channel symbols on narrow-band 4-FSK. Transmissions run in
two-minute slots and decode near -31 dB SNR in SSB
bandwidth, far below audibility. The beacon network runs
near-continuously on dedicated dial frequencies per band.

A spike of the vendored candidate (Guenael Jouchet's
rtlsdr-wsprd `wsprd/`, GPL-3.0) confirmed the fit: pure C
with a header API, Fano sequential decoding with candidate
search and callsign-hash resolution, complex baseband input
at 375 samples per second, sub-second decode bursts on a
desktop, plus a signal simulator and test harness upstream.
The OSD deep-search pass stays Fortran-only upstream and is
deferred. Vendoring needs one documented patch: swapping the
512-point FFTW usage for the vendored FFT.

## Units

1. Vendor the `wsprd/` decoder with its version pinned,
   apply the FFT patch, wire the sources into the build, and
   prove C++ linkage with simulator round-trip vectors.
2. Scaffold the modem beside the existing categories, with a
   mode-picker entry, decode toggle, and a 375 sps complex
   feed decimated from channel IQ, plus an audio confidence
   monitor.
3. Build the slot engine: accumulate each two-minute slot on
   a wall-clock-aligned timer and decode on a worker thread
   at slot end (candidate search, Fano attempts, duplicate
   suppression, callsign-hash table), keeping DSP callbacks
   free of burst CPU.
4. Display through the existing sink: recent spots as popup
   lines, every decoded spot as a history line with
   batch separators. WSPRnet upload stays out; it is a
   separate network-egress decision.
5. Verify with simulator-generated vectors in the doctest
   suite plus live band checks, and confirm CI.

## Verification

Doctest suite over simulator vectors: exact message
recovery, weak-level decode, multi-signal slots, slot
boundary behavior, and Fano-only sensitivity quantified
against the two-pass reference. Live: several even-minute
slots on an active band with sane spot rates and no audio
dropouts.

## Files

- `external/wsprd`: vendored decoder plus patch notes.
- Soundcard modem, slot engine, worker, settings.
- Mode picker registration; test registration.
- Upstream tests and sample signals stay reference
  vectors and are not vendored.

## Risks

- GPL-3.0 drags the effective license to v3 through the
  project's "or later" clause; audit per-file terms during
  verification.
- Fano-only sensitivity short of the full two-pass
  decoder; quantify in verification, port OSD after.
- Two-minute slots make live iteration slow; simulator
  vectors and recorded fixtures carry development.
- Slot alignment wants a roughly accurate system clock;
  the decoder's lag search tolerates moderate drift.
- The FFT swap must validate bit-identical against the
  upstream vectors before and after.

## Rollback

Removing the modem restores prior behavior while keeping
the vendored decoder. The decode toggle provides a runtime
off-switch without rebuilding.

## Decided

- Guenael fork over the Fortran-carrying extraction.
- Vendor route over clean-room implementation.
- Fano-only first, OSD port deferred.
- WSPRnet upload out of scope.
- GPL-3.0 accepted with per-file audit.
- `soundcard/` placement: the shared sink, display, and
  settings patterns outweigh the audio-versus-complex feed
  distinction; revisit when a wideband engine lands.
