// Transcend - shared DSP building blocks.
// Everything here is header-only, allocation-free on the audio thread and
// independent of the plugin wrapper so it can be unit-tested offline.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <vector>

namespace tr
{
constexpr float kPi = 3.14159265358979323846f;

inline float dbToGain (float db) noexcept { return std::exp (db * 0.11512925464970229f); } // 10^(db/20)
inline float powerToDb (float p) noexcept { return 10.0f * std::log10 (p + 1.0e-30f); }

/** One-pole smoothing coefficient for a time constant in milliseconds. */
inline float onePoleCoef (double ms, double fs) noexcept
{
    if (ms <= 0.0 || fs <= 0.0)
        return 0.0f;
    return (float) std::exp (-1.0 / (ms * 0.001 * fs));
}

inline float smoothstep (float e0, float e1, float x) noexcept
{
    const float t = std::clamp ((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

//==============================================================================
enum class Mode : int { Cut = 0, Boost = 1 };
enum class DetectorType : int { Level = 0, Flux = 1 };

/** Timing and threshold of one node (the processor resolves linking to the global values). */
struct Dynamics
{
    float attackMs = 1.0f;     // how fast the gain moves away from 0 dB
    float releaseMs = 80.0f;   // how fast it returns
    float thresholdDb = 6.0f;  // how far above its body a sound must rise to count as a transient
                               // (below 0 the threshold goes into the body: the body is treated too)
    float adapt = 0.0f;        // 0..1: raises the threshold in dense passages
};

/** One node: a dynamic bell in the Nodes engine, a weighted region in the Spectral engine. */
struct NodeParams
{
    bool on = false;          // placed and active (the processor resolves both switches)
    float freq = 1000.0f;
    float q = 1.0f;
    float attackDb = 0.0f;    // signed gain on the transient (+ boost, - cut)
    float sustainDb = 0.0f;   // signed gain on the body after the transient
    Dynamics dyn;
    DetectorType detector = DetectorType::Flux; // Spectral engine only
    float focus = 0.0f;                         // Spectral engine only: 0 = per bin, 1 = whole node
};

//==============================================================================
/**
    Detection model, shared by both engines.

    A point (one FFT bin, one node region or one Nodes-engine band) follows its
    level three ways, all in dB:
      fast  : the instantaneous level (attack immediate, 5 ms release)
      body  : a 20 ms follower: what the sound has been doing just before
      tail  : follows the body up at once and falls with a 150 ms time constant
    rise  = fast - body : how far the sound jumps above its own body (the transient)
    decay = tail - body : how fast the body is dying away (the sustain / tail phase)
    A steady sound has rise = decay = 0 (decay is measured on the smooth body, so
    the ripple of a steady tone doesn't count), and it is never touched.
*/
struct DetectionCoefs
{
    float fastAtt = 0.0f, fastRel = 0.0f, bodyAtt = 0.0f, bodyRel = 0.0f, tail = 0.0f, adaptAvg = 0.0f;
    float gate = 1.0e-7f; // power floor (≈ -70 dBFS) below which nothing is detected

    void set (double rate, float gatePower, bool instantAttack)
    {
        fastAtt = instantAttack ? 0.0f : onePoleCoef (0.08, rate);
        fastRel = onePoleCoef (5.0, rate);
        bodyAtt = onePoleCoef (20.0, rate);
        bodyRel = onePoleCoef (40.0, rate);
        tail = onePoleCoef (150.0, rate);
        adaptAvg = onePoleCoef (1000.0, rate);
        gate = gatePower;
    }
};

struct PointDetector
{
    float ef = 0.0f, fDb = -120.0f, bodyDb = -120.0f, tailDb = -120.0f;
    float rise = 0.0f, decay = 0.0f;
    bool present = false; // above the gate (≈ -70 dBFS): silence is never treated

    void reset() noexcept { *this = {}; }

    /** power: linear power of this point. Updates rise / decay. */
    void process (float power, const DetectionCoefs& c) noexcept
    {
        ef = power > ef ? c.fastAtt * ef + (1.0f - c.fastAtt) * power
                        : c.fastRel * ef + (1.0f - c.fastRel) * power;
        fDb = std::max (-120.0f, powerToDb (ef));
        bodyDb = fDb + (bodyDb - fDb) * (fDb > bodyDb ? c.bodyAtt : c.bodyRel);
        tailDb = bodyDb > tailDb ? bodyDb : bodyDb + (tailDb - bodyDb) * c.tail;
        present = ef >= c.gate;
        if (! present) { rise = decay = 0.0f; return; }
        rise = fDb - bodyDb;
        decay = tailDb - bodyDb;
    }
};

/** Turns rise / decay into a gain (dB) for one node: threshold, adapt, attack / sustain, attack / release times. */
struct Shaper
{
    float avgRise = 0.0f; // running average of the positive rise (for Adapt)
    float effThr = 6.0f;
    float attCoef = 0.0f, relCoef = 0.0f;

    void reset() noexcept { avgRise = 0.0f; }

    void setTimes (const Dynamics& d, double rate) noexcept
    {
        attCoef = onePoleCoef (std::max (0.01f, d.attackMs), rate);
        relCoef = onePoleCoef (std::max (1.0f, d.releaseMs), rate);
    }

    /** Once per detection step with the node-level rise: updates the adaptive threshold. */
    void updateThreshold (float nodeRise, const Dynamics& d, const DetectionCoefs& c) noexcept
    {
        avgRise = std::max (0.0f, nodeRise) + (avgRise - std::max (0.0f, nodeRise)) * c.adaptAvg;
        effThr = d.thresholdDb + d.adapt * 1.5f * avgRise;
    }

    /**
        One detection step (`present`: the point is above the gate). Two gain states (dB):
          gA follows the transient amount t (rise above the threshold) x attack gain;
          gS follows the sustain amount s (the body dying away by more than 1 dB) x sustain gain.
        Each moves away from 0 dB at the attack time and back at the release time, so Release
        holds the treatment. gS also lets go at the attack time as soon as a new transient
        arrives, so a sustain cut never dulls the next hit. Returns the total gain (dB).
    */
    float step (float& gA, float& gS, float rise, float decay, float attackDb, float sustainDb, bool present = true) const noexcept
    {
        const float t = present && rise > effThr ? 1.0f - std::exp (-(rise - effThr) * 0.25f) : 0.0f;
        const float s = decay > 1.0f ? (1.0f - std::exp (-(decay - 1.0f) * (1.0f / 6.0f))) * (1.0f - t) : 0.0f;
        const float tA = t * attackDb, tS = s * sustainDb;
        gA = tA + (gA - tA) * (std::abs (tA) > std::abs (gA) ? attCoef : relCoef);
        gS = tS + (gS - tS) * ((t > 0.0f || std::abs (tS) > std::abs (gS)) ? attCoef : relCoef);
        return gA + gS;
    }
};

//==============================================================================
/** Lock-free history of one node's detection, written by the audio thread, read by the GUI. */
struct Scope
{
    static constexpr int size = 1024; // > 3 s at one point per 5 ms
    struct Point { std::atomic<float> rise { 0.0f }, thr { 0.0f }, gain { 0.0f }; };

    std::array<Point, size> data {};
    std::atomic<int> write { 0 };
    std::atomic<float> period { 0.005f }; // seconds between points

    void push (float rise, float thr, float gain) noexcept
    {
        const int w = write.load (std::memory_order_relaxed);
        data[(size_t) w].rise.store (rise, std::memory_order_relaxed);
        data[(size_t) w].thr.store (thr, std::memory_order_relaxed);
        data[(size_t) w].gain.store (gain, std::memory_order_relaxed);
        write.store ((w + 1) & (size - 1), std::memory_order_release);
    }

    /** The point `back` steps before the newest one (0 = newest). */
    void read (int back, float& rise, float& thr, float& gain) const noexcept
    {
        const int i = (write.load (std::memory_order_acquire) - 1 - back) & (size - 1);
        rise = data[(size_t) i].rise.load (std::memory_order_relaxed);
        thr = data[(size_t) i].thr.load (std::memory_order_relaxed);
        gain = data[(size_t) i].gain.load (std::memory_order_relaxed);
    }
};

/** Collects the largest rise between scope points (so short transients always show). */
struct ScopeFeed
{
    float maxRise = 0.0f, elapsed = 0.0f;

    void add (Scope& s, float rise, float thr, float gainDb, float dt) noexcept
    {
        maxRise = std::max (maxRise, rise);
        elapsed += dt;
        if (elapsed >= 0.005f)
        {
            s.period.store (elapsed, std::memory_order_relaxed);
            s.push (maxRise, thr, gainDb);
            maxRise = 0.0f;
            elapsed = 0.0f;
        }
    }
};

//==============================================================================
/** Topology-preserving (Simper) state-variable filter: bell, bandpass, LP/HP. */
struct Svf
{
    float g = 0, k = 1.414f, a1 = 0, a2 = 0, a3 = 0;
    float ic1 = 0, ic2 = 0;

    void reset() noexcept { ic1 = ic2 = 0; }

    void setup (double freq, double q, double fs) noexcept
    {
        freq = std::clamp (freq, 5.0, fs * 0.49);
        g = (float) std::tan (3.14159265358979323846 * freq / fs);
        k = (float) (1.0 / std::max (0.05, q));
        updateA (k);
    }

    void updateA (float kk) noexcept
    {
        a1 = 1.0f / (1.0f + g * (g + kk));
        a2 = g * a1;
        a3 = g * a2;
    }

    inline void tick (float v0, float& v1, float& v2) noexcept
    {
        const float v3 = v0 - ic2;
        v1 = a1 * ic1 + a2 * v3;
        v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
    }

    /** Unity-peak bandpass (constant 0 dB at the centre). */
    inline float bandpass (float x) noexcept { float v1, v2; tick (x, v1, v2); return k * v1; }

    /** Bell with per-sample gain. `baseK` = 1/Q; A = 10^(dB/40). Constant-Q, modulation-safe. */
    inline float bell (float x, float baseK, float A) noexcept
    {
        const float kk = baseK / A;
        const float aa1 = 1.0f / (1.0f + g * (g + kk));
        const float aa2 = g * aa1;
        const float aa3 = g * aa2;
        const float v3 = x - ic2;
        const float v1 = aa1 * ic1 + aa2 * v3;
        const float v2 = ic2 + aa2 * ic1 + aa3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return x + kk * (A * A - 1.0f) * v1;
    }
};

//==============================================================================
/** Simple multichannel integer delay (lookahead / dry alignment). */
struct DelayLine
{
    std::vector<std::vector<float>> buf;
    int size = 1, pos = 0, delay = 0;

    void prepare (int channels, int maxDelay)
    {
        size = 1;
        while (size < maxDelay + 2) size <<= 1;
        buf.assign ((size_t) channels, std::vector<float> ((size_t) size, 0.0f));
        pos = 0;
    }
    void reset() { for (auto& b : buf) std::fill (b.begin(), b.end(), 0.0f); }
    void setDelay (int d) noexcept { delay = std::clamp (d, 0, size - 2); }

    /** Process one sample frame for a channel. Call advance() once all channels are done. */
    inline float process (int ch, float x) noexcept
    {
        auto& b = buf[(size_t) ch];
        b[(size_t) pos] = x;
        return b[(size_t) ((pos - delay) & (size - 1))];
    }
    inline void advance() noexcept { pos = (pos + 1) & (size - 1); }
};

//==============================================================================
/**
    How strongly a node at f0 with quality q acts at frequency f (0..1): a smooth bell
    on a log-frequency axis whose half-height width equals the bell bandwidth for that Q.
    The Spectral engine weights its per-bin processing with it, and the GUI draws it,
    so the display shows exactly what is applied.
*/
inline float nodeWeight (float f, float f0, float q) noexcept
{
    const float bwOct = 2.0f / std::log (2.0f) * std::asinh (1.0f / (2.0f * std::max (0.05f, q)));
    const float sigma = std::max (0.02f, bwOct / 2.3548f);
    const float x = std::log2 (std::max (1.0f, f) / std::max (1.0f, f0)) / sigma;
    return std::exp (-0.5f * x * x);
}

/** Approximate magnitude (dB) of a bell for drawing: shared by GUI. */
inline float bellDisplayDb (float f, float f0, float q, float gainDb) noexcept
{
    return gainDb * nodeWeight (f, f0, q);
}

} // namespace tr
