// Transcend - "Multiband" engine: 2..6 bands split by phase-compensated
// Linkwitz-Riley 24 dB/oct crossovers at exact frequencies. Each band has its
// own transient detector (with its own speed / sensitivity) and its own cut or boost. With all gains at
// 0 dB the bands sum to a flat (all-pass) response.
#pragma once

#include "DspCore.h"
#include <array>
#include <atomic>

namespace tr
{
class MultibandEngine
{
public:
    static constexpr int maxBands = 6;
    static constexpr int maxChannels = 2;

    void prepare (double newRate, int maxLookaheadSamples, int detectionDecimation = 1)
    {
        rate = newRate;
        decim = std::max (1, detectionDecimation);
        delay.prepare (maxChannels, maxLookaheadSamples);
        smoothCoef = onePoleCoef (0.35, rate);
        dirty = true;
        reset();
    }

    void reset()
    {
        delay.reset();
        for (auto& c : chans)
        {
            for (auto& x : c.split) x.reset();
            for (auto& x : c.detSplit) x.reset();
            for (auto& row : c.ap) for (auto& x : row) x.reset();
        }
        for (auto& d : dets) d.reset();
        gainsDb.fill (0.0f);
        gainLin.fill (1.0f);
        targetLin.fill (1.0f);
    }

    void setLookahead (int samples) noexcept { delay.setDelay (samples); }

    void setBands (int count, const float* crossovers /* count-1 values, Hz */, const Shape* shapes, const Dynamics* dyns)
    {
        count = std::clamp (count, 2, maxBands);
        if (count != numBands)
        {
            numBands = count;
            dirty = true;
        }
        // enforce strictly increasing crossovers (at least 1/6 octave apart)
        float prev = 0.0f;
        for (int i = 0; i < numBands - 1; ++i)
        {
            float f = std::clamp (crossovers[i], 20.0f, (float) (rate * 0.45));
            f = std::max (f, prev * 1.122f);
            if (f != xo[(size_t) i]) { xo[(size_t) i] = f; dirty = true; }
            prev = f;
        }
        for (int i = 0; i < numBands; ++i)
        {
            shape[(size_t) i] = shapes[i];
            detSet[(size_t) i].update (rate / decim, dyns[i]);
        }
    }

    void process (float* const* io, const float* const* side, int numChannels, int numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);
        const float* const* detIn = side != nullptr ? side : io;

        if (dirty)
        {
            for (auto& c : chans)
            {
                for (int k = 0; k < numBands - 1; ++k)
                {
                    c.split[(size_t) k].setup (xo[(size_t) k], rate);
                    c.detSplit[(size_t) k].setup (xo[(size_t) k], rate / decim);
                    for (int b = 0; b < maxBands; ++b)
                        c.ap[(size_t) b][(size_t) k].setup (xo[(size_t) k], rate);
                }
            }
            dirty = false;
        }

        const int nb = numBands;
        float bandBuf[maxBands];
        float bandPow[maxBands];

        for (int s = 0; s < numSamples; ++s)
        {
            // ---- detection tree at the base rate (magnitude only, no compensation needed)
            if (++decimCount >= decim)
            {
                decimCount = 0;
                for (int b = 0; b < nb; ++b) bandPow[b] = 0.0f;
                for (int c = 0; c < numChannels; ++c)
                {
                    auto& ch = chans[(size_t) c];
                    float rest = detIn[c][s];
                    for (int k = 0; k < nb - 1; ++k)
                    {
                        float lo, hi;
                        ch.detSplit[(size_t) k].split (rest, lo, hi);
                        bandPow[k] = std::max (bandPow[k], lo * lo);
                        rest = hi;
                    }
                    bandPow[nb - 1] = std::max (bandPow[nb - 1], rest * rest);
                }
                for (int b = 0; b < nb; ++b)
                    targetLin[(size_t) b] = dbToGain (transientGainDb (dets[(size_t) b].process (bandPow[b], detSet[(size_t) b]), shape[(size_t) b]));
            }
            for (int b = 0; b < nb; ++b)
                gainLin[(size_t) b] = targetLin[(size_t) b] + (gainLin[(size_t) b] - targetLin[(size_t) b]) * smoothCoef;

            // ---- audio tree on the look-ahead delayed signal
            for (int c = 0; c < numChannels; ++c)
            {
                auto& ch = chans[(size_t) c];
                float rest = delay.process (c, io[c][s]);
                for (int k = 0; k < nb - 1; ++k)
                {
                    float lo, hi;
                    ch.split[(size_t) k].split (rest, lo, hi);
                    bandBuf[k] = lo;
                    rest = hi;
                }
                bandBuf[nb - 1] = rest;

                float sum = 0.0f;
                for (int b = 0; b < nb; ++b)
                {
                    float x = bandBuf[b];
                    // phase-align with the higher splits this band never passed through
                    for (int k = b + 1; k < nb - 1; ++k)
                        x = ch.ap[(size_t) b][(size_t) k].process (x);
                    sum += x * gainLin[(size_t) b];
                }
                io[c][s] = sum;
            }
            delay.advance();
        }

        for (int b = 0; b < maxBands; ++b)
        {
            gainsDb[(size_t) b] = 20.0f * std::log10 (std::max (1.0e-6f, gainLin[(size_t) b]));
            meter[(size_t) b].store (b < nb ? gainsDb[(size_t) b] : 0.0f, std::memory_order_relaxed);
        }
    }

    std::array<std::atomic<float>, maxBands> meter {};

private:
    struct Channel
    {
        std::array<LR4, maxBands - 1> split, detSplit;
        std::array<std::array<LR4Allpass, maxBands - 1>, maxBands> ap;
    };

    double rate = 48000.0;
    int numBands = 4;
    bool dirty = true;
    std::array<float, maxBands - 1> xo { 120.0f, 800.0f, 4000.0f, 10000.0f, 16000.0f };
    std::array<Shape, maxBands> shape {};
    std::array<float, maxBands> gainsDb {}, gainLin {}, targetLin {};
    std::array<Detector, maxBands> dets;
    std::array<DetectorSettings, maxBands> detSet;
    std::array<Channel, maxChannels> chans;
    DelayLine delay;
    float smoothCoef = 0.0f;
    int decim = 1, decimCount = 0;
};
} // namespace tr
