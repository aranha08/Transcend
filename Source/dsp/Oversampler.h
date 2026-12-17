// Transcend - linear-phase polyphase halfband oversampler (2x / 4x / 8x).
//
// Filter lengths are chosen so the round-trip latency is an exact integer number
// of base-rate samples at every factor (stage k has (N_k - 1) divisible by 2^k).
// No fractional-delay approximation is needed, so the processed signal stays
// sample-aligned with the dry path: parallel mixing never comb-filters.
//
// Stage 1: 191 taps, Kaiser beta 10 (~100 dB rejection, flat to ~20.6 kHz @ 44.1 kHz)
// Stage 2:  65 taps, Stage 3: 33 taps (wide transitions are enough once the
// audio band is already protected by stage 1).
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace tr
{
class Oversampler
{
public:
    static constexpr int maxStages = 3;

    void prepare (int numChannels, int numStages, int maxBlock)
    {
        stages = numStages;
        channels = numChannels;
        blockMax = maxBlock;
        static const int lengths[maxStages] = { 191, 65, 33 };
        for (int s = 0; s < stages; ++s)
        {
            auto& st = stage[s];
            st.design (lengths[s], 10.0);
            st.ch.assign ((size_t) channels, {});
            for (auto& c : st.ch)
                c.init (st.taps);
            const int outLen = maxBlock << (s + 1);
            st.buf.assign ((size_t) channels, std::vector<float> ((size_t) outLen, 0.0f));
        }
        measureLatency();
    }

    void reset()
    {
        for (int s = 0; s < stages; ++s)
            for (auto& c : stage[s].ch) c.clear();
    }

    int getFactor() const noexcept { return 1 << stages; }
    int getLatency() const noexcept { return latency; }

    /** Upsamples `n` samples; returns per-channel pointers to n * factor samples. */
    float* const* up (const float* const* in, int n, int numCh = -1) noexcept
    {
        const int nc = numCh < 0 ? channels : std::min (numCh, channels);
        const float* const* src = in;
        int len = n;
        for (int s = 0; s < stages; ++s)
        {
            auto& st = stage[s];
            for (int c = 0; c < nc; ++c)
                st.upsample (c, src[c], st.buf[(size_t) c].data(), len);
            for (int c = 0; c < channels; ++c) upPtr[s][c] = st.buf[(size_t) c].data();
            src = upPtr[s];
            len *= 2;
        }
        return upPtr[stages - 1];
    }

    /** Downsamples the (processed) high-rate buffers returned by up() into `out` (n samples). */
    void down (float* const* out, int n, int numCh = -1) noexcept
    {
        const int nc = numCh < 0 ? channels : std::min (numCh, channels);
        int len = n << stages;
        for (int s = stages - 1; s >= 0; --s)
        {
            auto& st = stage[s];
            for (int c = 0; c < nc; ++c)
            {
                float* dst = s == 0 ? out[c] : stage[s - 1].buf[(size_t) c].data();
                st.downsample (c, st.buf[(size_t) c].data(), dst, len / 2);
            }
            len /= 2;
        }
    }

private:
    struct Channel
    {
        std::vector<float> upHist, downHist; // double-length rings for contiguous reads
        int upPos = 0, downPos = 0, upLen = 0, downLen = 0;

        void init (int taps)
        {
            upLen = (taps + 1) / 2;
            downLen = taps;
            upHist.assign ((size_t) upLen * 2, 0.0f);
            downHist.assign ((size_t) downLen * 2, 0.0f);
            upPos = downPos = 0;
        }
        void clear()
        {
            std::fill (upHist.begin(), upHist.end(), 0.0f);
            std::fill (downHist.begin(), downHist.end(), 0.0f);
            upPos = downPos = 0;
        }
    };

    struct Stage
    {
        int taps = 0;
        std::vector<float> h;               // full kernel
        std::vector<float> ph0, ph1;        // polyphase kernels (x2 gain for upsampling)
        std::vector<std::vector<float>> buf;
        std::vector<Channel> ch;

        static double besselI0 (double x)
        {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 50; ++k)
            {
                term *= (x / (2.0 * k)) * (x / (2.0 * k));
                sum += term;
            }
            return sum;
        }

        void design (int n, double beta)
        {
            taps = n;
            h.assign ((size_t) n, 0.0f);
            const double c = (n - 1) * 0.5;
            double sum = 0.0;
            std::vector<double> hd ((size_t) n);
            for (int i = 0; i < n; ++i)
            {
                const double t = i - c;
                const double sinc = t == 0.0 ? 0.5 : std::sin (3.14159265358979323846 * t * 0.5) / (3.14159265358979323846 * t);
                const double r = t / c;
                const double w = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / besselI0 (beta);
                hd[(size_t) i] = sinc * w;
                // enforce exact halfband zeros
                if (t != 0.0 && ((int) std::lround (std::abs (t)) % 2 == 0)) hd[(size_t) i] = 0.0;
                sum += hd[(size_t) i];
            }
            for (int i = 0; i < n; ++i) h[(size_t) i] = (float) (hd[(size_t) i] / sum);

            ph0.clear(); ph1.clear();
            for (int i = 0; i < n; ++i)
                (i % 2 == 0 ? ph0 : ph1).push_back (2.0f * h[(size_t) i]);
        }

        void upsample (int c, const float* in, float* out, int n) noexcept
        {
            auto& s = ch[(size_t) c];
            const int L = s.upLen;
            for (int m = 0; m < n; ++m)
            {
                s.upPos = (s.upPos == 0 ? L : s.upPos) - 1;
                s.upHist[(size_t) s.upPos] = s.upHist[(size_t) (s.upPos + L)] = in[m];
                const float* x = s.upHist.data() + s.upPos; // x[0] = newest
                float a = 0.0f, b = 0.0f;
                for (size_t j = 0; j < ph0.size(); ++j) a += ph0[j] * x[j];
                for (size_t j = 0; j < ph1.size(); ++j) if (ph1[j] != 0.0f) b += ph1[j] * x[j];
                out[2 * m] = a;
                out[2 * m + 1] = b;
            }
        }

        void downsample (int c, const float* in, float* out, int n) noexcept
        {
            auto& s = ch[(size_t) c];
            const int L = s.downLen;
            auto push = [&] (float x)
            {
                s.downPos = (s.downPos == 0 ? L : s.downPos) - 1;
                s.downHist[(size_t) s.downPos] = s.downHist[(size_t) (s.downPos + L)] = x;
            };
            for (int m = 0; m < n; ++m)
            {
                // output is taken on the even phase so the round-trip delay is a whole sample count
                push (in[2 * m]);
                const float* v = s.downHist.data() + s.downPos; // v[0] = newest
                float acc = 0.0f;
                for (int i = 0; i < L; ++i)
                    if (h[(size_t) i] != 0.0f) acc += h[(size_t) i] * v[i];
                out[m] = acc;
                push (in[2 * m + 1]);
            }
        }
    };

    void measureLatency()
    {
        // run an impulse through the chain and locate the peak of the response
        const int n = 512;
        std::vector<std::vector<float>> io ((size_t) channels, std::vector<float> ((size_t) n, 0.0f));
        for (auto& c : io) c[0] = 1.0f;
        for (int start = 0; start < n; start += blockMax)
        {
            const int len = std::min (blockMax, n - start);
            std::vector<float*> ptr;
            for (auto& c : io) ptr.push_back (c.data() + start);
            float* const* hi = up (ptr.data(), len);
            (void) hi;
            down (ptr.data(), len);
        }
        int best = 0;
        for (int i = 1; i < n; ++i)
            if (std::abs (io[0][(size_t) i]) > std::abs (io[0][(size_t) best])) best = i;
        latency = best;
        reset();
    }

    Stage stage[maxStages];
    float* upPtr[maxStages][2] {};
    int stages = 1, channels = 2, latency = 0, blockMax = 512;
};
} // namespace tr
