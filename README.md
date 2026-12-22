CubicSDR [![CircleCI](https://dl.circleci.com/status-badge/img/gh/cjcliffe/CubicSDR/tree/master.svg?style=svg)](https://dl.circleci.com/status-badge/redirect/gh/cjcliffe/CubicSDR/tree/master)
========

Cross-Platform Software-Defined Radio Application

- The latest releases are available on the [CubicSDR Releases](https://github.com/cjcliffe/CubicSDR/releases) page.
- Build from a checkout with `python build.py` (`--dry-run` previews the steps, `--package deb|nsis|dmg|appimage` produces an installer). Full instructions, options, and troubleshooting: [docs/BUILD.md](docs/BUILD.md).

Utilizes: 
--------
  - liquid-dsp (http://liquidsdr.org/ -- https://github.com/jgaeddert/liquid-dsp)
  - SoapySDR (http://www.pothosware.com/ -- https://github.com/pothosware/SoapySDR)
  - RtAudio (http://www.music.mcgill.ca/~gary/rtaudio/ -- http://github.com/thestk/rtaudio/)
  - DejaVu fonts, embedded (https://dejavu-fonts.github.io/)
  - ft8lib, vendored (https://github.com/kgoba/ft8_lib)
  - SDL3 (https://www.libsdl.org/)
  - bgfx (https://github.com/bkaradzic/bgfx) with Dear ImGui (https://github.com/ocornut/imgui)
  - CMake (http://www.cmake.org/)

Optional Libs:
--------
  - FFTW3 (can be compiled into liquid-dsp if desired) (http://www.fftw.org/ -- https://github.com/FFTW/fftw3)
  - hamlib (https://github.com/Hamlib/Hamlib)

Recommended minimum requirements:
--------------------
  - Multi-core processor system with at least 1GB RAM.
  - Graphics card with OpenGL 4.3+ or OpenGL ES 3.1+ support (Metal on macOS).
  - macOS 11+ for Mac binary releases.
  - Windows 10+ for 64-bit Windows binary releases.
  - Ubuntu 22.04+ for Linux binary releases.

Building:
--------
  - Check out the project and run `python build.py` (add `--dry-run` to preview the steps).
  - `python build.py --modules rtlsdr,airspy` builds a subset; `--package deb|nsis|dmg|appimage` produces an installer.
  - The SDRplay module needs the vendor API installed manually (see the guide).
  - Full instructions, options, and troubleshooting: [docs/BUILD.md](docs/BUILD.md).


License:
-------
  - GPL-2.0+
