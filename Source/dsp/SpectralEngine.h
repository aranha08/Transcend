// Transcend - "Spectral" engine: STFT transient processing per FFT bin.
//
// 8x overlap, Hann analysis + synthesis windows (perfect reconstruction),
// per-bin differential-envelope detection, cross-bin smoothing of the detected
// excess (avoids "musical noise"). Latency equals the FFT size.
//
// What each bin does is set by two layers:
//   - the RANGE layer: one Cut/Boost amount between a low and a high limit (soft
//     1/3-octave edges), using the global speed and sensitivity;
//   - up to 8 NODES: each one shapes a smooth bell-shaped region (frequency, Q)
//     with its own Cut/Boost, amount, speed and sensitivity.
// Every bin inside a node keeps its own detector, so a node is made of many small
// analysis bands. Where nodes overlap their settings are blended by weight; where
// a node's weight fades out, the range layer takes over.
//
// Everything is allocated in prepare(). Changes to nodes are recomputed once per
// FFT frame, and turning a node or the range on/off fades it over 20 ms.
#pragma once

#include "DspCore.h"
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <memory>

namespace tr
{
class SpectralEngine
{
public:
    static constexpr int minOrder = 8, maxOrder = 12; // 256 .. 4096
    static constexpr int overlap = 8;
    static constexpr int maxChannels = 2;
    static constexpr int maxNodes = 8;
    static constexpr int displayPoints = 256;
    static constexpr double fadeMs = 20.0;

    SpectralEngine()
    {
        for (int o = minOrder; o <= maxOrder; ++o)
            ffts[(size_t) (o - minOrder)] = std::make_unique<juce::dsp::FFT> (o);
    }

    void prepare (double newRate)
    {
        rate = newRate;
        const size_t maxN = (size_t) 1 << maxOrder, maxBins = maxN / 2 + 1;
        for (int c = 0; c < maxChannels; ++c)
        {
            inRing[c].assign (maxN, 0.0f);
            scRing[c].assign (maxN, 0.0f);
            outAcc[c].assign (maxN, 0.0f);
            work[c].assign (maxN * 2, 0.0f);
            scWork[c].assign (maxN * 2, 0.0f);
        }
        window.assign (maxN, 0.0f);
        dets.assign (maxBins, Detector {});
        binDet.assign (maxBins, DetectorSettings {});
        binSpeed.assign (maxBins, -1.0f);
        binSens.assign (maxBins, -1.0f);
        excess.assign (maxBins, 0.0f);
        tmp.assign (maxBins, 0.0f);
        gainLin.assign (maxBins, 1.0f);
        rangeW.assign (maxBins, 1.0f);
        amount.assign (maxBins, 0.0f);
        for (auto& n : nodes)
            n.w.assign (maxBins, 0.0f);
        configure (order);
    }

    /** Choose the FFT size (2^order). Resets the engine; call from the audio thread only. */
    void setOrder (int newOrder)
    {
        newOrder = std::clamp (newOrder, minOrder, maxOrder);
        if (newOrder != order)
            configure (newOrder);
    }

    int getLatency() const noexcept { return N; }

    /** Range layer only (no nodes), active: the 1.0 behaviour. */
    void setParams (const Shape& s, float speedMs, float sensitivity, float lowHz, float highHz)
    {
        setRange (s, true, lowHz, highHz);
        setGlobalDynamics (speedMs, sensitivity);
    }

    void setRange (const Shape& s, bool active, float lowHz, float highHz) noexcept
    {
        if (! sameShape (s, range.shape)) amountDirty = true;
        range.shape = s;
        range.on = active;
        if (lowHz != lo || highHz != hi)
        {
            lo = lowHz; hi = highHz;
            weightsDirty = true;
        }
        if (range.snap) { range.fade = active ? 1.0f : 0.0f; range.snap = false; amountDirty = true; }
    }

    /** The speed / sensitivity used by the range layer and by bins outside every node. */
    void setGlobalDynamics (float speedMs, float sensitivity) noexcept
    {
        if (speedMs != global.speedMs || sensitivity != global.sensitivity)
        {
            global = { speedMs, sensitivity };
            dynDirty = true;
        }
    }

    void setNode (int i, const NodeParams& p) noexcept
    {
        auto& n = nodes[(size_t) i];
        if (p.freq != n.p.freq || p.q != n.p.q) { n.wDirty = true; amountDirty = dynDirty = true; }
        if (! sameShape (p.shape, n.p.shape)) amountDirty = true;
        if (p.dyn.speedMs != n.p.dyn.speedMs || p.dyn.sensitivity != n.p.dyn.sensitivity || p.on != n.p.on)
            dynDirty = true;
        n.p = p;
        n.on = p.on;
        if (n.snap) { n.fade = p.on ? 1.0f : 0.0f; n.snap = false; amountDirty = true; }
    }

    void process (float* const* io, const float* const* side, int numChannels, int numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);
        useSide = side != nullptr;
        nch = numChannels;

        for (int s = 0; s < numSamples; ++s)
        {
            for (int c = 0; c < numChannels; ++c)
            {
                const float y = outAcc[c][(size_t) pos];
                outAcc[c][(size_t) pos] = 0.0f;
                inRing[c][(size_t) pos] = io[c][s];
                if (useSide)
                    scRing[c][(size_t) pos] = side[c][s];
                io[c][s] = y;
            }
            pos = (pos + 1) & (N - 1);

            if (++hopCount >= hop)
            {
                hopCount = 0;
                processFrame();
            }
        }
    }

    /** Gain (dB) at log-spaced display frequencies 20 Hz..20 kHz. */
    std::array<std::atomic<float>, displayPoints> display {};

    static float displayFreq (int i) noexcept
    {
        return 20.0f * std::pow (1000.0f, (float) i / (float) (displayPoints - 1));
    }

private:
    struct Layer
    {
        Shape shape;
        bool on = false, snap = true;
        float fade = 0.0f;
    };
    struct Node : Layer // uses Layer::on / fade; its shape is p.shape
    {
        NodeParams p;
        std::vector<float> w; // weight per bin, 0..1
        bool wDirty = true;
    };

    static bool sameShape (const Shape& a, const Shape& b) noexcept
    {
        return a.mode == b.mode && a.cutDb == b.cutDb && a.boostDb == b.boostDb;
    }
    static float signedAmount (const Shape& s) noexcept { return s.mode == Mode::Boost ? s.boostDb : -s.cutDb; }

    void configure (int newOrder)
    {
        order = newOrder;
        N = 1 << order;
        hop = N / overlap;
        bins = N / 2 + 1;
        fft = ffts[(size_t) (order - minOrder)].get();

        for (int n = 0; n < N; ++n) // periodic Hann
            window[(size_t) n] = 0.5f - 0.5f * std::cos (2.0f * kPi * (float) n / (float) N);

        // overlap-add normalisation for analysis*synthesis windows
        double acc = 0.0;
        for (int k = 0; k < overlap; ++k)
        {
            const float w = window[(size_t) (k * hop)];
            acc += (double) w * w;
        }
        norm = (float) (1.0 / acc);

        pos = 0;
        hopCount = 0;
        for (int c = 0; c < maxChannels; ++c)
        {
            std::fill (inRing[c].begin(), inRing[c].end(), 0.0f);
            std::fill (scRing[c].begin(), scRing[c].end(), 0.0f);
            std::fill (outAcc[c].begin(), outAcc[c].end(), 0.0f);
        }
        for (auto& d : dets) d.reset();
        std::fill (binSpeed.begin(), binSpeed.end(), -1.0f);
        std::fill (binSens.begin(), binSens.end(), -1.0f);
        fadeStep = (float) ((double) hop / (fadeMs * 0.001 * rate));
        range.snap = true;
        for (auto& n : nodes) { n.snap = true; n.wDirty = true; }
        weightsDirty = amountDirty = dynDirty = true;
    }

    float binFreq (int k) const noexcept { return (float) k * (float) rate / (float) N; }

    void updateRangeWeights() noexcept
    {
        const float edge = 1.2599f; // 1/3 octave fade
        for (int k = 0; k < bins; ++k)
        {
            const float f = binFreq (k);
            float w = 1.0f;
            if (f < lo) w = smoothstep (lo / edge, lo, f);
            if (f > hi) w = std::min (w, 1.0f - smoothstep (hi, hi * edge, f));
            rangeW[(size_t) k] = w;
        }
        weightsDirty = false;
    }

    void updateNodeWeights (Node& n) noexcept
    {
        for (int k = 0; k < bins; ++k)
        {
            const float w = nodeWeight (binFreq (k), n.p.freq, n.p.q);
            n.w[(size_t) k] = w < 1.0e-4f ? 0.0f : w; // ignore the far tails: bins there follow the global settings exactly
        }
        n.wDirty = false;
    }

    /** Signed Cut/Boost amount (dB) per bin, from the range layer and the nodes, with their fades. */
    void updateAmounts() noexcept
    {
        const float rangeAmount = signedAmount (range.shape) * range.fade;
        for (int k = 0; k < bins; ++k)
        {
            float wsum = 0.0f, acc = 0.0f;
            for (auto& n : nodes)
            {
                if (n.fade <= 0.0f) continue;
                const float w = n.w[(size_t) k] * n.fade;
                wsum += w;
                acc += w * signedAmount (n.p.shape);
            }
            const float bg = rangeW[(size_t) k] * std::max (0.0f, 1.0f - wsum);
            amount[(size_t) k] = (acc + bg * rangeAmount) / std::max (1.0f, wsum);
        }
        amountDirty = false;
    }

    /** Detector settings per bin: the active nodes' speed / sensitivity, blended by weight, else the global ones. */
    void updateBinDetectors() noexcept
    {
        const double detRate = rate / (double) hop;
        const float minSpeed = 1000.0f * (float) hop / (float) rate; // one frame
        const float binScale = (float) N * 0.25f;
        const float gate = binScale * binScale * 1.0e-8f; // ≈ -80 dBFS per bin for a Hann-windowed sine

        auto settingsFor = [&] (float speed, float sens)
        {
            DetectorSettings d;
            d.set (detRate, std::max (speed, minSpeed), sens, gate);
            d.fastAtt = 0.0f; // react within one frame
            return d;
        };
        const auto globalDet = settingsFor (global.speedMs, global.sensitivity);
        const float gLog = std::log (std::max (global.speedMs, minSpeed));

        for (int k = 0; k < bins; ++k)
        {
            float wsum = 0.0f, sLog = 0.0f, se = 0.0f;
            for (auto& n : nodes)
            {
                if (! n.p.on) continue;
                const float w = n.w[(size_t) k];
                if (w <= 0.0f) continue;
                wsum += w;
                sLog += w * std::log (std::max (n.p.dyn.speedMs, minSpeed));
                se += w * n.p.dyn.sensitivity;
            }

            if (wsum <= 0.0f)
            {
                binDet[(size_t) k] = globalDet;
                binSpeed[(size_t) k] = -1.0f; // marks "global"
                continue;
            }
            const float rest = std::max (0.0f, 1.0f - wsum), div = std::max (1.0f, wsum);
            const float speed = std::exp ((sLog + rest * gLog) / div);
            const float sens = (se + rest * global.sensitivity) / div;
            if (speed != binSpeed[(size_t) k] || sens != binSens[(size_t) k])
            {
                binDet[(size_t) k] = settingsFor (speed, sens);
                binSpeed[(size_t) k] = speed;
                binSens[(size_t) k] = sens;
            }
        }
        dynDirty = false;
    }

    void advanceFade (Layer& l) noexcept
    {
        if (l.on ? l.fade < 1.0f : l.fade > 0.0f)
        {
            l.fade = std::clamp (l.fade + (l.on ? fadeStep : -fadeStep), 0.0f, 1.0f);
            amountDirty = true;
        }
    }

    void processFrame() noexcept
    {
        if (weightsDirty) { updateRangeWeights(); amountDirty = true; }
        for (auto& n : nodes)
            if (n.wDirty) updateNodeWeights (n);
        advanceFade (range);
        for (auto& n : nodes) advanceFade (n);
        if (dynDirty) updateBinDetectors();
        if (amountDirty) updateAmounts();

        // --- analysis: oldest sample sits at `pos`
        auto analyse = [&] (std::vector<float>& ring, std::vector<float>& out)
        {
            for (int n = 0; n < N; ++n)
                out[(size_t) n] = ring[(size_t) ((pos + n) & (N - 1))] * window[(size_t) n];
            std::fill (out.begin() + N, out.begin() + 2 * N, 0.0f);
            fft->performRealOnlyForwardTransform (out.data(), true);
        };

        for (int c = 0; c < nch; ++c)
        {
            analyse (inRing[c], work[c]);
            if (useSide) analyse (scRing[c], scWork[c]);
        }

        // --- detection, stereo-linked; every bin always runs, so detectors stay warm
        for (int k = 0; k < bins; ++k)
        {
            float p = 0.0f;
            for (int c = 0; c < nch; ++c)
            {
                const float* d = useSide ? scWork[c].data() : work[c].data();
                p = std::max (p, d[2 * k] * d[2 * k] + d[2 * k + 1] * d[2 * k + 1]);
            }
            auto& det = dets[(size_t) k];
            const auto& ds = binDet[(size_t) k];
            det.ef = p > det.ef ? ds.fastAtt * det.ef + (1.0f - ds.fastAtt) * p
                                : ds.fastRel * det.ef + (1.0f - ds.fastRel) * p;
            excess[(size_t) k] = det.fromFast (ds);
        }

        // smooth the excess across neighbouring bins (two 1-2-1 passes ≈ 5-bin kernel)
        for (int pass = 0; pass < 2; ++pass)
        {
            tmp[0] = excess[0];
            tmp[(size_t) bins - 1] = excess[(size_t) bins - 1];
            for (int k = 1; k < bins - 1; ++k)
                tmp[(size_t) k] = 0.25f * excess[(size_t) k - 1] + 0.5f * excess[(size_t) k] + 0.25f * excess[(size_t) k + 1];
            std::swap (tmp, excess);
        }

        // gain = transient curve x signed amount of this bin (same curve as transientGainDb)
        for (int k = 0; k < bins; ++k)
        {
            const float e = excess[(size_t) k];
            const float a = amount[(size_t) k];
            gainLin[(size_t) k] = (e > 0.0f && a != 0.0f) ? dbToGain (a * (1.0f - std::exp (-e * 0.25f))) : 1.0f;
        }

        // --- apply, synthesise, overlap-add
        for (int c = 0; c < nch; ++c)
        {
            float* d = work[c].data();
            for (int k = 0; k < bins; ++k)
            {
                d[2 * k] *= gainLin[(size_t) k];
                d[2 * k + 1] *= gainLin[(size_t) k];
            }
            for (int k = bins; k < N; ++k) // mirror for full-spectrum inverse implementations
            {
                d[2 * k] = d[2 * (N - k)];
                d[2 * k + 1] = -d[2 * (N - k) + 1];
            }
            fft->performRealOnlyInverseTransform (d);
            auto& acc = outAcc[c];
            for (int n = 0; n < N; ++n)
                acc[(size_t) ((pos + n) & (N - 1))] += d[n] * window[(size_t) n] * norm;
        }

        // --- GUI curve
        for (int i = 0; i < displayPoints; ++i)
        {
            const int k = std::clamp ((int) std::lround (displayFreq (i) * (float) N / (float) rate), 0, bins - 1);
            display[(size_t) i].store (20.0f * std::log10 (gainLin[(size_t) k]), std::memory_order_relaxed);
        }
    }

    std::array<std::unique_ptr<juce::dsp::FFT>, (size_t) (maxOrder - minOrder + 1)> ffts;
    juce::dsp::FFT* fft = nullptr;

    double rate = 48000.0;
    int order = 10, N = 1024, hop = 128, bins = 513, pos = 0, hopCount = 0, nch = 2;
    bool useSide = false, weightsDirty = true, amountDirty = true, dynDirty = true;
    float norm = 1.0f, lo = 20.0f, hi = 20000.0f, fadeStep = 0.1f;
    Dynamics global { 20.0f, 0.5f };
    Layer range;
    std::array<Node, maxNodes> nodes;

    std::vector<float> inRing[maxChannels], scRing[maxChannels], outAcc[maxChannels];
    std::vector<float> work[maxChannels], scWork[maxChannels];
    std::vector<Detector> dets;
    std::vector<DetectorSettings> binDet;
    std::vector<float> binSpeed, binSens;
    std::vector<float> window, excess, tmp, gainLin, rangeW, amount;
};
} // namespace tr
