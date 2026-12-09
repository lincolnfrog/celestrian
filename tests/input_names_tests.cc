/**
 * Input Names (docs/performance.md §4.1)
 *
 * The user's labels for a device's input channels: stored per device and
 * per driver channel name, cleared by a blank label, and never shared
 * between devices.
 */

#include <juce_core/juce_core.h>

#include "../src/engine/input_names.h"
#include "test_utils.h"

using celestrian::InputNames;

namespace {

juce::File freshNamesFile(const juce::String& name) {
  return celestrian::test_utils::freshTempDir("input_names_" + name)
      .getChildFile("input_names.json");
}

}  // namespace

class InputNamesTests : public juce::UnitTest {
 public:
  InputNamesTests() : juce::UnitTest("Input Names (performance.md 4.1)") {}

  void runTest() override {
    const auto motu = InputNames::deviceKey("JACK", "Box A");
    const auto other = InputNames::deviceKey("ALSA", "Box A");

    beginTest("No file: every channel is unlabelled");
    {
      InputNames names(freshNamesFile("none"));
      expectEquals(names.label(motu, "capture_AUX0"), juce::String());
    }

    beginTest("A label persists and is read back by a fresh reader");
    {
      const auto file = freshNamesFile("persist");
      InputNames names(file);
      expect(names.setLabel(motu, "capture_AUX0", "  Mic 1 "));
      expectEquals(names.label(motu, "capture_AUX0"), juce::String("Mic 1"));
      InputNames again(file);
      expectEquals(again.label(motu, "capture_AUX0"), juce::String("Mic 1"));
      expectEquals(again.label(motu, "capture_AUX1"), juce::String());
    }

    beginTest("Labels are per device: same name under another type is apart");
    {
      InputNames names(freshNamesFile("per_device"));
      expect(names.setLabel(motu, "capture_AUX0", "Kick"));
      expectEquals(names.label(other, "capture_AUX0"), juce::String());
    }

    beginTest("Setting the same label again changes nothing");
    {
      InputNames names(freshNamesFile("same"));
      expect(names.setLabel(motu, "capture_AUX2", "Snare"));
      expect(!names.setLabel(motu, "capture_AUX2", "Snare"));
    }

    beginTest("A blank label clears; the last one removes the device entry");
    {
      const auto file = freshNamesFile("clear");
      InputNames names(file);
      expect(names.setLabel(motu, "capture_AUX0", "Kick"));
      expect(names.setLabel(motu, "capture_AUX0", "   "));
      expectEquals(names.label(motu, "capture_AUX0"), juce::String());
      const auto root = juce::JSON::parse(file.loadFileAsString());
      expect(!root.getDynamicObject()->hasProperty(motu));
      expect(!names.setLabel(motu, "capture_AUX0", ""));
    }

    beginTest("An empty device key or channel is refused");
    {
      InputNames names(freshNamesFile("refused"));
      expect(!names.setLabel("", "capture_AUX0", "Kick"));
      expect(!names.setLabel(motu, "", "Kick"));
    }

    beginTest("labelsForDevice reads all labels for one device at once");
    {
      InputNames names(freshNamesFile("batch"));
      expect(names.setLabel(motu, "capture_AUX0", "Kick"));
      expect(names.setLabel(motu, "capture_AUX1", "Snare"));
      expect(names.setLabel(other, "capture_AUX0", "Other"));
      const auto map = names.labelsForDevice(motu);
      expectEquals((int)map.size(), 2);
      expectEquals(map.at("capture_AUX0"), juce::String("Kick"));
      expectEquals(map.at("capture_AUX1"), juce::String("Snare"));
      expect(names.labelsForDevice("missing|dev").empty());
    }
  }
};

static InputNamesTests inputNamesTests;
