#include "master_report.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace celestrian::master_report {

namespace {
using dsp::kSilenceLufs;
using dsp::LoudnessReading;
using dsp::ToneBands;

// ===== THE THRESHOLDS (mastering.md §2a) =====
//
// The balance and the loudness range are judged against THE REFERENCE
// (master_report.h: kReferenceRange, kWideRangeLu). The rest are first
// tunings.
//
// Faults.
constexpr float kDcFault = 0.003f;        // about −50 dBFS of offset
constexpr double kMinRate = 44100.0;      // under it no distributor takes
constexpr int kMinBitDepth = 16;
// Warnings: dynamics.
constexpr float kSquashedDb = 8.0f;   // peaks this little over loudness
constexpr float kMonoLossLu = 3.0f;
constexpr double kHeadSilenceSeconds = 0.5;
// A level this close to a target is "as is".
constexpr float kAsIsDb = 0.05f;

/** A band's two warnings: over the reference's highest song, under its
 * lowest. `what` names the band for a person; a tail says what will be
 * heard, where that is worth saying. */
struct BandWords {
  const char* what;
  const char* over_code;
  const char* over_text;  // "… over the reference's <this>"
  const char* over_tail;
  const char* under_code;
  const char* under_text;
  const char* under_tail;
};
constexpr std::array<BandWords, ToneBands::kCount> kBandWords = {{
    {"Deep bass (under 80 Hz)", "sub-heavy", "heaviest song", "",
     "sub-thin", "lightest song", ""},
    {"Bass (80-300 Hz)", "bass-heavy", "heaviest song", "",
     "bass-thin", "lightest song", ": it may sound thin"},
    {"", "", "", "", "", "", ""},  // the mids: the anchor
    {"Presence (2-7 kHz)", "presence-high", "brightest song",
     ": it may sound harsh", "presence-low", "softest song",
     ": detail will be hard to hear"},
    {"Top end (over 7 kHz)", "air-high", "brightest song",
     ": it may sound sharp", "air-low", "darkest song",
     ": it may sound closed in"},
}};
const int kSub = 0, kLow = 1;
// Spotify's advice: −1 dBTP; −2 dBTP for a master louder than −14 LUFS
// (support.spotify.com, "Loudness normalization", read 2026-11-18).
constexpr float kLoudMasterLufs = -14.0f;
constexpr float kLoudMasterCeilingDbtp = -2.0f;

const int kPresence = 3;

constexpr int kReadChunk = 1 << 16;

juce::String db1(float x) { return juce::String(std::abs(x), 1); }

/** What a service does with a track QUIETER than its target. */
enum class Lift {
  ToHeadroom,  // lifts it until `lift_ceiling` of true peak is left (known)
  Maybe,       // may lift it, by no more than that (not confirmed)
  Never,       // leaves it quiet
};

/** A service's line. `lift_ceiling` is the true peak it will not lift a
 * quiet track past. */
ServiceLine serviceLine(const char* name, float target,
                        const LoudnessReading& r, float lift_ceiling,
                        Lift lift) {
  ServiceLine line;
  line.name = name;
  line.target = target;
  float change = target - r.integrated;
  if (change > 0.0f) {
    change = lift == Lift::Never
                 ? 0.0f
                 : std::max(0.0f, std::min(change, lift_ceiling - r.true_peak));
  }
  line.change = change;
  const juce::String at =
      juce::String(name) + " (" + juce::String((int)std::lround(target)) + " LUFS): ";
  if (change < -kAsIsDb) {
    line.text = at + "turned down " + db1(change) + " dB";
  } else if (change > kAsIsDb) {
    line.text = at + (lift == Lift::Maybe ? "may be turned up, at most "
                                          : "turned up ") +
                db1(change) + " dB";
  } else if (target - r.integrated > kAsIsDb) {
    line.text = at + "played as is, " + db1(target - r.integrated) +
                " dB quieter than its target";
  } else {
    line.text = at + "played as is";
  }
  return line;
}

juce::var findingsVar(const std::vector<Finding>& findings) {
  juce::Array<juce::var> out;
  for (const auto& f : findings) {
    juce::DynamicObject::Ptr o = new juce::DynamicObject();
    o->setProperty("code", f.code);
    o->setProperty("text", f.text);
    if (f.car) o->setProperty("car", true);
    out.add(juce::var(o.get()));
  }
  return juce::var(out);
}

double rounded(double x, int places) {
  const double scale = std::pow(10.0, places);
  return std::round(x * scale) / scale;
}
}  // namespace

Verdict judge(const LoudnessReading& r, const FileFacts& facts) {
  Verdict v;
  const bool read = r.integrated > kSilenceLufs;

  // ----- FAULTS: it damages the sound, or the file is refused.
  if (r.clipped > 0) {
    v.faults.push_back(
        {"clipped", juce::String(r.clipped) +
                        (r.clipped == 1 ? " clipped stretch" : " clipped stretches") +
                        " (samples stuck at full scale)"});
  }
  if (r.dc > kDcFault) {
    v.faults.push_back(
        {"dc", "DC offset: the waveform sits " +
                   juce::String(100.0f * r.dc, 1) + " % off centre"});
  }
  if (r.sample_rate > 0.0 && r.sample_rate < kMinRate) {
    v.faults.push_back({"rate", juce::String(r.sample_rate / 1000.0, 1) +
                                    " kHz: distributors want 44.1 kHz or more"});
  }
  if (facts.bit_depth > 0 && facts.bit_depth < kMinBitDepth) {
    v.faults.push_back({"depth", juce::String(facts.bit_depth) +
                                     "-bit: distributors want 16-bit or more"});
  }

  if (!read) {
    v.tier = v.faults.empty() ? "unread" : "fault";
    return v;
  }

  // ----- WARNINGS: it is not great.
  // The peak. Over full scale a player or a lossy encoder may clip it
  // (the reference itself runs to +0.4 dBTP, so this is no fault); under
  // that, the streaming ceiling, over which the lossy encode may distort.
  const bool loud_master = r.integrated > kLoudMasterLufs + 0.5f;
  const float ceiling = loud_master ? kLoudMasterCeilingDbtp : kCeilingDbtp;
  if (r.true_peak > kClipDbtp + kAsIsDb) {
    v.warnings.push_back(
        {"clip-peak", "True peak is +" + db1(r.true_peak) +
                          " dBTP, over full scale: a player or a lossy encoder may clip it"});
  } else if (r.true_peak > ceiling + kAsIsDb) {
    v.warnings.push_back(
        {"peak", "True peak " + juce::String(r.true_peak, 1) + " dBTP is over the " +
                     juce::String((int)ceiling) + " dBTP streaming ceiling" +
                     (loud_master ? " for a master this loud" : "") +
                     ": lossy encoding may distort it"});
  }
  // The balance: a band outside the range the reference's own songs
  // span, by how far it is outside.
  const auto over = [&](int b) {
    return r.balance_read ? r.band_db[(size_t)b] - kReferenceRange[(size_t)b].high
                          : 0.0f;
  };
  const auto under = [&](int b) {
    return r.balance_read ? kReferenceRange[(size_t)b].low - r.band_db[(size_t)b]
                          : 0.0f;
  };
  for (int b = 0; b < ToneBands::kCount; ++b) {
    if (b == ToneBands::kMid) continue;
    const BandWords& words = kBandWords[(size_t)b];
    if (over(b) > kAsIsDb) {
      v.warnings.push_back(
          {words.over_code, juce::String(words.what) + " is " + db1(over(b)) +
                                " dB over the reference's " + words.over_text +
                                words.over_tail});
    } else if (under(b) > kAsIsDb) {
      v.warnings.push_back(
          {words.under_code, juce::String(words.what) + " is " + db1(under(b)) +
                                 " dB under the reference's " + words.under_text +
                                 words.under_tail});
    }
  }
  if (r.peakToLoudness() < kSquashedDb) {
    v.warnings.push_back(
        {"squashed", "Squashed: the peaks stand only " + db1(r.peakToLoudness()) +
                         " dB over the loudness, so the punch is gone"});
  }
  const bool wide = r.range > kWideRangeLu + kAsIsDb;
  if (wide) {
    v.warnings.push_back(
        {"wide-range", "Quiet parts sit " + db1(r.range) +
                           " LU under the loud ones, wider than the reference's widest song: "
                           "hard to hear anywhere noisy"});
  }
  // The car's line: what a cabin and road noise make of the same
  // findings. A cabin lifts what is under about 80 Hz the most; road
  // noise sits over the quiet and the detailed. It speaks only when a
  // finding above does — how much SOONER a car should warn waits on the
  // owner's car (mastering.md §2a).
  juce::StringArray car;
  if (over(kSub) > kAsIsDb) {
    car.add("the deep bass will boom");
  } else if (over(kLow) > kAsIsDb) {
    car.add("the bass will dominate");
  }
  if (under(kPresence) > kAsIsDb) car.add("detail will sit under the road noise");
  if (wide) car.add("the quiet parts will vanish");
  if (r.mono_loss > kMonoLossLu) {
    v.warnings.push_back({"mono", "Loses " + db1(r.mono_loss) +
                                      " dB on a single speaker (phones, some clubs)"});
  }
  if (r.head_silence > kHeadSilenceSeconds) {
    v.warnings.push_back({"head-silence", juce::String(r.head_silence, 1) +
                                              " s of silence before the music starts"});
  }
  if (!car.isEmpty()) {
    v.warnings.push_back(
        {"car", "In a car: " + car.joinIntoString(", "), /*car=*/true});
  }

  // ----- INFORMATION: what each service does to the level. Spotify's
  // rule is its own published one (a quiet track is lifted only while
  // 1 dB of headroom is left). Apple Music's target and YouTube's, and
  // that YouTube only turns down, are from memory of their behaviour,
  // not from a page read here — and what Apple does with a quiet track
  // is not known, so its line says "may". Confirm before anything is
  // tuned to them.
  v.services.push_back(
      serviceLine("Spotify", -14.0f, r, -1.0f, Lift::ToHeadroom));
  v.services.push_back(serviceLine("Apple Music", -16.0f, r, 0.0f, Lift::Maybe));
  v.services.push_back(serviceLine("YouTube", -14.0f, r, 0.0f, Lift::Never));

  v.tier = !v.faults.empty() ? "fault" : !v.warnings.empty() ? "warn" : "good";
  return v;
}

juce::var toVar(const LoudnessReading& r, const FileFacts& facts) {
  const Verdict v = judge(r, facts);
  juce::DynamicObject::Ptr o = new juce::DynamicObject();
  o->setProperty("ok", true);
  o->setProperty("name", facts.name);
  o->setProperty("path", facts.path);
  o->setProperty("format", facts.format);
  o->setProperty("sampleRate", r.sample_rate);
  o->setProperty("channels", r.channels);
  o->setProperty("bitDepth", facts.bit_depth);
  o->setProperty("seconds", rounded(r.seconds(), 2));

  o->setProperty("integrated", rounded(r.integrated, 1));
  o->setProperty("momentaryMax", rounded(r.momentary_max, 1));
  o->setProperty("shortTermMax", rounded(r.short_term_max, 1));
  o->setProperty("range", rounded(r.range, 1));
  o->setProperty("truePeak", rounded(r.true_peak, 1));
  o->setProperty("samplePeak", rounded(r.sample_peak, 1));
  o->setProperty("peakToLoudness", rounded(r.peakToLoudness(), 1));

  o->setProperty("dc", rounded(r.dc, 4));
  o->setProperty("clipped", (double)r.clipped);
  o->setProperty("headSilence", rounded(r.head_silence, 2));
  o->setProperty("tailSilence", rounded(r.tail_silence, 2));
  o->setProperty("monoLoss", rounded(r.mono_loss, 1));

  o->setProperty("balanceRead", r.balance_read);
  juce::Array<juce::var> bands;
  for (int b = 0; b < ToneBands::kCount; ++b) {
    juce::DynamicObject::Ptr band = new juce::DynamicObject();
    band->setProperty("name", ToneBands::name(b));
    band->setProperty("db", rounded(r.band_db[(size_t)b], 1));
    bands.add(juce::var(band.get()));
  }
  o->setProperty("bands", bands);
  o->setProperty("lowEnd", rounded(r.low_end_db, 1));

  o->setProperty("tier", v.tier);
  o->setProperty("faults", findingsVar(v.faults));
  o->setProperty("warnings", findingsVar(v.warnings));
  juce::Array<juce::var> services;
  for (const auto& s : v.services) {
    juce::DynamicObject::Ptr line = new juce::DynamicObject();
    line->setProperty("name", s.name);
    line->setProperty("target", s.target);
    line->setProperty("change", rounded(s.change, 1));
    line->setProperty("text", s.text);
    services.add(juce::var(line.get()));
  }
  o->setProperty("services", services);
  return juce::var(o.get());
}

juce::var reportOfBuffer(const juce::AudioBuffer<float>& audio, int start,
                         int length, double sample_rate,
                         const FileFacts& facts) {
  dsp::LoudnessMeter meter(sample_rate);
  const int channels = audio.getNumChannels();
  if (channels > 0 && length > 0) {
    meter.process(audio.getReadPointer(0, start),
                  channels > 1 ? audio.getReadPointer(1, start) : nullptr,
                  length);
  }
  return toVar(meter.read(), facts);
}

juce::var reportOfFile(const juce::File& file) {
  juce::AudioFormatManager manager;
  manager.registerBasicFormats();
  std::unique_ptr<juce::AudioFormatReader> reader(
      manager.createReaderFor(file));
  if (reader == nullptr || reader->sampleRate <= 0.0 ||
      reader->numChannels == 0) {
    return juce::var(false);
  }
  const int channels = std::min(2, (int)reader->numChannels);
  dsp::LoudnessMeter meter(reader->sampleRate);
  juce::AudioBuffer<float> chunk(channels, kReadChunk);
  for (juce::int64 at = 0; at < reader->lengthInSamples; at += kReadChunk) {
    const int n = (int)std::min<juce::int64>(kReadChunk,
                                             reader->lengthInSamples - at);
    if (!reader->read(&chunk, 0, n, at, true, channels > 1)) {
      return juce::var(false);
    }
    meter.process(chunk.getReadPointer(0),
                  channels > 1 ? chunk.getReadPointer(1) : nullptr, n);
  }
  FileFacts facts;
  facts.name = file.getFileName();
  facts.path = file.getFullPathName();
  facts.bit_depth = (int)reader->bitsPerSample;
  facts.format = reader->getFormatName() + " " +
                 juce::String(facts.bit_depth) + "-bit" +
                 (reader->usesFloatingPointData ? " float " : " ") +
                 juce::String(reader->sampleRate / 1000.0, 1) + " kHz " +
                 (reader->numChannels == 1   ? "mono"
                  : reader->numChannels == 2 ? "stereo"
                                             : juce::String((int)reader->numChannels) +
                                                   " channels (first two read)");
  return toVar(meter.read(), facts);
}

juce::StringArray audioFilesIn(const juce::Array<juce::File>& picked) {
  static const char* const kPattern = "*.wav;*.aif;*.aiff;*.flac";
  juce::StringArray paths;
  for (const auto& f : picked) {
    if (f.isDirectory()) {
      for (const auto& inside :
           f.findChildFiles(juce::File::findFiles, false, kPattern)) {
        paths.addIfNotAlreadyThere(inside.getFullPathName());
      }
    } else if (f.existsAsFile()) {
      paths.addIfNotAlreadyThere(f.getFullPathName());
    }
  }
  paths.sortNatural();
  return paths;
}

juce::String toText(const juce::var& report) {
  if (!report.isObject()) return "  (could not be read)\n";
  const auto num = [&](const char* key, int places) {
    return juce::String((double)report.getProperty(key, 0.0), places);
  };
  juce::String out;
  const juce::String tier = report.getProperty("tier", "").toString();
  out << (tier == "fault"  ? "FAULT  "
          : tier == "warn" ? "WARN   "
          : tier == "good" ? "GOOD   "
                           : "UNREAD ")
      << report.getProperty("name", "").toString() << "\n";
  out << "  " << num("integrated", 1) << " LUFS   true peak "
      << num("truePeak", 1) << " dBTP   range " << num("range", 1)
      << " LU   peak-to-loudness " << num("peakToLoudness", 1) << " dB   "
      << report.getProperty("format", "").toString() << "\n";
  if ((bool)report.getProperty("balanceRead", false)) {
    out << "  balance vs the reference (mids = 0):";
    if (auto* bands = report.getProperty("bands", juce::var()).getArray()) {
      for (const auto& b : *bands) {
        const double db = (double)b.getProperty("db", 0.0);
        out << "  " << b.getProperty("name", "").toString() << " "
            << (db >= 0 ? "+" : "") << juce::String(db, 1);
      }
    }
    out << "   low end " << ((double)report.getProperty("lowEnd", 0.0) >= 0 ? "+" : "")
        << num("lowEnd", 1) << " dB\n";
  }
  const auto lines = [&](const char* key, const char* mark) {
    if (auto* list = report.getProperty(key, juce::var()).getArray())
      for (const auto& f : *list)
        out << "  " << mark << " " << f.getProperty("text", "").toString() << "\n";
  };
  lines("faults", "[fault]");
  lines("warnings", "[warn] ");
  lines("services", "       ");
  return out;
}

}  // namespace celestrian::master_report
