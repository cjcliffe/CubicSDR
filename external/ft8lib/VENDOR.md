# ft8lib vendor notes

Snapshot of https://github.com/kgoba/ft8_lib at commit
9fec6ca39886edbf96f4f5e71edc76da5074e871 (2025-08-23), MIT
licensed (see LICENSE). Only the decoder sources are vendored;
demo, test, and utility programs stay upstream.

Included: `ft8/` codec (constants, crc, decode, encode, ldpc,
message, text), `common/` monitor and shared header, `fft/`
kissfft. Excluded: `demo/`, `test/`, `utils/`,
`ft4_ft8_public/`, `common/audio`, `common/wave`.

Patches on top of upstream:

- `common/monitor.c`, `common/monitor.h`: replaced two
  variable-length arrays in the STFT loop with heap scratch
  buffers owned by the monitor object. MSVC rejects VLAs; the
  buffers are sized once at init and released symmetrically.
- `common/monitor.c`, `ft8/message.c`: removed the forced
  `LOG_LEVEL` defines so the library compiles silent. Re-add
  them locally when debugging upstream behavior.
- `ft8/decode.c`: fixed-size scratch buffer in the (currently
  uncalled) multi-symbol likelihood helper, which MSVC rejects
  as a variable-length array. Sized for the three-symbol maximum
  the body supports.
- `ft8/message.c`: replaced one `stpcpy` call, which MSVC does
  not provide, with an equivalent inline copy.
