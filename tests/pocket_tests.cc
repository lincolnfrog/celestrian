/**
 * POCKET (docs/pocket.md §3, §10): the measurement and the choice
 * (src/dsp/pocket.h) on made takes with a known answer
 * (pocket_made_takes.h). Pins:
 *
 *   (a) hits: every programmed stroke is found in its band, where its
 *       attack starts, and nothing else is — a drum's ringing makes no
 *       hits, nor does a steady level; a sample that is no number is
 *       silence;
 *   (b) no meter: 3, 4, 5 and 7 strokes to the Q and a swung bar each
 *       read as one groove with a pattern of 1Q, the usual places are the
 *       played places — never an even grid — and nothing leans;
 *   (c) the pattern: a figure two cells long is 2Q, of two places, each
 *       cell judged against its own; a fill every fourth cell is 4Q and
 *       no fill is odd, silence round it or not; a one-off fill is odd
 *       and never chosen; two grooves give candidates in Another's order;
 *       strokes at random hold no groove: the take is left as played,
 *       nothing in it is picked or judged, and the verdict says why;
 *       the same strokes on a ride and on a hi-hat are two grooves, a
 *       pick keeps to one and Another steps to the other, bars of the
 *       one inside a stretch of the other or not; bars that alternate
 *       between the two are one figure; a take on one sound is read as
 *       if the ring were not there, and neither a crash over a cell's
 *       first strokes nor a cell that drops strokes is a second sound;
 *       two cells on one sound are as alike as their strokes, however
 *       their rings differ; cells in no place have no say in what the
 *       two sounds are; a ring is read up to the next stroke; a cell
 *       with no stroke to read stands half way between the two sounds,
 *       whatever share of the way is between them; a take refused once
 *       its sounds count says what they are, and one refused before any
 *       cell stood in a place holds none;
 *   (d) the choice: a planted best stretch is the pick; a planted flub —
 *       or a one-off fill, or silence — is dropped by a splice that is
 *       not charged for what it skips (the brief's 57–59 + 71 of 168); a
 *       cell played late is read by its lean, and its hits are laid
 *       within reach of where their places stand with that lean on them;
 *       a crash ringing across a line, a lean that steps and a sliced
 *       hit are measured, named by the verdict and passed over; an early
 *       downbeat is cut ahead of, not sliced; company is kept;
 *   (e) the search is exact (held to every chain of a small take, and of
 *       a hand-made one where every jump has its own cost), keeps to
 *       eight pieces, and its cost is the cost a region is scored by; of
 *       loops that cost the same the earliest is the pick, and a run of
 *       near-ties does not walk away from the cheapest;
 *   (f) every candidate is a legal region: by the rules restated here
 *       and by AudioEngine::setSegments itself, which refuses the same
 *       region bent out of them;
 *   (g) the same take gives the same report, every time;
 *   (h) the length that lands a loop in 15–20 s; the refusals; company;
 *       starting values out of range are brought into it;
 *   (i) a loop as a file to listen to (src/headless/pocket_loop_file.h):
 *       it starts and ends in silence, steps nowhere and shortens no
 *       fade, wherever the file begins beside a seam — by each of the
 *       seam fade's three ways; a short piece shortens every seam's
 *       fade, as the engine's does.
 */

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "../src/dsp/pocket.h"
#include "../src/headless/pocket_loop_file.h"
#include "../src/time_map.h"
#include "pocket_made_takes.h"
#include "scenario_utils.h"

namespace celestrian {

namespace {

namespace pocket = dsp::pocket;
namespace made = made_takes;
namespace loop_file = pocket_loop_file;

static_assert(pocket::kMaxPieces == timing::TimeMap::kMaxSegments,
              "a pick has at most as many pieces as the engine's map holds");

pocket::Measurement measureOf(const made::Program& program,
                          const std::vector<float>& take, int company = 1,
                          const pocket::Tuning& tuning = {}) {
  pocket::Take input;
  input.samples = take.data();
  input.sample_count = (int64_t)take.size();
  input.sample_rate = program.sample_rate;
  input.quantum = program.quantum;
  input.company_cells = company;
  return pocket::measure(input, tuning);
}

/** Straight fours, a few ms loose, with the right hand on the ride in
 * the cells `on_ride` names and on the hi-hat in the rest: every stroke
 * where it was, as hard as it was. */
made::Program rideProgram(int cells, std::function<bool(int)> on_ride) {
  made::Program program;
  program.cells = cells;
  program.bar = [on_ride](int cell) {
    return on_ride(cell) ? made::onRide(made::straightFour())
                         : made::straightFour();
  };
  program.late_ms = [](int cell, int stroke) {
    return 4.0 * made::chanceOf(cell, stroke, 12);
  };
  return program;
}

/** A program of straight fours in which `tight(cell)` cells are played
 * within a millisecond and the rest within `loose_ms`. */
made::Program straightProgram(int cells, double loose_ms, int seed,
                              std::function<bool(int)> tight) {
  made::Program program;
  program.cells = cells;
  program.bar = [](int) { return made::straightFour(); };
  program.late_ms = [loose_ms, seed, tight](int cell, int stroke) {
    return (tight(cell) ? 1.0 : loose_ms) * made::chanceOf(cell, stroke, seed);
  };
  return program;
}

std::vector<int> cellRun(int first, int length) {
  std::vector<int> cells((size_t)length);
  for (int index = 0; index < length; ++index) cells[(size_t)index] = first + index;
  return cells;
}

int bandOf(made::Drum drum) {
  if (drum == made::Drum::KICK) return pocket::kLowBand;
  if (drum == made::Drum::SNARE) return pocket::kMidBand;
  return pocket::kHighBand;
}

/** THE RULES OF A REGION, restated from AudioEngine::setSegments and
 * commitMap (src/engine/map_edits.cc) and pocket.md §3.5: pieces rising,
 * disjoint, each non-empty, inside the take, at most eight; the period a
 * whole number of Q; every jump a whole number of Q; the cells rising,
 * each once, none odd, neither the take's first nor its last. Empty when
 * `candidate` keeps them all, else the first one it breaks. */
juce::String ruleBroken(const pocket::Measurement& measurement,
                        const pocket::Candidate& candidate) {
  const int64_t quantum = measurement.quantum;
  if (candidate.pieces.empty()) return "no pieces";
  if ((int)candidate.pieces.size() > pocket::kMaxPieces) return "over eight pieces";
  int64_t previous_end = 0;
  int64_t period = 0;
  for (const pocket::Piece& piece : candidate.pieces) {
    if (piece.end <= piece.start) return "an empty piece";
    if (piece.start < previous_end) return "pieces out of order or meeting";
    if (piece.end > measurement.sample_count) return "a piece past the take";
    previous_end = piece.end;
    period += piece.end - piece.start;
  }
  if (period != (int64_t)candidate.cells.size() * quantum) {
    return "the period is not the cells' Qs";
  }
  for (size_t index = 0; index < candidate.pieces.size(); ++index) {
    const pocket::Piece& from = candidate.pieces[index];
    const pocket::Piece& to =
        candidate.pieces[(index + 1) % candidate.pieces.size()];
    if ((to.start - from.end) % quantum != 0) return "a jump off the Q grid";
  }
  for (size_t index = 0; index < candidate.cells.size(); ++index) {
    const int cell = candidate.cells[index];
    if (index > 0 && cell <= candidate.cells[index - 1]) return "cells not rising";
    if (cell <= 0 || cell >= measurement.cell_count - 1) {
      return "the take's first or last cell";
    }
    if (measurement.cells[(size_t)cell].odd) return "an odd cell";
  }
  if (candidate.seams.size() != candidate.pieces.size()) {
    return "not one seam per piece";
  }
  if (candidate.top < candidate.pieces.front().start ||
      candidate.top >= candidate.pieces.back().end) {
    return "the top outside the region";
  }
  return {};
}

timing::TimeMap mapOf(const std::vector<pocket::Piece>& pieces) {
  timing::TimeMap map;
  map.n = (int)pieces.size();
  for (int index = 0; index < map.n; ++index) {
    map.segs[index] = {pieces[(size_t)index].start, pieces[(size_t)index].end};
  }
  return map;
}

int sharedCells(const pocket::Candidate& a, const pocket::Candidate& b) {
  int shared = 0;
  for (const int cell : a.cells) {
    if (std::find(b.cells.begin(), b.cells.end(), cell) != b.cells.end()) {
      ++shared;
    }
  }
  return shared;
}

/** A measurement written by hand: `count` cells of one groove with the
 * given costs, every jump free but for the toll, nothing at any seam,
 * every cell on its usual places. What the search does with costs
 * alone. */
pocket::Measurement handMade(const std::vector<double>& costs) {
  pocket::Measurement measurement;
  const int count = (int)costs.size();
  measurement.sample_rate = 48000.0;
  measurement.quantum = 48000;
  measurement.cell_count = count;
  measurement.sample_count = (int64_t)count * measurement.quantum;
  measurement.grooves.push_back({count, 0, 0.0, 0.0, false});
  measurement.places.push_back({0, count, {}, 0.0});
  measurement.cells.assign((size_t)count, {});
  for (int cell = 0; cell < count; ++cell) {
    pocket::Cell& one = measurement.cells[(size_t)cell];
    one.groove = 0;
    one.place = 0;
    one.odd = false;
    one.cost = costs[(size_t)cell];
    one.unlikeness = 0.0;
    one.spread_weight = 1.0;
  }
  measurement.best_between_cells = 1.0;
  measurement.best_to_place = 1.0;
  measurement.likeness.assign((size_t)count * (size_t)count, 1.0f);
  measurement.lead_count = 1;
  measurement.line_sliced.assign((size_t)count + 1, 0.0f);
  measurement.line_ringing_db.assign(((size_t)count + 1) * pocket::kBandCount, 0.0f);
  measurement.line_quiet.assign((size_t)count + 1, 0.0f);
  measurement.jump_cost.assign((size_t)count * (size_t)count, 0.0f);
  return measurement;
}

/** Fills a hand-made measurement's table of jumps from what its seams
 * hold, as measure() does. */
void judgeJumps(pocket::Measurement& measurement) {
  const int count = measurement.cell_count;
  for (int from = 0; from < count; ++from) {
    for (int to = 0; to < count; ++to) {
      if (to == from + 1) continue;
      measurement.jump_cost[(size_t)from * (size_t)count + (size_t)to] =
          (float)pocket::judgeSeam(measurement, from, to).cost;
    }
  }
}

/** A take of `strokes` strokes a cell thrown at random: which drum, and
 * when. */
made::Program randomProgram(int cells, int strokes, int seed) {
  made::Program program;
  program.cells = cells;
  program.bar = [strokes, seed](int cell) {
    made::Bar bar;
    for (int stroke = 0; stroke < strokes; ++stroke) {
      const double at = 0.5 + 0.47 * made::chanceOf(cell, stroke, seed);
      const double which = made::chanceOf(cell, stroke, seed + 100);
      const made::Drum drum =
          which < -0.33 ? made::Drum::KICK
                        : (which < 0.33 ? made::Drum::SNARE : made::Drum::HAT);
      bar.push_back({drum, at});
    }
    return bar;
  };
  return program;
}

}  // namespace

class PocketTests : public juce::UnitTest {
 public:
  PocketTests() : juce::UnitTest("Pocket (docs/pocket.md)", "Pocket") {}

  void expectLegal(const pocket::Measurement& measurement,
                   const std::vector<pocket::Candidate>& candidates,
                   const juce::String& what) {
    for (const pocket::Candidate& candidate : candidates) {
      const juce::String broken = ruleBroken(measurement, candidate);
      expect(broken.isEmpty(),
             what + ": " +
                 juce::String::fromUTF8(
                     pocket::verdictOf(measurement, candidate).c_str()) +
                 " breaks a region's rule: " + broken);
    }
  }

  void runTest() override {
    const pocket::Tuning tuning;

    // ------------------------------------------------------------------
    beginTest("(a) hits: every programmed stroke is found in its band, "
              "where its attack starts");
    {
      made::Program program;
      program.cells = 8;
      program.bar = [](int) { return made::straightFour(); };
      const std::vector<float> take = made::render(program);
      const pocket::Measurement measurement = measureOf(program, take);
      expect(measurement.refusal == pocket::Refusal::NONE, "measured");
      expectEquals(measurement.cell_count, 8, "eight cells");
      const made::Bar bar = made::straightFour();
      for (int cell = 0; cell < program.cells; ++cell) {
        for (int stroke = 0; stroke < (int)bar.size(); ++stroke) {
          const int64_t planted = made::strokeAt(program, cell, stroke);
          const int band = bandOf(bar[(size_t)stroke].drum);
          double nearest = 1.0e9;
          for (const pocket::Hit& hit : measurement.hits) {
            if (hit.band != band) continue;
            const double off =
                (double)(hit.position - planted) * 1000.0 / program.sample_rate;
            if (std::abs(off) < std::abs(nearest)) nearest = off;
          }
          // The low band's filter is slow to rise: its hits read a little
          // late, every one alike.
          expect(nearest >= -1.0 && nearest <= 3.0,
                 "cell " + juce::String(cell) + " stroke " +
                     juce::String(stroke) + " is found within 3 ms (" +
                     juce::String(nearest, 2) + ")");
        }
      }
      for (size_t index = 1; index < measurement.hits.size(); ++index) {
        expect(measurement.hits[index - 1].position <=
                   measurement.hits[index].position,
               "hits are in order of position");
      }
      // And nothing but the strokes: every hit lies on one, and no two
      // of a band start inside the spacing.
      int band_hits[pocket::kBandCount] = {};
      std::vector<int64_t> starts[pocket::kBandCount];
      for (const pocket::Hit& hit : measurement.hits) {
        double nearest = 1.0e9;
        for (int cell = 0; cell < program.cells; ++cell) {
          for (int stroke = 0; stroke < (int)bar.size(); ++stroke) {
            const double off =
                (double)(hit.position - made::strokeAt(program, cell, stroke)) *
                1000.0 / program.sample_rate;
            if (std::abs(off) < std::abs(nearest)) nearest = off;
          }
        }
        expect(nearest >= -1.0 && nearest <= 3.0,
               "a hit of band " + juce::String(hit.band) + " at sample " +
                   juce::String(hit.position) + " lies on a stroke (" +
                   juce::String(nearest, 1) + " ms from the nearest)");
        ++band_hits[hit.band];
        starts[hit.band].push_back(hit.position);
      }
      expectEquals(band_hits[pocket::kLowBand], 16, "a low hit per kick");
      expectEquals(band_hits[pocket::kHighBand], 64, "a high hit per hat");
      expect(band_hits[pocket::kMidBand] >= 16 &&
                 band_hits[pocket::kMidBand] <= 32,
             "a mid hit per snare, and at most one more per kick's click (" +
                 juce::String(band_hits[pocket::kMidBand]) + ")");
      const int64_t spacing = (int64_t)(30.0 * program.sample_rate / 1000.0);
      for (const std::vector<int64_t>& band_starts : starts) {
        for (size_t index = 1; index < band_starts.size(); ++index) {
          expect(band_starts[index] - band_starts[index - 1] >= spacing,
                 "two hits of one band start at least 30 ms apart");
        }
      }
    }

    beginTest("(a) a drum's ringing makes no hits; a steady level and a "
              "sample that is no number are read as what they are");
    {
      // One crash to a four-second cell: its ring swells and beats for
      // over a second, and is one stroke.
      made::Program crash;
      crash.cells = 4;
      crash.quantum = 4 * 48000;
      crash.bar = [](int) { return made::Bar{{made::Drum::CRASH, 0.0}}; };
      const pocket::Measurement rung = measureOf(crash, made::render(crash));
      int high_hits = 0;
      for (const pocket::Hit& hit : rung.hits) {
        if (hit.band == pocket::kHighBand) ++high_hits;
      }
      expectEquals(high_hits, 4, "four crashes are four high hits");
      expect((int)rung.hits.size() <= 8,
             "and no band reads more than the strokes (" +
                 juce::String((int)rung.hits.size()) + " hits)");

      // A steady level is no hit, and no hit is lost under one.
      const std::vector<float> steady((size_t)48000 * 10, 0.5f);
      pocket::Take level;
      level.samples = steady.data();
      level.sample_count = (int64_t)steady.size();
      level.sample_rate = 48000.0;
      level.quantum = 48000;
      expect(pocket::measure(level).refusal == pocket::Refusal::NO_HITS,
             "a steady level and nothing else holds no hits");
      made::Program kicks;
      kicks.cells = 10;
      kicks.bar = [](int) {
        return made::Bar{{made::Drum::KICK, 0.0}, {made::Drum::KICK, 0.5}};
      };
      std::vector<float> offset_take = made::render(kicks);
      for (float& sample : offset_take) sample += 0.5f;
      int low_hits = 0;
      for (const pocket::Hit& hit : measureOf(kicks, offset_take).hits) {
        if (hit.band == pocket::kLowBand) ++low_hits;
      }
      expectEquals(low_hits, 20, "twenty kicks are found over a steady level");

      // A sample that is no number is silence: the take reads as it does
      // without it, and every cost is a number.
      made::Program program;
      program.cells = 20;
      program.bar = [](int) { return made::straightFour(); };
      const std::vector<float> whole = made::render(program);
      const pocket::Measurement clean = measureOf(program, whole);
      for (const size_t at : {whole.size() / 2, whole.size() - 50}) {
        std::vector<float> broken = whole;
        broken[at] = std::numeric_limits<float>::quiet_NaN();
        const pocket::Measurement measurement = measureOf(program, broken);
        expect(measurement.refusal == pocket::Refusal::NONE,
               "a take with one such sample is still measured");
        expectEquals((int)measurement.hits.size(), (int)clean.hits.size(),
                     "with the hits it has without it");
        bool numbers = true;
        for (const pocket::Cell& cell : measurement.cells) {
          numbers = numbers && std::isfinite(cell.cost);
        }
        for (const float cost : measurement.jump_cost) {
          numbers = numbers && std::isfinite(cost);
        }
        expect(numbers, "and every cost is a number");
      }
    }

    // ------------------------------------------------------------------
    beginTest("(b) no meter: 3, 4, 5 and 7 to the Q and a swung bar are "
              "one groove, the usual places are the played places, "
              "nothing leans");
    for (const int strokes : {3, 4, 5, 7, 0}) {
      const juce::String tag =
          strokes == 0 ? juce::String("swung")
                       : juce::String(strokes) + " to the Q";
      made::Program program;
      program.cells = 24;
      program.bar = [strokes](int) {
        return strokes == 0 ? made::swungBar() : made::evenBar(strokes);
      };
      program.late_ms = [](int cell, int stroke) {
        return 2.0 * made::chanceOf(cell, stroke, 1);
      };
      const std::vector<float> take = made::render(program);
      const pocket::Measurement measurement = measureOf(program, take);
      expectEquals(measurement.pattern, 1, tag + ": the pattern is 1Q");
      expectEquals((int)measurement.grooves.size(), 1, tag + ": one groove");
      expectEquals((int)measurement.places.size(), 1, tag + ": one place");
      expect(measurement.refusal == pocket::Refusal::NONE,
             tag + ": a groove was found");
      // Where the hats were programmed, as ms from the Q line.
      std::vector<double> planted;
      for (const made::Stroke& stroke : program.bar(0)) {
        if (stroke.drum == made::Drum::HAT) planted.push_back(stroke.at * 1000.0);
      }
      std::vector<double> found;
      for (const pocket::UsualPlace& usual : measurement.places[0].usual) {
        if (usual.band == pocket::kHighBand && usual.weight >= 0.5) {
          found.push_back(usual.offset_ms);
        }
      }
      expectEquals((int)found.size(), (int)planted.size(),
                   tag + ": one strong usual place per hat");
      for (const double at : planted) {
        double nearest = 1.0e9;
        for (const double offset : found) {
          nearest = std::min(nearest, std::abs(offset - at));
        }
        expect(nearest <= 2.5,
               tag + ": a usual place lies on the hat at " +
                   juce::String(at, 1) + " ms (" + juce::String(nearest, 2) +
                   " off)");
      }
      for (int cell = 0; cell < measurement.cell_count; ++cell) {
        const pocket::Cell& one = measurement.cells[(size_t)cell];
        expect(!one.odd, tag + ": no cell is odd");
        expect(std::abs(one.lean_ms) <= 3.0,
               tag + ": cell " + juce::String(cell) + " does not lean (" +
                   juce::String(one.lean_ms, 1) + " ms)");
        expect(one.scatter_ms <= 8.0,
               tag + ": cell " + juce::String(cell) + " is tight (" +
                   juce::String(one.scatter_ms, 1) + " ms)");
      }
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, 4, 3);
      expectEquals((int)candidates.size(), 3, tag + ": three candidates");
      expectLegal(measurement, candidates, tag);
    }

    // ------------------------------------------------------------------
    beginTest("(c) a figure two cells long is a pattern of 2Q; a fill every "
              "fourth cell is a pattern of 4Q and no fill is odd");
    {
      made::Program two;
      two.cells = 40;
      two.bar = [](int cell) {
        made::Bar bar = made::straightFour();
        if (cell % 2 == 1) {
          bar[1].at = 0.375;  // the second kick comes early …
          bar.push_back({made::Drum::KICK, 0.625});  // … and is answered
        }
        return bar;
      };
      two.late_ms = [](int cell, int stroke) {
        return 3.0 * made::chanceOf(cell, stroke, 8);
      };
      const pocket::Measurement figure = measureOf(two, made::render(two));
      expectEquals(figure.pattern, 2, "the kick figure comes round every 2Q");
      expectEquals((int)figure.grooves.size(), 1,
                   "its two cells are one groove");
      // Its two cells are two places, each judged against its own usual
      // places: a cell is not charged for the other cell's kicks.
      expectEquals((int)figure.places.size(), 2, "...of two places");
      for (int cell = 0; cell < figure.cell_count; ++cell) {
        const pocket::Cell& one = figure.cells[(size_t)cell];
        expectEquals(one.place, cell % 2 == 0 ? figure.cells[0].place
                                               : figure.cells[1].place,
                     "every other cell holds the same place");
        expect(one.scatter_ms <= 8.0 && one.cost <= 10.0,
               "cell " + juce::String(cell) + " is as tight as it was " +
                   "played (scatter " + juce::String(one.scatter_ms, 1) +
                   " ms, cost " + juce::String(one.cost, 1) + ")");
      }
      // A loop of the figure lands in its own successions; one that
      // repeats a cell of it does not, and is charged for it.
      expectEquals(pocket::judgeSeam(figure, 13, 10).unlikeness, 0.0,
                   "13 back to 10 is the figure's own succession");
      expect(pocket::judgeSeam(figure, 12, 10).unlikeness > 0.05,
             "12 back to 10 plays one cell of the figure twice running");
      const std::vector<pocket::Candidate> loops =
          pocket::choose(figure, 4, 1);
      expectEquals(loops[0].cells.front() % 2, 1 - loops[0].cells.back() % 2,
                   "a 4Q pick holds the figure whole");

      // A few cells half way between the two do not make them one place.
      made::Program bridged = two;
      bridged.bar = [](int cell) {
        made::Bar bar = made::straightFour();
        const bool half_way = cell % 10 == 9;
        if (half_way || cell % 2 == 1) {
          bar.push_back({made::Drum::KICK, 0.625});
        }
        if (!half_way && cell % 2 == 1) bar[1].at = 0.375;
        return bar;
      };
      const pocket::Measurement bridge =
          measureOf(bridged, made::render(bridged));
      expectEquals((int)bridge.places.size(), 2,
                   "cells half way between two places leave them two");

      made::Program four;
      four.cells = 40;
      four.bar = [](int cell) {
        return cell % 4 == 3 ? made::fillBar() : made::straightFour();
      };
      four.late_ms = [](int cell, int stroke) {
        return 3.0 * made::chanceOf(cell, stroke, 7);
      };
      const pocket::Measurement fills = measureOf(four, made::render(four));
      expectEquals(fills.pattern, 4, "a fill every fourth cell: 4Q");
      expectEquals((int)fills.grooves.size(), 1,
                   "the fill is of the groove it recurs in");
      for (const pocket::Cell& cell : fills.cells) {
        expect(!cell.odd, "a fill played every fourth cell is not odd");
      }

      // The same figure with silence round it: the pattern is read over
      // the cells that are played.
      made::Program padded = four;
      padded.bar = [](int cell) {
        if (cell < 15 || cell > 24) return made::Bar{};
        return cell % 4 == 3 ? made::fillBar() : made::straightFour();
      };
      expectEquals(measureOf(padded, made::render(padded)).pattern, 4,
                   "silence before and after does not shorten the pattern");
    }

    beginTest("(c) a take with no groove is left as played, and says why; a "
              "short stretch of other playing is its own groove; a hit only "
              "some cells play is no usual place");
    {
      for (const int seed : {31, 32, 33}) {
        const made::Program program = randomProgram(40, 6, seed);
        const pocket::Measurement measurement =
            measureOf(program, made::render(program));
        const juce::String tag = "strokes at random, seed " +
                                 juce::String(seed);
        expect(measurement.refusal == pocket::Refusal::NO_GROOVE,
               tag + ": no groove is found");
        expectEquals(measurement.cell_count, 40,
                     tag + ": the take was read to its end");
        expect(!measurement.hits.empty(), tag + ": its hits were found");
        expect(measurement.chance_likeness > 0.0 &&
                   measurement.pattern_mean_likeness <
                       1.4 * measurement.chance_likeness,
               tag + ": its cells are no more alike than chance has them (" +
                   juce::String(measurement.pattern_mean_likeness, 3) +
                   " against " + juce::String(measurement.chance_likeness, 3) +
                   ")");
        // Nothing in the take says what a good cell is: no loop is
        // picked, at any length, and none is judged.
        for (const int length : {1, 4, 12}) {
          expect(pocket::choose(measurement, length, 3).empty(),
                 tag + ": no loop of " + juce::String(length) +
                     "Q is picked");
          expectEquals(pocket::standingOf(measurement, length, 0.0).loop_count,
                       0, tag + ": no loop of " + juce::String(length) +
                              "Q stands anywhere");
        }
        expect(pocket::scoreCells(measurement, {10, 11, 12, 13}).cells.empty(),
               tag + ": a region drawn by hand is not judged either");
        expect(measurement.cells.empty() && measurement.places.empty() &&
                   measurement.grooves.empty(),
               tag + ": no cell, place or groove is published");
        const juce::String verdict = juce::String::fromUTF8(
            pocket::refusalVerdict(measurement, 4).c_str());
        expect(verdict.contains("no groove found") &&
                   verdict.contains("left as played") &&
                   !verdict.contains(juce::String::fromUTF8("±")),
               tag + ": the verdict says so, and claims no spread: " +
                   verdict);
      }
      // The same strokes thrown the same way in every cell are a groove.
      {
        made::Program program = randomProgram(40, 6, 31);
        const std::function<made::Bar(int)> thrown = program.bar;
        program.bar = [thrown](int) { return thrown(7); };
        const pocket::Measurement measurement =
            measureOf(program, made::render(program));
        expect(measurement.refusal == pocket::Refusal::NONE,
               "cell 7's strokes in every cell: a groove is found");
        expectEquals((int)pocket::choose(measurement, 4, 1).size(), 1,
                     "...and a loop is picked from it");
      }

      // Thirty cells of one bar, eight of another, thirty of the first.
      made::Program sections;
      sections.cells = 68;
      sections.bar = [](int cell) {
        return cell >= 30 && cell < 38 ? made::swungBar() : made::evenBar(5);
      };
      sections.late_ms = [](int cell, int stroke) {
        return 4.0 * made::chanceOf(cell, stroke, 9);
      };
      const pocket::Measurement parted =
          measureOf(sections, made::render(sections));
      expectEquals((int)parted.grooves.size(), 2,
                   "eight cells of other playing are a groove of their own");
      expectEquals(parted.grooves[0].cell_count, 60, "the long one first");
      expectEquals(parted.grooves[1].cell_count, 8, "then the eight");
      expect(parted.cells[33].groove == 1 && parted.cells[5].groove == 0 &&
                 parted.cells[50].groove == 0,
             "each cell in its own");

      // A double snare in every fourth cell: the place's usual places are
      // those most of its cells play.
      made::Program doubled;
      doubled.cells = 40;
      doubled.bar = [](int cell) {
        made::Bar bar = made::straightFour();
        if (cell % 4 == 1) {
          bar.push_back({made::Drum::SNARE, 0.600});
          bar.push_back({made::Drum::SNARE, 0.635});
        }
        return bar;
      };
      const pocket::Measurement some =
          measureOf(doubled, made::render(doubled));
      expectEquals((int)some.places.size(), 1, "one place");
      for (const pocket::UsualPlace& usual : some.places[0].usual) {
        expect(usual.share >= 0.5,
               "every usual place is played by half the cells or more (" +
                   juce::String(usual.offset_ms, 0) + " ms: " +
                   juce::String(usual.share, 2) + ")");
        expect(usual.band != pocket::kMidBand ||
                   std::abs(usual.offset_ms - 600.0) > 60.0,
               "the double snare a quarter of the cells play is none");
      }
    }

    beginTest("(c) a one-off fill is odd and never chosen; two grooves give "
              "candidates in Another's order");
    {
      made::Program program;
      program.cells = 40;
      program.bar = [](int cell) {
        if (cell == 17) return made::fillBar();
        return cell >= 10 && cell < 34 ? made::swungBar() : made::evenBar(5);
      };
      program.late_ms = [](int cell, int stroke) {
        return 6.0 * made::chanceOf(cell, stroke, 6);
      };
      const pocket::Measurement measurement =
          measureOf(program, made::render(program));
      expectEquals((int)measurement.grooves.size(), 2, "two grooves");
      expectEquals(measurement.grooves[0].cell_count, 23,
                   "the groove played most comes first: the swung one, less "
                   "its fill");
      expectEquals(measurement.grooves[1].cell_count, 16, "the other groove");
      for (int cell = 0; cell < measurement.cell_count; ++cell) {
        expect(measurement.cells[(size_t)cell].odd == (cell == 17),
               "only the one-off fill is odd (cell " + juce::String(cell) + ")");
      }
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, 4, 4);
      expectEquals((int)candidates.size(), 4, "four candidates");
      expectLegal(measurement, candidates, "two grooves");
      expectEquals(candidates[0].groove, 0,
                   "first the best loop of the groove played most");
      expectEquals(candidates[1].groove, 1, "then the best of the other");
      expectEquals(candidates[2].groove, 0, "then the second-best of the first");
      expectEquals(candidates[3].groove, 1, "then of the other");
      expectEquals(sharedCells(candidates[0], candidates[2]), 0,
                   "a groove's second loop is made of other cells");
      expect(candidates[0].cost <= candidates[2].cost,
             "...and costs no less than its first");
      for (const pocket::Candidate& candidate : candidates) {
        expect(std::find(candidate.cells.begin(), candidate.cells.end(), 17) ==
                   candidate.cells.end(),
               "the odd cell is never chosen");
        for (const int cell : candidate.cells) {
          expectEquals(measurement.cells[(size_t)cell].groove, candidate.groove,
                       "a candidate keeps to one groove");
        }
      }
      // A stretch across the fill is still scored, and says what it holds.
      const pocket::Candidate across =
          pocket::scoreCells(measurement, cellRun(15, 4));
      expect(across.holds_unchosen_cell,
             "a region over an odd cell says it holds one");
    }

    beginTest("(c) the same strokes on a ride and on a hi-hat are two "
              "grooves; a pick keeps to one and Another steps to the other");
    {
      pocket::Tuning ring_left_out;
      ring_left_out.ring_apart_db = 0.0;
      const int high = pocket::kHighBand;

      // Cells 14 to 29 are played on the ride.
      const auto stretch = [](int cell) { return cell >= 14 && cell < 30; };
      const made::Program program = rideProgram(44, stretch);
      const std::vector<float> take = made::render(program);
      const pocket::Measurement measurement = measureOf(program, take);
      expectEquals(measurement.cells[20].hit_count,
                   measurement.cells[5].hit_count,
                   "a bar on the ride holds the hits a bar on the hi-hat does");
      const pocket::Sounds& top = measurement.sounds[high];
      expectEquals(top.turn, 1.0, "the top band holds two sounds, fully apart");
      expect(top.long_db - top.short_db >= 15.0,
             "the ride sounds on where the hi-hat is over (" +
                 juce::String(top.short_db, 1) + " and " +
                 juce::String(top.long_db, 1) + " dB)");
      expectEquals(measurement.sounds[pocket::kLowBand].turn, 0.0,
                   "the kick is one sound");
      expectEquals(measurement.sounds[pocket::kMidBand].turn, 0.0,
                   "the snare is one sound");
      expectEquals((int)measurement.grooves.size(), 2, "two grooves");
      if (measurement.grooves.size() == 2) {
        expectEquals(measurement.grooves[0].cell_count, 28,
                     "the hi-hat's, played most, comes first");
        expectEquals(measurement.grooves[1].cell_count, 16, "then the ride's");
      }
      const double half_way = 0.5 * (top.short_db + top.long_db);
      for (int cell = 0; cell < measurement.cell_count; ++cell) {
        const pocket::Cell& one = measurement.cells[(size_t)cell];
        expect(!one.odd, "no cell is odd (cell " + juce::String(cell) + ")");
        expectEquals(one.groove, stretch(cell) ? 1 : 0,
                     "cell " + juce::String(cell) + " is of its sound's groove");
        expect((one.ring_db[high] > half_way) == stretch(cell),
               "...and rings as its sound does (cell " + juce::String(cell) +
                   ", " + juce::String(one.ring_db[high], 1) + " dB)");
      }
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, 4, 4);
      expectEquals((int)candidates.size(), 4, "four candidates");
      expectLegal(measurement, candidates, "ride and hi-hat");
      if (candidates.size() == 4) {
        expectEquals(candidates[0].groove, 0, "first a loop on the hi-hat");
        expectEquals(candidates[1].groove, 1, "Another: a loop on the ride");
      }
      for (const pocket::Candidate& candidate : candidates) {
        for (const int cell : candidate.cells) {
          expect(stretch(cell) == (candidate.groove == 1),
                 "a pick keeps to one sound (cell " + juce::String(cell) + ")");
        }
      }
      // With the ring left out the strokes are all there is, and they
      // are the same all through.
      const pocket::Measurement without =
          measureOf(program, take, 1, ring_left_out);
      expectEquals((int)without.grooves.size(), 1,
                   "with the ring left out the take is one groove");
      if (!without.grooves.empty()) {
        expectEquals(without.grooves[0].cell_count, 44, "...of every cell");
      }

      // A bar back on the hi-hat now and then does not make the ride's
      // stretch one groove with the hi-hat's: 18, 22 and 26 are played
      // on the hi-hat, and so is 14.
      const auto broken = [](int cell) {
        return cell >= 14 && cell < 30 && cell % 4 != 2;
      };
      const made::Program visited = rideProgram(44, broken);
      const pocket::Measurement parted =
          measureOf(visited, made::render(visited));
      expectEquals((int)parted.grooves.size(), 2,
                   "a stretch on the ride with bars of hi-hat in it is "
                   "still another groove");
      if (parted.grooves.size() == 2) {
        expectEquals(parted.grooves[0].cell_count, 32, "the hi-hat's cells");
        expectEquals(parted.grooves[1].cell_count, 12, "the ride's");
      }
      for (int cell = 0; cell < parted.cell_count; ++cell) {
        expectEquals(parted.cells[(size_t)cell].groove, broken(cell) ? 1 : 0,
                     "cell " + juce::String(cell) + " is of its sound's groove");
      }
      for (const pocket::Candidate& candidate : pocket::choose(parted, 4, 4)) {
        for (const int cell : candidate.cells) {
          expect(broken(cell) == (candidate.groove == 1),
                 "a pick keeps to one sound (cell " + juce::String(cell) + ")");
        }
      }

      // Bars that alternate between the two all through are a figure:
      // one groove, of two places, and a pick holds it whole.
      const made::Program alternating =
          rideProgram(44, [](int cell) { return cell % 2 == 1; });
      const pocket::Measurement figure =
          measureOf(alternating, made::render(alternating));
      expectEquals(figure.sounds[high].turn, 1.0, "two sounds");
      expectEquals(figure.pattern, 2, "the figure comes round every 2Q");
      expectEquals((int)figure.grooves.size(), 1,
                   "bars that alternate between two sounds are one groove");
      expectEquals((int)figure.places.size(), 2, "...of two places");
      const std::vector<pocket::Candidate> loops = pocket::choose(figure, 4, 1);
      expectEquals((int)loops.size(), 1, "a pick");
      if (loops.size() == 1) {
        expectEquals(loops[0].cells.front() % 2,
                     1 - loops[0].cells.back() % 2,
                     "a 4Q pick holds the figure whole");
      }
    }

    beginTest("(c) a take on one sound is read as if the ring were not "
              "there; a crash over a cell's first strokes is no second sound");
    {
      pocket::Tuning ring_left_out;
      ring_left_out.ring_apart_db = 0.0;
      const made::Program plain = straightProgram(
          40, 12.0, 2, [](int cell) { return cell >= 21 && cell <= 24; });
      const std::vector<float> take = made::render(plain);
      const pocket::Measurement with = measureOf(plain, take);
      const pocket::Measurement without =
          measureOf(plain, take, 1, ring_left_out);
      for (int band = 0; band < pocket::kBandCount; ++band) {
        expectEquals(with.sounds[band].turn, 0.0,
                     "one sound in band " + juce::String(band));
      }
      expect(with.likeness == without.likeness,
             "every cell is as alike to every other as with the ring left out");
      const std::vector<pocket::Candidate> picks = pocket::choose(with, 4, 3);
      const std::vector<pocket::Candidate> plain_picks =
          pocket::choose(without, 4, 3);
      expectEquals((int)picks.size(), (int)plain_picks.size(), "as many picks");
      for (size_t index = 0;
           index < std::min(picks.size(), plain_picks.size()); ++index) {
        expect(picks[index].cells == plain_picks[index].cells,
               "the same picks, in the same order");
        expectEquals(picks[index].cost, plain_picks[index].cost,
                     "at the same cost");
      }

      // A room that hisses louder through the first half of the take —
      // 40 dB under a hat's stroke, then 60 dB under — is still one
      // sound: under the ring's floor the band has fallen silent.
      made::Program roomy = straightProgram(40, 3.0, 9, [](int) { return false; });
      roomy.hiss = [](int cell) { return cell < 20 ? 1.4e-3 : 1.4e-4; };
      const pocket::Measurement in_room = measureOf(roomy, made::render(roomy));
      expectEquals(in_room.sounds[pocket::kHighBand].turn, 0.0,
                   "a louder room is no second sound (the top band's two "
                   "lots at " +
                       juce::String(in_room.sounds[pocket::kHighBand].short_db, 1) +
                       " and " +
                       juce::String(in_room.sounds[pocket::kHighBand].long_db, 1) +
                       " dB)");
      expectEquals((int)in_room.grooves.size(), 1, "the take is one groove");
      if (!in_room.grooves.empty()) {
        expectEquals(in_room.grooves[0].cell_count, 40, "...of every cell");
      }

      // A Q of four seconds, and a crash on the one of every fourth
      // cell: it rings over half the cell's strokes, and the cell's ring
      // is what the other half shows.
      made::Program crashed;
      crashed.quantum = 4 * 48000;
      crashed.cells = 24;
      crashed.bar = [](int cell) {
        made::Bar bar = made::straightFour();
        if (cell % 4 == 1) bar.push_back({made::Drum::CRASH, 0.0});
        return bar;
      };
      crashed.late_ms = [](int cell, int stroke) {
        return 3.0 * made::chanceOf(cell, stroke, 14);
      };
      const pocket::Measurement rung =
          measureOf(crashed, made::render(crashed));
      const int high = pocket::kHighBand;
      expectEquals(rung.sounds[high].turn, 0.0,
                   "a crash now and then is no second sound (the top band's "
                   "two lots at " + juce::String(rung.sounds[high].short_db, 1) +
                       " and " + juce::String(rung.sounds[high].long_db, 1) +
                       " dB)");
      expectEquals((int)rung.grooves.size(), 1, "the take is one groove");
      for (int cell = 1; cell + 1 < rung.cell_count; ++cell) {
        expect(!rung.cells[(size_t)cell].odd,
               "a bar with a crash on its one is not odd (cell " +
                   juce::String(cell) + ")");
      }
    }

    beginTest("(c) cells on one sound are as alike as their strokes, however "
              "their rings differ; cells in no place have no say in the sounds");
    {
      pocket::Tuning ring_left_out;
      ring_left_out.ring_apart_db = 0.0;
      const int high = pocket::kHighBand;

      // A hi-hat held a little more or less closed from bar to bar, and
      // cells 14 to 29 on the ride.
      const auto stretch = [](int cell) { return cell >= 14 && cell < 30; };
      made::Program program = rideProgram(44, stretch);
      program.hat_decay_seconds = [](int cell) {
        return made::chanceOf(cell, 0, 31) > 0.0 ? 0.043 : 0.032;
      };
      const std::vector<float> take = made::render(program);
      const pocket::Measurement measurement = measureOf(program, take);
      const pocket::Measurement without =
          measureOf(program, take, 1, ring_left_out);
      const pocket::Sounds& top = measurement.sounds[high];
      double least_hat = 0.0;
      double most_hat = -100.0;
      for (int cell = 0; cell < measurement.cell_count; ++cell) {
        if (stretch(cell)) continue;
        least_hat = std::min(least_hat, measurement.cells[(size_t)cell].ring_db[high]);
        most_hat = std::max(most_hat, measurement.cells[(size_t)cell].ring_db[high]);
      }
      expect(most_hat - least_hat >= 4.0,
             "the hi-hat's bars ring 4 dB or more apart (" +
                 juce::String(least_hat, 1) + " to " + juce::String(most_hat, 1) +
                 " dB)");
      expectEquals(top.turn, 1.0, "the ride is still a second sound");
      double furthest = 0.0;
      for (int a = 0; a < measurement.cell_count; ++a) {
        for (int b = 0; b < measurement.cell_count; ++b) {
          if (stretch(a) != stretch(b)) continue;
          furthest = std::max(
              furthest, (double)std::abs(measurement.likenessOf(a, b) -
                                         without.likenessOf(a, b)));
        }
      }
      expect(furthest < 1.0e-4,
             "two cells on one sound are as alike as with the ring left out "
             "(the furthest pair is " + juce::String(furthest, 4) + " off)");
      expectEquals((int)measurement.grooves.size(), 2, "two grooves");
      for (int cell = 0; cell < measurement.cell_count; ++cell) {
        expectEquals(measurement.cells[(size_t)cell].groove, stretch(cell) ? 1 : 0,
                     "cell " + juce::String(cell) + " is of its sound's groove");
        expectEquals(measurement.cells[(size_t)cell].sound[high],
                     stretch(cell) ? 1.0 : 0.0,
                     "...and stands on its sound, not between the two");
      }

      // Three bars of crashes at the end, no two alike: they are in no
      // place, and a take played on one hi-hat stays one sound.
      made::Program ended = straightProgram(40, 3.0, 17, [](int) { return false; });
      ended.bar = [](int cell) {
        if (cell == 37) return made::Bar{{made::Drum::CRASH, 0.0}};
        if (cell == 38) {
          return made::Bar{{made::Drum::CRASH, 0.25}, {made::Drum::CRASH, 0.6}};
        }
        if (cell == 39) return made::Bar{{made::Drum::CRASH, 0.4}};
        return made::straightFour();
      };
      const std::vector<float> ended_take = made::render(ended);
      const pocket::Measurement crashes = measureOf(ended, ended_take);
      const pocket::Measurement plain =
          measureOf(ended, ended_take, 1, ring_left_out);
      for (int band = 0; band < pocket::kBandCount; ++band) {
        expectEquals(crashes.sounds[band].turn, 0.0,
                     "cells in no place make no second sound (band " +
                         juce::String(band) + ")");
      }
      expect(crashes.likeness == plain.likeness,
             "...and every cell is as alike to every other as with the ring "
             "left out");

      // A ring is read up to the next stroke: the same open hi-hat with
      // its strokes 99 ms apart and 101 ms apart rings the same.
      double rings[2] = {0.0, 0.0};
      for (int which = 0; which < 2; ++which) {
        made::Program spaced = straightProgram(12, 0.0, 3, [](int) { return true; });
        spaced.quantum = which == 0 ? 38016 : 38784;
        spaced.hat_decay_seconds = [](int) { return 0.043; };
        const pocket::Measurement read = measureOf(spaced, made::render(spaced));
        rings[which] = read.cells.size() > 5 ? read.cells[5].ring_db[high] : 0.0;
      }
      expect(std::abs(rings[0] - rings[1]) < 0.8,
             "strokes 99 ms and 101 ms apart ring the same (" +
                 juce::String(rings[0], 1) + " and " + juce::String(rings[1], 1) +
                 " dB)");
    }

    beginTest("(c) a cell with no stroke to read stands half way between the "
              "two sounds; a take refused once its sounds count says what "
              "they are");
    {
      pocket::Tuning ring_left_out;
      ring_left_out.ring_apart_db = 0.0;
      const int high = pocket::kHighBand;

      // Cells 14 to 29 on the ride, and cell 6 its two kicks alone: no
      // stroke in the top band, where a snare's crack is one.
      const auto stretch = [](int cell) { return cell >= 14 && cell < 30; };
      made::Program program = rideProgram(44, stretch);
      const std::function<made::Bar(int)> played = program.bar;
      program.bar = [played](int cell) {
        made::Bar bar = played(cell);
        if (cell == 6) bar.resize(2);
        return bar;
      };
      const std::vector<float> take = made::render(program);
      // Whatever share of the way is between the two sounds: a fifth of
      // it, or none of it — every other cell on the nearer sound.
      for (const double between : {0.2, 0.0}) {
        pocket::Tuning shared;
        shared.ring_between_share = between;
        const pocket::Measurement measurement =
            measureOf(program, take, 1, shared);
        const juce::String tag =
            "with " + juce::String(between, 1) + " of the way between: ";
        const pocket::Sounds& top = measurement.sounds[high];
        expectEquals(top.turn, 1.0, tag + "the top band holds two sounds");
        if (measurement.cells.size() != 44) continue;
        const pocket::Cell& unread = measurement.cells[6];
        expectWithinAbsoluteError(
            unread.ring_db[high], 0.5 * (top.short_db + top.long_db), 1.0e-9,
            tag + "a cell with no stroke in the band is given the point half "
                  "way between its sounds");
        expectWithinAbsoluteError(unread.sound[high], 0.5, 1.0e-9,
                                  tag + "...and stands half way");
        expectEquals(measurement.cells[5].sound[high], 0.0,
                     tag + "a cell on the hi-hat stands on it");
        expectEquals(measurement.cells[20].sound[high], 1.0,
                     tag + "a cell on the ride stands on it");
      }

      // One figure for the right hand in every bar, on the ride in bars
      // no rule picks and on the hi-hat in the rest; the kick and the
      // snare fall where chance puts them, bar by bar. The right hand is
      // all that makes the bars alike, and once its two sounds count it
      // does so only for two bars on one sound.
      made::Program mixed;
      mixed.cells = 40;
      mixed.bar = [](int cell) {
        const made::Drum cymbal = made::chanceOf(cell, 0, 77) > 0.0
                                      ? made::Drum::RIDE
                                      : made::Drum::HAT;
        made::Bar bar;
        for (const double at : {0.0, 0.11, 0.3, 0.37, 0.61, 0.83}) {
          bar.push_back({cymbal, at});
        }
        for (int stroke = 0; stroke < 4; ++stroke) {
          bar.push_back({stroke % 2 == 0 ? made::Drum::KICK : made::Drum::SNARE,
                         0.5 + 0.47 * made::chanceOf(cell, stroke, 41)});
        }
        return bar;
      };
      const std::vector<float> mixed_take = made::render(mixed);
      // With no groove floor, how far over chance its cells are alike.
      pocket::Tuning no_floor;
      no_floor.groove_over_chance = 0.0;
      pocket::Tuning no_floor_ring_left_out = no_floor;
      no_floor_ring_left_out.ring_apart_db = 0.0;
      const pocket::Measurement by_strokes =
          measureOf(mixed, mixed_take, 1, no_floor_ring_left_out);
      const pocket::Measurement by_sounds =
          measureOf(mixed, mixed_take, 1, no_floor);
      expect(by_strokes.refusal == pocket::Refusal::NONE &&
                 by_sounds.refusal == pocket::Refusal::NONE,
             "with no groove floor the take is measured either way");
      expectEquals(by_sounds.sounds[high].turn, 1.0, "...and holds two sounds");
      const double strokes_over_chance =
          by_strokes.pattern_mean_likeness / by_strokes.chance_likeness;
      const double sounds_over_chance =
          by_sounds.pattern_mean_likeness / by_sounds.chance_likeness;
      expect(sounds_over_chance < strokes_over_chance - 0.1,
             "its cells are less alike over chance once their sounds count (" +
                 juce::String(strokes_over_chance, 2) + " by the strokes, " +
                 juce::String(sounds_over_chance, 2) + " by the sounds)");
      // A groove floor between the two: the places are formed by the
      // strokes, the sounds are read among them, and the take is refused
      // at the second forming.
      pocket::Tuning strict;
      strict.groove_over_chance =
          0.5 * (strokes_over_chance + sounds_over_chance);
      pocket::Tuning strict_ring_left_out = strict;
      strict_ring_left_out.ring_apart_db = 0.0;
      expect(measureOf(mixed, mixed_take, 1, strict_ring_left_out).refusal ==
                 pocket::Refusal::NONE,
             "under that floor the strokes alone are a groove");
      const pocket::Measurement refused =
          measureOf(mixed, mixed_take, 1, strict);
      expect(refused.refusal == pocket::Refusal::NO_GROOVE,
             "...and the take is refused once its sounds count");
      expectEquals(refused.sounds[high].turn, 1.0,
                   "the refused take says it holds two sounds in the top band");
      expectEquals(refused.sounds[high].short_db,
                   by_sounds.sounds[high].short_db, "...the hi-hat's ring");
      expectEquals(refused.sounds[high].long_db,
                   by_sounds.sounds[high].long_db, "...and the ride's");
      expect(refused.cells.empty() && refused.grooves.empty(),
             "no cell or groove is published");
      // A take refused at the first forming has no cell in a place to
      // read a sound among.
      const made::Program thrown = randomProgram(40, 6, 31);
      const pocket::Measurement unformed =
          measureOf(thrown, made::render(thrown));
      expect(unformed.refusal == pocket::Refusal::NO_GROOVE,
             "strokes at random hold no groove");
      for (int band = 0; band < pocket::kBandCount; ++band) {
        expect(unformed.sounds[band].turn == 0.0 &&
                   unformed.sounds[band].short_db == 0.0 &&
                   unformed.sounds[band].long_db == 0.0,
               "...and no sound is read in band " + juce::String(band));
      }
    }

    // ------------------------------------------------------------------
    beginTest("(d) a planted best stretch is the pick, as one piece");
    made::Program stretch_program = straightProgram(
        40, 12.0, 2, [](int cell) { return cell >= 21 && cell <= 24; });
    const std::vector<float> stretch_take = made::render(stretch_program);
    const pocket::Measurement stretch = measureOf(stretch_program, stretch_take);
    const std::vector<pocket::Candidate> stretch_candidates =
        pocket::choose(stretch, 4, 3);
    {
      expectEquals((int)stretch_candidates.size(), 3, "three candidates");
      expectLegal(stretch, stretch_candidates, "the planted stretch");
      const pocket::Candidate& pick = stretch_candidates[0];
      expect(pick.cells == cellRun(21, 4), "the pick is cells 21 to 24");
      expectEquals((int)pick.pieces.size(), 1, "one piece: an unbroken run");
      expectEquals((int)pick.seams.size(), 1, "its only seam is the wrap");
      expect(pick.seams[0].wrap, "...marked as the wrap");
      expect(pick.clean, "a tight run with a quiet wrap is clean");
      expect(pick.spread_ms <= 4.0,
             "its spread is a few ms (" + juce::String(pick.spread_ms, 1) + ")");
      expectEquals(pick.top_cell, 21, "the top is its first cell");
      expectEquals(pick.top, (int64_t)21 * stretch.quantum,
                   "...on that cell's Q line");
      // The lead: the region starts a few ms before the Q line, and ends
      // the same few ms before its last line.
      const int64_t lead = (int64_t)21 * stretch.quantum - pick.pieces[0].start;
      expectEquals(lead, pick.seams[0].lead, "the piece starts at its lead");
      expect(lead >= 0 &&
                 lead <= (int64_t)(tuning.lead_longest_ms * 48.0),
             "a lead of at most 30 ms");
      expectEquals(pick.pieces[0].end, (int64_t)25 * stretch.quantum - lead,
                   "both sides of the wrap take the same lead");
      for (size_t index = 1; index < stretch_candidates.size(); ++index) {
        expectEquals(sharedCells(pick, stretch_candidates[index]), 0,
                     "the next candidates are made of other cells");
        expect(stretch_candidates[index].cost > pick.cost,
               "...and cost more");
      }
      const juce::String verdict = juce::String::fromUTF8(
          pocket::verdictOf(stretch, pick).c_str());
      expect(verdict.startsWith(juce::String::fromUTF8(
                 "Pocket: 21–24 of 40 · 4Q · ±")),
             "the verdict names the cells, the take and the length: " + verdict);
      expect(verdict.endsWith("seams clean"), "...and the seams: " + verdict);
    }

    beginTest("(d) a planted flub is dropped by a splice: the brief's "
              "57 to 59 + 71 of 168");
    {
      made::Program program;
      program.cells = 168;
      program.bar = [](int cell) {
        made::Bar bar = made::straightFour();
        if (cell == 60) bar.erase(bar.begin() + 1);  // its second kick is fluffed
        return bar;
      };
      program.late_ms = [](int cell, int stroke) {
        const bool tight = (cell >= 57 && cell <= 60) || cell == 71;
        if (cell == 60 && stroke == 0) return -25.0;  // and its first rushed
        // The cell before the tight run opens badly too — its kicks late,
        // its first snare early — so the run cannot grow back.
        if (cell == 56 && stroke <= 2) return stroke == 2 ? -35.0 : 35.0;
        return (tight ? 1.0 : 25.0) * made::chanceOf(cell, stroke, 3);
      };
      const pocket::Measurement measurement =
          measureOf(program, made::render(program));
      expectEquals(measurement.cell_count, 168, "168 cells");
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, 4, 3);
      expectEquals((int)candidates.size(), 3, "three candidates");
      expectLegal(measurement, candidates, "the flub");
      const pocket::Candidate& pick = candidates[0];
      expect(pick.cells == std::vector<int>({57, 58, 59, 71}),
             "the pick is 57, 58, 59 and 71: " +
                 juce::String::fromUTF8(
                     pocket::verdictOf(measurement, pick).c_str()));
      expectEquals((int)pick.pieces.size(), 2, "two pieces");
      const int64_t quantum = measurement.quantum;
      expectEquals(pick.pieces[1].start - pick.pieces[0].end, 11 * quantum,
                   "the splice skips 11Q");
      expectEquals(pick.pieces[1].end - pick.pieces[0].start, 15 * quantum,
                   "the wrap goes back 15Q");
      expectEquals((pick.pieces[0].end - pick.pieces[0].start) +
                       (pick.pieces[1].end - pick.pieces[1].start),
                   4 * quantum, "the pieces sum to 4Q");
      expectEquals(pick.top_cell, 57, "the top is the longest run's first cell");
      expect(!pick.seams[0].wrap && pick.seams[1].wrap,
             "the splice, then the wrap");
      expectEquals(pick.seams[0].from_cell, 59, "the splice leaves 59");
      expectEquals(pick.seams[0].to_cell, 71, "...for 71");
      expect(juce::String::fromUTF8(pocket::verdictOf(measurement, pick).c_str())
                 .startsWith(juce::String::fromUTF8(
                     "Pocket: 57–59 + 71 of 168 · 4Q · ±")),
             "the verdict reads as the brief's");
      // The unbroken runs beside it cost more: through the flub, and
      // through the loose cell before.
      expect(pocket::scoreCells(measurement, cellRun(57, 4)).cost > pick.cost,
             "57 to 60, through the flub, costs more");
      expect(pocket::scoreCells(measurement, cellRun(56, 4)).cost > pick.cost,
             "56 to 59, through the badly opened cell, costs more");
      expect(measurement.cells[60].cost > 2.0 * measurement.cells[71].cost,
             "the flubbed cell costs over twice the clean one");
      // The pick's cost is the search's own best, and stands first.
      const pocket::Standing standing =
          pocket::standingOf(measurement, 4, pick.cost);
      expectEquals(standing.rank, 1, "no first cell has a cheaper loop");
      expectWithinAbsoluteError(standing.best_cost, pick.cost, 1.0e-6,
                                "the search's cost is the scored cost");
      expect(standing.run_rank == 1,
             "no unbroken run of the take costs less than the spliced pick");
      expectEquals(pick.seams[0].unlikeness, 0.0,
                   "the splice lands in the playing's own succession");
    }

    beginTest("(d) a splice is not charged for what it skips: a one-off "
              "fill or a bar of silence at 60 is dropped the same way");
    for (const bool silent : {false, true}) {
      const juce::String tag = silent ? "silence at 60" : "a fill at 60";
      made::Program program;
      program.cells = 168;
      program.bar = [silent](int cell) {
        if (cell != 60) return made::straightFour();
        return silent ? made::Bar{} : made::fillBar();
      };
      program.late_ms = [](int cell, int stroke) {
        const bool tight = (cell >= 57 && cell <= 60) || cell == 71;
        if (cell == 56 && stroke <= 2) return stroke == 2 ? -35.0 : 35.0;
        return (tight ? 1.0 : 25.0) * made::chanceOf(cell, stroke, 3);
      };
      const pocket::Measurement measurement =
          measureOf(program, made::render(program));
      expect(measurement.cells[60].odd, tag + ": the cell is odd");
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, 4, 1);
      expectLegal(measurement, candidates, tag);
      expect(candidates[0].cells == std::vector<int>({57, 58, 59, 71}),
             tag + ": the pick is 57, 58, 59 and 71: " +
                 juce::String::fromUTF8(
                     pocket::verdictOf(measurement, candidates[0]).c_str()));
      const pocket::Seam splice = pocket::judgeSeam(measurement, 59, 71);
      expectEquals(splice.unlikeness, 0.0,
                   tag + ": the splice over it lands where the playing goes");
      expect(splice.cost < 6.0,
             tag + ": and costs little beside its toll (" +
                 juce::String(splice.cost, 1) + ")");
    }

    beginTest("(d) a cell played late is laid on its places by its lean, "
              "however close the next place lies");
    {
      // Sixteen hats to a 960 ms Q: 60 ms apart. Cell 10 is 31 ms late —
      // nearer the next hat's place than its own.
      made::Program hats;
      hats.cells = 24;
      hats.quantum = 46080;
      hats.bar = [](int) {
        made::Bar bar = {{made::Drum::KICK, 0.0}, {made::Drum::SNARE, 0.5}};
        for (int hat = 0; hat < 16; ++hat) {
          bar.push_back({made::Drum::HAT, hat / 16.0});
        }
        return bar;
      };
      hats.late_ms = [](int cell, int) { return cell == 10 ? 31.0 : 0.0; };
      const pocket::Measurement late = measureOf(hats, made::render(hats));
      expectWithinAbsoluteError(late.cells[10].lean_ms, 31.0, 2.0,
                                "the cell is read 31 ms behind, not 29 ahead");
      expectWithinAbsoluteError(late.cells[11].lean_ms, 0.0, 2.0,
                                "and the cell after it not at all");
      // Close places of one drum: each hit is still laid on its own.
      made::Program close;
      close.cells = 24;
      close.bar = [](int) {
        return made::Bar{{made::Drum::SNARE, 0.0},
                         {made::Drum::SNARE, 0.05},
                         {made::Drum::SNARE, 0.3},
                         {made::Drum::SNARE, 0.6}};
      };
      close.late_ms = [](int cell, int stroke) {
        if (cell != 10) return 0.0;
        return stroke == 0 ? 26.0 : (stroke == 1 ? 30.0 : 28.0);
      };
      const pocket::Measurement pair = measureOf(close, made::render(close));
      expectWithinAbsoluteError(pair.cells[10].lean_ms, 28.0, 2.0,
                                "a cell 28 ms behind on places 50 ms apart");
      expect(pair.cells[10].scatter_ms <= 4.0 &&
                 pair.cells[10].missed_places == 0,
             "with every hit on its own place (scatter " +
                 juce::String(pair.cells[10].scatter_ms, 1) + " ms)");
      // The reach is held round where a place stands with the cell's lean
      // on it. Cell 10 of straight fours is 30 ms behind, and its first
      // snare somewhere else: 15 ms further behind it is 15 out, as it
      // is 15 ms the other way; 65 ms ahead of the cell it is on no place.
      const auto leaningCell = [](double snare_ms) {
        made::Program program;
        program.cells = 24;
        program.bar = [](int) { return made::straightFour(); };
        program.late_ms = [snare_ms](int cell, int stroke) {
          if (cell != 10) return 0.0;
          return stroke == 2 ? snare_ms : 30.0;
        };
        return measureOf(program, made::render(program)).cells[10];
      };
      const pocket::Cell behind = leaningCell(45.0);
      const pocket::Cell ahead = leaningCell(15.0);
      const pocket::Cell out_of_reach = leaningCell(-35.0);
      expectWithinAbsoluteError(behind.lean_ms, 30.0, 2.0,
                                "the cell is read 30 ms behind");
      expectEquals(behind.missed_places, 0,
                   "a snare 15 ms behind a cell that leans 30 is laid on "
                   "its place");
      expectEquals(ahead.missed_places, 0, "as one 15 ms ahead of it is");
      expectWithinAbsoluteError(
          behind.scatter_ms, ahead.scatter_ms, 0.5,
          "and the two cells read as scattered as each other");
      expectEquals(out_of_reach.missed_places, 1,
                   "a snare 65 ms ahead of the cell's lean is on no place");
      expect(out_of_reach.scatter_ms > behind.scatter_ms + 3.0,
             "and its cell reads the more scattered (" +
                 juce::String(out_of_reach.scatter_ms, 1) + " against " +
                 juce::String(behind.scatter_ms, 1) + " ms)");
    }

    beginTest("(d) a sliced hit and a lean step each decide a pick, and "
              "the verdict names them; company is kept inside the choice; "
              "dropped hits are not called tight");
    {
      // Twelve cells alike in everything: the first run that may be
      // chosen, 1 to 4, is the pick.
      const std::vector<double> even(12, 5.0);
      const pocket::Measurement plain = handMade(even);
      const std::vector<pocket::Candidate> first = pocket::choose(plain, 4, 1);
      expect(first[0].cells == cellRun(1, 4), "alike cells: the earliest run");
      expect(first[0].clean, "...and it is clean");

      // A strong hit sits on line 5, where 1 to 4 would be cut.
      pocket::Measurement sliced = handMade(even);
      sliced.line_sliced[5] = 1.0f;
      judgeJumps(sliced);
      const pocket::Candidate cut = pocket::scoreCells(sliced, cellRun(1, 4));
      expectEquals(cut.seams[0].sliced, 1.0, "the wrap of 1 to 4 slices it");
      expectWithinAbsoluteError(cut.seams[0].cost, 30.0, 1.0e-6,
                                "a strong hit sliced costs 30");
      expect(!cut.clean, "a loop that slices a hit is not clean");
      expect(juce::String::fromUTF8(pocket::verdictOf(sliced, cut).c_str())
                 .endsWith("seam 4" + juce::String::fromUTF8("→") +
                           "1: a sliced hit"),
             "and the verdict names the sliced hit");
      const std::vector<pocket::Candidate> past_it =
          pocket::choose(sliced, 4, 1);
      expect(past_it[0].cells == cellRun(2, 4),
             "the pick moves on to 2 to 5, which slices nothing");
      expect(past_it[0].clean, "...and is clean");

      // Cell 4 ends 15 ms behind and cell 1 starts 10 ms ahead.
      pocket::Measurement stepped = handMade(even);
      stepped.cells[4].tail_lean_ms = 15.0;
      stepped.cells[1].head_lean_ms = -10.0;
      judgeJumps(stepped);
      const pocket::Candidate step = pocket::scoreCells(stepped, cellRun(1, 4));
      expectWithinAbsoluteError(step.seams[0].lean_step_ms, 25.0, 1.0e-9,
                                "the wrap of 1 to 4 steps 25 ms");
      expectWithinAbsoluteError(step.seams[0].cost, 26.0, 1.0e-6,
                                "13 ms over the step, at 2 a ms: 26");
      expect(!step.clean, "a loop with a lean step is not clean");
      expect(juce::String::fromUTF8(pocket::verdictOf(stepped, step).c_str())
                 .endsWith("seam 4" + juce::String::fromUTF8("→") +
                           "1: 25 ms lean step"),
             "and the verdict names the lean step");
      expect(pocket::choose(stepped, 4, 1)[0].cells == cellRun(2, 4),
             "the pick moves on to 2 to 5");

      // Company: tight cells 10 to 12, 14 and 17. Alone the pick takes
      // 14; with loops beside it that come round every 4Q it takes 17,
      // whose jumps are whole cycles.
      made::Program program;
      program.cells = 40;
      program.bar = [](int) { return made::straightFour(); };
      program.late_ms = [](int cell, int stroke) {
        const bool tight =
            (cell >= 10 && cell <= 12) || cell == 14 || cell == 17;
        const double loose_ms = tight ? (cell == 17 ? 3.0 : 1.0) : 25.0;
        return loose_ms * made::chanceOf(cell, stroke, 41);
      };
      const std::vector<float> take = made::render(program);
      const pocket::Measurement alone = measureOf(program, take);
      const pocket::Measurement kept = measureOf(program, take, 4);
      expect(pocket::choose(alone, 4, 1)[0].cells ==
                 std::vector<int>({10, 11, 12, 14}),
             "alone: 10 to 12 and 14");
      const pocket::Candidate in_company = pocket::choose(kept, 4, 1)[0];
      expect(in_company.cells == std::vector<int>({10, 11, 12, 17}),
             "in company of 4Q: 10 to 12 and 17");
      for (const pocket::Seam& seam : in_company.seams) {
        expect(seam.in_company, "every seam of it a whole number of cycles");
      }

      // Cells 20 to 23 drop three of the eight hats, on the dot.
      made::Program dropping;
      dropping.cells = 40;
      dropping.bar = [](int cell) {
        made::Bar bar = made::straightFour();
        if (cell >= 20 && cell <= 23) {
          for (const int stroke : {9, 7, 5}) bar.erase(bar.begin() + stroke);
        }
        return bar;
      };
      const pocket::Measurement dropped =
          measureOf(dropping, made::render(dropping));
      const pocket::Candidate thin =
          pocket::scoreCells(dropped, cellRun(20, 4));
      const pocket::Candidate full =
          pocket::scoreCells(dropped, cellRun(10, 4));
      expect(full.spread_ms <= 2.0, "the whole bars lie on their places");
      expect(thin.spread_ms >= 5.0,
             "the bars that drop hats are not called as tight (" +
                 juce::String(thin.spread_ms, 1) + " ms)");
      expect(thin.cost > full.cost + 40.0, "and cost far more");
      // Fewer strokes of the same drum are no other sound.
      expectEquals(dropped.sounds[pocket::kHighBand].turn, 0.0,
                   "bars that drop hats are on the sound the rest are on");
      expectWithinAbsoluteError(
          dropped.cells[21].ring_db[pocket::kHighBand],
          dropped.cells[10].ring_db[pocket::kHighBand], 1.0,
          "and ring as the whole bars do");
    }

    beginTest("(d) a crash ringing across a line is measured, named and "
              "passed over; an early downbeat is cut ahead of, not sliced");
    {
      made::Program program;
      program.cells = 40;
      program.bar = [](int cell) {
        made::Bar bar = made::straightFour();
        if (cell == 13) bar.push_back({made::Drum::CRASH, 0.75});
        return bar;
      };
      program.late_ms = [](int cell, int stroke) {
        const bool tight =
            (cell >= 10 && cell <= 13) || (cell >= 25 && cell <= 28);
        // Cell 25's downbeat — its kick and its hat — is 12 ms early.
        if (cell == 25 && (stroke == 0 || stroke == 4)) return -12.0;
        return (tight ? 1.0 : 12.0) * made::chanceOf(cell, stroke, 4);
      };
      const pocket::Measurement measurement =
          measureOf(program, made::render(program));
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, 4, 2);
      expectLegal(measurement, candidates, "the crash");
      expect(candidates[0].cells == cellRun(25, 4),
             "the pick is the stretch with no crash over its end: 25 to 28");
      const pocket::Candidate crashed =
          pocket::scoreCells(measurement, cellRun(10, 4));
      expectEquals((int)crashed.seams.size(), 1,
                   "10 to 13 has one seam, its wrap");
      expect(crashed.seams[0].ringing_step_db > tuning.ringing_step_db,
             "its wrap cuts the crash: a step of " +
                 juce::String(crashed.seams[0].ringing_step_db, 1) + " dB");
      expectEquals(crashed.seams[0].ringing_band, (int)pocket::kHighBand,
                   "...in the cymbals' band");
      expect(crashed.seams[0].cost >=
                 tuning.ringing_weight * (crashed.seams[0].ringing_step_db -
                                          tuning.ringing_step_db),
             "...and the seam is charged for every dB over the step");
      expect(!crashed.clean, "so it is not clean");
      expect(juce::String::fromUTF8(
                 pocket::verdictOf(measurement, crashed).c_str())
                 .contains("dB ringing step"),
             "and the verdict names the ringing step");
      expect(crashed.cost > candidates[0].cost, "it costs more than the pick");

      // The early downbeat: the wrap is cut one fade or more ahead of it.
      const pocket::Seam& wrap = candidates[0].seams[0];
      expectEquals(wrap.sliced, 0.0, "the wrap slices no hit");
      expect(wrap.lead_ms >= 12.0 + tuning.fade_ms,
             "its lead clears the downbeat played 12 ms early by one fade (" +
                 juce::String(wrap.lead_ms, 0) + " ms)");
      expect(wrap.lead_ms <= tuning.lead_longest_ms, "...within the longest lead");
      const int64_t fade = (int64_t)(tuning.fade_ms * 48.0);
      const int64_t attack = (int64_t)(tuning.attack_ms * 48.0);
      // Where the loop picks up, and where it leaves.
      for (const int64_t cut :
           {candidates[0].pieces[0].start, candidates[0].pieces[0].end}) {
        for (const pocket::Hit& hit : measurement.hits) {
          expect(hit.position <= cut - attack || hit.position >= cut + fade,
                 "no hit starts just before a cut or inside its fade");
        }
      }
      // The downbeat it clears, as measured.
      bool cleared = false;
      for (const pocket::Hit& hit : measurement.hits) {
        const int64_t line = (int64_t)25 * measurement.quantum;
        if (hit.band == pocket::kLowBand && hit.position < line &&
            hit.position > line - 48 * 20) {
          cleared = hit.position >= candidates[0].pieces[0].start + fade;
        }
      }
      expect(cleared, "the early kick is found before its line, after the cut");
    }

    beginTest("(d) a lean that steps is measured, named and passed over");
    {
      made::Program program;
      program.cells = 40;
      program.bar = [](int) { return made::straightFour(); };
      program.late_ms = [](int cell, int stroke) {
        const bool tight =
            (cell >= 10 && cell <= 13) || (cell >= 30 && cell <= 33);
        double lean = 0.0;
        if (cell == 30 || cell == 31) lean = 15.0;   // behind
        if (cell == 32 || cell == 33) lean = -10.0;  // ahead
        return lean + (tight ? 1.0 : 12.0) * made::chanceOf(cell, stroke, 5);
      };
      const pocket::Measurement measurement =
          measureOf(program, made::render(program));
      expectWithinAbsoluteError(measurement.cells[30].lean_ms, 15.0, 3.0,
                                "cell 30 is measured 15 ms behind");
      expectWithinAbsoluteError(measurement.cells[31].lean_ms, 15.0, 3.0,
                                "cell 31 too");
      expectWithinAbsoluteError(measurement.cells[32].lean_ms, -10.0, 3.0,
                                "cell 32 is measured 10 ms ahead");
      expectWithinAbsoluteError(measurement.cells[11].lean_ms, 0.0, 3.0,
                                "a cell played on its places does not lean");
      const pocket::Candidate stepped =
          pocket::scoreCells(measurement, cellRun(30, 4));
      expectWithinAbsoluteError(stepped.seams[0].lean_step_ms, 25.0, 4.0,
                                "the wrap from 33 back to 30 steps 25 ms");
      expect(stepped.seams[0].cost >=
                 tuning.lean_step_weight *
                     (stepped.seams[0].lean_step_ms - tuning.lean_step_ms),
             "...and the seam is charged for every ms over the step");
      expect(!stepped.clean, "so it is not clean");
      expect(juce::String::fromUTF8(
                 pocket::verdictOf(measurement, stepped).c_str())
                 .contains("ms lean step"),
             "and the verdict names the lean step");
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, 4, 1);
      expectLegal(measurement, candidates, "the lean step");
      expect(candidates[0].cells == cellRun(10, 4),
             "the pick is the tight stretch that sits on its places: 10 to 13");
    }

    // ------------------------------------------------------------------
    beginTest("(e) the search is exact: its pick is the cheapest of every "
              "chain of a small take");
    {
      made::Program program = straightProgram(
          16, 15.0, 11, [](int cell) { return cell == 3 || cell == 9; });
      const pocket::Measurement measurement =
          measureOf(program, made::render(program));
      const int length = 5;
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, length, 1);
      expectEquals((int)candidates.size(), 1, "a pick");
      expectLegal(measurement, candidates, "the small take");
      // Every rising choice of five cells that may be chosen.
      std::vector<int> may;
      for (int cell = 1; cell < measurement.cell_count - 1; ++cell) {
        if (!measurement.cells[(size_t)cell].odd) may.push_back(cell);
      }
      double least = 1.0e18;
      std::vector<int> cheapest;
      int chains = 0;
      std::vector<int> picked((size_t)length);
      std::function<void(int, int)> walk = [&](int from, int depth) {
        if (depth == length) {
          const pocket::Candidate scored = pocket::scoreCells(measurement, picked);
          if ((int)scored.pieces.size() > pocket::kMaxPieces) return;
          ++chains;
          if (scored.cost < least - 1.0e-9) {
            least = scored.cost;
            cheapest = picked;
          }
          return;
        }
        for (int index = from; index < (int)may.size(); ++index) {
          picked[(size_t)depth] = may[(size_t)index];
          walk(index + 1, depth + 1);
        }
      };
      walk(0, 0);
      expect(chains > 1000, "over a thousand chains were scored (" +
                                juce::String(chains) + ")");
      expectWithinAbsoluteError(candidates[0].cost, least, 1.0e-6,
                                "the pick costs what the cheapest chain does");
      expect(candidates[0].cells == cheapest, "and is that chain");
    }

    beginTest("(e) the search is exact where every jump has its own cost "
              "and the eight pieces bind; a cost's standing is counted "
              "truly");
    for (int trial = 0; trial < 4; ++trial) {
      // Twenty-two cells of uneven cost, every jump at a cost of its own:
      // four such takes, so the cheapest loop is not always the one the
      // search tries first.
      const juce::String which = " (take " + juce::String(trial) + ")";
      const int count = 22;
      const int length = 10;
      std::vector<double> costs((size_t)count);
      for (int cell = 0; cell < count; ++cell) {
        costs[(size_t)cell] =
            20.0 + 15.0 * made::chanceOf(cell, 0, 61 + 10 * trial);
      }
      pocket::Measurement measurement = handMade(costs);
      for (int from = 0; from < count; ++from) {
        for (int to = 0; to < count; ++to) {
          if (to == from + 1) continue;
          measurement.jump_cost[(size_t)from * (size_t)count + (size_t)to] =
              (float)(4.0 + 4.0 * made::chanceOf(from, to, 62 + 10 * trial));
        }
      }
      const auto jumpOf = [&measurement, count](int from, int to) {
        return (double)
            measurement.jump_cost[(size_t)from * (size_t)count + (size_t)to];
      };
      // Every rising chain of ten of the cells that may be chosen, costed
      // from the tables alone; the cheapest per first cell.
      const double none = 1.0e18;
      std::vector<double> best_from((size_t)count, none);
      double least = none;
      std::vector<int> cheapest;
      int chains = 0;
      std::vector<int> picked;
      std::function<void(int, double, int)> walk = [&](int next, double cost,
                                                       int pieces) {
        if ((int)picked.size() == length) {
          const double closed = cost + jumpOf(picked.back(), picked.front());
          ++chains;
          best_from[(size_t)picked.front()] =
              std::min(best_from[(size_t)picked.front()], closed);
          if (closed < least) {
            least = closed;
            cheapest = picked;
          }
          return;
        }
        for (int cell = next; cell < count - 1; ++cell) {
          const bool jump = !picked.empty() && cell != picked.back() + 1;
          if (jump && pieces == pocket::kMaxPieces) break;
          picked.push_back(cell);
          walk(cell + 1,
               cost + costs[(size_t)cell] +
                   (jump ? jumpOf(picked[picked.size() - 2], cell) +
                               tuning.splice_toll
                         : 0.0),
               pieces + (jump ? 1 : 0));
          picked.pop_back();
        }
      };
      walk(1, 0.0, 1);
      expect(chains > 100000, "over a hundred thousand chains were costed (" +
                                  juce::String(chains) + ")");
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, length, 1);
      expectLegal(measurement, candidates, "uneven jumps");
      expectWithinAbsoluteError(
          candidates[0].cost, least, 1.0e-4,
          "the pick costs what the cheapest chain does" + which);
      expect(candidates[0].cells == cheapest, "and is that chain" + which);
      expect((int)candidates[0].pieces.size() >= 2,
             "a spliced one: the jumps were weighed" + which);
      // The standing of a cost in the middle of the first cells' bests.
      std::vector<double> bests;
      for (const double best : best_from) {
        if (best < none) bests.push_back(best);
      }
      std::sort(bests.begin(), bests.end());
      expect(bests.size() >= 6, "several first cells have a loop");
      const size_t middle = bests.size() / 2;
      const double between = 0.5 * (bests[middle - 1] + bests[middle]);
      const pocket::Standing standing =
          pocket::standingOf(measurement, length, between);
      expectEquals(standing.loop_count, (int)bests.size(),
                   "a loop for every first cell that has one" + which);
      expectEquals(
          standing.rank, (int)middle + 1,
          "one behind each first cell whose best loop costs less" + which);
      expectWithinAbsoluteError(standing.best_cost, least, 1.0e-4,
                                "the best of them the pick's" + which);
      // No loop to stand among: no rank.
      const pocket::Standing nowhere =
          pocket::standingOf(measurement, count, between);
      expectEquals(nowhere.loop_count, 0, "no loop holds every cell");
      expectEquals(nowhere.rank, 0, "so the cost stands nowhere, not first");
      expectEquals(nowhere.run_rank, 0, "nor among runs");
    }

    beginTest("(e) at most eight pieces, and the fewest bad cells that "
              "allows");
    {
      // Forty cells, every other one free and the rest dear: left alone
      // the search would take a free cell per piece.
      std::vector<double> costs(40);
      for (int cell = 0; cell < 40; ++cell) costs[(size_t)cell] = cell % 2 == 0 ? 0.0 : 100.0;
      const pocket::Measurement measurement = handMade(costs);
      const auto dearCells = [&costs](const pocket::Candidate& candidate) {
        int dear = 0;
        for (const int cell : candidate.cells) {
          if (costs[(size_t)cell] > 0.0) ++dear;
        }
        return dear;
      };
      const std::vector<pocket::Candidate> eight = pocket::choose(measurement, 8, 1);
      expectLegal(measurement, eight, "eight free cells");
      expectEquals((int)eight[0].pieces.size(), 8, "eight cells in eight pieces");
      expectEquals(dearCells(eight[0]), 0, "none of them dear");
      expectWithinAbsoluteError(eight[0].cost, 7.0 * tuning.splice_toll, 1.0e-9,
                                "seven splices' toll, the wrap free");
      // Nine cells: eight pieces would cost a dear cell and seven tolls,
      // seven pieces a dear cell and six.
      const std::vector<pocket::Candidate> nine = pocket::choose(measurement, 9, 1);
      expectLegal(measurement, nine, "nine cells");
      expectEquals(dearCells(nine[0]), 1, "nine cells need one dear cell");
      expectEquals((int)nine[0].pieces.size(), 7, "in seven pieces");
      expectWithinAbsoluteError(nine[0].cost, 100.0 + 6.0 * tuning.splice_toll,
                                1.0e-9, "one dear cell and six tolls");
      // Twelve cells: nine pieces would need one dear cell; eight need two.
      const std::vector<pocket::Candidate> twelve = pocket::choose(measurement, 12, 1);
      expectLegal(measurement, twelve, "twelve cells");
      expect((int)twelve[0].pieces.size() <= pocket::kMaxPieces,
             "never over eight pieces");
      expectEquals(dearCells(twelve[0]), 2,
                   "twelve cells in eight pieces need two dear cells");
      expectWithinAbsoluteError(
          twelve[0].cost,
          200.0 + ((double)twelve[0].pieces.size() - 1.0) * tuning.splice_toll,
          1.0e-9, "two dear cells and a toll per splice");
    }

    beginTest("(e) of loops that cost the same the earliest is the pick, "
              "and a run of near-ties does not walk away from the cheapest");
    {
      // Single cells whose cost falls by 0.8e-9 a cell from cell 1 to
      // cell 20. Cells 19 and 20 are the same cost to the search (within
      // 1e-9); cell 1 is fifteen times that dearer. Sameness held from
      // one loop to the next would step from 20 all the way down to 1.
      std::vector<double> costs(22, 50.0);
      for (int cell = 1; cell <= 20; ++cell) {
        costs[(size_t)cell] = 10.0 - 0.8e-9 * (double)cell;
      }
      const pocket::Measurement stepped = handMade(costs);
      const std::vector<pocket::Candidate> picked =
          pocket::choose(stepped, 1, 1);
      expectEquals((int)picked.size(), 1, "a pick");
      expectEquals(picked[0].cells[0], 19,
                   "the earliest cell that costs the same as the cheapest");
      const pocket::Standing standing =
          pocket::standingOf(stepped, 1, picked[0].cost);
      expectWithinAbsoluteError(standing.best_cost, costs[20], 1.0e-12,
                                "the best cost is the cheapest cell's");
      // Exactly level: the first cells that may be chosen.
      const pocket::Measurement level = handMade(std::vector<double>(22, 10.0));
      const std::vector<pocket::Candidate> first = pocket::choose(level, 3, 1);
      expectEquals((int)first.size(), 1, "a pick of level cells");
      expect(first[0].cells == cellRun(1, 3), "cells 1 to 3");
    }

    // ------------------------------------------------------------------
    beginTest("(f) every candidate is a legal region by AudioEngine::"
              "setSegments itself, which refuses the same region bent");
    {
      // A kit recorded over an existing Q: the take the planted stretch
      // was measured from, cell for cell.
      scenario::Island is;
      const int64_t quantum = stretch.quantum;
      is.record(quantum);
      expectEquals(is.Q(), quantum, "the first loop sets Q");
      const juce::String kit =
          is.recordGroup(2, (int64_t)stretch.cell_count * quantum);
      expectEquals(is.Q(), quantum, "the kit's take leaves Q alone");
      juce::StringArray mics;
      test_utils::clipIdsUnder(is.node(kit), mics);
      expectEquals(is.dur(mics[0]), (int64_t)stretch.cell_count * quantum,
                   "the kit's take is the made take's length");

      // The candidates: the planted stretch's, and spliced ones of a take
      // tight in every other cell.
      made::Program alternating = straightProgram(
          40, 25.0, 9, [](int cell) { return cell % 2 == 0; });
      const pocket::Measurement spliced =
          measureOf(alternating, made::render(alternating));
      std::vector<pocket::Candidate> candidates = stretch_candidates;
      int most_pieces = 1;
      for (const int length : {1, 4, 12}) {
        for (const pocket::Candidate& candidate : pocket::choose(spliced, length, 3)) {
          expect(ruleBroken(spliced, candidate).isEmpty(),
                 "a spliced candidate keeps a region's rules");
          most_pieces = std::max(most_pieces, (int)candidate.pieces.size());
          candidates.push_back(candidate);
        }
      }
      expect(most_pieces >= 2, "some candidate is spliced");
      for (const pocket::Candidate& candidate : candidates) {
        const juce::String what = juce::String::fromUTF8(
            pocket::verdictOf(stretch, candidate).c_str());
        expect(is.engine.setSegments(kit, mapOf(candidate.pieces)),
               "the engine takes the region: " + what);
        expectEquals(is.Q(), quantum, "Q is unchanged: " + what);
        expect(is.engine.undo(), "one undo step gives the take back");
      }
      // The same region, bent: the engine refuses each.
      const pocket::Candidate& pick = stretch_candidates[0];
      std::vector<pocket::Piece> longer = pick.pieces;
      longer.back().end += 7;
      expect(!is.engine.setSegments(kit, mapOf(longer)),
             "a period that is no whole number of Q is refused");
      std::vector<pocket::Piece> past = pick.pieces;
      past.push_back({(int64_t)(stretch.cell_count - 1) * quantum,
                      (int64_t)(stretch.cell_count + 1) * quantum});
      expect(!is.engine.setSegments(kit, mapOf(past)),
             "a piece past the take is refused");
      for (const pocket::Candidate& candidate : candidates) {
        if (candidate.pieces.size() < 2) continue;
        std::vector<pocket::Piece> swapped = candidate.pieces;
        std::swap(swapped[0], swapped[1]);
        expect(!is.engine.setSegments(kit, mapOf(swapped)),
               "pieces out of order are refused");
        break;
      }
      expect(!is.bprop(kit, "windowActive"),
             "the kit stores no region: every candidate was undone and "
             "nothing bent was applied");
      // Applied once more for good, the pick is what the kit stores.
      expect(is.engine.setSegments(kit, mapOf(pick.pieces)),
             "the pick lands");
      expectEquals(is.iprop(kit, "loopStart"), pick.pieces[0].start,
                   "the kit's region starts at the pick's lead");
      expectEquals(is.iprop(kit, "loopEnd"), pick.pieces[0].end,
                   "...and ends at it");
    }

    // ------------------------------------------------------------------
    beginTest("(g) the same take gives the same report, every time");
    {
      const pocket::Measurement again = measureOf(stretch_program, stretch_take);
      // The same samples at another address.
      const std::vector<float> copy(stretch_take);
      const pocket::Measurement third = measureOf(stretch_program, copy);
      for (const pocket::Measurement* other : {&again, &third}) {
        expectEquals((int)other->hits.size(), (int)stretch.hits.size(),
                     "as many hits");
        bool same_hits = other->hits.size() == stretch.hits.size();
        for (size_t index = 0; same_hits && index < stretch.hits.size(); ++index) {
          same_hits = other->hits[index].band == stretch.hits[index].band &&
                      other->hits[index].position ==
                          stretch.hits[index].position &&
                      other->hits[index].strength ==
                          stretch.hits[index].strength &&
                      other->hits[index].weight == stretch.hits[index].weight;
        }
        expect(same_hits, "every hit the same, to the bit");
        bool same_cells = other->cells.size() == stretch.cells.size();
        for (size_t index = 0; same_cells && index < stretch.cells.size(); ++index) {
          const pocket::Cell& a = stretch.cells[index];
          const pocket::Cell& b = other->cells[index];
          same_cells = a.groove == b.groove && a.place == b.place &&
                       a.odd == b.odd && a.likeness == b.likeness &&
                       a.lean_ms == b.lean_ms && a.scatter_ms == b.scatter_ms &&
                       a.head_lean_ms == b.head_lean_ms &&
                       a.tail_lean_ms == b.tail_lean_ms &&
                       a.level_db == b.level_db && a.cost == b.cost;
        }
        expect(same_cells, "every cell the same, to the bit");
        expect(other->likeness == stretch.likeness, "the likenesses the same");
        expect(other->jump_cost == stretch.jump_cost,
               "every jump's cost the same");
        expect(other->place_likeness == stretch.place_likeness &&
                   other->usually_follows == stretch.usually_follows &&
                   other->usually_precedes == stretch.usually_precedes,
               "each cell's likeness to each place, and what follows what, "
               "the same");
        expectEquals(other->pattern, stretch.pattern, "the pattern the same");
        const std::vector<pocket::Candidate> candidates = pocket::choose(*other, 4, 3);
        expectEquals((int)candidates.size(), (int)stretch_candidates.size(),
                     "as many candidates");
        for (size_t index = 0; index < candidates.size(); ++index) {
          expect(candidates[index].cells == stretch_candidates[index].cells,
                 "the same candidates in the same order");
          expect(candidates[index].cost == stretch_candidates[index].cost,
                 "at the same cost, to the bit");
          bool same_pieces = candidates[index].pieces.size() ==
                             stretch_candidates[index].pieces.size();
          for (size_t piece = 0; same_pieces &&
                                 piece < candidates[index].pieces.size();
               ++piece) {
            same_pieces = candidates[index].pieces[piece].start ==
                              stretch_candidates[index].pieces[piece].start &&
                          candidates[index].pieces[piece].end ==
                              stretch_candidates[index].pieces[piece].end;
          }
          expect(same_pieces, "cut at the same samples");
          expect(pocket::verdictOf(*other, candidates[index]) ==
                     pocket::verdictOf(stretch, stretch_candidates[index]),
                 "with the same verdict");
        }
      }
    }

    beginTest("(g) a rate and a Q that are no whole number of ms: the "
              "planted stretch is still the pick, still legal");
    {
      made::Program program = straightProgram(
          30, 12.0, 21, [](int cell) { return cell >= 12 && cell <= 15; });
      program.sample_rate = 44100.0;
      program.quantum = 44137;
      const pocket::Measurement measurement =
          measureOf(program, made::render(program));
      expectEquals(measurement.cell_count, 30, "thirty cells");
      const std::vector<pocket::Candidate> candidates =
          pocket::choose(measurement, 4, 3);
      expectLegal(measurement, candidates, "44.1 kHz");
      expect(candidates[0].cells == cellRun(12, 4),
             "the pick is cells 12 to 15");
    }

    // ------------------------------------------------------------------
    beginTest("(h) the length: the whole number of Qs that lands the loop "
              "in 15 to 20 s, a whole number of patterns first");
    {
      const auto lengthOf = [](double quantum_seconds, int pattern) {
        return pocket::lengthFor((int64_t)std::llround(quantum_seconds * 44100.0),
                             44100.0, pattern);
      };
      expectEquals(lengthOf(5.068, 1), 3, "5.07 s: 3Q = 15.2 s, the only one");
      expectEquals(lengthOf(3.289, 1), 5, "3.29 s: 5Q and 6Q land; 5Q is nearer the middle");
      expectEquals(lengthOf(3.289, 2), 6, "...a pattern of 2Q prefers 6Q");
      expectEquals(lengthOf(3.289, 3), 6, "...and so does one of 3Q");
      expectEquals(lengthOf(3.289, 4), 5, "...one of 4Q fits neither: the nearer");
      expectEquals(lengthOf(2.0, 1), 9, "2 s: 8Q, 9Q and 10Q land; 9Q is nearest");
      expectEquals(lengthOf(2.0, 2), 8, "...a pattern of 2Q: 8Q, nearer than 10Q");
      expectEquals(lengthOf(2.0, 4), 8, "...a pattern of 4Q: 8Q");
      expectEquals(lengthOf(1.472, 1), 12, "1.47 s: 12Q = 17.7 s");
      expectEquals(lengthOf(1.472, 8), 12, "...no multiple of 8Q lands: 12Q");
      expectEquals(lengthOf(6.759, 1), 3,
                   "6.76 s: none lands; 3Q = 20.3 s is nearer than 2Q = 13.5 s");
      expectEquals(lengthOf(10.171, 1), 2, "10.2 s: 2Q = 20.3 s is the nearest");
      expectEquals(lengthOf(8.0, 1), 2, "8 s: 2Q = 16 s");
      expectEquals(lengthOf(44.4, 1), 1, "44 s: never under 1Q");
      expectEquals(lengthOf(15.0, 1), 1, "15 s: 1Q is on the edge, and lands");
      expectEquals(lengthOf(20.0, 1), 1, "20 s: so is this");
    }

    beginTest("(h) takes nothing is picked from; company");
    {
      const std::vector<float> silence((size_t)48000 * 8, 0.0f);
      pocket::Take take;
      take.samples = silence.data();
      take.sample_count = (int64_t)silence.size();
      take.sample_rate = 48000.0;
      take.quantum = 48000;
      pocket::Measurement measurement = pocket::measure(take);
      expect(measurement.refusal == pocket::Refusal::NO_HITS, "silence: no hits");
      expect(pocket::choose(measurement, 4, 3).empty(), "...and no candidate");
      expect(juce::String::fromUTF8(
                 pocket::refusalVerdict(measurement, 4).c_str())
                 .contains("no hits found"),
             "...and the verdict says so");
      take.quantum = 47999;
      measurement = pocket::measure(take);
      expect(measurement.refusal == pocket::Refusal::OFF_THE_GRID,
             "a take that is no whole number of Q");
      take.quantum = 0;
      expect(pocket::measure(take).refusal == pocket::Refusal::NO_QUANTUM,
             "no Q");
      take.quantum = 48000;
      for (const double rate : {std::numeric_limits<double>::quiet_NaN(),
                                std::numeric_limits<double>::infinity(), 0.0}) {
        take.sample_rate = rate;
        expect(pocket::measure(take).refusal == pocket::Refusal::NO_QUANTUM,
               "no sample rate: Q has no length in time");
      }
      // More cells than Pocket reads: refused before anything is read.
      const std::vector<float> long_silence(
          (size_t)(pocket::kMaxCells + 1) * 1600, 0.0f);
      take.samples = long_silence.data();
      take.sample_count = (int64_t)long_silence.size();
      take.sample_rate = 8000.0;
      take.quantum = 1600;
      measurement = pocket::measure(take);
      expect(measurement.refusal == pocket::Refusal::TOO_MANY_CELLS,
             "a take of over 2048 Qs is refused");
      expect(juce::String::fromUTF8(
                 pocket::refusalVerdict(measurement, 4).c_str())
                 .contains("the take is 2049Q, more than the 2048"),
             "...and the verdict says why");

      // Too short: Length + 2 cells are needed (the first and the last
      // are never chosen).
      made::Program program = straightProgram(5, 3.0, 31, [](int) { return true; });
      const pocket::Measurement brief = measureOf(program, made::render(program));
      expect(brief.refusal == pocket::Refusal::NONE, "a 5Q take is measured");
      expect(pocket::choose(brief, 4, 3).empty(), "but holds no 4Q candidate");
      expectEquals((int)pocket::choose(brief, 3, 3).size(), 1,
                   "it holds exactly one 3Q candidate");
      expect(juce::String::fromUTF8(pocket::refusalVerdict(brief, 4).c_str())
                 .contains("the take is 5Q, too short for 4Q"),
             "the verdict says why");
      // A region that is no run of the take's cells is no candidate.
      expect(pocket::scoreCells(brief, {3, 5}).cells.empty(),
             "a cell past the take's end: no candidate");
      expect(pocket::scoreCells(brief, {-1, 2}).cells.empty(),
             "a cell before its start: none");
      expect(pocket::scoreCells(brief, {2, 2}).cells.empty(),
             "a cell twice: none");
      expect(pocket::scoreCells(brief, {3, 1}).cells.empty(),
             "cells out of order: none");
      expectEquals((int)pocket::scoreCells(brief, {1, 3}).cells.size(), 2,
             "two cells of the take, rising: scored");

      // Company: a jump that is no whole number of the company's cycles
      // pays the toll, a whole number does not.
      const pocket::Measurement alone = measureOf(stretch_program, stretch_take);
      const pocket::Measurement kept = measureOf(stretch_program, stretch_take, 4);
      const auto jumpOf = [](const pocket::Measurement& from_measurement, int from,
                             int to) {
        return (double)from_measurement.jump_cost[(size_t)from * 40 + (size_t)to];
      };
      expectWithinAbsoluteError(jumpOf(kept, 10, 15), jumpOf(alone, 10, 15),
                                1.0e-4, "a jump of 4Q keeps the company");
      expectWithinAbsoluteError(jumpOf(kept, 10, 14),
                                jumpOf(alone, 10, 14) + tuning.company_toll,
                                1.0e-4, "a jump of 3Q pays the company toll");
      expect(pocket::judgeSeam(kept, 10, 15).in_company &&
                 !pocket::judgeSeam(kept, 10, 14).in_company,
             "the seam says which");
    }

    beginTest("(h) starting values out of range are brought into it");
    {
      made::Program program =
          straightProgram(30, 3.0, 5, [](int) { return false; });
      const std::vector<float> samples = made::render(program);
      pocket::Take take;
      take.samples = samples.data();
      take.sample_count = (int64_t)samples.size();
      take.sample_rate = program.sample_rate;
      take.quantum = program.quantum;
      pocket::Tuning wild;
      wild.splice_toll = -50.0;
      wild.company_toll = -1.0;
      wild.lean_weight = -2.0;
      wild.sliced_hit_cost = -30.0;
      wild.alike = 7.0;
      wild.usual_place_share = -0.5;
      wild.best_likeness_percentile = std::numeric_limits<double>::quiet_NaN();
      wild.lead_longest_ms = 1.0e9;
      wild.blur_ms = 0.0;
      wild.ring_stroke_ms = 0.0;
      wild.ring_window_ms = -5.0;
      wild.ring_floor_db = 12.0;
      wild.ring_same_db = -3.0;
      wild.ring_apart_db = -1.0;
      wild.other_sound_turn = 7.0;
      wild.ring_between_share = -2.0;
      const pocket::Tuning held = pocket::measure(take, wild).tuning;
      expectEquals(held.ring_stroke_ms, 1.0, "a stroke is read over a "
                                             "millisecond at least");
      expectEquals(held.ring_window_ms, 1.0, "and so is what follows it");
      expectEquals(held.ring_floor_db, 0.0,
                   "a ring's floor is no higher than the stroke");
      expectEquals(held.ring_same_db, 0.0, "a distance under nothing is none");
      expectEquals(held.ring_apart_db, 0.0, "nor the one that parts two sounds");
      expectEquals(held.other_sound_turn, 1.0,
                   "a share of a quarter turn is at most the whole of it");
      expectEquals(held.ring_between_share, 0.0,
                   "a share of the way between two sounds is none at least");
      expectEquals(held.splice_toll, 0.0, "a toll under nothing is none");
      expectEquals(held.company_toll, 0.0, "nor the company's");
      expectEquals(held.lean_weight, 0.0, "a weight under nothing is none");
      expectEquals(held.sliced_hit_cost, 0.0, "nor a cost");
      expectEquals(held.alike, 1.0, "a share over the whole is the whole");
      expectEquals(held.usual_place_share, 0.0, "one under nothing is none");
      expectEquals(held.best_likeness_percentile, 0.0,
                   "one that is no number is none");
      expectEquals(held.lead_longest_ms, 250.0, "the leads keep their table");
      expectEquals(held.blur_ms, 1.0, "a length is at least a millisecond");
      // A toll under nothing would pay a pick for every splice: it is
      // measured as no toll, and the pick is the one no toll gives.
      pocket::Tuning paid;
      paid.splice_toll = -50.0;
      pocket::Tuning free_splices;
      free_splices.splice_toll = 0.0;
      const pocket::Measurement with_paid = pocket::measure(take, paid);
      const pocket::Measurement with_free =
          pocket::measure(take, free_splices);
      const std::vector<pocket::Candidate> paid_pick =
          pocket::choose(with_paid, 8, 1);
      const std::vector<pocket::Candidate> free_pick =
          pocket::choose(with_free, 8, 1);
      expect(paid_pick.size() == 1 && free_pick.size() == 1, "a pick each");
      expect(paid_pick[0].cost > 0.0,
             "no pick is paid to be spliced (cost " +
                 juce::String(paid_pick[0].cost, 2) + ")");
      expect(paid_pick[0].cells == free_pick[0].cells,
             "the pick under a toll of -50 is the pick under none");
      expectWithinAbsoluteError(paid_pick[0].cost, free_pick[0].cost, 1.0e-9,
                                "at the same cost");
    }

    // ------------------------------------------------------------------
    beginTest("(i) a loop as a file: silence at both ends and no step "
              "between, wherever the file begins beside a seam");
    {
      // A take that rises evenly from 0 to 1 steps nowhere itself, so a
      // step in a file of it is a seam or an edge left unsmoothed.
      const double rate = 48000.0;
      const int64_t quantum = 48000;
      const int64_t size = 4 * quantum;
      std::vector<float> rising((size_t)size);
      for (int64_t index = 0; index < size; ++index) {
        rising[(size_t)index] = (float)((double)index / (double)size);
      }
      const auto takeAt = [&rising](int64_t position) {
        return (double)rising[(size_t)position];
      };
      const int64_t fade =
          (int64_t)std::llround(loop_file::kSeamFadeMs * rate / 1000.0);
      const int64_t lead = (int64_t)std::llround(30.0 * rate / 1000.0);
      const auto share = [fade](int64_t index) {
        const double pi = 3.14159265358979323846;
        return 0.5 - 0.5 * std::cos(pi * ((double)index + 0.5) / (double)fade);
      };
      // A seam crossed over a whole fade moves a sample by a hundredth
      // at most here, an edge or a dip by two; a seam or an edge left
      // hard steps by a quarter or more.
      constexpr double kSmooth = 0.03;
      const auto steepest = [](const std::vector<float>& file) {
        double most = 0.0;
        for (size_t index = 1; index < file.size(); ++index) {
          most = std::max(most, (double)std::abs(file[index] - file[index - 1]));
        }
        return most;
      };
      const auto expectSmooth = [&](const std::vector<float>& file,
                                    const juce::String& tag) {
        expect(!file.empty(), tag + ": a file is written");
        if (file.empty()) return;
        expect(std::abs(file.front()) < 0.01 && std::abs(file.back()) < 0.01,
               tag + ": the file starts and ends in silence (" +
                   juce::String(file.front(), 3) + " and " +
                   juce::String(file.back(), 3) + ")");
        expect(steepest(file) < kSmooth,
               tag + ": no sample steps from the one before (the most is " +
                   juce::String(steepest(file), 4) + ")");
      };
      const auto piecesMatch = [](const std::vector<pocket::Piece>& a,
                                  const std::vector<pocket::Piece>& b) {
        if (a.size() != b.size()) return false;
        for (size_t index = 0; index < a.size(); ++index) {
          if (a[index].start != b[index].start || a[index].end != b[index].end) {
            return false;
          }
        }
        return true;
      };

      // A region of 2Q drawn by hand three samples short of a lead before
      // a Q line: heard from a lead before the line, the file begins three
      // samples before the region's own wrap.
      {
        const int64_t start = quantum - lead + 3;
        const int64_t end = start + 2 * quantum;
        const std::vector<pocket::Piece> cut =
            loop_file::fromQLine({{start, end}}, quantum, lead);
        expect(piecesMatch(cut, {{end - 3, end}, {start, end - 3}}),
               "three samples short of the lead: the file begins three "
               "samples before the wrap");
        const std::vector<float> file =
            loop_file::renderLoop(rising, cut, 0, rate, 1.0f);
        expectSmooth(file, "three samples short of the lead");
        // The second time round the wrap is crossed over the whole fade:
        // the take running on past the region's end, into its start.
        const int64_t wrap = 3 + 2 * quantum;
        double furthest = 0.0;
        for (int64_t index = 0; index < fade; ++index) {
          const double crossed = share(index) * takeAt(start + index) +
                                 (1.0 - share(index)) * takeAt(end + index);
          furthest = std::max(
              furthest, std::abs((double)file[(size_t)(wrap + index)] - crossed));
        }
        expect(furthest < 1.0e-6,
               "...and its wrap is crossed over the whole 4 ms (the furthest "
               "sample is " + juce::String(furthest, 6) + " off)");
      }

      // Three samples over the lead: the file ends three samples after
      // the wrap, and the wrap's fade runs on into the file's own.
      {
        const int64_t start = quantum - lead - 3;
        const int64_t end = start + 2 * quantum;
        const std::vector<pocket::Piece> cut =
            loop_file::fromQLine({{start, end}}, quantum, lead);
        expect(piecesMatch(cut, {{start + 3, end}, {start, start + 3}}),
               "three samples over the lead: the file ends three samples "
               "after the wrap");
        const std::vector<float> file =
            loop_file::renderLoop(rising, cut, 0, rate, 1.0f);
        expectSmooth(file, "three samples over the lead");
        expectEquals((int)file.size(), (int)(4 * quantum + fade),
                     "the take runs on, so the file does, by one fade");
        const int64_t wrap = 2 * quantum - 3;
        double furthest = 0.0;
        for (int64_t index = 0; index < fade; ++index) {
          const double crossed = share(index) * takeAt(start + index) +
                                 (1.0 - share(index)) * takeAt(end + index);
          furthest = std::max(
              furthest, std::abs((double)file[(size_t)(wrap + index)] - crossed));
        }
        expect(furthest < 1.0e-6,
               "...and its first wrap is crossed over the whole 4 ms (the "
               "furthest sample is " + juce::String(furthest, 6) + " off)");
      }

      // A region that ends with the take: nothing runs on past it, and
      // the wrap is crossed into what leads up to the region's start.
      {
        const int64_t start = 2 * quantum - lead + 3;
        const std::vector<pocket::Piece> cut =
            loop_file::fromQLine({{start, size}}, quantum, lead);
        expect(piecesMatch(cut, {{size - 3, size}, {start, size - 3}}),
               "a region to the take's end, three samples short of the lead");
        const std::vector<float> file =
            loop_file::renderLoop(rising, cut, 0, rate, 1.0f);
        expectSmooth(file, "a region to the take's end");
        const int64_t wrap = 3 + (size - start);
        double furthest = 0.0;
        for (int64_t index = 0; index < fade; ++index) {
          const double crossed =
              (1.0 - share(index)) * takeAt(size - fade + index) +
              share(index) * takeAt(start - fade + index);
          furthest = std::max(
              furthest,
              std::abs((double)file[(size_t)(wrap - fade + index)] - crossed));
        }
        expect(furthest < 1.0e-6,
               "...and its wrap is crossed over the whole 4 ms before the "
               "seam (the furthest sample is " + juce::String(furthest, 6) +
                   " off)");
      }

      // The whole take as the loop: nothing lies past either end, and the
      // wrap dips. Begun three samples before it, and three after.
      {
        const std::vector<float> before = loop_file::renderLoop(
            rising, {{size - 3, size}, {0, size - 3}}, 0, rate, 1.0f);
        expectSmooth(before, "the whole take, begun three samples before the "
                             "wrap");
        expect(before.size() == (size_t)(2 * size) &&
                   std::abs(before[(size_t)(3 + size - 1)]) < 0.01,
               "...and the take's last sample, the loudest, dips to silence "
               "at the wrap");
        const std::vector<float> after = loop_file::renderLoop(
            rising, {{3, size}, {0, 3}}, 0, rate, 1.0f);
        expectSmooth(after, "the whole take, begun three samples after the "
                            "wrap");
      }

      // A piece of 100 samples: every seam's fade is half of it, as the
      // engine's is (kernel.md §2), whichever piece the file begins at.
      {
        const std::vector<pocket::Piece> pieces = {
            {quantum, 2 * quantum}, {3 * quantum, 3 * quantum + 100}};
        for (const size_t first : {(size_t)0, (size_t)1}) {
          const std::vector<float> file =
              loop_file::renderLoop(rising, pieces, first, rate, 1.0f);
          const juce::String tag =
              "a piece of 100 samples, begun at piece " + juce::String((int)first);
          expect(!file.empty() && std::abs(file.front()) < 0.01 &&
                     std::abs(file.back()) < 0.01,
                 tag + ": the file starts and ends in silence");
          // Where the long piece comes in the second time round.
          const int64_t seam = first == 0 ? quantum + 100 : 100 + quantum + 100;
          if ((int64_t)file.size() < seam + 60) continue;
          expect(std::abs((double)file[(size_t)(seam + 49)] -
                          takeAt(quantum + 49)) > 1.0e-5,
                 tag + ": 49 samples past a seam its fade is not over");
          expectWithinAbsoluteError((double)file[(size_t)(seam + 50)],
                                    takeAt(quantum + 50), 1.0e-6,
                                    tag + ": 50 samples past it, it is");
        }
      }
    }
  }
};

static PocketTests pocketTests;

}  // namespace celestrian
