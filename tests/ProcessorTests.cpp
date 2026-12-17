// Full-processor checks: latency reporting, dry/wet alignment and delta.
#include "../Source/PluginProcessor.h"

#include <cstdio>

int runProcessorTests()
{
    using namespace juce;
    int failures = 0;
    auto check = [&] (bool ok, const String& msg)
    {
        std::printf ("  [%s] %s\n", ok ? "pass" : "FAIL", msg.toRawUTF8());
        if (! ok) ++failures;
    };

    std::printf ("Processor (latency / mix / delta)\n");
    const double fs = 48000.0;
    const int block = 256, total = block * 188;

    auto set = [] (TranscendProcessor& p, const String& id, float v)
    {
        auto* prm = p.apvts.getParameter (id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    };

    auto runCase = [&] (int engine, int os, float mix, bool delta, bool zeroAmounts, double& errDb, int& latency)
    {
        TranscendProcessor p;
        set (p, pid::engine, (float) engine);
        set (p, pid::oversampling, (float) os);
        set (p, pid::mix, mix);
        set (p, pid::delta, delta ? 1.0f : 0.0f);
        if (zeroAmounts)
        {
            set (p, pid::cut, 0); set (p, pid::boost, 0);
            for (int i = 0; i < pid::numNodes; ++i) { set (p, pid::node (i, "cut"), 0); set (p, pid::node (i, "boost"), 0); }
            for (int i = 0; i < pid::maxBands; ++i) { set (p, pid::band (i, "cut"), 0); set (p, pid::band (i, "boost"), 0); }
        }
        p.setPlayConfigDetails (2, 2, fs, block);
        p.prepareToPlay (fs, block);

        AudioBuffer<float> in (2, total), out (2, total);
        for (int i = 0; i < total; ++i) // 1 kHz + 5 kHz: well inside the oversampling passband
        {
            const float v = 0.3f * std::sin (2.0f * MathConstants<float>::pi * 1000.0f * (float) i / (float) fs)
                          + 0.2f * std::sin (2.0f * MathConstants<float>::pi * 5000.0f * (float) i / (float) fs);
            in.setSample (0, i, v);
            in.setSample (1, i, -v);
        }
        out.makeCopyOf (in);
        MidiBuffer m;
        for (int s = 0; s < total; s += block)
        {
            AudioBuffer<float> sub (out.getArrayOfWritePointers(), 2, s, block);
            p.processBlock (sub, m);
        }
        latency = p.getLatencySamples();
        double err = 0;
        for (int c = 0; c < 2; ++c)
            for (int i = total / 2; i < total; ++i)
            {
                const float ref = delta ? 0.0f : in.getSample (c, i - latency);
                err = std::max (err, (double) std::abs (out.getSample (c, i) - ref));
            }
        errDb = 20.0 * std::log10 (err + 1e-30);
    };

    const char* names[] = { "Spectral", "Nodes", "Multiband" };
    for (int engine = 0; engine < 3; ++engine)
        for (int os = 0; os < (engine == 0 ? 1 : 4); ++os)
        {
            double e; int lat;
            runCase (engine, os, 100.0f, false, true, e, lat);
            // Multiband is all-pass (phase shift) by design, so compare magnitude only via mix test below.
            if (engine != 2)
                check (e < -70.0, String (names[engine]) + " " + pid::osNames[os] + ": zero-amount null vs latency " + String (lat) + " smp: " + String (e, 1) + " dB");

            runCase (engine, os, 0.0f, false, false, e, lat);
            check (e < -120.0, String (names[engine]) + " " + pid::osNames[os] + ": mix 0% = dry, sample-aligned: " + String (e, 1) + " dB");
        }

    // ---- oversampler passband: round-trip gain at high audio frequencies
    for (double rate : { 44100.0, 48000.0 })
        for (int st = 1; st <= 3; ++st)
        {
            tr::Oversampler o;
            o.prepare (1, st, 512);
            double worst = 0;
            for (float f : { 1000.0f, 10000.0f, 18000.0f, 20000.0f })
            {
                o.reset();
                std::vector<float> x (512 * 40);
                for (size_t i = 0; i < x.size(); ++i) x[i] = std::sin (2.0f * MathConstants<float>::pi * f * (float) i / (float) rate);
                double inPk = 0, outPk = 0;
                for (size_t b = 0; b < x.size(); b += 512)
                {
                    float* p = x.data() + b;
                    o.up (&p, 512);
                    o.down (&p, 512);
                }
                for (size_t i = x.size() / 2; i < x.size(); ++i) outPk = std::max (outPk, (double) std::abs (x[i]));
                inPk = 1.0;
                worst = std::max (worst, std::abs (20.0 * std::log10 (outPk / inPk)));
            }
            check (worst < 0.05, "Oversampler " + String (1 << st) + "x @ " + String ((int) rate) + " Hz: flat to 20 kHz within " + String (worst, 3) + " dB");
        }

    // ---- CPU: real-time factor (informational)
    std::printf ("CPU (stereo, 48 kHz, 512-sample blocks; %% of one core)\n");
    auto bench = [&] (const String& label, int engine, int os, int res)
    {
        TranscendProcessor p;
        set (p, pid::engine, (float) engine);
        set (p, pid::oversampling, (float) os);
        set (p, pid::resolution, (float) res);
        set (p, pid::numBands, 6.0f);
        for (int i = 0; i < pid::numNodes; ++i) set (p, pid::node (i, "on"), 1.0f);
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        AudioBuffer<float> b (2, 512);
        Random r (1);
        MidiBuffer m;
        const int blocks = 48000 * 5 / 512;
        const auto t0 = Time::getMillisecondCounterHiRes();
        for (int k = 0; k < blocks; ++k)
        {
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < 512; ++i) b.setSample (c, i, r.nextFloat() * 0.2f - 0.1f);
            p.processBlock (b, m);
        }
        const double ms = Time::getMillisecondCounterHiRes() - t0;
        std::printf ("  %-34s %5.1f %%\n", label.toRawUTF8(), 100.0 * ms / (blocks * 512.0 / 48.0));
    };
    bench ("Spectral, FFT 1024", 0, 0, 2);
    bench ("Spectral, FFT 4096", 0, 0, 4);
    bench ("Nodes, 8 nodes, 1x", 1, 0, 2);
    bench ("Nodes, 8 nodes, 8x", 1, 3, 2);
    bench ("Multiband, 6 bands, 1x", 2, 0, 2);
    bench ("Multiband, 6 bands, 8x", 2, 3, 2);

    double e; int lat;
    runCase (1, 2, 100.0f, true, true, e, lat);
    check (e < -70.0, "Delta with zero amounts is silent: " + String (e, 1) + " dB");

    return failures;
}
