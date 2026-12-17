// Transcend - "Nodes" engine: up to 8 dynamic bells placed at exact frequencies.
// Each node listens to its own band (bandpass detector at the node's frequency/Q),
// finds transients there, and drives a constant-Q bell on the (look-ahead delayed)
// audio. Zero-latency apart from the optional look-ahead.
#pragma once

#include "DspCore.h"
#include <array>
#include <atomic>

namespace tr
{
class NodeEngine
{
public:
    static constexpr int maxNodes = 8;
    static constexpr int maxChannels = 2;

    struct NodeParams
    {
        bool on = false;
        float freq = 1000.0f;
        float q = 1.0f;
        Shape shape;
    };

    /** detectionDecimation: detection runs at rate / decimation (the base rate when oversampling). */
    void prepare (double newRate, int maxLookaheadSamples, int detectionDecimation = 1)
    {
        rate = newRate;
        decim = std::max (1, detectionDecimation);
        delay.prepare (maxChannels, maxLookaheadSamples);
        smoothCoef = onePoleCoef (0.35, rate);
        for (auto& n : nodes)
            n.dirty = true;
        reset();
    }

    void reset()
    {
        delay.reset();
        for (auto& n : nodes)
        {
            n.det.reset();
            n.gainDb = 0.0f;
            n.A = n.targetA = 1.0f;
            for (int c = 0; c < maxChannels; ++c) { n.detFilt[c].reset(); n.bellFilt[c].reset(); }
        }
    }

    void setLookahead (int samples) noexcept { delay.setDelay (samples); }
    int getLookahead() const noexcept { return delay.delay; }

    void setDetector (float speedMs, float sensitivity) noexcept { det.set (rate / decim, speedMs, sensitivity); }

    void setNode (int i, const NodeParams& p) noexcept
    {
        auto& n = nodes[(size_t) i];
        if (p.freq != n.p.freq || p.q != n.p.q)
            n.dirty = true;
        if (p.on && ! n.p.on)
        {
            n.det.reset();
            n.gainDb = 0.0f;
            n.A = n.targetA = 1.0f;
        }
        n.p = p;
    }

    /** In-place processing. `side` may be null (detect from the input itself). */
    void process (float* const* io, const float* const* side, int numChannels, int numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);
        const float* const* detIn = side != nullptr ? side : io;

        for (auto& n : nodes)
        {
            if (n.dirty)
            {
                for (int c = 0; c < maxChannels; ++c)
                {
                    // retain states so moving a node never clicks
                    auto keep = [] (Svf& f, double fr, double q, double fs)
                    { const float a = f.ic1, b = f.ic2; f.setup (fr, q, fs); f.ic1 = a; f.ic2 = b; };
                    keep (n.detFilt[c], n.p.freq, n.p.q, rate / decim);
                    keep (n.bellFilt[c], n.p.freq, n.p.q, rate);
                }
                n.baseK = 1.0f / std::max (0.05f, n.p.q);
                n.dirty = false;
            }
        }

        for (int s = 0; s < numSamples; ++s)
        {
            // 1) detection at the base rate (stereo-linked: loudest channel wins)
            if (++decimCount >= decim)
            {
                decimCount = 0;
                for (auto& n : nodes)
                {
                    if (! n.p.on) { n.targetA = 1.0f; continue; }
                    float pw = 0.0f;
                    for (int c = 0; c < numChannels; ++c)
                    {
                        const float b = n.detFilt[c].bandpass (detIn[c][s]);
                        pw = std::max (pw, b * b);
                    }
                    const float gDb = transientGainDb (n.det.process (pw, det), n.p.shape);
                    n.targetA = std::exp (gDb * 0.05756462732485115f); // 10^(dB/40)
                }
            }

            // 2) audio: look-ahead delay, then the bell chain (gain smoothed per sample)
            for (auto& n : nodes)
                n.A = n.targetA + (n.A - n.targetA) * smoothCoef;

            for (int c = 0; c < numChannels; ++c)
            {
                float y = delay.process (c, io[c][s]);
                for (auto& n : nodes)
                {
                    if (! n.p.on && std::abs (n.A - 1.0f) < 1.0e-6f)
                        continue;
                    y = n.bellFilt[c].bell (y, n.baseK, n.A);
                }
                io[c][s] = y;
            }
            delay.advance();
        }

        for (size_t i = 0; i < nodes.size(); ++i)
        {
            nodes[i].gainDb = 40.0f * std::log10 (std::max (1.0e-6f, nodes[i].A));
            meter[i].store (nodes[i].gainDb, std::memory_order_relaxed);
        }
    }

    /** Current gain (dB) of each node for the GUI. */
    std::array<std::atomic<float>, maxNodes> meter {};

private:
    struct Node
    {
        NodeParams p;
        Detector det;
        Svf detFilt[maxChannels], bellFilt[maxChannels];
        float gainDb = 0.0f, baseK = 1.0f, A = 1.0f, targetA = 1.0f;
        bool dirty = true;
    };

    double rate = 48000.0;
    DetectorSettings det;
    std::array<Node, maxNodes> nodes;
    DelayLine delay;
    float smoothCoef = 0.0f;
    int decim = 1, decimCount = 0;
};
} // namespace tr
