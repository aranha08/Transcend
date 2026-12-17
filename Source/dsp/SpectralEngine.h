// Transcend - "Spectral" engine: STFT transient processing per FFT bin.
//
// 8x overlap, Hann analysis + synthesis windows (perfect reconstruction).
// Every bin has its own detector (DspCore.h): rise above its body (transient)
// and decay (sustain / tail). Two detector types per node:
//   Level : the bin's rise above its own body.
//   Flux  : spectral-flux style, the bin's rise above the body of itself AND its
//           neighbours (max filter across frequency, as in SuperFlux), so partials
//           that glide or wobble (vibrato, pitch bends) don't count as transients.
// Rise and decay are smoothed across neighbouring bins to avoid "musical noise".
//
// Processing happens only inside NODES (up to 8). Each node shapes a smooth
// bell-shaped region (frequency, Q) with its own attack / sustain gains, attack /
// release times, threshold (plus Adapt) and Focus: from every bin deciding for
// itself (0) to the whole region reacting as one (1, using the energy-weighted
// rise of the region). Overlapping nodes blend by weight. Bins outside every node
// pass through at exactly unity gain: with no nodes the engine is a pure delay.
//
// Everything is allocated in prepare(). Turning a node on/off fades it over 20 ms.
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
        dets.assign (maxBins, PointDetector {});
        for (auto* v : { &power, &riseL, &riseF, &decay, &tmp, &acc, &wsum })
            v->assign (maxBins, 0.0f);
        gainLin.assign (maxBins, 1.0f);
        for (auto& n : nodes)
        {
            n.w.assign (maxBins, 0.0f);
            n.gA.assign (maxBins, 0.0f);
            n.gS.assign (maxBins, 0.0f);
        }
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

    void setNode (int i, const NodeParams& p) noexcept
    {
        auto& n = nodes[(size_t) i];
        if (p.freq != n.p.freq || p.q != n.p.q) n.wDirty = true;
        n.p = p;
        n.sh.setTimes (p.dyn, frameRate);
        if (n.snap) { n.fade = p.on ? 1.0f : 0.0f; n.snap = false; }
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
    /** Detection history of each node for the GUI (on the heap: it is large). */
    std::unique_ptr<Scope[]> scope { new Scope[maxNodes] };

    static float displayFreq (int i) noexcept
    {
        return 20.0f * std::pow (1000.0f, (float) i / (float) (displayPoints - 1));
    }

private:
    struct Node
    {
        NodeParams p;
        Shaper sh;
        ScopeFeed feed;
        std::vector<float> w; // weight per bin, 0..1
        std::vector<float> gA, gS; // attack / sustain gain states (dB) per bin
        int k0 = 0, k1 = -1, centre = 0;
        float fade = 0.0f;
        bool snap = true, wDirty = true, gClear = true;
    };

    void configure (int newOrder)
    {
        order = newOrder;
        N = 1 << order;
        hop = N / overlap;
        bins = N / 2 + 1;
        fft = ffts[(size_t) (order - minOrder)].get();
        frameRate = rate / (double) hop;

        for (int n = 0; n < N; ++n) // periodic Hann
            window[(size_t) n] = 0.5f - 0.5f * std::cos (2.0f * kPi * (float) n / (float) N);

        // overlap-add normalisation for analysis*synthesis windows
        double a = 0.0;
        for (int k = 0; k < overlap; ++k)
        {
            const float w = window[(size_t) (k * hop)];
            a += (double) w * w;
        }
        norm = (float) (1.0 / a);

        pos = 0;
        hopCount = 0;
        for (int c = 0; c < maxChannels; ++c)
        {
            std::fill (inRing[c].begin(), inRing[c].end(), 0.0f);
            std::fill (scRing[c].begin(), scRing[c].end(), 0.0f);
            std::fill (outAcc[c].begin(), outAcc[c].end(), 0.0f);
        }
        for (auto& d : dets) d.reset();
        const float binScale = (float) N * 0.25f; // gate ≈ -80 dBFS per bin for a Hann-windowed sine
        coefs.set (frameRate, binScale * binScale * 1.0e-8f, true);
        fadeStep = (float) (1.0 / (fadeMs * 0.001 * frameRate));
        for (auto& n : nodes)
        {
            n.snap = n.wDirty = true;
            n.sh.reset();
            n.sh.setTimes (n.p.dyn, frameRate);
            std::fill (n.gA.begin(), n.gA.end(), 0.0f);
            std::fill (n.gS.begin(), n.gS.end(), 0.0f);
        }
    }

    float binFreq (int k) const noexcept { return (float) k * (float) rate / (float) N; }

    void updateNodeWeights (Node& n) noexcept
    {
        n.k0 = bins; n.k1 = -1;
        for (int k = 0; k < bins; ++k)
        {
            const float w = nodeWeight (binFreq (k), n.p.freq, n.p.q);
            // ignore the far tails: bins there are left exactly untouched
            n.w[(size_t) k] = w < 1.0e-4f ? 0.0f : w;
            if (w >= 1.0e-4f) { n.k0 = std::min (n.k0, k); n.k1 = k; }
        }
        n.centre = std::clamp ((int) std::lround (n.p.freq / (float) rate * (float) N), 0, bins - 1);
        n.wDirty = false;
    }

    static void smoothAcross (std::vector<float>& x, std::vector<float>& t, int bins) noexcept
    {
        for (int pass = 0; pass < 2; ++pass)
        {
            t[0] = x[0];
            t[(size_t) bins - 1] = x[(size_t) bins - 1];
            for (int k = 1; k < bins - 1; ++k)
                t[(size_t) k] = 0.25f * x[(size_t) k - 1] + 0.5f * x[(size_t) k] + 0.25f * x[(size_t) k + 1];
            std::swap (x, t);
        }
    }

    void processFrame() noexcept
    {
        for (auto& n : nodes)
            if (n.wDirty) updateNodeWeights (n);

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

        // --- per-bin detection, stereo-linked; every bin always runs, so detectors stay warm
        for (int k = 0; k < bins; ++k)
        {
            float p = 0.0f;
            for (int c = 0; c < nch; ++c)
            {
                const float* d = useSide ? scWork[c].data() : work[c].data();
                p = std::max (p, d[2 * k] * d[2 * k] + d[2 * k + 1] * d[2 * k + 1]);
            }
            power[(size_t) k] = p;
            dets[(size_t) k].process (p, coefs);
        }
        for (int k = 0; k < bins; ++k)
        {
            const auto& d = dets[(size_t) k];
            riseL[(size_t) k] = d.rise;
            decay[(size_t) k] = d.decay;
            // flux: rise above the body of this bin and its neighbours (vibrato / glides don't count)
            const float ref = std::max ({ d.bodyDb, dets[(size_t) std::max (0, k - 1)].bodyDb, dets[(size_t) std::min (bins - 1, k + 1)].bodyDb });
            riseF[(size_t) k] = d.ef < coefs.gate ? 0.0f : std::max (0.0f, d.fDb - ref);
        }
        smoothAcross (riseL, tmp, bins);
        smoothAcross (riseF, tmp, bins);
        smoothAcross (decay, tmp, bins);

        // --- nodes
        std::fill (acc.begin(), acc.begin() + bins, 0.0f);
        std::fill (wsum.begin(), wsum.begin() + bins, 0.0f);
        const float frameSec = (float) (1.0 / frameRate);
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            auto& n = nodes[i];
            if (n.p.on ? n.fade < 1.0f : n.fade > 0.0f)
                n.fade = std::clamp (n.fade + (n.p.on ? fadeStep : -fadeStep), 0.0f, 1.0f);

            const auto& rise = n.p.detector == DetectorType::Flux ? riseF : riseL;

            // whole-region detection: energy-weighted rise / decay (also drives Adapt and the scope)
            float e = 0.0f, er = 0.0f, ed = 0.0f;
            for (int k = n.k0; k <= n.k1; ++k)
            {
                const float we = n.w[(size_t) k] * power[(size_t) k];
                e += we; er += we * rise[(size_t) k]; ed += we * decay[(size_t) k];
            }
            const float nodeRise = e > 0.0f ? er / e : 0.0f, nodeDecay = e > 0.0f ? ed / e : 0.0f;
            n.sh.updateThreshold (nodeRise, n.p.dyn, coefs);

            if (n.fade <= 0.0f)
            {
                if (! n.gClear) { std::fill (n.gA.begin(), n.gA.end(), 0.0f); std::fill (n.gS.begin(), n.gS.end(), 0.0f); n.gClear = true; }
                n.feed.add (scope[i], nodeRise, n.sh.effThr, 0.0f, frameSec);
                continue;
            }
            n.gClear = false;

            const float f = std::clamp (n.p.focus, 0.0f, 1.0f);
            for (int k = n.k0; k <= n.k1; ++k)
            {
                const float r = rise[(size_t) k] + (nodeRise - rise[(size_t) k]) * f;
                const float d = decay[(size_t) k] + (nodeDecay - decay[(size_t) k]) * f;
                const float g = n.sh.step (n.gA[(size_t) k], n.gS[(size_t) k], r, d, n.p.attackDb, n.p.sustainDb, dets[(size_t) k].present);
                const float ww = n.w[(size_t) k] * n.fade;
                acc[(size_t) k] += ww * g;
                wsum[(size_t) k] += ww;
            }
            n.feed.add (scope[i], nodeRise, n.sh.effThr, (n.gA[(size_t) n.centre] + n.gS[(size_t) n.centre]) * n.fade, frameSec);
        }

        // one node: its bell-shaped gain; overlapping nodes: their weighted average (never stacked)
        for (int k = 0; k < bins; ++k)
            gainLin[(size_t) k] = wsum[(size_t) k] > 0.0f ? dbToGain (acc[(size_t) k] / std::max (1.0f, wsum[(size_t) k])) : 1.0f;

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
            auto& o = outAcc[c];
            for (int n = 0; n < N; ++n)
                o[(size_t) ((pos + n) & (N - 1))] += d[n] * window[(size_t) n] * norm;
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

    double rate = 48000.0, frameRate = 375.0;
    int order = 10, N = 1024, hop = 128, bins = 513, pos = 0, hopCount = 0, nch = 2;
    bool useSide = false;
    float norm = 1.0f, fadeStep = 0.1f;
    DetectionCoefs coefs;
    std::array<Node, maxNodes> nodes;

    std::vector<float> inRing[maxChannels], scRing[maxChannels], outAcc[maxChannels];
    std::vector<float> work[maxChannels], scWork[maxChannels];
    std::vector<PointDetector> dets;
    std::vector<float> window, power, riseL, riseF, decay, tmp, acc, wsum, gainLin;
};
} // namespace tr
