#include "recipe_compiler.h"

#include <cmath>

#include "calibrate.h"
#include "materials.h"
#include "q_arp.h"

namespace celestrian::dsp::synth {

namespace {
using juce::String;
using juce::var;

const ChoiceInfo* choicesOf(ParamId p) {
  for (const auto& c : kChoices)
    if (c.param == p) return &c;
  return nullptr;
}

/** A finite number, or nothing. */
bool numberOf(const var& v, float& out) {
  if (!(v.isDouble() || v.isInt() || v.isInt64() || v.isBool())) return false;
  const double d = (double)v;
  if (!std::isfinite(d)) return false;
  out = (float)juce::jlimit(-1.0e9, 1.0e9, d);
  return true;
}

constexpr std::array<const char*, (size_t)ArpPattern::Count> kPatternNames = {
    "up", "down", "updown", "played", "chord", "turing"};

struct Compiler {
  juce::StringArray warnings;

  void warn(const String& text) {
    if (warnings.size() < 40) warnings.add(text);
  }

  void base(const var& json, std::array<float, kParamCount>& out,
            const String& where) {
    auto* o = json.getDynamicObject();
    if (o == nullptr) {
      if (!json.isVoid()) warn(where + ": expected an object");
      return;
    }
    for (const auto& entry : o->getProperties()) {
      const String key = entry.name.toString();
      const ParamId p = paramNamed(key);
      if (p == kParamCount) {
        warn(where + "." + key + ": unknown, skipped");
        continue;
      }
      float v = 0.0f;
      const ChoiceInfo* choices = choicesOf(p);
      if (choices != nullptr && entry.value.isString()) {
        int hit = -1;
        for (int i = 0; i < choices->count; ++i)
          if (entry.value.toString().equalsIgnoreCase(
                  choices->names[(size_t)i]))
            hit = i;
        if (hit < 0) {
          warn(where + "." + key + ": no choice \"" + entry.value.toString() +
               "\", skipped");
          continue;
        }
        v = (float)hit;
      } else if (!numberOf(entry.value, v)) {
        warn(where + "." + key + ": not a number, skipped");
        continue;
      }
      if (kParams[p].unit == Unit::Whole) v = std::round(v);
      out[p] = clampParam(p, v);
      if (out[p] != v)
        warn(where + "." + key + ": " + String(v) + " held to " +
             String(out[p]));
    }
  }

  void macros(const var& json, SynthRecipe& r) {
    auto* list = json.getArray();
    if (list == nullptr) {
      if (!json.isVoid()) warn("macros: expected a list");
      return;
    }
    if (list->size() > kMacroCount) warn("macros: only the first 8 are used");
    for (int m = 0; m < std::min(list->size(), kMacroCount); ++m) {
      const var& entry = list->getReference(m);
      const String where = "macros[" + String(m) + "]";
      if (entry.getDynamicObject() == nullptr) {
        warn(where + ": expected an object, kept as it was");
        continue;
      }
      MacroDef& def = r.macros[(size_t)m];
      if (entry.hasProperty("label"))
        copyText(def.label,
                 entry["label"].toString().substring(0, 15).toRawUTF8());
      float v = 0.0f;
      if (entry.hasProperty("default")) {
        if (numberOf(entry["default"], v))
          def.default_value = juce::jlimit(0.0f, 1.0f, v);
        else
          warn(where + ".default: not a number, skipped");
      }
      auto* targets = entry["targets"].getArray();
      if (targets == nullptr) continue;
      if (targets->size() > kMacroTargets)
        warn(where + ".targets: only the first 4 are used");
      def.target_count = 0;
      for (int t = 0; t < std::min(targets->size(), kMacroTargets); ++t) {
        const var& target = targets->getReference(t);
        const String at = where + ".targets[" + String(t) + "]";
        MacroTarget out;
        out.param = paramNamed(target["param"].toString());
        if (out.param == kParamCount || choicesOf(out.param) != nullptr) {
          warn(at + ": \"" + target["param"].toString() +
               "\" cannot be turned, skipped");
          continue;
        }
        const String curve = target["curve"].toString();
        out.curve = curve == "exp"   ? Curve::Exp
                    : curve == "oct" ? Curve::Oct
                                     : Curve::Linear;
        if (curve.isNotEmpty() && curve != "exp" && curve != "oct" &&
            curve != "linear")
          warn(at + ".curve: \"" + curve + "\" read as linear");
        const float reach =
            out.curve == Curve::Oct
                ? 10.0f
                : kParams[out.param].max - kParams[out.param].min;
        if (numberOf(target["lo"], v)) out.lo = juce::jlimit(-reach, reach, v);
        if (numberOf(target["hi"], v)) out.hi = juce::jlimit(-reach, reach, v);
        def.targets[(size_t)def.target_count++] = out;
      }
    }
  }

  /** `trim_db` when `json` has one, else the measured level. */
  void trim(const var& json, SynthRecipe& r) {
    float v = 0.0f;
    if (json.hasProperty("trim_db") && numberOf(json["trim_db"], v)) {
      r.trim_db = juce::jlimit(-24.0f, 24.0f, v);
      return;
    }
    r.trim_db = calibratedTrimDb(r);
  }

  void arp(const var& json, RecipeBank& bank) {
    auto* o = json.getDynamicObject();
    if (o == nullptr) return;
    for (const auto& entry : o->getProperties()) {
      const String key = entry.name.toString();
      const var& value = entry.value;
      float v = 0.0f;
      const bool number = numberOf(value, v);
      if (key == "enabled" && number) {
        bank.arp.push_back({"arp_on", v != 0.0f ? 1.0f : 0.0f});
      } else if (key == "latch" && number) {
        bank.arp.push_back({"arp_latch", v != 0.0f ? 1.0f : 0.0f});
      } else if (key == "division") {
        // "1/8", "Q/8" or 8.
        const int steps = value.isString()
                              ? value.toString()
                                    .fromLastOccurrenceOf("/", false, false)
                                    .getIntValue()
                              : (int)v;
        int hit = -1;
        for (size_t i = 0; i < kArpDivisions.size(); ++i)
          if (kArpDivisions[i] == steps) hit = (int)i;
        if (hit >= 0)
          bank.arp.push_back({"arp_div", (float)hit});
        else
          warn("arp.division: no \"" + value.toString() + "\", skipped");
      } else if (key == "pattern") {
        int hit = -1;
        for (size_t i = 0; i < kPatternNames.size(); ++i)
          if (value.toString().equalsIgnoreCase(kPatternNames[i])) hit = (int)i;
        if (hit >= 0)
          bank.arp.push_back({"arp_pat", (float)hit});
        else
          warn("arp.pattern: no \"" + value.toString() + "\", skipped");
      } else if (key == "loop" && number) {
        // Bars, 1, 2 or 4: the dial is the power of two.
        bank.arp.push_back({"arp_loop", v >= 4.0f   ? 2.0f
                                        : v >= 2.0f ? 1.0f
                                                    : 0.0f});
      } else if (number &&
                 (key == "swing" || key == "density" || key == "gate" ||
                  key == "octaves" || key == "mutate" || key == "rotate" ||
                  key == "seed")) {
        bank.arp.push_back({"arp_" + key, v});  // the slot's table clamps
      } else {
        warn("arp." + key + ": skipped");
      }
    }
  }
};
}  // namespace

ParamId paramNamed(const String& key) {
  for (int p = 0; p < kParamCount; ++p)
    if (key == kParams[(size_t)p].key) return (ParamId)p;
  // The design's first spelling of it.
  if (key == "mod_to_pitch") return kModToPitch;
  return kParamCount;
}

CompileResult compileRecipe(const String& text) {
  var json;
  const juce::Result parsed = juce::JSON::parse(text, json);
  if (parsed.failed()) {
    CompileResult out;
    out.error = parsed.getErrorMessage();
    return out;
  }
  return compileRecipe(json);
}

CompileResult compileRecipe(const var& json) {
  CompileResult out;
  if (json.getDynamicObject() == nullptr) {
    out.error = "a recipe is a JSON object";
    return out;
  }
  const String schema = json["schema"].toString();
  if (schema.isNotEmpty() && schema != kRecipeSchema) {
    out.error = "schema \"" + schema + "\" is not " + kRecipeSchema;
    return out;
  }
  Compiler c;
  SynthRecipe& r = out.bank.recipe;
  setUniversalMacros(r);
  if (json.hasProperty("material")) {
    int hit = -1;
    for (int i = 0; i < kMaterialCount; ++i)
      if (json["material"].toString().equalsIgnoreCase(materialName(i)))
        hit = i;
    if (hit >= 0)
      r = material(hit);
    else
      c.warn("material: no \"" + json["material"].toString() + "\"");
  }
  if (json.hasProperty("name"))
    copyText(r.name, json["name"].toString().substring(0, 40).toRawUTF8());
  out.bank.mutated = (bool)json["mutated"];
  out.bank.notes = json["notes"].toString().substring(0, 2000);
  if (json.hasProperty("voice_mode")) {
    const String mode = json["voice_mode"].toString();
    if (mode != "poly" && mode != "mono")
      c.warn("voice_mode: \"" + mode + "\" is neither poly nor mono");
    else
      r.mono = mode == "mono";
  }
  c.base(json["base"], r.base, "base");
  c.macros(json["macros"], r);
  c.trim(json, r);
  c.arp(json["arp"], out.bank);

  if (auto* list = json["variations"].getArray()) {
    if (list->size() > kMaxVariations)
      c.warn("variations: only the first 8 are used");
    for (int i = 0; i < std::min(list->size(), kMaxVariations); ++i) {
      const var& entry = list->getReference(i);
      RecipeBank::Variation v{entry["name"].toString().substring(0, 40), r};
      if (v.name.isEmpty()) v.name = "Variation " + String(i + 1);
      c.base(entry["base_overrides"], v.recipe.base,
             "variations[" + String(i) + "].base_overrides");
      c.trim(entry, v.recipe);
      out.bank.variations.push_back(std::move(v));
    }
  }
  out.warnings = c.warnings;
  out.ok = true;
  return out;
}

namespace {
var valueVar(int p, float v) {
  if (const ChoiceInfo* choices = choicesOf((ParamId)p))
    return String(choices->names[(size_t)juce::jlimit(0, choices->count - 1,
                                                      (int)std::lround(v))]);
  if (kParams[(size_t)p].unit == Unit::Whole) return (int)std::lround(v);
  return v;
}
}  // namespace

var arpToVar(const SynthDials& dials) {
  const auto whole = [](const std::atomic<float>& a, int hi) {
    return juce::jlimit(0, hi, (int)std::lround(a.load()));
  };
  auto* o = new juce::DynamicObject();
  const var result(o);
  o->setProperty("enabled", dials.arp_on.load() >= 0.5f);
  o->setProperty("latch", dials.arp_latch.load() >= 0.5f);
  const int div = whole(dials.arp_div, (int)kArpDivisions.size() - 1);
  o->setProperty("division", "1/" + String(kArpDivisions[(size_t)div]));
  const int pattern = whole(dials.arp_pat, (int)kPatternNames.size() - 1);
  o->setProperty("pattern", kPatternNames[(size_t)pattern]);
  o->setProperty("gate", dials.arp_gate.load());
  o->setProperty("density", dials.arp_density.load());
  o->setProperty("swing", dials.arp_swing.load());
  o->setProperty("rotate", dials.arp_rotate.load());
  o->setProperty("octaves", dials.arp_octaves.load());
  o->setProperty("mutate", dials.arp_mutate.load());
  o->setProperty("loop", 1 << whole(dials.arp_loop, 2));
  o->setProperty("seed", dials.arp_seed.load());
  return result;
}

var recipeToVar(const RecipeBank& bank) {
  const SynthRecipe& r = bank.recipe;
  auto* o = new juce::DynamicObject();
  const var result(o);
  o->setProperty("schema", kRecipeSchema);
  o->setProperty("name", String::fromUTF8(r.name));
  if (bank.notes.isNotEmpty()) o->setProperty("notes", bank.notes);
  if (bank.mutated) o->setProperty("mutated", true);
  o->setProperty("voice_mode", r.mono ? "mono" : "poly");
  o->setProperty("trim_db", r.trim_db);
  auto* base = new juce::DynamicObject();
  for (int p = 0; p < kParamCount; ++p)
    base->setProperty(kParams[(size_t)p].key, valueVar(p, r.base[(size_t)p]));
  o->setProperty("base", var(base));
  juce::Array<var> macros;
  for (const auto& def : r.macros) {
    auto* m = new juce::DynamicObject();
    m->setProperty("label", String::fromUTF8(def.label));
    m->setProperty("default", def.default_value);
    juce::Array<var> targets;
    for (int t = 0; t < def.target_count; ++t) {
      const MacroTarget& target = def.targets[(size_t)t];
      auto* to = new juce::DynamicObject();
      to->setProperty("param", kParams[target.param].key);
      to->setProperty("lo", target.lo);
      to->setProperty("hi", target.hi);
      if (target.curve != Curve::Linear)
        to->setProperty("curve", target.curve == Curve::Oct ? "oct" : "exp");
      targets.add(var(to));
    }
    m->setProperty("targets", targets);
    macros.add(var(m));
  }
  o->setProperty("macros", macros);
  if (!bank.variations.empty()) {
    juce::Array<var> list;
    for (const auto& v : bank.variations) {
      auto* entry = new juce::DynamicObject();
      entry->setProperty("name", v.name);
      entry->setProperty("trim_db", v.recipe.trim_db);
      auto* overrides = new juce::DynamicObject();
      for (int p = 0; p < kParamCount; ++p)
        if (v.recipe.base[(size_t)p] != r.base[(size_t)p])
          overrides->setProperty(kParams[(size_t)p].key,
                                 valueVar(p, v.recipe.base[(size_t)p]));
      entry->setProperty("base_overrides", var(overrides));
      list.add(var(entry));
    }
    o->setProperty("variations", list);
  }
  return result;
}

}  // namespace celestrian::dsp::synth
