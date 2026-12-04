#pragma once

/**
 * A LOOP AS A FILE TO LISTEN TO (docs/pocket.md §9): what the Pocket rig
 * writes of a region — the owner's, or a pick. Pure functions of a take
 * and the region's pieces; pinned by tests/pocket_tests.cc (i).
 */

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "../dsp/pocket.h"

namespace celestrian::pocket_loop_file {

namespace pocket = dsp::pocket;

/** How many times round a file plays its loop, so the wrap is heard. */
inline constexpr int kLoopPasses = 2;
/** The engine's seam fade (kernel.md §2). */
inline constexpr double kSeamFadeMs = 4.0;

/** `pieces` played in order from `first` and round, `kLoopPasses` times,
 * every seam smoothed as the engine's seam fade smooths it (kernel.md
 * §2, ClipNode::applySeamFades), by the first of three ways its material
 * allows: where the take runs on past the outgoing piece, that tail is
 * crossed into the incoming AFTER the seam; else, where the take holds
 * material before the incoming piece, the outgoing is crossed into that
 * lead-in BEFORE the seam; else both sides dip. Two pieces that meet in
 * the take are no seam. The seams' fade is the loop's, as the engine's
 * is: 4 ms, or half the loop's shortest run between two seams where
 * that is less, so that no two meet — wherever the file begins.
 *
 * The file's two ends are the file's own, not the loop's. It starts and
 * ends in silence: it fades in over its first 4 ms, and its last piece
 * runs on for 4 ms more and fades out over them — or fades out where it
 * ends, when the take ends with it. These two fades lie over the
 * finished loop: one that reaches a seam's fade fades that as well, and
 * of a seam's fade that reaches past either end the file holds the part
 * inside it. So a file begun beside a seam, however near, steps nowhere
 * and shortens no fade. */
inline std::vector<float> renderLoop(const std::vector<float>& take,
                                     const std::vector<pocket::Piece>& pieces,
                                     size_t first, double sample_rate,
                                     float gain) {
  std::vector<float> out;
  if (pieces.empty()) return out;
  const int64_t size = (int64_t)take.size();
  const auto sampleAt = [&take, size](int64_t position) {
    return position >= 0 && position < size ? (double)take[(size_t)position]
                                            : 0.0;
  };
  const int64_t whole_fade =
      (int64_t)std::llround(kSeamFadeMs * sample_rate / 1000.0);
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
  // The seams' fade. A run is what the loop plays from one seam to the
  // next, round its wrap: two pieces that meet in the take are one run,
  // however short either is, and so are the file's first stretch and its
  // last, which the file's beginning cuts one run into.
  int64_t fade = whole_fade;
  {
    const size_t count = pieces.size();
    const auto seamBefore = [&pieces, count](size_t index) {
      return pieces[(index + count - 1) % count].end != pieces[index].start;
    };
    size_t after_a_seam = 0;
    while (after_a_seam + 1 < count && !seamBefore(after_a_seam)) {
      ++after_a_seam;
    }
    int64_t run = 0;
    for (size_t step = 0; step < count; ++step) {
      const size_t index = (after_a_seam + step) % count;
      if (step > 0 && seamBefore(index)) {
        fade = std::min(fade, run / 2);
        run = 0;
      }
      run += pieces[index].end - pieces[index].start;
    }
    fade = std::min(fade, run / 2);
  }
  // The file's own ends fade over this much, and the file runs on by as
  // much where the take does.
  const int64_t end_fade = std::min(whole_fade, (int64_t)played.size() / 2);
  if (outgoing_end + end_fade <= size) {
    for (int64_t index = 0; index < end_fade; ++index) {
      played.push_back(sampleAt(outgoing_end + index));
    }
  }
  const int64_t total = (int64_t)played.size();
  const auto held = [total](int64_t position) {
    return position >= 0 && position < total;
  };
  if (fade >= 2) {
    for (const Join& join : joins) {
      if (join.outgoing_end + fade <= size) {
        for (int64_t index = 0; index < fade; ++index) {
          if (!held(join.at + index)) continue;
          const double share = ramp(index, fade);
          double& value = played[(size_t)(join.at + index)];
          value = share * value +
                  (1.0 - share) * sampleAt(join.outgoing_end + index);
        }
      } else if (join.incoming_start - fade >= 0) {
        for (int64_t index = 0; index < fade; ++index) {
          if (!held(join.at - fade + index)) continue;
          const double share = ramp(index, fade);
          double& value = played[(size_t)(join.at - fade + index)];
          value = (1.0 - share) * value +
                  share * sampleAt(join.incoming_start - fade + index);
        }
      } else {
        const int64_t half = fade / 2;
        for (int64_t index = 0; index < half; ++index) {
          const double share = ramp(index, half);
          if (held(join.at - half + index)) {
            played[(size_t)(join.at - half + index)] *= 1.0 - share;
          }
          if (held(join.at + index)) {
            played[(size_t)(join.at + index)] *= share;
          }
        }
      }
    }
  }
  // In from silence and out to it, over the loop as its seams left it.
  if (end_fade >= 2) {
    for (int64_t index = 0; index < end_fade; ++index) {
      played[(size_t)index] *= ramp(index, end_fade);
      played[(size_t)(total - end_fade + index)] *=
          1.0 - ramp(index, end_fade);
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
inline std::vector<pocket::Piece> fromQLine(
    const std::vector<pocket::Piece>& pieces, int64_t quantum, int64_t lead) {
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

}  // namespace celestrian::pocket_loop_file
