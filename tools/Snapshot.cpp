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

        // Nodes engine: a kick node boosting transients, a snare node cutting them
        set (pid::node (0, "on"), 1.0f); set (pid::node (0, "freq"), 60.0f); set (pid::node (0, "gain"), 6.0f);
        set (pid::node (4, "on"), 1.0f); set (pid::node (4, "freq"), 2500.0f); set (pid::node (4, "gain"), -8.0f);
        // Spectral engine: boost the kick's transients, tame the hat (own timing and threshold), one node bypassed
        set (pid::snode (0, "on"), 1.0f); set (pid::snode (0, "freq"), 70.0f); set (pid::snode (0, "gain"), 9.0f);
        set (pid::snode (0, "focus"), 60.0f);
        set (pid::snode (1, "on"), 1.0f); set (pid::snode (1, "freq"), 6000.0f); set (pid::snode (1, "q"), 0.6f); set (pid::snode (1, "gain"), -10.0f);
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

    static Display* findDisplay (Component* c)
    {
        if (auto* d = dynamic_cast<Display*> (c)) return d;
        for (auto* child : c->getChildren())
            if (auto* d = findDisplay (child)) return d;
        return nullptr;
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

            if (shots == 1) // Spectral: also show a node's details with the mouse resting on node 2
                if (auto* d = findDisplay (editor.get()))
                {
                    // node drag checks, with simulated mouse events on node 2 (6 kHz, -10 dB)
                    {
                        auto pv = [this] (const char* n) { return proc->apvts.getRawParameterValue (pid::snode (1, n))->load(); };
                        const auto plot = d->getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (18.0f).withTrimmedRight (34.0f);
                        auto handle = [&]
                        {
                            return Point<float> (plot.getX() + plot.getWidth() * std::log (pv ("freq") / 20.0f) / std::log (1000.0f),
                                                 plot.getCentreY() - pv ("gain") / 24.0f * plot.getHeight() * 0.44f);
                        };
                        auto ev = [&] (Point<float> at, ModifierKeys mods)
                        {
                            return MouseEvent (Desktop::getInstance().getMainMouseSource(), at, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                               d, d, Time::getCurrentTime(), at, Time::getCurrentTime(), 1, false);
                        };
                        const auto lmb = ModifierKeys (ModifierKeys::leftButtonModifier);
                        auto report = [] (bool ok, const char* what) { std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what); };

                        const float f0 = pv ("freq"), g0 = pv ("gain");
                        const auto grab = handle() + Point<float> (6.0f, 4.0f); // off-centre
                        d->mouseDown (ev (grab, lmb));
                        d->mouseDrag (ev (grab, lmb));
                        report (std::abs (pv ("freq") / f0 - 1.0f) < 0.002f && std::abs (pv ("gain") - g0) < 0.05f,
                                "grab off-centre, no movement: the node doesn't jump");
                        d->mouseDrag (ev (grab + Point<float> (-80.0f, -30.0f), lmb));
                        report (handle().getDistanceFrom (grab + Point<float> (-80.0f, -30.0f) - Point<float> (6.0f, 4.0f)) < 1.5f,
                                "drag: the grabbed point follows the mouse (offset kept)");
                        d->mouseUp (ev (grab + Point<float> (-80.0f, -30.0f), lmb));

                        const float f1 = pv ("freq"), g1 = pv ("gain");
                        const auto grab2 = handle();
                        d->mouseDown (ev (grab2, lmb));
                        d->mouseDrag (ev (grab2 + Point<float> (60.0f, 20.0f), ModifierKeys (ModifierKeys::leftButtonModifier | ModifierKeys::altModifier)));
                        report (pv ("freq") > f1 * 1.05f && pv ("gain") == g1, "Alt-drag, mostly horizontal: frequency moves, gain stays exactly");
                        d->mouseDrag (ev (grab2 + Point<float> (60.0f, 20.0f), lmb));
                        const auto before = handle();
                        d->mouseDrag (ev (grab2 + Point<float> (60.0f, 20.0f), ModifierKeys (ModifierKeys::leftButtonModifier | ModifierKeys::shiftModifier)));
                        report (handle().getDistanceFrom (before) < 1.0f, "Shift pressed mid-drag: no jump");
                        d->mouseUp (ev (grab2 + Point<float> (60.0f, 20.0f), lmb));
                        // put node 2 back for the screenshots
                        proc->apvts.getParameter (pid::snode (1, "freq"))->setValueNotifyingHost (proc->apvts.getParameter (pid::snode (1, "freq"))->convertTo0to1 (f0));
                        proc->apvts.getParameter (pid::snode (1, "gain"))->setValueNotifyingHost (proc->apvts.getParameter (pid::snode (1, "gain"))->convertTo0to1 (g0));
                        std::fflush (stdout);
                    }
                    // typing values on a node's label (node 2): double-click a value, type, Enter / Tab / Esc
                    {
                        auto pv = [this] (const char* n) { return proc->apvts.getRawParameterValue (pid::snode (1, n))->load(); };
                        auto report = [] (bool ok, const String& what) { std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8()); };
                        auto click2 = [&] (Point<float> at)
                        {
                            d->mouseMove (MouseEvent (Desktop::getInstance().getMainMouseSource(), at, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, d, d, Time::getCurrentTime(), at, Time::getCurrentTime(), 0, false));
                            d->mouseDoubleClick (MouseEvent (Desktop::getInstance().getMainMouseSource(), at, ModifierKeys (ModifierKeys::leftButtonModifier), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, d, d, Time::getCurrentTime(), at, Time::getCurrentTime(), 2, false));
                        };
                        auto textEditor = [&]() -> TextEditor*
                        {
                            for (auto* c : d->getChildren()) if (auto* t = dynamic_cast<TextEditor*> (c); t != nullptr && t->isVisible()) return t;
                            return nullptr;
                        };
                        // Enter / Esc reach a JUCE TextEditor's callbacks asynchronously (via the message loop): call
                        // them the way that loop would; Tab is handled synchronously by the field's own key handler
                        auto type = [&] (const String& text, int key, ModifierKeys mods = {})
                        {
                            if (auto* t = textEditor())
                            {
                                t->setText (text, false);
                                if (key == KeyPress::returnKey) { if (t->onReturnKey) t->onReturnKey(); }
                                else if (key == KeyPress::escapeKey) { if (t->onEscapeKey) t->onEscapeKey(); }
                                else t->keyPressed (KeyPress (key, mods, 0));
                            }
                        };
                        const float g0 = pv ("gain"), f0 = pv ("freq"), q0 = pv ("q");
                        d->selectedNode = 1;

                        click2 (d->labelField (1, Display::gainField).getCentre());
                        report (textEditor() != nullptr && d->isEditing(), "double-click the gain on the label: a text field opens");
                        type ("-4,5", KeyPress::returnKey);
                        report (std::abs (pv ("gain") + 4.5f) < 0.01f && ! d->isEditing(), "type -4,5 + Enter: gain = " + String (pv ("gain"), 2) + " dB");

                        click2 (d->labelField (1, Display::freqField).getCentre());
                        type ("A4", KeyPress::tabKey);
                        report (std::abs (pv ("freq") - 440.0f) < 0.5f && d->isEditing(), "type A4 + Tab: frequency = " + String (pv ("freq"), 1) + " Hz, next field open");
                        type ("2", KeyPress::returnKey);
                        report (std::abs (pv ("q") - 2.0f) < 0.01f, "Tab went to Q, type 2 + Enter: Q = " + String (pv ("q"), 2));

                        const float qBefore = pv ("q");
                        click2 (d->labelField (1, Display::qField).getCentre());
                        type ("9", KeyPress::escapeKey);
                        report (pv ("q") == qBefore && ! d->isEditing(), "type 9 + Esc: Q unchanged");

                        click2 (d->labelField (1, Display::gainField).getCentre());
                        type ("abc", KeyPress::returnKey);
                        report (std::abs (pv ("gain") + 4.5f) < 0.01f, "type abc + Enter: gain unchanged");

                        proc->undo.undo(); // the last change was typing Q = 2
                        report (std::abs (pv ("q") - q0) < 0.01f, "undo after typing Q: Q back to " + String (pv ("q"), 2));
                        for (auto [id, v] : { std::pair { "freq", f0 }, std::pair { "gain", g0 }, std::pair { "q", q0 } })
                            proc->apvts.getParameter (pid::snode (1, id))->setValueNotifyingHost (proc->apvts.getParameter (pid::snode (1, id))->convertTo0to1 (v));
                        // a picture of typing: the frequency field open on node 2, with the mouse on its label
                        click2 (d->labelField (1, Display::freqField).getCentre());
                        {
                            auto typing = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
                            FileOutputStream ts (outDir.getChildFile ("gui_typing.png"));
                            ts.setPosition (0);
                            ts.truncate();
                            PNGImageFormat().writeImageToStream (typing, ts);
                        }
                        type ("", KeyPress::escapeKey);
                        std::fflush (stdout);
                    }
                    // multi-select (Spectral nodes 1 and 2: 70 Hz +9 dB, 6 kHz -10 dB)
                    {
                        auto val = [this] (int i, const char* n) { return proc->apvts.getRawParameterValue (pid::snode (i, n))->load(); };
                        auto setv = [this] (int i, const char* n, float v) { auto* q = proc->apvts.getParameter (pid::snode (i, n)); q->setValueNotifyingHost (q->convertTo0to1 (v)); };
                        auto report = [] (bool ok, const String& what) { std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8()); };
                        const auto plot = d->getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (18.0f).withTrimmedRight (34.0f);
                        auto handle = [&] (int i)
                        {
                            return Point<float> (plot.getX() + plot.getWidth() * std::log (val (i, "freq") / 20.0f) / std::log (1000.0f),
                                                 plot.getCentreY() - val (i, "gain") / 24.0f * plot.getHeight() * 0.44f);
                        };
                        auto ev = [&] (Point<float> at, ModifierKeys mods, int clicks = 1)
                        {
                            return MouseEvent (Desktop::getInstance().getMainMouseSource(), at, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                               d, d, Time::getCurrentTime(), at, Time::getCurrentTime(), clicks, false);
                        };
                        const auto lmb = ModifierKeys (ModifierKeys::leftButtonModifier);
                        const auto cmd = ModifierKeys (ModifierKeys::leftButtonModifier | ModifierKeys::commandModifier);
                        const float f0 = val (0, "freq"), g0 = val (0, "gain"), f1 = val (1, "freq"), g1 = val (1, "gain"), q0 = val (0, "q"), q1 = val (1, "q");

                        // node 2 selected, Cmd/Ctrl-click node 1
                        d->mouseDown (ev (handle (1), lmb)); d->mouseUp (ev (handle (1), lmb));
                        d->mouseDown (ev (handle (0), cmd)); d->mouseUp (ev (handle (0), cmd));
                        report (d->selectionSize() == 2 && d->isSelected (0) && d->isSelected (1), "Cmd/Ctrl-click adds a node: " + String (d->selectionSize()) + " selected");

                        // drag node 2: node 1 moves by the same interval and the same dB
                        const auto from = handle (1);
                        d->mouseDown (ev (from, lmb));
                        d->mouseDrag (ev (from + Point<float> (-60.0f, -25.0f), lmb));
                        d->mouseUp (ev (from + Point<float> (-60.0f, -25.0f), lmb));
                        const float r1 = val (1, "freq") / f1, r0 = val (0, "freq") / f0;
                        const float dg1 = val (1, "gain") - g1, dg0 = val (0, "gain") - g0;
                        report (std::abs (r0 / r1 - 1.0f) < 0.001f && r1 < 0.95f && std::abs (dg0 - dg1) < 0.01f && dg1 > 1.0f,
                                "drag moves both: x" + String (r1, 3) + " / x" + String (r0, 3) + ", " + String (dg1, 2) + " / " + String (dg0, 2) + " dB");

                        // one undo step restores both
                        proc->undo.undo();
                        report (std::abs (val (0, "freq") - f0) < 0.1f && std::abs (val (1, "freq") - f1) < 0.5f
                                && std::abs (val (0, "gain") - g0) < 0.01f && std::abs (val (1, "gain") - g1) < 0.01f, "one undo restores both nodes");

                        // the wheel over a selected node: Q of both
                        d->mouseWheelMove (ev (handle (1), {}), MouseWheelDetails { 0.0f, 0.25f, false, false, false });
                        report (val (0, "q") > q0 * 1.2f && val (1, "q") > q1 * 1.2f, "wheel: Q of both (" + String (val (0, "q"), 2) + ", " + String (val (1, "q"), 2) + ")");
                        setv (0, "q", q0); setv (1, "q", q1);

                        // a plain click on empty space: back to one node
                        const Point<float> empty (plot.getX() + 20.0f, plot.getBottom() - 20.0f);
                        d->mouseDown (ev (empty, lmb)); d->mouseUp (ev (empty, lmb));
                        report (d->selectionSize() == 1, "click on empty space: " + String (d->selectionSize()) + " selected");

                        // a rectangle around node 2 only
                        const auto h1 = handle (1);
                        d->mouseDown (ev (h1 + Point<float> (-40.0f, -40.0f), lmb));
                        d->mouseDrag (ev (h1 + Point<float> (40.0f, 40.0f), lmb));
                        d->mouseUp (ev (h1 + Point<float> (40.0f, 40.0f), lmb));
                        report (d->selectionSize() == 1 && d->selectedNode == 1, "rectangle around node 2 only: node 2 selected");
                        // a rectangle around everything: all placed nodes
                        d->mouseDown (ev ({ plot.getX() + 2.0f, plot.getY() + 2.0f }, lmb));
                        d->mouseDrag (ev ({ plot.getRight() - 2.0f, plot.getBottom() - 2.0f }, lmb));
                        auto lasso = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
                        d->mouseUp (ev ({ plot.getRight() - 2.0f, plot.getBottom() - 2.0f }, lmb));
                        report (d->selectionSize() == 3, "rectangle around everything: " + String (d->selectionSize()) + " selected (3 placed)");
                        {
                            FileOutputStream ls (outDir.getChildFile ("gui_multiselect.png"));
                            ls.setPosition (0); ls.truncate();
                            PNGImageFormat().writeImageToStream (lasso, ls);
                        }
                        d->mouseDown (ev (empty, lmb)); d->mouseUp (ev (empty, lmb));
                        d->selectedNode = 0;
                        std::fflush (stdout);
                    }
                    // how long one repaint of the display takes (software renderer, 1x)
                    Image tmp (Image::ARGB, d->getWidth(), d->getHeight(), true);
                    const auto t0 = Time::getMillisecondCounterHiRes();
                    for (int k = 0; k < 60; ++k) { Graphics tg (tmp); d->paintEntireComponent (tg, true); }
                    std::printf ("display repaint: %.2f ms\n", (Time::getMillisecondCounterHiRes() - t0) / 60.0);
                    Image tmp2 (Image::ARGB, d->getWidth() * 2, d->getHeight() * 2, true);
                    const auto t1 = Time::getMillisecondCounterHiRes();
                    for (int k = 0; k < 60; ++k) { Graphics tg (tmp2); tg.addTransform (AffineTransform::scale (2.0f)); d->paintEntireComponent (tg, true); }
                    std::printf ("display repaint at 2x (Retina): %.2f ms\n", (Time::getMillisecondCounterHiRes() - t1) / 60.0);
                    std::fflush (stdout);
                    // node 2: 6 kHz, -10 dB (the display's own mapping: log frequency, +-24 dB over 88 % of the height)
                    const auto plot = d->getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (18.0f).withTrimmedRight (34.0f);
                    const Point<float> pos (plot.getX() + plot.getWidth() * std::log (6000.0f / 20.0f) / std::log (1000.0f),
                                            plot.getCentreY() + 10.0f / 24.0f * plot.getHeight() * 0.44f);
                    d->mouseMove (MouseEvent (Desktop::getInstance().getMainMouseSource(), pos, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                              d, d, Time::getCurrentTime(), pos, Time::getCurrentTime(), 0, false));
                    auto hover = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
                    FileOutputStream hs (outDir.getChildFile ("gui_hover.png"));
                    hs.setPosition (0);
                    hs.truncate();
                    PNGImageFormat().writeImageToStream (hover, hs);
                    d->mouseExit (MouseEvent (Desktop::getInstance().getMainMouseSource(), {}, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                              d, d, Time::getCurrentTime(), {}, Time::getCurrentTime(), 0, false));
                }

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
