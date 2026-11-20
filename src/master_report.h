#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <array>
#include <vector>

#include "dsp/loudness.h"

namespace celestrian::master_report {

/**
 * THE REPORT (docs/mastering.md §2, §2a): what the offline meter read of
 * a piece of audio, and the three-tier verdict on it —
 *
 *   FAULT    it damages the sound or gets a file rejected: clipped
 *            samples, DC, a format no distributor takes. "Do not upload."
 *   WARNING  it is not great: a band of the tonal balance outside the
 *            reference's own range, squashed dynamics, quiet parts a
 *            noisy room will cover, a true peak over full scale or over
 *            the streaming ceiling, level lost in mono. One of them is
 *            the CAR's (what a cabin and road noise will do).
 *   INFO     what each service will do to the level. A loudness target
 *            is where a service normalizes to, not a rule.
 *
 * THE REFERENCE (ruled 2026-11-19): Random Access Memories is the gold
 * standard for all Celestrian music. A piece's tonal SHAPE is read
 * against the reference's median song (LoudnessMeter::referenceShapeDb;
 * the piece's overall offset out as the average of its middle three
 * bands, so no band is the yardstick), and a band warns when it lies
 * OUTSIDE THE RANGE THE
 * REFERENCE'S OWN SONGS SPAN (`kReferenceRange`): no song of the
 * reference warns for its balance or its range. It does warn for its peaks (up to +0.4 dBTP), which is
 * why a peak over full scale is a warning and not a fault. Learned
 * profiles are phase M3 (mastering.md §3); the other dynamics
 * thresholds are still first tunings.
 *
 * Message thread: reading a file allocates and takes its time.
 */

/** One line of the verdict: a stable code for the UI and tests, and
 * the sentence a person reads. */
struct Finding {
  juce::String code;
  juce::String text;
  bool car = false;  // the Car check's line
};

/** What one service will do to the level, dB (negative = turned down). */
struct ServiceLine {
  juce::String name;
  float target = 0.0f;  // LUFS it normalizes to
  float change = 0.0f;
  juce::String text;
};

struct Verdict {
  /** "fault", "warn", "good" — or "unread" when there was too little
   * sound to judge (under 400 ms, or silence). */
  juce::String tier;
  std::vector<Finding> faults, warnings;
  std::vector<ServiceLine> services;
};

/** What is known of the file a reading came from; all optional. */
struct FileFacts {
  juce::String name, path, format;
  int bit_depth = 0;  // 0 = not a file / unknown
};

// The thresholds a test or a doc may want by name.
/** The streaming ceiling, dBTP: over it is a warning. */
inline constexpr float kCeilingDbtp = -1.0f;
/** Full scale, dBTP: a true peak over it is the stronger warning (a
 * player or a lossy encoder may clip it). The FAULT is clipped samples. */
inline constexpr float kClipDbtp = 0.0f;

/** The lowest and the highest a band reads over the reference's 13
 * songs, dB (LoudnessReading::band_db: the song's shape against the
 * reference's median song, no band the yardstick; ToneBands' order;
 * measured 2026-11-19). A band outside it warns — the mids too. Eight
 * different songs set these ten limits. */
struct BandRange {
  float low, high;
};
inline constexpr std::array<BandRange, dsp::ToneBands::kCount> kReferenceRange = {{
    {-1.8f, 1.5f},  // sub: under 80 Hz
    {-7.4f, 1.5f},  // low: 80–300 Hz
    {-2.9f, 3.5f},  // mid: 300 Hz–2 kHz
    {-5.2f, 2.3f},  // presence: 2–7 kHz
    {-4.2f, 3.0f},  // air: over 7 kHz
}};
/** The reference's widest song, LU (loudness range): wider warns. */
inline constexpr float kWideRangeLu = 13.9f;

Verdict judge(const dsp::LoudnessReading& reading, const FileFacts& facts = {});

/** The report as the bridge publishes it (ui/js/protocol.js
 * `getAudioReport`): the reading's numbers, the file's facts and the
 * verdict. `ok` is true. */
juce::var toVar(const dsp::LoudnessReading& reading, const FileFacts& facts);

/** The report of `length` frames of `audio` from `start` (its first two
 * channels) at `sample_rate`. */
juce::var reportOfBuffer(const juce::AudioBuffer<float>& audio, int start,
                         int length, double sample_rate,
                         const FileFacts& facts);

/** The report of an audio file (any format the import reads); `false`
 * when it cannot be opened or decoded. */
juce::var reportOfFile(const juce::File& file);

/** The audio files in `picked`, folders opened one level deep, sorted
 * by path: what a "report on these" request covers. */
juce::StringArray audioFilesIn(const juce::Array<juce::File>& picked);

/** One line per report for a terminal: the numbers, then each finding. */
juce::String toText(const juce::var& report);

}  // namespace celestrian::master_report
