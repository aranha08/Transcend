// Dev tool: feeds a synthetic drum loop through the processor and renders the
// editor for each engine, then the Nodes view in every skin, to PNG (offscreen).
// Build with -DTRANSCEND_SNAPSHOT=ON.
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
        editor.reset (proc->createEditor());
        editor->setSize (1060, 690);
        // show node 1 with its own speed / sensitivity
        auto set = [this] (const String& id, float v) { auto* p = proc->apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (v)); };
        set (pid::node (0, "link"), 0.0f);
        set (pid::node (0, "speed"), 60.0f);
        set (pid::node (0, "sens"), 70.0f);
        setEngine (1);
        startTimer (10);
    }

    void shutdown() override
    {
        editor.reset();
        proc.reset();
    }

private:
    void setEngine (int e)
    {
        auto* p = proc->apvts.getParameter (pid::engine);
        p->setValueNotifyingHost (p->convertTo0to1 ((float) e));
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

        if (++ticks % 180 == 0) // every 1.8 s
        {
            static const char* names[] = { "spectral", "nodes", "multiband" };
            const int engine = (int) proc->apvts.getRawParameterValue (pid::engine)->load();
            const auto& skins = ui::skins();
            const String file = shots < 3 ? String ("gui_") + names[engine]
                                          : "skin_" + skins[(size_t) (shots - 3)].name.replaceCharacter (' ', '_').toLowerCase();
            auto img = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
            FileOutputStream os (outDir.getChildFile (file + ".png"));
            os.setPosition (0);
            os.truncate();
            PNGImageFormat().writeImageToStream (img, os);

            ++shots;
            if (shots == 1) setEngine (2);
            else if (shots == 2)
            {
                // spectral: range off, three nodes (boost, cut, one bypassed)
                auto set = [this] (const String& id, float v) { auto* p = proc->apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (v)); };
                set (pid::specOn, 0.0f);
                set (pid::snode (0, "on"), 1.0f); set (pid::snode (0, "freq"), 70.0f);  set (pid::snode (0, "mode"), 1.0f); set (pid::snode (0, "boost"), 9.0f);
                set (pid::snode (1, "on"), 1.0f); set (pid::snode (1, "freq"), 3200.0f); set (pid::snode (1, "q"), 0.7f); set (pid::snode (1, "cut"), 12.0f);
                set (pid::snode (0, "link"), 0.0f); set (pid::snode (0, "speed"), 80.0f); set (pid::snode (0, "sens"), 70.0f);
                set (pid::snode (2, "on"), 1.0f); set (pid::snode (2, "freq"), 11000.0f); set (pid::snode (2, "active"), 0.0f);
                setEngine (0);
                // reopen the editor, as a user would, so it opens on the first spectral node
                editor.reset();
                editor.reset (proc->createEditor());
                editor->setSize (1060, 690);
            }
            else if (shots - 3 < (int) skins.size())
            {
                setEngine (1);
                proc->apvts.state.setProperty ("skin", skins[(size_t) (shots - 3)].name, nullptr);
            }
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
