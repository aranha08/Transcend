// Full-processor checks: latency reporting, dry/wet alignment and delta.
#include "../Source/PluginProcessor.h"

#include <cstdio>
#include <functional>

/** Profiling helper: run one CPU benchmark case only (engine, oversampling index), see DspTests main(). */
void runBenchOnly (int engine, int os)
{
    using namespace juce;
    auto pPtr = std::make_unique<TranscendProcessor>();
        auto& p = *pPtr;
    auto set = [&] (const String& id, float v) { auto* prm = p.apvts.getParameter (id); prm->setValueNotifyingHost (prm->convertTo0to1 (v)); };
    set (pid::engine, (float) engine);
    set (pid::oversampling, (float) os);
    for (int i = 0; i < pid::numNodes; ++i)
    {
        set (pid::node (i, "on"), 1.0f); set (pid::node (i, "gain"), i % 2 ? 6.0f : -6.0f);
        set (pid::snode (i, "on"), 1.0f); set (pid::snode (i, "gain"), i % 2 ? 6.0f : -6.0f);
    }
    p.setPlayConfigDetails (2, 2, 48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    AudioBuffer<float> b (2, 512);
    Random r (1);
    MidiBuffer m;
    const int blocks = 48000 * 2 / 512;
    const auto t0 = Time::getMillisecondCounterHiRes();
    for (int k = 0; k < blocks; ++k)
    {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i) b.setSample (c, i, r.nextFloat() * 0.2f - 0.1f);
        p.processBlock (b, m);
    }
    std::printf ("%.1f %% of one core\n", 100.0 * (Time::getMillisecondCounterHiRes() - t0) / (blocks * 512.0 / 48.0));
}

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
    // Windows gives a program 1 MB of stack: keep the processor small enough to live there too
    check (sizeof (TranscendProcessor) < 256 * 1024, "processor object is " + String ((int) (sizeof (TranscendProcessor) / 1024)) + " KB (limit 256 KB)");
    const double fs = 48000.0;
    const int block = 256, total = block * 188;

    auto set = [] (TranscendProcessor& p, const String& id, float v)
    {
        auto* prm = p.apvts.getParameter (id);
        prm->setValueNotifyingHost (prm->convertTo0to1 (v));
    };

    auto runCase = [&] (int engine, int os, float mix, bool delta, bool zeroAmounts, double& errDb, int& latency)
    {
        auto pPtr = std::make_unique<TranscendProcessor>();
        auto& p = *pPtr;
        set (p, pid::engine, (float) engine);
        set (p, pid::oversampling, (float) os);
        set (p, pid::mix, mix);
        set (p, pid::delta, delta ? 1.0f : 0.0f);
        if (zeroAmounts)
        {
            for (int i = 0; i < pid::numNodes; ++i) set (p, pid::node (i, "on"), 1.0f); // placed, at 0 dB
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

    const char* names[] = { "Spectral", "Nodes" };
    for (int engine = 0; engine < 2; ++engine)
        for (int os = 0; os < (engine == 0 ? 1 : 4); ++os)
        {
            double e; int lat;
            runCase (engine, os, 100.0f, false, true, e, lat);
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
    auto bench = [&] (const String& label, int engine, int os, int res, bool specNodes = false)
    {
        auto pPtr = std::make_unique<TranscendProcessor>();
        auto& p = *pPtr;
        for (int i = 0; specNodes && i < pid::numNodes; ++i)
        {
            set (p, pid::snode (i, "on"), 1.0f);
            set (p, pid::snode (i, "freq"), 100.0f * std::pow (1.9f, (float) i));
            set (p, pid::snode (i, "gain"), i % 2 ? 6.0f : -6.0f);
            set (p, pid::snode (i, "focus"), 30.0f);
            set (p, pid::snode (i, "link"), 0.0f);
            set (p, pid::snode (i, "rel"), 20.0f + 40.0f * (float) i);
        }
        set (p, pid::engine, (float) engine);
        set (p, pid::oversampling, (float) os);
        set (p, pid::resolution, (float) res);
        for (int i = 0; i < pid::numNodes; ++i)
        {
            set (p, pid::node (i, "on"), 1.0f); set (p, pid::node (i, "gain"), i % 2 ? 6.0f : -6.0f);
        }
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
        std::printf ("  %-42s %5.1f %%\n", label.toRawUTF8(), 100.0 * ms / (blocks * 512.0 / 48.0));
    };
    bench ("Spectral, no nodes, FFT 1024", 0, 0, 2);
    bench ("Spectral, 8 nodes, FFT 1024", 0, 0, 2, true);
    bench ("Spectral, 8 nodes, FFT 4096", 0, 0, 4, true);
    bench ("Nodes, 8 nodes, 1x", 1, 0, 2);
    bench ("Nodes, 8 nodes, 8x", 1, 3, 2);

    double e; int lat;
    runCase (1, 2, 100.0f, true, true, e, lat);
    check (e < -70.0, "Delta with zero amounts is silent: " + String (e, 1) + " dB");

    // ---- per node / band dynamics: linked follows global, unlinked uses its own values
    std::printf ("Per node / band dynamics\n");
    auto render = [&] (int engine, std::function<void (TranscendProcessor&)> setup)
    {
        auto pPtr = std::make_unique<TranscendProcessor>();
        auto& p = *pPtr;
        set (p, pid::engine, (float) engine);
        set (p, pid::oversampling, 0.0f);
        // a typical setup (the defaults are neutral): two nodes, one boosting transients, one cutting them
        auto id = [engine] (int i, const char* n) { return engine == pid::spectral ? pid::snode (i, n) : pid::node (i, n); };
        set (p, id (0, "on"), 1.0f); set (p, id (0, "freq"), 120.0f); set (p, id (0, "gain"), 6.0f);
        set (p, id (4, "on"), 1.0f); set (p, id (4, "freq"), 2500.0f); set (p, id (4, "gain"), -8.0f);
        setup (p);
        p.setPlayConfigDetails (2, 2, fs, block);
        p.prepareToPlay (fs, block);
        AudioBuffer<float> b (2, total);
        Random r (5);
        for (int i = 0; i < total; ++i) // noise bursts every 250 ms over a quiet bed
        {
            const int k = i % 12000;
            const float v = (r.nextFloat() - 0.5f) * (k < 3000 ? 0.8f * std::exp (-(float) k / 600.0f) : 0.0f) + 0.02f * std::sin ((float) i * 0.05f);
            b.setSample (0, i, v);
            b.setSample (1, i, v);
        }
        MidiBuffer m;
        for (int s = 0; s < total; s += block)
        {
            AudioBuffer<float> sub (b.getArrayOfWritePointers(), 2, s, block);
            p.processBlock (sub, m);
        }
        return b;
    };
    auto diffDb = [] (const AudioBuffer<float>& a, const AudioBuffer<float>& b)
    {
        double e = 0;
        for (int i = 0; i < a.getNumSamples(); ++i) e = std::max (e, (double) std::abs (a.getSample (0, i) - b.getSample (0, i)));
        return 20.0 * std::log10 (e + 1e-30);
    };
    for (int engine : { (int) pid::spectral, (int) pid::nodes })
    {
        auto pt = [engine] (int i, const char* n) { return engine == pid::spectral ? pid::snode (i, n) : pid::node (i, n); };
        const String what = engine == pid::spectral ? "Spectral node" : "Node";
        const int k = 4; // placed by the typical setup, cutting
        auto own = [&] (TranscendProcessor& p, int i, float att, float rel, float thr, float adapt)
        {
            set (p, pt (i, "link"), 0.0f); set (p, pt (i, "att"), att); set (p, pt (i, "rel"), rel);
            set (p, pt (i, "thr"), thr); set (p, pt (i, "adapt"), adapt);
        };
        auto linked = render (engine, [] (TranscendProcessor&) {});
        auto ownSame = render (engine, [&] (TranscendProcessor& p) { own (p, k, ranges::attackDefault, ranges::releaseDefault, ranges::threshDefault, 0.0f); });
        auto ownSlow = render (engine, [&] (TranscendProcessor& p) { own (p, k, 5.0f, 400.0f, 3.0f, 0.0f); });
        auto linkedIgnoresOwn = render (engine, [&] (TranscendProcessor& p) { set (p, pt (k, "rel"), 400.0f); set (p, pt (k, "thr"), 3.0f); });
        auto unlinkedIgnoresGlobal = render (engine, [&] (TranscendProcessor& p)
        {
            for (int i = 0; i < pid::numNodes; ++i) own (p, i, ranges::attackDefault, ranges::releaseDefault, ranges::threshDefault, 0.0f);
            set (p, pid::release, 400.0f); set (p, pid::thresh, 2.0f); set (p, pid::adapt, 50.0f); set (p, pid::attack, 20.0f);
        });
        check (diffDb (linked, ownSame) < -200.0, what + " unlinked with the global values = linked (bit-exact)");
        check (diffDb (linked, ownSlow) > -80.0, what + " unlinked with its own timing / threshold changes the sound: " + String (diffDb (linked, ownSlow), 1) + " dB");
        check (diffDb (linked, linkedIgnoresOwn) < -200.0, what + " linked ignores its own values");
        check (diffDb (linked, unlinkedIgnoresGlobal) < -200.0, what + "s unlinked ignore the global values");
    }

    // ---- Adapt and Focus are hidden for now: saved values must not act unseen
    if (! pid::adaptAndFocus)
        for (int engine : { (int) pid::spectral, (int) pid::nodes })
        {
            auto id = [engine] (int i, const char* n) { return engine == pid::spectral ? pid::snode (i, n) : pid::node (i, n); };
            auto plain = render (engine, [] (TranscendProcessor&) {});
            auto withHidden = render (engine, [&] (TranscendProcessor& p)
            {
                set (p, pid::adapt, 100.0f);
                set (p, id (0, "link"), 0.0f); set (p, id (0, "adapt"), 100.0f);
                set (p, id (0, "att"), ranges::attackDefault); set (p, id (0, "rel"), ranges::releaseDefault); set (p, id (0, "thr"), ranges::threshDefault);
                if (engine == pid::spectral) { set (p, id (0, "focus"), 100.0f); set (p, id (4, "focus"), 100.0f); }
            });
            check (diffDb (plain, withHidden) < -200.0, String (engine == pid::spectral ? "Spectral" : "Nodes")
                   + ": hidden Adapt / Focus values are ignored (bit-exact)");
        }

    // ---- bypassed (placed but not active) nodes are exactly like absent ones
    for (int engine : { (int) pid::nodes, (int) pid::spectral })
    {
        auto id = [engine] (int i, const char* n) { return engine == pid::spectral ? pid::snode (i, n) : pid::node (i, n); };
        const String what = engine == pid::spectral ? "Spectral" : "Nodes";
        auto absent = render (engine, [&] (TranscendProcessor& p) { set (p, id (2, "on"), 0.0f); set (p, id (3, "on"), 1.0f); });
        auto bypassed = render (engine, [&] (TranscendProcessor& p)
                                { set (p, id (2, "on"), 1.0f); set (p, id (2, "active"), 0.0f); set (p, id (2, "gain"), -24.0f); set (p, id (3, "on"), 1.0f); });
        auto activeNode = render (engine, [&] (TranscendProcessor& p)
                                  { set (p, id (2, "on"), 1.0f); set (p, id (2, "gain"), -24.0f); set (p, id (3, "on"), 1.0f); });
        check (diffDb (absent, bypassed) < -200.0, what + ": a bypassed node = no node (bit-exact)");
        check (diffDb (absent, activeNode) > -80.0, what + ": the same node active changes the sound: " + String (diffDb (absent, activeNode), 1) + " dB");
    }
    // ---- a fresh instance changes nothing (no node placed, no band amount)
    for (int engine : { (int) pid::spectral, (int) pid::nodes })
    {
        auto pPtr = std::make_unique<TranscendProcessor>();
        auto& p = *pPtr;
        // Nodes at 1x: the oversampler's filters (by design) remove white-noise content above 20 kHz
        if (engine != pid::spectral) { set (p, pid::engine, (float) engine); set (p, pid::oversampling, 0.0f); }
        else check ((int) p.apvts.getRawParameterValue (pid::engine)->load() == pid::spectral, "the default engine is Spectral");
        p.setPlayConfigDetails (2, 2, fs, block);
        p.prepareToPlay (fs, block);
        AudioBuffer<float> b (2, total), in (2, total);
        Random r (9);
        for (int i = 0; i < total; ++i) // drum-like bursts over a quiet bed
        {
            const int k = i % 12000;
            const float v = (r.nextFloat() - 0.5f) * (k < 3000 ? 0.8f * std::exp (-(float) k / 600.0f) : 0.0f) + 0.02f * std::sin ((float) i * 0.05f);
            in.setSample (0, i, v); in.setSample (1, i, v);
        }
        b.makeCopyOf (in);
        MidiBuffer m;
        for (int s = 0; s < total; s += block)
        {
            AudioBuffer<float> sub (b.getArrayOfWritePointers(), 2, s, block);
            p.processBlock (sub, m);
        }
        const int lat = p.getLatencySamples();
        {
            double err = 0;
            for (int i = total / 2; i < total; ++i) err = std::max (err, (double) std::abs (b.getSample (0, i) - in.getSample (0, i - lat)));
            check (20.0 * std::log10 (err + 1e-30) < -120.0, String (engine == pid::spectral ? "fresh Spectral" : "fresh Nodes")
                   + ": output = input delayed by the latency (" + String (20.0 * std::log10 (err + 1e-30), 1) + " dB)");
        }
    }

    // ---- 1.0 sessions are converted
    {
        auto st = std::make_unique<XmlElement> ("PARAMS");
        auto param = [&] (const String& id, float v) { auto* e = st->createNewChildElement ("PARAM"); e->setAttribute ("id", id); e->setAttribute ("value", v); };
        param ("engine", 2.0f);       // Multiband
        param ("speed", 50.0f);       // treated for 50 ms
        param ("sensitivity", 55.0f); // threshold 5.95 dB (5.9 or 6.0 on the 0.1 dB grid)
        param ("n1_on", 1.0f); param ("n1_freq", 3000.0f); param ("n1_mode", 2.0f); param ("n1_cut", 9.0f); param ("n1_boost", 4.0f);
        param ("n2_on", 1.0f); param ("n2_mode", 0.0f); param ("n2_cut", 7.0f);
        auto tmpPtr = std::make_unique<TranscendProcessor>();
        auto& tmp = *tmpPtr;
        MemoryBlock mb;
        tmp.copyXmlToBinary (*st, mb);
        auto qPtr = std::make_unique<TranscendProcessor>();
        auto& q = *qPtr;
        q.setStateInformation (mb.getData(), (int) mb.getSize());
        auto val = [&] (const String& id) { return q.apvts.getRawParameterValue (id)->load(); };
        check (val (pid::engine) == (float) pid::nodes, "1.0 Multiband session opens in the Nodes engine");
        check (std::abs (val (pid::release) - 100.0f) < 0.01f && std::abs (val (pid::thresh) - 5.95f) < 0.051f,
               "1.0 speed / sensitivity become release " + String (val (pid::release)) + " ms, threshold " + String (val (pid::thresh)) + " dB");
        check (val (pid::node (0, "on")) > 0.5f && std::abs (val (pid::node (0, "freq")) - 3000.0f) < 0.5f
               && std::abs (val (pid::node (0, "gain")) - 4.0f) < 0.01f,
               "1.0 node \"Both\" with 4 dB boost becomes gain +4 dB");
        check (std::abs (val (pid::node (1, "gain")) + 7.0f) < 0.01f, "1.0 node cut 7 dB becomes gain -7 dB");
        check (val (pid::node (2, "on")) < 0.5f && val (pid::node (2, "gain")) == 0.0f, "nodes not in the 1.0 session stay neutral");

        // the current version round-trips unchanged
        MemoryBlock mb2;
        q.getStateInformation (mb2);
        auto rPtr = std::make_unique<TranscendProcessor>();
        auto& r = *rPtr;
        r.setStateInformation (mb2.getData(), (int) mb2.getSize());
        check (r.apvts.getRawParameterValue (pid::node (0, "gain"))->load() == val (pid::node (0, "gain"))
               && r.apvts.getRawParameterValue (pid::release)->load() == val (pid::release), "a 1.1 session reloads unchanged");
    }

    // ---- undo / redo
    std::printf ("Undo / redo\n");
    {
        auto pPtr = std::make_unique<TranscendProcessor>();
        auto& p = *pPtr;
        auto* freq = p.apvts.getParameter (pid::node (0, "freq"));
        auto* q = p.apvts.getParameter (pid::node (0, "q"));
        auto gesture = [] (RangedAudioParameter* prm, float v)
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->convertTo0to1 (v));
            prm->endChangeGesture();
        };
        auto val = [] (RangedAudioParameter* prm) { return prm->convertFrom0to1 (prm->getValue()); };
        const float f0 = val (freq);

        gesture (freq, 1000.0f);
        Thread::sleep (700); // separate steps
        gesture (freq, 2000.0f);
        check (p.undo.canUndo() && ! p.undo.canRedo(), "edits are recorded");
        p.undo.undo();
        check (std::abs (val (freq) - 1000.0f) < 0.5f, "undo restores the previous value (" + String (val (freq)) + ")");
        p.undo.undo();
        check (std::abs (val (freq) - f0) < 0.5f, "second undo restores the original value");
        p.undo.redo();
        p.undo.redo();
        check (std::abs (val (freq) - 2000.0f) < 0.5f, "redo re-applies both edits");

        Thread::sleep (700);
        { UndoHistory::Group g (p.undo, "Two at once"); gesture (freq, 300.0f); gesture (q, 4.0f); }
        p.undo.undo();
        check (std::abs (val (freq) - 2000.0f) < 0.5f && std::abs (val (q) - 1.0f) < 0.01f, "a group undoes as one step");
        p.undo.redo();

        Thread::sleep (700);
        for (float v : { 5.0f, 6.0f, 7.0f }) gesture (q, v); // quick repeats (mouse wheel)
        p.undo.undo();
        check (std::abs (val (q) - 4.0f) < 0.01f, "quick repeats on one control merge into one step");
        p.undo.redo();

        // automation playback (no gesture) is not recorded
        Thread::sleep (700);
        freq->setValueNotifyingHost (freq->convertTo0to1 (5000.0f));
        p.undo.undo();
        check (std::abs (val (q) - 4.0f) < 0.01f, "automation is not recorded: undo skips it and reverts the last UI edit");
    }

    return failures;
}
