/**
 * THE POCKET RIG (docs/pocket.md §9, Phase P0): the measurement and the
 * choice of src/dsp/pocket.h run offline over the owner's real kit
 * takes, so picks can be judged by ear and the starting values tuned
 * before anything is in the app. No engine, no graph, no bridge: the
 * pure module, a WAV reader and the survey's JSON.
 *
 *   CelestrianPocketRig --survey <pocket_survey.json> --out <folder>
 *                       [--only <project>] [--cells] [--no-wavs]
 *                       [--set <starting value>=<number> ...]
 *
 * --set tries a starting value of pocket::Tuning by its field name
 * (blur_ms, splice_toll, …) without a build; such a run is a TRIAL: its
 * files are named v<version>-trial and say what was set.
 *
 * The survey is what `node scripts/pocket_survey.mjs <projects> --json
 * <file>` writes. The rig takes every drum-kit example drawn over an
 * existing Q — a group of drum mics recorded as one take a whole number
 * of Qs long, storing a region shorter than the take that is switched
 * on and under no other group's region — and for each:
 *
 *   1. folds each member WAV to mono and sums them as the kit is heard
 *      — each mic at its own gain, polarity and alignment, the muted
 *      ones left out (a survey that carries none of these sums them as
 *      they are): the signal. The mics' own effects are not heard;
 *   2. measures it — a take that holds no groove is left as played: its
 *      record says what it was refused by, and nothing below is done;
 *   3. chooses the top candidates at the length that lands the loop in
 *      15–20 s (Q-P11), and at the owner's own region length;
 *   4. scores the owner's stored region by the same costs — each piece
 *      snapped to the nearest Q lines when it starts off them (Q-P10) —
 *      and finds where it stands among Pocket's loops of that length;
 *   5. writes the owner's region, Pocket's best at that length and
 *      Pocket's best at 15–20 s as WAVs, each looped twice so the wrap is
 *      heard, every seam smoothed as the engine's seam fade smooths it
 *      (kernel.md §2) and the file itself faded in and out. The owner's
 *      region is heard as the app plays it, in place: begun at the Q line
 *      inside it and wrapped round, wherever its edges lie. The first two
 *      are named A and B by a coin tossed afresh for every run, and the
 *      key is kept apart from them.
 *
 * It writes, under --out, every file named by the measurement's version
 * and the run's stamp: scoreboard_v<version>_<stamp>.json, summary_…txt
 * (a table of one line per example, then each example's detail),
 * blind_key_….txt, and the WAVs in wavs_…/ (none with --no-wavs). With
 * --cells, one table per example of every cell's numbers in cells_…/.
 *
 * Times are processor time (the budget of pocket.md §3.8 is judged on a
 * Release build): a busy machine does not count against the measurement.
 * A take's time is brought to the budget's six minutes at the same Q:
 * what holds every cell against every other by the square of the
 * lengths' ratio, the rest by the ratio.
 *
 * The projects are read, never written: only the survey's JSON and the
 * member WAVs it names are opened, for reading.
 */

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "../dsp/pocket.h"

namespace {

namespace pocket = celestrian::dsp::pocket;

constexpr int kCandidateCount = 3;
constexpr int kLoopPasses = 2;
/** The engine's seam fade (kernel.md §2). */
constexpr double kSeamFadeMs = 4.0;
/** Every WAV of an example is written at one gain: the take's peak here. */
constexpr float kPeakLevel = 0.89f;
/** The budget of pocket.md §3.8 is for a take this long of this many
 * mics. */
constexpr double kBudgetSeconds = 360.0;
constexpr int kBudgetMics = 8;
constexpr double kBudgetMs = 250.0;

struct Options {
  juce::File survey;
  juce::File out;
  juce::String only;
  bool cells = false;
  bool wavs = true;
  /** --set name=value, in order: starting values tried without a build. */
  juce::StringPairArray overrides;
};

/** Sets the Tuning field called `name`; false when there is none. Every
 * field a listening session is likely to turn is here by its own name
 * (a field with a value per band by its name and the band's). */
bool setTuning(pocket::Tuning& tuning, const juce::String& name,
               double value) {
  const std::pair<const char*, double*> fields[] = {
      {"low_band_bottom_hz", &tuning.low_band_bottom_hz},
      {"hit_minimum_rise", &tuning.hit_minimum_rise},
      {"hit_hold_release_db_per_second_low",
       &tuning.hit_hold_release_db_per_second[pocket::kLowBand]},
      {"hit_hold_release_db_per_second_mid",
       &tuning.hit_hold_release_db_per_second[pocket::kMidBand]},
      {"hit_hold_release_db_per_second_high",
       &tuning.hit_hold_release_db_per_second[pocket::kHighBand]},
      {"hit_spacing_ms", &tuning.hit_spacing_ms},
      {"level_knee_db", &tuning.level_knee_db},
      {"blur_ms", &tuning.blur_ms},
      {"ring_stroke_ms", &tuning.ring_stroke_ms},
      {"ring_window_ms", &tuning.ring_window_ms},
      {"ring_floor_db", &tuning.ring_floor_db},
      {"ring_same_db", &tuning.ring_same_db},
      {"ring_apart_db", &tuning.ring_apart_db},
      {"ring_between_share", &tuning.ring_between_share},
      {"alike", &tuning.alike},
      {"same_place_likeness", &tuning.same_place_likeness},
      {"best_likeness_percentile", &tuning.best_likeness_percentile},
      {"pattern_tolerance", &tuning.pattern_tolerance},
      {"groove_over_chance", &tuning.groove_over_chance},
      {"succession_share", &tuning.succession_share},
      {"other_sound_turn", &tuning.other_sound_turn},
      {"lean_search_ms", &tuning.lean_search_ms},
      {"usual_place_share", &tuning.usual_place_share},
      {"usual_place_spacing_ms", &tuning.usual_place_spacing_ms},
      {"seam_lean_span_ms", &tuning.seam_lean_span_ms},
      {"lean_weight", &tuning.lean_weight},
      {"scatter_weight", &tuning.scatter_weight},
      {"level_weight", &tuning.level_weight},
      {"unlikeness_weight", &tuning.unlikeness_weight},
      {"lead_longest_ms", &tuning.lead_longest_ms},
      {"attack_ms", &tuning.attack_ms},
      {"ringing_step_db", &tuning.ringing_step_db},
      {"ringing_window_ms", &tuning.ringing_window_ms},
      {"ringing_floor_db", &tuning.ringing_floor_db},
      {"lean_step_ms", &tuning.lean_step_ms},
      {"sliced_hit_cost", &tuning.sliced_hit_cost},
      {"ringing_weight", &tuning.ringing_weight},
      {"lean_step_weight", &tuning.lean_step_weight},
      {"quiet_weight", &tuning.quiet_weight},
      {"jump_unlikeness_weight", &tuning.jump_unlikeness_weight},
      {"splice_toll", &tuning.splice_toll},
      {"company_toll", &tuning.company_toll},
      {"clean_spread_ms", &tuning.clean_spread_ms},
      {"loop_shortest_seconds", &tuning.loop_shortest_seconds},
      {"loop_longest_seconds", &tuning.loop_longest_seconds},
  };
  for (const auto& field : fields) {
    if (name == field.first) {
      *field.second = value;
      return true;
    }
  }
  return false;
}

/** One mic of a kit, as the session plays it. */
struct Member {
  juce::File file;
  /** Linear. */
  float gain = 1.0f;
  bool muted = false;
  /** The mic reads its take this many samples on (mic_align.md §2). */
  int64_t align = 0;
  bool flipped = false;
};

/** One kit example of the survey. */
struct Example {
  juce::String project;
  juce::String unit_id;
  juce::String unit_name;
  bool muted = false;
  double sample_rate = 0.0;
  int64_t quantum = 0;
  int64_t frames = 0;
  /** The owner's stored region, in samples: its pieces, rising. */
  std::vector<pocket::Piece> region;
  int64_t region_frames = 0;
  /** How many Qs the loops the take was played against take to come
   * round; 1 when the survey does not say. */
  int company_cells = 1;
  /** Whether the survey says how the mics are mixed. */
  bool has_mix = false;
  std::vector<Member> members;
};

using Clock = std::chrono::steady_clock;

double millisecondsSince(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start)
      .count();
}

/** Processor time of this process, in ms: what a stretch of work took
 * of the processor, whatever else the machine was doing. The rig works
 * on one thread, so it is that thread's. */
double processorMs() {
  return 1000.0 * (double)std::clock() / (double)CLOCKS_PER_SEC;
}

/** `value` with exactly `places` decimals. */
juce::String fixed(double value, int places) {
  return places > 0 ? juce::String(value, places)
                    : juce::String((juce::int64)std::llround(value));
}

/** The kit examples drawn over an existing Q: a drum group stored with
 * a region shorter than its take — switched on, and under no other
 * group's region, so that it is what is heard — the take a whole number
 * of Qs. */
std::vector<Example> examplesOf(const juce::var& survey,
                                const juce::String& only) {
  std::vector<Example> examples;
  const juce::File folder(survey.getProperty("folder", "").toString());
  const juce::var projects = survey.getProperty("projects", juce::var());
  if (!projects.isArray()) return examples;
  for (const juce::var& project : *projects.getArray()) {
    const juce::String name = project.getProperty("name", "").toString();
    if (only.isNotEmpty() && name != only) continue;
    const int64_t quantum =
        (int64_t)std::llround((double)project.getProperty("quantum", 0.0));
    const juce::var units = project.getProperty("units", juce::var());
    if (quantum <= 0 || !units.isArray()) continue;
    for (const juce::var& unit : *units.getArray()) {
      if (unit.getProperty("kind", "").toString() != "group" ||
          !(bool)unit.getProperty("drums", false) ||
          !(bool)unit.getProperty("chosen", false) ||
          (bool)unit.getProperty("regionBypassed", false) ||
          (bool)unit.getProperty("regionUnderAncestor", false)) {
        continue;
      }
      Example example;
      example.project = name;
      example.unit_id = unit.getProperty("id", "").toString();
      example.unit_name = unit.getProperty("name", "").toString();
      example.muted = (bool)unit.getProperty("muted", false);
      example.sample_rate = (double)unit.getProperty("rate", 0.0);
      example.quantum = quantum;
      example.frames =
          (int64_t)std::llround((double)unit.getProperty("frames", 0.0));
      // Over an existing Q a take ends on a Q line (recording.md); a
      // first take ends at the press and is the case of pocket.md §4.
      if (example.frames <= 0 || example.frames % quantum != 0) continue;
      const juce::var region = unit.getProperty("region", juce::var());
      if (!region.isArray() || region.size() == 0) continue;
      bool rising = true;
      for (int index = 0; index < region.size(); ++index) {
        const pocket::Piece piece = {
            (int64_t)std::llround((double)region[index][0]),
            (int64_t)std::llround((double)region[index][1])};
        rising = rising && piece.end > piece.start && piece.start >= 0 &&
                 piece.end <= example.frames &&
                 (example.region.empty() ||
                  piece.start >= example.region.back().end);
        example.region.push_back(piece);
      }
      if (!rising) continue;
      example.region_frames = (int64_t)std::llround(
          (double)unit.getProperty("regionFrames", 0.0));
      const double company = (double)unit.getProperty("companyQ", 1.0);
      if (company >= 1.0 && std::abs(company - std::round(company)) < 1.0e-6) {
        example.company_cells = (int)std::llround(company);
      }
      const bool aligned = !(bool)unit.getProperty("alignBypassed", false);
      const juce::var members = unit.getProperty("members", juce::var());
      if (!members.isArray()) continue;
      for (const juce::var& record : *members.getArray()) {
        const juce::String file = record.getProperty("file", "").toString();
        if (file.isEmpty()) continue;
        Member member;
        member.file = folder.getChildFile(name).getChildFile(file);
        example.has_mix = example.has_mix || record.hasProperty("gain");
        member.gain = (float)(double)record.getProperty("gain", 1.0);
        member.muted = (bool)record.getProperty("muted", false);
        if (aligned) {
          member.align =
              (int64_t)std::llround((double)record.getProperty("align", 0.0));
          member.flipped = (bool)record.getProperty("polarity", false);
        }
        example.members.push_back(member);
      }
      examples.push_back(std::move(example));
    }
  }
  return examples;
}

/** The kit as one mono signal: each member that is heard folded to mono
 * (the mean of its channels) and summed at its own gain, polarity and
 * alignment — a mic reads its take `align` samples on, silence past the
 * take's ends. A kit with every mic muted is summed as if none were: it
 * is still what was played. `sum_ms` is the processor time of the
 * folding and summing alone, the files already in memory. */
bool loadKit(const Example& example, std::vector<float>& mono, int& channels,
             int& heard, double& sum_ms, juce::String& problem) {
  juce::WavAudioFormat format;
  bool any_unmuted = false;
  for (const Member& member : example.members) {
    any_unmuted = any_unmuted || !member.muted;
  }
  std::vector<const Member*> members;
  std::vector<juce::AudioBuffer<float>> buffers;
  channels = 0;
  for (const Member& member : example.members) {
    if (member.muted && any_unmuted) continue;
    std::unique_ptr<juce::AudioFormatReader> reader(
        format.createReaderFor(new juce::FileInputStream(member.file), true));
    if (reader == nullptr) {
      problem = "unreadable: " + member.file.getFullPathName();
      return false;
    }
    if (reader->lengthInSamples != example.frames ||
        std::abs(reader->sampleRate - example.sample_rate) > 0.5) {
      problem =
          "not the take the survey describes: " + member.file.getFileName();
      return false;
    }
    juce::AudioBuffer<float> buffer((int)reader->numChannels,
                                    (int)reader->lengthInSamples);
    if (!reader->read(&buffer, 0, (int)reader->lengthInSamples, 0, true,
                      true)) {
      problem = "unreadable: " + member.file.getFullPathName();
      return false;
    }
    channels += buffer.getNumChannels();
    buffers.push_back(std::move(buffer));
    members.push_back(&member);
  }
  heard = (int)buffers.size();
  if (buffers.empty()) {
    problem = "no member WAVs";
    return false;
  }
  const double start = processorMs();
  mono.assign((size_t)example.frames, 0.0f);
  const int64_t frames = example.frames;
  for (size_t member = 0; member < buffers.size(); ++member) {
    const juce::AudioBuffer<float>& buffer = buffers[member];
    const float gain = (members[member]->flipped ? -1.0f : 1.0f) *
                       members[member]->gain /
                       (float)buffer.getNumChannels();
    // Output sample i reads the take at i + align.
    const int64_t align = members[member]->align;
    const int64_t first = std::max<int64_t>(0, -align);
    const int64_t last = std::min(frames, frames - align);
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
      const float* source = buffer.getReadPointer(channel);
      for (int64_t index = first; index < last; ++index) {
        mono[(size_t)index] += gain * source[index + align];
      }
    }
  }
  sum_ms = processorMs() - start;
  return true;
}

/** One coin per text, heads as often as tails, and no telling one text's
 * from another's: which of A and B is the owner's. */
bool coinOf(const juce::String& text) {
  constexpr uint64_t kFnvOffset = 14695981039346656037ull;
  constexpr uint64_t kFnvPrime = 1099511628211ull;
  constexpr uint64_t kMixer = 0xff51afd7ed558ccdull;
  constexpr int kMixShift = 33;
  uint64_t hash = kFnvOffset;
  for (const char byte : text.toStdString()) {
    hash = (hash ^ (uint64_t)(unsigned char)byte) * kFnvPrime;
  }
  hash ^= hash >> kMixShift;
  hash *= kMixer;
  hash ^= hash >> kMixShift;
  return (hash & 1u) != 0;
}

/** `pieces` played in order from `first` and round, `kLoopPasses` times,
 * every seam smoothed as the engine's seam fade smooths it (kernel.md
 * §2, ClipNode::applySeamFades), by the first of three ways its material
 * allows: where the take runs on past the outgoing piece, that tail is
 * crossed into the incoming AFTER the seam; else, where the take holds
 * material before the incoming piece, the outgoing is crossed into that
 * lead-in BEFORE the seam; else both sides dip. Two pieces that meet in
 * the take are no seam. The file itself starts and ends in silence: its
 * first piece fades in, and its last runs on and fades out — or fades
 * out where it ends, when the take ends with it. */
std::vector<float> renderLoop(const std::vector<float>& take,
                              const std::vector<pocket::Piece>& pieces,
                              size_t first, double sample_rate, float gain) {
  std::vector<float> out;
  if (pieces.empty()) return out;
  const int64_t size = (int64_t)take.size();
  const auto sampleAt = [&take, size](int64_t position) {
    return position >= 0 && position < size ? (double)take[(size_t)position]
                                            : 0.0;
  };
  int64_t fade = (int64_t)std::llround(kSeamFadeMs * sample_rate / 1000.0);
  const double pi = 3.14159265358979323846;
  /** How much of the incoming side is heard `index` samples into a fade
   * of `length`. */
  const auto ramp = [pi](int64_t index, int64_t length) {
    return 0.5 - 0.5 * std::cos(pi * ((double)index + 0.5) / (double)length);
  };
  /** A seam: where the incoming piece begins in the loop as played, and
   * the take positions on either side of it. */
  struct Join {
    int64_t at;
    int64_t outgoing_end;
    int64_t incoming_start;
  };
  std::vector<Join> joins;
  std::vector<double> played;
  int64_t outgoing_end = -1;
  for (int pass = 0; pass < kLoopPasses; ++pass) {
    for (size_t step = 0; step < pieces.size(); ++step) {
      const pocket::Piece& piece = pieces[(first + step) % pieces.size()];
      if (outgoing_end >= 0 && piece.start != outgoing_end) {
        joins.push_back({(int64_t)played.size(), outgoing_end, piece.start});
      }
      for (int64_t position = piece.start; position < piece.end; ++position) {
        played.push_back(sampleAt(position));
      }
      outgoing_end = piece.end;
    }
  }
  // No two fades meet: half the shortest run between two seams, or
  // between a seam and an edge of the file, bounds the fade. Two pieces
  // that meet in the take are one run, however short either is.
  int64_t run_start = 0;
  for (const Join& join : joins) {
    fade = std::min(fade, (join.at - run_start) / 2);
    run_start = join.at;
  }
  fade = std::min(fade, ((int64_t)played.size() - run_start) / 2);
  if (fade >= 2) {
    for (const Join& join : joins) {
      if (join.outgoing_end + fade <= size) {
        for (int64_t index = 0; index < fade; ++index) {
          const double share = ramp(index, fade);
          double& value = played[(size_t)(join.at + index)];
          value = share * value +
                  (1.0 - share) * sampleAt(join.outgoing_end + index);
        }
      } else if (join.incoming_start - fade >= 0) {
        for (int64_t index = 0; index < fade; ++index) {
          const double share = ramp(index, fade);
          double& value = played[(size_t)(join.at - fade + index)];
          value = (1.0 - share) * value +
                  share * sampleAt(join.incoming_start - fade + index);
        }
      } else {
        const int64_t half = fade / 2;
        for (int64_t index = 0; index < half; ++index) {
          const double share = ramp(index, half);
          played[(size_t)(join.at - half + index)] *= 1.0 - share;
          played[(size_t)(join.at + index)] *= share;
        }
      }
    }
    // The file's own edges: in from silence, and out to it.
    for (int64_t index = 0; index < fade; ++index) {
      played[(size_t)index] *= ramp(index, fade);
    }
    if (outgoing_end + fade <= size) {
      for (int64_t index = 0; index < fade; ++index) {
        played.push_back((1.0 - ramp(index, fade)) *
                         sampleAt(outgoing_end + index));
      }
    } else {
      const int64_t from = (int64_t)played.size() - fade;
      for (int64_t index = 0; index < fade; ++index) {
        played[(size_t)(from + index)] *= 1.0 - ramp(index, fade);
      }
    }
  }
  out.reserve(played.size());
  for (const double value : played) out.push_back(gain * (float)value);
  return out;
}

/** `pieces` as a loop heard from `lead` samples before a Q line: the same
 * pieces in the same order, begun that far before the first Q line that
 * falls inside them and wrapped round to there. A region plays in place
 * (timing.h, the render equation): for a take whose origin is on a Q
 * line and that is not re-timed, the take position that sounds on a Q
 * line of the song is a whole number of Qs, wherever the region's edges
 * lie. The lead is what the loop plays before that line — the region's
 * end, where the line is its start — so a file of it has faded in before
 * its first downbeat, as a pick's has, which is cut a lead before its
 * line. Pieces that hold no Q line come back as given. */
std::vector<pocket::Piece> fromQLine(const std::vector<pocket::Piece>& pieces,
                                     int64_t quantum, int64_t lead) {
  if (pieces.empty() || quantum <= 0 || pieces.front().start < 0) return pieces;
  int64_t length = 0;
  for (const pocket::Piece& piece : pieces) length += piece.end - piece.start;
  const int64_t into =
      (quantum - pieces.front().start % quantum) % quantum;
  if (into >= length) return pieces;
  // Where the loop is begun, counted along it from its first sample.
  const int64_t back = std::clamp<int64_t>(lead, 0, length - 1);
  const int64_t begin = ((into - back) % length + length) % length;
  if (begin == 0) return pieces;
  int64_t before = 0;
  for (size_t index = 0; index < pieces.size(); ++index) {
    const int64_t piece_length = pieces[index].end - pieces[index].start;
    if (begin < before + piece_length) {
      const int64_t at = pieces[index].start + (begin - before);
      const auto here = pieces.begin() + (std::ptrdiff_t)index;
      std::vector<pocket::Piece> out;
      out.push_back({at, pieces[index].end});
      out.insert(out.end(), here + 1, pieces.end());
      out.insert(out.end(), pieces.begin(), here);
      if (at > pieces[index].start) {
        out.push_back({pieces[index].start, at});
      }
      return out;
    }
    before += piece_length;
  }
  return pieces;
}

bool writeWav(const juce::File& file, const std::vector<float>& samples,
              double sample_rate) {
  file.deleteFile();
  auto stream = std::make_unique<juce::FileOutputStream>(file);
  if (!stream->openedOk()) return false;
  juce::WavAudioFormat format;
  std::unique_ptr<juce::AudioFormatWriter> writer(format.createWriterFor(
      stream.get(), sample_rate, 1, 24, juce::StringPairArray(), 0));
  if (writer == nullptr) return false;
  stream.release();  // the writer owns it now
  const float* channel = samples.data();
  return writer->writeFromFloatArrays(&channel, 1, (int)samples.size());
}

juce::var objectOf(std::initializer_list<std::pair<const char*, juce::var>> fields) {
  auto* object = new juce::DynamicObject();
  for (const auto& field : fields) object->setProperty(field.first, field.second);
  return juce::var(object);
}

juce::var cellsVar(const std::vector<int>& cells) {
  juce::Array<juce::var> list;
  for (const int cell : cells) list.add(cell);
  return juce::var(list);
}

juce::var candidateVar(const pocket::Measurement& measurement,
                       const pocket::Candidate& candidate) {
  juce::Array<juce::var> pieces;
  for (const pocket::Piece& piece : candidate.pieces) {
    juce::Array<juce::var> one;
    one.add((juce::int64)piece.start);
    one.add((juce::int64)piece.end);
    pieces.add(juce::var(one));
  }
  juce::Array<juce::var> seams;
  for (const pocket::Seam& seam : candidate.seams) {
    seams.add(objectOf({
        {"from", seam.from_cell},
        {"to", seam.to_cell},
        {"wrap", seam.wrap},
        {"leadMs", seam.lead_ms},
        {"leadSamples", (juce::int64)seam.lead},
        {"unlikeness", seam.unlikeness},
        {"sliced", seam.sliced},
        {"ringingStepDb", seam.ringing_step_db},
        {"ringingBand", seam.ringing_band},
        {"leanStepMs", seam.lean_step_ms},
        {"cost", seam.cost},
    }));
  }
  return objectOf({
      {"cells", cellsVar(candidate.cells)},
      {"pieces", juce::var(pieces)},
      {"topCell", candidate.top_cell},
      {"groove", candidate.groove},
      {"cost", candidate.cost},
      {"costPerCell",
       candidate.cells.empty() ? 0.0
                               : candidate.cost / (double)candidate.cells.size()},
      {"cellCost", candidate.cell_cost},
      {"seamCost", candidate.seam_cost},
      {"spreadMs", candidate.spread_ms},
      {"clean", candidate.clean},
      {"wholePatterns", candidate.whole_patterns},
      {"holdsUnchosenCell", candidate.holds_unchosen_cell},
      {"seams", juce::var(seams)},
      {"verdict",
       juce::String::fromUTF8(
           pocket::verdictOf(measurement, candidate).c_str())},
  });
}

/** "57–59 + 71", from a verdict: the text between "Pocket: " and " of". */
juce::String cellsText(const pocket::Measurement& measurement,
                       const pocket::Candidate& candidate) {
  const juce::String verdict = juce::String::fromUTF8(
      pocket::verdictOf(measurement, candidate).c_str());
  return verdict.fromFirstOccurrenceOf("Pocket: ", false, false)
      .upToFirstOccurrenceOf(" of ", false, false);
}

/** What the verdict says of the seams: its clauses after the cells, the
 * length and the spread. */
juce::String seamsText(const pocket::Measurement& measurement,
                       const pocket::Candidate& candidate) {
  constexpr int kClausesBefore = 3;
  const juce::String separator = juce::String::fromUTF8(" · ");
  juce::String rest = juce::String::fromUTF8(
      pocket::verdictOf(measurement, candidate).c_str());
  for (int clause = 0; clause < kClausesBefore; ++clause) {
    rest = rest.fromFirstOccurrenceOf(separator, false, false);
  }
  return rest;
}

/** "±7.3 ms". */
juce::String spreadText(const pocket::Candidate& candidate) {
  return juce::String::fromUTF8("±") + juce::String(candidate.spread_ms, 1) +
         " ms";
}

int sharedCells(const std::vector<int>& a, const std::vector<int>& b) {
  int shared = 0;
  for (const int cell : a) {
    if (std::find(b.begin(), b.end(), cell) != b.end()) ++shared;
  }
  return shared;
}

/** Every cell's numbers, for reading a take by eye. A take refused for
 * holding no groove has no cells to list: its table is what it was
 * refused by. */
juce::String cellTable(const pocket::Measurement& measurement) {
  juce::String text;
  text << "pattern " << measurement.pattern << "Q; mean likeness per tried "
       << "length:";
  for (int index = 0; index < pocket::kPatternLengthCount; ++index) {
    text << "  " << measurement.tuning.pattern_lengths[index] << ":"
         << fixed(measurement.pattern_likeness[index], 3);
  }
  text << "\na pattern apart the cells are "
       << fixed(measurement.pattern_mean_likeness, 3)
       << " alike; chance gives " << fixed(measurement.chance_likeness, 3)
       << (measurement.refusal == pocket::Refusal::NO_GROOVE
               ? "  -- NO GROOVE FOUND"
               : "")
       << "\n";
  // How alike two cells of the take are: every pair, and each cell with
  // the one a pattern on.
  std::vector<float> every_pair;
  std::vector<float> a_pattern_on;
  for (int a = 0; a < measurement.cell_count; ++a) {
    for (int b = a + 1; b < measurement.cell_count; ++b) {
      every_pair.push_back(measurement.likenessOf(a, b));
      if (b == a + measurement.pattern) {
        a_pattern_on.push_back(measurement.likenessOf(a, b));
      }
    }
  }
  const auto quantiles = [](std::vector<float> values) {
    juce::String out;
    std::sort(values.begin(), values.end());
    for (const double share : {0.1, 0.25, 0.5, 0.75, 0.9}) {
      if (values.empty()) break;
      out << " " << fixed(values[(size_t)(share * (double)(values.size() - 1))], 2);
    }
    return out;
  };
  text << "likeness at the 10/25/50/75/90th percentile: every pair"
       << quantiles(every_pair) << "; a pattern on" << quantiles(a_pattern_on)
       << "\n";
  int band_hits[pocket::kBandCount] = {};
  for (const pocket::Hit& hit : measurement.hits) ++band_hits[hit.band];
  text << "hits per cell: low "
       << fixed((double)band_hits[0] / measurement.cell_count, 1) << ", mid "
       << fixed((double)band_hits[1] / measurement.cell_count, 1) << ", high "
       << fixed((double)band_hits[2] / measurement.cell_count, 1) << "\n";
  for (int band = 0; band < pocket::kBandCount; ++band) {
    std::vector<float> weights;
    for (const pocket::Hit& hit : measurement.hits) {
      if (hit.band == band) weights.push_back((float)hit.weight);
    }
    text << "hit weights, band " << "lmh"[band] << ":" << quantiles(weights)
         << "\n";
  }
  for (int band = 0; band < pocket::kBandCount; ++band) {
    const pocket::Sounds& sounds = measurement.sounds[band];
    text << "ring, band " << "lmh"[band] << ": ";
    if (sounds.turn > 0.0) {
      text << "two sounds, at " << fixed(sounds.short_db, 1) << " and "
           << fixed(sounds.long_db, 1) << " dB, turned "
           << fixed(sounds.turn, 2) << " of a quarter\n";
    } else {
      text << "one sound (its two lots at " << fixed(sounds.short_db, 1)
           << " and " << fixed(sounds.long_db, 1) << " dB)\n";
    }
  }
  for (size_t index = 0; index < measurement.grooves.size(); ++index) {
    const pocket::Groove& groove = measurement.grooves[index];
    text << "groove " << (int)index << ": " << groove.cell_count
         << " cells from " << groove.first_cell << ", middle lean "
         << fixed(groove.middle_lean_ms, 1) << " ms, downbeat "
         << (groove.has_downbeat ? fixed(groove.line_lean_ms, 1) + " ms"
                                 : juce::String("none"))
         << " from the line\n";
  }
  for (size_t index = 0; index < measurement.places.size(); ++index) {
    const pocket::Place& place = measurement.places[index];
    text << "place " << (int)index << " (groove " << place.groove << "): "
         << place.cell_count << " cells, " << (int)place.usual.size()
         << " usual places:";
    // Each as band, ms from the line (share of the cells, usual weight).
    for (const pocket::UsualPlace& usual : place.usual) {
      text << " " << "lmh"[usual.band] << fixed(usual.offset_ms, 0) << "("
           << fixed(usual.share, 2) << "," << fixed(usual.weight, 2) << ")";
    }
    text << "\n";
  }
  if (measurement.cells.empty()) return text;
  // The last three columns are each band's ring in the cell, in dB: near
  // 0 where its strokes sound on, far under it where they are over at
  // once.
  text << "cell groove place odd  like   lean  head  tail  scat  level  hits "
          "laid miss   cost  ring-l  ring-m  ring-h\n";
  for (size_t index = 0; index < measurement.cells.size(); ++index) {
    const pocket::Cell& cell = measurement.cells[index];
    text << juce::String((int)index).paddedLeft(' ', 4)
         << juce::String(cell.groove).paddedLeft(' ', 7)
         << juce::String(cell.place).paddedLeft(' ', 6)
         << juce::String(cell.odd ? "odd" : "").paddedLeft(' ', 4)
         << fixed(cell.likeness, 2).paddedLeft(' ', 6)
         << fixed(cell.lean_ms, 1).paddedLeft(' ', 7)
         << fixed(cell.head_lean_ms, 1).paddedLeft(' ', 6)
         << fixed(cell.tail_lean_ms, 1).paddedLeft(' ', 6)
         << fixed(cell.scatter_ms, 1).paddedLeft(' ', 6)
         << fixed(cell.level_db, 1).paddedLeft(' ', 7)
         << juce::String(cell.hit_count).paddedLeft(' ', 6)
         << juce::String(cell.matched_hits).paddedLeft(' ', 5)
         << juce::String(cell.missed_places).paddedLeft(' ', 5)
         << fixed(cell.cost, 1).paddedLeft(' ', 7);
    for (int band = 0; band < pocket::kBandCount; ++band) {
      text << fixed(cell.ring_db[band], 1).paddedLeft(' ', 8);
    }
    text << "\n";
  }
  return text;
}

struct Row {
  juce::String text;
  /** The example's line of the summary's table. */
  juce::String line;
  bool measured = false;
  /** The take holds no groove: left as played, nothing in it judged. */
  bool no_groove = false;
  /** Whether Pocket has a loop of the owner's length to hold his
   * against. */
  bool compared = false;
  bool owner_in_top_three = false;
  bool owner_first = false;
  bool same_as_owner = false;
  bool within_budget = false;
};

/** `text` as a number, when it is one and nothing else. */
bool numberOf(const juce::String& text, double& value) {
  const std::string plain = text.trim().toStdString();
  if (plain.empty()) return false;
  char* end = nullptr;
  value = std::strtod(plain.c_str(), &end);
  return end == plain.c_str() + plain.size() && std::isfinite(value);
}

int run(const Options& options) {
  const juce::var survey = juce::JSON::parse(options.survey);
  if (!survey.isObject()) {
    std::cerr << "cannot read the survey: "
              << options.survey.getFullPathName() << std::endl;
    return 2;
  }
  const std::vector<Example> examples = examplesOf(survey, options.only);
  if (examples.empty()) {
    std::cerr << "the survey holds no kit example drawn over an existing Q"
              << std::endl;
    return 2;
  }
  // A run with starting values overridden is a trial, not the version's
  // own row: its files say so.
  pocket::Tuning tuning;
  juce::String trial;
  for (const juce::String& name : options.overrides.getAllKeys()) {
    double value = 0.0;
    if (!numberOf(options.overrides[name], value)) {
      std::cerr << "--set " << name << ": '" << options.overrides[name]
                << "' is no number" << std::endl;
      return 2;
    }
    if (!setTuning(tuning, name, value)) {
      std::cerr << "no such starting value: " << name << std::endl;
      return 2;
    }
    trial << (trial.isEmpty() ? "" : ", ") << name << " = " << value;
  }
  const juce::String version = juce::String(pocket::kMeasurementVersion) +
                               (trial.isEmpty() ? "" : "-trial");
  const juce::String stamp =
      juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S");
  // Every file of a run carries the version and the stamp: a run never
  // overwrites another's WAVs under that one's key.
  const juce::String run_name = "v" + version + "_" + stamp;
  options.out.createDirectory();
  const juce::File wav_folder = options.out.getChildFile("wavs_" + run_name);
  if (options.wavs) wav_folder.createDirectory();
  const juce::File cell_folder =
      options.out.getChildFile("cells_" + run_name);
  if (options.cells) cell_folder.createDirectory();

  juce::Array<juce::var> results;
  juce::String key;
  key << "Pocket rig, measurement v" << version << ", run " << stamp << "\n"
      << "Which of A and B is the owner's own region and which is Pocket's "
         "best loop of the same length.\nDo not read before listening.\n\n";
  std::vector<Row> rows;
  juce::StringArray unwritten;
  const auto write = [&](const juce::String& name,
                         const std::vector<float>& samples,
                         double sample_rate) {
    if (!options.wavs) return;
    if (!writeWav(wav_folder.getChildFile(name), samples, sample_rate)) {
      std::cerr << "could not write " << name << std::endl;
      unwritten.add(name);
    }
  };

  int number = 0;
  for (const Example& example : examples) {
    ++number;
    const juce::String tag =
        juce::String(number).paddedLeft('0', 2) + "_" + example.project +
        (example.muted ? "_muted" : "");
    std::cout << tag << ": reading " << (int)example.members.size()
              << " WAVs" << std::endl;
    Row row;
    std::vector<float> mono;
    int channels = 0;
    int heard = 0;
    double sum_ms = 0.0;
    juce::String problem;
    if (!loadKit(example, mono, channels, heard, sum_ms, problem)) {
      row.text = tag + "  --  " + problem;
      rows.push_back(row);
      results.add(objectOf({{"example", tag}, {"problem", problem}}));
      continue;
    }
    const double take_seconds = (double)example.frames / example.sample_rate;
    const double quantum_seconds =
        (double)example.quantum / example.sample_rate;

    pocket::Take take;
    take.samples = mono.data();
    take.sample_count = (int64_t)mono.size();
    take.sample_rate = example.sample_rate;
    take.quantum = example.quantum;
    take.company_cells = example.company_cells;
    const Clock::time_point measure_start = Clock::now();
    const double measure_processor_start = processorMs();
    pocket::StageTimes stages;
    const pocket::Measurement measurement =
        pocket::measure(take, tuning, &stages);
    const double measure_processor_ms = processorMs() - measure_processor_start;
    const double measure_ms = millisecondsSince(measure_start);
    // The budget's take: six minutes of eight mics at this Q. Held in
    // processor time, so a busy machine does not count against the
    // measurement. Reading the take grows with its length; what holds
    // every cell against every other (StageTimes::pairs_ms) grows with
    // the square of it.
    const double budget_scale = kBudgetSeconds / take_seconds;
    const double paired_share =
        stages.total() > 0.0 ? stages.pairs_ms / stages.total() : 0.0;
    const double measure_scaled_ms =
        measure_processor_ms *
        ((1.0 - paired_share) * budget_scale +
         paired_share * budget_scale * budget_scale);
    const double scaled_ms =
        sum_ms * (double)kBudgetMics / (double)channels * budget_scale +
        measure_scaled_ms;

    if (measurement.refusal != pocket::Refusal::NONE &&
        measurement.refusal != pocket::Refusal::NO_GROOVE) {
      const juce::String verdict = juce::String::fromUTF8(
          pocket::refusalVerdict(measurement, 1).c_str());
      row.text = tag + "  --  " + verdict;
      rows.push_back(row);
      results.add(objectOf({{"example", tag}, {"problem", verdict}}));
      continue;
    }
    if (measurement.refusal == pocket::Refusal::NO_GROOVE) {
      // Left as played: neither a pick nor the owner's region is judged.
      // The record holds what the take was refused by, and where his
      // region lies.
      const juce::String verdict = juce::String::fromUTF8(
          pocket::refusalVerdict(measurement, 1).c_str());
      if (options.cells) {
        cell_folder.getChildFile(tag + ".txt")
            .replaceWithText(cellTable(measurement));
      }
      int band_hits[pocket::kBandCount] = {};
      for (const pocket::Hit& hit : measurement.hits) ++band_hits[hit.band];
      juce::Array<juce::var> pattern_likeness;
      for (const double likeness : measurement.pattern_likeness) {
        pattern_likeness.add(likeness);
      }
      const double start_in_q =
          (double)example.region.front().start / (double)example.quantum;
      double region_in_q = 0.0;
      for (const pocket::Piece& piece : example.region) {
        region_in_q +=
            (double)(piece.end - piece.start) / (double)example.quantum;
      }
      const juce::String region_text =
          fixed(region_in_q, 2) + "Q from " + fixed(start_in_q, 2) + "Q" +
          (example.region.size() > 1
               ? ", in " + juce::String((int)example.region.size()) + " pieces"
               : juce::String());
      results.add(objectOf({
          {"example", tag},
          {"problem", verdict},
          {"noGroove", true},
          {"project", example.project},
          {"unit", example.unit_id},
          {"muted", example.muted},
          {"sampleRate", example.sample_rate},
          {"quantum", (juce::int64)example.quantum},
          {"quantumSeconds", quantum_seconds},
          {"cells", measurement.cell_count},
          {"takeSeconds", take_seconds},
          {"patternLikeness", juce::var(pattern_likeness)},
          {"patternMeanLikeness", measurement.pattern_mean_likeness},
          {"chanceLikeness", measurement.chance_likeness},
          {"hitsLow", band_hits[pocket::kLowBand]},
          {"hitsMid", band_hits[pocket::kMidBand]},
          {"hitsHigh", band_hits[pocket::kHighBand]},
          {"hitsPerSecond", (double)measurement.hits.size() / take_seconds},
          {"owner", objectOf({
                        {"regionStart",
                         (juce::int64)example.region.front().start},
                        {"regionEnd", (juce::int64)example.region.back().end},
                        {"pieces", (int)example.region.size()},
                        {"startQ", start_in_q},
                        {"lengthQ", region_in_q},
                    })},
      }));
      juce::String text;
      text << tag << "   Q " << fixed(quantum_seconds, 2) << " s, take "
           << measurement.cell_count << "Q (" << fixed(take_seconds, 0)
           << " s): " << verdict << "\n   reading  " << heard << " of "
           << (int)example.members.size() << " mics; hits a second: low "
           << fixed(band_hits[pocket::kLowBand] / take_seconds, 1) << ", mid "
           << fixed(band_hits[pocket::kMidBand] / take_seconds, 1) << ", high "
           << fixed(band_hits[pocket::kHighBand] / take_seconds, 1)
           << "; at the likeliest pattern (" << measurement.pattern
           << "Q) the cells are " << fixed(measurement.pattern_mean_likeness, 2)
           << " alike, chance gives " << fixed(measurement.chance_likeness, 2)
           << ", a groove needs "
           << fixed(measurement.tuning.groove_over_chance, 1)
           << " times chance\n   owner    " << region_text
           << ": not judged, nor is any loop of Pocket's\n";
      row.text = text;
      juce::String line;
      line << juce::String(number).paddedLeft(' ', 2) << " "
           << (example.project + (example.muted ? " (muted)" : ""))
                  .paddedRight(' ', 20)
           << fixed(quantum_seconds, 2).paddedLeft(' ', 6)
           << juce::String(measurement.cell_count).paddedLeft(' ', 5)
           << juce::String("-").paddedLeft(' ', 4)
           << juce::String("-").paddedLeft(' ', 5)
           << juce::String("-").paddedLeft(' ', 4) << " | "
           << juce::String("no groove found: left as played")
                  .paddedRight(' ', 62)
           << " | " << region_text;
      row.line = line;
      row.no_groove = true;
      rows.push_back(row);
      std::cout << text << std::endl;
      continue;
    }
    if (options.cells) {
      cell_folder.getChildFile(tag + ".txt")
          .replaceWithText(cellTable(measurement));
    }

    // The owner's region, as whole cells: each piece snapped to the
    // nearest Q lines, a cell two pieces would both hold held once.
    std::vector<int> own_cells;
    for (const pocket::Piece& piece : example.region) {
      const int cells = std::max(
          1, (int)std::llround((double)(piece.end - piece.start) /
                               (double)example.quantum));
      const int lowest = own_cells.empty() ? 0 : own_cells.back() + 1;
      const int from = std::clamp(
          (int)std::llround((double)piece.start / (double)example.quantum),
          lowest, std::max(lowest, measurement.cell_count - cells));
      for (int cell = from;
           cell < from + cells && cell < measurement.cell_count; ++cell) {
        own_cells.push_back(cell);
      }
    }
    const int own_length = (int)own_cells.size();
    const double start_in_q =
        (double)example.region.front().start / (double)example.quantum;
    const int own_first = own_cells.empty() ? 0 : own_cells.front();
    // How far the region lies off the Q lines: the edge, of any of its
    // pieces, that is farthest from one.
    double off_line_q = 0.0;
    for (const pocket::Piece& piece : example.region) {
      for (const int64_t edge : {piece.start, piece.end}) {
        const double edge_in_q = (double)edge / (double)example.quantum;
        const double off = edge_in_q - std::round(edge_in_q);
        if (std::abs(off) > std::abs(off_line_q)) off_line_q = off;
      }
    }
    const bool off_line =
        std::abs(off_line_q) * quantum_seconds * 1000.0 >
        measurement.tuning.lead_longest_ms;
    const bool spliced = example.region.size() > 1;
    const pocket::Candidate own = pocket::scoreCells(measurement, own_cells);
    if (own.cells.empty()) {
      const juce::String why = "the owner's region is no run of cells";
      row.text = tag + "  --  " + why;
      rows.push_back(row);
      results.add(objectOf({{"example", tag}, {"problem", why}}));
      continue;
    }

    const int long_length =
        pocket::lengthFor(example.quantum, example.sample_rate,
                          measurement.pattern, measurement.tuning);
    const double choose_start = processorMs();
    const std::vector<pocket::Candidate> at_long =
        pocket::choose(measurement, long_length, kCandidateCount);
    const double choose_long_ms = processorMs() - choose_start;
    const std::vector<pocket::Candidate> at_own =
        pocket::choose(measurement, own_length, kCandidateCount);
    const double choose_ms = processorMs() - choose_start;
    const pocket::Standing standing =
        pocket::standingOf(measurement, own_length, own.cost);
    const bool compared = standing.loop_count > 0;

    // The WAVs: one gain for the example.
    float peak = 0.0f;
    for (const float sample : mono) peak = std::max(peak, std::abs(sample));
    const float gain = peak > 0.0f ? kPeakLevel / peak : 1.0f;
    const bool same = !at_own.empty() && at_own[0].cells == own_cells;
    // The coin is the run's: one run's key says nothing of another's.
    const bool owner_is_a =
        coinOf(example.project + "/" + example.unit_id + "/" + run_name);
    const juce::String owner_letter = owner_is_a ? "A" : "B";
    const juce::String pocket_letter = owner_is_a ? "B" : "A";
    juce::String owner_file = tag + "_own_length_" + owner_letter + ".wav";
    juce::String pocket_file = tag + "_own_length_" + pocket_letter + ".wav";
    juce::String long_file = tag + "_long_" +
                             juce::String(long_length) + "Q.wav";
    // The owner's region plays in place, as the app plays it: round the
    // Q line inside it, whether or not its edges are on Q lines, and
    // heard from the longest lead before that line.
    const int64_t owner_lead = (int64_t)std::llround(
        measurement.tuning.lead_longest_ms * example.sample_rate / 1000.0);
    write(owner_file,
          renderLoop(mono,
                     fromQLine(example.region, example.quantum, owner_lead), 0,
                     example.sample_rate, gain),
          example.sample_rate);
    const auto topPiece = [](const pocket::Candidate& candidate) {
      for (size_t index = 0; index < candidate.pieces.size(); ++index) {
        if (candidate.top >= candidate.pieces[index].start &&
            candidate.top < candidate.pieces[index].end) {
          return index;
        }
      }
      return (size_t)0;
    };
    if (!at_own.empty()) {
      write(pocket_file,
            renderLoop(mono, at_own[0].pieces, topPiece(at_own[0]),
                       example.sample_rate, gain),
            example.sample_rate);
    } else {
      pocket_file = "";
    }
    if (!at_long.empty()) {
      write(long_file,
            renderLoop(mono, at_long[0].pieces, topPiece(at_long[0]),
                       example.sample_rate, gain),
            example.sample_rate);
    } else {
      long_file = "";
    }
    if (!options.wavs) owner_file = pocket_file = long_file = "";
    key << tag << ": " << owner_letter << " = the owner's region ("
        << own_length << "Q from " << fixed(start_in_q, 3) << "Q"
        << (spliced ? ", in " + juce::String((int)example.region.size()) +
                          " pieces"
                    : juce::String())
        << "), " << pocket_letter << " = Pocket's best "
        << (at_own.empty()
                ? juce::String("(none)")
                : cellsText(measurement, at_own[0]))
        << (same ? (off_line ? "  [the cells his region is nearest to: the two "
                               "differ by how far his starts off the Q line]"
                             : "  [the same cells: the two differ only by "
                               "the lead]")
                 : "")
        << "\n";

    // The scoreboard's record.
    int odd_count = 0;
    for (const pocket::Cell& cell : measurement.cells) {
      if (cell.odd) ++odd_count;
    }
    int band_hits[pocket::kBandCount] = {};
    for (const pocket::Hit& hit : measurement.hits) ++band_hits[hit.band];
    juce::Array<juce::var> grooves;
    for (const pocket::Groove& groove : measurement.grooves) {
      grooves.add(objectOf({
          {"cells", groove.cell_count},
          {"firstCell", groove.first_cell},
          {"middleLeanMs", groove.middle_lean_ms},
          {"lineLeanMs", groove.has_downbeat ? juce::var(groove.line_lean_ms)
                                             : juce::var()},
      }));
    }
    juce::Array<juce::var> pattern_likeness;
    for (const double likeness : measurement.pattern_likeness) {
      pattern_likeness.add(likeness);
    }
    juce::Array<juce::var> cell_costs;
    juce::Array<juce::var> cell_likeness;
    juce::Array<juce::var> cell_grooves;
    for (const pocket::Cell& cell : measurement.cells) {
      cell_costs.add(std::round(cell.cost * 10.0) / 10.0);
      cell_likeness.add(std::round(cell.likeness * 100.0) / 100.0);
      cell_grooves.add(cell.groove);
    }
    const auto candidatesVar = [&](const std::vector<pocket::Candidate>& list) {
      juce::Array<juce::var> out;
      for (const pocket::Candidate& candidate : list) {
        out.add(candidateVar(measurement, candidate));
      }
      return juce::var(out);
    };
    results.add(objectOf({
        {"example", tag},
        {"project", example.project},
        {"unit", example.unit_id},
        {"muted", example.muted},
        {"sampleRate", example.sample_rate},
        {"quantum", (juce::int64)example.quantum},
        {"quantumSeconds", quantum_seconds},
        {"cells", measurement.cell_count},
        {"takeSeconds", take_seconds},
        {"mix", objectOf({
                    {"fromTheSurvey", example.has_mix},
                    {"micsHeard", heard},
                    {"mics", (int)example.members.size()},
                    {"companyCells", example.company_cells},
                })},
        {"pattern", measurement.pattern},
        {"patternLikeness", juce::var(pattern_likeness)},
        {"patternMeanLikeness", measurement.pattern_mean_likeness},
        {"chanceLikeness", measurement.chance_likeness},
        {"grooves", juce::var(grooves)},
        {"places", (int)measurement.places.size()},
        {"oddCells", odd_count},
        {"hitsLow", band_hits[pocket::kLowBand]},
        {"hitsMid", band_hits[pocket::kMidBand]},
        {"hitsHigh", band_hits[pocket::kHighBand]},
        {"hitsPerSecond", (double)measurement.hits.size() / take_seconds},
        {"cellCosts", juce::var(cell_costs)},
        {"cellLikeness", juce::var(cell_likeness)},
        {"cellGrooves", juce::var(cell_grooves)},
        {"timing", objectOf({
                       {"channels", channels},
                       {"sumProcessorMs", sum_ms},
                       {"measureProcessorMs", measure_processor_ms},
                       {"measureMs", measure_ms},
                       {"bandsMs", stages.bands_ms},
                       {"hitsMs", stages.hits_ms},
                       {"cellsMs", stages.cells_ms},
                       {"placesMs", stages.places_ms},
                       {"tightnessMs", stages.tightness_ms},
                       {"seamsMs", stages.seams_ms},
                       {"pairsMs", stages.pairs_ms},
                       {"chooseProcessorMs", choose_ms},
                       {"chooseLongProcessorMs", choose_long_ms},
                       {"scaledToBudgetTakeMs", scaled_ms},
                       {"budgetMs", kBudgetMs},
                   })},
        {"owner", objectOf({
                      {"regionStart",
                       (juce::int64)example.region.front().start},
                      {"regionEnd", (juce::int64)example.region.back().end},
                      {"pieces", (int)example.region.size()},
                      {"cells", cellsVar(own_cells)},
                      {"startQ", start_in_q},
                      {"lengthCells", own_length},
                      {"offLine", off_line},
                      {"offLineByQ", off_line_q},
                      {"snappedFirstCell", own_first},
                      {"scored", candidateVar(measurement, own)},
                      {"rank", standing.rank},
                      {"loops", standing.loop_count},
                      {"runRank", standing.run_rank},
                      {"runs", standing.run_count},
                      {"bestCost", standing.best_cost},
                      {"bestRunCost", standing.best_run_cost},
                  })},
        {"atOwnLength", objectOf({
                            {"lengthCells", own_length},
                            {"candidates", candidatesVar(at_own)},
                            {"bestSharesWithOwner",
                             at_own.empty()
                                 ? 0
                                 : sharedCells(at_own[0].cells, own_cells)},
                        })},
        {"atLongLength", objectOf({
                             {"lengthCells", long_length},
                             {"seconds", long_length * quantum_seconds},
                             {"candidates", candidatesVar(at_long)},
                         })},
        {"wavs", objectOf({
                     {"ownerRegion", owner_file},
                     {"pocketAtOwnLength", pocket_file},
                     {"pocketAtLongLength", long_file},
                 })},
    }));

    // The summary's lines for this example.
    juce::String text;
    text << tag << "   Q " << fixed(quantum_seconds, 2) << " s, take "
         << measurement.cell_count << "Q (" << fixed(take_seconds, 0)
         << " s), pattern " << measurement.pattern << "Q, "
         << (int)measurement.grooves.size() << " groove(s), "
         << (int)measurement.places.size() << " place(s), " << odd_count
         << " odd\n";
    text << "   reading  " << heard << " of " << (int)example.members.size()
         << " mics"
         << (example.has_mix ? " at their own gain, polarity and alignment"
                             : " summed as they are (the survey carries no "
                               "mix)")
         << ", company " << example.company_cells << "Q; hits a second: low "
         << fixed(band_hits[pocket::kLowBand] / take_seconds, 1) << ", mid "
         << fixed(band_hits[pocket::kMidBand] / take_seconds, 1) << ", high "
         << fixed(band_hits[pocket::kHighBand] / take_seconds, 1)
         << "; a pattern apart the cells are "
         << fixed(measurement.pattern_mean_likeness, 2)
         << " alike, chance gives " << fixed(measurement.chance_likeness, 2)
         << "\n";
    text << "   15-20 s  " << long_length << "Q = "
         << fixed(long_length * quantum_seconds, 1) << " s: ";
    if (at_long.empty()) {
      text << juce::String::fromUTF8(
          pocket::refusalVerdict(measurement, long_length).c_str());
    } else {
      for (size_t index = 0; index < at_long.size(); ++index) {
        const pocket::Candidate& candidate = at_long[index];
        if (index > 0) text << "\n            also: ";
        text << cellsText(measurement, candidate) << "  "
             << spreadText(candidate) << ", "
             << fixed(candidate.cost / (double)long_length, 1) << "/Q, "
             << seamsText(measurement, candidate);
      }
    }
    text << "\n   owner    " << own_length << "Q from "
         << fixed(start_in_q, 3) << "Q"
         << (off_line ? " (OFF the line: scored as cells " : " (cells ")
         << cellsText(measurement, own) << ")  "
         << spreadText(own) << ", "
         << fixed(own.cost / (double)own_length, 1) << "/Q, "
         << seamsText(measurement, own)
         << (own.holds_unchosen_cell ? "  [holds a cell Pocket never chooses]"
                                     : "")
         << "\n            ";
    if (compared) {
      text << "cheaper than it: " << standing.rank - 1 << " of the "
           << standing.loop_count << " loops Pocket could set (one per first "
           << "cell)";
    } else {
      text << "Pocket has no loop of this length to hold it against";
    }
    if (standing.run_count > 0) {
      text << ", " << standing.run_rank - 1 << " of the "
           << standing.run_count << " unbroken runs Pocket may choose";
    }
    text << "\n   Pocket   " << own_length << "Q: ";
    if (at_own.empty()) {
      text << "(none)";
    } else {
      text << cellsText(measurement, at_own[0]) << "  "
           << spreadText(at_own[0]) << ", "
           << fixed(at_own[0].cost / (double)own_length, 1) << "/Q, "
           << seamsText(measurement, at_own[0])
           << (same ? "  [the owner's cells]" : "");
    }
    text << "\n   time     processor: sum " << fixed(sum_ms, 0) << " ms ("
         << channels << " channels) + measure "
         << fixed(measure_processor_ms, 0)
         << " ms; as six minutes of eight mics " << fixed(scaled_ms, 0)
         << " ms of " << fixed(kBudgetMs, 0) << ". By the clock: measure "
         << fixed(measure_ms, 0) << " ms (bands " << fixed(stages.bands_ms, 0)
         << ", hits " << fixed(stages.hits_ms, 0) << ", cells "
         << fixed(stages.cells_ms, 0) << ", places "
         << fixed(stages.places_ms, 0) << ", tightness "
         << fixed(stages.tightness_ms, 0) << ", seams "
         << fixed(stages.seams_ms, 0) << "; of these "
         << fixed(stages.pairs_ms, 0)
         << " holding every cell against every other, scaled by the square). "
            "Choosing, processor: "
         << fixed(choose_long_ms, 0) << " ms at " << long_length << "Q, "
         << fixed(choose_ms - choose_long_ms, 0) << " ms at " << own_length
         << "Q\n";
    row.text = text;
    // The table's line: what the take holds, the long pick, the owner's
    // region against Pocket's best of its length, the time.
    const auto faultOf = [&](const pocket::Candidate& candidate) {
      const juce::String seams = seamsText(measurement, candidate);
      if (seams.startsWith("seams clean")) return juce::String("clean");
      return seams.fromFirstOccurrenceOf(": ", false, false)
          .upToFirstOccurrenceOf(juce::String::fromUTF8(" ·"), false,
                                 false);
    };
    const int groove_cells =
        measurement.grooves.empty() ? 0 : measurement.grooves[0].cell_count;
    juce::String line;
    line << juce::String(number).paddedLeft(' ', 2) << " "
         << (example.project + (example.muted ? " (muted)" : ""))
                .paddedRight(' ', 20)
         << fixed(quantum_seconds, 2).paddedLeft(' ', 6)
         << juce::String(measurement.cell_count).paddedLeft(' ', 5)
         << juce::String(measurement.pattern).paddedLeft(' ', 4)
         << juce::String(groove_cells).paddedLeft(' ', 5)
         << juce::String(odd_count).paddedLeft(' ', 4) << " | ";
    if (at_long.empty()) {
      line << (juce::String(long_length) + "Q (none)").paddedRight(' ', 62);
    } else {
      line << (juce::String(long_length) + "Q " +
               cellsText(measurement, at_long[0]))
                  .paddedRight(' ', 32)
           << fixed(at_long[0].spread_ms, 0).paddedLeft(' ', 3) << "  "
           << fixed(at_long[0].cost / (double)long_length, 1).paddedLeft(' ', 5)
           << "  " << faultOf(at_long[0]).paddedRight(' ', 18);
    }
    line << " | "
         << (juce::String(own_length) + "Q@" +
             (off_line ? fixed(start_in_q, 2) + "*" : juce::String(own_first)) +
             (spliced ? "+" : ""))
                .paddedRight(' ', 10)
         << fixed(own.cost / (double)own_length, 1).paddedLeft(' ', 6)
         << (at_own.empty()
                 ? juce::String("-")
                 : fixed(at_own[0].cost / (double)own_length, 1))
                .paddedLeft(' ', 6)
         << (compared ? juce::String(standing.rank - 1) + "/" +
                            juce::String(standing.loop_count)
                      : juce::String("-"))
                .paddedLeft(' ', 7)
         << (standing.run_count > 0
                 ? juce::String(standing.run_rank - 1) + "/" +
                       juce::String(standing.run_count)
                 : juce::String("-"))
                .paddedLeft(' ', 8)
         << " | "
         << fixed(measure_scaled_ms, 0).paddedLeft(' ', 4)
         << fixed(scaled_ms, 0).paddedLeft(' ', 5)
         << fixed(choose_long_ms, 0).paddedLeft(' ', 7);
    row.line = line;
    row.measured = true;
    row.compared = compared;
    row.owner_first = compared && standing.rank == 1;
    row.owner_in_top_three = compared && standing.rank <= 3;
    row.same_as_owner = same;
    row.within_budget = scaled_ms <= kBudgetMs;
    rows.push_back(row);
    std::cout << text << std::endl;
  }

  int measured = 0, compared = 0, first = 0, top_three = 0, same = 0;
  int in_budget = 0;
  int no_groove = 0;
  for (const Row& row : rows) {
    if (row.no_groove) ++no_groove;
    if (!row.measured) continue;
    ++measured;
    if (row.compared) ++compared;
    if (row.owner_first) ++first;
    if (row.owner_in_top_three) ++top_three;
    if (row.same_as_owner) ++same;
    if (row.within_budget) ++in_budget;
  }
  juce::String summary;
  summary << juce::String::fromUTF8("Pocket rig — measurement v") << version
          << ", run " << stamp << "\n";
  if (trial.isNotEmpty()) summary << "TRIAL, with " << trial << "\n";
  summary << (int)examples.size()
          << " kit examples drawn over an existing Q; " << no_groove
          << " left as played for holding no groove (nothing in it is "
             "judged), "
          << measured << " measured, " << compared
          << " with a loop of the owner's length to hold his against.\n"
          << "The owner's region (snapped to Q lines) is Pocket's own best "
             "loop of that length in "
          << same << ", stands first in " << first << ", in the first three in "
          << top_three << ".\n"
          << "Within the measuring budget (" << fixed(kBudgetMs, 0)
          << " ms for six minutes of eight mics, in processor time): "
          << in_budget << " of " << measured << ".\n"
          << "Costs are ms-equivalent per Q, lower is better. Nobody has "
             "listened: a cost is not a verdict.\n\n"
          << " #  project              Q s  take pat groove odd"
             " | 15-20 s pick                    +-ms  cost/Q  weakest seam      "
             " | owner      cost/Q  best  loops<    runs< | ms/6min +sum"
             " choose\n";
  for (const Row& row : rows) {
    if (row.line.isNotEmpty()) summary << row.line << "\n";
  }
  summary
      << "\ntake: its Qs. pat: the pattern, in Q. groove: cells of the groove "
         "played most. odd: cells never chosen for being unlike any groove "
         "(silence included).\n"
         "15-20 s pick: Pocket's best loop at the length that lands in 15-20 s; "
         "+-ms its spread; weakest seam: what the verdict names.\n"
         "owner: his region's length @ its first cell (a * marks a region that "
         "starts off the Q line: it is scored as the nearest whole cells; a + "
         "one of several pieces); cost/Q of it and of Pocket's best loop of "
         "that length;\n"
         "loops<: how many of the loops Pocket could set (one per first cell) "
         "cost less than his; runs<: how many of the unbroken runs Pocket may "
         "choose do.\n"
         "ms/6min: processor time to measure, as for a six-minute take at this "
         "Q (what holds every cell against every other scaled by the square of "
         "the length, the rest by the length); +sum: with the rig's own "
         "summing, as for eight mics (budget "
      << fixed(kBudgetMs, 0)
      << "); choose: processor ms to choose the 15-20 s candidates.\n\n";
  for (const Row& row : rows) summary << row.text << "\n";
  if (!unwritten.isEmpty()) {
    summary << "NOT WRITTEN: " << unwritten.joinIntoString(", ") << "\n";
  }

  const juce::File scoreboard =
      options.out.getChildFile("scoreboard_" + run_name + ".json");
  bool written = scoreboard.replaceWithText(juce::JSON::toString(objectOf({
      {"measurementVersion", pocket::kMeasurementVersion},
      {"trial", trial},
      {"run", stamp},
      {"survey", options.survey.getFullPathName()},
      {"examples", (int)examples.size()},
      {"noGroove", no_groove},
      {"measured", measured},
      {"compared", compared},
      {"ownerIsPocketsBest", same},
      {"ownerStandsFirst", first},
      {"ownerInFirstThree", top_three},
      {"withinBudget", in_budget},
      {"results", juce::var(results)},
  })));
  written = options.out.getChildFile("summary_" + run_name + ".txt")
                .replaceWithText(summary) &&
            written;
  if (options.wavs) {
    written = options.out.getChildFile("blind_key_" + run_name + ".txt")
                  .replaceWithText(key) &&
              written;
  }
  std::cout << "\n" << summary << "\nscoreboard: "
            << scoreboard.getFullPathName() << "\nWAVs: "
            << (options.wavs ? wav_folder.getFullPathName()
                             : juce::String("none (--no-wavs)"))
            << std::endl;
  if (!written || !unwritten.isEmpty()) {
    std::cerr << "some of the run's files could not be written" << std::endl;
    return 1;
  }
  return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  Options options;
  for (int index = 1; index < argc; ++index) {
    const juce::String argument = juce::String::fromUTF8(argv[index]);
    const auto next = [&]() {
      return index + 1 < argc ? juce::String::fromUTF8(argv[++index])
                              : juce::String();
    };
    const auto fileOf = [](const juce::String& path) {
      return juce::File::getCurrentWorkingDirectory().getChildFile(path);
    };
    if (argument == "--survey") {
      options.survey = fileOf(next());
    } else if (argument == "--out") {
      options.out = fileOf(next());
    } else if (argument == "--only") {
      options.only = next();
    } else if (argument == "--cells") {
      options.cells = true;
    } else if (argument == "--no-wavs") {
      options.wavs = false;
    } else if (argument == "--set") {
      const juce::String pair = next();
      options.overrides.set(pair.upToFirstOccurrenceOf("=", false, false),
                            pair.fromFirstOccurrenceOf("=", false, false));
    } else {
      std::cerr << "no such argument: " << argument << std::endl;
      return 2;
    }
  }
  if (!options.survey.existsAsFile() || options.out == juce::File()) {
    std::cout << "usage: CelestrianPocketRig --survey <pocket_survey.json> "
                 "--out <folder> [--only <project>] [--cells] [--no-wavs] "
                 "[--set <starting value>=<number> ...]"
              << std::endl;
    return 2;
  }
  return run(options);
}
