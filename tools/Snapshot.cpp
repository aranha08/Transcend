// Dev tool: feeds a synthetic drum loop through the processor and renders the
// editor for each engine, then the Spectral view in every skin, to PNG
// (offscreen). Build with -DTRANSCEND_SNAPSHOT=ON.
#include "../Source/PluginEditor.h"
#include "../Source/PluginProcessor.h"
#include "../Source/gui/LookAndFeel.h"

#include <map>
#include <random>

using namespace juce;

class SnapshotApp : public JUCEApplication, private Timer
{
public:
    const String getApplicationName() override { return "TranscendSnapshot"; }
    const String getApplicationVersion() override { return "1.1.1"; }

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

    /** Multi-select, with simulated mouse events on the Spectral nodes:
        node 1 = 70 Hz +9 dB, node 2 = 6 kHz -10 dB, node 3 = 600 Hz 0 dB (bypassed). */
    void multiSelectChecks (Display& d)
    {
        struct Gestures : AudioProcessorListener
        {
            std::map<int, int> open, begun;
            void audioProcessorParameterChanged (AudioProcessor*, int, float) override {}
            void audioProcessorChanged (AudioProcessor*, const ChangeDetails&) override {}
            void audioProcessorParameterChangeGestureBegin (AudioProcessor*, int i) override { ++open[i]; ++begun[i]; }
            void audioProcessorParameterChangeGestureEnd (AudioProcessor*, int i) override { --open[i]; }
            bool balanced() const { for (auto& [k, v] : open) if (v != 0) return false; return true; }
            void clear() { open.clear(); begun.clear(); }
        } gestures;
        proc->addListener (&gestures);

        int passed = 0, total = 0;
        auto report = [&] (bool ok, const String& what) { ++total; passed += ok ? 1 : 0; std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8()); };
        auto val = [this] (int i, const char* n) { return proc->apvts.getRawParameterValue (pid::snode (i, n))->load(); };
        auto pindex = [this] (int i, const char* n) { return proc->apvts.getParameter (pid::snode (i, n))->getParameterIndex(); };
        auto near = [] (float a, float b, float tol) { return std::abs (a - b) <= tol; };
        const auto plot = d.getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (18.0f).withTrimmedRight (34.0f);
        auto handle = [&] (int i)
        {
            return Point<float> (plot.getX() + plot.getWidth() * std::log (val (i, "freq") / 20.0f) / std::log (1000.0f),
                                 plot.getCentreY() - val (i, "gain") / 24.0f * plot.getHeight() * 0.44f);
        };
        auto ev = [&] (Point<float> at, ModifierKeys mods)
        {
            return MouseEvent (Desktop::getInstance().getMainMouseSource(), at, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                               &d, &d, Time::getCurrentTime(), at, Time::getCurrentTime(), 1, false);
        };
        const auto lmb = ModifierKeys (ModifierKeys::leftButtonModifier);
        const auto cmd = ModifierKeys (ModifierKeys::leftButtonModifier | ModifierKeys::commandModifier);
        const auto shift = ModifierKeys (ModifierKeys::leftButtonModifier | ModifierKeys::shiftModifier);
        const auto alt = ModifierKeys (ModifierKeys::leftButtonModifier | ModifierKeys::altModifier);
        auto click = [&] (Point<float> at, ModifierKeys m) { d.mouseDown (ev (at, m)); d.mouseUp (ev (at, m)); };
        // Alt held at the click is bypass, so Alt (one axis) is pressed once the drag has started
        auto drag = [&] (Point<float> from, Point<float> to, ModifierKeys m)
        {
            d.mouseDown (ev (from, m.isAltDown() ? ModifierKeys (ModifierKeys::leftButtonModifier) : m));
            for (int s = 1; s <= 8; ++s) d.mouseDrag (ev (from + (to - from) * ((float) s / 8.0f), m));
            d.mouseUp (ev (to, m));
        };
        auto wheel = [&] (Point<float> at, float dy) { d.mouseWheelMove (ev (at, {}), MouseWheelDetails { 0.0f, dy, false, false, false }); };
        const Point<float> empty (plot.getX() + 20.0f, plot.getBottom() - 20.0f);
        auto sel = [&]
        {
            String s;
            for (int k = 0; k < 3; ++k) if (d.isSelected (k)) s << (s.isEmpty() ? "" : "+") << (k + 1);
            return "{" + s + "} main " + String (d.selectedNode + 1);
        };
        auto is = [&] (std::initializer_list<int> nodes, int main)
        {
            int n = 0;
            for (int k : nodes) n += d.isSelected (k) ? 1 : 0;
            return n == (int) nodes.size() && d.selectionSize() == (int) nodes.size() && d.selectedNode == main;
        };

        struct Node { float freq, gain, q, active; };
        const Node start[3] = { { 70.0f, 9.0f, val (0, "q"), 1.0f }, { 6000.0f, -10.0f, 0.6f, 1.0f }, { 600.0f, 0.0f, val (2, "q"), 0.0f } };
        auto restore = [&] (int selectNode)
        {
            for (int k = 0; k < 3; ++k)
            {
                set (pid::snode (k, "on"), 1.0f); set (pid::snode (k, "freq"), start[k].freq); set (pid::snode (k, "gain"), start[k].gain);
                set (pid::snode (k, "q"), start[k].q); set (pid::snode (k, "active"), start[k].active);
            }
            click (empty, lmb);
            if (selectNode >= 0) click (handle (selectNode), lmb);
            proc->undo.clear();
            gestures.clear();
        };
        auto isStart = [&] (int k) { return near (val (k, "freq"), start[k].freq, start[k].freq * 0.002f) && near (val (k, "gain"), start[k].gain, 0.02f)
                                            && near (val (k, "q"), start[k].q, 0.005f) && val (k, "active") == start[k].active && val (k, "on") > 0.5f; };

        // ---- selecting
        restore (1);
        report (is ({ 1 }, 1), "click node 2: only node 2 " + sel());
        click (handle (0), cmd);
        report (is ({ 0, 1 }, 0), "Cmd/Ctrl-click node 1: added, it becomes the main node " + sel());
        click (handle (2), cmd);
        report (is ({ 0, 1, 2 }, 2), "Cmd/Ctrl-click node 3 (bypassed): added too " + sel());
        click (handle (2), cmd);
        report (is ({ 0, 1 }, 0), "Cmd/Ctrl-click node 3 again: taken out, the main node moves to a selected one " + sel());
        click (handle (0), cmd);
        report (is ({ 1 }, 1), "Cmd/Ctrl-click the main node: taken out, node 2 is main " + sel());
        click (handle (1), cmd);
        report (is ({ 1 }, 1), "Cmd/Ctrl-click the only selected node: stays selected (never empty) " + sel());
        click (handle (0), cmd);
        click (handle (1), lmb);
        report (is ({ 0, 1 }, 1), "plain click on a selected node: selection kept, it becomes main " + sel());
        click (handle (2), lmb);
        report (is ({ 2 }, 2), "plain click on an unselected node: only that one " + sel());
        report (isStart (0) && isStart (1) && isStart (2), "clicks without moving change no value");

        // ---- rectangle
        restore (0);
        const auto h1 = handle (1);
        drag (h1 + Point<float> (-40.0f, -40.0f), h1 + Point<float> (40.0f, 40.0f), lmb);
        report (is ({ 1 }, 1), "rectangle around node 2: node 2 " + sel());
        const auto h0 = handle (0);
        drag (h0 + Point<float> (-30.0f, -30.0f), h0 + Point<float> (30.0f, 30.0f), cmd);
        report (is ({ 0, 1 }, 1), "Cmd/Ctrl + rectangle around node 1: added " + sel());
        drag ({ plot.getX() + 2.0f, plot.getY() + 2.0f }, { plot.getRight() - 2.0f, plot.getBottom() - 2.0f }, lmb);
        report (d.selectionSize() == 3, "rectangle around everything: all 3 nodes " + sel());
        {
            // live: the rectangle grows over two nodes, then shrinks back over one
            d.mouseDown (ev ({ plot.getRight() - 2.0f, plot.getY() + 2.0f }, lmb));
            d.mouseDrag (ev ({ handle (2).x - 20.0f, plot.getBottom() - 2.0f }, lmb));
            const int both = d.selectionSize();
            d.mouseDrag (ev ({ handle (1).x - 20.0f, plot.getBottom() - 2.0f }, lmb));
            d.mouseUp (ev ({ handle (1).x - 20.0f, plot.getBottom() - 2.0f }, lmb));
            report (both == 2 && is ({ 1 }, 1), "rectangle follows the mouse: 2 nodes, then shrunk to 1 " + sel());
        }
        click (handle (0), cmd);
        drag ({ plot.getX() + 5.0f, plot.getBottom() - 40.0f }, { plot.getX() + 60.0f, plot.getBottom() - 5.0f }, lmb);
        report (d.selectionSize() == 1, "rectangle over no node: back to one node " + sel());
        click (handle (0), cmd);
        click (empty, lmb);
        report (d.selectionSize() == 1, "click on empty space: back to one node " + sel());
        report (isStart (0) && isStart (1) && isStart (2), "selecting moves no node");

        // ---- moving several nodes
        restore (1);
        click (handle (0), cmd);
        click (handle (1), lmb);
        gestures.clear();
        drag (handle (1), handle (1) + Point<float> (-60.0f, -25.0f), lmb);
        {
            const float r1 = val (1, "freq") / start[1].freq, r0 = val (0, "freq") / start[0].freq;
            const float dg1 = val (1, "gain") - start[1].gain, dg0 = val (0, "gain") - start[0].gain;
            report (near (r0 / r1, 1.0f, 0.002f) && r1 < 0.95f && near (dg0, dg1, 0.02f) && dg1 > 1.0f,
                    "drag node 2: node 1 moves by the same interval and dB (x" + String (r1, 3) + " / x" + String (r0, 3) + ", " + String (dg1, 2) + " / " + String (dg0, 2) + " dB)");
            report (isStart (2), "drag: the unselected node 3 stays put");
            bool all = gestures.balanced();
            for (int k : { 0, 1 }) for (const char* n : { "freq", "gain" }) all = all && gestures.begun[pindex (k, n)] == 1;
            report (all && gestures.begun.count (pindex (2, "freq")) == 0, "drag: one host gesture per moved parameter, all closed (automation records cleanly)");
            const float m0 = val (0, "freq"), m1 = val (1, "freq");
            proc->undo.undo();
            report (isStart (0) && isStart (1), "one undo puts both nodes back");
            proc->undo.redo();
            report (near (val (0, "freq"), m0, 0.1f) && near (val (1, "freq"), m1, 1.0f), "redo moves both again");
            report (! proc->undo.undo() || (isStart (0) && isStart (1) && ! proc->undo.canUndo()), "the group move was exactly one undo step");
        }
        restore (1); click (handle (0), cmd); click (handle (1), lmb);
        drag (handle (1), handle (1) + Point<float> (-90.0f, -6.0f), alt);
        report (val (0, "gain") == start[0].gain && val (1, "gain") == start[1].gain && near ((val (0, "freq") / start[0].freq) / (val (1, "freq") / start[1].freq), 1.0f, 0.002f)
                && val (1, "freq") < start[1].freq * 0.9f, "Alt-drag sideways: " + String (val (0, "gain"), 4) + " / " + String (val (1, "gain"), 4) + " dB, x" + String (val (0, "freq") / start[0].freq, 3) + " / x" + String (val (1, "freq") / start[1].freq, 3) + ": both move in frequency only, gains exact");
        restore (1); click (handle (0), cmd); click (handle (1), lmb);
        drag (handle (1), handle (1) + Point<float> (-50.0f, 0.0f), shift);
        {
            const float r1 = val (1, "freq") / start[1].freq, r0 = val (0, "freq") / start[0].freq;
            report (r1 < 1.0f && r1 > 0.95f && near (r0 / r1, 1.0f, 0.002f), "Shift-drag: fine, both by the same small interval (x" + String (r1, 4) + ")");
        }
        restore (1); click (handle (0), cmd);
        drag (handle (0), { plot.getX() - 300.0f, handle (0).y }, lmb);
        report (near (val (0, "freq"), 20.0f, 0.05f) && near (val (1, "freq"), 6000.0f * 20.0f / 70.0f, 1.0f),
                "drag past 20 Hz: the group stops when node 1 reaches the edge, interval kept (" + String (val (0, "freq"), 1) + " Hz, " + String (val (1, "freq"), 0) + " Hz)");
        restore (1); click (handle (0), cmd); click (handle (1), lmb);
        drag (handle (1), { plot.getRight() + 400.0f, handle (1).y }, lmb);
        report (near (val (1, "freq"), 20000.0f, 2.0f) && near (val (0, "freq"), 70.0f * 20000.0f / 6000.0f, 0.5f),
                "drag past 20 kHz: the group stops at the edge, interval kept (" + String (val (0, "freq"), 1) + " Hz, " + String (val (1, "freq"), 0) + " Hz)");
        restore (1); click (handle (0), cmd);
        drag (handle (0), { handle (0).x, plot.getY() - 300.0f }, alt);
        report (near (val (0, "gain"), 24.0f, 0.01f) && near (val (1, "gain"), 5.0f, 0.02f),
                "drag up past +24 dB: the group stops when node 1 reaches +24, node 2 = +5 dB (" + String (val (1, "gain"), 2) + ")");
        restore (1); click (handle (0), cmd);
        drag (handle (0), { handle (0).x, plot.getBottom() + 300.0f }, alt);
        report (near (val (1, "gain"), -24.0f, 0.01f) && near (val (0, "gain"), -5.0f, 0.02f),
                "drag down past -24 dB: the group stops when node 2 reaches -24, node 1 = -5 dB (" + String (val (0, "gain"), 2) + ")");
        restore (1); click (handle (0), cmd);
        drag (handle (2), handle (2) + Point<float> (40.0f, -20.0f), lmb);
        report (is ({ 2 }, 2) && isStart (0) && isStart (1) && val (2, "freq") > start[2].freq, "dragging an unselected node: only that node moves, it becomes the selection");

        // ---- mouse wheel (Q)
        restore (1); click (handle (0), cmd); click (handle (1), lmb);
        wheel (handle (1), 0.25f);
        {
            const float k0 = val (0, "q") / start[0].q, k1 = val (1, "q") / start[1].q;
            report (k0 > 1.2f && near (k0, k1, 0.01f) && isStart (2), "wheel over a selected node: Q of both by the same factor (x" + String (k1, 3) + "), node 3 untouched");
            proc->undo.undo();
            report (isStart (0) && isStart (1), "one undo puts both Qs back");
        }
        wheel (handle (2), 0.25f);
        report (val (2, "q") > start[2].q * 1.2f && isStart (0) && isStart (1), "wheel over an unselected node: only its Q");
        restore (1);
        wheel (handle (1), 0.1f); wheel (handle (1), 0.1f); wheel (handle (1), 0.1f);
        proc->undo.undo();
        report (isStart (1), "one node: quick wheel moves merge into one undo step");
        wheel (empty, 0.25f);
        report (val (1, "q") > start[1].q * 1.2f, "wheel over empty space: the main node's Q");

        // ---- right-click menu
        restore (1); click (handle (0), cmd);
        report (d.menuNodes (0) == std::vector<int> { 0, 1 } && d.menuNodes (2) == std::vector<int> { 2 },
                "menu on a selected node acts on the selection, on another node only on that node");
        d.applyMenu (0, Display::menuActive);
        report (val (0, "active") == 0.0f && val (1, "active") == 0.0f && val (2, "active") == 0.0f && is ({ 0, 1 }, 0), "menu Active: both bypassed, selection kept");
        proc->undo.undo();
        report (isStart (0) && isStart (1), "one undo: both active again");
        restore (1); click (handle (2), cmd);
        d.applyMenu (2, Display::menuActive);
        report (val (1, "active") == 1.0f && val (2, "active") == 1.0f, "menu Active from a bypassed node: all take its opposite (both on)");
        restore (1); click (handle (0), cmd);
        d.applyMenu (1, Display::menuGainZero);
        report (val (0, "gain") == 0.0f && val (1, "gain") == 0.0f && isStart (2), "menu Gain to 0 dB: both at 0 dB");
        proc->undo.undo();
        report (isStart (0) && isStart (1), "one undo: both gains back");
        restore (1); click (handle (0), cmd);
        d.applyMenu (1, Display::menuRemove);
        report (val (0, "on") == 0.0f && val (1, "on") == 0.0f && val (2, "on") == 1.0f && is ({ 2 }, 2), "menu Remove: both removed, node 3 left and selected " + sel());
        proc->undo.undo();
        report (isStart (0) && isStart (1), "one undo: both nodes back with their settings");
        restore (1);
        d.applyMenu (0, Display::menuGainZero);
        report (val (0, "gain") == 0.0f && isStart (1), "menu on an unselected node: only that node");

        // ---- the selection follows the rest of the plug-in
        restore (1); click (handle (0), cmd);
        set (pid::engine, (float) pid::nodes); d.syncSelection();
        set (pid::engine, (float) pid::spectral); d.syncSelection();
        report (d.selectionSize() == 1, "switching engine: back to one node " + sel());
        restore (1); click (handle (0), cmd);
        d.selectedNode = 2; d.syncSelection();
        report (is ({ 2 }, 2), "a node chosen in the panel: just that one " + sel());
        restore (1); click (handle (0), cmd); click (handle (2), cmd);
        set (pid::snode (0, "on"), 0.0f); d.syncSelection();
        report (! d.isSelected (0) && is ({ 1, 2 }, 2), "a selected node removed elsewhere leaves the selection " + sel());

        // a picture of a selection
        restore (1); click (handle (0), cmd);
        d.mouseDown (ev ({ plot.getX() + 2.0f, plot.getY() + 2.0f }, cmd));
        d.mouseDrag (ev ({ handle (1).x - 60.0f, plot.getBottom() - 10.0f }, cmd));
        auto pic = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
        d.mouseUp (ev ({ handle (1).x - 60.0f, plot.getBottom() - 10.0f }, cmd));
        {
            FileOutputStream ls (outDir.getChildFile ("gui_multiselect.png"));
            ls.setPosition (0); ls.truncate();
            PNGImageFormat().writeImageToStream (pic, ls);
        }

        restore (1);
        proc->removeListener (&gestures);
        std::printf ("multi-select: %d of %d checks passed\n", passed, total);
        std::fflush (stdout);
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
                    multiSelectChecks (*d);
                    d->selectedNode = 0;
                    d->syncSelection();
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
