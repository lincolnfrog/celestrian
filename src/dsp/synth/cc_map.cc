#include "cc_map.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace celestrian::dsp::synth {

namespace {
using juce::String;
using juce::var;

constexpr const char* kMapSchema = "celestrian.synth_controls.v1";

constexpr const char* kModeNames[(size_t)EncoderMode::Count] = {
    "absolute", "around_64", "around_0", "around_16"};

/** Controls that are the player's, not the map's: the mod wheel, the
 * pedal, and the channel mode messages. */
bool isPlayers(int cc) { return cc == 1 || cc == 64 || cc >= 120; }

/** How far a relative control turned, in clicks; 99 when `v` is nothing
 * such a control sends. */
int clicksOf(EncoderMode mode, int v) {
  switch (mode) {
    case EncoderMode::Around64:
      return std::abs(v - 64) <= 12 ? v - 64 : 99;
    case EncoderMode::Around0:
      return v <= 12 ? v : v >= 116 ? v - 128 : 99;
    case EncoderMode::Around16:
      return std::abs(v - 16) <= 12 ? v - 16 : 99;
    default:
      return 99;
  }
}

/** A channel message as a source. False for what no control sends. */
bool sourceOf(const juce::uint8* bytes, int size, ControlSource& out) {
  if (size < 3) return false;
  const int status = bytes[0] & 0xF0;
  if (status != 0xB0 && status != 0x90 && status != 0x80) return false;
  out = {status != 0xB0, (bytes[0] & 0x0F) + 1, bytes[1] & 0x7F};
  return true;
}
}  // namespace

// ===== The targets =====

const std::vector<ControlTarget>& controlTargets() {
  static const std::vector<ControlTarget> all = {
      {"m0", false},          {"m1", false},         {"m2", false},
      {"m3", false},          {"m4", false},         {"m5", false},
      {"m6", false},          {"m7", false},         {"level", false},
      {"arp_div", false},     {"arp_pat", false},    {"arp_gate", false},
      {"arp_density", false}, {"arp_swing", false},  {"arp_rotate", false},
      {"arp_octaves", false}, {"arp_mutate", false}, {"arp_loop", false},
      {"sound1", true},       {"sound2", true},      {"sound3", true},
      {"sound4", true},       {"sound5", true},      {"sound6", true},
      {"sound7", true},       {"sound8", true},      {"arp_on", true},
      {"arp_latch", true},    {"reseed", true},      {"mutate", true},
      {"back", true},         {"forward", true},     {"mono", true},
  };
  return all;
}

int controlTargetNamed(const String& key) {
  const auto& all = controlTargets();
  for (size_t i = 0; i < all.size(); ++i)
    if (key == all[i].key) return (int)i;
  return -1;
}

String ControlSource::label() const {
  return (note ? "Pad " : "CC ") + String(number);
}

// ===== The map =====

ControlMap::ControlMap() { reset(); }

void ControlMap::reset() {
  struct Row {
    int number;
    const char* target;
  };
  // The KeyLab 88 mkII's own map, as it leaves the factory: nine knobs,
  // nine faders (channel 1 unless the player moved it, so any), and
  // sixteen pads that play notes on channel 10.
  static constexpr Row kControls[] = {
      {74, "m0"},        {71, "m1"},          {76, "m2"},
      {77, "m3"},        {93, "m4"},          {18, "m5"},
      {19, "m6"},        {16, "m7"},          {17, "arp_rotate"},
      {73, "arp_div"},   {75, "arp_gate"},    {79, "arp_density"},
      {72, "arp_swing"}, {80, "arp_octaves"}, {81, "arp_mutate"},
      {82, "arp_loop"},  {83, "arp_pat"},     {85, "level"},
  };
  static constexpr Row kPads[] = {
      {36, "sound1"}, {37, "sound2"},    {38, "sound3"}, {39, "sound4"},
      {40, "sound5"}, {41, "sound6"},    {42, "sound7"}, {43, "sound8"},
      {44, "arp_on"}, {45, "arp_latch"}, {46, "reseed"}, {47, "mutate"},
      {48, "back"},   {49, "mono"},
  };
  bindings_.clear();
  const auto add = [this](bool note, int channel, const Row& row) {
    ControlBinding b;
    b.source = {note, channel, row.number};
    b.target = controlTargetNamed(row.target);
    jassert(b.target >= 0);
    bindings_.push_back(b);
  };
  for (const auto& row : kControls) add(false, 0, row);
  for (const auto& row : kPads) add(true, 10, row);
  publishRoutes();
}

void ControlMap::publishRoutes() {
  std::array<uint64_t, (size_t)kWords> bits{};
  for (const auto& b : bindings_) {
    for (int ch = 1; ch <= 16; ++ch) {
      if (b.source.channel != 0 && b.source.channel != ch) continue;
      const int at =
          (b.source.note ? 2048 : 0) + (ch - 1) * 128 + b.source.number;
      bits[(size_t)(at / 64)] |= uint64_t{1} << (at % 64);
    }
  }
  for (size_t i = 0; i < bits.size(); ++i)
    routes_[i].store(bits[i], std::memory_order_relaxed);
}

bool ControlMap::takes(const juce::uint8* bytes, int size) const {
  if (!live_.load(std::memory_order_relaxed)) return false;
  ControlSource s;
  if (!sourceOf(bytes, size, s)) return false;
  if (!s.note && isPlayers(s.number)) return false;
  // (Acquire: whoever sees a lesson over sees the route it made.)
  const int learning = learning_.load(std::memory_order_acquire);
  if (learning != kNotLearning && !s.note) return true;
  // Only a press is learned: the release of a key held since before
  // belongs to the instrument.
  if (learning == kLearnAny && (bytes[0] & 0xF0) == 0x90 && bytes[2] > 0)
    return true;
  const int at = (s.note ? 2048 : 0) + (s.channel - 1) * 128 + s.number;
  return (routes_[(size_t)(at / 64)].load(std::memory_order_relaxed) >>
              (at % 64) &
          1) != 0;
}

const ControlBinding* ControlMap::bindingOf(int target) const {
  for (const auto& b : bindings_)
    if (b.target == target) return &b;
  return nullptr;
}

void ControlMap::bind(ControlBinding binding) {
  std::erase_if(bindings_, [&](const ControlBinding& b) {
    return b.target == binding.target || b.source.matches(binding.source);
  });
  bindings_.push_back(binding);
  publishRoutes();
}

void ControlMap::learn(int target) {
  const bool known = target >= 0 && target < (int)controlTargets().size();
  learning_target_ = known ? target : -1;
  learning_.store(!known                                    ? kNotLearning
                  : controlTargets()[(size_t)target].button ? kLearnAny
                                                            : kLearnCc);
}

bool ControlMap::clear(int target) {
  const auto gone = std::erase_if(
      bindings_, [&](const ControlBinding& b) { return b.target == target; });
  publishRoutes();
  return gone > 0;
}

// ===== A control moves =====

bool ControlMap::findMode(ControlBinding& b, int value) {
  const int last = std::exchange(b.last, value);
  b.running = value == last ? b.running + 1 : 1;
  if (b.mode != EncoderMode::Absolute) {
    // Further than any encoder turns in one message: it is a place.
    if (clicksOf(b.mode, value) != 99) return false;
    b.mode = EncoderMode::Absolute;
    b.left = -1.0f;  // it holds nothing yet
    b.ruled_out = ~0;
    return true;
  }
  // An absolute control does not send one value twice running; a relative
  // one turned slowly does nothing else. But a fader can be read twice (a
  // keyboard with two ports, a controller that says all it has), so a
  // control that has shown a mode to be wrong has to insist. And it may
  // rest against its end, 127, which is a click down of the mode around 0:
  // only one that has never been anywhere else is believed there.
  constexpr int kTwice = 2, kInsists = 6;
  for (auto mode :
       {EncoderMode::Around64, EncoderMode::Around0, EncoderMode::Around16}) {
    const int c = clicksOf(mode, value);
    const int bit = 1 << (int)mode;
    if (c == 99) b.ruled_out |= bit;
    if (c == 0 || std::abs(c) > 3) continue;
    const bool out = (b.ruled_out & bit) != 0;
    if (value == 127 && out) continue;
    if (b.running < (out ? kInsists : value == 127 ? kTwice + 1 : kTwice))
      continue;
    b.mode = mode;
    b.left = -1.0f;
    return true;
  }
  return false;
}

bool ControlMap::holds(const ControlBinding& b, float place) {
  return b.left >= 0.0f && std::abs(b.left - place) < 1.0e-4f;
}

bool ControlMap::handle(const juce::uint8* bytes, int size,
                        ControlSurface* surface) {
  ControlSource s;
  if (!sourceOf(bytes, size, s)) return false;
  const int value = (bytes[0] & 0xF0) == 0x80 ? 0 : bytes[2] & 0x7F;

  if (learning_target_ >= 0) {
    const bool button = controlTargets()[(size_t)learning_target_].button;
    // A button is learned from a press: of a CC, the upper half.
    if (button ? value < (s.note ? 1 : 64) : s.note) return false;
    ControlBinding b;
    b.source = s;
    b.target = learning_target_;
    b.last = value;
    b.running = 1;
    if (!button) b.hand = (float)value / 127.0f;
    bind(b);
    learn(-1);
    return true;  // the gesture that teaches does not play
  }

  const auto it = std::find_if(
      bindings_.begin(), bindings_.end(),
      [&](const ControlBinding& b) { return b.source.matches(s); });
  if (it == bindings_.end()) return false;
  ControlBinding& b = *it;

  if (controlTargets()[(size_t)b.target].button) {
    // A pad that plays a note is pressed by any note-on; one that sends
    // a CC, by the upper half of its travel.
    const bool down = s.note ? value > 0 : value >= 64;
    const bool was = b.last > 0;
    b.last = down ? 1 : 0;
    if (down && (s.note || !was) && surface != nullptr)
      surface->press(b.target);
    return false;
  }

  const bool changed = findMode(b, value);
  if (surface == nullptr) {
    if (b.mode == EncoderMode::Absolute) b.hand = (float)value / 127.0f;
    b.left = -1.0f;
    return changed;
  }
  const float now = surface->place(b.target);
  if (b.mode != EncoderMode::Absolute) {
    // A dial that goes in steps hides the turns between them.
    const float from = holds(b, now) ? b.fine : now;
    b.hand = -1.0f;
    b.fine =
        std::clamp(from + (float)clicksOf(b.mode, value) / kClicks, 0.0f, 1.0f);
    surface->turnTo(b.target, b.fine);
  } else {
    const float to = (float)value / 127.0f;
    const float from = std::exchange(b.hand, to);
    const bool passed = from >= 0.0f && (from - now) * (to - now) <= 0.0f;
    if (!holds(b, now) && !passed && std::abs(to - now) > kNear) {
      // Moved without this dial: nor does it hold the one it left, on
      // another track, where that stood.
      b.left = -1.0f;
      return changed;
    }
    surface->turnTo(b.target, to);
  }
  b.left = surface->place(b.target);
  return changed;
}

std::optional<float> ControlMap::waiting(const ControlBinding& b,
                                         const ControlSurface& surface) const {
  if (b.mode != EncoderMode::Absolute || b.hand < 0.0f ||
      controlTargets()[(size_t)b.target].button)
    return std::nullopt;
  const float now = surface.place(b.target);
  if (holds(b, now) || std::abs(b.hand - now) <= kNear) return std::nullopt;
  return b.hand;
}

// ===== The file =====

var ControlMap::toVar() const {
  juce::Array<var> list;
  for (const auto& b : bindings_) {
    auto* o = new juce::DynamicObject();
    o->setProperty("target", controlTargets()[(size_t)b.target].key);
    o->setProperty(b.source.note ? "note" : "cc", b.source.number);
    if (b.source.channel != 0) o->setProperty("channel", b.source.channel);
    if (b.mode != EncoderMode::Absolute)
      o->setProperty("mode", kModeNames[(size_t)b.mode]);
    list.add(var(o));
  }
  auto* o = new juce::DynamicObject();
  o->setProperty("schema", kMapSchema);
  o->setProperty("controls", list);
  return var(o);
}

bool ControlMap::fromVar(const var& json) {
  const auto* list = json["controls"].getArray();
  if (json["schema"].toString() != kMapSchema || list == nullptr) return false;
  bindings_.clear();
  for (const auto& entry : *list) {
    ControlBinding b;
    b.target = controlTargetNamed(entry["target"].toString());
    b.source.note = entry.hasProperty("note");
    const var number = entry[b.source.note ? "note" : "cc"];
    b.source.number = number.isInt() ? (int)number : -1;
    b.source.channel = juce::jlimit(0, 16, (int)entry["channel"]);
    for (size_t m = 0; m < std::size(kModeNames); ++m)
      if (entry["mode"].toString() == kModeNames[m]) b.mode = (EncoderMode)m;
    if (b.target < 0 || b.source.number < 0 || b.source.number > 127 ||
        (!b.source.note && isPlayers(b.source.number)) ||
        (b.source.note && !controlTargets()[(size_t)b.target].button))
      continue;
    bind(b);
  }
  publishRoutes();
  return true;
}

}  // namespace celestrian::dsp::synth
