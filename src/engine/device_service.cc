// AudioEngine — DEVICE + CALIBRATION: device open and selection (init,
// enableAllChannels, setAudioDevice) with its persistence, the
// input and MIDI-input lists, the device lifecycle callbacks
// (audioDeviceAboutToStart / audioDeviceStopped), and latency
// calibration with its per-device persistence (docs/performance.md
// §4, §7). Message thread only, with two exceptions:
//   - handleIncomingMidiMessage runs on the MIDI input thread (a queue
//     push, nothing else);
//   - the lifecycle callbacks run on whichever thread starts or stops
//     the device — the message thread for everything the device manager
//     drives here (open, a setup change, add / removeAudioCallback).
//     Both run with NO block in flight: the manager holds its callback
//     lock around them, or this engine is not (yet, any longer) in its
//     callback list. That is what lets them touch message-thread state.

#include <algorithm>
#include <cmath>

#include "../audio_engine.h"
#include "../clip_node.h"
#include "engine_internal.h"
#include "input_names.h"

using celestrian::engine_internal::forEachClip;
using celestrian::engine_internal::forEachNode;

void AudioEngine::initialiseAudioDevice() { init(2); }

void AudioEngine::init(int outputs) {
  // Restore the last chosen device before falling back to the OS default.
  // The default is the wrong answer on a music machine: on Windows it is a
  // 2-channel WASAPI endpoint, and a multi-channel interface's own driver
  // splits the box into stereo endpoints — the interface only appears
  // whole under ASIO, which is never the default type.
  std::unique_ptr<juce::XmlElement> saved;
  auto file = audioDeviceFile();
  if (file.existsAsFile()) {
    saved = juce::parseXML(file);
    if (saved == nullptr) {
      juce::Logger::writeToLog("AudioEngine: stored device setup at " +
                               file.getFullPathName() +
                               " is unreadable - ignoring it.");
    }
  }

  // The input request is the ring's full width: `initialise` negotiates
  // DOWN to what the hardware has, so the request is a ceiling, not a
  // demand.
  device_error_ = device_manager.initialise(kPreRecordRingChannels, outputs,
                                            saved.get(), true);

  if (device_error_.isNotEmpty() && saved != nullptr) {
    // The stored device is gone (interface unplugged, driver uninstalled).
    // Don't strand the user with no audio — fall back to the default and
    // keep the stored setup on disk so plugging the box back in restores it.
    juce::Logger::writeToLog("AudioEngine: stored device failed to open (" +
                             device_error_ +
                             ") - falling back to the default device.");
    device_error_ = device_manager.initialise(kPreRecordRingChannels, outputs,
                                              nullptr, true);
  }

  if (device_error_.isNotEmpty()) {
    juce::Logger::writeToLog("AudioEngine: device open FAILED: " +
                             device_error_);
  }

#if JUCE_LINUX
  // First run on Linux: JUCE tries ALSA first, and ALSA's "default" device
  // is PipeWire's catch-all, which reports far more input channels than
  // any interface has. PipeWire's JACK groups ports per device: open the
  // one with the most inputs (the interface, not a webcam mic). The choice
  // is persisted, so this only runs until a device has been chosen.
  if (saved == nullptr) openLinuxInterfaceViaJack();
#endif

  enableAllChannels();

  if (auto* device = device_manager.getCurrentAudioDevice()) {
    juce::Logger::writeToLog(
        "AudioEngine: Initialized on '" + device->getName() + "' (" +
        device_manager.getCurrentAudioDeviceType() + ") with " +
        juce::String(device->getActiveInputChannels().countNumberOfSetBits()) +
        " of " + juce::String(device->getInputChannelNames().size()) +
        " input channels.");
  } else {
    juce::Logger::writeToLog(
        "AudioEngine: FAILED to get current audio device.");
  }
  device_manager.addAudioCallback(this);
  device_callback_registered_ = true;
}

#if JUCE_LINUX
void AudioEngine::openLinuxInterfaceViaJack() {
  juce::AudioIODeviceType* jack = nullptr;
  for (auto* type : device_manager.getAvailableDeviceTypes())
    if (type->getTypeName() == "JACK") jack = type;
  if (jack == nullptr) return;

  jack->scanForDevices();
  juce::String best;
  int best_inputs = 0;
  for (const auto& name : jack->getDeviceNames(true)) {
    std::unique_ptr<juce::AudioIODevice> probe{jack->createDevice(name, name)};
    int inputs = 0;
    if (probe != nullptr) {
      for (const auto& ch : probe->getInputChannelNames()) {
        if (!ch.startsWith("monitor_")) ++inputs;
      }
    }
    if (inputs > best_inputs) {
      best = name;
      best_inputs = inputs;
    }
  }
  if (best.isEmpty()) {
    juce::Logger::writeToLog(
        "AudioEngine: no JACK device with inputs - keeping the default.");
    return;
  }
  const auto err = setAudioDevice("JACK", best, 0, 0);
  if (err.isNotEmpty() && device_manager.getCurrentAudioDevice() == nullptr) {
    // The JACK open failed and left nothing open: back to the OS default.
    device_error_ =
        device_manager.initialise(kPreRecordRingChannels, 2, nullptr, true);
  }
}
#endif

bool AudioEngine::blocksRunElsewhere() const {
  return device_callback_registered_ ||
         callback_thread_.load(std::memory_order_relaxed) !=
             juce::Thread::getCurrentThreadId();
}

void AudioEngine::enableAllChannels() {
  auto* device = device_manager.getCurrentAudioDevice();
  if (device == nullptr) return;

  const int available = device->getInputChannelNames().size();
  const int outputs = device->getOutputChannelNames().size();
  if (available <= 0 && outputs <= 0) return;

  auto setup = device_manager.getAudioDeviceSetup();
  // EVERY OUTPUT too: the master mix is mirrored to each output pair
  // (audio_callback.cc), so headphones, mains and any other pair all
  // play without routing anything (owner ruling 2026-12-22).
  juce::BigInteger wanted_out;
  wanted_out.setRange(0, outputs, true);
  juce::BigInteger wanted;
  wanted.setRange(0, available, true);
#if JUCE_LINUX
  // PipeWire's JACK gives an interface's playback node the same client
  // name as its capture node, and exposes the playback node's monitor
  // ports (a copy of what is being played) as physical outputs, so JUCE
  // lists them as inputs. They are not inputs: leave them off.
  const auto names = device->getInputChannelNames();
  for (int i = 0; i < available; ++i)
    if (names[i].startsWith("monitor_")) wanted.clearBit(i);
  if (wanted.isZero()) wanted.setRange(0, available, true);
#endif
  if (setup.inputChannels == wanted && !setup.useDefaultInputChannels &&
      setup.outputChannels == wanted_out && !setup.useDefaultOutputChannels)
    return;

  setup.inputChannels = wanted;
  setup.useDefaultInputChannels = false;  // else the mask is ignored
  setup.outputChannels = wanted_out;
  setup.useDefaultOutputChannels = false;
  auto err = device_manager.setAudioDeviceSetup(setup, true);
  if (err.isNotEmpty()) {
    juce::Logger::writeToLog(
        "AudioEngine: could not enable all " + juce::String(available) +
        " input / " + juce::String(outputs) + " output channels: " + err);
  }
}

juce::var AudioEngine::getInputList() const {
  juce::Array<juce::var> names;
  juce::Array<juce::var> channels;
  if (auto* device = device_manager.getCurrentAudioDevice()) {
    const celestrian::InputNames store(inputNamesFile());
    const auto labels = store.labelsForDevice(celestrian::InputNames::deviceKey(
        device_manager.getCurrentAudioDeviceType(), device->getName()));
    auto inputNames = device->getInputChannelNames();
    const auto active = device->getActiveInputChannels();
    // Only ACTIVE channels, in active order: the callback's
    // input_channel_data is indexed by active channel, so listing an
    // inactive one would hand the UI an index that addresses a different
    // channel (or none). enableAllChannels normally makes these the
    // same list — this stays correct when it can't.
    for (int i = 0; i < inputNames.size(); ++i) {
      if (!active[i]) continue;
      const auto it = labels.find(inputNames[i]);
      names.add(it != labels.end() ? it->second : inputNames[i]);
      channels.add(inputNames[i]);
    }
    juce::Logger::writeToLog("AudioEngine: Found " +
                             juce::String(names.size()) + " active of " +
                             juce::String(inputNames.size()) +
                             " input channels on '" + device->getName() + "'.");
  }
  juce::DynamicObject::Ptr obj = new juce::DynamicObject();
  obj->setProperty("inputs", names);
  obj->setProperty("channels", channels);
  return juce::var(obj.get());
}

bool AudioEngine::setInputName(int index, const juce::String& label) {
  auto* device = device_manager.getCurrentAudioDevice();
  if (device == nullptr || index < 0) return false;
  const auto inputNames = device->getInputChannelNames();
  const auto active = device->getActiveInputChannels();
  // `index` counts ACTIVE channels, as getInputList lists them.
  int seen = 0;
  for (int i = 0; i < inputNames.size(); ++i) {
    if (!active[i]) continue;
    if (seen++ != index) continue;
    celestrian::InputNames labels(inputNamesFile());
    return labels.setLabel(
        celestrian::InputNames::deviceKey(
            device_manager.getCurrentAudioDeviceType(), device->getName()),
        inputNames[i], label);
  }
  return false;
}

juce::File AudioEngine::inputNamesFile() const {
  return appDataFile(input_names_file_override_, "input_names.json");
}

void AudioEngine::setInputNamesFile(const juce::File& file) {
  input_names_file_override_ = file;
}

// --- Device selection (docs/performance.md §4) ---

juce::var AudioEngine::getAudioDeviceState() const {
  juce::DynamicObject::Ptr obj = new juce::DynamicObject();

  // const_cast: every accessor used here is logically const, but
  // AudioDeviceManager does not mark them so.
  auto& mgr = const_cast<juce::AudioDeviceManager&>(device_manager);

  juce::Array<juce::var> types;
  bool asio_available = false;
  for (auto* type : mgr.getAvailableDeviceTypes()) {
    types.add(type->getTypeName());
    if (type->getTypeName().containsIgnoreCase("ASIO")) asio_available = true;
  }
  obj->setProperty("types", types);
  obj->setProperty("currentType", mgr.getCurrentAudioDeviceType());
  obj->setProperty("asioAvailable", asio_available);

  juce::Array<juce::var> devices;
  if (auto* type = mgr.getCurrentDeviceTypeObject()) {
    type->scanForDevices();  // hot-plug: the picker is opened on demand
    for (const auto& name : type->getDeviceNames(false)) devices.add(name);
  }
  obj->setProperty("devices", devices);

  juce::Array<juce::var> rates, buffers;
  auto* device = mgr.getCurrentAudioDevice();
  if (device != nullptr) {
    obj->setProperty("currentDevice", device->getName());
    for (double r : device->getAvailableSampleRates()) rates.add(r);
    for (int b : device->getAvailableBufferSizes()) buffers.add(b);
    obj->setProperty("currentSampleRate", device->getCurrentSampleRate());
    obj->setProperty("currentBufferSize",
                     device->getCurrentBufferSizeSamples());
    obj->setProperty("inputChannels",
                     device->getActiveInputChannels().countNumberOfSetBits());
    obj->setProperty("outputChannels",
                     device->getActiveOutputChannels().countNumberOfSetBits());
    // What the picker shows as the payoff of switching drivers.
    obj->setProperty("availableInputChannels",
                     device->getInputChannelNames().size());
  } else {
    obj->setProperty("currentDevice", juce::String());
    obj->setProperty("currentSampleRate", 0.0);
    obj->setProperty("currentBufferSize", 0);
    obj->setProperty("inputChannels", 0);
    obj->setProperty("outputChannels", 0);
    obj->setProperty("availableInputChannels", 0);
  }
  obj->setProperty("sampleRates", rates);
  obj->setProperty("bufferSizes", buffers);
  obj->setProperty("error", device_error_);

  return juce::var(obj.get());
}

juce::String AudioEngine::setAudioDevice(const juce::String& type,
                                         const juce::String& device,
                                         double sample_rate, int buffer_size) {
  // Switching driver type first: the device list is scoped to the type, so
  // a name from the new type is meaningless until the type is current.
  if (type.isNotEmpty() && type != device_manager.getCurrentAudioDeviceType()) {
    device_manager.setCurrentAudioDeviceType(type, true);
  }

  auto setup = device_manager.getAudioDeviceSetup();
  if (device.isNotEmpty()) {
    setup.inputDeviceName = device;
    setup.outputDeviceName = device;
  }
  // 0 = "whatever the device prefers" — which is what a type switch leaves
  // behind, and forcing a stale rate onto new hardware just fails the open.
  if (sample_rate > 0) setup.sampleRate = sample_rate;
  if (buffer_size > 0) setup.bufferSize = buffer_size;
  setup.useDefaultInputChannels = true;  // negotiate first…
  setup.useDefaultOutputChannels = true;

  device_error_ = device_manager.setAudioDeviceSetup(setup, true);
  if (device_error_.isNotEmpty()) {
    juce::Logger::writeToLog("AudioEngine: setAudioDevice('" + type + "', '" +
                             device + "') FAILED: " + device_error_);
    return device_error_;
  }

  enableAllChannels();  // …then widen to every channel it has
  persistAudioDevice();

  if (auto* opened = device_manager.getCurrentAudioDevice()) {
    juce::Logger::writeToLog(
        "AudioEngine: device set to '" + opened->getName() + "' (" +
        device_manager.getCurrentAudioDeviceType() +
        ") sr=" + juce::String(opened->getCurrentSampleRate()) + " block=" +
        juce::String(opened->getCurrentBufferSizeSamples()) + " inputs=" +
        juce::String(opened->getActiveInputChannels().countNumberOfSetBits()));
  }
  return {};
}

juce::File AudioEngine::audioDeviceFile() const {
  return appDataFile(audio_device_file_override_, "audio_device.xml");
}

void AudioEngine::setAudioDeviceFile(const juce::File& file) {
  audio_device_file_override_ = file;
}

void AudioEngine::persistAudioDevice() {
  auto state = device_manager.createStateXml();
  if (state == nullptr) {
    // Null means "nothing but defaults" — there is no selection worth
    // storing, and writing an empty file would just shadow a later one.
    return;
  }
  auto file = audioDeviceFile();
  file.getParentDirectory().createDirectory();
  if (state->writeTo(file)) {
    juce::Logger::writeToLog("AudioEngine: device setup persisted -> " +
                             file.getFullPathName());
  } else {
    juce::Logger::writeToLog("AudioEngine: FAILED to persist device setup to " +
                             file.getFullPathName());
  }
}

void AudioEngine::refreshMidiInputs() {
  for (const auto& device : juce::MidiInput::getAvailableDevices()) {
    if (!device_manager.isMidiInputDeviceEnabled(device.identifier))
      device_manager.setMidiInputDeviceEnabled(device.identifier, true);
  }
  if (!midi_callback_registered_) {
    // Empty identifier = every enabled device routes here.
    device_manager.addMidiInputDeviceCallback({}, this);
    midi_callback_registered_ = true;
  }
}

juce::var AudioEngine::getMidiInputs() const {
  juce::Array<juce::var> names;
  for (const auto& device : juce::MidiInput::getAvailableDevices())
    names.add(device.name);
  auto* out = new juce::DynamicObject();
  out->setProperty("devices", names);
  out->setProperty("dropped", midi_input_queue_.droppedCount());
  return juce::var(out);
}

void AudioEngine::handleIncomingMidiMessage(juce::MidiInput*,
                                            const juce::MidiMessage& message) {
  midi_input_queue_.push(message);
}

// --- Latency Calibration (docs/performance.md §7) ---

bool AudioEngine::startLatencyCalibration() {
  // THE CAPTURE BUFFER'S OWNER FOLLOWS THE PHASE: calibration_capture_
  // and its write position belong to the message thread, except while
  // the phase is Capturing — then the audio thread alone writes them.
  // The Capturing store below hands them over; the audio thread's Done
  // store hands them back. So a run in flight is left to finish, and the
  // buffer is sized BEFORE the phase flips: the audio thread only ever
  // writes into existing storage.
  if (calibration_phase_.load() == (int)CalibrationPhase::Capturing) {
    return false;
  }

  const double sr = cached_sample_rate_.load();
  const int capture_len = (int)(sr * 2.0);  // 2 s window
  // One capture channel per active input (the ring's width when no device
  // is open, as in tests): the loopback can be patched into any of them.
  int capture_channels = kPreRecordRingChannels;
  if (auto* device = device_manager.getCurrentAudioDevice())
    capture_channels =
        std::max(1, device->getActiveInputChannels().countNumberOfSetBits());
  calibration_capture_.setSize(capture_channels, capture_len,
                               /*keepExistingContent=*/false,
                               /*clearExtraSpace=*/true,
                               /*avoidReallocating=*/false);
  calibration_capture_.clear();
  calibration_click_pos_ = (int)(sr * 0.25);  // 250 ms of noise-floor lead-in
  calibration_write_pos_.store(0);
  calibration_input_channel_ = -1;
  measured_latency_samples_.store(-1);  // fall back to reported until done

  juce::Logger::writeToLog(
      "AudioEngine: Latency calibration started (capture " +
      juce::String(capture_len) + " samples, click at " +
      juce::String(calibration_click_pos_) + ")");

  calibration_phase_.store((int)CalibrationPhase::Capturing);
  return true;
}

juce::var AudioEngine::getLatencyCalibration() {
  const double sr = cached_sample_rate_.load();

  // Run onset detection once, on the message thread, when capture is done.
  if (calibration_phase_.load() == (int)CalibrationPhase::Done &&
      measured_latency_samples_.load() < 0) {
    const int len = calibration_capture_.getNumSamples();
    const int click = calibration_click_pos_;

    // Per channel: noise floor from the lead-in, peak and onset after the
    // click. A channel counts when its response is well above its own
    // floor. The EARLIEST onset wins: a patch cable beats any acoustic
    // path to a mic (air only adds delay), so the run needs no setting
    // saying which input the cable is in.
    int best_channel = -1;
    int best_onset = len;
    float best_peak = 0.0f, best_floor = 0.0f;
    for (int ch = 0; ch < calibration_capture_.getNumChannels(); ++ch) {
      const float* data = calibration_capture_.getReadPointer(ch);
      float floor_level = 0.0f;
      for (int i = 0; i < click; ++i)
        floor_level = std::max(floor_level, std::abs(data[i]));
      float peak = 0.0f;
      for (int i = click; i < len; ++i)
        peak = std::max(peak, std::abs(data[i]));
      if (peak < std::max(0.005f, floor_level * 4.0f)) continue;
      const float threshold = std::max(floor_level * 4.0f, peak * 0.3f);
      for (int i = click; i < len; ++i) {
        if (std::abs(data[i]) >= threshold) {
          if (i < best_onset) {
            best_onset = i;
            best_channel = ch;
            best_peak = peak;
            best_floor = floor_level;
          }
          break;
        }
      }
    }

    if (best_channel < 0) {
      calibration_phase_.store((int)CalibrationPhase::Failed);
      juce::Logger::writeToLog(
          "AudioEngine: Latency calibration FAILED - no loopback signal "
          "detected on any of " +
          juce::String(calibration_capture_.getNumChannels()) + " inputs");
      // A run that measured nothing changes nothing: the value stored
      // for this device (none, if it was never calibrated) is in force.
      restoreCalibrationForCurrentDevice();
    } else {
      calibration_input_channel_ = best_channel;
      measured_latency_samples_.store(best_onset - click);
      juce::Logger::writeToLog(
          "AudioEngine: Latency calibration DONE - round trip = " +
          juce::String(measured_latency_samples_.load()) + " samples (" +
          juce::String(measured_latency_samples_.load() / sr * 1000.0, 2) +
          " ms) on input " + juce::String(best_channel + 1) +
          " (peak=" + juce::String(best_peak) +
          ", floor=" + juce::String(best_floor) + ")");
      persistCalibration(measured_latency_samples_.load());
    }
  }

  juce::DynamicObject::Ptr result = new juce::DynamicObject();
  const int phase = calibration_phase_.load();
  const char* phase_name = phase == (int)CalibrationPhase::Capturing
                               ? "capturing"
                           : phase == (int)CalibrationPhase::Done   ? "done"
                           : phase == (int)CalibrationPhase::Failed ? "failed"
                                                                    : "idle";
  const int64_t measured = measured_latency_samples_.load();
  result->setProperty("phase", phase_name);
  result->setProperty("roundTripSamples", (double)measured);
  result->setProperty("roundTripMs",
                      measured >= 0 ? measured / sr * 1000.0 : -1.0);
  result->setProperty("calibrated", measured >= 0);
  // The input the last run measured on (active index), -1 for none.
  result->setProperty("inputChannel", calibration_input_channel_);
  return juce::var(result.get());
}

void AudioEngine::audioDeviceAboutToStart(juce::AudioIODevice* device) {
  // No block is in flight (the file header): audio-thread state may be
  // reset and sized here. The xrun detector's gap reference restarts, so
  // a re-attach after a bounce does not read the detachment as a gap,
  // and the live MIDI buffer is reserved for the most one drain can
  // deliver, so the callback never grows it.
  last_entry_ticks_ = 0;
  largest_block_samples_.store(0);
  live_midi_buffer_.ensureSize(celestrian::engine_internal::kLiveMidiDrainBytes);
  slice_midi_buffer_.ensureSize(celestrian::engine_internal::kLiveMidiDrainBytes);
  if (device) {
    cached_input_latency_.store(device->getInputLatencyInSamples());
    cached_output_latency_.store(device->getOutputLatencyInSamples());
    cached_sample_rate_.store(device->getCurrentSampleRate());

    // The racks follow the device's rate HERE, the one moment no
    // callback can be running them: a slot prepared at another rate
    // reallocates what its process reads (the echo lines, the reverb's
    // combs, a plugin's prepareToPlay). Every prepare after this meets
    // a slot never prepared or one already at the rate
    // (dsp::FxSlot::prepare).
    if (const double rate = device->getCurrentSampleRate(); rate > 0.0) {
      car_check_.prepare(rate);
      forEachNode(*root_node, [rate](celestrian::AudioNode& node) {
        node.fxChain()->followRate(rate);
        node.fxScope().followRate(rate);
        if (auto* clip = dynamic_cast<celestrian::ClipNode*>(&node)) {
          clip->followRateWhileEmpty(rate);
        }
      });
    }

    // Latency self-report (docs/performance.md §6.3): if the reported
    // latencies are zero, recording compensation is a no-op and empirical
    // calibration is the only trustworthy source.
    juce::Logger::writeToLog(
        "AudioEngine: Device started: '" + device->getName() +
        "' sr=" + juce::String(device->getCurrentSampleRate()) +
        " block=" + juce::String(device->getCurrentBufferSizeSamples()) +
        " inLatency=" + juce::String(device->getInputLatencyInSamples()) +
        " outLatency=" + juce::String(device->getOutputLatencyInSamples()));

    // A calibration is only valid for the exact device configuration it
    // was measured on.
    current_device_key_ = device->getName() + "|" +
                          juce::String(device->getCurrentSampleRate()) + "|" +
                          juce::String(device->getCurrentBufferSizeSamples());
    restoreCalibrationForCurrentDevice();
  }
}

// --- Calibration persistence (docs/performance.md §7) ---

juce::File AudioEngine::appDataFile(const juce::File& override_file,
                                    const juce::String& file_name) {
  if (override_file != juce::File()) return override_file;
  return juce::File::getSpecialLocation(
             juce::File::userApplicationDataDirectory)
      .getChildFile("Celestrian")
      .getChildFile(file_name);
}

juce::File AudioEngine::calibrationFile() const {
  return appDataFile(calibration_file_override_, "calibration.json");
}

void AudioEngine::setCalibrationFile(const juce::File& file) {
  calibration_file_override_ = file;
}

void AudioEngine::persistCalibration(int64_t samples) {
  // No device key means no device ever started (unit tests) — a value
  // measured there is not attributable to hardware, so don't store it.
  if (current_device_key_.isEmpty() || samples < 0) return;

  auto file = calibrationFile();
  juce::var root;
  if (file.existsAsFile()) {
    root = juce::JSON::parse(file.loadFileAsString());
  }
  if (root.getDynamicObject() == nullptr) {
    root = juce::var(new juce::DynamicObject());
  }
  root.getDynamicObject()->setProperty(current_device_key_, (double)samples);

  file.getParentDirectory().createDirectory();
  celestrian::session_io::writeTextAtomically(file,
                                              juce::JSON::toString(root, true));

  juce::Logger::writeToLog("AudioEngine: Calibration persisted for '" +
                           current_device_key_ + "' (" + juce::String(samples) +
                           " samples) -> " + file.getFullPathName());
}

void AudioEngine::restoreCalibrationForCurrentDevice() {
  int64_t restored = -1;

  auto file = calibrationFile();
  if (current_device_key_.isNotEmpty() && file.existsAsFile()) {
    auto root = juce::JSON::parse(file.loadFileAsString());
    if (auto* obj = root.getDynamicObject()) {
      if (obj->hasProperty(current_device_key_)) {
        restored = (int64_t)(double)obj->getProperty(current_device_key_);
      }
    }
  }

  // Found -> use the empirical value from a previous session. Not found ->
  // reset: a value measured on a different device config must not carry
  // over (that would be silently wrong compensation). The active input from
  // a prior run does not carry over either.
  calibration_input_channel_ = -1;
  measured_latency_samples_.store(restored);

  if (restored >= 0) {
    juce::Logger::writeToLog(
        "AudioEngine: Calibration restored for '" + current_device_key_ +
        "': " + juce::String(restored) + " samples (" +
        juce::String(restored / cached_sample_rate_.load() * 1000.0, 2) +
        " ms)");
  } else {
    juce::Logger::writeToLog(
        "AudioEngine: No stored calibration for '" + current_device_key_ +
        "' - using device-reported latencies until calibrated.");
  }
}

void AudioEngine::audioDeviceStopped() {
  auto finish = [this] {
    // No block is in flight and none follows (the file header):
    // everything pending is safe to free.
    flushGraveyard();
    // A device stop is a closing edge for every instrument (docs/vst3.md
    // §11): no block can carry the sound-off now, so each MIDI clip sends
    // its pair at the first block the device runs again.
    forEachClip(*root_node,
                [](celestrian::ClipNode& clip) { clip.requestMidiSoundOff(); });
  };
  // CoreAudio / WASAPI device-unplug notifications can fire off the message
  // thread; flushGraveyard (which destroys hosted plugins) and the tree walk
  // over owned children must run on the message thread.
  auto* mm = juce::MessageManager::getInstanceWithoutCreating();
  if (mm == nullptr || mm->isThisTheMessageThread()) {
    finish();
  } else {
    std::weak_ptr<bool> alive = lifetimeToken();
    juce::MessageManager::callAsync([alive, finish = std::move(finish)] {
      if (!alive.expired()) finish();
    });
  }
}
