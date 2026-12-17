// Offline verification of Transcend's DSP engines.
// Run: ./TranscendTests  (exit code 0 = all passed)
#include "../Source/dsp/MultibandEngine.h"
#include "../Source/dsp/NodeEngine.h"
#include "../Source/dsp/SpectralEngine.h"
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdio>
#include <functional>
#include <random>

using namespace tr;

static int failures = 0;
#define CHECK(cond, ...) do { if (cond) std::printf ("  [pass] "); else { std::printf ("  [FAIL] "); ++failures; } std::printf (__VA_ARGS__); std::printf ("\n"); } while (0)

constexpr double fs = 48000.0;

using Buf = std::vector<std::vector<float>>;
using ProcFn = std::function<void (float* const*, const float* const*, int, int)>;

static Buf makeNoise (int n, unsigned seed = 1)
{
    std::mt19937 rng (seed);
    std::normal_distribution<float> d (0.0f, 0.1f);
    Buf b (2, std::vector<float> ((size_t) n));
    for (auto& c : b) for (auto& x : c) x = d (rng);
    return b;
}

/** Drum-like test: a sustained pad plus decaying noise hits every 250 ms. */
static Buf makeDrums (int n)
{
    std::mt19937 rng (7);
    std::normal_distribution<float> d (0.0f, 1.0f);
    Buf b (2, std::vector<float> ((size_t) n));
    for (int i = 0; i < n; ++i)
    {
        const float t = (float) i / (float) fs;
        float pad = 0.05f * std::sin (2 * kPi * 220.0f * t) + 0.04f * std::sin (2 * kPi * 330.0f * t);
        const int sinceHit = i % 12000;
        float hit = sinceHit < 4800 ? 0.5f * d (rng) * std::exp (-(float) sinceHit / 300.0f) : 0.0f;
        b[0][(size_t) i] = b[1][(size_t) i] = pad + hit;
    }
    return b;
}

static Buf run (const ProcFn& f, Buf b, int block = 512)
{
    const int n = (int) b[0].size();
    for (int s = 0; s < n; s += block)
    {
        const int len = std::min (block, n - s);
        float* p[2] = { b[0].data() + s, b[1].data() + s };
        f (p, nullptr, 2, len);
    }
    return b;
}

static double maxErrDelayed (const Buf& in, const Buf& out, int latency)
{
    double e = 0;
    for (int c = 0; c < 2; ++c)
        for (size_t i = (size_t) latency; i < in[0].size(); ++i)
            e = std::max (e, (double) std::abs (out[c][i] - in[c][i - (size_t) latency]));
    return e;
}

/** Peak of each hit (first 3 ms) and the RMS of the pad region between hits. */
static void measure (const Buf& b, int latency, double& peak, double& padRms)
{
    peak = 0; double acc = 0; int cnt = 0;
    for (int hitStart = 12000 * 2; hitStart + 12000 < (int) b[0].size() - latency; hitStart += 12000)
    {
        for (int i = 0; i < 150; ++i)
            peak = std::max (peak, (double) std::abs (b[0][(size_t) (hitStart + i + latency)]));
        for (int i = 6000; i < 11000; ++i)
        {
            const double v = b[0][(size_t) (hitStart + i + latency)];
            acc += v * v; ++cnt;
        }
    }
    padRms = std::sqrt (acc / cnt);
}

static double db (double x) { return 20.0 * std::log10 (x + 1e-30); }

/** Band-limited energy of a signal around f (FFT based), for frequency-precision checks. */
static double bandEnergy (const std::vector<float>& x, float f, float widthOct)
{
    const int order = 15, N = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> d ((size_t) N * 2, 0.0f);
    for (int i = 0; i < N && i < (int) x.size(); ++i) d[(size_t) i] = x[(size_t) i];
    fft.performFrequencyOnlyForwardTransform (d.data());
    double e = 0;
    const float lo = f / std::pow (2.0f, widthOct / 2), hi = f * std::pow (2.0f, widthOct / 2);
    for (int k = 1; k < N / 2; ++k)
    {
        const float fk = (float) k * (float) fs / (float) N;
        if (fk >= lo && fk <= hi) e += (double) d[(size_t) k] * d[(size_t) k];
    }
    return e;
}

int runProcessorTests();

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    const int n = (int) fs * 4;

    std::printf ("Spectral engine\n");
    for (int order : { 8, 10, 12 })
    {
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        eng->setOrder (order);
        eng->setParams ({ Mode::Both, 0.0f, 0.0f }, 20.0f, 1.0f, 20.0f, 20000.0f);
        auto in = makeNoise (n);
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng->process (io, sc, c, s); }, in);
        const double e = maxErrDelayed (in, out, eng->getLatency());
        CHECK (db (e) < -100.0, "FFT %d: transparent at zero amount, null error %.1f dBFS", 1 << order, db (e));
    }
    {
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        auto in = makeDrums (n);
        double p0, r0; measure (in, 0, p0, r0);

        eng->setParams ({ Mode::Cut, 12.0f, 0.0f }, 20.0f, 0.6f, 20.0f, 20000.0f);
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng->process (io, sc, c, s); }, in);
        double p1, r1; measure (out, eng->getLatency(), p1, r1);
        CHECK (db (p1 / p0) < -4.0, "cut 12 dB: hit peak change %.1f dB", db (p1 / p0));
        CHECK (std::abs (db (r1 / r0)) < 1.0, "cut 12 dB: pad (sustain) change %.2f dB", db (r1 / r0));

        eng->prepare (fs);
        eng->setParams ({ Mode::Boost, 0.0f, 6.0f }, 20.0f, 0.6f, 20.0f, 20000.0f);
        out = run ([&] (auto io, auto sc, int c, int s) { eng->process (io, sc, c, s); }, in);
        measure (out, eng->getLatency(), p1, r1);
        CHECK (db (p1 / p0) > 2.0, "boost 6 dB: hit peak change +%.1f dB", db (p1 / p0));
        CHECK (std::abs (db (r1 / r0)) < 1.0, "boost 6 dB: pad change %.2f dB", db (r1 / r0));
    }

    std::printf ("Nodes engine\n");
    {
        NodeEngine eng;
        eng.prepare (fs, 512);
        eng.setLookahead (48);
        eng.setDetector (20.0f, 1.0f);
        for (int i = 0; i < 8; ++i)
            eng.setNode (i, { true, 100.0f * (float) (i + 1), 2.0f, { Mode::Both, 0.0f, 0.0f } });
        auto in = makeNoise (n);
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng.process (io, sc, c, s); }, in);
        const double e = maxErrDelayed (in, out, 48);
        CHECK (db (e) < -120.0, "8 nodes on, zero amount: null error %.1f dBFS", db (e));
    }
    {
        auto in = makeDrums (n);
        double p0, r0; measure (in, 0, p0, r0);
        NodeEngine eng;
        eng.prepare (fs, 512);
        eng.setLookahead (48);
        eng.setDetector (20.0f, 0.6f);
        eng.setNode (0, { true, 3000.0f, 0.7f, { Mode::Cut, 12.0f, 0.0f } });
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng.process (io, sc, c, s); }, in);
        double p1, r1; measure (out, 48, p1, r1);
        CHECK (db (p1 / p0) < -2.0, "node @3 kHz cut: hit peak change %.1f dB", db (p1 / p0));
        CHECK (std::abs (db (r1 / r0)) < 0.5, "node @3 kHz cut: pad (220/330 Hz) change %.2f dB", db (r1 / r0));

        // frequency precision: the removed energy must be centred on the node
        std::vector<float> diff (in[0].size() - 48);
        for (size_t i = 0; i < diff.size(); ++i) diff[i] = in[0][i] - out[0][i + 48];
        const double atNode = bandEnergy (diff, 3000.0f, 1.0f) / bandEnergy (in[0], 3000.0f, 1.0f);
        const double far1 = bandEnergy (diff, 300.0f, 1.0f) / bandEnergy (in[0], 300.0f, 1.0f);
        const double far2 = bandEnergy (diff, 15000.0f, 0.5f) / bandEnergy (in[0], 15000.0f, 0.5f);
        CHECK (atNode > 20 * far1 && atNode > 5 * far2,
               "precision: change at 3 kHz %.1f dB vs 300 Hz %.1f dB, 15 kHz %.1f dB",
               10 * std::log10 (atNode), 10 * std::log10 (far1), 10 * std::log10 (far2));
    }

    std::printf ("Multiband engine\n");
    for (int bands : { 2, 4, 6 })
    {
        MultibandEngine eng;
        eng.prepare (fs, 512);
        eng.setLookahead (0);
        eng.setDetector (20.0f, 1.0f);
        const float xo[5] = { 80.0f, 400.0f, 2000.0f, 7000.0f, 14000.0f };
        Shape sh[6];
        for (auto& s : sh) s = { Mode::Both, 0.0f, 0.0f };
        eng.setBands (bands, xo, sh);

        const int N = 1 << 15;
        Buf imp (2, std::vector<float> ((size_t) N, 0.0f));
        imp[0][0] = imp[1][0] = 1.0f;
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng.process (io, sc, c, s); }, imp);
        juce::dsp::FFT fft (15);
        std::vector<float> d ((size_t) N * 2, 0.0f);
        std::copy (out[0].begin(), out[0].end(), d.begin());
        fft.performFrequencyOnlyForwardTransform (d.data());
        double dev = 0;
        for (int k = 1; k < N / 2; ++k) dev = std::max (dev, std::abs (db (d[(size_t) k])));
        CHECK (dev < 0.01, "%d bands, zero amount: magnitude flat within %.4f dB", bands, dev);
    }
    {
        auto in = makeDrums (n);
        double p0, r0; measure (in, 0, p0, r0);
        MultibandEngine eng;
        eng.prepare (fs, 512);
        eng.setLookahead (48);
        eng.setDetector (20.0f, 0.6f);
        const float xo[5] = { 120.0f, 800.0f, 4000.0f, 10000.0f, 16000.0f };
        Shape sh[6] = { { Mode::Cut, 0, 0 }, { Mode::Cut, 0, 0 }, { Mode::Cut, 12, 0 }, { Mode::Cut, 12, 0 }, {}, {} };
        eng.setBands (4, xo, sh);
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng.process (io, sc, c, s); }, in);
        double p1, r1; measure (out, 48, p1, r1);
        CHECK (db (p1 / p0) < -2.0, "upper bands cut: hit peak change %.1f dB", db (p1 / p0));
        CHECK (std::abs (db (r1 / r0)) < 0.5, "upper bands cut: pad change %.2f dB", db (r1 / r0));
    }

    failures += runProcessorTests();

    std::printf (failures == 0 ? "\nALL TESTS PASSED\n" : "\n%d TEST(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
