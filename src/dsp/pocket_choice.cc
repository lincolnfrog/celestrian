// Pocket — the choice (docs/pocket.md §3.5, §3.7, Q-P11): the length,
// the best closed chains of a measurement, a region's score and standing,
// the verdict. The measurement is pocket.cc; pocket.h is the contract.

#include "pocket.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

namespace celestrian::dsp::pocket {

namespace {

constexpr double kNever = std::numeric_limits<double>::infinity();

float jumpCost(const Measurement& measurement, int from, int to) {
  return measurement.jump_cost[(size_t)from * (size_t)measurement.cell_count +
                               (size_t)to];
}

/** Whether Pocket may choose `cell` at all: never an odd cell, never the
 * take's first or last. */
bool mayChoose(const Measurement& measurement, int cell) {
  return cell > 0 && cell < measurement.cell_count - 1 &&
         !measurement.cells[(size_t)cell].odd &&
         measurement.cells[(size_t)cell].groove >= 0;
}

/** The exact search for the cheapest closed chain of `length` allowed
 * cells with a given first cell: over (cells used, pieces, the cell the
 * chain stands on), stepping to the next cell for nothing or jumping
 * ahead for the jump's cost and the toll; the wrap closes it. */
class ChainSearch {
 public:
  ChainSearch(const Measurement& measurement, int length, const Tuning& tuning)
      : measurement_(measurement),
        length_(length),
        count_(measurement.cell_count),
        toll_(tuning.splice_toll) {
    const size_t states =
        (size_t)(length_ + 1) * (size_t)(kMaxPieces + 1) * (size_t)count_;
    best_.assign(states, kNever);
    came_from_.assign(states, -1);
    landing_.assign((size_t)count_, kNever);
    allowed_after_.assign((size_t)count_ + 1, 0);
  }

  /** The cells that may be used from now on. */
  void allow(const std::vector<char>& allowed) {
    allowed_ = allowed;
    for (int cell = count_ - 1; cell >= 0; --cell) {
      allowed_after_[(size_t)cell] = allowed_after_[(size_t)cell + 1] +
                                     (allowed_[(size_t)cell] ? 1 : 0);
      landing_[(size_t)cell] =
          allowed_[(size_t)cell]
              ? measurement_.cells[(size_t)cell].cost + toll_
              : kNever;
    }
  }

  /** The least cost of a chain whose lowest cell is `first` (kNever when
   * there is none); its cells into `chain` when given. */
  double from(int first, std::vector<int>* chain) {
    if (!allowed_[(size_t)first] ||
        allowed_after_[(size_t)first] < length_) {
      return kNever;
    }
    std::fill(best_.begin(), best_.end(), kNever);
    best_[at(1, 1, first)] = measurement_.cells[(size_t)first].cost;
    for (int used = 1; used < length_; ++used) {
      const int most_pieces = std::min(used, kMaxPieces);
      for (int pieces = 1; pieces <= most_pieces; ++pieces) {
        for (int cell = first; cell < count_; ++cell) {
          const double cost = best_[at(used, pieces, cell)];
          if (cost == kNever) continue;
          // Too few cells are left above to finish the chain, here and
          // from every later cell.
          if (allowed_after_[(size_t)cell + 1] < length_ - used) break;
          if (cell + 1 < count_ && allowed_[(size_t)cell + 1]) {
            relax(used + 1, pieces, cell + 1,
                  cost + measurement_.cells[(size_t)cell + 1].cost, cell);
          }
          if (pieces == kMaxPieces) continue;
          const float* jumps = measurement_.jump_cost.data() +
                               (size_t)cell * (size_t)count_;
          double* next = best_.data() + at(used + 1, pieces + 1, 0);
          int16_t* next_from = came_from_.data() + at(used + 1, pieces + 1, 0);
          for (int to = cell + 2; to < count_; ++to) {
            const double landed =
                cost + (double)jumps[to] + landing_[(size_t)to];
            if (landed < next[to]) {
              next[to] = landed;
              next_from[to] = (int16_t)cell;
            }
          }
        }
      }
    }
    double least = kNever;
    int last = -1;
    int last_pieces = 0;
    for (int pieces = 1; pieces <= std::min(length_, kMaxPieces); ++pieces) {
      for (int cell = first; cell < count_; ++cell) {
        const double cost = best_[at(length_, pieces, cell)];
        if (cost == kNever) continue;
        const double closed = cost + (double)jumpCost(measurement_, cell, first);
        if (closed < least) {
          least = closed;
          last = cell;
          last_pieces = pieces;
        }
      }
    }
    if (chain != nullptr && last >= 0) {
      chain->assign((size_t)length_, 0);
      int cell = last;
      int pieces = last_pieces;
      for (int used = length_; used >= 1; --used) {
        (*chain)[(size_t)used - 1] = cell;
        if (used == 1) break;
        // A chain reaches a cell from the one below it by a step, from
        // any other by a jump — a piece earlier.
        const int before = came_from_[at(used, pieces, cell)];
        if (before != cell - 1) --pieces;
        cell = before;
      }
    }
    return least;
  }

 private:
  size_t at(int used, int pieces, int cell) const {
    return ((size_t)used * (size_t)(kMaxPieces + 1) + (size_t)pieces) *
               (size_t)count_ +
           (size_t)cell;
  }
  void relax(int used, int pieces, int cell, double cost, int before) {
    const size_t index = at(used, pieces, cell);
    if (cost < best_[index]) {
      best_[index] = cost;
      came_from_[index] = (int16_t)before;
    }
  }

  const Measurement& measurement_;
  const int length_;
  const int count_;
  const double toll_;
  std::vector<char> allowed_;
  std::vector<int> allowed_after_;
  std::vector<double> landing_;
  std::vector<double> best_;
  std::vector<int16_t> came_from_;
};

/** The cheapest chain over `allowed`, or none. Ties go to the earlier
 * first cell. */
std::vector<int> bestChain(const Measurement& measurement, int length,
                           const std::vector<char>& allowed,
                           const Tuning& tuning) {
  ChainSearch search(measurement, length, tuning);
  search.allow(allowed);
  double least = kNever;
  int best_first = -1;
  for (int first = 0; first < measurement.cell_count; ++first) {
    const double cost = search.from(first, nullptr);
    if (cost < least) {
      least = cost;
      best_first = first;
    }
  }
  std::vector<int> chain;
  if (best_first >= 0) search.from(best_first, &chain);
  return chain;
}

/** "57–59 + 71". */
std::string describeCells(const std::vector<int>& cells) {
  std::string text;
  for (size_t index = 0; index < cells.size();) {
    size_t last = index;
    while (last + 1 < cells.size() && cells[last + 1] == cells[last] + 1) {
      ++last;
    }
    if (!text.empty()) text += " + ";
    text += std::to_string(cells[index]);
    if (last > index) text += "–" + std::to_string(cells[last]);
    index = last + 1;
  }
  return text;
}

/** What a seam adds beyond a jump's unlikeness, by kind. */
struct SeamFaults {
  double sliced = 0.0;
  double ringing = 0.0;
  double lean = 0.0;
  double worst() const { return std::max({sliced, ringing, lean}); }
};

SeamFaults faultsOf(const Seam& seam, const Tuning& tuning) {
  SeamFaults faults;
  faults.sliced = tuning.sliced_hit_cost * seam.sliced;
  faults.ringing = tuning.ringing_weight *
                   std::max(0.0, seam.ringing_step_db - tuning.ringing_step_db);
  faults.lean = tuning.lean_step_weight *
                std::max(0.0, seam.lean_step_ms - tuning.lean_step_ms);
  return faults;
}

}  // namespace

int lengthFor(int64_t quantum, double sample_rate, int pattern,
              const Tuning& tuning) {
  if (quantum <= 0 || sample_rate <= 0.0) return 1;
  const double seconds = (double)quantum / sample_rate;
  const int shortest = std::max(
      1, (int)std::ceil(tuning.loop_shortest_seconds / seconds - 1.0e-9));
  const int longest =
      (int)std::floor(tuning.loop_longest_seconds / seconds + 1.0e-9);
  if (longest < shortest) {
    // None lands: the nearest to the range, from either side.
    const int under = std::max(1, longest);
    const double under_by = tuning.loop_shortest_seconds - under * seconds;
    const double over_by = shortest * seconds - tuning.loop_longest_seconds;
    return longest >= 1 && under_by < over_by ? under : shortest;
  }
  const double middle =
      0.5 * (tuning.loop_shortest_seconds + tuning.loop_longest_seconds);
  int best = shortest;
  bool best_whole = false;
  double best_distance = kNever;
  for (int length = shortest; length <= longest; ++length) {
    const bool whole = pattern >= 1 && length % pattern == 0;
    const double distance = std::abs(length * seconds - middle);
    if ((whole && !best_whole) ||
        (whole == best_whole && distance < best_distance - 1.0e-9)) {
      best = length;
      best_whole = whole;
      best_distance = distance;
    }
  }
  return best;
}

Candidate scoreCells(const Measurement& measurement,
                     const std::vector<int>& cells, const Tuning& tuning) {
  Candidate candidate;
  candidate.cells = cells;
  if (cells.empty() || measurement.cell_count == 0) return candidate;
  // The runs of consecutive cells, as [first index, last index].
  std::vector<std::pair<size_t, size_t>> runs;
  for (size_t index = 0; index < cells.size();) {
    size_t last = index;
    while (last + 1 < cells.size() && cells[last + 1] == cells[last] + 1) {
      ++last;
    }
    runs.push_back({index, last});
    index = last + 1;
  }
  size_t longest = 0;
  for (size_t run = 0; run < runs.size(); ++run) {
    Seam seam = judgeSeam(measurement, cells[runs[run].second],
                          cells[runs[(run + 1) % runs.size()].first], tuning);
    seam.wrap = run + 1 == runs.size();
    // The table's cost is the one the search adds.
    seam.cost = (double)jumpCost(measurement, seam.from_cell, seam.to_cell) +
                (seam.wrap ? 0.0 : tuning.splice_toll);
    candidate.seams.push_back(seam);
    candidate.seam_cost += seam.cost;
    if (runs[run].second - runs[run].first >
        runs[longest].second - runs[longest].first) {
      longest = run;
    }
  }
  // Each piece starts at the lead of the seam into it and ends at the
  // lead of the seam out of it.
  for (size_t run = 0; run < runs.size(); ++run) {
    const Seam& into = candidate.seams[(run + runs.size() - 1) % runs.size()];
    const Seam& out_of = candidate.seams[run];
    Piece piece;
    piece.start =
        (int64_t)cells[runs[run].first] * measurement.quantum - into.lead;
    piece.end = (int64_t)(cells[runs[run].second] + 1) * measurement.quantum -
                out_of.lead;
    candidate.pieces.push_back(piece);
  }
  candidate.top_cell = cells[runs[longest].first];
  candidate.top = (int64_t)candidate.top_cell * measurement.quantum;
  candidate.groove = measurement.cells[(size_t)cells.front()].groove;
  double matched = 0.0;
  double deviation = 0.0;
  for (const int cell : cells) {
    const Cell& one = measurement.cells[(size_t)cell];
    candidate.cell_cost += one.cost;
    matched += one.matched_weight;
    deviation += one.deviation_sum_ms;
    if (!mayChoose(measurement, cell)) candidate.holds_unchosen_cell = true;
  }
  candidate.cost = candidate.cell_cost + candidate.seam_cost;
  candidate.spread_ms = matched > 0.0 ? deviation / matched : 0.0;
  candidate.whole_patterns =
      measurement.pattern >= 1 && (int)cells.size() % measurement.pattern == 0;
  candidate.clean =
      matched > 0.0 && candidate.spread_ms <= tuning.clean_spread_ms;
  for (const Seam& seam : candidate.seams) {
    if (faultsOf(seam, tuning).worst() > 0.0) candidate.clean = false;
  }
  return candidate;
}

std::vector<Candidate> choose(const Measurement& measurement, int length,
                              int count, const Tuning& tuning) {
  std::vector<Candidate> candidates;
  if (measurement.refusal != Refusal::NONE || length < 1 || count < 1 ||
      measurement.cell_count < length + 2) {
    return candidates;
  }
  const size_t grooves = measurement.grooves.size();
  std::vector<std::vector<char>> allowed(
      grooves, std::vector<char>((size_t)measurement.cell_count, 0));
  for (int cell = 0; cell < measurement.cell_count; ++cell) {
    if (mayChoose(measurement, cell)) {
      allowed[(size_t)measurement.cells[(size_t)cell].groove][(size_t)cell] = 1;
    }
  }
  // Round by round: each groove's best loop of the cells its earlier
  // candidates left.
  std::vector<char> spent(grooves, 0);
  while ((int)candidates.size() < count) {
    bool any = false;
    for (size_t groove = 0;
         groove < grooves && (int)candidates.size() < count; ++groove) {
      if (spent[groove]) continue;
      const std::vector<int> chain =
          bestChain(measurement, length, allowed[groove], tuning);
      if (chain.empty()) {
        spent[groove] = 1;
        continue;
      }
      for (const int cell : chain) allowed[groove][(size_t)cell] = 0;
      candidates.push_back(scoreCells(measurement, chain, tuning));
      any = true;
    }
    if (!any) break;
  }
  return candidates;
}

Standing standingOf(const Measurement& measurement, int length, double cost,
                    const Tuning& tuning) {
  Standing standing;
  standing.best_cost = kNever;
  standing.best_run_cost = kNever;
  if (measurement.refusal != Refusal::NONE || length < 1 ||
      measurement.cell_count < length) {
    return standing;
  }
  // A cost within this of another stands level with it.
  constexpr double kLevel = 1.0e-6;
  standing.rank = 1;
  standing.run_rank = 1;
  const size_t grooves = measurement.grooves.size();
  for (size_t groove = 0; groove < grooves; ++groove) {
    std::vector<char> allowed((size_t)measurement.cell_count, 0);
    for (int cell = 0; cell < measurement.cell_count; ++cell) {
      allowed[(size_t)cell] =
          mayChoose(measurement, cell) &&
          measurement.cells[(size_t)cell].groove == (int)groove;
    }
    ChainSearch search(measurement, length, tuning);
    search.allow(allowed);
    for (int first = 0; first < measurement.cell_count; ++first) {
      const double best = search.from(first, nullptr);
      if (best == kNever) continue;
      ++standing.loop_count;
      standing.best_cost = std::min(standing.best_cost, best);
      if (best < cost - kLevel) ++standing.rank;
    }
  }
  std::vector<int> run((size_t)length);
  for (int first = 0; first + length <= measurement.cell_count; ++first) {
    std::iota(run.begin(), run.end(), first);
    const double run_cost = scoreCells(measurement, run, tuning).cost;
    ++standing.run_count;
    standing.best_run_cost = std::min(standing.best_run_cost, run_cost);
    if (run_cost < cost - kLevel) ++standing.run_rank;
  }
  return standing;
}

std::string verdictOf(const Measurement& measurement,
                      const Candidate& candidate, const Tuning& tuning) {
  std::string text = "Pocket: " + describeCells(candidate.cells) + " of " +
                     std::to_string(measurement.cell_count) + " · " +
                     std::to_string(candidate.cells.size()) + "Q · ±" +
                     std::to_string((int)std::lround(candidate.spread_ms)) +
                     " ms · ";
  const Seam* weakest = nullptr;
  double worst = 0.0;
  for (const Seam& seam : candidate.seams) {
    const double fault = faultsOf(seam, tuning).worst();
    if (fault > worst) {
      worst = fault;
      weakest = &seam;
    }
  }
  if (weakest == nullptr) {
    text += "seams clean";
  } else {
    const SeamFaults faults = faultsOf(*weakest, tuning);
    text += "seam " + std::to_string(weakest->from_cell) + "→" +
            std::to_string(weakest->to_cell) + ": ";
    if (faults.sliced >= faults.ringing && faults.sliced >= faults.lean) {
      text += "a sliced hit";
    } else if (faults.ringing >= faults.lean) {
      text += std::to_string((int)std::lround(weakest->ringing_step_db)) +
              " dB ringing step";
    } else {
      text += std::to_string((int)std::lround(weakest->lean_step_ms)) +
              " ms lean step";
    }
  }
  if (!candidate.whole_patterns) {
    text += " · the pattern is " + std::to_string(measurement.pattern) + "Q";
  }
  return text;
}

std::string refusalVerdict(const Measurement& measurement, int length) {
  switch (measurement.refusal) {
    case Refusal::NO_QUANTUM:
      return "Pocket: no Q to cut the take by — left as played";
    case Refusal::OFF_THE_GRID:
      return "Pocket: the take is not a whole number of Q — left as played";
    case Refusal::NO_HITS:
      return "Pocket: no hits found — left as played";
    case Refusal::NONE:
      break;
  }
  if (measurement.cell_count < length + 2) {
    return "Pocket: the take is " + std::to_string(measurement.cell_count) +
           "Q, too short for " + std::to_string(length) +
           "Q — left as played";
  }
  return "Pocket: no groove holds " + std::to_string(length) +
         " cells to choose — left as played";
}

}  // namespace celestrian::dsp::pocket
