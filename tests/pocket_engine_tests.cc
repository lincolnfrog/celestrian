/**
 * POCKET IN THE ENGINE (docs/pocket.md §10, "the engine end to end"): a
 * made long take lands on a lit track over an existing Q, the pick lands
 * as its region by itself, the verdict is published, and undo gives the
 * whole take back. Also: the fact is one undoable edit, saved and
 * carried by templates; a pick by hand on a group of mics; the report;
 * and the refusals (no Q, too short, a take off the grid).
 */

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include "../src/audio_engine.h"
#include "../src/session_io.h"
#include "../src/track_template.h"
#include "pocket_made_takes.h"
#include "test_utils.h"

namespace celestrian {

using test_utils::addNode;
using test_utils::EngineRig;
using test_utils::findVar;

namespace {

constexpr int64_t Q = 44100;  // one second at the engine's rate

/** A first take of silence that sets Q exactly. */
void establishQ(AudioEngine& engine) {
  test_utils::recordSilentTake(engine, Q - 100);
}

/** `cells` bars of a straight four, every stroke a little loose but
 * cells [tight, tight + 4) played dead on the line. */
std::vector<float> looseTake(int cells, int tight) {
  made_takes::Program p;
  p.sample_rate = (double)Q;
  p.quantum = Q;
  p.cells = cells;
  p.bar = [](int) { return made_takes::straightFour(); };
  p.late_ms = [tight](int cell, int stroke) {
    if (cell >= tight && cell < tight + 4) return 0.0;
    return 9.0 * made_takes::chanceOf(cell, stroke, 3);
  };
  return made_takes::render(p);
}

juce::File wavOf(const juce::String& name, const std::vector<float>& samples) {
  const juce::File file =
      test_utils::freshTempDir("pocket_engine").getChildFile(name);
  juce::AudioBuffer<float> audio(1, (int)samples.size());
  audio.copyFrom(0, 0, samples.data(), (int)samples.size());
  juce::WavAudioFormat fmt;
  std::unique_ptr<juce::FileOutputStream> stream(file.createOutputStream());
  std::unique_ptr<juce::AudioFormatWriter> writer(
      fmt.createWriterFor(stream.get(), (double)Q, 1, 32, {}, 0));
  stream.release();
  writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples());
  return file;
}

juce::var nodeVar(AudioEngine& engine, const juce::String& id) {
  return findVar(engine.getGraphState(), id);
}

/** The stored region as pieces: one window, or the segments. */
std::vector<std::pair<int64_t, int64_t>> regionOf(AudioEngine& engine,
                                                  const juce::String& id) {
  const juce::var n = nodeVar(engine, id);
  std::vector<std::pair<int64_t, int64_t>> out;
  if (auto* segs = n.getProperty("segments", {}).getArray()) {
    for (int i = 0; i + 1 < segs->size(); i += 2)
      out.push_back(
          {(int64_t)(double)(*segs)[i], (int64_t)(double)(*segs)[i + 1]});
  } else if ((int64_t)(double)n.getProperty("loopEnd", 0.0) > 0) {
    out.push_back({(int64_t)(double)n.getProperty("loopStart", 0.0),
                   (int64_t)(double)n.getProperty("loopEnd", 0.0)});
  }
  return out;
}

juce::String verdictOf(AudioEngine& engine, const juce::String& id) {
  return nodeVar(engine, id)
      .getProperty("pocket", {})
      .getProperty("verdict", "")
      .toString();
}

}  // namespace

class PocketEngineTests : public juce::UnitTest {
 public:
  PocketEngineTests() : juce::UnitTest("Pocket in the engine", "Pocket") {}

  void runTest() override {
    const std::vector<float> take = looseTake(30, 12);

    beginTest(
        "a long take recorded on a lit track lands its pick by "
        "itself; undo gives the whole take back");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      rig.recordClip(Q);  // the first loop: Q = 1 s
      expectEquals(test_utils::rootProp(engine, "quantum"), Q, "Q");
      const int64_t zero = test_utils::rootProp(engine, "islandZero");
      const int64_t L = (int64_t)take.size();
      // The kit plays the made take round and round on the Q grid.
      rig.source = [&take, zero, L](int64_t t) {
        return take[(size_t)(((t - zero) % L + L) % L)];
      };
      const juce::String id = addNode(engine, "clip");
      expect(engine.setPocket(id, true, 4), "the chip lit, Length 4");
      expect(!engine.setPocket(id, true, 4), "an identity records nothing");
      rig.record(id, 30 * Q);
      const int64_t origin =
          (int64_t)(double)nodeVar(engine, id).getProperty("origin", 0.0);
      expectEquals(
          (int64_t)(double)nodeVar(engine, id).getProperty("duration", 0.0),
          30 * Q, "the take is 30Q");
      // Where the tight bars fell in the take as recorded.
      const int64_t shift = (((origin - zero) / Q) % 30 + 30) % 30;
      const int64_t tight = ((12 - shift) % 30 + 30) % 30;
      expect(tight >= 1 && tight + 4 <= 29,
             "the tight stretch is inside the take (cell " +
                 juce::String(tight) + ")");
      engine.finishPocketJobsForTest();

      const auto region = regionOf(engine, id);
      expect(!region.empty(), "a region landed");
      int64_t total = 0, previous = 0;
      for (const auto& [a, b] : region) {
        expect(a >= previous && b > a, "rising, disjoint pieces");
        previous = b;
        total += b - a;
      }
      expectEquals(total, 4 * Q, "4Q of loop");
      expect(region.front().first > Q && region.back().second < 29 * Q,
             "never the take's first or last cell");
      expect(region.front().first >= tight * Q - Q / 20 &&
                 region.front().first < tight * Q,
             "the tight stretch, cut a little before its line (" +
                 juce::String(region.front().first) + ")");
      const juce::String verdict = verdictOf(engine, id);
      expect(verdict.startsWith("Pocket: " + juce::String(tight)),
             "the verdict names the cells: " + verdict);
      expectEquals(
          (int64_t)(double)nodeVar(engine, id).getProperty("origin", 0.0),
          origin, "with Q the origin stays");

      // The report holds the pick as the region that plays.
      const juce::var report = engine.getPocketReport(id, 0);
      expectEquals((int)report.getProperty("cellCount", 0), 30, "30 cells");
      expectEquals((int)report.getProperty("playing", -1), 0,
                   "the stored region is candidate 0");
      expect(report.getProperty("candidates", {}).size() >= 1, "candidates");

      // Undo: the whole take, looping; then no take.
      engine.undo();
      expect(regionOf(engine, id).empty(), "undo: the whole take back");
      expectEquals((int)engine.getPocketReport(id, 0).getProperty("playing", 0),
                   -1, "no candidate plays");
      // Pick now: the same pick, one press.
      expect(engine.pocketPick(id, 0, 0), "Pick now");
      expectEquals(regionOf(engine, id).front().first, region.front().first,
                   "the same pick");
      expect(!engine.pocketPick(id, 0, 0), "already that candidate");
      expect(engine.pocketPick(id, 1, 0), "Another");
      expectEquals(
          (int)engine.getPocketReport(id, 0).getProperty("playing", -1), 1,
          "candidate 1 plays");
    }

    beginTest(
        "the fact: undoable, saved and in templates; an import is picked by "
        "hand");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      establishQ(engine);
      const juce::String id = addNode(engine, "clip");
      expect(engine.setPocket(id, true, 8), "lit");
      const juce::var po = nodeVar(engine, id).getProperty("pocket", {});
      expect((bool)po.getProperty("auto", false), "published: auto");
      expectEquals((int)po.getProperty("length", 0), 8, "published: length");
      engine.undo();
      expect(!nodeVar(engine, id).hasProperty("pocket"),
             "undo: absent again (off, default)");
      engine.redo();
      auto* node = engine.findNodeByUuidForTest(id);
      const juce::var captured = track_templates::capture(*node);
      auto built = track_templates::build(captured, (double)Q);
      expect(built->pocketAuto() && built->pocketLength() == 8,
             "a template carries it");
      {
        StackNode root("root", true);
        auto clip = test_utils::loadedClip("kit", (double)Q, 0, Q, 0.1f);
        clip->setPocket(true, 8);
        auto group = std::make_unique<StackNode>("drums");
        group->setPocket(false, 16);
        root.addChild(std::move(clip));
        root.addChild(std::move(group));
        root.setQuantum(Q, 0);
        const auto trip = test_utils::roundTrip(root, (double)Q, "pocket_rt");
        expect(trip.loaded.ok && trip.loaded.children.size() == 2, "loaded");
        if (trip.loaded.children.size() == 2) {
          expect(trip.loaded.children[0]->pocketAuto() &&
                     trip.loaded.children[0]->pocketLength() == 8,
                 "a session saves it");
          expect(!trip.loaded.children[1]->pocketAuto() &&
                     trip.loaded.children[1]->pocketLength() == 16,
                 "a length alone too");
        }
      }
      expect(!engine.setPocket(
                 engine.findNodeByUuidForTest(id)->parent.load()->getUuid(),
                 true, 0),
             "the root has no pocket");

      const juce::String off = addNode(engine, "clip");
      expect(engine.setPocket(off, true, 4), "lit");
      expect(engine.importAudio(off,
                                wavOf("loose2.wav", take).getFullPathName(), 0),
             "imported");
      engine.finishPocketJobsForTest();
      expect(regionOf(engine, off).empty(),
             "an import is picked by hand, not by itself (pocket.md §2.3)");
    }

    beginTest("a group of mics, picked by hand, every mic under one region");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      establishQ(engine);
      const juce::String kit = addNode(engine, "stack");
      const juce::String a = addNode(engine, "clip", kit);
      const juce::String b = addNode(engine, "clip", kit);
      const juce::File wav = wavOf("kit.wav", take);
      expect(engine.importAudio(a, wav.getFullPathName(), 0), "mic a");
      expect(engine.importAudio(b, wav.getFullPathName(), 0), "mic b");
      expect(engine.pocketPick(kit, 0, 4), "Pick now on the kit");
      const auto region = regionOf(engine, kit);
      expect(!region.empty(), "the kit's region");
      expect(regionOf(engine, a).empty() && regionOf(engine, b).empty(),
             "the mics keep their whole takes");
      expect(verdictOf(engine, kit).startsWith("Pocket: "), "a verdict");
    }

    beginTest("refusals: too short, and not one take");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      establishQ(engine);
      const juce::String id = addNode(engine, "clip");
      const std::vector<float> short_take = looseTake(5, 1);
      expect(engine.importAudio(
                 id, wavOf("short.wav", short_take).getFullPathName(), 0),
             "imported");
      expect(!engine.pocketPick(id, 0, 4), "5Q is too short for 4Q");
      expect(verdictOf(engine, id).contains("left as played"),
             "and says so: " + verdictOf(engine, id));
      const juce::String kit = addNode(engine, "stack");
      const juce::String a = addNode(engine, "clip", kit);
      expect(engine.importAudio(a, wavOf("k1.wav", take).getFullPathName(), 0),
             "one mic");
      const juce::String b = addNode(engine, "clip", kit);
      expect(engine.importAudio(
                 b, wavOf("k2.wav", short_take).getFullPathName(), 0),
             "a mic of another length");
      expect(!engine.pocketPick(kit, 0, 4), "not one take: refused");
      expect(engine.getPocketReport(kit, 0).hasProperty("refusal"),
             "the report says why");
    }

    beginTest(
        "undo + re-record of the same length does not serve stale cached "
        "Pocket picks");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      establishQ(engine);
      const juce::String id = addNode(engine, "clip");
      const std::vector<float> take_a = looseTake(30, 8);
      const std::vector<float> take_b = looseTake(30, 20);
      expect(
          engine.importAudio(id, wavOf("a.wav", take_a).getFullPathName(), 0),
          "import take A");
      expect(engine.pocketPick(id, 0, 4), "pick from A");
      const int64_t pick_a_start = regionOf(engine, id).front().first;
      expect(pick_a_start >= 8 * Q - Q / 20 && pick_a_start < 8 * Q,
             "A picked around cell 8");
      // Undo pick, then undo import: clip is empty again.
      engine.undo();
      expectEquals(verdictOf(engine, id), juce::String(),
                   "undoing pick clears stale verdict");
      engine.undo();
      expect(
          engine.importAudio(id, wavOf("b.wav", take_b).getFullPathName(), 0),
          "import take B (same duration, same uuid, take 0)");
      expect(engine.pocketPick(id, 0, 4), "pick from B");
      const int64_t pick_b_start = regionOf(engine, id).front().first;
      expect(pick_b_start >= 20 * Q - Q / 20 && pick_b_start < 20 * Q,
             "B picked around cell 20, not stale cell 8");
    }

    beginTest(
        "bypassed region is not reported playing; negative index is refused");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      establishQ(engine);
      const juce::String id = addNode(engine, "clip");
      expect(
          engine.importAudio(id, wavOf("byp.wav", take).getFullPathName(), 0),
          "imported");
      expect(!engine.pocketPick(id, -1, 4), "negative index refused");
      expect(engine.pocketPick(id, 0, 4), "picked");
      expectEquals(
          (int)engine.getPocketReport(id, 4).getProperty("playing", -1), 0,
          "candidate 0 playing");
      expect(engine.toggleLoopWindow(id), "bypass region");
      expectEquals((int)engine.getPocketReport(id, 4).getProperty("playing", 0),
                   -1, "bypassed region reports playing = -1");
      // Re-picking the bypassed candidate turns the region back on.
      expect(engine.pocketPick(id, 0, 4), "re-pick un-bypasses");
      expectEquals(
          (int)engine.getPocketReport(id, 4).getProperty("playing", -1), 0,
          "re-picked candidate is playing again");
    }

    beginTest(
        "lit group and lit child only land a region on the group; mapped "
        "child refuses group pick");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      rig.recordClip(Q);
      const int64_t zero = test_utils::rootProp(engine, "islandZero");
      const int64_t L = (int64_t)take.size();
      rig.source = [&take, zero, L](int64_t t) {
        return take[(size_t)(((t - zero) % L + L) % L)];
      };
      const juce::String kit = addNode(engine, "stack");
      const juce::String mic = addNode(engine, "clip", kit);
      expect(engine.setPocket(kit, true, 4), "group lit");
      expect(engine.setPocket(mic, true, 4), "child also lit");
      rig.record(kit, 30 * Q);
      engine.finishPocketJobsForTest();
      expect(!regionOf(engine, kit).empty(), "group got the region");
      expect(regionOf(engine, mic).empty(),
             "child did not get a stacked region");

      // Undo group pick, put a region on the child: group pick now refuses.
      engine.undo();
      expect(engine.setLoopPoints(mic, 0, 4 * Q), "child region");
      expect(!engine.pocketPick(kit, 0, 4),
             "group refuses when a child already has a loop region");
    }

    beginTest(
        "a lit child still gets its auto-pick when its lit group is too short");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      rig.recordClip(Q);
      const int64_t zero = test_utils::rootProp(engine, "islandZero");
      const int64_t L = (int64_t)take.size();
      rig.source = [&take, zero, L](int64_t t) {
        return take[(size_t)(((t - zero) % L + L) % L)];
      };
      const juce::String kit = addNode(engine, "stack");
      const juce::String mic = addNode(engine, "clip", kit);
      expect(engine.setPocket(kit, true, 16), "group lit for 16Q");
      expect(engine.setPocket(mic, true, 4), "child lit for 4Q");
      rig.record(kit, 12 * Q);
      engine.finishPocketJobsForTest();
      expect(regionOf(engine, kit).empty(), "group refused as too short");
      expect(!regionOf(engine, mic).empty(),
             "child still received its 4Q auto-pick");
    }

    beginTest(
        "multi-piece definer pick places islandZero at the heard moment of "
        "its top");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      const juce::String id = rig.recordClip(30 * Q);
      // Two-piece map [2Q, 4Q) + [7Q, 11Q) = 6Q period; top at 7Q (second
      // piece) has heardOffsetOf(7Q) = 2Q, so zero = origin + 2Q + 2Q.
      celestrian::timing::TimeMap m;
      m.segs[0] = {2 * Q, 4 * Q};
      m.segs[1] = {7 * Q, 11 * Q};
      m.n = 2;
      expect(engine.setSegments(id, m), "set multi-piece map on definer");
      const auto* clip =
          dynamic_cast<const ClipNode*>(engine.findNodeByUuidForTest(id));
      expect(clip != nullptr);
      // Verify Pocket pick on a sole definer keeps islandZero consistent with
      // origin + a0 + heardOffsetOf(top) for every candidate.
      expect(engine.undo(), "undo manual map");
      const auto report = engine.getPocketReport(id, 4);
      if (auto* arr =
              report.getProperty("candidates", juce::var()).getArray()) {
        for (int i = 0; i < arr->size(); ++i) {
          expect(engine.pocketPick(id, i, 4), "pick candidate on definer");
          const auto* c =
              dynamic_cast<const ClipNode*>(engine.findNodeByUuidForTest(id));
          const auto sm = c->storedMap();
          const int64_t top = c->effectiveTop();
          const int64_t h = sm.heardOffsetOf(top);
          const int64_t expected_zero =
              c->origin_samples.load() + sm.mapOffset(0) + (h >= 0 ? h : 0);
          expectEquals(test_utils::rootProp(engine, "islandZero"),
                       expected_zero,
                       "islandZero matches heard moment of candidate top");
        }
      }
    }

    beginTest("a pick on the loop that sets Q keeps Q: its bars are the count");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      establishQ(engine);
      const juce::String id = addNode(engine, "clip");
      expect(engine.importAudio(id, wavOf("d.wav", take).getFullPathName(), 0));
      expect(engine.setDefiner(id), "the take sets Q now");
      expect(engine.setLoopBars(30));
      expectEquals(test_utils::rootProp(engine, "quantum"), Q);
      expect(engine.pocketPick(id, 0, 4), "picked");
      expectEquals(test_utils::rootProp(engine, "quantum"), Q, "Q stands");
      expectEquals((int)test_utils::rootProp(engine, "loopBars"), 4);
      engine.undo();
      expectEquals((int)test_utils::rootProp(engine, "loopBars"), 30);
    }
  }
};

static PocketEngineTests pocketEngineTests;

}  // namespace celestrian
