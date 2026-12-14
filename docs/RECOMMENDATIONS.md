# CubicSDR Project Evaluation

**Project:** CubicSDR v0.3.1-alpha
**License:** GPL-2.0+
**Language:** C++14

## Architecture

- Well-organized modules: SDR I/O, demodulation, audio, visualization, and modem plugins
- Threading model: Producer-consumer pattern with blocking queues for SDR -> demod -> audio pipeline
- Build: single CMakeLists.txt plus CMakePresets.json, driven by the unified stdlib-only build.py for Windows/macOS/Linux
- UI: SDL3 plus bgfx plus Dear ImGui in a single native window
- Dependencies arrive via FetchContent or `build.py`; `external/` holds only the doctest header and DEB packaging files

## Key Weaknesses

| Issue | Severity |
|-------|----------|
| **Minimal docs** — no CONTRIBUTING, CHANGELOG, API docs, or Doxygen | Medium |
| **Open TODOs** in project code, including acknowledged bugs | Low-Medium |
| **No input validation** on XML config files | Medium |

## Recommendations (Priority Order)

1. **Add unit tests** — done: doctest suites cover models, DSP helpers, serialization, and layout, with CI enforcement
2. **Fix `.gitignore`** — done: IDE, OS, artifact, and package patterns all covered
3. **Replace raw `new`/`delete`** — done: thread objects in `CubicSDR.cpp` use `std::unique_ptr`
4. **Split `AppFrame.cpp`** — done: menu handling, keyboard shortcuts, hamlib, and handlers live in separate files
5. **Use FetchContent or `build.py`** for external dependencies — done: replaces the earlier submodules direction; nothing third-party remains vendored except doctest
6. **Add CI test execution** after builds — done: the Linux build job and macOS packaging jobs run `ctest` plus the build-script suite
7. **Resolve or convert to tracked issues** the open TODOs

## Detailed Findings

### Memory Safety Concerns

- **`CubicSDR.cpp`** thread objects use `std::unique_ptr`; the earlier raw `new`/`delete` allocation is gone.
- **`IOThread.cpp`** `catch(...)` re-throws after setting termination flags — correct for cleanup, but callers rarely handle the propagated exception

### Documentation

- README.md carries basic build instructions and links to the extended BUILD.md guide
- No CONTRIBUTING.md, CHANGELOG.md, or CODE_OF_CONDUCT.md
- No Doxygen or API documentation
- User manual in separate repository

### CI/CD

- CI (`.circleci/`) builds on all platforms, executes the C++ and script suites, and runs tag-gated packaging jobs; no `.github/workflows/` or `.travis.yml`

### .gitignore

Covers build trees, Python bytecode, CMake generated files, IDE files, OS files, compiled artifacts, and package files.
