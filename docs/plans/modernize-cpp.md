# Plan: Adopt Modern C++ (C++17 through C++26)

See also: [RECOMMENDATIONS.md](../RECOMMENDATIONS.md) | [PLAN.md](../PLAN.md) | [Threading Model](../design/threading.md) | [Configuration System](../design/configuration-system.md)

## Current State

The application targets C++14 (`cxx_std_14` in `cubicsdr_apply_target_settings`). The only newer-standard code is the `pngdecode` object library, isolated at C++20 because bx/bimg headers require it.

All three platform toolchains (MSVC 2022+, GCC on the CI images, Xcode Clang) support the full C++20 language. The one toolchain gap is library-side: the Ubuntu 22.04 CI image ships a libstdc++ without `<format>` and chrono calendars/timezones, so those stay off-limits until that image is retired.

A scan for removed-in-C++17/20 constructs found a single hit: `wstring_convert`/`codecvt_utf8` in `StringUtil.cpp`, deprecated but still present — warning noise at most. No `u8` literals, `result_of`, `random_shuffle`, `[=]` captures, or dynamic exception specs exist in app or vendored sources.

## C++17 Feature Inventory

### Structured bindings

`auto [lo, hi] = range.process(...)` at pair-returning call sites (`MeterRange::process`, map iteration in the demodulator and bookmark managers). Pure readability; zero risk.

### If-with-initializer

Lock-then-check and lookup-then-use patterns in the threaded processors collapse into scoped statements, narrowing lock lifetimes visibly. Mechanical; zero risk.

### `std::string_view`

Parsing helpers (`str_explode` consumers, SoapySDR argument handling, dialog input validation) take views instead of `const std::string &`, eliminating temporaries when slicing. Also suits the UTF-8 iteration helpers. Benefit is allocation churn in input paths; risk is lifetime discipline at call sites — review each conversion.

### `std::optional`

Nullable queries currently returning raw pointers or sentinel values (device lookups, current-modem accessors, config getters with defaults) become explicit. Callers handle absence at the type level instead of by convention. Medium benefit; each site needs its null-handling audited.

### `std::filesystem`

Session, config, and bookmark paths assemble manually around `filePathSeparator` (`AppFrame` session handling, `CubicSDR` directory setup). `std::filesystem::path` replaces separator juggling, extension handling, and existence checks portably. High readability benefit; behavior must stay byte-identical on all three platforms, so cover with round-trip tests.

### `std::clamp`

DSP and UI clamping blocks (meter ranges, tuner steps, gain limits) collapse to single expressions. Mechanical; zero risk.

### `std::from_chars` / `std::to_chars`

Numeric parsing in frequency/label dialogs and device arguments moves off throwing `stoi`/`stod`/`strtoll` calls (`DialogState`, `DeviceDialogState`): locale-independent, allocation-free, with explicit error reporting instead of exceptions. Medium benefit; each conversion needs invalid-input tests.

### `if constexpr` and fold expressions

`DataTree.h` carries a workaround comment noting explicit specialization scoping "is apparently fixed in C++17" — the `determineScalarDataType` dummy-parameter hack simplifies directly. Similar template metaprogramming in DSP helpers gets simpler. Low risk, localized.

### Inline variables

Header-defined constants and singletons (`ThemeMgr::mgr`, declared static in the header and defined out-of-line) drop their separate definitions. Cosmetic; zero risk.

### `std::variant`

The eventual `DataElement` redesign candidate: a variant over the scalar and vector types it currently stores as byte buffers plus an enum. Listed here rather than phased — treat as separate design work, not an adoption item.

### Deduction guides and `[[fallthrough]]`

Class template argument deduction drops redundant template arguments (`std::lock_guard` at mutex sites, `std::pair` constructions). Audit switch statements in mode/dispatch handling and annotate intentional fallthrough. Cosmetic; zero risk.

## C++20 Feature Inventory

### `std::span`

The highest-value C++20 item here. `(pointer, size)` pairs thread through the SDR read path (`SoapySDRThread` conversions), DSP block processing, and image/buffer helpers. Spans carry bounds with the pointer and offer checked access, cutting a whole class of length-mismatch bugs. Requires care in hot loops (verify no codegen regression) and at every signature changed; convert one subsystem at a time with tests.

### Defaulted `<=>`

Hand-written `==`/`!=` pairs (`HoverTipRow`, `HoverTip`, panel `Size`) collapse to a single defaulted declaration. Mechanical; zero risk.

### `starts_with` / `ends_with` / `contains`

String predicate call sites in config parsing, device matching, and menu/dispatch code read directly. Mechanical; zero risk.

### Designated initializers

Aggregate construction for view state, edges, and config structs names each field, surviving reordering. Apply opportunistically during other edits; zero risk.

### Concepts

Constrain DSP and layout template helpers so misuse fails with a readable message at the call site instead of deep template errors. Moderate benefit; keep constraints minimal (arithmetic/complex concepts) to avoid over-engineering.

### `std::format` (deferred)

Replaces `snprintf` status/log blocks (`AppFrame_Handlers` confirmations, thread logging) with type-safe formatting. Blocked on the Ubuntu 22.04 CI image; adopt once that image retires. Do not vendor {fmt} as a stopgap — the payoff does not justify another dependency for a temporary gap.

### `<bit>` and `<numbers>`

Bit utilities (`bit_width`, `rotl`) suit the digital-lab DSP code; `std::numbers::pi` replaces `M_PI` uses in DSP math, including the manual fallback define in the demodulator thread. Minor; apply opportunistically.

### `[[nodiscard]]`, `[[likely]]`, `constinit`

`nodiscard` on sentry-style returns (pacer stream-change flags, queue operations) turns ignored results into compile-time findings. `likely`/`unlikely` only where profiling justifies them — never speculative. `constinit` for genuinely static singletons. Minor; near-zero risk.

### `std::osyncstream`

Thread logging interleaves on `std::cout` today. Wrapping per-line log output synchronizes it with no other restructuring. Minor readability win for debugging; near-zero risk.

### `std::source_location`

Error and log sites in device, thread, and backend code capture file/line/caller by default instead of hand-written prefixes. Minor; mechanical.

## C++23 Feature Inventory (future stage)

Adopt only after the C++20 phases land and CI toolchains cover the items used. GCC 13 (Ubuntu 24.04) carries most of the C++23 library; verify each item against the oldest image in CI before using it.

### `std::expected`

The highest-value C++23 item here. Fallible operations currently signal via error codes, null returns, or exceptions (`SoapySDR` call wrappers, device open/probe paths, config and session parsing, PNG decode helpers) become `expected<T, Error>` with explicit handling at the call site. Replaces the most error-prone convention in the codebase; convert one subsystem at a time.

### Range views: `chunk`, `slide`, `stride`, `enumerate`, `zip`

Frame slicing and windowed DSP (`chunk` splits sample streams into blocks; `slide`/`stride` express overlapping FFT windows), plus indexed iteration (`enumerate`) and parallel traversal (`zip`) in glue code. High readability benefit; hot-loop use requires the same benchmark discipline as phase 3.

### `std::mdspan`

Non-owning multidimensional views over DSP buffers (waterfall rings, FFT frame batches, channel matrices), replacing manual stride arithmetic. Moderate benefit; convert where stride math is already a bug source.

### `std::move_only_function`

Callback storage (`ShellCanvas` deferred actions, dialog callbacks, thread work items) uses `std::function`, which rejects move-only captures. `move_only_function` allows lambdas holding `unique_ptr` resources. Drop-in at callback typedefs; low risk.

### `std::stacktrace`

Crash diagnostics: capture traces at fatal error paths (device loss, backend failure) instead of bare messages. Verify link requirements per toolchain (libstdc++ needs an extra helper library on some versions). Moderate debugging benefit; no behavior change.

### `std::byteswap`

Endianness handling in WAV header I/O (the hand-rolled little/big-endian namespaces in `AudioFileWAV`) replaces manual shifts. Minor; mechanical.

### `std::to_underlying`

Enum-to-integer conversion (modem types, panel ids, menu actions) drops `static_cast` noise. Minor; mechanical.

### `std::println`

Type-safe line logging for thread and device messages — the `std::format` successor for the `cout` logging that `osyncstream` only synchronizes. Gated harder than `format` (needs newer libstdc++ than Ubuntu 24.04 ships); adopt last among the I/O items.

### `std::unreachable`, `[[assume]]`, `size_t` literals

Annotate impossible switch branches in DSP enums, guide hot-loop optimization only where profiling justifies it, and write `uz`-suffixed sizes. Minor; near-zero risk.

## C++26 Outlook (revisit later)

Not actionable on current toolchains; listed so the direction is recorded:

- **Static reflection**: could eventually replace hand-written `DataTree` serialization with generated member-wise code — the single biggest potential maintainability win in this codebase.
- **`std::simd`**: portable vectorization for sample-rate-critical DSP loops, replacing any hand-rolled or compiler-guessed vectorization.
- **Contracts**: pre/postconditions on DSP and threading primitives, turning documented invariants into checked ones.
- **`std::inplace_vector`**: fixed-capacity vectors for small bounded buffers (key queues, edge lists) without heap allocation.

## Explicitly Out of Scope

- **Modules**: migration cost dwarfs the benefit for this codebase size; toolchain support across all three CI images is uneven.
- **Coroutines**: no async framework exists to plug into; the threads-and-queues model does not need them.
- **Char-8-bit strings**: migrating the UTF-8 handling (`Utf8.h`, dialogs) to `char8_t` is churn with no behavior gain.
- **`std::jthread` / `stop_token`**: belongs with threading-model work, not a language pass; the hand-rolled terminate/join lifecycle is load-bearing and covered by the threading design doc.
- **Ranges in DSP hot loops**: allowed in glue code, but hot-path rewrites require benchmarks proving no regression — measure before converting anything sample-rate-critical.
- **Chrono timezones**: timezone database dependency with no in-app consumer.

## Implementation Plan

### Phase 0: Trial build at C++20

Flip `cxx_std_14` to `cxx_std_20` on a scratch branch and build all platforms via CI. Fix any breakers (expected: none, or vendored-source strictness issues). This validates the floor before any feature adoption. The `pngdecode` object library folds back into the normal sources once the floor is 20.

### Phase 1: Mechanical adoption

Single-purpose commits, each independently revertible: `std::clamp`, structured bindings, if-init, `<=>`, string predicates, designated initializers, inline variables, `nodiscard`. No behavior change by construction; verify with the existing suites plus a warning check.

### Phase 2: Type-level adoption

`string_view` in parsers, `optional` for nullable queries, `filesystem` for paths, `from_chars`/`to_chars` for numeric parsing, `if constexpr` simplification in `DataTree`. Each conversion pairs with focused tests (invalid input, round-trips, lifetime checks). One subsystem per commit.

### Phase 3: Span conversion

Convert `(pointer, size)` DSP/SDR interfaces to `std::span` one subsystem at a time, with benchmarks on sample-rate-critical paths. This is the highest-risk adoption phase; keep each commit narrow and run live device tests between commits.

### Phase 4: Deferred items

`std::format` once Ubuntu 22.04 leaves CI. Concepts and remaining minor items opportunistically. `DataElement`-to-`variant` is a redesign, not an adoption — treat as separate work if ever pursued.

### Phase 5: C++23 stage (future)

After phases 0–3 land and CI images cover the items: `std::expected` for fallible operations first, then range views and `mdspan` in DSP-adjacent code with benchmarks, then the mechanical items (`byteswap`, `to_underlying`). `std::println` comes last among I/O items per its toolchain gate. Same one-subsystem-per-commit discipline as phase 3.

## Files to Modify

| File | Action |
|------|--------|
| `CMakeLists.txt` | Standard flip; fold `pngdecode` back into normal sources |
| `src/util/StringUtil.cpp` | Replace `wstring_convert` usage |
| `src/util/DataTree.h` | Simplify specialization workaround |
| DSP/SDR sources | `span`, `clamp`, concepts, `<bit>`/`<numbers>` |
| Config/session/bookmark sources | `filesystem`, `optional`, `from_chars` |
| UI sources | Structured bindings, `<=>`, string predicates, `osyncstream` logging |

## Rollback Strategy

1. **Flag flip is one commit** — reverting it restores C++14; adoption commits on top only compile at 20, so revert in reverse order if ever needed.
2. **One feature area per commit** — each phase above lands as small commits ("Use std::clamp in meter ballistics"), individually revertible.
3. **Behavior-neutral phases first** — phases 0–1 change no behavior, so any regression bisects immediately to a phase 2–3 commit.
4. **Benchmark before and after phase 3** — record DSP throughput on a fixed workload; revert any span conversion that regresses.

## Verification Criteria

- Full build green on Windows, Linux, and macOS CI, plus the existing C++ and script suites passing.
- `StringUtil` conversion covered by round-trip tests; no new deprecation warnings.
- Filesystem path handling round-trips identically on all three platforms (session save/load, bookmark persistence).
- Numeric parsing rejects the same invalid inputs as before (dialog and config tests).
- No measurable DSP throughput regression on span-converted paths.
- No new compiler warnings introduced by adoption commits.
