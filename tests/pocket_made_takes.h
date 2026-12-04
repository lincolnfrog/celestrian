/**
 * MADE TAKES for the Pocket tests (docs/pocket.md §10): drum takes
 * programmed stroke by stroke, so what the measurement should find is
 * known before it listens. A take is `cells` cells of one Q; a cell
 * plays a Bar — strokes at shares of Q — and every stroke may be played
 * late or early by a law the test gives.
 *
 * The five drums are sums of sines under an envelope, each inside one
 * of Pocket's bands: the kick under 150 Hz, the snare between 400 Hz
 * and 1.8 kHz, the hat, the ride and the crash above 5.5 kHz. The ride
 * is the hat's own stroke with a wash sounding on under it: the two
 * start alike and differ only in what follows. A take may be given a
 * room: a steady hiss, as loud as the test says cell by cell; and its
 * hi-hat may be opened, cell by cell, to die away more slowly. Nothing is
 * random: `chanceOf` is a hash, so a take is the same on every run.
 */
#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

namespace celestrian::made_takes {

enum class Drum { KICK, SNARE, HAT, CRASH, RIDE };

/** One stroke of a cell: which drum, where in the cell as a share of Q,
 * how hard. */
struct Stroke {
  Drum drum = Drum::HAT;
  double at = 0.0;
  float gain = 1.0f;
};
using Bar = std::vector<Stroke>;

struct Program {
  double sample_rate = 48000.0;
  int64_t quantum = 48000;
  int cells = 40;
  /** What cell `cell` plays. */
  std::function<Bar(int cell)> bar;
  /** How many ms late stroke `stroke` of cell `cell` is played (negative
   * is early). */
  std::function<double(int cell, int stroke)> late_ms = [](int, int) {
    return 0.0;
  };
  /** The room: how loud a steady hiss sounds all through cell `cell`
   * (the most a sample of it reaches). None where unset. */
  std::function<double(int cell)> hiss;
  /** How open the hi-hat is in cell `cell`: the seconds its strokes take
   * to fall to 1/e of their level. The hat's own where unset. */
  std::function<double(int cell)> hat_decay_seconds;
};

/** A value in [−1, 1) fixed by (cell, stroke, seed). */
inline double chanceOf(int cell, int stroke, int seed) {
  uint64_t value = (uint64_t)(cell + 1) * 0x9E3779B97F4A7C15ull +
                   (uint64_t)(stroke + 1) * 0xC2B2AE3D27D4EB4Full +
                   (uint64_t)(seed + 1) * 0x165667B19E3779F9ull;
  value ^= value >> 31;
  value *= 0xBF58476D1CE4E5B9ull;
  value ^= value >> 29;
  value *= 0x94D049BB133111EBull;
  value ^= value >> 32;
  return (double)(value >> 11) / 9007199254740992.0 * 2.0 - 1.0;
}

/** One drum's sound at `sample_rate`. A hat given `hat_decay_seconds`
 * dies away that slowly, and sounds long enough to. */
inline std::vector<float> soundOf(Drum drum, double sample_rate,
                                  double hat_decay_seconds = 0.0) {
  struct Recipe {
    double low_hz, high_hz;
    int partials;
    double attack_seconds, decay_seconds, length_seconds, level;
    /** The wash: this share of the stroke, dying away this slowly. */
    double wash = 0.0;
    double wash_decay_seconds = 1.0;
  };
  Recipe recipe{6500.0, 12000.0, 24, 0.0005, 0.015, 0.08, 0.2};  // the hat
  if (drum == Drum::KICK) recipe = {55.0, 65.0, 2, 0.004, 0.08, 0.35, 0.5};
  if (drum == Drum::SNARE) recipe = {400.0, 1800.0, 16, 0.002, 0.05, 0.25, 0.35};
  if (drum == Drum::CRASH) recipe = {5500.0, 13000.0, 40, 0.001, 0.7, 3.0, 0.3};
  if (drum == Drum::RIDE) {
    recipe = {6500.0, 12000.0, 24, 0.0005, 0.015, 0.9, 0.2, 0.3, 0.25};
  }
  if (drum == Drum::HAT && hat_decay_seconds > 0.0) {
    recipe.decay_seconds = hat_decay_seconds;
    recipe.length_seconds =
        std::max(recipe.length_seconds, 6.0 * hat_decay_seconds);
  }
  const double pi = 3.14159265358979323846;
  const int64_t length = (int64_t)(recipe.length_seconds * sample_rate);
  std::vector<float> sound((size_t)length, 0.0f);
  for (int partial = 0; partial < recipe.partials; ++partial) {
    double whole = 0.0;
    const double hertz =
        recipe.low_hz + (recipe.high_hz - recipe.low_hz) *
                            std::modf((partial + 1) * 0.6180339887, &whole);
    const double phase =
        2.0 * pi * std::modf((partial + 1) * 0.7548776662, &whole);
    for (int64_t index = 0; index < length; ++index) {
      sound[(size_t)index] += (float)std::sin(
          2.0 * pi * hertz * (double)index / sample_rate + phase);
    }
  }
  const double scale = recipe.level / std::sqrt((double)recipe.partials);
  for (int64_t index = 0; index < length; ++index) {
    const double seconds = (double)index / sample_rate;
    const double attack =
        seconds < recipe.attack_seconds
            ? 0.5 - 0.5 * std::cos(pi * seconds / recipe.attack_seconds)
            : 1.0;
    // The last tenth runs out to nothing, so a sound ends without a step.
    const double left = (double)(length - index) / (0.1 * (double)length);
    const double envelope =
        std::exp(-seconds / recipe.decay_seconds) +
        recipe.wash * std::exp(-seconds / recipe.wash_decay_seconds);
    sound[(size_t)index] *=
        (float)(scale * attack * envelope * std::min(1.0, left));
  }
  return sound;
}

/** The sample where stroke `stroke` of cell `cell` begins. */
inline int64_t strokeAt(const Program& program, int cell, int stroke) {
  const Bar bar = program.bar(cell);
  return (int64_t)cell * program.quantum +
         (int64_t)std::llround(bar[(size_t)stroke].at *
                               (double)program.quantum) +
         (int64_t)std::llround(program.late_ms(cell, stroke) *
                               program.sample_rate / 1000.0);
}

/** The take: `cells` · Q samples, mono. */
inline std::vector<float> render(const Program& program) {
  std::vector<float> take((size_t)(program.quantum * program.cells), 0.0f);
  const std::vector<float> sounds[] = {
      soundOf(Drum::KICK, program.sample_rate),
      soundOf(Drum::SNARE, program.sample_rate),
      soundOf(Drum::HAT, program.sample_rate),
      soundOf(Drum::CRASH, program.sample_rate),
      soundOf(Drum::RIDE, program.sample_rate),
  };
  // A hat as open as each cell asks for, made once per opening.
  std::map<double, std::vector<float>> opened_hats;
  for (int cell = 0; cell < program.cells; ++cell) {
    const Bar bar = program.bar(cell);
    const std::vector<float>* hat = &sounds[(size_t)Drum::HAT];
    if (program.hat_decay_seconds) {
      const double decay = program.hat_decay_seconds(cell);
      auto found = opened_hats.find(decay);
      if (found == opened_hats.end()) {
        found = opened_hats
                    .emplace(decay,
                             soundOf(Drum::HAT, program.sample_rate, decay))
                    .first;
      }
      hat = &found->second;
    }
    for (int stroke = 0; stroke < (int)bar.size(); ++stroke) {
      const std::vector<float>& sound =
          bar[(size_t)stroke].drum == Drum::HAT
              ? *hat
              : sounds[(size_t)bar[(size_t)stroke].drum];
      const int64_t start = strokeAt(program, cell, stroke);
      for (int64_t index = 0; index < (int64_t)sound.size(); ++index) {
        const int64_t position = start + index;
        if (position < 0 || position >= (int64_t)take.size()) continue;
        take[(size_t)position] +=
            bar[(size_t)stroke].gain * sound[(size_t)index];
      }
    }
  }
  if (program.hiss) {
    constexpr int kHissSeed = 77;
    constexpr int64_t kFold = 1000003;
    for (int cell = 0; cell < program.cells; ++cell) {
      const double level = program.hiss(cell);
      if (level <= 0.0) continue;
      const int64_t start = (int64_t)cell * program.quantum;
      for (int64_t position = start; position < start + program.quantum;
           ++position) {
        take[(size_t)position] += (float)(
            level * chanceOf((int)(position % kFold), (int)(position / kFold),
                             kHissSeed));
      }
    }
  }
  return take;
}

// --- Bars ---------------------------------------------------------------

/** Kick on one and three, snare on two and four, eight hats. The kicks
 * are strokes 0 and 1, the snares 2 and 3, the hats 4–11. */
inline Bar straightFour() {
  Bar bar = {{Drum::KICK, 0.0}, {Drum::KICK, 0.5},
             {Drum::SNARE, 0.25}, {Drum::SNARE, 0.75}};
  for (int hat = 0; hat < 8; ++hat) bar.push_back({Drum::HAT, hat / 8.0});
  return bar;
}

/** `bar` with the right hand moved to the ride: every hat a ride stroke,
 * at the same place and as hard. */
inline Bar onRide(Bar bar) {
  for (Stroke& stroke : bar) {
    if (stroke.drum == Drum::HAT) stroke.drum = Drum::RIDE;
  }
  return bar;
}

/** `strokes` even beats to the Q — no count is favoured, there is no
 * meter: a hat on each, a kick on the first, a snare on the middle one.
 * The kick is stroke 0, the snare stroke 1, the hats 2 onward. */
inline Bar evenBar(int strokes) {
  Bar bar = {{Drum::KICK, 0.0},
             {Drum::SNARE, (double)(strokes / 2) / (double)strokes}};
  for (int hat = 0; hat < strokes; ++hat) {
    bar.push_back({Drum::HAT, (double)hat / (double)strokes});
  }
  return bar;
}

/** Four beats with the off-beat hats swung to the last third of each
 * beat — the triplet feel. Kicks 0 and 1, snares 2 and 3, hats 4–11
 * (on-beat, off-beat, …). */
inline Bar swungBar() {
  Bar bar = {{Drum::KICK, 0.0}, {Drum::KICK, 0.5},
             {Drum::SNARE, 0.25}, {Drum::SNARE, 0.75}};
  for (int beat = 0; beat < 4; ++beat) {
    bar.push_back({Drum::HAT, beat / 4.0});
    bar.push_back({Drum::HAT, beat / 4.0 + 2.0 / 12.0});
  }
  return bar;
}

/** A fill: a kick on one, then snares through the second half and none
 * of the groove's hats. */
inline Bar fillBar() {
  Bar bar = {{Drum::KICK, 0.0}};
  for (int stroke = 0; stroke < 6; ++stroke) {
    bar.push_back({Drum::SNARE, 0.5 + stroke / 12.0});
  }
  return bar;
}

}  // namespace celestrian::made_takes
