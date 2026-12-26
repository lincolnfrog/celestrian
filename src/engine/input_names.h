#pragma once

// InputNames: the user's own labels for a device's input channels
// (docs/performance.md §4.1). Some drivers name channels usefully (ASIO:
// "Analog 3", "ADAT 5"); others do not (PipeWire's JACK on Linux:
// "capture_AUX0".."capture_AUX21"), and no layer below knows which jack
// is which. So the labels are the user's data, persisted per device in
// input_names.json beside the device setup, never compiled in.
//
// Keyed by device ("type|device") and then by the driver's channel name,
// not its index: a label stays on its channel when other channels are
// enabled or the driver reorders them. Message thread only.

#include <juce_core/juce_core.h>

#include <map>

namespace celestrian {

class InputNames {
 public:
  explicit InputNames(juce::File file) : file_(std::move(file)) {}

  /** The key a device's labels are stored under. */
  static juce::String deviceKey(const juce::String& type,
                                const juce::String& device) {
    return type + "|" + device;
  }

  /** All user labels stored for `device_key` (driver channel -> label), read
   * in a single file load. */
  std::map<juce::String, juce::String> labelsForDevice(
      const juce::String& device_key) const;

  /** The user's label for `channel` on `device_key`, or "" if none. */
  juce::String label(const juce::String& device_key,
                     const juce::String& channel) const;

  /** Sets (trimmed) or, when `label` is blank, clears the label and
   * persists. Returns false if nothing changed or the write failed. */
  bool setLabel(const juce::String& device_key, const juce::String& channel,
                const juce::String& label);

  const juce::File& file() const { return file_; }

 private:
  juce::var load() const;

  juce::File file_;
};

}  // namespace celestrian
