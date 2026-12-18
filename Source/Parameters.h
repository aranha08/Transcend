#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <optional>

namespace pid
{
inline const juce::String engine = "engine",
                          attack = "attack", release = "release", thresh = "threshold", adapt = "adapt",
                          look = "lookahead", mix = "mix", delta = "delta", output = "output", sidechain = "sidechain",
                          oversampling = "oversampling", resolution = "resolution";

/** Nodes of the Nodes engine. */
inline juce::String node (int i, const char* p) { return "n" + juce::String (i + 1) + "_" + p; }
/** Nodes of the Spectral engine (a separate set). */
inline juce::String snode (int i, const char* p) { return "s" + juce::String (i + 1) + "_" + p; }

constexpr int numNodes = 8;

enum Engine { spectral = 0, nodes = 1 };

inline const juce::StringArray engineNames { "Spectral", "Nodes" };
inline const juce::StringArray modeNames { "Cut", "Boost" };
inline const juce::StringArray detectorNames { "Level", "Flux" };
inline const juce::StringArray osNames { "1x", "2x", "4x", "8x" };
inline const juce::StringArray resNames { "256", "512", "1024", "2048", "4096" };

/** Adapt (raises the threshold in dense passages) and Focus (per bin vs whole node) exist but are
    hidden for now: off in the GUI and ignored by the processing, so a saved value can't act unseen. */
constexpr bool adaptAndFocus = false;

/** Version of the parameter set saved with each session (1.0 sessions have none). */
constexpr int stateVersion = 2;
} // namespace pid

namespace fmt
{
inline juce::String hz (float v)
{
    if (v >= 10000.0f) return juce::String (v / 1000.0f, 2) + " kHz";
    if (v >= 1000.0f)  return juce::String (v / 1000.0f, 3) + " kHz";
    if (v >= 100.0f)   return juce::String (v, 1) + " Hz";
    return juce::String (v, 2) + " Hz";
}

/** What a typed value means, beyond the number itself. */
enum class Unit { plain, hz, ms, db };

/** A note name as a frequency: "A4" = 440 Hz, "C#2", "Bb3", "F#1-20" (cents). Nothing if not a note. */
inline std::optional<float> parseNote (const juce::String& text)
{
    const auto s = text.trim().removeCharacters (" ");
    if (s.isEmpty()) return std::nullopt;
    static const int semis[] = { 9, 11, 0, 2, 4, 5, 7 }; // A B C D E F G
    const auto first = juce::CharacterFunctions::toUpperCase (s[0]);
    if (first < 'A' || first > 'G') return std::nullopt;
    int semi = semis[first - 'A'], i = 1;
    if (i < s.length() && (s[i] == '#' || s[i] == 0x266F)) { ++semi; ++i; }
    else if (i < s.length() && (s[i] == 'b' || s[i] == 0x266D)) { --semi; ++i; }
    int j = i;
    if (j < s.length() && s[j] == '-') ++j;
    if (j >= s.length() || ! juce::CharacterFunctions::isDigit (s[j])) return std::nullopt; // an octave is required
    while (j < s.length() && juce::CharacterFunctions::isDigit (s[j])) ++j;
    const int octave = s.substring (i, j).getIntValue();
    float cents = 0.0f;
    if (j < s.length())
    {
        if ((s[j] != '+' && s[j] != '-') || ! s.substring (j + 1).containsOnly ("0123456789.")) return std::nullopt;
        cents = s.substring (j).getFloatValue();
    }
    const float midi = (float) ((octave + 1) * 12 + semi) + cents * 0.01f;
    return 440.0f * std::pow (2.0f, (midi - 69.0f) / 12.0f);
}

/**
    Reads a typed value: "2500", "2.5k", "2.5 kHz", "-6 dB", "−6" (typographic minus), "4,5"
    (decimal comma; "2,500" with exactly three digits after the comma is a thousands separator),
    "0.25 s" (seconds, for times), and note names for frequencies ("A4", "C#2+13").
    Nothing if the text holds no number.
*/
inline std::optional<float> parseValue (const juce::String& text, Unit unit)
{
    auto s = text.trim().replace (juce::String::charToString (0x2212), "-").replace (juce::String::charToString (0x2013), "-");
    if (unit == Unit::hz)
        if (auto note = parseNote (s)) return note;

    // the first number in the text: sign, digits, and '.' or ',' separators
    int start = -1;
    for (int i = 0; i < s.length(); ++i)
    {
        const auto ch = s[i];
        const bool digitNext = i + 1 < s.length() && (juce::CharacterFunctions::isDigit (s[i + 1]) || s[i + 1] == '.' || s[i + 1] == ',');
        if (juce::CharacterFunctions::isDigit (ch) || ((ch == '-' || ch == '+' || ch == '.' || ch == ',') && digitNext)) { start = i; break; }
    }
    if (start < 0) return std::nullopt;
    int end = start + 1;
    while (end < s.length() && (juce::CharacterFunctions::isDigit (s[end]) || s[end] == '.' || s[end] == ',')) ++end;
    auto num = s.substring (start, end);
    const auto rest = s.substring (end).trim().toLowerCase();

    if (num.containsChar (','))
    {
        const int comma = num.lastIndexOfChar (',');
        const auto after = num.substring (comma + 1);
        const auto intPart = num.substring (0, comma).retainCharacters ("0123456789");
        const bool thousands = num.containsChar ('.') // "2,500.5": comma groups thousands
                            || (after.length() == 3 && after.containsOnly ("0123456789") && intPart.isNotEmpty() && intPart != "0");
        num = thousands ? num.removeCharacters (",") : num.replaceCharacter (',', '.');
    }
    if (! num.containsAnyOf ("0123456789")) return std::nullopt;
    float v = num.getFloatValue();

    if (unit == Unit::hz && rest.startsWithChar ('k')) v *= 1000.0f;
    if (unit == Unit::ms && rest.startsWithChar ('s')) v *= 1000.0f; // "s", "sec": seconds
    return v;
}

inline juce::String db (float v)
{
    if (std::abs (v) < 0.05f) return "0.0 dB"; // never show "-0.0"
    return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB";
}
inline juce::String ms (float v) { return v < 10.0f ? juce::String (v, 2) + " ms" : juce::String (v, 1) + " ms"; }
inline juce::String pct (float v) { return juce::String (juce::roundToInt (v)) + " %"; }
} // namespace fmt

inline juce::NormalisableRange<float> freqRange()
{
    return { 20.0f, 20000.0f,
             [] (float s, float e, float v) { return s * std::pow (e / s, v); },
             [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); },
             [] (float, float, float v) { return v; } };
}

/** Parameter ranges shared by the layout and the GUI. */
namespace ranges
{
/** A node's gain: its height on the display. + boosts transients, - cuts them. */
inline juce::NormalisableRange<float> gain() { return { -24.0f, 24.0f }; }
inline juce::NormalisableRange<float> attack() { return { 0.05f, 100.0f, 0.0f, 0.3f }; }
inline juce::NormalisableRange<float> release() { return { 5.0f, 1000.0f, 0.0f, 0.35f }; }
// dB above the body; below 0 the threshold reaches into the body. 0.1 dB grid.
inline juce::NormalisableRange<float> thresh() { return { -24.0f, 24.0f, 0.1f }; }
inline juce::NormalisableRange<float> pct() { return { 0.0f, 100.0f }; }
constexpr float attackDefault = 1.0f, releaseDefault = 80.0f, threshDefault = 6.0f;
} // namespace ranges

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    // every float parameter reads typed text with fmt::parseValue; text without a number keeps the current value
    auto fl = [&] (const String& id, const String& name, NormalisableRange<float> r, float def,
                   std::function<String (float)> toText, fmt::Unit unit, bool automatable = true)
    {
        auto self = std::make_shared<AudioParameterFloat*> (nullptr);
        auto attr = AudioParameterFloatAttributes()
                        .withStringFromValueFunction ([toText] (float v, int) { return toText (v); })
                        .withValueFromStringFunction ([unit, self, def] (const String& t)
                        {
                            if (auto v = fmt::parseValue (t, unit)) return *v;
                            return *self != nullptr ? (*self)->get() : def;
                        })
                        .withAutomatable (automatable);
        auto prm = std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def, attr);
        *self = prm.get();
        p.push_back (std::move (prm));
    };
    auto ch = [&] (const String& id, const String& name, const StringArray& items, int def)
    { p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def)); };
    auto bo = [&] (const String& id, const String& name, bool def)
    { p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def)); };

    auto thrText = [] (float v) { return fmt::db (v); };

    // ---- global (the defaults are neutral: no node is placed, so a fresh instance changes nothing)
    ch (pid::engine, "Engine", pid::engineNames, pid::spectral);
    fl (pid::attack, "Attack Time", ranges::attack(), ranges::attackDefault, fmt::ms, fmt::Unit::ms);
    fl (pid::release, "Release Time", ranges::release(), ranges::releaseDefault, fmt::ms, fmt::Unit::ms);
    fl (pid::thresh, "Threshold", ranges::thresh(), ranges::threshDefault, thrText, fmt::Unit::db);
    fl (pid::adapt, "Adapt", ranges::pct(), 0.0f, fmt::pct, fmt::Unit::plain);
    fl (pid::look, "Lookahead", { 0.0f, 5.0f, 0.0f, 0.6f }, 1.0f, fmt::ms, fmt::Unit::ms, false);
    fl (pid::mix, "Mix", { 0.0f, 100.0f }, 100.0f, fmt::pct, fmt::Unit::plain);
    fl (pid::output, "Output", { -24.0f, 24.0f }, 0.0f, fmt::db, fmt::Unit::db);
    bo (pid::delta, "Delta", false);
    bo (pid::sidechain, "Sidechain", false);
    ch (pid::oversampling, "Oversampling", pid::osNames, 1);
    ch (pid::resolution, "FFT Size", pid::resNames, 2);

    // ---- nodes: "on" = placed, "active" = processes (off = bypassed, keeps its settings).
    // A new node is neutral (0 dB): it processes nothing until it is moved up (boost) or down (cut).
    auto nodeSet = [&] (std::function<String (int, const char*)> id, const String& prefix, const float* freqs, bool spectral)
    {
        for (int i = 0; i < pid::numNodes; ++i)
        {
            const String n = prefix + String (i + 1) + " ";
            bo (id (i, "on"), n + "Placed", false);
            bo (id (i, "active"), n + "Active", true);
            fl (id (i, "freq"), n + "Freq", freqRange(), freqs[i], fmt::hz, fmt::Unit::hz);
            fl (id (i, "q"), n + "Q", { 0.2f, 18.0f, 0.0f, 0.4f }, 1.0f, [] (float v) { return String (v, 2); }, fmt::Unit::plain);
            fl (id (i, "gain"), n + "Gain", ranges::gain(), 0.0f, fmt::db, fmt::Unit::db);
            // "link" on = attack / release time, threshold and adapt follow the global values
            bo (id (i, "link"), n + "Link Dynamics", true);
            fl (id (i, "att"), n + "Attack Time", ranges::attack(), ranges::attackDefault, fmt::ms, fmt::Unit::ms);
            fl (id (i, "rel"), n + "Release Time", ranges::release(), ranges::releaseDefault, fmt::ms, fmt::Unit::ms);
            fl (id (i, "thr"), n + "Threshold", ranges::thresh(), ranges::threshDefault, thrText, fmt::Unit::db);
            fl (id (i, "adapt"), n + "Adapt", ranges::pct(), 0.0f, fmt::pct, fmt::Unit::plain);
            if (spectral)
            {
                ch (id (i, "det"), n + "Detector", pid::detectorNames, 1);
                fl (id (i, "focus"), n + "Focus", ranges::pct(), 0.0f, fmt::pct, fmt::Unit::plain);
            }
        }
    };
    const float nodeDefaults[pid::numNodes] = { 60, 180, 500, 1200, 2500, 5000, 8000, 12000 };
    nodeSet (pid::node, "Node ", nodeDefaults, false);
    const float specDefaults[pid::numNodes] = { 80, 200, 500, 1200, 2500, 5000, 9000, 14000 };
    nodeSet (pid::snode, "Spectral Node ", specDefaults, true);

    return { p.begin(), p.end() };
}
