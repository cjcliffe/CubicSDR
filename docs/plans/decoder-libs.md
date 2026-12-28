# Decoder Library Survey

Survey decoder libraries for future demodulator modems,
following the soundcard-engine pattern: pin the decoder
source with a version plus patch notes, and hang each
engine behind one modem interface (demodulator output in,
text and events out, settings, slot lifecycle). K1JT modes
decode through libwsjtx from the dependency prefix.

## Scope

Anything decodable from a demodulator channel: voice-channel
audio, narrowband complex at audio rates, or wideband complex
up to the device sample rate. Closed implementations and app
codebases offered only as port sources are out (see Decided);
placement in `soundcard/` or an IQ-fed category is decided
per mode at implementation time.

## Candidates

All rows below were checked against repository metadata; file
contents, API shape, and exact license terms are dive work.

| Library | Modes | Bands | Shape | Live | Verified |
|---|---|---|---|---|---|
| [multimon-ng](https://github.com/EliasOenal/multimon-ng) | POCSAG, FLEX, selcall, AFSK/FSK packet, EAS, Morse | VHF/UHF, telco | C app with per-mode `demod_*.c` files, GPL-2.0, Windows shims present | POCSAG strong; SAME scheduled; selcall sparse | File layout; separability open |
| [codec2](https://github.com/drowe67/codec2) | FreeDV voice modes | HF, VHF | C library, LGPL-2.1, active | Sparse, scheduled nets | Metadata only |
| [libm17](https://github.com/M17-Project/libm17) | M17 voice and data | VHF/UHF | C library, GPL-2.0, active | Sparse | Metadata only |
| [dsdcc](https://github.com/f4exb/dsdcc) | D-STAR, DMR, YSF, P25, NXDN voice | VHF/UHF | C++ library, active; license file unchecked | Strong in metro areas | Metadata only |
| [libacars](https://github.com/szpajder/libacars) | ACARS message payloads | VHF aviation | C library, MIT, active | Near airports | Metadata only; needs an MSK demod front end |
| [minimodem](https://github.com/kamalmostafa/minimodem) | Bell 103/202, RTTY, TTY/TDD, SAME, Caller-ID | HF, telco | C program, stdio and file driven, GPL-3.0 | RTTY contests and met; SAME scheduled | RTTY engine landed and live-verified |
| [libsstv](https://github.com/rimio/libsstv) | SSTV | HF | C++ library, MIT | Sporadic | Metadata only; needs image display |
| [isobar](https://github.com/skgsara/isobar) | WEFAX | HF | C++ decoder with FLTK UI, GPL-3.0 | Round-the-clock schedules | Metadata only; separability and image display open |
| [spandsp](https://github.com/freeswitch/spandsp) | Telco tones, fax, DTMF | Telco | C library, active; license file unchecked | None; wireline only | Metadata only |
| [libfec](https://github.com/ka9q/libfec) | FEC primitives, not a mode | Enabler | C; license file unchecked; quiet fork builds x86-64 | N/A | Metadata only |
| [ardop](https://github.com/pflarue/ardop) | ARDOP data | HF | C implementation, active; license file unchecked | Session-based Winlink traffic | Metadata only |
| [wsprd](https://github.com/Guenael/rtlsdr-wsprd) | WSPR | HF | Pure-C Fano decoder with header API, GPL-3.0; needs FFTW-to-kissfft swap | Beacons round the clock; slow slots | Fano engine landed, live check pending; OSD deep decoder stays Fortran-only upstream |

## Narrowband IQ

Modes needing coherent complex input that still fits the I/Q
mode's stereo output at audio rates. None has a clean decoder
library today; each row is a gap with extraction-only options.

- AIS: two 25 kHz GMSK channels fit a 96 kHz window. No
  audio-input decoder surfaced; confirm whether the rtl-ais
  class all require IQ at fixed rates. Needs ships in range.
- VDL Mode 2: 25 kHz coherent D8PSK fits; classic ACARS MSK
  stays on the audio path above. dumpvdl2 is the reference
  implementation and is application-coupled. Strong near
  airports.
- DRM: 5 to 20 kHz OFDM channels fit easily; likely the
  highest-value gap. DREAM is application-coupled.
  Scheduled broadcasts, thinning.
- TETRA: 25 kHz pi/4-DQPSK fits. gr-tetra is framework
  coupled; telive is closed. Not in the Americas.
- Narrow LoRa: sub-125 kHz bandwidth settings fit wider
  audio rates; no audio-rate decoder library surfaced.
  Location-dependent.

## Wideband IQ

Modes needing complex input beyond audio rates but within a
demodulator channel the device can deliver.

- [dump1090](https://github.com/antirez/dump1090): ADS-B Mode S
  from roughly 2 MHz IQ. C, BSD-3-Clause; program shaped
  around rtl-sdr input, separability open. Aircraft
  overhead everywhere.
- [dab-cmdline](https://github.com/JvanKatwijk/dab-cmdline):
  DAB from roughly 1.7 MHz IQ. C++ decoding library with
  examples, GPL-2.0. Not in North America.
- [leansdr](https://github.com/pabr/leansdr): DVB-S/S2 among
  other receivers. C++, GPL-3.0; separability open. Needs a
  dish and LNB.
- [dumphfdl](https://github.com/szpajder/dumphfdl): HFDL
  multichannel decoder. C, GPL-3.0, program shaped; whether a
  single narrow channel suffices is open. Ground stations
  run round the clock.
- [nrsc5](https://github.com/argilo/nrsc5): HD Radio from
  roughly 400 kHz IQ. C with `include/` and `src/` split,
  CMake; license file unchecked. Strong US locals.
- Gaps: GSM (gr-gsm is framework-coupled; US networks shut)
  and GNSS (no small library; full-stack scale only).

## Excluded

- wsjt-x, fldigi, sdrangel as sources: application codebases,
  not libraries; porting from them is excluded by decision, so
  K1JT modes beyond FT8/FT4 and the fldigi mode families stay
  open except where a standalone extraction exists.
- fldigi-derived MT63 extraction: exists but excluded by the
  same decision.
- Closed implementations: VARA, Pactor, WOLF, Opera, ROS.
- srsRAN: AGPL-3.0 plus full-stack scale.

## Open questions

- License files for every NOASSERTION row before any vendoring.
- multimon-ng: how much of `multimon.h`, filtering, and display
  glue a single `demod_*.c` file drags in.
- dsdcc, codec2, libm17, dab-cmdline: public API shape and
  MSVC build cleanliness.
- libacars: pair with which MSK demodulator for a full VDL2
  path.
- SSTV and WEFAX need an image display path the text sink
  does not provide; scope that separately before selecting
  either.
- The interface assumes real audio input; narrowband-IQ
  engines need a complex-input variant carrying sample rate.
- Wideband engines need a channel-IQ tap at device rate with
  rate-tolerant plumbing and a CPU budget per engine.
- Pager and digital-voice engines want flat discriminator
  output rather than voice audio; check what tap the FM
  chain can offer.

## Units

1. Verify licenses and shapes: read every license file,
   spike-build the shortlist on MSVC, and record what each
   candidate drags in.
2. Spike two integrations on different feed shapes behind
   the modem interface, proving it generalizes past audio.
3. Select the next mode, record the rationale, and file its
   implementation plan.

## Verification

Done when every candidate row is verified or dropped with a
recorded reason, the next mode is selected, and the interface
notes reflect what the spikes taught.

## Risks

- GPL-3.0 candidates are combinable through the project's
  "or later" clause but move the effective license to v3;
  audit per-file terms during verification.
- Where no library exists, extraction cost approaches a
  clean-room port; prefer leaving the mode open.
- POSIX C assumptions (headers, sockets, audio backends)
  need MSVC shims per candidate.
- Wideband engines cost device-rate CPU; rate and buffer
  sizing need per-engine attention, not shared defaults.

## Files

- This plan plus verification notes kept alongside it.

## Decided

- Scope is any feed a demodulator can deliver: voice
  audio plus narrowband and wideband complex.
- Select by live availability first; simulate only where no
  live signal exists.
- Application codebases are not vendoring sources.
- Best-of-breed engines behind one modem interface.
- Vendor snapshots carry a pinned version plus patch notes.
- minimodem: extract the FSK core and reimplement the
  receive loop in the engine.
- The FT8, WSPR, and RTTY engines share the modem
  interface with no interface changes.
