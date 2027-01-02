/**
 * The project model (docs/projects.md): dated-folder birth at the first
 * committed take (never mid-take), serial naming, rename-without-move,
 * the mirror, templates as performance-stripped projects that load on
 * request only, and the recents listing. Every case builds its own
 * folder.
 */

#include <juce_core/juce_core.h>

#include <memory>

#include "../src/audio_engine.h"
#include "../src/dsp/vst3_slot.h"
#include "../src/project_manager.h"
#include "../src/session_io.h"
#include "stub_plugin_instance.h"
#include "test_utils.h"

namespace celestrian {

using test_utils::driveEngine;
using test_utils::freshTempDir;
using test_utils::isClipCommitted;
using test_utils::nodesOf;
using test_utils::recordSilentTake;

namespace {

/** One running app: an engine (on the heap: it is ~130 KB) and its
 * project manager, rooted at `base`. */
struct App {
  explicit App(const juce::File& base) { pm.setRootForTest(base); }

  const std::unique_ptr<AudioEngine> engine_owner =
      std::make_unique<AudioEngine>();
  AudioEngine& engine = *engine_owner;
  ProjectManager pm{engine};
};

/** The names of the top-level nodes on stage. */
juce::StringArray topLevelNames(AudioEngine& engine) {
  juce::StringArray names;
  const juce::var state = engine.getGraphState();
  if (auto* nodes = nodesOf(state))
    for (const auto& node : *nodes)
      names.add(node.getProperty("name", "").toString());
  return names;
}

}  // namespace

class ProjectManagerTests : public juce::UnitTest {
 public:
  ProjectManagerTests() : juce::UnitTest("Project model (docs/projects.md)") {}

  void runTest() override {
    const int Q = 44100;  // engine default rate: a 1 s seed take
    const auto date = juce::Time::getCurrentTime().formatted("%Y%m%d");

    beginTest("birth at the first committed take, never mid-take; dated "
              "serial id; mirror on disk");
    {
      App app(freshTempDir("pm_birth"));
      app.pm.tick();
      expect(!app.pm.born(), "no takes yet: unborn (nothing on disk)");

      app.engine.createNode("clip");
      const juce::String clip_id = test_utils::firstNodeId(app.engine);
      app.engine.startRecordingInNode(clip_id);
      driveEngine(app.engine, 100);
      driveEngine(app.engine, Q / 2);
      expect(app.engine.hasActiveTake(), "take is in flight");

      // Transient capture state is never saved: every tick mid-take is
      // a no-op, even though content is being captured.
      app.pm.tick();
      app.pm.tick();
      app.pm.tick();
      expect(!app.pm.born(), "mid-take ticks never birth the project");

      app.engine.stopRecordingInNode(clip_id);
      for (int i = 0; i < 400 && !isClipCommitted(app.engine, clip_id); ++i)
        driveEngine(app.engine, 512);
      expect(isClipCommitted(app.engine, clip_id), "take committed");
      app.pm.tick();
      expect(app.pm.born(), "first committed take births the project");
      expectEquals(app.pm.id(), date + "-01", "dated serial, starting -01");
      expect(app.pm.folder().getChildFile("session.json").existsAsFile(),
             "session.json mirrored");
      expect(app.pm.folder().getChildFile("audio").getNumberOfChildFiles(
                 juce::File::findFiles, "*.wav") == 1,
             "the take's wav is on disk");
      expectEquals(app.pm.displayName(), app.pm.id(),
                   "display name defaults to id");
    }

    beginTest("rename edits the name, never the folder; reload recovers it");
    {
      const auto base = freshTempDir("pm_rename");
      App app(base);
      recordSilentTake(app.engine, Q);
      app.pm.tick();
      const auto folder = app.pm.folder();
      app.pm.rename("sick jam");
      expectEquals(app.pm.displayName(), juce::String("sick jam"));
      expect(app.pm.folder() == folder, "folder untouched by rename");

      App reopened(base);
      expect(reopened.pm.openProject(folder), "opens by folder");
      expectEquals(reopened.pm.displayName(), juce::String("sick jam"),
                   "name recovered from session.json, not the folder");
    }

    beginTest("template = project with no performances (pre-Q by "
              "construction); it loads on explicit request only");
    {
      const auto base = freshTempDir("pm_template");
      App app(base);
      app.engine.renameNode(recordSilentTake(app.engine, Q), "Kick");
      app.pm.tick();
      expect(app.pm.saveAsTemplate("My Rig"), "template saved");

      const auto tdir = app.pm.templatesRoot().getChildFile("My Rig");
      auto loaded = session_io::load(tdir, 44100.0);
      expect(loaded.ok, "template loads as a bundle");
      expectEquals(loaded.q_samples, (int64_t)0, "pre-Q by construction");
      expectEquals((int)loaded.children.size(), 1, "structure kept");
      expectEquals(loaded.children[0]->getName(), juce::String("Kick"),
                   "names kept");
      expectEquals(loaded.children[0]->getIntrinsicDuration(), (int64_t)0,
                   "performances stripped");
      expect(!tdir.getChildFile("audio").getNumberOfChildFiles(
                 juce::File::findFiles, "*.wav"),
             "no audio in a template");

      // A fresh boot has nothing on stage, whatever templates exist
      // (Q17). Asked, the template arrives: unborn until its own seed
      // take.
      App fresh(base);
      expect(topLevelNames(fresh.engine).isEmpty(), "boot stage is empty");
      expect(fresh.pm.newFromTemplate("My Rig"), "loads on request");
      expect(!fresh.pm.born(), "unborn - the seed take will date it");
      expectEquals(fresh.engine.islandCommittedClipCount(), 0, "no takes");
      expect(topLevelNames(fresh.engine) == juce::StringArray({"Kick"}),
             "the rig's named tracks arrive on request");
    }

    beginTest(
        "takes recorded at another rate than the device's are refused, "
        "with a reason; the recorded rate is never rewritten");
    {
      const juce::File dir = freshTempDir("pm_rate");
      test_utils::FakeDevice dev48("D48", 48000.0);
      test_utils::FakeDevice dev44("D44", 44100.0);
      auto owner = std::make_unique<AudioEngine>();
      AudioEngine& engine = *owner;
      engine.setCalibrationFile(dir.getChildFile("calibration.json"));
      ProjectManager pm(engine);
      pm.setRootForTest(dir);
      const auto rateOnDisk = [](const juce::File& folder) {
        const auto json = juce::JSON::parse(
            folder.getChildFile("session.json").loadFileAsString());
        return (double)json.getProperty("sampleRate", 0.0);
      };

      // An empty track made at one rate and recorded at another is
      // recorded at the second.
      engine.audioDeviceAboutToStart(&dev44);
      const juce::String clip = test_utils::addNode(engine, "clip");
      engine.audioDeviceAboutToStart(&dev48);
      engine.startRecordingInNode(clip);
      driveEngine(engine, 8192);
      engine.stopRecordingInNode(clip);
      driveEngine(engine, 1024);
      expect(isClipCommitted(engine, clip), "recorded");
      pm.flush();
      const juce::File at48 = pm.folder();
      expectEquals(rateOnDisk(at48), 48000.0, "the take's rate is on disk");

      // The device moves under the open project: the mirror writes on,
      // and the rate stays the take's.
      engine.audioDeviceAboutToStart(&dev44);
      engine.renameNode(clip, "renamed");
      expect(pm.saveNow(), "mirrored");
      expectEquals(rateOnDisk(at48), 48000.0, "still the take's rate");
      expect(pm.saveAsTemplate("Rig"), "a template of it");

      pm.closeProject();
      const juce::var before = test_utils::graphFacts(engine);
      expect(!pm.openProject(at48), "refused at 44.1 kHz");
      expect(pm.openRefusal().contains("48 kHz") &&
                 pm.openRefusal().contains("44.1 kHz"),
             "it says both rates: " + pm.openRefusal());
      expectEquals(
          test_utils::firstDifference(before, test_utils::graphFacts(engine)),
          juce::String(), "the session on stage is untouched");
      expectEquals(rateOnDisk(at48), 48000.0, "and so is the folder");
      // The next refusal has its own reason: a take under way, here.
      const juce::String live = test_utils::addNode(engine, "clip");
      engine.startRecordingInNode(live);
      expect(!engine.loadSession(at48.getFullPathName()),
             "refused under a take");
      expect(engine.loadRefusal().isEmpty(), "the rate is not why");
      engine.stopRecordingInNode(live);
      expect(!pm.openProject(dir.getChildFile("nowhere")), "no such project");
      expect(pm.openRefusal().isEmpty(), "gives no reason of this kind");

      const auto templates = pm.listTemplates();
      expect(templates.size() == 1 && pm.newFromTemplate(templates[0].id),
             "a template holds nothing at a rate: it opens");
      engine.audioDeviceAboutToStart(&dev48);
      expect(pm.openProject(at48), "at 48 kHz the project opens");
      expect(pm.openRefusal().isEmpty(), "with nothing to say");
    }

    beginTest("recents list, newest first, by display name");
    {
      // Two projects born in one folder, the older one renamed.
      const auto base = freshTempDir("pm_recents");
      App older(base);
      expect(older.pm.saveNow(), "the first project is born");
      older.pm.rename("sick jam");
      App newer(base);
      expect(newer.pm.saveNow(), "the second project is born");
      expectEquals(newer.pm.id(), date + "-02",
                   "a second project the same day takes the next serial");

      const auto recents = newer.pm.listRecents(10);
      expectEquals((int)recents.size(), 2, "both projects are listed");
      expect(recents.size() == 2 && recents[0].id > recents[1].id,
             "newest (highest serial) first");
      bool found_named = false;
      for (const auto& recent : recents)
        found_named |= recent.name == "sick jam";
      expect(found_named, "display names surface in the listing");
    }

    beginTest("closing a project puts its session on disk and leaves the "
              "manager unborn; what is saved next is a project of its own");
    {
      const auto base = freshTempDir("pm_close");
      App app(base);
      const juce::String clip = recordSilentTake(app.engine, Q);
      app.pm.tick();
      const auto folder = app.pm.folder();
      app.pm.rename("sick jam");
      // An edit the heartbeat has not mirrored yet.
      app.engine.renameNode(clip, "Kick");

      app.pm.closeProject();
      expect(!app.pm.born(), "unborn");
      expectEquals(app.pm.id(), juce::String(), "no id");
      expectEquals(app.pm.displayName(), juce::String(), "no name");
      expect(topLevelNames(app.engine) == juce::StringArray({"Kick"}),
             "the session on stage is untouched");

      // The folder holds the session as it stood at the close...
      App reopened(base);
      expect(reopened.pm.openProject(folder), "the closed project opens");
      expectEquals(reopened.pm.displayName(), juce::String("sick jam"),
                   "under its name");
      expect(topLevelNames(reopened.engine) == juce::StringArray({"Kick"}),
             "with the edit made just before the close");

      // ...and nothing written afterwards reaches it: the session still
      // on stage is born again, as a project of its own.
      app.engine.renameNode(clip, "Snare");
      app.pm.tick();
      expect(app.pm.born() && app.pm.folder() != folder,
             "the next mirror births another project");
      expectEquals(app.pm.id(), date + "-02", "under the next serial");
      App again(base);
      expect(again.pm.openProject(folder), "the closed project opens again");
      expect(topLevelNames(again.engine) == juce::StringArray({"Kick"}),
             "as it was closed");

      // An unborn session with nothing recorded closes to nothing.
      App empty(freshTempDir("pm_close_empty"));
      empty.pm.closeProject();
      expect(!empty.pm.born(), "still unborn");
      expectEquals((int)empty.pm.listRecents(10).size(), 0,
                   "and nothing was written");
    }

    beginTest(
        "idle heartbeat skips redundant mirrors and VST3 getStateInformation; "
        "plugin and mixer changes re-arm it");
    {
      App app(freshTempDir("pm_dirty_tick"));
      const juce::String clip = recordSilentTake(app.engine, Q);
      auto stub_owned = std::make_unique<test_utils::StubPluginInstance>(0.5f);
      auto* stub = stub_owned.get();
      auto slot = std::make_shared<dsp::Vst3Slot>(
          std::move(stub_owned), "stub-uid", "Stub Gain", "/stub.vst3");
      expect(app.engine.addPluginSlotToChain(clip, slot, -1), "plugin added");

      // First tick births and mirrors (1 getStateInformation call).
      app.pm.tick();
      expect(app.pm.born(), "project born");
      expectEquals(stub->state_saves, 1, "initial mirror snapshots plugin");

      // Repeated idle ticks must not call getStateInformation again.
      app.pm.tick();
      app.pm.tick();
      app.pm.tick();
      expectEquals(stub->state_saves, 1,
                   "idle ticks skip getStateInformation on clean session");

      // A non-undoable mixer knob change dirties the session.
      app.engine.setNodeGain(clip, 0.75);
      app.pm.tick();
      expectEquals(stub->state_saves, 2, "mixer edit triggers next mirror");
      app.pm.tick();
      expectEquals(stub->state_saves, 2, "clean again after mirror");

      // A plugin notifying the host of an internal change dirties the session.
      stub->gain = 0.25f;
      stub->updateHostDisplay();
      app.pm.tick();
      expectEquals(stub->state_saves, 3,
                   "plugin state notification triggers next mirror");
      app.pm.tick();
      expectEquals(stub->state_saves, 3, "clean again after plugin mirror");

      // Explicit saveNow() always snapshots fresh state.
      expect(app.pm.saveNow(), "saveNow succeeds");
      expectEquals(stub->state_saves, 4, "saveNow always mirrors fresh state");
    }

    beginTest(
        "mid-take save/export/close guards prevent racing live capture state");
    {
      App app(freshTempDir("pm_midtake_guards"));
      const juce::String clip = recordSilentTake(app.engine, Q);
      app.pm.tick();
      expect(app.pm.born(), "project born");
      const auto folder = app.pm.folder();

      // Start a retake on the committed clip so hasActiveTake() is true.
      expect(app.engine.newTake(clip), "retake armed");
      driveEngine(app.engine, 512);
      expect(app.engine.hasActiveTake(), "retake is live");

      expect(!app.pm.saveNow(), "saveNow refused mid-take");
      expect(!app.pm.saveAsTemplate("MidTakeTpl"),
             "saveAsTemplate refused mid-take");
      expect(app.pm.duplicateProject() == juce::File(),
             "duplicateProject refused mid-take");
      expect(!app.engine.saveSession(
                 freshTempDir("pm_midtake_direct").getFullPathName()),
             "AudioEngine::saveSession refused mid-take");

      // closeProject must not drop identity unsaved mid-take.
      app.pm.closeProject();
      expect(app.pm.born() && app.pm.folder() == folder,
             "closeProject keeps project attached mid-take");

      // rename updates displayName in memory and defers mirroring until idle.
      app.pm.rename("Renamed Mid-Take");
      expectEquals(app.pm.displayName(), juce::String("Renamed Mid-Take"),
                   "rename updates in-memory name mid-take");
      expectEquals(session_io::readBundleInfo(folder).name, app.pm.id(),
                   "rename did not write session.json mid-take");

      // Cancel the retake; next tick mirrors the deferred rename safely.
      app.engine.stopRecordingInNode(clip);
      for (int i = 0; i < 400 && app.engine.hasActiveTake(); ++i)
        driveEngine(app.engine, 512);
      expect(!app.engine.hasActiveTake(), "retake ended");
      app.pm.tick();
      expectEquals(session_io::readBundleInfo(folder).name,
                   juce::String("Renamed Mid-Take"),
                   "deferred rename mirrored once take ended");
    }

    beginTest(
        "writeTextAtomically writes cleanly and preserves target on fail");
    {
      const auto dir = freshTempDir("pm_atomic_write");
      const auto target = dir.getChildFile("session.json");
      expect(session_io::writeTextAtomically(target, "{\"ok\":1}"),
             "initial atomic write succeeds");
      expectEquals(target.loadFileAsString(), juce::String("{\"ok\":1}"),
                   "content matches");
      expect(session_io::writeTextAtomically(target, "{\"ok\":2}"),
             "atomic overwrite succeeds");
      expectEquals(target.loadFileAsString(), juce::String("{\"ok\":2}"),
                   "overwritten content matches");
      // Target is a directory: atomic write must fail cleanly (no crash).
      const auto subdir = dir.getChildFile("not_a_file");
      subdir.createDirectory();
      expect(!session_io::writeTextAtomically(subdir, "bad"),
             "atomic write fails when target cannot be overwritten");
      expect(subdir.isDirectory(), "existing directory untouched");
    }
  }
};

static ProjectManagerTests projectManagerTests;

}  // namespace celestrian
