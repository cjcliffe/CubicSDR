# wsprd vendor notes

Snapshot of https://github.com/Guenael/rtlsdr-wsprd at commit
8b334a743636bf2030b0f0e30d75be6ead0897ca (2026-03-01), GPL-3.0
licensed (see LICENSE). Only the `wsprd/` decoder directory
is vendored; the RTL-SDR daemon, tests, and sample signals
stay upstream as reference.

Included: `wsprd/` decoder (wsprd, fano, nhash, tab, utils,
simulator helpers, metric tables).

Patches on top of upstream:

- `wsprd/wsprd.c`: replaced FFTW with the kissfft copy
  vendored alongside ft8lib (shared `fft/` sources, no
  duplication). Removed the wisdom-file import/export.
- `wsprd/wsprd.c`: the FFT plan handle and the sin/cos
  memoization cache were file-static mutable state; both
  are call-local now so concurrent decodes are safe.
- `wsprd/wsprd.c`: heap buffers replace a variable-length
  spectrogram array plus stack arrays that exceed the
  default Windows thread stack (spectrogram, callsign
  tables, subtraction references). MSVC rejects VLAs.
- `wsprd/wsprd.c`: removed `hashtable.txt` load/save; the
  callsign tables live in memory per decode call. Cross-slot
  persistence is modem-layer work.
- `wsprd/wsprd.c`: `_USE_MATH_DEFINES` for M_PI; one
  const-sized filter array uses its literal bound, which
  MSVC requires.
- `wsprd/wsprsim_utils.c`: one variable-length channel-bits
  array uses its literal bound, which MSVC requires.
- `wsprd/wsprd.c`, `wsprd/wsprd.h`: new additive
  `wspr_decode_with_tables` entry point taking caller-owned
  callsign tables so the modem layer can persist them
  across slots; `wspr_decode` keeps its behavior as a
  thin wrapper allocating empty tables per call.
- All `wsprd/*.h`: `extern "C"` guards for C++ inclusion.
- Headers using fixed-width types include what they use;
  upstream relied on the including file's prior includes.
