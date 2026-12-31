/**
 * Track templates (design_language.md Q17 — the Q7 companion).
 *
 * Pins:
 *  - capture = structure + names + inputs, NOTHING else (a template is
 *    pre-Q by construction, like its whole-session cousin);
 *  - build stamps fresh EMPTY armable copies (new uuids, no audio);
 *  - insertTrackTemplate is ONE undoable edit — a 5-track group
 *    arrives and departs the undo log whole;
 *  - the ProjectManager library round-trips through disk (save → list
 *    → create), overwrites by name, and survives junk files.
 *
 * Twin: ui/js/tests/track_templates.test.mjs (mock store parity).
 */

#include <juce_core/juce_core.h>

#include <memory>

#include "../src/audio_engine.h"
#include "../src/project_manager.h"
#include "../src/track_template.h"
#include "test_utils.h"

namespace celestrian {

using test_utils::nodesOf;

namespace {

/** Top-level node count of the engine's published graph. (Hold the
 * state var alive across the array access — getArray() points INTO the
 * var; a temporary would dangle.) */
int topCount(AudioEngine& engine) {
  const juce::var state = engine.getGraphState();
  auto* n = nodesOf(state);
  return n ? n->size() : 0;
}

/** The i-th top-level node var (void when out of range). */
juce::var topNode(AudioEngine& engine, int i) {
  const juce::var state = engine.getGraphState();
  auto* n = nodesOf(state);
  return (n != nullptr && i < n->size()) ? (*n)[i] : juce::var();
}

}  // namespace

class TrackTemplateTests : public juce::UnitTest {
 public:
  TrackTemplateTests()
      : juce::UnitTest("Track Templates (Q17)", "Audio Engine") {}

  void runTest() override {
    beginTest("capture: structure + names + inputs, nothing else");
    {
      StackNode drums("Drums");
      auto kick = std::make_unique<ClipNode>("Kick", 44100.0);
      kick->setInputChannel(0);
      auto over = std::make_unique<ClipNode>("Overheads", 44100.0);
      over->setInputChannel(2);
      over->setInputChannelRight(3);  // stereo pair survives capture
      drums.addChild(std::move(kick));
      drums.addChild(std::move(over));

      const juce::var v = track_templates::capture(drums);
      expectEquals(v.getProperty("type", "").toString(),
                   juce::String("stack"), "group captures as stack");
      expectEquals(v.getProperty("name", "").toString(),
                   juce::String("Drums"), "name kept");
      auto* kids = v.getProperty("children", juce::var()).getArray();
      expect(kids != nullptr && kids->size() == 2, "both children captured");
      const auto k0 = (*kids)[0];
      const auto k1 = (*kids)[1];
      expectEquals(k0.getProperty("name", "").toString(),
                   juce::String("Kick"), "child name kept");
      expectEquals((int)k1.getProperty("inputChannel", -9), 2,
                   "input assignment kept");
      expectEquals((int)k1.getProperty("inputChannelR", -9), 3,
                   "stereo pair kept");
      expect(!k0.hasProperty("duration") && !k0.hasProperty("origin"),
             "no performance facts in a template");
      expectEquals(track_templates::countClips(v), 2, "leaf count metadata");
    }

    beginTest("build: fresh, empty, armable copies - new uuids");
    {
      StackNode src("Pair");
      auto c = std::make_unique<ClipNode>("Gtr", 44100.0);
      c->setInputChannel(3);
      const juce::String src_uuid = c->getUuid();
      src.addChild(std::move(c));

      const juce::var v = track_templates::capture(src);
      auto built = track_templates::build(v, 48000.0);
      auto* stack = dynamic_cast<StackNode*>(built.get());
      expect(stack != nullptr, "stack rebuilt");
      expectEquals(stack->getNumChildren(), 1, "child rebuilt");
      auto* clip = dynamic_cast<ClipNode*>(stack->getChild(0));
      expect(clip != nullptr, "clip rebuilt");
      expectEquals(clip->getName(), juce::String("Gtr"), "name stamped");
      expectEquals(clip->getInputChannel(), 3, "input stamped");
      expect(clip->getUuid() != src_uuid,
             "a template stamps COPIES - never aliases");
      expectEquals(clip->getIntrinsicDuration(), (int64_t)0,
                   "empty => armable (Q7: arm targets emptiness)");
    }

    beginTest("a template's sequence builds in part: a step with no length "
              "and a successor naming no listed step are left out, and a "
              "gate row for a child the group does not have");
    {
      const int64_t q = 1000;
      const juce::var tpl = juce::JSON::parse(
          R"({"type": "stack", "name": "Song",
              "children": [{"type": "clip", "name": "Kick"}],
              "sequence": {"bypassed": true, "steps": [
                  {"name": "a", "lenQ": {"num": 1, "den": 1},
                   "next": [{"to": 1}, {"to": 5}]},
                  {"name": "b", "lenQ": 2.0},
                  {"name": "nothing", "lenQ": {"num": 0, "den": 1}}],
                "gates": [{"child": 0, "bits": [1, 0, 1]},
                          {"child": 4, "bits": [1]}]}})");
      auto built = track_templates::build(tpl, 48000.0, q);
      auto* stack = dynamic_cast<StackNode*>(built.get());
      const Sequence* seq = stack != nullptr ? stack->sequencePtr() : nullptr;
      expect(seq != nullptr, "the sequence built");
      if (seq != nullptr) {
        expectEquals(seq->numSteps(), 2, "the step with no length is left out");
        expectEquals(seq->steps[0].len, q);
        expectEquals(seq->steps[1].len, 2 * q, "a bare Q count still reads");
        expectEquals((int)seq->steps[0].next.size(), 1,
                     "the successor naming no listed step is left out");
        expectEquals((int)seq->gates.size(), 1, "one row: the child it has");
        expectEquals((int)seq->maskFor(stack->getChild(0)->getUuid()).words[0], 0b101,
                     "keyed onto the built child's uuid");
        expect(stack->isSequenceBypassed(), "bypassed, as the template says");
      }
    }

    // A template's step lengths are the session's EXACT rational ({num,
    // den}); a bare Q count, the other shape a file may hold, builds too.
    beginTest("sequence lengths capture as exact QTime; a legacy double Q "
              "count still builds");
    {
      const int64_t q_src = 44100, q_dst = 48000;
      StackNode src("Song");
      src.addChild(std::make_unique<ClipNode>("A", 44100.0));
      {
        auto* seq = new Sequence();
        Sequence::Step st;
        st.len = (3 * q_src) / 2;       // 1.5Q
        st.fade_in = q_src / 4;         // 0.25Q
        st.name = "verse";
        seq->steps.push_back(st);
        seq->finalize();
        delete src.exchangeSequence(seq);
      }
      const juce::var v = track_templates::capture(src, q_src);
      const juce::var step0 = (*v.getProperty("sequence", juce::var())
                                    .getProperty("steps", juce::var())
                                    .getArray())[0];
      const juce::var lenQ = step0.getProperty("lenQ", juce::var());
      expect(lenQ.isObject(), "lenQ is a QTime object");
      expectEquals((int)(double)lenQ.getProperty("num", 0.0), 3, "3/2 Q: num");
      expectEquals((int)(double)lenQ.getProperty("den", 0.0), 2, "3/2 Q: den");

      // Materialized against a DIFFERENT island's Q: exact.
      auto built = track_templates::build(v, 48000.0, q_dst);
      auto* stack = dynamic_cast<StackNode*>(built.get());
      expect(stack != nullptr && stack->sequencePtr() != nullptr,
             "sequence rebuilt");
      if (stack != nullptr && stack->sequencePtr() != nullptr) {
        expectEquals(stack->sequencePtr()->steps[0].len, (3 * q_dst) / 2,
                     "1.5Q lands exactly on the destination Q");
        expectEquals(stack->sequencePtr()->steps[0].fade_in, q_dst / 4,
                     "0.25Q fade lands exactly");
      }

      // The legacy shape: a bare double Q count.
      auto* lo = new juce::DynamicObject();
      lo->setProperty("type", "stack");
      lo->setProperty("name", "Old");
      lo->setProperty("children", juce::Array<juce::var>());
      auto* lso = new juce::DynamicObject();
      juce::Array<juce::var> lsteps;
      auto* lst = new juce::DynamicObject();
      lst->setProperty("name", "v");
      lst->setProperty("lenQ", 1.5);
      lst->setProperty("fadeInQ", 0.25);
      lsteps.add(juce::var(lst));
      lso->setProperty("steps", lsteps);
      lo->setProperty("sequence", juce::var(lso));
      auto old = track_templates::build(juce::var(lo), 48000.0, q_dst);
      auto* old_stack = dynamic_cast<StackNode*>(old.get());
      expect(old_stack != nullptr && old_stack->sequencePtr() != nullptr,
             "legacy sequence rebuilt");
      if (old_stack != nullptr && old_stack->sequencePtr() != nullptr) {
        expectEquals(old_stack->sequencePtr()->steps[0].len, (3 * q_dst) / 2,
                     "legacy 1.5 builds as before");
        expectEquals(old_stack->sequencePtr()->steps[0].fade_in, q_dst / 4,
                     "legacy 0.25 fade builds as before");
      }
    }

    beginTest("insertTrackTemplate: ONE undoable edit for a whole group");
    {
      AudioEngine engine;
      engine.createNode("clip");  // pre-existing track
      expectEquals(topCount(engine), 1, "one track before");

      // A 3-mic group template, inserted at top level.
      auto* g = new juce::DynamicObject();
      g->setProperty("type", "stack");
      g->setProperty("name", "Kit");
      juce::Array<juce::var> kids;
      for (int i = 0; i < 3; ++i) {
        auto* k = new juce::DynamicObject();
        k->setProperty("type", "clip");
        k->setProperty("name", "Mic " + juce::String(i + 1));
        k->setProperty("inputChannel", i);
        kids.add(juce::var(k));
      }
      g->setProperty("children", kids);

      expect(engine.insertTrackTemplate(juce::var(g), ""), "insert ok");
      expectEquals(topCount(engine), 2, "group landed");
      const auto kit = topNode(engine, 1);
      expectEquals(kit.getProperty("name", "").toString(),
                   juce::String("Kit"), "group named");
      auto* kitKids = kit.getProperty("nodes", juce::var()).getArray();
      expect(kitKids != nullptr && kitKids->size() == 3, "3 mics inside");
      expectEquals((int)(*kitKids)[2].getProperty("inputChannel", -9), 2,
                   "inputs routed");

      engine.undo();
      expectEquals(topCount(engine), 1, "ONE undo removes the whole group");
      engine.redo();
      expectEquals(topCount(engine), 2, "ONE redo restores it whole");
      const juce::var redoneKit = topNode(engine, 1);  // keep the var alive
      auto* redone = redoneKit.getProperty("nodes", juce::var()).getArray();
      expect(redone != nullptr && redone->size() == 3,
             "children survive the round-trip");
    }

    beginTest("library round-trip: save from selection -> list -> create");
    {
      auto tempBase =
          juce::File::getSpecialLocation(juce::File::tempDirectory)
              .getChildFile("celestrian_ttpl_test");
      tempBase.deleteRecursively();

      AudioEngine engine;
      ProjectManager pm(engine);
      pm.setRootForTest(tempBase);

      // Build "the rig" live: a clip with an input, saved by uuid.
      engine.createNode("clip");
      const auto first = topNode(engine, 0);
      const juce::String uuid = first.getProperty("id", "").toString();
      engine.renameNode(uuid, "Guitar");
      engine.setNodeInput(uuid, 2);

      expect(pm.saveTrackTemplate("Guitar", uuid), "save from selection");
      expect(!pm.saveTrackTemplate("   ", uuid), "blank name refused");
      expect(!pm.saveTrackTemplate("Nope", "no-such-uuid"),
             "unknown node refused");

      auto list = pm.listTrackTemplates();
      expectEquals((int)list.size(), 1, "one template listed");
      expectEquals(list[0].name, juce::String("Guitar"), "by name");
      expectEquals(list[0].kind, juce::String("clip"), "kind metadata");
      expectEquals(list[0].tracks, 1, "leaf count metadata");

      // Junk in the library dir must never break the listing.
      pm.trackTemplatesRoot()
          .getChildFile("garbage.json")
          .replaceWithText("not json {");
      expectEquals((int)pm.listTrackTemplates().size(), 1,
                   "junk file skipped, never fatal");

      expect(pm.createFromTrackTemplate("Guitar", ""), "create from library");
      expect(!pm.createFromTrackTemplate("Missing", ""),
             "unknown template refused");
      expectEquals(topCount(engine), 2, "the stamped track landed");
      const auto stamped = topNode(engine, 1);
      expectEquals(stamped.getProperty("name", "").toString(),
                   juce::String("Guitar"), "named on arrival");
      expectEquals((int)stamped.getProperty("inputChannel", -9), 2,
                   "routed on arrival");
      expect(stamped.getProperty("id", "").toString() != uuid,
             "fresh uuid - the original is untouched");

      // Re-save over the same name: the expected rig-update gesture.
      engine.setNodeInput(uuid, 5);
      expect(pm.saveTrackTemplate("Guitar", uuid), "overwrite by name");
      expectEquals((int)pm.listTrackTemplates().size(), 1, "still one entry");
      expect(pm.createFromTrackTemplate("Guitar", ""), "create updated");
      expectEquals((int)topNode(engine, 2).getProperty("inputChannel", -9), 5,
                   "the updated input stamps");

      tempBase.deleteRecursively();
    }
  }
};

static TrackTemplateTests trackTemplateTests;

}  // namespace celestrian
