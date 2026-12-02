/**
 * THE POCKET RIG (docs/pocket.md §9, Phase P0): the measurement and the
 * choice of src/dsp/pocket.h run offline over the owner's real kit
 * takes, so picks can be judged by ear and the starting values tuned
 * before anything is in the app. No engine, no graph, no bridge: the
 * pure module, a WAV reader and the survey's JSON.
 *
 *   CelestrianPocketRig --survey <pocket_survey.json> --out <folder>
 *                       [--only <project>] [--cells]
 *                       [--set <starting value>=<number> ...]
 *
 * --set tries a starting value of pocket::Tuning by its field name
 * (blur_ms, splice_toll, …) without a build; such a run is a TRIAL: its
 * files are named v<version>-trial and say what was set.
 *
 * The survey is what `node scripts/pocket_survey.mjs <projects> --json
 * <file>` writes. The rig takes every drum-kit example drawn over an
 * existing Q — a group of drum mics recorded as one take a whole number
 * of Qs long, storing a region shorter than the take — and for each:
 *
 *   1. folds each member WAV to mono and sums them: the signal;
 *   2. measures it;
 *   3. chooses the top candidates at the length that lands the loop in
 *      15–20 s (Q-P11), and at the owner's own region length;
 *   4. scores the owner's stored region by the same costs — snapped to
 *      the nearest Q lines when it starts off them (Q-P10) — and finds
 *      where it stands among Pocket's loops of that length;
 *   5. writes the owner's region as stored, Pocket's best at that length
 *      and Pocket's best at 15–20 s as WAVs, each looped twice so the
 *      wrap is heard, every seam crossfaded as the engine's seam fade
 *      does (kernel.md §2). The first two are named A and B by a hash,
 *      and the key is kept apart from them.
 *
 * It writes, under --out: scoreboard_v<version>_<stamp>.json (one per
 * run, stamped with pocket::kMeasurementVersion), summary_v<version>_
 * <stamp>.txt (a table of one line per example, then each example's
 * detail), blind_key_v<version>.txt, and the WAVs in wavs_v<version>/.
 * With --cells, one table per example of every cell's numbers in
 * cells_v<version>/.
 *
 * Times are processor time (the budget of pocket.md §3.8 is judged on a
 * Release build): a busy machine does not count against the measurement.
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
#include <ctime>
#include <iostream>
#include <memory>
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
  /** --set name=value, in order: starting values tried without a build. */
  juce::StringPairArray overrides;
};

/** Sets the Tuning field called `name`; false when there is none. Every
 * field a listening session is likely to turn is here by its own name. */
bool setTuning(pocket::Tuning& tuning, const juce::String& name, double value) {
  const std::pair<const char*, double*> fields[] = {
      {"hit_minimum_rise", &tuning.hit_minimum_rise},
      {"hit_spacing_ms", &tuning.hit_spacing_ms},
      {"level_knee_db", &tuning.level_knee_db},
      {"blur_ms", &tuning.blur_ms},
      {"alike", &tuning.alike},
      {"same_place_likeness", &tuning.same_place_likeness},
      {"best_likeness_percentile", &tuning.best_likeness_percentile},
      {"pattern_tolerance", &tuning.pattern_tolerance},
      {"succession_share", &tuning.succession_share},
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

/** One kit example of the survey. */
struct Example {
  juce::String project;
  juce::String unit_id;
  juce::String unit_name;
  bool muted = false;
  double sample_rate = 0.0;
  int64_t quantum = 0;
  int64_t frames = 0;
  /** The owner's stored region, in samples. */
  int64_t region_start = 0;
  int64_t region_end = 0;
  int64_t region_frames = 0;
  int region_pieces = 0;
  std::vector<juce::File> members;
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

/** "41–48", or "41" for a single cell. */
juce::String cellRange(int first, int length) {
  juce::String text(first);
  if (length > 1) {
    text << juce::String::fromUTF8("–") << (first + length - 1);
  }
  return text;
}

/** The kit examples drawn over an existing Q: a drum group stored with
 * a region shorter than its take, the take a whole number of Qs. */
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
          !(bool)unit.getProperty("chosen", false)) {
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
      example.region_pieces = region.size();
      example.region_start = (int64_t)std::llround((double)region[0][0]);
      example.region_end =
          (int64_t)std::llround((double)region[region.size() - 1][1]);
      example.region_frames = (int64_t)std::llround(
          (double)unit.getProperty("regionFrames", 0.0));
      const juce::var members = unit.getProperty("members", juce::var());
      if (!members.isArray()) continue;
      for (const juce::var& member : *members.getArray()) {
        const juce::String file = member.getProperty("file", "").toString();
        if (file.isNotEmpty()) {
          example.members.push_back(
              folder.getChildFile(name).getChildFile(file));
        }
      }
      examples.push_back(std::move(example));
    }
  }
  return examples;
}

/** The kit as one mono signal: each member folded to mono (the mean of
 * its channels), the members summed. `sum_ms` is the processor time of
 * the folding and summing alone, the files already in memory. */
bool loadKit(const Example& example, std::vector<float>& mono, int& channels,
             double& sum_ms, juce::String& problem) {
  juce::WavAudioFormat format;
  std::vector<juce::AudioBuffer<float>> buffers;
  channels = 0;
  for (const juce::File& file : example.members) {
    std::unique_ptr<juce::AudioFormatReader> reader(
        format.createReaderFor(new juce::FileInputStream(file), true));
    if (reader == nullptr) {
      problem = "unreadable: " + file.getFullPathName();
      return false;
    }
    if (reader->lengthInSamples != example.frames ||
        std::abs(reader->sampleRate - example.sample_rate) > 0.5) {
      problem = "not the take the survey describes: " + file.getFileName();
      return false;
    }
    juce::AudioBuffer<float> buffer((int)reader->numChannels,
                                    (int)reader->lengthInSamples);
    reader->read(&buffer, 0, (int)reader->lengthInSamples, 0, true, true);
    channels += buffer.getNumChannels();
    buffers.push_back(std::move(buffer));
  }
  if (buffers.empty()) {
    problem = "no member WAVs";
    return false;
  }
  const double start = processorMs();
  mono.assign((size_t)example.frames, 0.0f);
  for (const juce::AudioBuffer<float>& buffer : buffers) {
    const float gain = 1.0f / (float)buffer.getNumChannels();
    for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
      const float* source = buffer.getReadPointer(channel);
      for (size_t index = 0; index < mono.size(); ++index) {
        mono[index] += gain * source[index];
      }
    }
  }
  sum_ms = processorMs() - start;
  return true;
}

/** `pieces` played in order from `first` and round, `kLoopPasses` times,
 * as the engine's seam fade plays a seam: the outgoing piece runs on
 * past its cut, crossfading into the incoming over the fade. */
std::vector<float> renderLoop(const std::vector<float>& take,
                              const std::vector<pocket::Piece>& pieces,
                              size_t first, double sample_rate, float gain) {
  const int64_t fade =
      (int64_t)std::llround(kSeamFadeMs * sample_rate / 1000.0);
  std::vector<float> out;
  if (pieces.empty()) return out;
  const auto sampleAt = [&take](int64_t position) {
    return position >= 0 && position < (int64_t)take.size()
               ? take[(size_t)position]
               : 0.0f;
  };
  const double pi = 3.14159265358979323846;
  const auto incomingShare = [&](int64_t index) {
    return 0.5 - 0.5 * std::cos(pi * ((double)index + 0.5) / (double)fade);
  };
  int64_t outgoing_end =
      pieces[(first + pieces.size() - 1) % pieces.size()].end;
  for (int pass = 0; pass < kLoopPasses; ++pass) {
    for (size_t step = 0; step < pieces.size(); ++step) {
      const pocket::Piece& piece = pieces[(first + step) % pieces.size()];
      for (int64_t position = piece.start; position < piece.end; ++position) {
        const int64_t into = position - piece.start;
        double value = sampleAt(position);
        if (into < fade) {
          const double share = incomingShare(into);
          value = share * value + (1.0 - share) * sampleAt(outgoing_end + into);
        }
        out.push_back(gain * (float)value);
      }
      outgoing_end = piece.end;
    }
  }
  // The last piece runs on and fades, as it would into another pass.
  for (int64_t into = 0; into < fade; ++into) {
    out.push_back(gain * (float)((1.0 - incomingShare(into)) *
                                 sampleAt(outgoing_end + into)));
  }
  return out;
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
                       const pocket::Candidate& candidate,
                       const pocket::Tuning& tuning) {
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
           pocket::verdictOf(measurement, candidate, tuning).c_str())},
  });
}

/** "57–59 + 71", from a verdict: the text between "Pocket: " and " of". */
juce::String cellsText(const pocket::Measurement& measurement,
                       const pocket::Candidate& candidate,
                       const pocket::Tuning& tuning) {
  const juce::String verdict = juce::String::fromUTF8(
      pocket::verdictOf(measurement, candidate, tuning).c_str());
  return verdict.fromFirstOccurrenceOf("Pocket: ", false, false)
      .upToFirstOccurrenceOf(" of ", false, false);
}

/** What the verdict says of the seams: the text after the spread. */
juce::String seamsText(const pocket::Measurement& measurement,
                       const pocket::Candidate& candidate,
                       const pocket::Tuning& tuning) {
  const juce::String verdict = juce::String::fromUTF8(
      pocket::verdictOf(measurement, candidate, tuning).c_str());
  return verdict.fromLastOccurrenceOf(" ms · ", false, false);
}

int sharedCells(const std::vector<int>& a, const std::vector<int>& b) {
  int shared = 0;
  for (const int cell : a) {
    if (std::find(b.begin(), b.end(), cell) != b.end()) ++shared;
  }
  return shared;
}

/** Every cell's numbers, for reading a take by eye. */
juce::String cellTable(const pocket::Measurement& measurement) {
  juce::String text;
  text << "pattern " << measurement.pattern << "Q; mean likeness per tried "
       << "length:";
  const pocket::Tuning tuning;
  for (int index = 0; index < pocket::kPatternLengthCount; ++index) {
    text << "  " << tuning.pattern_lengths[index] << ":"
         << fixed(measurement.pattern_likeness[index], 3);
  }
  text << "\n";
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
    for (const pocket::UsualPlace& usual : place.usual) {
      text << " " << "lmh"[usual.band] << fixed(usual.offset_ms, 0) << "("
           << fixed(usual.share, 2) << ")";
    }
    text << "\n";
  }
  text << "cell groove place odd  like   lean  head  tail  scat  level  hits "
          "laid miss   cost\n";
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
         << fixed(cell.cost, 1).paddedLeft(' ', 7) << "\n";
  }
  return text;
}

struct Row {
  juce::String text;
  /** The example's line of the summary's table. */
  juce::String line;
  bool measured = false;
  bool owner_in_top_three = false;
  bool owner_first = false;
  bool same_as_owner = false;
  bool within_budget = false;
};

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
    const double value = options.overrides[name].getDoubleValue();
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
  options.out.createDirectory();
  const juce::File wav_folder = options.out.getChildFile("wavs_v" + version);
  wav_folder.createDirectory();
  const juce::File cell_folder = options.out.getChildFile("cells_v" + version);
  if (options.cells) cell_folder.createDirectory();

  juce::Array<juce::var> results;
  juce::String key;
  key << "Pocket rig, measurement v" << version << ", run " << stamp << "\n"
      << "Which of A and B is the owner's own region and which is Pocket's "
         "best loop of the same length.\nDo not read before listening.\n\n";
  std::vector<Row> rows;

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
    double sum_ms = 0.0;
    juce::String problem;
    if (!loadKit(example, mono, channels, sum_ms, problem)) {
      row.text = tag + "  --  " + problem;
      rows.push_back(row);
      results.add(objectOf({{"example", tag}, {"problem", problem}}));
      continue;
    }
    const double take_seconds = (double)example.frames / example.sample_rate;
    const double quantum_seconds = (double)example.quantum / example.sample_rate;

    pocket::Take take;
    take.samples = mono.data();
    take.sample_count = (int64_t)mono.size();
    take.sample_rate = example.sample_rate;
    take.quantum = example.quantum;
    const Clock::time_point measure_start = Clock::now();
    const double measure_processor_start = processorMs();
    pocket::StageTimes stages;
    const pocket::Measurement measurement =
        pocket::measure(take, tuning, &stages);
    const double measure_processor_ms = processorMs() - measure_processor_start;
    const double measure_ms = millisecondsSince(measure_start);
    // The budget's take: six minutes of eight mics. Held in processor
    // time, so a busy machine does not count against the measurement.
    const double budget_scale = kBudgetSeconds / take_seconds;
    const double scaled_ms =
        (sum_ms * (double)kBudgetMics / (double)channels +
         measure_processor_ms) *
        budget_scale;

    if (measurement.refusal != pocket::Refusal::NONE) {
      const juce::String verdict = juce::String::fromUTF8(
          pocket::refusalVerdict(measurement, 1).c_str());
      row.text = tag + "  --  " + verdict;
      rows.push_back(row);
      results.add(objectOf({{"example", tag}, {"problem", verdict}}));
      continue;
    }
    if (options.cells) {
      cell_folder.getChildFile(tag + ".txt")
          .replaceWithText(cellTable(measurement));
    }

    // The owner's region, as whole cells: snapped to the nearest Q line.
    const int own_length = std::max(
        1, (int)std::llround((double)example.region_frames /
                             (double)example.quantum));
    const double start_in_q =
        (double)example.region_start / (double)example.quantum;
    const int own_first = std::clamp((int)std::llround(start_in_q), 0,
                                     measurement.cell_count - own_length);
    const double off_line_q = start_in_q - std::round(start_in_q);
    const bool off_line =
        std::abs(off_line_q) * quantum_seconds * 1000.0 >
        tuning.lead_longest_ms;
    std::vector<int> own_cells((size_t)own_length);
    for (int index = 0; index < own_length; ++index) {
      own_cells[(size_t)index] = own_first + index;
    }
    const pocket::Candidate own =
        pocket::scoreCells(measurement, own_cells, tuning);

    const Clock::time_point choose_start = Clock::now();
    const int long_length = pocket::lengthFor(
        example.quantum, example.sample_rate, measurement.pattern, tuning);
    const std::vector<pocket::Candidate> at_long =
        pocket::choose(measurement, long_length, kCandidateCount, tuning);
    const std::vector<pocket::Candidate> at_own =
        pocket::choose(measurement, own_length, kCandidateCount, tuning);
    const double choose_ms = millisecondsSince(choose_start);
    const pocket::Standing standing =
        pocket::standingOf(measurement, own_length, own.cost, tuning);

    // The WAVs: one gain for the example.
    float peak = 0.0f;
    for (const float sample : mono) peak = std::max(peak, std::abs(sample));
    const float gain = peak > 0.0f ? kPeakLevel / peak : 1.0f;
    const bool same = !at_own.empty() && at_own[0].cells == own_cells;
    const bool owner_is_a =
        (juce::String(example.project + example.unit_id).hashCode64() & 1) == 0;
    const juce::String owner_letter = owner_is_a ? "A" : "B";
    const juce::String pocket_letter = owner_is_a ? "B" : "A";
    juce::String owner_file = tag + "_own_length_" + owner_letter + ".wav";
    juce::String pocket_file = tag + "_own_length_" + pocket_letter + ".wav";
    juce::String long_file = tag + "_long_" +
                             juce::String(long_length) + "Q.wav";
    // The owner's region plays as stored, whether or not on Q lines.
    const std::vector<pocket::Piece> owner_pieces = {
        {example.region_start, example.region_end}};
    writeWav(wav_folder.getChildFile(owner_file),
             renderLoop(mono, owner_pieces, 0, example.sample_rate, gain),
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
      writeWav(wav_folder.getChildFile(pocket_file),
               renderLoop(mono, at_own[0].pieces, topPiece(at_own[0]),
                          example.sample_rate, gain),
               example.sample_rate);
    } else {
      pocket_file = "";
    }
    if (!at_long.empty()) {
      writeWav(wav_folder.getChildFile(long_file),
               renderLoop(mono, at_long[0].pieces, topPiece(at_long[0]),
                          example.sample_rate, gain),
               example.sample_rate);
    } else {
      long_file = "";
    }
    key << tag << ": " << owner_letter << " = the owner's region ("
        << own_length << "Q from " << fixed(start_in_q, 3) << "Q), "
        << pocket_letter << " = Pocket's best "
        << (at_own.empty()
                ? juce::String("(none)")
                : cellsText(measurement, at_own[0], tuning))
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
        out.add(candidateVar(measurement, candidate, tuning));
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
        {"pattern", measurement.pattern},
        {"patternLikeness", juce::var(pattern_likeness)},
        {"grooves", juce::var(grooves)},
        {"places", (int)measurement.places.size()},
        {"oddCells", odd_count},
        {"loose", measurement.loose},
        {"hitsLow", band_hits[pocket::kLowBand]},
        {"hitsMid", band_hits[pocket::kMidBand]},
        {"hitsHigh", band_hits[pocket::kHighBand]},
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
                       {"chooseMs", choose_ms},
                       {"scaledToBudgetTakeMs", scaled_ms},
                       {"budgetMs", kBudgetMs},
                   })},
        {"owner", objectOf({
                      {"regionStart", (juce::int64)example.region_start},
                      {"regionEnd", (juce::int64)example.region_end},
                      {"startQ", start_in_q},
                      {"lengthCells", own_length},
                      {"offLine", off_line},
                      {"offLineByQ", off_line_q},
                      {"snappedFirstCell", own_first},
                      {"scored", candidateVar(measurement, own, tuning)},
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
         << (int)measurement.grooves.size() << " groove(s), " << odd_count
         << " odd" << (measurement.loose ? ", LOOSE" : "") << "\n";
    text << "   15-20 s  " << long_length << "Q = "
         << fixed(long_length * quantum_seconds, 1) << " s: ";
    if (at_long.empty()) {
      text << juce::String::fromUTF8(
          pocket::refusalVerdict(measurement, long_length).c_str());
    } else {
      for (size_t index = 0; index < at_long.size(); ++index) {
        const pocket::Candidate& candidate = at_long[index];
        if (index > 0) text << "\n            also: ";
        text << cellsText(measurement, candidate, tuning) << "  ±"
             << fixed(candidate.spread_ms, 1) << " ms, "
             << fixed(candidate.cost / (double)long_length, 1) << "/Q, "
             << seamsText(measurement, candidate, tuning);
      }
    }
    text << "\n   owner    " << own_length << "Q from "
         << fixed(start_in_q, 3) << "Q"
         << (off_line ? " (OFF the line: scored as cells " : " (cells ")
         << cellRange(own_first, own_length) << ")  ±" << fixed(own.spread_ms, 1) << " ms, "
         << fixed(own.cost / (double)own_length, 1) << "/Q, "
         << seamsText(measurement, own, tuning)
         << (own.holds_unchosen_cell ? "  [holds a cell Pocket never chooses]"
                                     : "")
         << "\n            cheaper than it: " << standing.rank - 1 << " of the "
         << standing.loop_count << " loops Pocket could set (one per first "
         << "cell), " << standing.run_rank - 1 << " of the take's "
         << standing.run_count << " unbroken runs\n";
    text << "   Pocket   " << own_length << "Q: ";
    if (at_own.empty()) {
      text << "(none)";
    } else {
      text << cellsText(measurement, at_own[0], tuning) << "  ±"
           << fixed(at_own[0].spread_ms, 1) << " ms, "
           << fixed(at_own[0].cost / (double)own_length, 1) << "/Q, "
           << seamsText(measurement, at_own[0], tuning)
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
         << fixed(stages.seams_ms, 0) << "), choosing " << fixed(choose_ms, 0)
         << " ms\n";
    row.text = text;
    // The table's line: what the take holds, the long pick, the owner's
    // region against Pocket's best of its length, the time.
    const auto faultOf = [&](const pocket::Candidate& candidate) {
      const juce::String seams = seamsText(measurement, candidate, tuning);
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
               cellsText(measurement, at_long[0], tuning))
                  .paddedRight(' ', 32)
           << fixed(at_long[0].spread_ms, 0).paddedLeft(' ', 3) << "  "
           << fixed(at_long[0].cost / (double)long_length, 1).paddedLeft(' ', 5)
           << "  " << faultOf(at_long[0]).paddedRight(' ', 18);
    }
    line << " | "
         << (juce::String(own_length) + "Q@" +
             (off_line ? fixed(start_in_q, 2) + "*" : juce::String(own_first)))
                .paddedRight(' ', 10)
         << fixed(own.cost / (double)own_length, 1).paddedLeft(' ', 6)
         << (at_own.empty()
                 ? juce::String("-")
                 : fixed(at_own[0].cost / (double)own_length, 1))
                .paddedLeft(' ', 6)
         << (juce::String(standing.rank - 1) + "/" +
             juce::String(standing.loop_count))
                .paddedLeft(' ', 7)
         << (juce::String(standing.run_rank - 1) + "/" +
             juce::String(standing.run_count))
                .paddedLeft(' ', 8)
         << " | " << fixed(measure_processor_ms * budget_scale, 0).paddedLeft(' ', 4)
         << fixed(scaled_ms, 0).paddedLeft(' ', 5);
    row.line = line;
    row.measured = true;
    row.owner_first = standing.rank == 1;
    row.owner_in_top_three = standing.rank <= 3;
    row.same_as_owner = same;
    row.within_budget = scaled_ms <= kBudgetMs;
    rows.push_back(row);
    std::cout << text << std::endl;
  }

  int measured = 0, first = 0, top_three = 0, same = 0, in_budget = 0;
  for (const Row& row : rows) {
    if (!row.measured) continue;
    ++measured;
    if (row.owner_first) ++first;
    if (row.owner_in_top_three) ++top_three;
    if (row.same_as_owner) ++same;
    if (row.within_budget) ++in_budget;
  }
  juce::String summary;
  summary << "Pocket rig — measurement v" << version << ", run " << stamp
          << "\n";
  if (trial.isNotEmpty()) summary << "TRIAL, with " << trial << "\n";
  summary << (int)examples.size()
          << " kit examples drawn over an existing Q; " << measured
          << " measured.\n"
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
             " | owner      cost/Q  best  loops<    runs< | ms/6min +sum\n";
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
         "starts off the Q line: it is scored as the nearest whole cells); "
         "cost/Q of it and of Pocket's best loop of that length;\n"
         "loops<: how many of the loops Pocket could set (one per first cell) "
         "cost less than his; runs<: how many of the take's unbroken runs do.\n"
         "ms/6min: processor time to measure, as for a six-minute take; +sum: "
         "with the rig's own summing, as for eight mics (budget "
      << fixed(kBudgetMs, 0) << ").\n\n";
  for (const Row& row : rows) summary << row.text << "\n";

  const juce::File scoreboard = options.out.getChildFile(
      "scoreboard_v" + version + "_" + stamp + ".json");
  scoreboard.replaceWithText(juce::JSON::toString(objectOf({
      {"measurementVersion", pocket::kMeasurementVersion},
      {"trial", trial},
      {"run", stamp},
      {"survey", options.survey.getFullPathName()},
      {"examples", (int)examples.size()},
      {"measured", measured},
      {"ownerIsPocketsBest", same},
      {"ownerStandsFirst", first},
      {"ownerInFirstThree", top_three},
      {"withinBudget", in_budget},
      {"results", juce::var(results)},
  })));
  options.out.getChildFile("summary_v" + version + "_" + stamp + ".txt")
      .replaceWithText(summary);
  options.out.getChildFile("blind_key_v" + version + ".txt")
      .replaceWithText(key);
  std::cout << "\n" << summary << "\nscoreboard: "
            << scoreboard.getFullPathName() << "\nWAVs: "
            << wav_folder.getFullPathName() << std::endl;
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
    } else if (argument == "--set") {
      const juce::String pair = next();
      options.overrides.set(pair.upToFirstOccurrenceOf("=", false, false),
                            pair.fromFirstOccurrenceOf("=", false, false));
    }
  }
  if (!options.survey.existsAsFile() || options.out == juce::File()) {
    std::cout << "usage: CelestrianPocketRig --survey <pocket_survey.json> "
                 "--out <folder> [--only <project>] [--cells] "
                 "[--set <starting value>=<number> ...]"
              << std::endl;
    return 2;
  }
  return run(options);
}
