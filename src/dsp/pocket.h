#pragma once

/**
 * POCKET — THE MEASUREMENT AND THE CHOICE (docs/pocket.md §3): what a
 * long drum take over an existing Q holds, and the best loop of a given
 * length to set from it. Pure functions over one mono span — no engine
 * types, no graph — so the unit tests feed them made takes and the rig
 * (src/headless/pocket_rig.cc) only gathers and reports. Never on the
 * audio thread: everything here allocates freely. The measurement is
 * pocket.cc, the choice pocket_choice.cc.
 *
 * THE MEASUREMENT (measure):
 *   - the take is split in three bands; in each the ONSET STRENGTH is
 *     the rise of the level, read every millisecond; a HIT is a peak of
 *     it that lifts the level over the decay it sits on, placed where
 *     its attack starts — a drum's own ringing makes none;
 *   - the take is cut into whole-Q CELLS (cell k = [kQ, (k+1)Q)); a
 *     cell's fingerprint is its hits — which band, when, how hard — with
 *     each band counting the same over the take, and each band's part
 *     turned by the band's RING: how long its strokes sound on. The same
 *     strokes on a ride and on a closed hi-hat are two different cells;
 *   - the PATTERN is the smallest count of cells after which the playing
 *     comes round; cells that are alike form the GROOVES; a cell alike
 *     to none is ODD; a take whose cells are no more alike than chance
 *     has them holds NO GROOVE, and is refused: nothing in it says what
 *     a good cell is;
 *   - a cell's LEAN and SCATTER are measured against its groove's own
 *     usual places — where its hits fall most often — never an even
 *     division of Q (design_language.md Q21: there is no meter).
 *
 * THE CHOICE (choose): the best closed chain of `length` cells — the sum
 * of the cells' costs plus the cost of each seam, found exactly. The
 * next cell of the take is no seam. A jump costs by how unlike its
 * landing is to what usually follows the cell it leaves, anywhere in the
 * take — never by the cells it skips — by the seam itself (a sliced hit,
 * ringing that starts or stops, a lean step) and by a fixed toll.
 * The engine's limits hold by construction: pieces in rising order, at
 * most kMaxPieces, one backward jump (the wrap), every piece inside the
 * take, the period a whole number of Q. Each seam is cut at a LEAD
 * before its Q line, the same on both sides, so every jump stays a whole
 * number of Q.
 *
 * Costs are in MILLISECONDS-EQUIVALENT, lower is better: a cell that
 * leans 6 ms and scatters 4 ms costs about 10.
 *
 * Every number the measurement and the choice turn on is a field of
 * Tuning — the starting values of pocket.md §3.8 — and
 * kMeasurementVersion is raised whenever one of them, or the method,
 * changes: a scoreboard row names the version it was measured with.
 *
 * The same take and tuning give the same report, every time: there is no
 * chance in it, and every tie is broken toward the earlier cell.
 */

#include <cstdint>
#include <string>
#include <vector>

namespace celestrian::dsp::pocket {

/** Raised with every change to Tuning's defaults or to the method. */
inline constexpr int kMeasurementVersion = 6;

inline constexpr int kBandCount = 3;  // low, mid, high
inline constexpr int kLowBand = 0;
inline constexpr int kMidBand = 1;
inline constexpr int kHighBand = 2;

/** The engine's bound on a region's pieces (timing::TimeMap::kMaxSegments;
 * tests/pocket_tests.cc holds the two equal). */
inline constexpr int kMaxPieces = 8;

/** The onset strength is read this often. */
inline constexpr int kFramesPerSecond = 1000;

inline constexpr int kPatternLengthCount = 8;

/** The most cells a take is read as: the tables over every pair of cells
 * and the search over them stay small under it. */
inline constexpr int kMaxCells = 2048;

/** Every threshold and weight, in one place. All are starting values. */
struct Tuning {
  // --- The bands (pocket.md §3.2), second-order Butterworth edges.
  /** Under this the low band holds nothing: a steady offset is no level. */
  double low_band_bottom_hz = 30.0;
  double low_band_top_hz = 150.0;
  double mid_band_bottom_hz = 150.0;
  double mid_band_top_hz = 2500.0;
  double high_band_bottom_hz = 5000.0;

  // --- The level and its rise.
  /** The level of a band is its mean square over this many milliseconds
   * behind each frame (causal: a level never rises before its attack). */
  double level_window_ms[kBandCount] = {20.0, 6.0, 3.0};
  /** A band's LOUD level: this percentile of its level over the take. */
  double loud_percentile = 0.98;
  /** The level is compressed as log(1 + level / knee), the knee this far
   * under the loud level: hits far under it barely register. */
  double level_knee_db = -30.0;
  /** A band whose loud level is this far under the loudest band's holds
   * nothing to read. */
  double empty_band_db = -40.0;
  /** A take whose loudest band stays under this holds no hits. */
  double silence_dbfs = -80.0;

  // --- Hits.
  /** The least rise (in the compressed level, natural-log units) a peak
   * of the onset strength needs to be a hit — and the least LIFT: how
   * far its attack carries the level over the band's held level. */
  double hit_minimum_rise = 0.5;
  /** The HELD level of a band follows its level up at once and falls
   * this fast (dB a second) when the level drops under it: a drum's
   * decay, and whatever swells and beats inside it, stays under the held
   * level and is no hit. Slow in the low band, where a kick's ring beats
   * slowly; fast above, where a soft stroke may follow a hard one
   * closely. A stroke softer than the held level is not read. */
  double hit_hold_release_db_per_second[kBandCount] = {40.0, 100.0, 150.0};
  /** Two hits of one band start at least this far apart. */
  double hit_spacing_ms = 30.0;
  /** A hit's attack starts where its rise first passes this share of
   * its peak. */
  double attack_start_share = 0.1;
  /** A band's STRONG hit: this percentile of its hits' strengths. A
   * hit's weight is its strength against it, at most 1. */
  double strong_hit_percentile = 0.9;

  // --- The fingerprint, likeness, the pattern (§3.3).
  /** Each hit is blurred to a triangle this wide at half height on
   * either side — half the lean's reach, so a hit played as far out as
   * a lean is still followed counts as the same hit. */
  double blur_ms = 20.0;
  /** The fingerprint is sampled this often. */
  double fingerprint_step_ms = 5.0;
  /** A stroke's RING — how far the band falls before its next stroke:
   * the least of the band's levels between the two, read over windows
   * of ring_window_ms, the last of them ending where the next stroke
   * starts, in dB against the stroke's own level — the band's over this
   * long from where the stroke starts. A stroke that
   * sounds on until the next (a ride) reads near 0; one with silence
   * after it (a closed hi-hat) reads far under it. A stroke the band's
   * next one follows sooner than both lengths together is not read. A
   * cell's ring in a band is the mean of the shorter-ringing half of its
   * strokes, by their weight: what the hand keeps time on, not a crash
   * that rings over a few of them. */
  double ring_stroke_ms = 20.0;
  double ring_window_ms = 20.0;
  /** A ring is read no lower than this, and no higher than 0: a band
   * this far under a stroke before the next has fallen silent, and how
   * silent tells the room, not the drum. */
  double ring_floor_db = -30.0;
  /** A take's TWO SOUNDS in a band: the rings of the cells that stand in
   * a place by their strokes alone — an odd cell has no say — parted in
   * the two lots that lie closest about their own means, each of at
   * least minimum_place_cells cells. Means nearer than ring_same_db are
   * one sound, and the ring is left out of the band's likeness: a take
   * played on one sound is measured by its strokes alone. Means
   * ring_apart_db apart or more are two sounds: a cell on the one and a
   * cell on the other share nothing in that band, however alike their
   * strokes. Between the two lengths the turn is the share of the way.
   * At ring_apart_db 0 the ring is left out. */
  double ring_same_db = 5.0;
  double ring_apart_db = 10.0;
  /** Which sound a cell is on. The middle ring_between_share of the way
   * from the short sound's mean to the long one's is BETWEEN the two: a
   * cell whose ring lies nearer either mean than that is on that sound,
   * wholly — so two cells on one sound are exactly as alike as their
   * strokes, however their rings differ — and a cell in the middle
   * shares with each by the cosine of its part of the turn between
   * them. At a fifth, a sound's cells may ring four tenths of the way
   * towards the other and still be wholly on it: 4 dB, where the two
   * are the 10 dB apart that makes them fully two. At 0 every cell is
   * on the nearer sound; at 1 no ring but the two means is on either. A
   * cell with no stroke to read in the band stands half way at any
   * share. */
  double ring_between_share = 0.2;
  /** HOW ALIKE CELLS EVER ARE in a take: this percentile of its
   * likenesses — of each cell to the one a pattern on, and of each cell
   * to its place's usual cell. A steady take and a loose one sit on
   * different scales, so every likeness is judged against the take's
   * own. */
  double best_likeness_percentile = 0.9;
  /** A cell is of a groove when its likeness to the groove's usual cell
   * at that place is at least this share of the take's best; two single
   * cells are the same playing at this share of the best between
   * cells. */
  double alike = 0.75;
  /** Two places whose usual cells are this alike are one place; a place
   * is two when its cells part into halves whose usual cells are less
   * alike than this share of what two halves taken blindly are. A usual
   * cell is a mean over many cells, so it is judged on a fixed scale. */
  double same_place_likeness = 0.85;
  /** The pattern lengths tried, in cells. */
  int pattern_lengths[kPatternLengthCount] = {1, 2, 3, 4, 6, 8, 12, 16};
  /** The pattern is the smallest length whose mean likeness is within
   * this of the best length's. */
  double pattern_tolerance = 0.02;
  /** A take holds a groove when its cells are, a pattern apart, at least
   * this many times as alike as the same cells with one of each pair
   * slid along its Q — what chance alone gives. Strokes thrown at
   * random read up to 1.3. */
  double groove_over_chance = 1.4;
  /** A place in a groove needs at least this many cells. */
  int minimum_place_cells = 3;
  /** Two places are one groove when this share of the smaller one's
   * successions — a cell of it followed by a cell of any place, or
   * following one — are with the other: a figure two cells long is one
   * groove, a stretch of other playing with one way in and one way out
   * is another. */
  double succession_share = 0.25;
  /** Two places stand on DIFFERENT SOUNDS when in some band their cells
   * are turned, in the mean, at least this share of a quarter turn apart
   * (Tuning::ring_same_db, Tuning::ring_between_share). Such places are one groove only when the
   * successions between them are a succession_share of each one's, not
   * of the smaller alone: bars that alternate between two sounds are a
   * figure, a stretch on the ride after a stretch on the hi-hat is
   * another groove (Q-P2), whatever few bars lead from one to the
   * other. */
  double other_sound_turn = 0.5;

  // --- Tight (§3.4).
  /** The lean's reach. Hits within this of the Q line before it count
   * with the cell that follows; a cell's lean is looked for within this;
   * and a hit is laid on a usual place within this of where the place
   * stands with the cell's lean on it. */
  double lean_search_ms = 40.0;
  /** A usual place is one where at least this share of a place's cells
   * have a hit. */
  double usual_place_share = 0.5;
  /** Usual places of one band are at least this far apart. */
  double usual_place_spacing_ms = 20.0;
  /** The lean at a cell's start and at its end is read over this long
   * (at most half the cell). */
  double seam_lean_span_ms = 1000.0;
  /** The scatter given to a cell with fewer than two hits on usual
   * places: it could not be measured, which is not the same as tight. */
  double unmeasured_scatter_ms = 20.0;

  // --- A cell's cost, in ms-equivalent.
  double lean_weight = 1.0;        // per ms of lean off the groove's middle
  double scatter_weight = 1.0;     // per ms of scatter
  double level_weight = 1.0;       // per dB of level off the place's usual
  /** Per unit of unlikeness: how far a cell's likeness to its place
   * falls short of the take's best, as a share of that best. */
  double unlikeness_weight = 40.0;

  // --- The seams (§3.6).
  double lead_longest_ms = 30.0;
  /** The engine's seam fade (kernel.md §2). A cut is at least one fade
   * ahead of a hit that follows it. */
  double fade_ms = 4.0;
  /** A hit that started within this before a cut is sliced by it. */
  double attack_ms = 10.0;
  double ringing_step_db = 6.0;
  double ringing_window_ms = 80.0;
  /** Levels this far under a band's loud level ring inaudibly: steps
   * are measured above it. */
  double ringing_floor_db = -40.0;
  double lean_step_ms = 12.0;
  double sliced_hit_cost = 30.0;   // a strong hit sliced
  double ringing_weight = 2.0;     // per dB over ringing_step_db
  double lean_step_weight = 2.0;   // per ms over lean_step_ms
  double quiet_weight = 0.2;       // per unit of compressed level at the cut

  // --- A jump (§3.5).
  /** Per unit of a jump's unlikeness: how much less alike the landing is
   * to the nearest place that usually follows the place left than to
   * its own, and the cell left to the nearest place that usually comes
   * before the landing's (the mean of the two sides). Nothing for a jump
   * between places that follow one another in the take — whatever the
   * cells it skips hold. */
  double jump_unlikeness_weight = 40.0;
  /** The fixed toll of a splice: a pick is spliced only when the splice
   * gains more. The wrap pays none — every loop has one. */
  double splice_toll = 6.0;
  /** A jump that is not a whole number of the company's cycles. */
  double company_toll = 20.0;

  // --- The verdict (§3.7).
  double clean_spread_ms = 10.0;

  // --- The length (Q-P11).
  double loop_shortest_seconds = 15.0;
  double loop_longest_seconds = 20.0;
};

/** The take: one mono span that begins and ends on Q lines. A sample
 * that is no number is read as silence. */
struct Take {
  const float* samples = nullptr;
  int64_t sample_count = 0;
  double sample_rate = 48000.0;
  /** Q in samples. */
  int64_t quantum = 0;
  /** How many Qs the loops the take was played against take to come
   * round (the take's contextCycle over Q, recording.md); 1 when every
   * Q is alike to them, or when unknown. */
  int company_cells = 1;
};

/** Why nothing can be picked from a take, or NONE. */
enum class Refusal {
  NONE,
  NO_QUANTUM,   // no Q, or no samples
  OFF_THE_GRID, // the take is not a whole number of Q
  NO_HITS,      // silence, or nothing that attacks
  TOO_MANY_CELLS, // more than kMaxCells Qs
  /** The take's cells are no more alike a pattern apart than chance has
   * them (Tuning::groove_over_chance), or no place could be formed. With
   * no groove there is nothing to hold a cell's playing against, so no
   * loop is judged and none is picked. */
  NO_GROOVE,
};

struct Hit {
  int band = 0;
  /** The sample where the attack starts. */
  int64_t position = 0;
  /** The rise at its peak, in the compressed level's units. */
  double strength = 0.0;
  /** The strength against the band's strong hit, at most 1. */
  double weight = 0.0;
};

/** One Q of the take. Every cell is measured — against its own place,
 * or, when it is odd, against the place it is nearest to. */
struct Cell {
  /** Index into Measurement::grooves, −1 for an odd cell. */
  int groove = -1;
  /** Index into Measurement::places: the place this cell holds, or for
   * an odd cell the one it was measured against (−1: none exists). */
  int place = -1;
  bool odd = true;
  /** Likeness to the place's usual cell, and how far it falls short of
   * the take's best, as a share of that best (0 = as alike as cells
   * ever are). */
  double likeness = 0.0;
  double unlikeness = 1.0;
  /** + is behind. */
  double lean_ms = 0.0;
  double head_lean_ms = 0.0;
  double tail_lean_ms = 0.0;
  /** The root mean square of what is left of each hit's distance from
   * its usual place once the lean is out; a usual place with no hit in
   * reach counts as one at the reach's edge. */
  double scatter_ms = 0.0;
  /** The cell's level against its place's usual level. */
  double level_db = 0.0;
  /** Each band's ring in the cell (Tuning::ring_stroke_ms): near 0 where
   * its strokes sound on, far under it where they are over at once. A
   * cell with no stroke to read in a band is given the point half way
   * between the take's two sounds in it; 0 where the take holds none. */
  double ring_db[kBandCount] = {};
  /** Where the cell stands between the take's two sounds in each band
   * (Tuning::ring_between_share): 0 on the short sound, 1 on the long,
   * a share of the way for a cell between them; 0 in a band of one
   * sound. */
  double sound[kBandCount] = {};
  /** Hits laid on usual places, and usual places left without a hit. */
  int matched_hits = 0;
  int missed_places = 0;
  /** What a pick's spread is made of — one over the other, summed over
   * its cells: the weight of the cell's usual places (a laid hit counts
   * by its place's weight, a place left without a hit by its weight and
   * the share of cells that play it), and the same sum over each one's
   * distance from its place once the groove's middle lean is out, a
   * place left without a hit standing at the reach's edge. */
  double spread_weight = 0.0;
  double spread_sum_ms = 0.0;
  int hit_count = 0;
  double cost = 0.0;
};

/** Where a place's hits usually fall. */
struct UsualPlace {
  int band = 0;
  /** From the cell's Q line; negative is ahead of the line. */
  double offset_ms = 0.0;
  /** The share of the place's cells with a hit here. */
  double share = 0.0;
  /** The usual weight of the hit played here: a backbeat near 1, a
   * ghost note near 0. A hit's timing counts by it. */
  double weight = 0.0;
};

/** One recurring cell of a groove: the cells that play the same thing. */
struct Place {
  int groove = -1;
  int cell_count = 0;
  std::vector<UsualPlace> usual;
  double level_db = 0.0;
};

struct Groove {
  int cell_count = 0;
  int first_cell = 0;
  /** The groove's middle lean (its cells' leans are judged from it). */
  double middle_lean_ms = 0.0;
  /** How far the groove's downbeat usually sits from the Q line (+ is
   * behind), and whether a downbeat was found. Reported, never acted on. */
  double line_lean_ms = 0.0;
  bool has_downbeat = false;
};

/** One seam of a candidate: the loop leaves `from_cell` at its end and
 * picks up at the start of `to_cell`. */
struct Seam {
  int from_cell = 0;
  int to_cell = 0;
  bool wrap = false;
  /** The cut is this far before both Q lines. */
  int64_t lead = 0;  // samples
  double lead_ms = 0.0;
  /** How far the jump lands from what usually follows the cell left
   * (Tuning::jump_unlikeness_weight); 0 between places that follow one
   * another in the take. */
  double unlikeness = 0.0;
  /** The strongest hit the cut slices, by weight (0 = none). */
  double sliced = 0.0;
  /** The largest step in level across the cut, and its band. */
  double ringing_step_db = 0.0;
  int ringing_band = 0;
  double lean_step_ms = 0.0;
  bool in_company = true;
  double cost = 0.0;
};

/** A piece of a region: take positions [start, end), in samples. */
struct Piece {
  int64_t start = 0;
  int64_t end = 0;
};

/** One loop Pocket could set. */
struct Candidate {
  /** The cells, rising. The loop plays them in this order and wraps. */
  std::vector<int> cells;
  /** The region: rising, disjoint, summing to cells.size() · Q. */
  std::vector<Piece> pieces;
  /** The splices in order, then the wrap. */
  std::vector<Seam> seams;
  /** The ↺: the first cell of the longest run, and its Q line. */
  int top_cell = 0;
  int64_t top = 0;
  int groove = -1;
  /** Σ cells + Σ seams (+ the toll per splice). Lower is better. */
  double cost = 0.0;
  double cell_cost = 0.0;
  double seam_cost = 0.0;
  /** How far the pick's hits lie from the groove's usual places,
   * typically (the mean distance; a usual place it leaves unplayed
   * counts as a hit at the reach's edge). */
  double spread_ms = 0.0;
  /** Whether the pattern divides the length. */
  bool whole_patterns = true;
  /** A groove was found, the spread is within Tuning::clean_spread_ms,
   * no seam is over either step, no hit is sliced. */
  bool clean = false;
  /** Whether it holds a cell Pocket never chooses (an odd cell, the
   * take's first or last): true only for a scored region, never for a
   * candidate. */
  bool holds_unchosen_cell = false;
};

/** A take's two sounds in one band (Tuning::ring_same_db): the means of
 * the two lots that the rings of its cells in places part in, and how
 * far a cell on the one is turned from a cell on the other — 0 for one
 * sound, 1 for two that share nothing. Both means are the same, and the
 * turn 0, where the rings do not part: fewer cells read than two lots
 * need. */
struct Sounds {
  double short_db = 0.0;
  double long_db = 0.0;
  double turn = 0.0;
};

/** What a take holds. */
struct Measurement {
  int version = kMeasurementVersion;
  /** The starting values the take was measured with, out-of-range ones
   * brought into range: a length at least a millisecond, a weight or a
   * toll no less than nothing, a share between 0 and 1. The choice reads
   * these and no others, so a measurement is never scored by values it
   * was not measured with. */
  Tuning tuning;
  Refusal refusal = Refusal::NONE;
  double sample_rate = 0.0;
  int64_t quantum = 0;
  int64_t sample_count = 0;
  int cell_count = 0;
  int company_cells = 1;

  std::vector<Hit> hits;  // by position, then band
  /** Each band's two sounds, read among the cells that stand in a place
   * by their strokes alone. A take refused for holding no groove holds
   * none (all 0) when no cell stood in a place, and the two that parted
   * it when it held a groove until its sounds counted. */
  Sounds sounds[kBandCount];
  std::vector<Cell> cells;
  std::vector<Place> places;
  /** Most played first. */
  std::vector<Groove> grooves;
  /** In cells. */
  int pattern = 1;
  /** The mean likeness of cell c and cell c + n over the pairs both of
   * which are played, per tried length (−1 for a length with fewer such
   * pairs than its own count of cells). */
  double pattern_likeness[kPatternLengthCount] = {};
  /** The mean likeness of cells a pattern apart, and what chance gives:
   * the best such mean of the tried lengths with one cell of each pair
   * slid along its Q — the middle one of many slides. */
  double pattern_mean_likeness = 0.0;
  double chance_likeness = 0.0;
  /** How alike cells ever are in this take (Tuning::
   * best_likeness_percentile): between a cell and the one a pattern on,
   * and between a cell and its place's usual cell. */
  double best_between_cells = 0.0;
  double best_to_place = 0.0;

  // The tables the choice reads.
  /** cell_count × cell_count, row-major. */
  std::vector<float> likeness;
  /** cell_count × places.size(): each cell's likeness to each place's
   * usual cell. */
  std::vector<float> place_likeness;
  /** places.size() × places.size(): what usually follows what, over the
   * whole take. usually_follows[a · places + b]: cells of place b follow
   * cells of place a at least Tuning::succession_share of the times a
   * cell of a is followed by a cell of any place. usually_precedes[b ·
   * places + a]: the same succession, as a share of the times a cell of
   * b follows a cell of any place. */
  std::vector<char> usually_follows;
  std::vector<char> usually_precedes;
  /** Per Q line j (0…cell_count) and lead in whole ms (0…lead_count−1),
   * at the cut j·Q − lead: the strongest hit the cut slices; each band's
   * level over the ringing window before it, in dB; the compressed level
   * at it. */
  int lead_count = 0;
  std::vector<float> line_sliced;
  std::vector<float> line_ringing_db;  // × kBandCount
  std::vector<float> line_quiet;
  /** cell_count × cell_count: the cost of leaving cell a at its end for
   * the start of cell b (no toll). */
  std::vector<float> jump_cost;

  float likenessOf(int a, int b) const {
    return likeness[(size_t)a * (size_t)cell_count + (size_t)b];
  }
  float placeLikenessOf(int cell, int place) const {
    return place_likeness[(size_t)cell * places.size() + (size_t)place];
  }
};

/** How long each stage of one measure() took, in ms — for holding it to
 * its budget (pocket.md §3.8). Not part of the measurement: two runs
 * over one take differ here and nowhere else. */
struct StageTimes {
  double bands_ms = 0.0;      // the three bands, read every millisecond
  double hits_ms = 0.0;       // levels, their rise, the hits
  double cells_ms = 0.0;      // fingerprints, likeness, the pattern
  double places_ms = 0.0;     // places and grooves
  double tightness_ms = 0.0;  // usual places, lean, scatter
  double seams_ms = 0.0;      // every cut and every jump
  /** Of the stages above, what holds every cell against every other —
   * the table of likenesses and the table of jumps. It grows with the
   * square of the take's length, the rest with the length. */
  double pairs_ms = 0.0;

  double total() const {
    return bands_ms + hits_ms + cells_ms + places_ms + tightness_ms + seams_ms;
  }
};

/** Measures `take`. A refused take answers with `refusal` set and no
 * cells, places, grooves or tables for the choice. A take refused for
 * holding no groove keeps what it was refused by: its hits, `likeness`,
 * the pattern and how alike its cells are against chance. */
Measurement measure(const Take& take, const Tuning& tuning = {},
                    StageTimes* times = nullptr);

/** The seam from the end of cell `from` to the start of cell `to`, two
 * cells of a take that was not refused: the lead that costs least, and
 * what the seam holds and costs at it (no toll). Measurement::jump_cost
 * holds this cost for every pair. */
Seam judgeSeam(const Measurement& measurement, int from, int to);

/** THE LENGTH (Q-P11), in cells: the whole number of Qs that lands the
 * loop within Tuning's seconds — among several, a whole number of
 * `pattern`s first, then the nearest to the middle; the nearest to the
 * range when none lands; never under 1. */
int lengthFor(int64_t quantum, double sample_rate, int pattern,
              const Tuning& tuning = {});

/** The candidates of `length` cells, in Another's order (Q-P2): the best
 * loop of the groove played most, then the best of each other groove,
 * then the second-best of each, … — each made of cells no earlier
 * candidate of its groove holds. At most `count`. Empty when the take
 * holds fewer than length + 2 cells or no groove holds `length` cells
 * that may be chosen. Never chosen: odd cells, the take's first and last
 * cell, a cell twice. */
std::vector<Candidate> choose(const Measurement& measurement, int length,
                              int count);

/** The loop made of exactly `cells` (rising, each once, each a cell of
 * the take, and the take not refused — else no candidate), judged by the
 * choice's own costs whether or not Pocket would choose them: a region
 * drawn by hand, held against the candidates. */
Candidate scoreCells(const Measurement& measurement,
                     const std::vector<int>& cells);

/** Where a cost stands among Pocket's own loops of `length` cells. */
struct Standing {
  /** 1 + the first cells whose best loop costs less, of `loop_count`
   * first cells that have a loop. 0 when no first cell has one. */
  int rank = 0;
  int loop_count = 0;
  /** 1 + the unbroken runs that cost less, of `run_count` runs Pocket
   * may choose (one groove, no odd cell, neither end of the take): like
   * against like for a region drawn as one stretch. 0 when there is no
   * such run. */
  int run_rank = 0;
  int run_count = 0;
  double best_cost = 0.0;
  double best_run_cost = 0.0;
};
Standing standingOf(const Measurement& measurement, int length, double cost);

/** The status line's sentence about `candidate` (pocket.md §3.7). */
std::string verdictOf(const Measurement& measurement,
                      const Candidate& candidate);

/** The sentence for a take nothing was picked from: `refusal`, or a take
 * too short for `length`. */
std::string refusalVerdict(const Measurement& measurement, int length);

}  // namespace celestrian::dsp::pocket
