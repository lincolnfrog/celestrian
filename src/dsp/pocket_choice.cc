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
/** Two costs within this of each other are the same cost to the search:
 * sums of the same numbers in another order. */
constexpr double kSameCost = 1.0e-9;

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

/** THE EXACT SEARCH for the cheapest closed chain of `length` cells of
 * `allowed`: a chain steps to the next cell for nothing or jumps ahead
 * for the jump's cost and the toll, in at most kMaxPieces pieces, and the
 * wrap closes it.
 *
 * Two tables. WHAT IS LEFT (built once): from each cell, the least a
 * chain still pays to take so many more cells with so many jumps left —
 * every chain's cost but its wrap. THE CHAINS FROM ONE FIRST CELL (from):
 * over (cells used, pieces, the cell stood on), where a state is dropped
 * as soon as what it has paid, what is left at the least and the least
 * wrap back to the first cell come to more than the ceiling it is held
 * to. With the best chain found so far as the ceiling, most first cells
 * are settled without a step; the answer is the one a search of every
 * chain gives. */
class ChainSearch {
 public:
  ChainSearch(const Measurement& measurement, int length,
              const std::vector<char>& allowed)
      : measurement_(measurement),
        length_(length),
        count_(measurement.cell_count),
        toll_(measurement.tuning.splice_toll),
        allowed_(allowed) {
    allowed_after_.assign((size_t)count_ + 1, 0);
    cost_.assign((size_t)count_, kNever);
    landing_.assign((size_t)count_, kNever);
    for (int cell = count_ - 1; cell >= 0; --cell) {
      allowed_after_[(size_t)cell] = allowed_after_[(size_t)cell + 1] +
                                     (allowed_[(size_t)cell] ? 1 : 0);
      if (!allowed_[(size_t)cell]) continue;
      cost_[(size_t)cell] = measurement_.cells[(size_t)cell].cost;
      landing_[(size_t)cell] = cost_[(size_t)cell] + toll_;
    }
    buildWhatIsLeft();
    // The least any chain from a first cell pays to wrap back to it: its
    // last cell is at least length − 1 cells above.
    least_wrap_.assign((size_t)count_, kNever);
    for (int first = 0; first < count_; ++first) {
      for (int last = first + length_ - 1; last < count_; ++last) {
        if (!allowed_[(size_t)last]) continue;
        least_wrap_[(size_t)first] =
            std::min(least_wrap_[(size_t)first],
                     (double)jumpCost(measurement_, last, first));
      }
    }
    const size_t states =
        (size_t)(length_ + 1) * (size_t)(kMaxPieces + 1) * (size_t)count_;
    best_.assign(states, kNever);
    came_from_.assign(states, -1);
  }

  /** Whether a chain's lowest cell can be `first`. */
  bool reaches(int first) const { return leastFrom(first) != kNever; }

  /** No chain whose lowest cell is `first` costs less than this (kNever
   * when there is none). */
  double leastFrom(int first) const {
    if (!allowed_[(size_t)first]) return kNever;
    return cost_[(size_t)first] + left(length_ - 1, kMaxPieces - 1, first) +
           least_wrap_[(size_t)first];
  }

  /** The least cost of a chain whose lowest cell is `first`, and its
   * cells into `chain` when given — exact when it is no more than
   * `ceiling`; when it is more, an answer over the ceiling or kNever. */
  double from(int first, double ceiling, std::vector<int>* chain) {
    if (leastFrom(first) == kNever) return kNever;
    const double wrap = least_wrap_[(size_t)first];
    std::fill(best_.begin(), best_.end(), kNever);
    best_[at(1, 1, first)] = cost_[(size_t)first];
    for (int used = 1; used < length_; ++used) {
      const int most_pieces = std::min(used, kMaxPieces);
      for (int pieces = 1; pieces <= most_pieces; ++pieces) {
        for (int cell = first; cell < count_; ++cell) {
          const double cost = best_[at(used, pieces, cell)];
          if (cost == kNever) continue;
          if (cost + left(length_ - used, kMaxPieces - pieces, cell) + wrap >
              ceiling + kSameCost) {
            continue;
          }
          if (cell + 1 < count_ && allowed_[(size_t)cell + 1]) {
            relax(used + 1, pieces, cell + 1,
                  cost + cost_[(size_t)cell + 1], cell);
          }
          if (pieces == kMaxPieces) continue;
          const float* jumps = measurement_.jump_cost.data() +
                               (size_t)cell * (size_t)count_;
          double* next = best_.data() + at(used + 1, pieces + 1, 0);
          int32_t* next_from = came_from_.data() + at(used + 1, pieces + 1, 0);
          for (int to = cell + 2; to < count_; ++to) {
            const double landed =
                cost + (double)jumps[to] + landing_[(size_t)to];
            if (landed < next[to]) {
              next[to] = landed;
              next_from[to] = (int32_t)cell;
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
      came_from_[index] = (int32_t)before;
    }
  }

  size_t leftAt(int cells, int jumps, int cell) const {
    return ((size_t)cells * (size_t)kMaxPieces + (size_t)jumps) *
               (size_t)count_ +
           (size_t)cell;
  }
  /** The least a chain standing on `cell` still pays to take `cells`
   * more, with `jumps` jumps left. */
  double left(int cells, int jumps, int cell) const {
    return left_[leftAt(cells, jumps, cell)];
  }

  void buildWhatIsLeft() {
    left_.assign((size_t)length_ * (size_t)kMaxPieces * (size_t)count_, 0.0);
    std::vector<double> after_landing((size_t)count_);
    for (int cells = 1; cells < length_; ++cells) {
      for (int jumps = 0; jumps < kMaxPieces; ++jumps) {
        if (jumps > 0) {
          for (int to = 0; to < count_; ++to) {
            after_landing[(size_t)to] =
                landing_[(size_t)to] + left(cells - 1, jumps - 1, to);
          }
        }
        for (int cell = 0; cell < count_; ++cell) {
          double least = kNever;
          if (allowed_after_[(size_t)cell + 1] >= cells) {
            if (cell + 1 < count_ && allowed_[(size_t)cell + 1]) {
              least = cost_[(size_t)cell + 1] + left(cells - 1, jumps, cell + 1);
            }
            if (jumps > 0) {
              const float* row = measurement_.jump_cost.data() +
                                 (size_t)cell * (size_t)count_;
              for (int to = cell + 2; to < count_; ++to) {
                least = std::min(least,
                                 (double)row[to] + after_landing[(size_t)to]);
              }
            }
          }
          left_[leftAt(cells, jumps, cell)] = least;
        }
      }
    }
  }

  const Measurement& measurement_;
  const int length_;
  const int count_;
  const double toll_;
  const std::vector<char> allowed_;
  std::vector<int> allowed_after_;
  /** A cell's cost, and its cost landed on by a jump (kNever for a cell
   * not allowed). */
  std::vector<double> cost_;
  std::vector<double> landing_;
  std::vector<double> left_;
  std::vector<double> least_wrap_;
  std::vector<double> best_;
  std::vector<int32_t> came_from_;
};

/** The first cells a chain can start on, the most promising first (of
 * two as promising, the earlier). */
std::vector<int> firstsInOrder(const ChainSearch& search, int count) {
  std::vector<int> firsts;
  for (int first = 0; first < count; ++first) {
    if (search.reaches(first)) firsts.push_back(first);
  }
  std::stable_sort(firsts.begin(), firsts.end(), [&search](int a, int b) {
    return search.leastFrom(a) < search.leastFrom(b);
  });
  return firsts;
}

/** The cheapest chain `search` holds, or none, and the least cost into
 * `cost` when given. Of the first cells whose best chain is the same
 * cost as the cheapest of all (kSameCost), the earliest: the sameness is
 * held to the one least cost, never from one chain to the next, so a run
 * of near-ties cannot walk away from it. */
std::vector<int> bestChain(ChainSearch& search, int cell_count,
                           double* cost = nullptr) {
  /** A first cell whose best chain is as cheap as any found so far. */
  struct Contender {
    int first;
    double cost;
    std::vector<int> chain;
  };
  std::vector<Contender> contenders;
  double least = kNever;
  std::vector<int> chain;
  for (const int first : firstsInOrder(search, cell_count)) {
    if (search.leastFrom(first) > least + kSameCost) break;
    const double found = search.from(first, least, &chain);
    if (found == kNever || found > least + kSameCost) continue;
    if (found < least) {
      least = found;
      std::erase_if(contenders, [least](const Contender& one) {
        return one.cost > least + kSameCost;
      });
    }
    contenders.push_back({first, found, chain});
  }
  if (cost != nullptr) *cost = least;
  const Contender* best = nullptr;
  for (const Contender& one : contenders) {
    if (best == nullptr || one.first < best->first) best = &one;
  }
  return best != nullptr ? best->chain : std::vector<int>();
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

/** The cells Pocket may choose of one groove. */
std::vector<char> allowedOf(const Measurement& measurement, int groove) {
  std::vector<char> allowed((size_t)measurement.cell_count, 0);
  for (int cell = 0; cell < measurement.cell_count; ++cell) {
    allowed[(size_t)cell] =
        mayChoose(measurement, cell) &&
        measurement.cells[(size_t)cell].groove == groove;
  }
  return allowed;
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
                     const std::vector<int>& cells) {
  const Tuning& tuning = measurement.tuning;
  Candidate candidate;
  if (cells.empty() || measurement.refusal != Refusal::NONE) return candidate;
  for (size_t index = 0; index < cells.size(); ++index) {
    if (cells[index] < 0 || cells[index] >= measurement.cell_count ||
        (index > 0 && cells[index] <= cells[index - 1])) {
      return candidate;
    }
  }
  candidate.cells = cells;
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
                          cells[runs[(run + 1) % runs.size()].first]);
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
  double weight = 0.0;
  double distance = 0.0;
  for (const int cell : cells) {
    const Cell& one = measurement.cells[(size_t)cell];
    candidate.cell_cost += one.cost;
    weight += one.spread_weight;
    distance += one.spread_sum_ms;
    if (!mayChoose(measurement, cell)) candidate.holds_unchosen_cell = true;
  }
  candidate.cost = candidate.cell_cost + candidate.seam_cost;
  candidate.spread_ms = weight > 0.0 ? distance / weight : 0.0;
  candidate.whole_patterns =
      measurement.pattern >= 1 && (int)cells.size() % measurement.pattern == 0;
  candidate.clean =
      weight > 0.0 && candidate.spread_ms <= tuning.clean_spread_ms;
  for (const Seam& seam : candidate.seams) {
    if (faultsOf(seam, tuning).worst() > 0.0) candidate.clean = false;
  }
  return candidate;
}

std::vector<Candidate> choose(const Measurement& measurement, int length,
                              int count) {
  std::vector<Candidate> candidates;
  if (measurement.refusal != Refusal::NONE || length < 1 || count < 1 ||
      measurement.cell_count < length + 2) {
    return candidates;
  }
  const size_t grooves = measurement.grooves.size();
  std::vector<std::vector<char>> allowed;
  for (size_t groove = 0; groove < grooves; ++groove) {
    allowed.push_back(allowedOf(measurement, (int)groove));
  }
  // Round by round: each groove's best loop of the cells its earlier
  // candidates left.
  std::vector<char> spent(grooves, 0);
  while ((int)candidates.size() < count) {
    bool any = false;
    for (size_t groove = 0;
         groove < grooves && (int)candidates.size() < count; ++groove) {
      if (spent[groove]) continue;
      ChainSearch search(measurement, length, allowed[groove]);
      const std::vector<int> chain =
          bestChain(search, measurement.cell_count);
      if (chain.empty()) {
        spent[groove] = 1;
        continue;
      }
      for (const int cell : chain) allowed[groove][(size_t)cell] = 0;
      candidates.push_back(scoreCells(measurement, chain));
      any = true;
    }
    if (!any) break;
  }
  return candidates;
}

Standing standingOf(const Measurement& measurement, int length, double cost) {
  Standing standing;
  standing.best_cost = kNever;
  standing.best_run_cost = kNever;
  if (measurement.refusal != Refusal::NONE || length < 1 ||
      measurement.cell_count < length) {
    return standing;
  }
  // A cost within this of another stands level with it.
  constexpr double kLevel = 1.0e-6;
  int cheaper_loops = 0;
  for (size_t groove = 0; groove < measurement.grooves.size(); ++groove) {
    // One search per groove: its tables serve the best loop and every
    // first cell's.
    ChainSearch search(measurement, length,
                       allowedOf(measurement, (int)groove));
    double least = kNever;
    bestChain(search, measurement.cell_count, &least);
    standing.best_cost = std::min(standing.best_cost, least);
    for (int first = 0; first < measurement.cell_count; ++first) {
      if (!search.reaches(first)) continue;
      ++standing.loop_count;
      // Only a first cell that could cost less is searched, and only for
      // a loop that does.
      if (search.leastFrom(first) >= cost - kLevel) continue;
      if (search.from(first, cost, nullptr) < cost - kLevel) ++cheaper_loops;
    }
  }
  standing.rank = standing.loop_count > 0 ? 1 + cheaper_loops : 0;
  int cheaper_runs = 0;
  std::vector<int> run((size_t)length);
  for (int first = 0; first + length <= measurement.cell_count; ++first) {
    std::iota(run.begin(), run.end(), first);
    bool may = true;
    for (const int cell : run) {
      may = may && mayChoose(measurement, cell) &&
            measurement.cells[(size_t)cell].groove ==
                measurement.cells[(size_t)first].groove;
    }
    if (!may) continue;
    const double run_cost = scoreCells(measurement, run).cost;
    ++standing.run_count;
    standing.best_run_cost = std::min(standing.best_run_cost, run_cost);
    if (run_cost < cost - kLevel) ++cheaper_runs;
  }
  standing.run_rank = standing.run_count > 0 ? 1 + cheaper_runs : 0;
  return standing;
}

std::string verdictOf(const Measurement& measurement,
                      const Candidate& candidate) {
  const Tuning& tuning = measurement.tuning;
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
    case Refusal::TOO_MANY_CELLS:
      return "Pocket: the take is " + std::to_string(measurement.cell_count) +
             "Q, more than the " + std::to_string(kMaxCells) +
             " Pocket reads — left as played";
    case Refusal::NO_GROOVE:
      return "Pocket: no groove found — left as played";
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
