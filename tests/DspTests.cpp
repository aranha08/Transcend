// Offline verification of Transcend's DSP engines.
// Run: ./TranscendTests  (exit code 0 = all passed)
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

/**
    Gaussian noise that is bit-identical on every platform. std::mt19937's output is fixed by
    the C++ standard, but std::normal_distribution's algorithm is not (libstdc++, MSVC and libc++
    differ), so the tests would hear different "drums" on Linux, Windows and macOS.
*/
struct PortableGauss
{
    std::mt19937 rng;
    float sd;
    PortableGauss (unsigned seed, float stddev) : rng (seed), sd (stddev) {}
    float operator() (std::mt19937&) { return (*this)(); }
    float operator()()
    {
        // Box-Muller on raw 32-bit outputs
        const double u1 = ((double) rng() + 1.0) / 4294967297.0, u2 = (double) rng() / 4294967296.0;
        return (float) (std::sqrt (-2.0 * std::log (u1)) * std::cos (2.0 * 3.14159265358979323846 * u2)) * sd;
    }
};

static Buf makeNoise (int n, unsigned seed = 1)
{
    std::mt19937 rng (seed);
    PortableGauss d (seed, 0.1f);
    Buf b (2, std::vector<float> ((size_t) n));
    for (auto& c : b) for (auto& x : c) x = d (rng);
    return b;
}

/** Drum-like test: a sustained pad plus decaying noise hits every 250 ms. */
static Buf makeDrums (int n)
{
    std::mt19937 rng (7);
    PortableGauss d (7, 1.0f);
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

/** A node with the given attack / sustain gains (signed dB) and dynamics. */
static NodeParams node (float freq, float q, float attackDb, float sustainDb, Dynamics dyn = {},
                        DetectorType det = DetectorType::Level, float focus = 0.0f)
{
    NodeParams p;
    p.on = true; p.freq = freq; p.q = q; p.attackDb = attackDb; p.sustainDb = sustainDb;
    p.dyn = dyn; p.detector = det; p.focus = focus;
    return p;
}

static Buf mono (int n, std::function<float (int)> f)
{
    Buf b (2, std::vector<float> ((size_t) n));
    for (int i = 0; i < n; ++i) b[0][(size_t) i] = b[1][(size_t) i] = f (i);
    return b;
}

/** Steady 300 Hz and 6 kHz tones that jump +9 dB for 120 ms every 500 ms. */
static Buf makeSteps (int n)
{
    return mono (n, [] (int i)
    {
        const float t = (float) i / (float) fs;
        const float lvl = (i % 24000) < 5760 ? 2.818f : 1.0f;
        return 0.03f * lvl * (std::sin (2 * kPi * 300.0f * t) + std::sin (2 * kPi * 6000.0f * t));
    });
}

/** Energy of (in - out) around f, after the first 0.5 s (detectors start from silence), relative to the input there. */
static double removedAt (const Buf& in, const Buf& out, int lat, float f, float width = 1.0f, size_t skip = 24000)
{
    std::vector<float> diff (in[0].size() - (size_t) lat - skip), ref (diff.size());
    for (size_t i = 0; i < diff.size(); ++i)
    {
        diff[i] = in[0][i + skip] - out[0][i + skip + (size_t) lat];
        ref[i] = in[0][i + skip];
    }
    return bandEnergy (diff, f, width) / (bandEnergy (ref, f, width) + 1e-30);
}

static double tenLog (double x) { return 10.0 * std::log10 (x + 1e-30); }

template <typename Engine>
static Buf runEngine (Engine& e, const Buf& in) { return run ([&] (auto io, auto sc, int c, int s) { e.process (io, sc, c, s); }, in); }

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    if (argc == 4 && juce::String (argv[1]) == "--bench") // --bench <engine 0..1> <oversampling 0..3>
    {
        runBenchOnly (juce::String (argv[2]).getIntValue(), juce::String (argv[3]).getIntValue());
        return 0;
    }
    const int n = (int) fs * 4;
    const Dynamics dyn {}; // 1 ms attack, 80 ms release, 6 dB threshold, no adapt

    //==========================================================================
    std::printf ("Spectral engine\n");
    for (int order : { 8, 10, 12 })
    {
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        eng->setOrder (order);
        auto in = makeNoise (n);
        auto out = runEngine (*eng, in);
        CHECK (db (maxErrDelayed (in, out, eng->getLatency())) < -100.0, "FFT %d, no nodes: a pure delay, null error %.1f dBFS",
               1 << order, db (maxErrDelayed (in, out, eng->getLatency())));
    }
    {
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        for (int i = 0; i < 8; ++i) eng->setNode (i, node (100.0f * (float) (i + 1), 2.0f, 0.0f, 0.0f, dyn, DetectorType::Flux, 0.5f));
        auto in = makeDrums (n);
        auto out = runEngine (*eng, in);
        const double e = maxErrDelayed (in, out, eng->getLatency());
        CHECK (db (e) < -100.0, "8 new nodes (0 dB): change nothing, null error %.1f dBFS", db (e));
    }
    {
        // one wide node over the noisy hits (3 kHz, Q 0.3); the 220/330 Hz pad lies outside it
        auto in = makeDrums (n);
        double p0, r0; measure (in, 0, p0, r0);
        for (float a : { -12.0f, 6.0f })
        {
            auto eng = std::make_unique<SpectralEngine>();
            eng->prepare (fs);
            eng->setNode (0, node (3000.0f, 0.3f, a, 0.0f, dyn));
            auto out = runEngine (*eng, in);
            double p1, r1; measure (out, eng->getLatency(), p1, r1);
            CHECK (a < 0 ? db (p1 / p0) < -2.0 : db (p1 / p0) > 1.0, "wide node, attack %+.0f dB: hit peak change %+.1f dB", a, db (p1 / p0));
            CHECK (std::abs (db (r1 / r0)) < 0.05, "wide node, attack %+.0f dB: pad outside the node changes %.3f dB", a, db (r1 / r0));
        }
    }
    {
        auto in = makeSteps (n);
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        eng->setNode (0, node (6000.0f, 1.0f, -12.0f, 0.0f, dyn));
        auto out = runEngine (*eng, in);
        const double hi = removedAt (in, out, eng->getLatency(), 6000.0f), lo = removedAt (in, out, eng->getLatency(), 300.0f);
        CHECK (hi > 0.005 && tenLog (lo) < -60.0, "node @6 kHz: changes 6 kHz by %.1f dB, 300 Hz by %.1f dB (outside: untouched)", tenLog (hi), tenLog (lo));
    }
    {
        // sustain: a steady tone is never touched; decaying hits lose their tails
        auto tone = mono (n, [] (int i) { return 0.1f * std::sin (2 * kPi * 1000.0f * (float) i / (float) fs); });
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        eng->setNode (0, node (1000.0f, 0.7f, 0.0f, -12.0f, dyn));
        auto out = runEngine (*eng, tone);
        double err = 0;
        for (int i = n / 4; i < n; ++i) err = std::max (err, (double) std::abs (out[0][(size_t) i] - tone[0][(size_t) (i - eng->getLatency())]));
        CHECK (db (err) < -90.0, "sustain -12 dB on a steady tone: untouched (%.1f dBFS)", db (err));

        auto hits = mono (n, [] (int i)
        {
            const int k = i % 24000;
            return 0.4f * std::sin (2 * kPi * 2000.0f * (float) i / (float) fs) * std::exp (-(float) k / 4000.0f);
        });
        auto tailEnergy = [&] (const Buf& b, int lat, int from, int to)
        {
            double e = 0;
            for (int h = 24000; h + 24000 < n - lat; h += 24000)
                for (int i = from; i < to; ++i) e += (double) b[0][(size_t) (h + i + lat)] * b[0][(size_t) (h + i + lat)];
            return e;
        };
        eng->prepare (fs);
        eng->setNode (0, node (2000.0f, 0.7f, 0.0f, -12.0f, dyn));
        out = runEngine (*eng, hits);
        const int lat = eng->getLatency();
        const double tail = tenLog (tailEnergy (out, lat, 4800, 20000) / tailEnergy (hits, 0, 4800, 20000));
        const double head = tenLog (tailEnergy (out, lat, 0, 480) / tailEnergy (hits, 0, 0, 480));
        CHECK (tail < -3.0 && head > -1.5, "sustain -12 dB on decaying hits: tail %.1f dB, attack (first 10 ms) %.1f dB", tail, head);
    }
    {
        // Flux vs Level on vibrato: a steady-level tone whose pitch wobbles ±1 semitone at 6 Hz
        auto vib = [&]
        {
            double ph = 0;
            return mono (n, [&ph] (int i)
            {
                const double f = 2000.0 * std::pow (2.0, std::sin (2.0 * 3.14159265358979 * 6.0 * i / fs) / 12.0);
                ph += 2.0 * 3.14159265358979 * f / fs;
                return 0.1f * (float) std::sin (ph);
            });
        }();
        double removed[2];
        for (int d = 0; d < 2; ++d)
        {
            auto eng = std::make_unique<SpectralEngine>();
            eng->prepare (fs);
            eng->setNode (0, node (2000.0f, 1.0f, -12.0f, 0.0f, { 1.0f, 80.0f, 3.0f, 0.0f }, d == 1 ? DetectorType::Flux : DetectorType::Level));
            auto out = runEngine (*eng, vib);
            removed[d] = removedAt (vib, out, eng->getLatency(), 2000.0f);
        }
        CHECK (tenLog (removed[0]) - tenLog (removed[1]) > 6.0, "vibrato (no real transient): Level treats %.1f dB, Flux %.1f dB",
               tenLog (removed[0]), tenLog (removed[1]));
    }
    {
        // Focus: a wide node; steady 1 kHz tone + sharp 6 kHz bursts. Per bin, 1 kHz has no transient;
        // as a whole node, the bursts move the whole region, 1 kHz included.
        auto sig = mono (n, [] (int i)
        {
            const float t = (float) i / (float) fs;
            const int k = i % 24000;
            return 0.05f * std::sin (2 * kPi * 1000.0f * t) + (k < 2400 ? 0.2f * std::sin (2 * kPi * 6000.0f * t) * std::exp (-(float) k / 600.0f) : 0.0f);
        });
        double removed[2];
        for (int f = 0; f < 2; ++f)
        {
            auto eng = std::make_unique<SpectralEngine>();
            eng->prepare (fs);
            eng->setNode (0, node (2500.0f, 0.25f, -12.0f, 0.0f, dyn, DetectorType::Level, (float) f));
            auto out = runEngine (*eng, sig);
            removed[f] = removedAt (sig, out, eng->getLatency(), 1000.0f, 0.3f);
        }
        CHECK (tenLog (removed[1]) - tenLog (removed[0]) > 10.0, "Focus: 1 kHz inside the node, per bin %.1f dB, whole node %.1f dB",
               tenLog (removed[0]), tenLog (removed[1]));
    }
    {
        // threshold, adapt and release each change how much is treated: moderate +9 dB steps at 6 kHz
        // (drum hits rise 50+ dB out of silence, so they would exceed any threshold)
        auto steps = [&] (int period, int len)
        {
            return mono (n, [period, len] (int i)
            {
                const float lvl = (i % period) < len ? 2.818f : 1.0f;
                return 0.05f * lvl * std::sin (2 * kPi * 6000.0f * (float) i / (float) fs);
            });
        };
        auto treated = [&] (const Buf& in, Dynamics d)
        {
            auto eng = std::make_unique<SpectralEngine>();
            eng->prepare (fs);
            eng->setNode (0, node (6000.0f, 1.0f, -12.0f, 0.0f, d));
            auto out = runEngine (*eng, in);
            return removedAt (in, out, eng->getLatency(), 6000.0f);
        };
        const auto sparse = steps (24000, 5760), dense = steps (4800, 1200);
        const double t3 = treated (sparse, { 1.0f, 80.0f, 3.0f, 0.0f }), t15 = treated (sparse, { 1.0f, 80.0f, 15.0f, 0.0f });
        const double d0 = treated (dense, { 1.0f, 80.0f, 4.0f, 0.0f }), d1 = treated (dense, { 1.0f, 80.0f, 4.0f, 1.0f });
        const double r20 = treated (sparse, { 1.0f, 20.0f, 3.0f, 0.0f }), r300 = treated (sparse, { 1.0f, 300.0f, 3.0f, 0.0f });
        CHECK (tenLog (t3) - tenLog (t15) > 6.0, "+9 dB steps: threshold 3 dB treats them (%.1f dB), 15 dB doesn't (%.1f dB)", tenLog (t3), tenLog (t15));
        CHECK (tenLog (d0) - tenLog (d1) > 3.0, "dense steps: adapt 100 %% treats %.1f dB less than adapt 0 %%", tenLog (d0) - tenLog (d1));
        CHECK (tenLog (r300) - tenLog (r20) > 2.0, "release 300 ms treats %.1f dB more than 20 ms", tenLog (r300) - tenLog (r20));
    }
    {
        // a threshold below 0 dB reaches into the body: a steady tone is treated; above 0 it isn't.
        // Measured from 2 s on: the tone appearing out of silence is a real onset, and its release must have passed.
        auto tone = mono (n, [] (int i) { return 0.1f * std::sin (2 * kPi * 1000.0f * (float) i / (float) fs); });
        auto level = [&] (float thr)
        {
            auto eng = std::make_unique<SpectralEngine>();
            eng->prepare (fs);
            eng->setNode (0, node (1000.0f, 1.0f, -12.0f, 0.0f, { 1.0f, 80.0f, thr, 0.0f }));
            auto out = runEngine (*eng, tone);
            return tenLog (removedAt (tone, out, eng->getLatency(), 1000.0f, 0.5f, 96000));
        };
        const double above = level (6.0f), into = level (-6.0f);
        CHECK (above < -80.0 && into > -10.0, "steady tone: threshold +6 dB leaves it (%.1f dB), -6 dB (into the body) treats it (%.1f dB)", above, into);
    }
    {
        // switching a node on mid-stream: detectors stay warm, the node fades in: no burst on a steady sound
        auto tone = mono (n, [] (int i) { return 0.1f * std::sin (2 * kPi * 1000.0f * (float) i / (float) fs); });
        auto eng = std::make_unique<SpectralEngine>();
        eng->prepare (fs);
        auto np = node (1000.0f, 1.0f, 24.0f, 24.0f, dyn);
        np.on = false;
        eng->setNode (0, np);
        Buf out = tone;
        const int half = n / 2;
        for (int s = 0; s < n; s += 512)
        {
            if (s >= half && ! np.on) { np.on = true; eng->setNode (0, np); }
            float* p[2] = { out[0].data() + s, out[1].data() + s };
            eng->process (p, nullptr, 2, std::min (512, n - s));
        }
        double err = 0;
        for (int i = half; i < n; ++i) err = std::max (err, (double) std::abs (out[0][(size_t) i] - tone[0][(size_t) (i - eng->getLatency())]));
        CHECK (db (err) < -90.0, "node (attack and sustain +24 dB) switched on during a steady tone: deviation %.1f dBFS", db (err));
    }

    //==========================================================================
    std::printf ("Nodes engine\n");
    {
        auto engPtr = std::make_unique<NodeEngine>();
        auto& eng = *engPtr;
        eng.prepare (fs, 512);
        eng.setLookahead (48);
        for (int i = 0; i < 8; ++i) eng.setNode (i, node (100.0f * (float) (i + 1), 2.0f, 0.0f, 0.0f, dyn));
        auto in = makeNoise (n);
        auto out = runEngine (eng, in);
        const double e = maxErrDelayed (in, out, 48);
        CHECK (db (e) < -120.0, "8 new nodes (0 dB): change nothing, null error %.1f dBFS", db (e));
    }
    {
        auto in = makeDrums (n);
        double p0, r0; measure (in, 0, p0, r0);
        auto engPtr = std::make_unique<NodeEngine>();
        auto& eng = *engPtr;
        eng.prepare (fs, 512);
        eng.setLookahead (48);
        eng.setNode (0, node (3000.0f, 0.7f, -12.0f, 0.0f, dyn));
        auto out = runEngine (eng, in);
        double p1, r1; measure (out, 48, p1, r1);
        // the hits' first 5 ms, inside the node's band (a broadband noise peak is too random to judge by)
        auto hitStarts = [&] (const Buf& b, int lat)
        {
            std::vector<float> x;
            for (int h = 24000; h + 12000 < n - lat; h += 12000)
                for (int i = 0; i < 240; ++i) x.push_back (b[0][(size_t) (h + i + lat)]);
            return x;
        };
        const double hitChange = tenLog (bandEnergy (hitStarts (out, 48), 3000.0f, 1.0f) / bandEnergy (hitStarts (in, 0), 3000.0f, 1.0f));
        CHECK (hitChange < -6.0, "node @3 kHz, attack -12 dB: hits (first 5 ms) at 3 kHz change %.1f dB", hitChange);
        CHECK (std::abs (db (r1 / r0)) < 0.5, "node @3 kHz, attack -12 dB: pad (220/330 Hz) change %.2f dB", db (r1 / r0));
        const double at = removedAt (in, out, 48, 3000.0f), far = removedAt (in, out, 48, 300.0f);
        CHECK (tenLog (at) - tenLog (far) > 13.0, "precision: change at 3 kHz %.1f dB vs 300 Hz %.1f dB", tenLog (at), tenLog (far));
    }
    {
        // two nodes in one engine, each with its own release / threshold
        auto in = makeSteps (n);
        auto both = [&] (Dynamics lowNode, Dynamics highNode, double& lowE, double& highE)
        {
            auto engPtr = std::make_unique<NodeEngine>();
        auto& eng = *engPtr;
            eng.prepare (fs, 512);
            eng.setLookahead (48);
            eng.setNode (0, node (300.0f, 1.0f, -12.0f, 0.0f, lowNode));
            eng.setNode (1, node (6000.0f, 1.0f, -12.0f, 0.0f, highNode));
            auto out = runEngine (eng, in);
            lowE = removedAt (in, out, 48, 300.0f);
            highE = removedAt (in, out, 48, 6000.0f);
        };
        const Dynamics base { 1.0f, 40.0f, 4.0f, 0.0f };
        double l1, h1, l2, h2, l3, h3;
        both (base, base, l1, h1);
        both (base, { 1.0f, 300.0f, 4.0f, 0.0f }, l2, h2);
        both (base, { 1.0f, 40.0f, 12.0f, 0.0f }, l3, h3);
        CHECK (tenLog (h2) - tenLog (h1) > 2.0 && std::abs (tenLog (l2) - tenLog (l1)) < 0.5,
               "per-node release: node 2 treats %.1f dB more, node 1 unchanged (%.2f dB)", tenLog (h2) - tenLog (h1), tenLog (l2) - tenLog (l1));
        CHECK (tenLog (h1) - tenLog (h3) > 3.0 && std::abs (tenLog (l3) - tenLog (l1)) < 0.5,
               "per-node threshold: node 2 treats %.1f dB less, node 1 unchanged (%.2f dB)", tenLog (h1) - tenLog (h3), tenLog (l3) - tenLog (l1));
    }
    {
        auto tone = mono (n, [] (int i) { return 0.1f * std::sin (2 * kPi * 1000.0f * (float) i / (float) fs); });
        auto engPtr = std::make_unique<NodeEngine>();
        auto& eng = *engPtr;
        eng.prepare (fs, 512);
        eng.setLookahead (48);
        eng.setNode (0, node (1000.0f, 1.0f, 0.0f, -12.0f, dyn));
        auto out = runEngine (eng, tone);
        double err = 0;
        for (int i = n / 4; i < n; ++i) err = std::max (err, (double) std::abs (out[0][(size_t) i] - tone[0][(size_t) (i - 48)]));
        CHECK (db (err) < -90.0, "sustain -12 dB on a steady tone: untouched (%.1f dBFS)", db (err));

        // a threshold below 0 dB reaches into the body
        {
            auto e3 = std::make_unique<NodeEngine>();
            e3->prepare (fs, 512);
            e3->setLookahead (48);
            e3->setNode (0, node (1000.0f, 1.0f, -12.0f, 0.0f, { 1.0f, 80.0f, -6.0f, 0.0f }));
            auto o3 = runEngine (*e3, tone);
            const double into = tenLog (removedAt (tone, o3, 48, 1000.0f, 0.5f, 96000));
            CHECK (into > -10.0, "steady tone, threshold -6 dB (into the body): treated (%.1f dB)", into);
        }

        // switching a node on mid-stream: no burst on a steady sound
        auto eng2Ptr = std::make_unique<NodeEngine>();
        auto& eng2 = *eng2Ptr;
        eng2.prepare (fs, 512);
        eng2.setLookahead (48);
        auto np = node (1000.0f, 1.0f, 24.0f, 24.0f, dyn);
        np.on = false;
        eng2.setNode (0, np);
        Buf o2 = tone;
        const int half = n / 2;
        for (int s = 0; s < n; s += 512)
        {
            if (s >= half && ! np.on) { np.on = true; eng2.setNode (0, np); }
            float* p[2] = { o2[0].data() + s, o2[1].data() + s };
            eng2.process (p, nullptr, 2, std::min (512, n - s));
        }
        err = 0;
        for (int i = half; i < n; ++i) err = std::max (err, (double) std::abs (o2[0][(size_t) i] - tone[0][(size_t) (i - 48)]));
        CHECK (db (err) < -90.0, "node (attack and sustain +24 dB) switched on during a steady tone: deviation %.1f dBFS", db (err));
    }

    failures += runProcessorTests();

    std::printf (failures == 0 ? "\nALL TESTS PASSED\n" : "\n%d TEST(S) FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
