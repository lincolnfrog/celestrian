#include "plugin_host_service.h"

#include <cstddef>
#include <string>

#include "dsp/vst3_slot.h"
#include "plugin_scan_worker.h"
#include "session_io.h"

namespace celestrian {

/**
 * The scan coordinator (the protocol: src/plugin_scan_worker.h).
 * One-shot: constructed per scan with the search path, joined in the
 * service destructor — the poll loop checks the exit flag every 100 ms
 * and kills its worker on the way out, so shutdown never waits on a
 * probe. Enumeration runs here, in this process: it walks directories
 * and component registries and loads no plugin code.
 */
class PluginHostService::ScanThread : public juce::Thread {
 public:
  ScanThread(PluginHostService& owner, juce::FileSearchPath search_path,
             bool include_default_locations)
      : juce::Thread("Celestrian plugin scan"),
        owner_(owner),
        search_path_(std::move(search_path)),
        include_default_locations_(include_default_locations) {}

  void run() override {
    enumerate();
    // A fresh work directory per scan: its list/results files are the
    // record of which workers THIS scan launched.
    owner_.scanWorkDirectory().deleteRecursively();
    if (pending_.isEmpty()) {
      // Nothing to probe: no worker, no error.
    } else if (owner_.scan_worker_command_.isEmpty()) {
      setError("no scan worker configured - nothing was probed");
    } else {
      runOutOfProcess();
    }
    // Persist everything the scan learned, including the files it
    // blacklisted. Reached on the way out of a stopThread too — the
    // work done so far is worth keeping.
    owner_.saveKnownPlugins();
    owner_.scan_progress_.store(1.0f);
    owner_.scanning_.store(false);
  }

 private:
  // -- shared -----------------------------------------------------------

  /** Fills `pending_` with the files worth probing: everything the
   * formats find on the search path that is neither already listed
   * (with an unchanged modification time) nor blacklisted. A format
   * without directories to search (AudioUnit lists the whole component
   * registry whatever the path) only joins a default-locations scan —
   * a confined scan stays confined. */
  void enumerate() {
    for (auto* format : owner_.format_manager_.getFormats()) {
      if (!include_default_locations_ &&
          format->getDefaultLocationsToSearch().getNumPaths() == 0)
        continue;
      const auto candidates = format->searchPathsForPlugins(
          search_path_, /*recursive=*/true, /*allowAsync=*/false);
      for (const auto& file : candidates) {
        if (owner_.known_plugins_.isListingUpToDate(file, *format)) continue;
        if (owner_.known_plugins_.getBlacklistedFiles().contains(file)) continue;
        pending_.addIfNotAlreadyThere(file);
      }
    }
    total_ = pending_.size();
    updateProgress();
  }

  void updateProgress() {
    owner_.scan_progress_.store(
        total_ == 0 ? 1.0f : (float)done_ / (float)total_);
  }

  /** What the status calls `file`: the name its format knows it by (an
   * Audio Unit's identifier is four-letter codes), else `file` itself. */
  juce::String nameOf(const juce::String& file) const {
    juce::String name;
    for (auto* format : owner_.format_manager_.getFormats())
      if (format->fileMightContainThisPluginType(file))
        name = format->getNameOfPluginFromIdentifier(file);
    return name.isNotEmpty() ? name : file;
  }

  void setCurrent(const juce::String& file) {
    const juce::String name = nameOf(file);
    const juce::ScopedLock lock(owner_.status_lock_);
    owner_.current_name_ = name;
  }

  void setError(const juce::String& message) {
    const juce::ScopedLock lock(owner_.status_lock_);
    owner_.scan_error_ = message;
  }

  /** A probe that crashed or hung: out of the list for good. */
  void excludeCrashed(const juce::String& file, const juce::String& why) {
    // juce::File asserts on an Audio Unit's identifier, which is no path.
    const juce::String name = juce::File::isAbsolutePath(file)
                                  ? juce::File(file).getFileName()
                                  : nameOf(file);
    {
      // The blacklist is the registry's one unlocked member: the status
      // poll reads its size under this same lock.
      const juce::ScopedLock lock(owner_.status_lock_);
      owner_.known_plugins_.addToBlacklist(file);
      owner_.crashed_.add(name);
    }
    juce::Logger::writeToLog("plugin scan: " + why + " probing " + file +
                             " - excluded (blacklisted)");
    finishFile(file);
  }

  void finishFile(const juce::String& file) {
    pending_.removeString(file);
    ++done_;
    updateProgress();
  }

  // -- out of process ------------------------------------------------------

  /** Appends whatever `file` has grown by since `consumed` to `bytes`
   * (raw, so a UTF-8 sequence split across polls stays intact). */
  static void readNewBytes(const juce::File& file, juce::int64& consumed,
                           std::string& bytes) {
    juce::FileInputStream in(file);
    if (in.failedToOpen()) return;
    const juce::int64 size = in.getTotalLength();
    if (size <= consumed) return;
    in.setPosition(consumed);
    juce::MemoryBlock block;
    in.readIntoMemoryBlock(block, (std::ptrdiff_t)(size - consumed));
    bytes.append((const char*)block.getData(), block.getSize());
    // What was READ, not what was there: a short read leaves the rest for
    // the next poll.
    consumed += (juce::int64)block.getSize();
  }

  /** One worker's tail state. */
  struct WorkerSession {
    juce::String in_flight;
    juce::OwnedArray<juce::PluginDescription> found;
    bool done = false;
    bool made_progress = false;
  };

  void handleLine(const juce::String& line, WorkerSession& session) {
    using namespace scan_worker;
    if (line.startsWith(kBegin)) {
      session.in_flight = line.fromFirstOccurrenceOf(kBegin, false, false);
      session.found.clear();
      setCurrent(session.in_flight);
    } else if (line.startsWith(kFound)) {
      juce::MemoryOutputStream decoded;
      if (juce::Base64::convertFromBase64(
              decoded, line.fromFirstOccurrenceOf(kFound, false, false)))
        if (auto xml = juce::parseXML(decoded.toString())) {
          auto description = std::make_unique<juce::PluginDescription>();
          if (description->loadFromXml(*xml))
            session.found.add(description.release());
        }
    } else if (line.startsWith(kEnd)) {
      const auto file = line.fromFirstOccurrenceOf(kEnd, false, false);
      for (const auto* description : session.found)
        owner_.known_plugins_.addType(*description);
      if (session.found.isEmpty())
        juce::Logger::writeToLog("plugin scan: no plugins in " + file);
      session.found.clear();
      session.in_flight.clear();
      session.made_progress = true;
      finishFile(file);
    } else if (line == kDone) {
      session.done = true;
    }
  }

  /** Splits complete lines off `bytes` and handles them. */
  void drain(std::string& bytes, WorkerSession& session) {
    for (;;) {
      const auto newline = bytes.find('\n');
      if (newline == std::string::npos) return;
      const auto line = juce::String::fromUTF8(bytes.data(), (int)newline);
      bytes.erase(0, newline + 1);
      // Only the line ending: a plugin's path may end in a space.
      handleLine(line.trimCharactersAtEnd("\r"), session);
    }
  }

  void runOutOfProcess() {
    const auto work_dir = owner_.scanWorkDirectory();
    work_dir.createDirectory();

    for (int spawn = 1; !pending_.isEmpty() && !threadShouldExit(); ++spawn) {
      const auto list_file =
          work_dir.getChildFile("list_" + juce::String(spawn) + ".txt");
      const auto results_file =
          work_dir.getChildFile("results_" + juce::String(spawn) + ".txt");
      if (!session_io::writeTextAtomically(
              list_file, pending_.joinIntoString("\n") + "\n", "\n")) {
        setError("could not write scan worker list file");
        return;
      }
      results_file.deleteFile();
      results_file.create();

      auto command = owner_.scan_worker_command_;
      command.add(list_file.getFullPathName());
      command.add(results_file.getFullPathName());

      // No stream flags: the worker's stdout/stderr (JUCE's version
      // banner, plugin chatter) go nowhere; results come via the file.
      juce::ChildProcess worker;
      if (!juce::File::isAbsolutePath(command[0]) ||
          !juce::File(command[0]).existsAsFile()) {
        setError("scan worker executable is missing: " + command[0]);
        return;
      }
      if (!worker.start(command, 0)) {
        setError("scan worker could not be launched: " + command[0]);
        return;
      }

      WorkerSession session;
      std::string bytes;
      juce::int64 consumed = 0;
      juce::uint32 last_activity = juce::Time::getMillisecondCounter();
      bool hung = false;

      while (!threadShouldExit()) {
        // Liveness first, then read: anything written before a death
        // is drained on this same pass.
        const bool alive = worker.isRunning();
        const auto before = bytes.size();
        readNewBytes(results_file, consumed, bytes);
        if (bytes.size() != before) last_activity = juce::Time::getMillisecondCounter();
        drain(bytes, session);
        if (session.done || !alive) break;
        // A worker that has written nothing for too long is taken down:
        // with a file in flight it is a hung probe, without one a
        // worker that never started on its list (or stalled between
        // two files) — each has its own allowance.
        const int allowed_ms = session.in_flight.isNotEmpty()
                                   ? owner_.probe_timeout_ms_
                                   : owner_.worker_idle_timeout_ms_;
        if ((int)(juce::Time::getMillisecondCounter() - last_activity) >
            allowed_ms) {
          hung = true;
          worker.kill();
          break;
        }
        wait(100);
      }

      if (threadShouldExit()) {
        worker.kill();
        // The wait is also what reaps it: unwaited, it stays a zombie for
        // as long as the app runs.
        worker.waitForProcessToFinish(1000);
        return;
      }
      worker.waitForProcessToFinish(2000);

      if (session.in_flight.isNotEmpty()) {
        // BEGIN without END: the probe took the worker down (or hung
        // and we took it down). Exclude, then a fresh worker resumes.
        excludeCrashed(session.in_flight, hung ? "hung" : "crashed");
        continue;
      }
      if (session.done) return;  // list exhausted; pending_ is empty
      if (hung) {
        // Silent with no file in flight: nothing to blame on a plugin,
        // and a fresh worker would be the same binary. Stop.
        setError("scan worker stopped responding (no plugin in flight)");
        return;
      }
      if (!session.made_progress) {
        // Exited before probing anything and without DONE: the worker
        // binary is broken. Stop rather than respawn forever.
        setError("scan worker exited without scanning (code " +
                 juce::String((int)worker.getExitCode()) + ")");
        return;
      }
      // Died between files without DONE (odd but survivable): respawn
      // on the remainder.
    }
  }

  PluginHostService& owner_;
  juce::FileSearchPath search_path_;
  const bool include_default_locations_;
  juce::StringArray pending_;
  int total_ = 0;
  int done_ = 0;
};

PluginHostService::PluginHostService(const juce::File& data_directory)
    : data_directory_(data_directory) {
  scan_worker::addHostedFormats(format_manager_);
  loadKnownPlugins();

  // The default worker is this very executable in --scan-worker mode.
  scan_worker_command_ = {
      juce::File::getSpecialLocation(juce::File::currentExecutableFile)
          .getFullPathName(),
      scan_worker::kFlag};
}

PluginHostService::~PluginHostService() {
  if (scan_thread_ != nullptr) scan_thread_->stopThread(5000);
}

void PluginHostService::setScanWorkerCommand(const juce::StringArray& command) {
  jassert(!scanning_.load());
  scan_worker_command_ = command;
}

juce::File PluginHostService::knownPluginsFile() const {
  return data_directory_.getChildFile(kKnownPluginsFileName);
}

juce::File PluginHostService::scanWorkDirectory() const {
  return data_directory_.getChildFile(kScanWorkDirectoryName);
}

void PluginHostService::loadKnownPlugins() {
  if (auto xml = juce::parseXML(knownPluginsFile()))
    known_plugins_.recreateFromXml(*xml);
}

void PluginHostService::saveKnownPlugins() const {
  if (auto xml = known_plugins_.createXml()) {
    data_directory_.createDirectory();
    xml->writeTo(knownPluginsFile());
  }
}

juce::var PluginHostService::getKnownPluginsVar() const {
  auto types = known_plugins_.getTypes();
  // Name-sorted for the UI picker; the registry itself keeps scan order.
  std::sort(types.begin(), types.end(),
            [](const juce::PluginDescription& a,
               const juce::PluginDescription& b) {
              return a.name.compareIgnoreCase(b.name) < 0;
            });
  juce::Array<juce::var> list;
  for (const auto& type : types) {
    auto* entry = new juce::DynamicObject();
    entry->setProperty("name", type.name);
    entry->setProperty("uid", type.createIdentifierString());
    entry->setProperty("file", type.fileOrIdentifier);
    entry->setProperty("format", type.pluginFormatName);
    entry->setProperty("maker", type.manufacturerName);
    entry->setProperty("category", type.category);
    entry->setProperty("version", type.version);
    entry->setProperty("isInstrument", type.isInstrument);
    list.add(juce::var(entry));
  }
  return juce::var(list);
}

bool PluginHostService::instantiateAsync(const juce::String& plugin_uid,
                                         double sample_rate,
                                         Instantiated done) {
  for (const auto& description : known_plugins_.getTypes()) {
    if (description.createIdentifierString() != plugin_uid) continue;
    juce::AudioPluginFormat::PluginCreationCallback created =
        [description, done = std::move(done)](
            std::unique_ptr<juce::AudioPluginInstance> instance,
            const juce::String& error) {
          if (instance == nullptr) {
            juce::Logger::writeToLog("plugin host: '" + description.name +
                                     "' could not be instantiated: " + error);
          }
          done(std::move(instance), description);
        };
    if (creator_) {
      creator_(description, sample_rate, dsp::Vst3Slot::kMaxBlockSize,
               std::move(created));
    } else {
      format_manager_.createPluginInstanceAsync(
          description, sample_rate, dsp::Vst3Slot::kMaxBlockSize,
          std::move(created));
    }
    return true;
  }
  return false;
}

void PluginHostService::startScan(const juce::String& extra_path,
                                  bool include_default_locations) {
  if (scanning_.load()) return;
  if (scan_thread_ != nullptr) scan_thread_->stopThread(5000);

  juce::FileSearchPath search_path;
  if (include_default_locations) {
    for (auto* format : format_manager_.getFormats())
      search_path.addPath(format->getDefaultLocationsToSearch());
#if JUCE_LINUX
    // Fedora and other multilib distros install system VST3s under lib64,
    // which JUCE's defaults (~/.vst3, /usr/lib/vst3, /usr/local/lib/vst3)
    // miss.
    for (const char* dir : {"/usr/lib64/vst3", "/usr/local/lib64/vst3"}) {
      const juce::File lib64{juce::String(dir)};
      if (lib64.isDirectory()) search_path.addIfNotAlreadyThere(lib64);
    }
#endif
  }
  if (juce::File::isAbsolutePath(extra_path)) {
    search_path.add(juce::File(extra_path));
  } else if (extra_path.isNotEmpty()) {
    juce::Logger::writeToLog("plugin scan: " + extra_path +
                             " is no full path - not searched");
  }

  data_directory_.createDirectory();  // the work files need a home
  {
    const juce::ScopedLock lock(status_lock_);
    current_name_.clear();
    crashed_.clear();
    scan_error_.clear();
  }
  scan_progress_.store(0.0f);
  scanning_.store(true);
  scan_thread_ = std::make_unique<ScanThread>(*this, search_path,
                                              include_default_locations);
  scan_thread_->startThread();
}

juce::var PluginHostService::getScanStatusVar() const {
  auto* status = new juce::DynamicObject();
  status->setProperty("scanning", scanning_.load());
  status->setProperty("progress", (double)scan_progress_.load());
  {
    const juce::ScopedLock lock(status_lock_);
    status->setProperty("current", current_name_);
    juce::Array<juce::var> crashed;
    for (const auto& name : crashed_) crashed.add(name);
    status->setProperty("crashed", juce::var(crashed));
    status->setProperty("crashedCount", crashed_.size());
    status->setProperty("error", scan_error_);
    // Under the lock the scan thread blacklists under (excludeCrashed).
    status->setProperty("blacklistCount",
                        known_plugins_.getBlacklistedFiles().size());
  }
  status->setProperty("count", known_plugins_.getNumTypes());
  // Constant: there is no in-process probe (the protocol publishes it).
  status->setProperty("outOfProcess", true);
  return juce::var(status);
}

}  // namespace celestrian
