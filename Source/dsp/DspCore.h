// Transcend - shared DSP building blocks.
// Everything here is header-only, allocation-free on the audio thread and
// independent of the plugin wrapper so it can be unit-tested offline.
#pragma once

#include <algorithm>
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

/** How a detected transient is turned into gain for one point (node / band / spectrum). */
struct Shape
{
    Mode mode = Mode::Cut;
    float cutDb = 6.0f;   // maximum attenuation applied to transients (Cut mode)
    float boostDb = 6.0f; // maximum emphasis applied to transients (Boost mode)
};

/** Detector timing for one point. Each node / band can follow the global values or use its own. */
struct Dynamics
{
    float speedMs = 25.0f;     // how long a transient is treated
    float sensitivity = 0.55f; // 0..1, how readily onsets are detected
};

/** One node: a dynamic bell in the Nodes engine, a weighted region in the Spectral engine. */
struct NodeParams
{
    bool on = false;      // placed and active (the processor resolves both switches)
    float freq = 1000.0f;
    float q = 1.0f;
    Shape shape;
    Dynamics dyn;         // this node's speed / sensitivity (the processor resolves global linking)
};

/**
    Maps "transient excess" (dB above the sensitivity threshold) to a gain in dB.

    Cut   : transients are attenuated, up to -cutDb.
    Boost : transients are emphasised, up to +boostDb.
*/
inline float transientGainDb (float excessDb, const Shape& s) noexcept
{
    if (excessDb <= 0.0f)
        return 0.0f;

    const float lo = 1.0f - std::exp (-excessDb * 0.25f);
    return s.mode == Mode::Boost ? s.boostDb * lo : -s.cutDb * lo;
}

//==============================================================================
/** Detector coefficients (one set per node / band, or one shared set for the spectral engine). */
struct DetectorSettings
{
    float fastAtt = 0, fastRel = 0, slowAtt = 0, slowRel = 0;
    float thresholdDb = 6.0f;
    float gate = 1.0e-7f; // power floor (≈ -70 dBFS) below which nothing is detected

    /** speedMs: how long a transient is treated. sensitivity: 0..1. rate: detector rate in Hz. */
    void set (double rate, float speedMs, float sensitivity, float gatePower = 1.0e-7f) noexcept
    {
        const double fastRelMs = std::max (4.0, speedMs * 0.5);
        fastAtt = onePoleCoef (0.08, rate);
        fastRel = onePoleCoef (fastRelMs, rate);
        slowAtt = onePoleCoef (speedMs, rate);
        slowRel = onePoleCoef (fastRelMs * 3.0, rate);
        thresholdDb = 1.0f + (1.0f - std::clamp (sensitivity, 0.0f, 1.0f)) * 11.0f;
        gate = gatePower;
    }

    /** Called once per block per node / band: a handful of exp() calls, cheaper than caching them.
        (A cached variant measured ~50% slower at 8x oversampling: extra state in this hot struct.) */
    void update (double rate, const Dynamics& d) noexcept { set (rate, d.speedMs, d.sensitivity); }
};

//==============================================================================
/**
    Differential-envelope transient detector working on signal power.
    A fast follower tracks the attack, a slow follower tracks the body; the
    ratio of the two (in dB) rises only on onsets. Returns the excess in dB
    above the sensitivity threshold.
*/
struct Detector
{
    float ef = 0.0f;         // fast power follower (linear)
    float esDb = -120.0f;    // slow follower, in dB: the transient window decays linearly in dB

    void reset() noexcept { ef = 0.0f; esDb = -120.0f; }

    float process (float power, const DetectorSettings& d) noexcept
    {
        ef = power > ef ? d.fastAtt * ef + (1.0f - d.fastAtt) * power
                        : d.fastRel * ef + (1.0f - d.fastRel) * power;
        return fromFast (d);
    }

    /** Shared by the spectral engine, which updates `ef` itself. */
    float fromFast (const DetectorSettings& d) noexcept
    {
        const float fDb = std::max (-120.0f, powerToDb (ef));
        const float c = fDb > esDb ? d.slowAtt : d.slowRel;
        esDb = fDb + (esDb - fDb) * c;

        if (ef < d.gate)
            return 0.0f;
        return std::max (0.0f, fDb - esDb - d.thresholdDb);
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
    inline float lowpass  (float x) noexcept { float v1, v2; tick (x, v1, v2); return v2; }
    inline float highpass (float x) noexcept { float v1, v2; tick (x, v1, v2); return x - k * v1 - v2; }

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

/** 4th-order Linkwitz-Riley crossover (two cascaded Butterworth sections per side). */
struct LR4
{
    Svf lp1, lp2, hp1, hp2;

    void setup (double f, double fs) noexcept
    {
        constexpr double q = 0.70710678118654752;
        for (auto* s : { &lp1, &lp2, &hp1, &hp2 })
        {
            // keep the filter state when only the frequency moves (glitch-free sweeps)
            const float i1 = s->ic1, i2 = s->ic2;
            s->setup (f, q, fs);
            s->ic1 = i1; s->ic2 = i2;
        }
    }
    void reset() noexcept { lp1.reset(); lp2.reset(); hp1.reset(); hp2.reset(); }

    inline void split (float x, float& lo, float& hi) noexcept
    {
        lo = lp2.lowpass (lp1.lowpass (x));
        hi = hp2.highpass (hp1.highpass (x));
    }
};

/** LR4 low+high sum is exactly a 2nd-order all-pass at the same frequency with Q = 1/sqrt 2:
    (1 + s^4) / (1 + sqrt2 s + s^2)^2 = (1 - sqrt2 s + s^2) / (1 + sqrt2 s + s^2). One SVF instead of four. */
struct LR4Allpass
{
    Svf f;
    void setup (double freq, double fs) noexcept
    {
        const float a = f.ic1, b = f.ic2;
        f.setup (freq, 0.70710678118654752, fs);
        f.ic1 = a; f.ic2 = b;
    }
    void reset() noexcept { f.reset(); }
    inline float process (float x) noexcept { float v1, v2; f.tick (x, v1, v2); return x - 2.0f * f.k * v1; }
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
