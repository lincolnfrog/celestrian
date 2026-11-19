#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <vector>

#include "dsp/loudness.h"

namespace celestrian::master_report {

/**
 * THE REPORT (docs/mastering.md §2, §2a): what the offline meter read of
 * a piece of audio, and the three-tier verdict on it —
 *
 *   FAULT    it damages the sound or gets a file rejected: a peak that
 *            will clip, clipped samples, DC, a format no distributor
 *            takes. "Do not upload."
 *   WARNING  it is not great: the low end against the balance, presence,
 *            squashed dynamics, quiet parts a noisy room will cover, a
 *            peak over the streaming ceiling, level lost in mono. One of
 *            them is the CAR's (what a cabin and road noise will do).
 *   INFO     what each service will do to the level. A loudness target
 *            is where a service normalizes to, not a rule.
 *
 * The balance is the BUILT-IN one (ToneBands' slope) until profiles
 * exist (mastering.md §3, phase M3). Every threshold below is a first
 * tuning, to be set against real masters by ear.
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
/** Over this a peak clips outright: a fault. */
inline constexpr float kClipDbtp = 0.0f;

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
