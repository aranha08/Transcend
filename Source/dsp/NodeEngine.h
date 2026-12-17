// Transcend - "Nodes" engine: up to 8 dynamic bells placed at exact frequencies.
// Each node listens to its own band (bandpass detector at the node's frequency/Q),
// separates transient and sustain (see DspCore.h), and drives a constant-Q bell on
// the (look-ahead delayed) audio. Zero latency apart from the optional look-ahead.
//
// Switching a node on or off never clicks: its detector keeps running while it is
// off (so it never mistakes the current sound for a fresh onset), and its bell
// fades in or out over 20 ms in the dB domain.
#pragma once

#include "DspCore.h"
#include <array>
#include <atomic>
#include <memory>

namespace tr
{
class NodeEngine
{
public:
    static constexpr int maxNodes = 8;
    static constexpr int maxChannels = 2;
    static constexpr double fadeMs = 20.0;

    using NodeParams = tr::NodeParams;

    /** detectionDecimation: detection runs at rate / decimation (the base rate when oversampling). */
    void prepare (double newRate, int maxLookaheadSamples, int detectionDecimation = 1)
    {
        rate = newRate;
        decim = std::max (1, detectionDecimation);
        detRate = rate / decim;
        coefs.set (detRate, 1.0e-7f, false);
        delay.prepare (maxChannels, maxLookaheadSamples);
        smoothCoef = onePoleCoef (0.35, rate);
        fadeStep = (float) (1.0 / (fadeMs * 0.001 * rate));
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
            n.sh.reset();
            n.g = n.gA = n.gS = 0.0f;
            n.A = n.targetA = n.Aeff = 1.0f;
            n.snapFade = true; // the first settings after a reset apply at once, without a fade
            for (int c = 0; c < maxChannels; ++c) { n.detFilt[c].reset(); n.bellFilt[c].reset(); }
        }
    }

    void setLookahead (int samples) noexcept { delay.setDelay (samples); }
    int getLookahead() const noexcept { return delay.delay; }

    void setNode (int i, const NodeParams& p) noexcept
    {
        auto& n = nodes[(size_t) i];
        if (p.freq != n.p.freq || p.q != n.p.q)
            n.dirty = true;
        n.p = p;
        n.sh.setTimes (p.dyn, detRate);
        if (n.snapFade)
        {
            n.fade = p.on ? 1.0f : 0.0f;
            n.snapFade = false;
        }
    }

    /** In-place processing. `side` may be null (detect from the input itself). */
    void process (float* const* io, const float* const* side, int numChannels, int numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);
        const float* const* detIn = side != nullptr ? side : io;
        const float dt = (float) (1.0 / detRate);

        for (auto& n : nodes)
        {
            if (n.dirty)
            {
                for (int c = 0; c < maxChannels; ++c)
                {
                    // retain states so moving a node never clicks
                    auto keep = [] (Svf& f, double fr, double q, double fs)
                    { const float a = f.ic1, b = f.ic2; f.setup (fr, q, fs); f.ic1 = a; f.ic2 = b; };
                    keep (n.detFilt[c], n.p.freq, n.p.q, detRate);
                    keep (n.bellFilt[c], n.p.freq, n.p.q, rate);
                }
                n.baseK = 1.0f / std::max (0.05f, n.p.q);
                n.dirty = false;
            }
        }

        for (int s = 0; s < numSamples; ++s)
        {
            // 1) detection at the base rate, for every node, on or off (stereo-linked: loudest channel wins)
            if (++decimCount >= decim)
            {
                decimCount = 0;
                for (size_t i = 0; i < nodes.size(); ++i)
                {
                    auto& n = nodes[i];
                    float pw = 0.0f;
                    for (int c = 0; c < numChannels; ++c)
                    {
                        const float b = n.detFilt[c].bandpass (detIn[c][s]);
                        pw = std::max (pw, b * b);
                    }
                    n.det.process (pw, coefs);
                    n.sh.updateThreshold (n.det.rise, n.p.dyn, coefs);
                    n.g = n.sh.step (n.gA, n.gS, n.det.rise, n.det.decay, n.p.attackDb, n.p.sustainDb, n.det.present);
                    n.targetA = std::exp (n.g * 0.05756462732485115f); // 10^(dB/40)
                    n.feed.add (scope[i], n.det.rise, n.sh.effThr, n.g * n.fade, dt);
                }
            }

            // 2) gain interpolation and on/off fades (per sample)
            for (auto& n : nodes)
            {
                n.A = n.targetA + (n.A - n.targetA) * smoothCoef;
                if (n.p.on ? n.fade < 1.0f : n.fade > 0.0f)
                    n.fade = std::clamp (n.fade + (n.p.on ? fadeStep : -fadeStep), 0.0f, 1.0f);
                // fade in the dB domain: A^fade
                n.Aeff = n.fade >= 1.0f ? n.A : (n.fade <= 0.0f ? 1.0f : std::exp (n.fade * std::log (n.A)));
                n.idle = ! n.p.on && n.fade <= 0.0f;
            }

            // 3) audio: look-ahead delay, then the bell chain
            for (int c = 0; c < numChannels; ++c)
            {
                float y = delay.process (c, io[c][s]);
                for (auto& n : nodes)
                {
                    if (n.idle)
                        continue;
                    y = n.bellFilt[c].bell (y, n.baseK, n.Aeff);
                }
                io[c][s] = y;
            }
            delay.advance();

            // an idle bell starts from a clean state next time (its contribution fades in from zero)
            for (auto& n : nodes)
                if (n.idle && (n.bellFilt[0].ic1 != 0.0f || n.bellFilt[0].ic2 != 0.0f))
                    for (int c = 0; c < maxChannels; ++c) n.bellFilt[c].reset();
        }

        for (size_t i = 0; i < nodes.size(); ++i)
            meter[i].store (40.0f * std::log10 (std::max (1.0e-6f, nodes[i].Aeff)), std::memory_order_relaxed);
    }

    /** Current gain (dB) of each node for the GUI. */
    std::array<std::atomic<float>, maxNodes> meter {};
    /** Detection history of each node for the GUI (on the heap: it is large). */
    std::unique_ptr<Scope[]> scope { new Scope[maxNodes] };

private:
    struct Node
    {
        NodeParams p;
        PointDetector det;
        Shaper sh;
        ScopeFeed feed;
        Svf detFilt[maxChannels], bellFilt[maxChannels];
        float g = 0.0f, gA = 0.0f, gS = 0.0f, baseK = 1.0f, A = 1.0f, targetA = 1.0f, Aeff = 1.0f, fade = 0.0f;
        bool dirty = true, snapFade = true, idle = true;
    };

    double rate = 48000.0, detRate = 48000.0;
    DetectionCoefs coefs;
    std::array<Node, maxNodes> nodes;
    DelayLine delay;
    float smoothCoef = 0.0f, fadeStep = 0.001f;
    int decim = 1, decimCount = 0;
};
} // namespace tr
