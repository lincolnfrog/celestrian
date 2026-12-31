#include "bridge_dispatch.h"

#include <cmath>
#include <vector>

#include "dsp/synth_slot.h"
#include "dsp/vst3_slot.h"
#include "master_report.h"
#include "timing.h"

namespace celestrian::bridge {

namespace {
/** [{id, name, path}] — a project or a template each. */
juce::var projectInfosVar(const std::vector<ProjectManager::Info>& infos) {
  juce::Array<juce::var> arr;
  for (const auto& i : infos) {
    auto* o = new juce::DynamicObject();
    o->setProperty("id", i.id);
    o->setProperty("name", i.name);
    o->setProperty("path", i.path);
    arr.add(juce::var(o));
  }
  return juce::var(arr);
}

/** [{name, kind, tracks}] — the track-template library. */
juce::var trackTemplatesVar(
    const std::vector<ProjectManager::TrackTemplateInfo>& infos) {
  juce::Array<juce::var> arr;
  for (const auto& i : infos) {
    auto* o = new juce::DynamicObject();
    o->setProperty("name", i.name);
    o->setProperty("kind", i.kind);      // 'clip' | 'group'
    o->setProperty("tracks", i.tracks);  // "Drums · 5 tracks"
    arr.add(juce::var(o));
  }
  return juce::var(arr);
}

/** setSynthRecipe's answer: {ok, error, warnings}. A recipe that does not
 * compile changes nothing. */
juce::var setSynthRecipe(AudioEngine& engine, const juce::String& uuid,
                         const juce::String& slot, const juce::var& recipe) {
  auto read = recipe.isString() ? dsp::synth::compileRecipe(recipe.toString())
                                : dsp::synth::compileRecipe(recipe);
  if (read.ok && !engine.editSynth(uuid, slot, [&read](dsp::SynthSlot& s) {
        s.loadBank(std::move(read.bank));
        return true;
      })) {
    read.ok = false;
    read.error = "there is no synth here";
  }
  juce::Array<juce::var> warnings;
  for (const auto& w : read.warnings) warnings.add(w);
  auto* o = new juce::DynamicObject();
  o->setProperty("ok", read.ok);
  o->setProperty("error", read.error);
  o->setProperty("warnings", warnings);
  return juce::var(o);
}

/** A registered plugin, instantiated, becomes the engine's undoable
 * AddSlot edit (docs/vst3.md §4); index < 0 appends. Answers once the
 * outcome is known: true when the slot is in the node's chain; false —
 * nothing changed — for a plugin the registry does not hold (at once),
 * one that could not be loaded, and a node deleted before the instance
 * arrived. */
void addPluginToChain(Services s, const juce::String& node_uuid,
                      const juce::String& plugin_uid, int index,
                      Answer answer) {
  AudioEngine* engine = &s.engine;
  std::weak_ptr<bool> engine_alive = s.engine.lifetimeToken();
  std::optional<std::weak_ptr<bool>> host_alive = s.host_alive;
  const bool known = s.plugins.instantiateAsync(
      plugin_uid, s.engine.currentSampleRateOrFallback(),
      [engine, engine_alive, host_alive, node_uuid, index, answer](
          std::unique_ptr<juce::AudioPluginInstance> instance,
          const juce::PluginDescription& description) {
        if (engine_alive.expired() ||
            (host_alive.has_value() && host_alive->expired())) {
          return;
        }
        if (instance == nullptr) {
          answer(false);
          return;
        }
        answer(engine->addPluginSlotToChain(
            node_uuid,
            std::make_shared<dsp::Vst3Slot>(
                std::move(instance), description.createIdentifierString(),
                description.name, description.fileOrIdentifier,
                description.isInstrument, description.pluginFormatName),
            index));
      });
  if (!known) {
    juce::Logger::writeToLog("addPluginToChain: unknown plugin uid " +
                             plugin_uid);
    answer(false);
  }
}
}  // namespace

void logCall(const char* name) {
#if JUCE_DEBUG
  const juce::String n(name);
  if (n == "getGraphState" || n == "getProjectInfo") return;
  juce::Logger::writeToLog("bridge: " + n);
#else
  juce::ignoreUnused(name);
#endif
}

void revivePlaceholders(Services s) {
  // Discovery first (the visit must not see a chain change under it),
  // then the instantiations.
  struct Placeholder {
    juce::String node_uuid, slot_uuid, plugin_uid;
  };
  std::vector<Placeholder> placeholders;
  s.engine.forEachVst3Placeholder(
      [&placeholders](const juce::String& node_uuid,
                      const juce::String& slot_uuid,
                      const juce::String& plugin_uid) {
        placeholders.push_back({node_uuid, slot_uuid, plugin_uid});
      });
  AudioEngine* engine = &s.engine;
  std::weak_ptr<bool> engine_alive = s.engine.lifetimeToken();
  for (const auto& p : placeholders) {
    s.plugins.instantiateAsync(
        p.plugin_uid, s.engine.currentSampleRateOrFallback(),
        [engine, engine_alive, p](
            std::unique_ptr<juce::AudioPluginInstance> instance,
            const juce::PluginDescription&) {
          if (engine_alive.expired()) return;
          engine->reviveVst3Slot(p.node_uuid, p.slot_uuid,
                                 std::move(instance));
        });
  }
}

juce::var findNodeVar(const juce::var& tree, const juce::String& uuid) {
  if (tree.getProperty("id", "").toString() == uuid) return tree;
  if (auto* children = tree.getProperty("nodes", juce::var()).getArray()) {
    for (const auto& child : *children) {
      const juce::var hit = findNodeVar(child, uuid);
      if (!hit.isVoid()) return hit;
    }
  }
  return {};
}

juce::String mimeFor(const juce::File& file) {
  struct Type {
    const char* extension;
    const char* mime;
  };
  // WKWebView will not render an <img> SVG served as text/plain.
  static constexpr Type kTypes[] = {
      // Text types name their charset: WebKitGTK decodes a custom-scheme
      // response without one as Latin-1, so every emoji and dash in the UI
      // arrives as mojibake on Linux.
      {".html", "text/html; charset=utf-8"},
      {".css", "text/css; charset=utf-8"},
      {".js", "application/javascript; charset=utf-8"},
      {".mjs", "application/javascript; charset=utf-8"},
      {".json", "application/json; charset=utf-8"},
      {".png", "image/png"},
      {".svg", "image/svg+xml; charset=utf-8"},
      {".ico", "image/x-icon"},
      {".wav", "audio/wav"},
      {".woff2", "font/woff2"},
      {".woff", "font/woff"},
  };
  const juce::String extension = file.getFileExtension().toLowerCase();
  for (const auto& type : kTypes)
    if (extension == type.extension) return type.mime;
  return "text/plain";
}

namespace {
/** Argument `i` as a non-negative whole number: 0 when absent, not a number,
 * or out of range. */
int intArg(const juce::Array<juce::var>& args, int i) {
  if (i >= args.size()) return 0;
  const juce::var& v = args[i];
  if (!(v.isInt() || v.isInt64() || v.isDouble())) return 0;
  const double d = (double)v;
  if (!std::isfinite(d) || d < 0 || d > 1e6) return 0;
  return (int)std::llround(d);
}
/** Argument `i` as a candidate index: 0 when omitted, -1 when invalid or
 * negative (so callers can refuse out-of-range indices). */
int indexArg(const juce::Array<juce::var>& args, int i) {
  if (i >= args.size() || args[i].isVoid() || args[i].isUndefined()) return 0;
  const juce::var& v = args[i];
  if (!(v.isInt() || v.isInt64() || v.isDouble())) return -1;
  const double d = (double)v;
  if (!std::isfinite(d) || d < -1e6 || d > 1e6) return -1;
  return (int)std::llround(d);
}
}  // namespace

std::vector<Method> engineMethods(Services s) {
  AudioEngine& engine = s.engine;
  ProjectManager& projects = s.projects;
  PluginHostService& plugins = s.plugins;
  auto* e = &engine;
  auto* p = &projects;
  auto* h = &plugins;
  return {
      valueMethod("ping", 0, [](const auto&) { return "pong"; }),
      // Transport
      boolMethod("togglePlayback", 0,
                 [e](const auto&) { return e->togglePlayback(); }),
      // Ruler scrub: a phase ADVANCE in samples (the view computes it
      // against the frame zero it seated, docs/frame.md), optionally
      // with the transport reading it was computed against. Answers
      // {advance, clock} — what was applied, and when — so the view
      // keeps its frame facts exact between polls; false when refused
      // (a take is live or armed).
      valueMethod(
          "seekTransport", 1,
          [e](const auto& args) -> juce::var {
            AudioEngine::SeekResult applied;
            const auto advance = samplesOf(args[0]);
            if (!advance.has_value()) return juce::var(false);
            if (!e->seekTransport((double)*advance, optSamples(args, 1),
                                  &applied)) {
              return juce::var(false);
            }
            auto* o = new juce::DynamicObject();
            o->setProperty("advance", (double)applied.advance);
            o->setProperty("clock", (double)applied.clock);
            return juce::var(o);
          },
          juce::var(false)),
      // Recording
      boolMethod("startRecordingInNode", 1,
                 [e](const auto& args) {
                   return e->startRecordingInNode(args[0].toString());
                 }),
      // (uuid, free?): free = the ⌥-stop, the plain whole-Q boundary.
      boolMethod("stopRecordingInNode", 1,
                 [e](const auto& args) {
                   const bool free = args.size() > 1 && (bool)args[1];
                   return e->stopRecordingInNode(args[0].toString(), free);
                 }),
      // State
      valueMethod("getGraphState", 0,
                  [e](const auto&) { return e->getGraphState(); }),
      valueMethod(
          "getWaveform", 2,
          [e](const auto& args) {
            return e->getWaveform(args[0].toString(), (int)args[1]);
          },
          juce::var(juce::Array<juce::var>())),
      // Takes and comping (docs/takes.md).
      boolMethod(
          "newTake", 1,
          [e](const auto& args) { return e->newTake(args[0].toString()); }),
      boolMethod("selectTake", 2,
                 [e](const auto& args) {
                   return e->selectTake(args[0].toString(), (int)args[1]);
                 }),
      boolMethod("deleteTake", 2,
                 [e](const auto& args) {
                   return e->deleteTake(args[0].toString(), (int)args[1]);
                 }),
      boolMethod("setComp", 2,
                 [e](const auto& args) {
                   // args[1] = [take index per Q cell]
                   std::vector<int> cells;
                   if (auto* arr = args[1].getArray()) {
                     for (const auto& c : *arr) cells.push_back((int)c);
                   }
                   return e->setComp(args[0].toString(), cells);
                 }),
      valueMethod(
          "getTakeWaveform", 3,
          [e](const auto& args) {
            return e->getTakeWaveform(args[0].toString(), (int)args[1], (int)args[2]);
          },
          juce::var(juce::Array<juce::var>())),
      boolMethod("dumpStateToFile", 1,
                 [](const auto& args) {
                   auto stateFile =
                       juce::File::getSpecialLocation(
                           juce::File::userApplicationDataDirectory)
                           .getChildFile("Celestrian")
                           .getChildFile("Logs")
                           .getChildFile("celestrian_state.json");
                   const bool written = session_io::writeTextAtomically(
                       stateFile, args[0].toString());
                   // Functional logging (kept in release): records where
                   // the state landed.
                   juce::Logger::writeToLog(
                       (written ? "State dumped to: " : "State NOT dumped to: ") +
                       stateFile.getFullPathName());
                   return written;
                 }),
      // Graph structure. The two verbs that make a node answer its uuid,
      // "" when refused.
      valueMethod(
          "createNode", 1,
          [e](const auto& args) {
            juce::String created;
            e->createNode(args[0].toString(), strArg(args, 1), &created);
            return created;
          },
          juce::var(juce::String())),
      boolMethod(
          "deleteNode", 1,
          [e](const auto& args) { return e->deleteNode(args[0].toString()); }),
      boolMethod("renameNode", 2,
                 [e](const auto& args) {
                   return e->renameNode(args[0].toString(), args[1].toString());
                 }),
      boolMethod("reorderNode", 3,
                 [e](const auto& args) {
                   return e->reorderNode(args[0].toString(), args[1].toString(),
                                         (int)args[2]);
                 }),
      valueMethod(
          "combineNodes", 2,
          [e](const auto& args) {
            return e->combineNodes(args[0].toString(), args[1].toString());
          },
          juce::var(juce::String())),
      // Undo / redo
      boolMethod("undo", 0, [e](const auto&) { return e->undo(); }),
      boolMethod("redo", 0, [e](const auto&) { return e->redo(); }),
      // A cancelled drag: (uuid) — the open gesture's step is applied
      // and dropped, and the redo branch it invalidated returns.
      boolMethod("cancelGesture", 1,
                 [e](const auto& args) {
                   return e->cancelGesture(args[0].toString());
                 }),
      // Sessions: the PATH forms. An empty path is the app shell's
      // native chooser (main_component.cc overrides both names); here
      // it is simply refused.
      boolMethod("saveSession", 0,
                 [e](const auto& args) {
                   const juce::String path = strArg(args, 0);
                   return path.isNotEmpty() && e->saveSession(path);
                 }),
      // A load goes through the ProjectManager: the opened bundle
      // becomes the CURRENT project. A raw engine load would leave the
      // mirror writing the loaded session into the previous folder.
      boolMethod("loadSession", 0,
                 [p](const auto& args) {
                   const juce::String path = strArg(args, 0);
                   return path.isNotEmpty() && p->openProject(juce::File(path));
                 }),
      // Bounce (Q19, docs/bounce.md): the direct verb takes a path and,
      // optionally, the render's start in absolute samples (the frame
      // zero the view seated, docs/frame.md); absent, the node's top.
      boolMethod("bounce", 2,
                 [e](const auto& args) {
                   return e->bounce(args[0].toString(), args[1].toString(),
                                    optSamples(args, 2));
                 }),
      // Import (docs/import.md): a path + the origin in absolute
      // samples (the view computes it from the frame zero it seated;
      // the engine snaps it to the Q grid, Q11).
      boolMethod("importAudio", 3,
                 [e](const auto& args) {
                   const auto origin = samplesOf(args[2]);
                   return origin.has_value() &&
                          e->importAudio(args[0].toString(), args[1].toString(),
                                         *origin);
                 }),
      // THE REPORT (docs/mastering.md §2): what the offline meter reads
      // of an audio file, with the three-tier verdict; false when the
      // file cannot be read. And the same of the last bounce, as
      // written; false before one.
      valueMethod(
          "getAudioReport", 1,
          [](const auto& args) {
            return celestrian::master_report::reportOfFile(
                juce::File(args[0].toString()));
          },
          juce::var(false)),
      valueMethod("getLastBounceReport", 0,
                  [e](const auto&) { return e->lastBounceReport(); }),
      // The Car check (mastering.md §2a): a listening mode on the
      // monitor path. A knob: nothing refuses it; only `true` turns it
      // on.
      voidMethod("setCarCheck", 1,
                 [e](const auto& args) {
                   e->setCarCheck(args[0].isBool() && (bool)args[0]);
                 }),
      // MIDI lane rendering (docs/vst3.md §8.5): notes on demand.
      valueMethod(
          "getMidiNotes", 1,
          [e](const auto& args) { return e->getMidiNotes(args[0].toString()); },
          juce::var(juce::Array<juce::var>())),
      // Projects (docs/projects.md)
      valueMethod("getProjectInfo", 0,
                  [p](const auto&) {
                    auto* o = new juce::DynamicObject();
                    o->setProperty("id", p->id());
                    o->setProperty("name", p->displayName());
                    o->setProperty("born", p->born());
                    // The library folders (the preferences panel): the
                    // projects root and the track-template library.
                    o->setProperty("projectsRoot",
                                   p->projectsRoot().getFullPathName());
                    o->setProperty("trackTemplatesRoot",
                                   p->trackTemplatesRoot().getFullPathName());
                    // Why the last open was refused, "" when it was not.
                    o->setProperty("openRefusal", p->openRefusal());
                    return juce::var(o);
                  }),
      boolMethod("setProjectsRoot", 1,
                 [p](const auto& args) {
                   return p->setBase(juce::File(args[0].toString()));
                 }),
      voidMethod("renameProject", 0,
                 [p](const auto& args) { p->rename(strArg(args, 0)); }),
      boolMethod("saveProjectNow", 0,
                 [p](const auto&) { return p->saveNow(); }),
      valueMethod(
          "listTemplates", 0,
          [p](const auto&) { return projectInfosVar(p->listTemplates()); }),
      valueMethod(
          "listRecentProjects", 0,
          [p](const auto&) { return projectInfosVar(p->listRecents(10)); }),
      boolMethod("newProjectFromTemplate", 0,
                 [p](const auto& args) {
                   return p->newFromTemplate(strArg(args, 0));
                 }),
      boolMethod("openProjectPath", 0,
                 [p](const auto& args) {
                   return p->openProject(juce::File(strArg(args, 0)));
                 }),
      boolMethod(
          "saveAsTemplate", 0,
          [p](const auto& args) { return p->saveAsTemplate(strArg(args, 0)); }),
      valueMethod("duplicateProject", 0,
                  [p](const auto&) {
                    const auto dest = p->duplicateProject();
                    return dest == juce::File() ? juce::String("") : dest.getFileName();
                  }),
      valueMethod("listTrackTemplates", 0,
                  [p](const auto&) {
                    return trackTemplatesVar(p->listTrackTemplates());
                  }),
      boolMethod("saveTrackTemplate", 2,
                 [p](const auto& args) {
                   // (uuid, name) — Q17 save-from-selection
                   return p->saveTrackTemplate(args[1].toString(),
                                               args[0].toString());
                 }),
      boolMethod("createFromTrackTemplate", 1,
                 [p](const auto& args) {
                   return p->createFromTrackTemplate(args[0].toString(),
                                                     strArg(args, 1));
                 }),
      // Inputs and devices
      valueMethod("getInputList", 0,
                  [e](const auto&) { return e->getInputList(); }),
      boolMethod("setInputName", 2,
                 [e](const auto& args) {
                   return e->setInputName((int)args[0], strArg(args, 1));
                 }),
      valueMethod("getAudioDeviceState", 0,
                  [e](const auto&) { return e->getAudioDeviceState(); }),
      valueMethod("setAudioDevice", 0,
                  [e](const auto& args) {
                    // (type, device, sampleRate, bufferSize); trailing
                    // args are optional — 0 means "keep the device's
                    // preference".
                    const double sr = args.size() > 2 ? (double)args[2] : 0.0;
                    const int block = args.size() > 3 ? (int)args[3] : 0;
                    return e->setAudioDevice(strArg(args, 0), strArg(args, 1),
                                             sr, block);
                  }),
      boolMethod("setNodeInput", 2,
                 [e](const auto& args) {
                   return e->setNodeInput(args[0].toString(), (int)args[1]);
                 }),
      boolMethod("setNodeInputRight", 2,
                 [e](const auto& args) {
                   return e->setNodeInputRight(args[0].toString(), (int)args[1]);
                 }),
      voidMethod("setMidiArmed", 2,
                 [e](const auto& args) {
                   e->setMidiArmed(args[0].toString(), (bool)args[1]);
                 }),
      boolMethod("setMonitor", 2,
                 [e](const auto& args) {
                   return e->setMonitor(args[0].toString(), (bool)args[1]);
                 }),
      valueMethod("getMidiInputs", 0,
                  [e](const auto&) { return e->getMidiInputs(); }),
      // Mixer
      voidMethod("setNodePan", 2,
                 [e](const auto& args) {
                   if (const auto pan = numberOf(args[1]))
                     e->setNodePan(args[0].toString(), *pan);
                 }),
      voidMethod("setNodeGain", 2,
                 [e](const auto& args) {
                   if (const auto gain = numberOf(args[1]))
                     e->setNodeGain(args[0].toString(), *gain);
                 }),
      voidMethod("toggleSolo", 1,
                 [e](const auto& args) { e->toggleSolo(args[0].toString()); }),
      boolMethod(
          "toggleMute", 1,
          [e](const auto& args) { return e->toggleMute(args[0].toString()); }),
      boolMethod("setPeriodSource", 2,
                 [e](const auto& args) {
                   return e->setPeriodSource(args[0].toString(),
                                             args[1].toString() == "context"
                                                 ? PeriodSource::CONTEXT_CYCLE
                                                 : PeriodSource::OWN_LENGTH);
                 }),
      // Effects and plugins
      boolMethod("setSlotEnabled", 3,
                 [e](const auto& args) {
                   return e->setSlotEnabled(args[0].toString(),
                                            args[1].toString(), (bool)args[2]);
                 }),
      voidMethod("setSlotParam", 4,
                 [e](const auto& args) {
                   if (const auto value = numberOf(args[3]))
                     e->setSlotParam(args[0].toString(), args[1].toString(),
                                     args[2].toString(), *value);
                 }),
      boolMethod("moveChainSlot", 3,
                 [e](const auto& args) {
                   return e->moveChainSlot(args[0].toString(),
                                           args[1].toString(), (int)args[2]);
                 }),
      // Answers when the plugin's instance has arrived, or could not.
      boolMethod("addPluginToChain", 2,
                 DeferredFn([s](const juce::Array<juce::var>& args,
                                Answer answer) {
                   addPluginToChain(s, args[0].toString(), args[1].toString(),
                                    args.size() > 2 ? (int)args[2] : -1,
                                    std::move(answer));
                 })),
      // The app shell overrides this one to close the slot's editor
      // window first.
      boolMethod("removeChainSlot", 2,
                 [e](const auto& args) {
                   return e->removeChainSlot(args[0].toString(),
                                             args[1].toString());
                 }),
      // The synth (docs/synth.md §9)
      boolMethod("addSynthToChain", 1,
                 [e](const auto& args) {
                   return e->addSynthToChain(args[0].toString());
                 }),
      boolMethod("loadSynthMaterial", 3,
                 [e](const auto& args) {
                   return e->editSynth(
                       args[0].toString(), args[1].toString(),
                       [&](auto& s) { return s.loadMaterial((int)args[2]); });
                 }),
      boolMethod("selectSynthVariation", 3,
                 [e](const auto& args) {
                   return e->editSynth(args[0].toString(), args[1].toString(),
                                       [&](auto& s) {
                                         return s.selectVariation((int)args[2]);
                                       });
                 }),
      boolMethod("mutateSynth", 2,
                 [e](const auto& args) {
                   return e->editSynth(args[0].toString(), args[1].toString(),
                                       [](auto& s) {
                                         s.mutate();
                                         return true;
                                       });
                 }),
      boolMethod("stepSynthHistory", 3,
                 [e](const auto& args) {
                   return e->editSynth(
                       args[0].toString(), args[1].toString(),
                       [&](auto& s) { return s.stepHistory((int)args[2]); });
                 }),
      valueMethod("setSynthRecipe", 3,
                  [e](const auto& args) {
                    return setSynthRecipe(*e, args[0].toString(),
                                          args[1].toString(), args[2]);
                  }),
      valueMethod("getSynthRecipe", 2,
                  [e](const auto& args) {
                    auto* s =
                        e->synthSlotFor(args[0].toString(), args[1].toString());
                    return s == nullptr ? juce::var() : s->recipeOut();
                  }),
      voidMethod("setEffectScope", 2,
                 [e](const auto& args) {
                   e->setEffectScope(args[0].toString(), (bool)args[1]);
                 }),
      valueMethod("getKnownPlugins", 0,
                  [h](const auto&) { return h->getKnownPluginsVar(); }),
      voidMethod("scanPlugins", 0,
                 [h](const auto& args) { h->startScan(strArg(args, 0)); }),
      valueMethod("getPluginScanStatus", 0,
                  [h](const auto&) { return h->getScanStatusVar(); }),
      // Time maps and the sequencer
      // Both map verbs take an optional trailing `live` (a mid-gesture
      // update that coalesces into the gesture's undo entry).
      boolMethod("setLoopPoints", 3,
                 [e](const auto& args) {
                   const auto start = samplesOf(args[1]);
                   const auto end = samplesOf(args[2]);
                   if (!start.has_value() || !end.has_value()) return false;
                   return e->setLoopPoints(args[0].toString(), *start, *end,
                                           flagArg(args, 3));
                 }),
      boolMethod("setSegments", 2,
                 [e](const auto& args) {
                   // args[1] = flat [s0, e0, s1, e1, ...] in samples.
                   timing::TimeMap m;
                   if (auto* flat = args[1].getArray()) {
                     for (int i = 0; i + 1 < flat->size() &&
                                     m.n < timing::TimeMap::kMaxSegments;
                          i += 2) {
                       const auto start = samplesOf((*flat)[i]);
                       const auto end = samplesOf((*flat)[i + 1]);
                       if (!start.has_value() || !end.has_value()) return false;
                       m.segs[m.n++] = {*start, *end};
                     }
                   }
                   return e->setSegments(args[0].toString(), m,
                                         flagArg(args, 2));
                 }),
      // The re-time (loop_selection.md §9): (uuid, shiftSamples,
      // topSamples?, live?). A top that is not a finite number ≥ 0
      // (null, absent) means "no new top"; a non-finite shift is
      // refused. Samples round to the nearest.
      boolMethod("setTiming", 2,
                 [e](const auto& args) {
                   const auto shift = samplesOf(args[1]);
                   if (!shift.has_value()) {
                     juce::Logger::writeToLog(
                         "setTiming refused - the shift is not a number");
                     return false;
                   }
                   auto top = optSamples(args, 2);
                   if (top.has_value() && *top < 0) top.reset();
                   return e->setTiming(args[0].toString(), *shift, top,
                                       flagArg(args, 3));
                 }),
      // MIC ALIGNMENT (docs/mic_align.md §4): (groupUuid, referenceUuid?,
      // maxLagMs?) → the measurement report, or false refused.
      valueMethod(
          "alignMics", 1,
          [e](const auto& args) -> juce::var {
            AudioEngine::AlignReport report;
            const juce::String ref =
                args.size() > 1 && args[1].isString() ? args[1].toString()
                                                      : juce::String();
            const double max_lag =
                args.size() > 2 && (args[2].isDouble() || args[2].isInt() ||
                                    args[2].isInt64())
                    ? (double)args[2]
                    : 0.0;
            if (!e->alignMics(args[0].toString(), ref,
                              std::isfinite(max_lag) ? max_lag : 0.0,
                              &report)) {
              return juce::var(false);
            }
            auto* o = new juce::DynamicObject();
            o->setProperty("reference", report.reference);
            o->setProperty("applied", report.applied);
            juce::Array<juce::var> members;
            for (const auto& m : report.members) {
              auto* mo = new juce::DynamicObject();
              mo->setProperty("uuid", m.uuid);
              mo->setProperty("alignSamples", (double)m.align);
              mo->setProperty("fractional", m.fractional);
              mo->setProperty("polarity", m.polarity);
              mo->setProperty("confidence", m.confidence);
              mo->setProperty("skipped", m.skipped);
              if (m.why.isNotEmpty()) mo->setProperty("why", m.why);
              members.add(juce::var(mo));
            }
            o->setProperty("members", members);
            return juce::var(o);
          },
          juce::var(false)),
      // (uuid, alignSamples, polarity, live?): one mic by hand. A
      // non-finite count is refused; samples round to the nearest.
      boolMethod("setAlign", 3,
                 [e](const auto& args) {
                   const auto a = samplesOf(args[1]);
                   if (!a.has_value()) {
                     juce::Logger::writeToLog(
                         "setAlign refused - the alignment is not a number");
                     return false;
                   }
                   return e->setAlign(args[0].toString(), *a, (bool)args[2],
                                      flagArg(args, 3));
                 }),
      boolMethod(
          "toggleAlign", 1,
          [e](const auto& args) { return e->toggleAlign(args[0].toString()); }),
      // POCKET (docs/pocket.md §7): the fact, a pick, the report. A
      // length that is no whole number reads as 0 (by default).
      boolMethod("setPocket", 3,
                 [e](const auto& args) {
                   return e->setPocket(args[0].toString(), (bool)args[1],
                                       intArg(args, 2));
                 }),
      boolMethod("pocketPick", 1,
                 [e](const auto& args) {
                   return e->pocketPick(args[0].toString(), indexArg(args, 1),
                                        intArg(args, 2));
                 }),
      valueMethod(
          "getPocketReport", 1,
          [e](const auto& args) -> juce::var {
            return e->getPocketReport(args[0].toString(), intArg(args, 1));
          },
          juce::var()),
      // The Q hand-off (Q22): (uuid) — that node becomes the island's
      // Q-definer.
      boolMethod(
          "setDefiner", 1,
          [e](const auto& args) { return e->setDefiner(args[0].toString()); }),
      // The bar count (Q23): (bars) — the loop that sets Q is that many Qs.
      boolMethod(
          "setLoopBars", 1,
          [e](const auto& args) { return e->setLoopBars((double)args[0]); }),
      boolMethod("toggleLoopWindow", 1,
                 [e](const auto& args) {
                   return e->toggleLoopWindow(args[0].toString());
                 }),
      boolMethod("setSequence", 2,
                 [e](const auto& args) {
                   // args[1] = {steps: [{name, len}], gates: {uuid:
                   // [0/1...]}} (docs/sequencer.md); void/empty clears.
                   // args[2] (optional) = the frame zero the view has
                   // seated, absolute samples — the root anchors its
                   // song there (docs/frame.md §4).
                   return e->setSequence(args[0].toString(), args[1],
                                         optSamples(args, 2));
                 }),
      boolMethod("toggleSequence", 1,
                 [e](const auto& args) {
                   return e->toggleSequence(args[0].toString());
                 }),
      boolMethod("auditionStep", 2,
                 [e](const auto& args) {
                   // args[1] = step index, −1 = stop looping.
                   return e->auditionStep(args[0].toString(), (int)args[1]);
                 }),
      // Sequencer Record (docs/sequencer.md §17): (uuid, on, zero?), the
      // zero as setSequence's.
      boolMethod("setSequenceRecord", 2,
                 [e](const auto& args) {
                   return e->setSequenceRecord(
                       args[0].toString(), (bool)args[1], optSamples(args, 2));
                 }),
      boolMethod("pressPad", 3,
                 [e](const auto& args) {
                   return e->pressPad(args[0].toString(), args[1].toString(),
                                      (bool)args[2]);
                 }),
      boolMethod("playSequence", 1,
                 [e](const auto& args) {
                   return e->playSequence(args[0].toString());
                 }),
      // Latency
      boolMethod("startLatencyCalibration", 0,
                 [e](const auto&) { return e->startLatencyCalibration(); }),
      valueMethod("getLatencyCalibration", 0,
                  [e](const auto&) { return e->getLatencyCalibration(); }),
      // Logging — relaying the JS payload IS this function's job, so it
      // stays in release builds.
      voidMethod("nativeLog", 1,
                 [](const auto& args) {
                   juce::Logger::writeToLog("[JS] " + args[0].toString());
                 }),
  };
}

}  // namespace celestrian::bridge
