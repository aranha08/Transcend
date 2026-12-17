// Transcend - "Spectral" engine: STFT transient processing per FFT bin.
// 8x overlap, Hann analysis + synthesis windows (perfect reconstruction),
// per-bin differential-envelope detection, cross-bin smoothing to avoid
// "musical noise", and a frequency range with soft 1/3-octave edges.
// Latency equals the FFT size.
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
    static constexpr int displayPoints = 256;

    SpectralEngine()
    {
        for (int o = minOrder; o <= maxOrder; ++o)
            ffts[(size_t) (o - minOrder)] = std::make_unique<juce::dsp::FFT> (o);
    }

    void prepare (double newRate)
    {
        rate = newRate;
        const size_t maxN = (size_t) 1 << maxOrder;
        for (int c = 0; c < maxChannels; ++c)
        {
            inRing[c].assign (maxN, 0.0f);
            scRing[c].assign (maxN, 0.0f);
            outAcc[c].assign (maxN, 0.0f);
            work[c].assign (maxN * 2, 0.0f);
            scWork[c].assign (maxN * 2, 0.0f);
        }
        window.assign (maxN, 0.0f);
        dets.assign (maxN / 2 + 1, Detector {});
        excess.assign (maxN / 2 + 1, 0.0f);
        tmp.assign (maxN / 2 + 1, 0.0f);
        gainLin.assign (maxN / 2 + 1, 1.0f);
        weight.assign (maxN / 2 + 1, 1.0f);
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

    void setParams (const Shape& s, float speedMs, float sensitivity, float lowHz, float highHz)
    {
        shape = s;
        speed = speedMs;
        sens = sensitivity;
        if (lowHz != lo || highHz != hi)
        {
            lo = lowHz; hi = highHz;
            weightsDirty = true;
        }
        updateDetector();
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
    void configure (int newOrder)
    {
        order = newOrder;
        N = 1 << order;
        hop = N / overlap;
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
        weightsDirty = true;
        updateDetector();
    }

    void updateDetector()
    {
        // detectors run once per hop; gate ≈ -80 dBFS per bin for a Hann-windowed sine
        const float binScale = (float) N * 0.25f;
        det.set (rate / (double) hop, std::max (speed, 1000.0f * (float) hop / (float) rate), sens,
                 binScale * binScale * 1.0e-8f);
        det.fastAtt = 0.0f; // react within one frame
    }

    void updateWeights()
    {
        const int bins = N / 2 + 1;
        const float edge = 1.2599f; // 1/3 octave fade
        for (int k = 0; k < bins; ++k)
        {
            const float f = (float) k * (float) rate / (float) N;
            float w = 1.0f;
            if (f < lo) w = smoothstep (lo / edge, lo, f);
            if (f > hi) w = std::min (w, 1.0f - smoothstep (hi, hi * edge, f));
            weight[(size_t) k] = w;
        }
        weightsDirty = false;
    }

    void processFrame() noexcept
    {
        if (weightsDirty) updateWeights();
        const int bins = N / 2 + 1;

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

        // --- detection, stereo-linked
        for (int k = 0; k < bins; ++k)
        {
            float p = 0.0f;
            for (int c = 0; c < nch; ++c)
            {
                const float* d = useSide ? scWork[c].data() : work[c].data();
                p = std::max (p, d[2 * k] * d[2 * k] + d[2 * k + 1] * d[2 * k + 1]);
            }
            const float e = detectors (k, p); // always run, so detectors stay warm when the range moves
            excess[(size_t) k] = weight[(size_t) k] > 0.0f ? e : 0.0f;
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

        for (int k = 0; k < bins; ++k)
        {
            const float gDb = transientGainDb (excess[(size_t) k], shape) * weight[(size_t) k];
            gainLin[(size_t) k] = dbToGain (gDb);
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

    float detectors (int k, float p) noexcept
    {
        auto& d = dets[(size_t) k];
        d.ef = p > d.ef ? det.fastAtt * d.ef + (1.0f - det.fastAtt) * p
                        : det.fastRel * d.ef + (1.0f - det.fastRel) * p;
        return d.fromFast (det);
    }

    std::array<std::unique_ptr<juce::dsp::FFT>, (size_t) (maxOrder - minOrder + 1)> ffts;
    juce::dsp::FFT* fft = nullptr;

    double rate = 48000.0;
    int order = 10, N = 1024, hop = 128, pos = 0, hopCount = 0, nch = 2;
    bool useSide = false, weightsDirty = true;
    float norm = 1.0f, speed = 20.0f, sens = 0.5f, lo = 20.0f, hi = 20000.0f;
    Shape shape;
    DetectorSettings det;

    std::vector<float> inRing[maxChannels], scRing[maxChannels], outAcc[maxChannels];
    std::vector<float> work[maxChannels], scWork[maxChannels];
    std::vector<Detector> dets;
    std::vector<float> window, excess, tmp, gainLin, weight;
};
} // namespace tr
