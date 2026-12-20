# FM Stereo RDS Decoding and Display

Decode the RDS (Radio Data System) subcarrier in the FMS demodulator
and show the decoded station data (program service name, radiotext,
program ID) in the UI.

## Background

`ModemFMStereo::demodulate` produces multiplex (MPX) audio at the
demodulator channel rate (default 200 kHz) via liquid-dsp `freqdem`,
then recovers stereo using a 19 kHz pilot PLL (`stereoPilot` NCO in
`ModemKitFMStereo`). RDS rides a 57 kHz subcarrier locked to three
times the pilot, as differentially encoded BPSK at 1187.5 bps. The
default channel rate covers 57 kHz, but the FMS floor admits lower
rates, so decode must gate on rate (Unit 4). Tripling the existing
pilot reference yields a coherent RDS carrier without a second PLL.

RDS framing: 26-bit blocks (16 data + 10-bit CRC with offset word),
four blocks per group. Group type 0 carries the program service (PS)
name and AF/DI flags; group type 2 carries radiotext; every group
carries the PI code in block 1.

Demodulator-to-UI data flow already has a precedent: digital modems
receive a `ModemDigitalOutput` sink via `ModemDigital::setOutput`
and push strings through `write` into the overlay backed by
`DigitalConsoleState`. That whole path is compiled only under
`ENABLE_DIGITAL_LAB`. This epic generalizes it: an unconditional
per-demod text sink any modem can write to, with pinned popups as
the display.

## Units

### Unit 1: RDS DSP helpers (model-first)

Pure, unit-tested DSP in the style of `StereoDsp.h`. The unit-test
build links no liquid-dsp (`tests/CMakeLists.txt`), so everything
tested here must be plain C++; liquid-dsp objects live only in the
thin modem wiring of Unit 3.

- Biphase decode: integrate-and-dump over the 2375 Hz biphase
  halves with a pure sample-timing loop at 1187.5 bps; slicer to
  soft/hard bits with a lock/quality metric for the UI (sync state,
  recent block-error ratio). Pure Mueller-Muller/Gardner math over
  caller-supplied samples keeps this testable; `symsync_rrrf` stays
  a fallback if lock proves flaky on real signals.
- Differential decode of the sliced stream to raw bits.
- 57 kHz recovery stays in the modem (Unit 4): bandpass the
  analytic MPX with a complex `iirfilt` stage mirroring the pilot
  filter, then a decision-directed Costas loop (`nco_crcf` PLL)
  for the BPSK carrier, mixing down to real baseband for the pure
  helpers. Tripling the pilot was considered but carries a
  three-fold phase ambiguity differential decoding cannot
  resolve; the Costas loop leaves only 0/180 degrees, which it
  can. `LIQUID_MODEM_BPSK` adds nothing over a manual real-axis
  slicer here. Liquid's PLL frequency state is unclamped, so the
  NCO is re-centered on 57 kHz at every block when it strays and
  on every decoder reset, or off-tune noise walks it out of
  pull-in range permanently.

Verification: doctest suites (`tests/test_RdsDsp.cpp`,
`tests/test_RdsFraming.cpp`, registered in `tests/CMakeLists.txt`)
with synthetic 57 kHz waveforms at known phases and rates,
covering lock, carrier phase flips, symbol-timing offsets, and
unlocked/no-subcarrier input producing no bits.

### Unit 2: Block sync and group decoding

- Correlate the 26-bit block sync using the offset words; check
  each block against the RDS shortened cyclic syndrome
  (hand-rolled: liquid-dsp `crc`/`packetizer` do not do offset-word
  block sync). Acquisition requires raw offset matches (trial
  correction in HUNT would lock onto noise); acquisition needs
  four consecutive good blocks, and once synced every four-block
  group emits with a per-block validity mask (A and B must be
  valid, C and D coast through fades), with short-burst trial
  correction (default double-bit) repairing weak blocks and a
  short run of bad groups dropping back to HUNT.
- Assemble four-block groups; decode group 0A/0B (PS segments, AF,
  DI/TA/TP flags) and 2A/2B (radiotext segments with A/B flag
  handling); PI from every group; program type from group 0.
- Wider coverage: group 4A clock-time/date, AF list assembly from
  group 0A, EON references, and open-data passthrough with per-group
  counters for the display.
- Per-demod RDS accumulation (PS segments, radiotext segments,
  PI, PTY, flags, clock-time, AF list, sync/lock state, group
  counters) owned by the FMS kit; reset on retune and modem
  rebuild. The kit renders completed fields into the Unit 3 output
  sink rather than exposing RDS state itself, so the display path
  stays modem-agnostic.

- Character mapping covers ASCII printable with fallback for
  the rest; the full RDS charset table is future work, as are
  region-aware PTY names (the code stays numeric until then).

Verification: doctest cases feeding scripted bit streams (clean,
single-error, uncorrectable, truncated groups, A/B flag flips).

### Unit 3: General demodulator text output

- Unconditional per-demodulator text sink any modem can write to,
  generalizing `ModemDigitalOutput`: inject the sink into the modem
  (the `ModemDigital::setOutput` pattern, lifted to the modem base
  so analog modems qualify), owned per `DemodulatorInstance` and
  created on demand as today. Thread-safe append behind a small
  mutex on the `linesBusy` precedent.
- The sink carries streaming lines (existing console semantics,
  for digital modems) and one structured card at a time
  (title/body/detail rows, for the pinned popup); content presence
  drives popup visibility in Unit 5. Cleared on retune, modem
  change, and demodulator teardown. No persistence: output is live
  data and dies with the demod.
- Each modem configures its sink: a maximum retained streaming
  line count (oldest lines age out past the cap; a card is one
  atomic unit and always shows whole), and a clear-before-write
  mode for updates that are each one fresh set of data (the RDS
  card case) rather than an appended stream.
- Each modem also configures whether the sink keeps history: when
  allowed, writes are retained within a modem-configured history
  cap for the Unit 5 history dialog, independent of how many lines
  the popup shows. History appends only on content change, so
  clear-before-write cards do not flood it with duplicates.

Verification: doctest suite for cap aging, clear-before-write,
history dedupe and caps, and clear triggers.

### Unit 4: FMS RDS wiring

- FMS implements RDS within itself: `ModemFMStereo::demodulate`
  taps the analytic MPX inside the existing stereo loop (exact
  sample alignment, no second pass), bandpasses 57 kHz and runs a
  Costas loop with new kit-owned liquid-dsp stages, feeds real
  baseband through the Unit 1/2 decoder, and renders completed
  fields (PS title, radiotext body, PI/PTY/clock-time rows) into
  the sink in clear-before-write mode with history allowed.
- The FMS channel floor (`checkSampleRate`) admits 100 kHz, below
  the 57 kHz Nyquist need: gate RDS decode on channel rate at or
  above 128 kHz (the redsea minimum), writing a rate-too-low note
  instead of decoding garbage.
- Gate the extra DSP behind a three-way FMS modem setting
  (Off/On/Detailed, default On), following the existing `demph`
  setting pattern in `ModemFMStereo::getSettings`/`writeSetting`:
  On shows the program-service title and radiotext body,
  Detailed adds the PI/PTY/clock/AF/EON/status rows.

Verification: live run with an RTL-SDR on a local FM broadcast
station; PS/radiotext populate within seconds; retune clears the
popup; CPU cost checked via frame stats against the pre-change
baseline. The lab-gated digital console keeps working unchanged;
migrating it onto the pinned popups is out of scope.

### Unit 5: Pinned popups and history

- One floating popup per demodulator with sink content, sharing
  the hover toast's box metrics (factor the sizing/box drawing out
  of `ShellCanvas::drawToast` into a helper both use, so the two
  cannot drift): rounded, translucent dark box, title/body rows,
  fade-in on appear only, steady updates after. Neither singleton
  nor dwell-gated: each popup belongs to its demod, appears when
  the demod first writes, and shows while content remains.
- Anchor above the demodulator label stack at the bottom of the
  main waterfall (the spectrum draws no demod labels, so popups
  live on the waterfall only; the demod view is out of scope): the
  marker geometry (`DemodMarkers::markerGeometry`) already maps
  demod frequency to view x each frame, so the popup tracks pans,
  zooms, and retunes exactly like the marker and label. Hidden
  while its demod is outside the view rather than clamped to an
  edge; clamped horizontally only while visible.
- Content: the sink's structured card when the modem wrote one,
  else the tailed streaming lines; snapshot-driven updates with no
  per-frame allocation in steady state.
- Popup clicks are consumed by the popup: they must not fall
  through to waterfall click-place/drag, and hovering a popup
  suppresses the dwell hover tip beneath it. Clicking a popup
  whose modem allows history opens a modeless, live-tailed history
  dialog (one per demod; re-click focuses) with the full retained
  output in selectable, copyable text, following the shell overlay
  conventions.
- A View-menu toggle mirroring Show Tips gates all popups for
  crowded multi-demod sessions. Overlap staggering for adjacent
  demods and per-popup dismiss are refinements once live RDS shows
  the density.
- This per-demod pinned placement is the general mechanism future
  parallel decoders (CW and others) will share: decoded output
  rides with its frequency instead of living in popups the user
  must manage.

Verification: live run with several FMS demods; popups appear on
first decode, track their demods, hide off-view, and never
click-through to waterfall placement; history opens, tails, and
copies; the toggle hides everything; no per-frame allocations in
the steady state.

## Files

- New: RDS DSP helpers, RDS framing/group decoders, general text
  sink, doctest suites for Units 1-3, pinned popups and history
  dialog.
- Touched: `Modem` base (`setOutput` lift), `ModemFMStereo`
  kit/demodulate path and settings, `DemodulatorInstance` sink
  ownership and clear triggers, `ShellCanvas::drawToast` (shared
  box helper), waterfall popup layer and hit-testing, View menu
  toggle.

## Risks

- Weak-signal RDS decode quality depends on pilot PLL stability;
  the blender already measures pilot power and can gate the RDS
  path on the same metric.
- Non-standard group types and incorrect broadcaster data are
  common; decoders must tolerate unknown groups and inconsistent
  segments without corrupting displayed text.
- Per-demod state must be sized for many simultaneous demods; keep
  the state small and the DSP allocation-free in steady state.
- Popup click handling sits in front of waterfall click-place;
  hit-test ordering must be exact or demod placement breaks.

## Rollback

Each unit lands separately; reverting Units 3-5 restores prior
behavior while keeping the tested models. The DSP gate setting
and the popup toggle provide runtime off-switches without
rebuilding.

## Decided

- Display surface: toast-styled popups pinned per demodulator
  above the waterfall label, as the general frequency-pinned
  placement shared with future decoders.
- Scope: PS + radiotext + PI/PTY plus wider groups (AF lists,
  clock-time, EON, open data).
- FMS only; mono FM has no pilot reference for a coherent carrier.
