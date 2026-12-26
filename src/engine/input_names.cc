#include "input_names.h"

#include "../session_io.h"

namespace celestrian {

juce::var InputNames::load() const {
  if (!file_.existsAsFile()) return {};
  return juce::JSON::parse(file_.loadFileAsString());
}

std::map<juce::String, juce::String> InputNames::labelsForDevice(
    const juce::String& device_key) const {
  std::map<juce::String, juce::String> out;
  const juce::var root = load();
  const juce::var device = root.getProperty(device_key, {});
  if (auto* obj = device.getDynamicObject()) {
    for (const auto& entry : obj->getProperties()) {
      const juce::String val = entry.value.toString();
      if (val.isNotEmpty()) out[entry.name.toString()] = val;
    }
  }
  return out;
}

juce::String InputNames::label(const juce::String& device_key,
                               const juce::String& channel) const {
  const juce::var root = load();
  const juce::var device = root.getProperty(device_key, {});
  return device.getProperty(channel, {}).toString();
}

bool InputNames::setLabel(const juce::String& device_key,
                          const juce::String& channel,
                          const juce::String& label) {
  if (device_key.isEmpty() || channel.isEmpty()) return false;
  const juce::String trimmed = label.trim();

  juce::var root = load();
  if (root.getDynamicObject() == nullptr)
    root = juce::var(new juce::DynamicObject());
  juce::var device = root.getProperty(device_key, {});
  if (device.getDynamicObject() == nullptr)
    device = juce::var(new juce::DynamicObject());

  auto* channels = device.getDynamicObject();
  if (channels->getProperty(channel).toString() == trimmed) return false;
  if (trimmed.isEmpty())
    channels->removeProperty(channel);
  else
    channels->setProperty(channel, trimmed);

  auto* devices = root.getDynamicObject();
  if (channels->getProperties().isEmpty())
    devices->removeProperty(device_key);
  else
    devices->setProperty(device_key, device);

  file_.getParentDirectory().createDirectory();
  return session_io::writeTextAtomically(file_,
                                         juce::JSON::toString(root, false));
}

}  // namespace celestrian
