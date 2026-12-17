// Dev tool: feeds a synthetic drum loop through the processor and renders the
// editor for each engine, then the Spectral view in every skin, to PNG
// (offscreen). Build with -DTRANSCEND_SNAPSHOT=ON.
#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"
#include "../Source/gui/LookAndFeel.h"

#include <random>

using namespace juce;

class SnapshotApp : public JUCEApplication, private Timer
{
public:
    const String getApplicationName() override { return "TranscendSnapshot"; }
    const String getApplicationVersion() override { return "1.1"; }

    void initialise (const String& args) override
    {
        outDir = args.isNotEmpty() ? File (args.unquoted()) : File::getCurrentWorkingDirectory();
        proc = std::make_unique<TranscendProcessor>();
        proc->setPlayConfigDetails (2, 2, 48000.0, 480);
        proc->prepareToPlay (48000.0, 480);

        // Nodes engine: a kick node boosting the attack, a snare node cutting attack and sustain
        set (pid::node (0, "on"), 1.0f); set (pid::node (0, "freq"), 60.0f); set (pid::node (0, "aMode"), 1.0f); set (pid::node (0, "aGain"), 6.0f);
        set (pid::node (4, "on"), 1.0f); set (pid::node (4, "freq"), 2500.0f); set (pid::node (4, "aGain"), 8.0f); set (pid::node (4, "sGain"), 5.0f);
        // Spectral engine: boost the kick attack, tame the hat (own timing and threshold), one node bypassed
        set (pid::snode (0, "on"), 1.0f); set (pid::snode (0, "freq"), 70.0f); set (pid::snode (0, "aMode"), 1.0f); set (pid::snode (0, "aGain"), 9.0f);
        set (pid::snode (0, "sGain"), 4.0f); set (pid::snode (0, "focus"), 60.0f);
        set (pid::snode (1, "on"), 1.0f); set (pid::snode (1, "freq"), 6000.0f); set (pid::snode (1, "q"), 0.6f); set (pid::snode (1, "aGain"), 10.0f);
        set (pid::snode (1, "link"), 0.0f); set (pid::snode (1, "rel"), 120.0f); set (pid::snode (1, "thr"), 4.5f); set (pid::snode (1, "adapt"), 30.0f);
        set (pid::snode (2, "on"), 1.0f); set (pid::snode (2, "freq"), 600.0f); set (pid::snode (2, "active"), 0.0f);

        set (pid::engine, (float) pid::nodes);
        openEditor();
        startTimer (10);
    }

    void shutdown() override
    {
        editor.reset();
        proc.reset();
    }

private:
    void set (const String& id, float v)
    {
        auto* p = proc->apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (v));
    }

    void openEditor()
    {
        editor.reset();
        editor.reset (proc->createEditor());
        editor->setSize (1180, 820);
    }

    void timerCallback() override
    {
        // 10 ms of audio per tick: pad + kick + hat pattern
        AudioBuffer<float> buf (2, 480);
        MidiBuffer m;
        for (int i = 0; i < 480; ++i, ++t)
        {
            const float ts = (float) t / 48000.0f;
            const int beat = t % 24000;
            const float kick = beat < 9000 ? 0.9f * std::sin (2.0f * MathConstants<float>::pi * (55.0f + 90.0f * std::exp (-(float) beat / 900.0f)) * (float) beat / 48000.0f) * std::exp (-(float) beat / 4000.0f) : 0.0f;
            const int hb = (t + 12000) % 12000;
            const float hat = hb < 3000 ? 0.25f * noise (rng) * std::exp (-(float) hb / 400.0f) : 0.0f;
            const float pad = 0.06f * (std::sin (2 * MathConstants<float>::pi * 220.0f * ts) + std::sin (2 * MathConstants<float>::pi * 277.2f * ts) + 0.5f * std::sin (2 * MathConstants<float>::pi * 659.3f * ts));
            buf.setSample (0, i, kick + hat + pad);
            buf.setSample (1, i, kick + 0.9f * hat + pad);
        }
        proc->processBlock (buf, m);

        if (++ticks % 300 == 0) // every 3 s, so the detection strip is full
        {
            const auto& skins = ui::skins();
            String file;
            if (shots == 0) file = "gui_nodes";
            else if (shots == 1) file = "gui_spectral";
            else file = "skin_" + skins[(size_t) (shots - 2)].name.replaceCharacter (' ', '_').toLowerCase();
            auto img = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
            FileOutputStream os (outDir.getChildFile (file + ".png"));
            os.setPosition (0);
            os.truncate();
            PNGImageFormat().writeImageToStream (img, os);

            ++shots;
            if (shots == 1)
            {
                set (pid::engine, (float) pid::spectral);
                openEditor(); // opens on the first placed node
            }
            else if (shots - 2 < (int) skins.size())
                proc->apvts.state.setProperty ("skin", skins[(size_t) (shots - 2)].name, nullptr);
            else { stopTimer(); quit(); }
        }
    }

    std::unique_ptr<TranscendProcessor> proc;
    std::unique_ptr<AudioProcessorEditor> editor;
    File outDir;
    std::mt19937 rng { 3 };
    std::normal_distribution<float> noise { 0.0f, 1.0f };
    int64 t = 0;
    int ticks = 0, shots = 0;
};

START_JUCE_APPLICATION (SnapshotApp)
