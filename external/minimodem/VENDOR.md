# minimodem vendor notes

Snapshot of https://github.com/kamalmostafa/minimodem at
commit bb2f34cf5148f101563aa926e201d306edbacbd3
(2021-07-17), GPL-3.0 licensed (see LICENSE). Only the
FSK core and Baudot codec are vendored (`fsk.*`,
`baudot.*`, `databits_baudot.c`, `databits.h`); the stdio
main loop and audio backends stay upstream as reference.

Included: FSK frame search and carrier detect (fsk),
Baudot tables and codec (baudot), Baudot databits framer.

Patches on top of upstream:

- `minimodem/fsk.h`, `minimodem/fsk.c`: replaced FFTW
  with the kissfft copy vendored alongside ft8lib
  (shared `fft/` sources, no duplication). The real FFT
  became a complex kiss FFT with zeroed imaginary
  input, matching the wsprd precedent; magnitude math
  is untouched.
- `minimodem/fsk.c`: `bzero` calls use `memset`, which
  MSVC requires. Allocation failures now return NULL
  with `errno` set instead of dereferencing NULL.
- `minimodem/fsk.c`: `fsk_bit_mags` zeroes the FFT
  input on every call. Upstream skips this and assumes
  the window size never changes; the baud trial loop
  varies it, so a shorter window would otherwise FFT
  stale samples from a longer one.
- `minimodem/fsk.h`, `minimodem/fsk.c`: new exported
  `fsk_bit_mags` helper reporting both tone magnitudes
  for one bit window; the file-static bit analyzer now
  shares it with no behavior change.
- `minimodem/baudot.h`, `minimodem/baudot.c`: decode
  and encode take a caller-owned `baudot_state` so
  concurrent demodulators keep separate shift state;
  the global API is preserved as wrappers over a
  default instance with identical behavior.
- `minimodem/baudot.h`: the `baudot_usos` declaration
  now matches its unsigned definition.
- All `minimodem/*.h`: `extern "C"` guards for C++
  inclusion, plus `#pragma once` (upstream ships no
  include guards).
- GNU named-variadic debug macros use C99 `...` with
  `__VA_ARGS__`, which MSVC requires.

Notes:

- Only the Baudot databits path is wired; the header
  still declares the ASCII, binary, Caller-ID, and UIC
  entry points, which have no vendored definitions and
  must not be called.
- An `fsk_plan` owns mutable FFT buffers and is not
  thread-safe; one plan per decode thread, as upstream.
