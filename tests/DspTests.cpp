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
void runBenchOnly (int engine, int os);

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    if (argc == 4 && juce::String (argv[1]) == "--bench") // --bench <engine 0..2> <oversampling 0..3>
    {
        runBenchOnly (juce::String (argv[2]).getIntValue(), juce::String (argv[3]).getIntValue());
        return 0;
    }
    const int n = (int) fs * 4;

    std::printf ("Spectral engine\n");
    for (int order : { 8, 10, 12 })
    {
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        eng->setOrder (order);
        eng->setParams ({ Mode::Cut, 0.0f, 0.0f }, 20.0f, 1.0f, 20.0f, 20000.0f);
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

    std::printf ("Spectral engine with nodes\n");
    // step-tone signal: steady 300 Hz and 6 kHz tones that jump +9 dB for 120 ms every 500 ms
    auto makeSteps = [&]
    {
        Buf b (2, std::vector<float> ((size_t) n));
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) i / (float) fs;
            const float lvl = (i % 24000) < 5760 ? 2.818f : 1.0f;
            b[0][(size_t) i] = b[1][(size_t) i] = 0.03f * lvl * (std::sin (2 * kPi * 300.0f * t) + std::sin (2 * kPi * 6000.0f * t));
        }
        return b;
    };
    auto removedAt = [&] (const Buf& in, const Buf& out, int lat, float f)
    {
        std::vector<float> diff (in[0].size() - (size_t) lat - 24000);
        for (size_t i = 0; i < diff.size(); ++i) diff[i] = in[0][i + 24000] - out[0][i + 24000 + (size_t) lat];
        return bandEnergy (diff, f, 1.0f) / bandEnergy (in[0], f, 1.0f);
    };
    {
        // nodes placed with zero amount, range at zero: transparent
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        eng->setRange ({ Mode::Cut, 0.0f, 0.0f }, true, 20.0f, 20000.0f);
        eng->setGlobalDynamics (20.0f, 1.0f);
        for (int i = 0; i < 8; ++i)
            eng->setNode (i, { true, 100.0f * (float) (i + 1), 2.0f, { Mode::Boost, 0.0f, 0.0f }, { 20.0f, 1.0f } });
        auto in = makeNoise (n);
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng->process (io, sc, c, s); }, in);
        const double e = maxErrDelayed (in, out, eng->getLatency());
        CHECK (db (e) < -100.0, "8 nodes placed, zero amount: null error %.1f dBFS", db (e));
    }
    {
        // range off, one node at 6 kHz: only its region is processed
        auto in = makeSteps();
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        eng->setRange ({ Mode::Cut, 12.0f, 0.0f }, false, 20.0f, 20000.0f);
        eng->setGlobalDynamics (60.0f, 0.6f);
        eng->setNode (0, { true, 6000.0f, 1.0f, { Mode::Cut, 12.0f, 0.0f }, { 60.0f, 0.6f } });
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng->process (io, sc, c, s); }, in);
        const double hiR = removedAt (in, out, eng->getLatency(), 6000.0f), loR = removedAt (in, out, eng->getLatency(), 300.0f);
        CHECK (hiR > 0.01 && hiR > 1000.0 * loR, "node @6 kHz, range off: changes 6 kHz by %.1f dB, 300 Hz by %.1f dB",
               10 * std::log10 (hiR), 10 * std::log10 (loR + 1e-30));

        // a cut node and a boost node side by side, each with its own speed
        eng->prepare (fs);
        eng->setRange ({ Mode::Cut, 0.0f, 0.0f }, false, 20.0f, 20000.0f);
        eng->setGlobalDynamics (20.0f, 0.6f);
        eng->setNode (0, { true, 300.0f, 1.0f, { Mode::Cut, 9.0f, 0.0f }, { 80.0f, 0.6f } });
        eng->setNode (1, { true, 6000.0f, 1.0f, { Mode::Boost, 0.0f, 9.0f }, { 20.0f, 0.6f } });
        out = run ([&] (auto io, auto sc, int c, int s) { eng->process (io, sc, c, s); }, in);
        auto level = [&] (const Buf& b, int lat, float f)
        {
            std::vector<float> x (b[0].begin() + 24000 + lat, b[0].end());
            return bandEnergy (x, f, 1.0f) / (double) x.size();
        };
        const int lat = eng->getLatency();
        const double lowChange = 10 * std::log10 (level (out, lat, 300.0f) / level (in, 0, 300.0f));
        const double highChange = 10 * std::log10 (level (out, lat, 6000.0f) / level (in, 0, 6000.0f));
        CHECK (lowChange < -0.5 && highChange > 0.3, "cut node @300 Hz %.2f dB, boost node @6 kHz +%.2f dB (energy over the run)", lowChange, highChange);
    }
    {
        // switching a node on mid-stream: detectors stay warm, the node fades in: no burst on a steady sound
        Buf in (2, std::vector<float> ((size_t) n));
        for (int i = 0; i < n; ++i)
            in[0][(size_t) i] = in[1][(size_t) i] = 0.1f * std::sin (2 * kPi * 1000.0f * (float) i / (float) fs);
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        eng->setRange ({ Mode::Cut, 0.0f, 0.0f }, true, 20.0f, 20000.0f);
        eng->setGlobalDynamics (20.0f, 0.5f);
        NodeParams np { false, 1000.0f, 1.0f, { Mode::Boost, 0.0f, 24.0f }, { 20.0f, 0.5f } };
        eng->setNode (0, np);
        Buf out = in;
        const int half = n / 2;
        for (int s = 0; s < n; s += 512)
        {
            if (s >= half && ! np.on) { np.on = true; eng->setNode (0, np); }
            float* p[2] = { out[0].data() + s, out[1].data() + s };
            eng->process (p, nullptr, 2, std::min (512, n - s));
        }
        double err = 0;
        for (int i = half; i < n; ++i) err = std::max (err, (double) std::abs (out[0][(size_t) i] - in[0][(size_t) (i - eng->getLatency())]));
        CHECK (db (err) < -90.0, "spectral node switched on during a steady tone: deviation %.1f dBFS (no burst)", db (err));
    }

    std::printf ("Nodes engine\n");
    {
        NodeEngine eng;
        eng.prepare (fs, 512);
        eng.setLookahead (48);
        for (int i = 0; i < 8; ++i)
            eng.setNode (i, { true, 100.0f * (float) (i + 1), 2.0f, { Mode::Boost, 0.0f, 0.0f }, { 20.0f, 1.0f } });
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
        eng.setNode (0, { true, 3000.0f, 0.7f, { Mode::Cut, 12.0f, 0.0f }, { 20.0f, 0.6f } });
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
    {
        // per-node dynamics: two nodes in one engine, each with its own speed and sensitivity.
        // Test signal: steady 300 Hz and 6 kHz tones that jump +9 dB for 120 ms every 500 ms,
        // a moderate onset whose treatment depends clearly on speed and sensitivity.
        Buf in (2, std::vector<float> ((size_t) n));
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) i / (float) fs;
            const float lvl = (i % 24000) < 5760 ? 2.818f : 1.0f;
            in[0][(size_t) i] = in[1][(size_t) i] = 0.03f * lvl * (std::sin (2 * kPi * 300.0f * t) + std::sin (2 * kPi * 6000.0f * t));
        }
        auto removed = [&] (Dynamics lowNode, Dynamics highNode, double& lowE, double& highE)
        {
            NodeEngine eng;
            eng.prepare (fs, 512);
            eng.setLookahead (48);
            eng.setNode (0, { true, 300.0f, 1.0f, { Mode::Cut, 12.0f, 0.0f }, lowNode });
            eng.setNode (1, { true, 6000.0f, 1.0f, { Mode::Cut, 12.0f, 0.0f }, highNode });
            auto out = run ([&] (auto io, auto sc, int c, int s) { eng.process (io, sc, c, s); }, in);
            // skip the first 0.5 s: the detectors start from silence, so the very first onset is huge
            std::vector<float> diff (in[0].size() - 48 - 24000);
            for (size_t i = 0; i < diff.size(); ++i) diff[i] = in[0][i + 24000] - out[0][i + 24000 + 48];
            lowE = bandEnergy (diff, 300.0f, 1.0f);
            highE = bandEnergy (diff, 6000.0f, 1.0f);
        };
        double l1, h1, l2, h2, l3, h3;
        removed ({ 20.0f, 0.6f }, { 20.0f, 0.6f }, l1, h1);
        removed ({ 20.0f, 0.6f }, { 150.0f, 0.6f }, l2, h2);
        removed ({ 20.0f, 0.6f }, { 20.0f, 0.1f }, l3, h3);
        CHECK (h2 > 1.5 * h1 && std::abs (10 * std::log10 (l2 / l1)) < 0.5,
               "per-node speed: slower node 2 treats %.1f dB more, node 1 unchanged (%.2f dB)",
               10 * std::log10 (h2 / h1), 10 * std::log10 (l2 / l1));
        CHECK (h3 < 0.7 * h1 && std::abs (10 * std::log10 (l3 / l1)) < 0.5,
               "per-node sensitivity: less sensitive node 2 treats %.1f dB less, node 1 unchanged (%.2f dB)",
               10 * std::log10 (h1 / h3), 10 * std::log10 (l3 / l1));
    }

    {
        // switching a node on mid-stream: no burst on a steady sound
        Buf in (2, std::vector<float> ((size_t) n));
        for (int i = 0; i < n; ++i)
            in[0][(size_t) i] = in[1][(size_t) i] = 0.1f * std::sin (2 * kPi * 1000.0f * (float) i / (float) fs);
        NodeEngine eng;
        eng.prepare (fs, 512);
        eng.setLookahead (48);
        NodeParams np { false, 1000.0f, 1.0f, { Mode::Boost, 0.0f, 24.0f }, { 20.0f, 0.5f } };
        eng.setNode (0, np);
        Buf out = in;
        const int half = n / 2;
        for (int s = 0; s < n; s += 512)
        {
            if (s >= half && ! np.on) { np.on = true; eng.setNode (0, np); }
            float* p[2] = { out[0].data() + s, out[1].data() + s };
            eng.process (p, nullptr, 2, std::min (512, n - s));
        }
        double err = 0;
        for (int i = half; i < n; ++i) err = std::max (err, (double) std::abs (out[0][(size_t) i] - in[0][(size_t) (i - 48)]));
        CHECK (db (err) < -90.0, "node switched on during a steady tone: deviation %.1f dBFS (no burst)", db (err));
    }

    std::printf ("Multiband engine\n");
    for (int bands : { 2, 4, 6 })
    {
        MultibandEngine eng;
        eng.prepare (fs, 512);
        eng.setLookahead (0);
        const float xo[5] = { 80.0f, 400.0f, 2000.0f, 7000.0f, 14000.0f };
        Shape sh[6];
        Dynamics dy[6];
        for (auto& s : sh) s = { Mode::Boost, 0.0f, 0.0f };
        for (auto& d : dy) d = { 20.0f, 1.0f };
        eng.setBands (bands, xo, sh, dy);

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
        const float xo[5] = { 120.0f, 800.0f, 4000.0f, 10000.0f, 16000.0f };
        Shape sh[6] = { { Mode::Cut, 0, 0 }, { Mode::Cut, 0, 0 }, { Mode::Cut, 12, 0 }, { Mode::Cut, 12, 0 }, {}, {} };
        Dynamics dy[6];
        for (auto& d : dy) d = { 20.0f, 0.6f };
        eng.setBands (4, xo, sh, dy);
        auto out = run ([&] (auto io, auto sc, int c, int s) { eng.process (io, sc, c, s); }, in);
        double p1, r1; measure (out, 48, p1, r1);
        CHECK (db (p1 / p0) < -2.0, "upper bands cut: hit peak change %.1f dB", db (p1 / p0));
        CHECK (std::abs (db (r1 / r0)) < 0.5, "upper bands cut: pad change %.2f dB", db (r1 / r0));
    }

    failures += runProcessorTests();

    std::printf (failures == 0 ? "\nALL TESTS PASSED\n" : "\n%d TEST(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
