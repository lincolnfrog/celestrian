/**
 * POCKET (docs/pocket.md §3, §10): the measurement and the choice
 * (src/dsp/pocket.h) on made takes with a known answer
 * (pocket_made_takes.h). Pins:
 *
 *   (a) hits: every programmed stroke is found in its band, where its
 *       attack starts;
 *   (b) no meter: 3, 4, 5 and 7 strokes to the Q and a swung bar each
 *       read as one groove with a pattern of 1Q, the usual places are the
 *       played places — never an even grid — and nothing leans;
 *   (c) the pattern: a figure two cells long is 2Q, a fill every fourth
 *       cell is 4Q and no fill is odd; a one-off fill is odd and never
 *       chosen; two grooves give candidates in Another's order;
 *   (d) the choice: a planted best stretch is the pick; a planted flub is
 *       dropped by a splice (the brief's 57–59 + 71 of 168); a crash
 *       ringing across a line and a lean that steps are measured, named
 *       by the verdict and passed over; an early downbeat is cut ahead
 *       of, not sliced;
 *   (e) the search is exact (held to every chain of a small take), keeps
 *       to eight pieces, and its cost is the cost a region is scored by;
 *   (f) every candidate is a legal region: by the rules restated here
 *       and by AudioEngine::setSegments itself, which refuses the same
 *       region bent out of them;
 *   (g) the same take gives the same report, every time;
 *   (h) the length that lands a loop in 15–20 s; the refusals; company.
 */

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "../src/dsp/pocket.h"
#include "../src/time_map.h"
#include "pocket_made_takes.h"
#include "scenario_utils.h"

namespace celestrian {

namespace {

namespace pk = dsp::pocket;
namespace made = made_takes;

static_assert(pk::kMaxPieces == timing::TimeMap::kMaxSegments,
              "a pick has at most as many pieces as the engine's map holds");

pk::Measurement measureOf(const made::Program& program,
                          const std::vector<float>& take, int company = 1) {
  pk::Take input;
  input.samples = take.data();
  input.sample_count = (int64_t)take.size();
  input.sample_rate = program.sample_rate;
  input.quantum = program.quantum;
  input.company_cells = company;
  return pk::measure(input);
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
  if (drum == made::Drum::KICK) return pk::kLowBand;
  if (drum == made::Drum::SNARE) return pk::kMidBand;
  return pk::kHighBand;
}

/** THE RULES OF A REGION, restated from AudioEngine::setSegments and
 * commitMap (src/engine/map_edits.cc) and pocket.md §3.5: pieces rising,
 * disjoint, each non-empty, inside the take, at most eight; the period a
 * whole number of Q; every jump a whole number of Q; the cells rising,
 * each once, none odd, neither the take's first nor its last. Empty when
 * `candidate` keeps them all, else the first one it breaks. */
juce::String ruleBroken(const pk::Measurement& measurement,
                        const pk::Candidate& candidate) {
  const int64_t quantum = measurement.quantum;
  if (candidate.pieces.empty()) return "no pieces";
  if ((int)candidate.pieces.size() > pk::kMaxPieces) return "over eight pieces";
  int64_t previous_end = 0;
  int64_t period = 0;
  for (const pk::Piece& piece : candidate.pieces) {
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
    const pk::Piece& from = candidate.pieces[index];
    const pk::Piece& to =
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

timing::TimeMap mapOf(const std::vector<pk::Piece>& pieces) {
  timing::TimeMap map;
  map.n = (int)pieces.size();
  for (int index = 0; index < map.n; ++index) {
    map.segs[index] = {pieces[(size_t)index].start, pieces[(size_t)index].end};
  }
  return map;
}

int sharedCells(const pk::Candidate& a, const pk::Candidate& b) {
  int shared = 0;
  for (const int cell : a.cells) {
    if (std::find(b.cells.begin(), b.cells.end(), cell) != b.cells.end()) {
      ++shared;
    }
  }
  return shared;
}

/** A measurement written by hand: `count` cells of one groove with the
 * given costs, every jump free but for the toll, nothing at any seam.
 * What the search does with costs alone. */
pk::Measurement handMade(const std::vector<double>& costs) {
  pk::Measurement measurement;
  const int count = (int)costs.size();
  measurement.sample_rate = 48000.0;
  measurement.quantum = 48000;
  measurement.cell_count = count;
  measurement.sample_count = (int64_t)count * measurement.quantum;
  measurement.grooves.push_back({count, 0, 0.0, 0.0, false});
  measurement.places.push_back({0, count, {}, 0.0});
  measurement.cells.assign((size_t)count, {});
  for (int cell = 0; cell < count; ++cell) {
    pk::Cell& one = measurement.cells[(size_t)cell];
    one.groove = 0;
    one.place = 0;
    one.odd = false;
    one.cost = costs[(size_t)cell];
  }
  measurement.best_between_cells = 1.0;
  measurement.best_to_place = 1.0;
  measurement.likeness.assign((size_t)count * (size_t)count, 1.0f);
  measurement.lead_count = 1;
  measurement.line_sliced.assign((size_t)count + 1, 0.0f);
  measurement.line_ringing_db.assign(((size_t)count + 1) * pk::kBandCount, 0.0f);
  measurement.line_quiet.assign((size_t)count + 1, 0.0f);
  measurement.jump_cost.assign((size_t)count * (size_t)count, 0.0f);
  measurement.jump_lead_ms.assign((size_t)count * (size_t)count, 0);
  return measurement;
}

}  // namespace

class PocketTests : public juce::UnitTest {
 public:
  PocketTests() : juce::UnitTest("Pocket (docs/pocket.md)", "Pocket") {}

  void expectLegal(const pk::Measurement& measurement,
                   const std::vector<pk::Candidate>& candidates,
                   const juce::String& what) {
    for (const pk::Candidate& candidate : candidates) {
      const juce::String broken = ruleBroken(measurement, candidate);
      expect(broken.isEmpty(),
             what + ": " +
                 juce::String::fromUTF8(
                     pk::verdictOf(measurement, candidate).c_str()) +
                 " breaks a region's rule: " + broken);
    }
  }

  void runTest() override {
    const pk::Tuning tuning;

    // ------------------------------------------------------------------
    beginTest("(a) hits: every programmed stroke is found in its band, "
              "where its attack starts");
    {
      made::Program program;
      program.cells = 8;
      program.bar = [](int) { return made::straightFour(); };
      const std::vector<float> take = made::render(program);
      const pk::Measurement measurement = measureOf(program, take);
      expect(measurement.refusal == pk::Refusal::NONE, "measured");
      expectEquals(measurement.cell_count, 8, "eight cells");
      const made::Bar bar = made::straightFour();
      for (int cell = 0; cell < program.cells; ++cell) {
        for (int stroke = 0; stroke < (int)bar.size(); ++stroke) {
          const int64_t planted = made::strokeAt(program, cell, stroke);
          const int band = bandOf(bar[(size_t)stroke].drum);
          double nearest = 1.0e9;
          for (const pk::Hit& hit : measurement.hits) {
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
      const pk::Measurement measurement = measureOf(program, take);
      expectEquals(measurement.pattern, 1, tag + ": the pattern is 1Q");
      expectEquals((int)measurement.grooves.size(), 1, tag + ": one groove");
      expectEquals((int)measurement.places.size(), 1, tag + ": one place");
      expect(!measurement.loose, tag + ": a groove was found");
      // Where the hats were programmed, as ms from the Q line.
      std::vector<double> planted;
      for (const made::Stroke& stroke : program.bar(0)) {
        if (stroke.drum == made::Drum::HAT) planted.push_back(stroke.at * 1000.0);
      }
      std::vector<double> found;
      for (const pk::UsualPlace& usual : measurement.places[0].usual) {
        if (usual.band == pk::kHighBand && usual.weight >= 0.5) {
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
        const pk::Cell& one = measurement.cells[(size_t)cell];
        expect(!one.odd, tag + ": no cell is odd");
        expect(std::abs(one.lean_ms) <= 3.0,
               tag + ": cell " + juce::String(cell) + " does not lean (" +
                   juce::String(one.lean_ms, 1) + " ms)");
        expect(one.scatter_ms <= 8.0,
               tag + ": cell " + juce::String(cell) + " is tight (" +
                   juce::String(one.scatter_ms, 1) + " ms)");
      }
      const std::vector<pk::Candidate> candidates =
          pk::choose(measurement, 4, 3);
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
      const pk::Measurement figure = measureOf(two, made::render(two));
      expectEquals(figure.pattern, 2, "the kick figure comes round every 2Q");
      expectEquals((int)figure.grooves.size(), 1, "its two cells are one groove");

      made::Program four;
      four.cells = 40;
      four.bar = [](int cell) {
        return cell % 4 == 3 ? made::fillBar() : made::straightFour();
      };
      four.late_ms = [](int cell, int stroke) {
        return 3.0 * made::chanceOf(cell, stroke, 7);
      };
      const pk::Measurement fills = measureOf(four, made::render(four));
      expectEquals(fills.pattern, 4, "a fill every fourth cell: 4Q");
      expectEquals((int)fills.grooves.size(), 1,
                   "the fill is of the groove it recurs in");
      for (const pk::Cell& cell : fills.cells) {
        expect(!cell.odd, "a fill played every fourth cell is not odd");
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
      const pk::Measurement measurement =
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
      const std::vector<pk::Candidate> candidates =
          pk::choose(measurement, 4, 4);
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
      for (const pk::Candidate& candidate : candidates) {
        expect(std::find(candidate.cells.begin(), candidate.cells.end(), 17) ==
                   candidate.cells.end(),
               "the odd cell is never chosen");
        for (const int cell : candidate.cells) {
          expectEquals(measurement.cells[(size_t)cell].groove, candidate.groove,
                       "a candidate keeps to one groove");
        }
      }
      // A stretch across the fill is still scored, and says what it holds.
      const pk::Candidate across =
          pk::scoreCells(measurement, cellRun(15, 4));
      expect(across.holds_unchosen_cell,
             "a region over an odd cell says it holds one");
    }

    // ------------------------------------------------------------------
    beginTest("(d) a planted best stretch is the pick, as one piece");
    made::Program stretch_program = straightProgram(
        40, 12.0, 2, [](int cell) { return cell >= 21 && cell <= 24; });
    const std::vector<float> stretch_take = made::render(stretch_program);
    const pk::Measurement stretch = measureOf(stretch_program, stretch_take);
    const std::vector<pk::Candidate> stretch_candidates =
        pk::choose(stretch, 4, 3);
    {
      expectEquals((int)stretch_candidates.size(), 3, "three candidates");
      expectLegal(stretch, stretch_candidates, "the planted stretch");
      const pk::Candidate& pick = stretch_candidates[0];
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
          pk::verdictOf(stretch, pick).c_str());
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
      const pk::Measurement measurement =
          measureOf(program, made::render(program));
      expectEquals(measurement.cell_count, 168, "168 cells");
      const std::vector<pk::Candidate> candidates =
          pk::choose(measurement, 4, 3);
      expectEquals((int)candidates.size(), 3, "three candidates");
      expectLegal(measurement, candidates, "the flub");
      const pk::Candidate& pick = candidates[0];
      expect(pick.cells == std::vector<int>({57, 58, 59, 71}),
             "the pick is 57, 58, 59 and 71: " +
                 juce::String::fromUTF8(
                     pk::verdictOf(measurement, pick).c_str()));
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
      expect(juce::String::fromUTF8(pk::verdictOf(measurement, pick).c_str())
                 .startsWith(juce::String::fromUTF8(
                     "Pocket: 57–59 + 71 of 168 · 4Q · ±")),
             "the verdict reads as the brief's");
      // The unbroken runs beside it cost more: through the flub, and
      // through the loose cell before.
      expect(pk::scoreCells(measurement, cellRun(57, 4)).cost > pick.cost,
             "57 to 60, through the flub, costs more");
      expect(pk::scoreCells(measurement, cellRun(56, 4)).cost > pick.cost,
             "56 to 59, through the badly opened cell, costs more");
      expect(measurement.cells[60].cost > 2.0 * measurement.cells[71].cost,
             "the flubbed cell costs over twice the clean one");
      // The pick's cost is the search's own best, and stands first.
      const pk::Standing standing =
          pk::standingOf(measurement, 4, pick.cost);
      expectEquals(standing.rank, 1, "no first cell has a cheaper loop");
      expectWithinAbsoluteError(standing.best_cost, pick.cost, 1.0e-6,
                                "the search's cost is the scored cost");
      expect(standing.run_rank == 1,
             "no unbroken run of the take costs less than the spliced pick");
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
      const pk::Measurement measurement =
          measureOf(program, made::render(program));
      const std::vector<pk::Candidate> candidates =
          pk::choose(measurement, 4, 2);
      expectLegal(measurement, candidates, "the crash");
      expect(candidates[0].cells == cellRun(25, 4),
             "the pick is the stretch with no crash over its end: 25 to 28");
      const pk::Candidate crashed =
          pk::scoreCells(measurement, cellRun(10, 4));
      expectEquals((int)crashed.seams.size(), 1,
                   "10 to 13 has one seam, its wrap");
      expect(crashed.seams[0].ringing_step_db > tuning.ringing_step_db,
             "its wrap cuts the crash: a step of " +
                 juce::String(crashed.seams[0].ringing_step_db, 1) + " dB");
      expectEquals(crashed.seams[0].ringing_band, (int)pk::kHighBand,
                   "...in the cymbals' band");
      expect(crashed.seams[0].cost >=
                 tuning.ringing_weight * (crashed.seams[0].ringing_step_db -
                                          tuning.ringing_step_db),
             "...and the seam is charged for every dB over the step");
      expect(!crashed.clean, "so it is not clean");
      expect(juce::String::fromUTF8(
                 pk::verdictOf(measurement, crashed).c_str())
                 .contains("dB ringing step"),
             "and the verdict names the ringing step");
      expect(crashed.cost > candidates[0].cost, "it costs more than the pick");

      // The early downbeat: the wrap is cut one fade or more ahead of it.
      const pk::Seam& wrap = candidates[0].seams[0];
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
        for (const pk::Hit& hit : measurement.hits) {
          expect(hit.position <= cut - attack || hit.position >= cut + fade,
                 "no hit starts just before a cut or inside its fade");
        }
      }
      // The downbeat it clears, as measured.
      bool cleared = false;
      for (const pk::Hit& hit : measurement.hits) {
        const int64_t line = (int64_t)25 * measurement.quantum;
        if (hit.band == pk::kLowBand && hit.position < line &&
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
      const pk::Measurement measurement =
          measureOf(program, made::render(program));
      expectWithinAbsoluteError(measurement.cells[30].lean_ms, 15.0, 3.0,
                                "cell 30 is measured 15 ms behind");
      expectWithinAbsoluteError(measurement.cells[31].lean_ms, 15.0, 3.0,
                                "cell 31 too");
      expectWithinAbsoluteError(measurement.cells[32].lean_ms, -10.0, 3.0,
                                "cell 32 is measured 10 ms ahead");
      expectWithinAbsoluteError(measurement.cells[11].lean_ms, 0.0, 3.0,
                                "a cell played on its places does not lean");
      const pk::Candidate stepped =
          pk::scoreCells(measurement, cellRun(30, 4));
      expectWithinAbsoluteError(stepped.seams[0].lean_step_ms, 25.0, 4.0,
                                "the wrap from 33 back to 30 steps 25 ms");
      expect(stepped.seams[0].cost >=
                 tuning.lean_step_weight *
                     (stepped.seams[0].lean_step_ms - tuning.lean_step_ms),
             "...and the seam is charged for every ms over the step");
      expect(!stepped.clean, "so it is not clean");
      expect(juce::String::fromUTF8(
                 pk::verdictOf(measurement, stepped).c_str())
                 .contains("ms lean step"),
             "and the verdict names the lean step");
      const std::vector<pk::Candidate> candidates =
          pk::choose(measurement, 4, 1);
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
      const pk::Measurement measurement =
          measureOf(program, made::render(program));
      const int length = 5;
      const std::vector<pk::Candidate> candidates =
          pk::choose(measurement, length, 1);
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
          const pk::Candidate scored = pk::scoreCells(measurement, picked);
          if ((int)scored.pieces.size() > pk::kMaxPieces) return;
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

    beginTest("(e) at most eight pieces, and the fewest bad cells that "
              "allows");
    {
      // Forty cells, every other one free and the rest dear: left alone
      // the search would take a free cell per piece.
      std::vector<double> costs(40);
      for (int cell = 0; cell < 40; ++cell) costs[(size_t)cell] = cell % 2 == 0 ? 0.0 : 100.0;
      const pk::Measurement measurement = handMade(costs);
      const auto dearCells = [&costs](const pk::Candidate& candidate) {
        int dear = 0;
        for (const int cell : candidate.cells) {
          if (costs[(size_t)cell] > 0.0) ++dear;
        }
        return dear;
      };
      const std::vector<pk::Candidate> eight = pk::choose(measurement, 8, 1);
      expectLegal(measurement, eight, "eight free cells");
      expectEquals((int)eight[0].pieces.size(), 8, "eight cells in eight pieces");
      expectEquals(dearCells(eight[0]), 0, "none of them dear");
      expectWithinAbsoluteError(eight[0].cost, 7.0 * tuning.splice_toll, 1.0e-9,
                                "seven splices' toll, the wrap free");
      // Nine cells: eight pieces would cost a dear cell and seven tolls,
      // seven pieces a dear cell and six.
      const std::vector<pk::Candidate> nine = pk::choose(measurement, 9, 1);
      expectLegal(measurement, nine, "nine cells");
      expectEquals(dearCells(nine[0]), 1, "nine cells need one dear cell");
      expectEquals((int)nine[0].pieces.size(), 7, "in seven pieces");
      expectWithinAbsoluteError(nine[0].cost, 100.0 + 6.0 * tuning.splice_toll,
                                1.0e-9, "one dear cell and six tolls");
      // Twelve cells: nine pieces would need one dear cell; eight need two.
      const std::vector<pk::Candidate> twelve = pk::choose(measurement, 12, 1);
      expectLegal(measurement, twelve, "twelve cells");
      expect((int)twelve[0].pieces.size() <= pk::kMaxPieces,
             "never over eight pieces");
      expectEquals(dearCells(twelve[0]), 2,
                   "twelve cells in eight pieces need two dear cells");
      expectWithinAbsoluteError(
          twelve[0].cost,
          200.0 + ((double)twelve[0].pieces.size() - 1.0) * tuning.splice_toll,
          1.0e-9, "two dear cells and a toll per splice");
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
      const pk::Measurement spliced =
          measureOf(alternating, made::render(alternating));
      std::vector<pk::Candidate> candidates = stretch_candidates;
      int most_pieces = 1;
      for (const int length : {1, 4, 12}) {
        for (const pk::Candidate& candidate : pk::choose(spliced, length, 3)) {
          expect(ruleBroken(spliced, candidate).isEmpty(),
                 "a spliced candidate keeps a region's rules");
          most_pieces = std::max(most_pieces, (int)candidate.pieces.size());
          candidates.push_back(candidate);
        }
      }
      expect(most_pieces >= 2, "some candidate is spliced");
      for (const pk::Candidate& candidate : candidates) {
        const juce::String what = juce::String::fromUTF8(
            pk::verdictOf(stretch, candidate).c_str());
        expect(is.engine.setSegments(kit, mapOf(candidate.pieces)),
               "the engine takes the region: " + what);
        expectEquals(is.Q(), quantum, "Q is unchanged: " + what);
        expect(is.engine.undo(), "one undo step gives the take back");
      }
      // The same region, bent: the engine refuses each.
      const pk::Candidate& pick = stretch_candidates[0];
      std::vector<pk::Piece> longer = pick.pieces;
      longer.back().end += 7;
      expect(!is.engine.setSegments(kit, mapOf(longer)),
             "a period that is no whole number of Q is refused");
      std::vector<pk::Piece> past = pick.pieces;
      past.push_back({(int64_t)(stretch.cell_count - 1) * quantum,
                      (int64_t)(stretch.cell_count + 1) * quantum});
      expect(!is.engine.setSegments(kit, mapOf(past)),
             "a piece past the take is refused");
      for (const pk::Candidate& candidate : candidates) {
        if (candidate.pieces.size() < 2) continue;
        std::vector<pk::Piece> swapped = candidate.pieces;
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
      const pk::Measurement again = measureOf(stretch_program, stretch_take);
      // The same samples at another address.
      const std::vector<float> copy(stretch_take);
      const pk::Measurement third = measureOf(stretch_program, copy);
      for (const pk::Measurement* other : {&again, &third}) {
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
          const pk::Cell& a = stretch.cells[index];
          const pk::Cell& b = other->cells[index];
          same_cells = a.groove == b.groove && a.place == b.place &&
                       a.odd == b.odd && a.likeness == b.likeness &&
                       a.lean_ms == b.lean_ms && a.scatter_ms == b.scatter_ms &&
                       a.head_lean_ms == b.head_lean_ms &&
                       a.tail_lean_ms == b.tail_lean_ms &&
                       a.level_db == b.level_db && a.cost == b.cost;
        }
        expect(same_cells, "every cell the same, to the bit");
        expect(other->likeness == stretch.likeness, "the likenesses the same");
        expect(other->jump_cost == stretch.jump_cost, "every jump's cost the same");
        expect(other->jump_lead_ms == stretch.jump_lead_ms, "every lead the same");
        expectEquals(other->pattern, stretch.pattern, "the pattern the same");
        const std::vector<pk::Candidate> candidates = pk::choose(*other, 4, 3);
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
          expect(pk::verdictOf(*other, candidates[index]) ==
                     pk::verdictOf(stretch, stretch_candidates[index]),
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
      const pk::Measurement measurement =
          measureOf(program, made::render(program));
      expectEquals(measurement.cell_count, 30, "thirty cells");
      const std::vector<pk::Candidate> candidates =
          pk::choose(measurement, 4, 3);
      expectLegal(measurement, candidates, "44.1 kHz");
      expect(candidates[0].cells == cellRun(12, 4),
             "the pick is cells 12 to 15");
    }

    // ------------------------------------------------------------------
    beginTest("(h) the length: the whole number of Qs that lands the loop "
              "in 15 to 20 s, a whole number of patterns first");
    {
      const auto lengthOf = [](double quantum_seconds, int pattern) {
        return pk::lengthFor((int64_t)std::llround(quantum_seconds * 44100.0),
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
      pk::Take take;
      take.samples = silence.data();
      take.sample_count = (int64_t)silence.size();
      take.sample_rate = 48000.0;
      take.quantum = 48000;
      pk::Measurement measurement = pk::measure(take);
      expect(measurement.refusal == pk::Refusal::NO_HITS, "silence: no hits");
      expect(pk::choose(measurement, 4, 3).empty(), "...and no candidate");
      expect(juce::String::fromUTF8(
                 pk::refusalVerdict(measurement, 4).c_str())
                 .contains("no hits found"),
             "...and the verdict says so");
      take.quantum = 47999;
      measurement = pk::measure(take);
      expect(measurement.refusal == pk::Refusal::OFF_THE_GRID,
             "a take that is no whole number of Q");
      take.quantum = 0;
      expect(pk::measure(take).refusal == pk::Refusal::NO_QUANTUM, "no Q");

      // Too short: Length + 2 cells are needed (the first and the last
      // are never chosen).
      made::Program program = straightProgram(5, 3.0, 31, [](int) { return true; });
      const pk::Measurement brief = measureOf(program, made::render(program));
      expect(brief.refusal == pk::Refusal::NONE, "a 5Q take is measured");
      expect(pk::choose(brief, 4, 3).empty(), "but holds no 4Q candidate");
      expectEquals((int)pk::choose(brief, 3, 3).size(), 1,
                   "it holds exactly one 3Q candidate");
      expect(juce::String::fromUTF8(pk::refusalVerdict(brief, 4).c_str())
                 .contains("the take is 5Q, too short for 4Q"),
             "the verdict says why");

      // Company: a jump that is no whole number of the company's cycles
      // pays the toll, a whole number does not.
      const pk::Measurement alone = measureOf(stretch_program, stretch_take);
      const pk::Measurement kept = measureOf(stretch_program, stretch_take, 4);
      const auto jumpOf = [](const pk::Measurement& from_measurement, int from,
                             int to) {
        return (double)from_measurement.jump_cost[(size_t)from * 40 + (size_t)to];
      };
      expectWithinAbsoluteError(jumpOf(kept, 10, 15), jumpOf(alone, 10, 15),
                                1.0e-4, "a jump of 4Q keeps the company");
      expectWithinAbsoluteError(jumpOf(kept, 10, 14),
                                jumpOf(alone, 10, 14) + tuning.company_toll,
                                1.0e-4, "a jump of 3Q pays the company toll");
      expect(pk::judgeSeam(kept, 10, 15).in_company &&
                 !pk::judgeSeam(kept, 10, 14).in_company,
             "the seam says which");
    }
  }
};

static PocketTests pocketTests;

}  // namespace celestrian
