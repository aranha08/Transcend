#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace pid
{
inline const juce::String engine = "engine", mode = "mode", cut = "cut", boost = "boost",
                          speed = "speed", sens = "sensitivity", look = "lookahead", mix = "mix",
                          delta = "delta", output = "output", sidechain = "sidechain",
                          oversampling = "oversampling", resolution = "resolution",
                          specLow = "specLow", specHigh = "specHigh", specOn = "specOn", numBands = "numBands";

inline juce::String node (int i, const char* p) { return "n" + juce::String (i + 1) + "_" + p; }
inline juce::String band (int i, const char* p) { return "b" + juce::String (i + 1) + "_" + p; }
/** Nodes of the Spectral engine (a separate set from the Nodes engine's). */
inline juce::String snode (int i, const char* p) { return "s" + juce::String (i + 1) + "_" + p; }
inline juce::String xover (int i) { return "x" + juce::String (i + 1); }

constexpr int numNodes = 8, maxBands = 6;

enum Engine { spectral = 0, nodes = 1, multiband = 2 };

inline const juce::StringArray engineNames { "Spectral", "Nodes", "Multiband" };
inline const juce::StringArray modeNames { "Cut", "Boost" };
inline const juce::StringArray osNames { "1x", "2x", "4x", "8x" };
inline const juce::StringArray resNames { "256", "512", "1024", "2048", "4096" };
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

/** Accepts "1234", "1234 Hz", "1.5k", "1.5 kHz". */
inline float parseHz (const juce::String& t)
{
    auto s = t.trim().toLowerCase();
    const bool k = s.containsChar ('k');
    float v = s.retainCharacters ("0123456789.-").getFloatValue();
    return k ? v * 1000.0f : v;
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

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    std::vector<std::unique_ptr<RangedAudioParameter>> p;

    auto fl = [&] (const String& id, const String& name, NormalisableRange<float> r, float def,
                   std::function<String (float)> toText, std::function<float (const String&)> fromText = nullptr,
                   bool automatable = true)
    {
        auto attr = AudioParameterFloatAttributes()
                        .withStringFromValueFunction ([toText] (float v, int) { return toText (v); })
                        .withAutomatable (automatable);
        if (fromText)
            attr = attr.withValueFromStringFunction (fromText);
        p.push_back (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, r, def, attr));
    };
    auto ch = [&] (const String& id, const String& name, const StringArray& items, int def)
    { p.push_back (std::make_unique<AudioParameterChoice> (ParameterID { id, 1 }, name, items, def)); };
    auto bo = [&] (const String& id, const String& name, bool def)
    { p.push_back (std::make_unique<AudioParameterBool> (ParameterID { id, 1 }, name, def)); };

    auto amount = NormalisableRange<float> (0.0f, 24.0f, 0.0f, 0.6f);
    auto speedRange = NormalisableRange<float> (1.0f, 300.0f, 0.0f, 0.4f);
    auto sensRange = NormalisableRange<float> (0.0f, 100.0f);
    constexpr float speedDefault = 25.0f, sensDefault = 55.0f;

    // per node / band dynamics: "Link" on = follow the global Speed and Sensitivity
    auto dynamics = [&] (const String& linkId, const String& speedId, const String& sensId, const String& n)
    {
        bo (linkId, n + "Link Dynamics", true);
        fl (speedId, n + "Speed", speedRange, speedDefault, fmt::ms);
        fl (sensId, n + "Sensitivity", sensRange, sensDefault, fmt::pct);
    };
    auto dbText = [] (float v) { return juce::String (v, 1) + " dB"; };

    // ---- global
    ch (pid::engine, "Engine", pid::engineNames, pid::nodes);
    fl (pid::speed, "Speed", speedRange, speedDefault, fmt::ms);
    fl (pid::sens, "Sensitivity", sensRange, sensDefault, fmt::pct);
    fl (pid::look, "Lookahead", { 0.0f, 5.0f, 0.0f, 0.6f }, 1.0f, fmt::ms, nullptr, false);
    fl (pid::mix, "Mix", { 0.0f, 100.0f }, 100.0f, fmt::pct);
    fl (pid::output, "Output", { -24.0f, 24.0f }, 0.0f, fmt::db);
    bo (pid::delta, "Delta", false);
    bo (pid::sidechain, "Sidechain", false);
    ch (pid::oversampling, "Oversampling", pid::osNames, 1);

    // ---- spectral engine
    ch (pid::mode, "Spectral Mode", pid::modeNames, 0);
    fl (pid::cut, "Spectral Cut", amount, 6.0f, dbText);
    fl (pid::boost, "Spectral Boost", amount, 6.0f, dbText);
    fl (pid::specLow, "Spectral Low", freqRange(), 20.0f, fmt::hz, fmt::parseHz);
    fl (pid::specHigh, "Spectral High", freqRange(), 20000.0f, fmt::hz, fmt::parseHz);
    ch (pid::resolution, "FFT Size", pid::resNames, 2);
    bo (pid::specOn, "Spectral Range Active", true);

    // ---- nodes (Nodes engine: "n1_..", Spectral engine: "s1_..")
    // "on" = the node is placed; "active" = it processes (off = bypassed, keeps its settings)
    auto nodeSet = [&] (std::function<String (int, const char*)> id, const String& prefix, const float* freqs,
                        std::function<bool (int)> placed, std::function<int (int)> mode, float boostDefault)
    {
        for (int i = 0; i < pid::numNodes; ++i)
        {
            const String n = prefix + String (i + 1) + " ";
            bo (id (i, "on"), n + "Placed", placed (i));
            bo (id (i, "active"), n + "Active", true);
            fl (id (i, "freq"), n + "Freq", freqRange(), freqs[i], fmt::hz, fmt::parseHz);
            fl (id (i, "q"), n + "Q", { 0.2f, 18.0f, 0.0f, 0.4f }, 1.0f, [] (float v) { return String (v, 2); });
            ch (id (i, "mode"), n + "Mode", pid::modeNames, mode (i));
            fl (id (i, "cut"), n + "Cut", amount, 6.0f, dbText);
            fl (id (i, "boost"), n + "Boost", amount, boostDefault, dbText);
            dynamics (id (i, "link"), id (i, "speed"), id (i, "sens"), n);
        }
    };
    const float nodeDefaults[pid::numNodes] = { 60, 180, 500, 1200, 2500, 5000, 8000, 12000 };
    nodeSet (pid::node, "Node ", nodeDefaults, [] (int i) { return i == 0 || i == 4; }, [] (int i) { return i == 0 ? 1 : 0; }, 4.0f);
    // spectral nodes start unplaced, so the Spectral engine sounds exactly like 1.0 until you add one
    const float specDefaults[pid::numNodes] = { 80, 200, 500, 1200, 2500, 5000, 9000, 14000 };
    nodeSet (pid::snode, "Spectral Node ", specDefaults, [] (int) { return false; }, [] (int) { return 0; }, 6.0f);

    // ---- multiband
    p.push_back (std::make_unique<AudioParameterInt> (ParameterID { pid::numBands, 1 }, "Bands", 2, pid::maxBands, 4));
    const float xoDefaults[pid::maxBands - 1] = { 120, 800, 4000, 10000, 15000 };
    for (int i = 0; i < pid::maxBands - 1; ++i)
        fl (pid::xover (i), "Crossover " + String (i + 1), freqRange(), xoDefaults[i], fmt::hz, fmt::parseHz);
    for (int i = 0; i < pid::maxBands; ++i)
    {
        const String n = "Band " + String (i + 1) + " ";
        ch (pid::band (i, "mode"), n + "Mode", pid::modeNames, 0);
        fl (pid::band (i, "cut"), n + "Cut", amount, i == 0 ? 0.0f : 6.0f, dbText);
        fl (pid::band (i, "boost"), n + "Boost", amount, 4.0f, dbText);
        dynamics (pid::band (i, "link"), pid::band (i, "speed"), pid::band (i, "sens"), n);
    }

    return { p.begin(), p.end() };
}
