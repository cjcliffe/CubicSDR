# CW (Morse) Decoding and Display

Decode Morse code in the CW demodulator and stream the decoded
text through the per-demodulator text sink into the pinned popups
and history dialog built for the RDS epic.

## Background

`ModemCW::demodulate` resamples the narrow input IQ up to the
audio rate, mixes by the sidetone offset, takes the real part via
a Hilbert stage, applies (usually automatic) gain, and emits mono
audio. The decoder taps that audio before gain is applied, so it
never sees AGC or volume changes; its adaptive trackers handle the
wide pre-gain level range instead.

Display needs no new UI: the pinned popups already show sink
content per demodulator, and the history dialog already tails and
copies it. The modem writes a live card plus finished lines.

The decoder engine arrived via an external contribution; the
integration work on top hardens its timing against hand-keyed
fists, adds prosigns, verifies noise robustness, and fixes the
settings display. A head-to-head run of both candidate engines
against recorded off-air copy and a Morse-simulator recording
picked this engine for its copy quality.

## Decoder

Pure-C++ streaming decoder in the style of `RdsDsp.h`. The
unit-test build links no liquid-dsp, so the model takes
caller-supplied audio samples and the modem wiring only chooses
which buffer to tap.

- Tone detection: the audio is downmixed at the sidetone and run
  through a moving-average envelope window, whose level feeds an
  adaptive noise tracker with outlier rejection and an adaptive
  peak that also follows fades downward. Key-down needs the
  level above an absolute floor, several times the noise, and
  past a hysteresis fraction of the noise-to-peak span.
- Timing: key-down and key-up lengths are counted in samples.
  Dropouts too short to be gaps merge back into the mark, and
  marks too short to be elements count as silence. A character
  emits once the following silence passes two and a half dots,
  since hand-key intra-character spacing stretches well past the
  textbook unit; a word space emits past five.
- Speed: automatic by default, from recent mark lengths split
  into dot and dash clusters at the largest ratio step, with the
  dot fitted to both clusters and degenerate all-alike streams
  resolved by gap vote. Manual mode uses the set speed as the
  dot. Small per-edge smoothing follows fist wobble; a
  mid-stream speed change costs a few characters of re-lock.
- Presence: in automatic mode marks only classify while recent
  keying duty over a few seconds clears a threshold, so pumped
  or bursty static never acquires; manual mode decodes
  unconditionally.
- Table: letters, digits, wide punctuation, and the `<SK>` and
  `<KN>` prosigns; unlisted sequences emit a placeholder.

## Modem wiring

- `ModemCW::demodulate` feeds the pre-gain mono audio through the
  decoder inside the existing per-block loop. Each decoded
  character extends a short recent tail shown in a live card
  titled with the manual or estimated WPM; finished lines go to
  the sink with `writeLine` and accumulate in history. Cards skip
  history by configuration.
- The sink keeps CW text across retunes while still bumping its
  generation so the decoder restarts; RDS keeps clearing as
  before.
- Settings following the existing patterns: a decode toggle, an
  auto-speed toggle, and a manual WPM value that also seeds
  automatic mode. Displayed values read live modem state.
- Decoder text state lives in the modem rather than the kit, so
  a kit rebuild on a rate change keeps the text on screen.

## Demodulator view

The demodulator spectrum and waterfall track the demodulator
bandwidth with a floor low enough that narrow modes fill a
useful fraction of the view for fine tuning.

## Verification

Doctest suite over synthesized keying: full-charset audio
round-trip, manual and automatic speeds across the hand-keying
range, speed changes mid-stream, stretched intra-character gaps,
jitter, mistuning, fading, pumped and bursty noise silence,
steady-carrier silence, chunk-split invariance, reset semantics,
and a second sample rate.

## Files

- `CwDecoder.h`: the streaming decoder model.
- `CwSynth.h`, `test_CwDecoder.cpp`: keying synthesizer and suite.
- `ModemCW` demodulate path and settings; test registration.
- `ModemTextSink.h`: card-history and retune options.
- `DemodulatorInstance::setFrequency` retune path.

## Risks

- Poorly spaced or heavily chirped fists track badly under any
  fixed timing model; the manual WPM override covers the worst
  cases.
- A second signal landing on the beep inside a wide channel
  still fights the keying; decode quality is best at narrow
  Morse bandwidths.
- The duty gate means very weak or sparse keying may not acquire
  in automatic mode; manual mode decodes regardless.
- Speed changes cost a few characters of re-lock by design.

## Rollback

Reverting the modem wiring restores prior behavior while keeping
the tested model. The decode toggle provides a runtime off-switch
without rebuilding.

## Decided

- Display surface: live card with WPM title plus finished lines
  through the existing sink, popup, and history; no new UI.
  Popup windows carry per-demod identities so concurrent text
  popups render separately, stagger vertically when they would
  overlap, and size their text near the bookmark font.
- Tap point: pre-gain mono audio, immune to AGC and volume.
- Pure-C++ model under test; liquid-dsp stays in the modem.
- CW text survives retune; the decoder restarts.
