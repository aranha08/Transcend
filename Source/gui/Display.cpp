#include "Display.h"

using namespace juce;
using namespace ui;

namespace
{
// The display refreshes at 60 Hz. Its smoothing was tuned per frame at 40 Hz: perFrame() converts
// those coefficients so the analyzer moves at the same speed per second at any refresh rate.
constexpr int refreshHz = 60;
inline float perFrame (float coefAt40Hz) { return 1.0f - std::pow (1.0f - coefAt40Hz, 40.0f / (float) refreshHz); }
constexpr float fMin = 20.0f, fMax = 20000.0f;
constexpr float gainRange = 24.0f;        // overlay: ±24 dB
constexpr float specTop = 6.0f, specBottom = -90.0f;
} // namespace

Display::Display (TranscendProcessor& p) : proc (p)
{
    fftData.assign ((size_t) fftSize * 2, 0.0f);
    bodyDisp.fill (specBottom);
    setOpaque (true);
    startTimerHz (refreshHz);
}

Display::~Display() { stopTimer(); }

void Display::resized()
{
    plot = getLocalBounds().toFloat().reduced (1.0f).withTrimmedBottom (18.0f).withTrimmedRight (34.0f);
    const auto cols = (size_t) jmax (1, (int) plot.getWidth());
    specIn.assign (cols, specBottom);
    specOut.assign (cols, specBottom);
}

float Display::xForFreq (float f) const
{
    return plot.getX() + plot.getWidth() * std::log (jlimit (fMin, fMax, f) / fMin) / std::log (fMax / fMin);
}
float Display::freqForX (float x) const
{
    return fMin * std::pow (fMax / fMin, jlimit (0.0f, 1.0f, (x - plot.getX()) / plot.getWidth()));
}
float Display::yForGain (float db) const
{
    return plot.getCentreY() - (db / gainRange) * plot.getHeight() * 0.44f;
}
float Display::yForSpec (float db) const
{
    return jmap (jlimit (specBottom, specTop, db), specBottom, specTop, plot.getBottom(), plot.getY());
}

void Display::setParam (const String& id, float value)
{
    // a complete gesture, so the host sees the edit and it lands in the undo history
    if (auto* p = param (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
}

//==============================================================================
void Display::timerCallback()
{
    auto analyse = [this] (const AnalyserTap& tap, std::vector<float>& dest)
    {
        tap.read (fftData.data(), fftSize);
        window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
        std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (fftData.data());

        const float rate = (float) proc.currentRate.load();
        const float norm = 2.0f / ((float) fftSize * 0.3587f); // Blackman-Harris coherent gain
        const float binHz = rate / (float) fftSize;
        const int cols = (int) dest.size();
        for (int x = 0; x < cols; ++x)
        {
            const float f0 = freqForX (plot.getX() + (float) x), f1 = freqForX (plot.getX() + (float) x + 1.0f);
            float m;
            if (f1 - f0 < binHz * 2.0f)
            {
                // fewer bins than pixels: interpolate smoothly between bins (no staircase)
                const float fb = jlimit (1.0f, (float) (fftSize / 2 - 2), 0.5f * (f0 + f1) / binHz);
                const int b = (int) fb;
                const float fr = fb - (float) b;
                m = fftData[(size_t) b] * (1.0f - fr) + fftData[(size_t) b + 1] * fr;
            }
            else
            {
                const int b0 = jlimit (1, fftSize / 2 - 1, (int) std::floor (f0 / binHz));
                const int b1 = jlimit (b0, fftSize / 2 - 1, (int) std::ceil (f1 / binHz));
                m = 0.0f;
                for (int b = b0; b <= b1; ++b) m = jmax (m, fftData[(size_t) b]);
            }
            // +4.5 dB/oct tilt (pivot 1 kHz) so a mix reads roughly flat
            const float db = Decibels::gainToDecibels (m * norm, -150.0f) + 4.5f * std::log2 (jmax (f0, 1.0f) / 1000.0f);
            float& d = dest[(size_t) x];
            d = db > d ? d + (db - d) * perFrame (0.6f) : jmax (db, d - 1.6f * 40.0f / (float) refreshHz);
        }
    };
    if (! specIn.empty())
    {
        analyse (proc.tapIn, specIn);
        analyse (proc.tapOut, specOut);
    }

    // gain overlays: fast attack, gentle release, so short transients stay visible
    auto follow = [] (float& d, float v)
    {
        d = std::abs (v) > std::abs (d) ? v : d + (v - d) * perFrame (0.18f);
    };
    for (int i = 0; i < pid::numNodes; ++i) follow (nodeGainDisp[(size_t) i], proc.nodeMeter[(size_t) i].load());

    // body level of each node's region, as drawn: the input spectrum's power average over the
    // region, followed slowly upwards and faster downwards, so the transients poke out above it
    if (! specIn.empty())
        for (int i = 0; i < pid::numNodes; ++i)
        {
            const auto span = nodeSpan (i);
            const int c0 = jlimit (0, (int) specIn.size() - 1, (int) (span.getStart() - plot.getX()));
            const int c1 = jlimit (c0, (int) specIn.size() - 1, (int) (span.getEnd() - plot.getX()));
            double acc = 0.0;
            for (int c = c0; c <= c1; ++c) acc += std::pow (10.0, specIn[(size_t) c] * 0.1);
            const float level = (float) (10.0 * std::log10 (acc / (double) (c1 - c0 + 1) + 1e-30));
            float& b = bodyDisp[(size_t) i];
            b += (level - b) * (level > b ? perFrame (0.06f) : perFrame (0.25f));
        }
    for (int i = 0; i < tr::SpectralEngine::displayPoints; ++i)
        follow (specGainDisp[(size_t) i], proc.spectral.display[(size_t) i].load());

    syncSelection();
    repaint();
}

void Display::syncSelection()
{
    // another engine, or a node chosen in the panel: back to a single selection
    const int engine = (int) pv (pid::engine);
    if (engine != lastEngine || selectedNode != lastSelected) { lastEngine = engine; selectOnly (selectedNode); }
    for (int i = 0; i < pid::numNodes; ++i)
        if (! placed (i)) selMask &= ~(1u << i);
}

int Display::selectionSize() const
{
    int n = 0;
    for (int i = 0; i < pid::numNodes; ++i) n += (placed (i) && isSelected (i)) ? 1 : 0;
    return n;
}

//==============================================================================
void Display::paint (Graphics& g)
{
    const auto& sk = skinOf (*this);
    g.fillAll (sk.screen);
    paintGrid (g);
    paintSpectrum (g);

    switch ((int) pv (pid::engine))
    {
        case pid::spectral: paintSpectral (g); paintThresholds (g); paintNodes (g, true); break;
        default: paintThresholds (g); paintNodes (g, false); break;
    }

    if (drag == Drag::lasso && ! lassoRect.isEmpty())
    {
        g.setColour (sk.screenText.withAlpha (0.08f));
        g.fillRect (lassoRect);
        g.setColour (sk.screenText.withAlpha (0.45f));
        g.drawRect (lassoRect, 1.0f);
    }

    g.setColour (sk.panelEdge);
    g.drawRect (getLocalBounds(), 1);
}

void Display::paintGrid (Graphics& g)
{
    const auto& sk = skinOf (*this);
    g.setFont (panelFont (11.0f, false));
    const float freqs[] = { 20, 30, 40, 50, 60, 80, 100, 200, 300, 400, 500, 600, 800, 1000, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 20000 };
    for (float f : freqs)
    {
        const float x = xForFreq (f);
        const bool major = (f == 100 || f == 1000 || f == 10000);
        g.setColour (major ? sk.screenGrid.brighter (0.25f) : sk.screenGrid);
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
    }
    const std::pair<float, const char*> labels[] = { { 20, "20" }, { 50, "50" }, { 100, "100" }, { 200, "200" }, { 500, "500" },
                                                     { 1000, "1k" }, { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" }, { 20000, "20k" } };
    g.setColour (sk.screenDim);
    for (auto& [f, t] : labels)
        g.drawText (t, Rectangle<float> (xForFreq (f) - 20.0f, plot.getBottom() + 2.0f, 40.0f, 14.0f)
                           .constrainedWithin (getLocalBounds().toFloat().reduced (3.0f, 0.0f)), Justification::centred);

    // gain axis (right)
    for (float db : { -24.0f, -12.0f, 0.0f, 12.0f, 24.0f })
    {
        const float y = yForGain (db);
        g.setColour (db == 0.0f ? sk.screenGrid.brighter (0.4f) : sk.screenGrid);
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (sk.screenDim);
        g.drawText ((db > 0 ? "+" : "") + String ((int) db), Rectangle<float> (plot.getRight() + 2.0f, y - 7.0f, 30.0f, 14.0f), Justification::centredLeft);
    }
}

void Display::paintSpectrum (Graphics& g)
{
    const auto& sk = skinOf (*this);
    if (specIn.empty()) return;
    auto makePath = [this] (const std::vector<float>& d, bool closed)
    {
        Path p;
        p.startNewSubPath (plot.getX(), closed ? plot.getBottom() : yForSpec (d[0]));
        for (size_t x = 0; x < d.size(); ++x)
            p.lineTo (plot.getX() + (float) x, yForSpec (d[x]));
        if (closed)
        {
            p.lineTo (plot.getRight(), plot.getBottom());
            p.closeSubPath();
        }
        return p;
    };
    g.setColour (sk.spectrumFill.withAlpha (0.55f));
    g.fillPath (makePath (specIn, true));
    g.setColour (sk.screenText.withAlpha (0.55f));
    g.strokePath (makePath (specOut, false), PathStrokeType (1.2f));
}

static Colour gainColour (const Skin& sk, float db) { return db < 0.0f ? sk.cut : sk.boost; }

String Display::nid (int i, const char* p) const
{
    return (int) pv (pid::engine) == pid::spectral ? pid::snode (i, p) : pid::node (i, p);
}

bool Display::labelShown (int i) const
{
    // details for the selected node (they move when another node is selected), and for a node
    // while the mouse is on it (or on its label) or while it is dragged. Every node's region and
    // live processing stay drawn either way.
    return i >= 0 && placed (i) && (i == selectedNode || i == labelNode || i == editNode || (drag == Drag::node && dragIndex == i));
}

Rectangle<float> Display::labelBox (int i) const
{
    return Rectangle<float> (206.0f, 20.0f).withCentre (handlePos (i).translated (0, -28.0f)).constrainedWithin (plot);
}

Point<float> Display::handlePos (int i) const
{
    return { xForFreq (pv (nid (i, "freq"))), yForGain (jlimit (-gainRange, gainRange, pv (nid (i, "gain")))) };
}

float Display::gainForY (float y) const
{
    return (plot.getCentreY() - y) / (plot.getHeight() * 0.44f) * gainRange;
}

String Display::fieldParam (int node, int field) const
{
    return nid (node, field == freqField ? "freq" : (field == qField ? "q" : "gain"));
}

String Display::fieldText (int node, int field) const
{
    if (field == freqField) return fmt::hz (pv (nid (node, "freq")));
    if (field == qField) return String (pv (nid (node, "q")), 2);
    return fmt::db (pv (nid (node, "gain")));
}

Rectangle<float> Display::labelField (int node, int field) const
{
    // laid out like the label reads: "<freq>  Q <q>  <gain>", centred after the power icon
    auto box = labelBox (node);
    box.removeFromLeft (20.0f);
    box.removeFromRight (4.0f);
    const auto font = monoFont (12.0f);
    auto width = [&font] (const String& t) { return font.getStringWidthFloat (t); };
    const float wf = width (fieldText (node, freqField)), wq = width (fieldText (node, qField)), wg = width (fieldText (node, gainField));
    const float s1 = width ("  Q "), s2 = width ("  ");
    float x = box.getCentreX() - (wf + s1 + wq + s2 + wg) * 0.5f;
    const float xs[] = { x, x + wf + s1, x + wf + s1 + wq + s2 };
    const float ws[] = { wf, wq, wg };
    return { xs[field], box.getY(), ws[field], box.getHeight() };
}

void Display::startEdit (int node, int field)
{
    const auto& sk = skinOf (*this);
    editNode = node;
    editField = (field + numFields) % numFields;
    fieldEditor.setFont (monoFont (12.0f));
    fieldEditor.setJustification (Justification::centred);
    fieldEditor.setColour (TextEditor::backgroundColourId, sk.lcd);
    fieldEditor.setColour (TextEditor::textColourId, sk.lcdText);
    fieldEditor.setColour (TextEditor::outlineColourId, sk.lcdText.withAlpha (0.6f));
    fieldEditor.setColour (TextEditor::focusedOutlineColourId, sk.lcdText);
    fieldEditor.setColour (TextEditor::highlightColourId, sk.cut.withAlpha (0.45f));
    fieldEditor.setIndents (2, 1);
    fieldEditor.onReturnKey = [this] { finishEdit (true); };
    fieldEditor.onEscapeKey = [this] { finishEdit (false); };
    fieldEditor.onFocusLost = [this] { finishEdit (true); };
    fieldEditor.onTab = [this] (bool forward)
    {
        const int node = editNode, next = editField + (forward ? 1 : -1);
        finishEdit (true);
        if (node >= 0 && placed (node)) startEdit (node, next);
    };
    const auto r = labelField (editNode, editField);
    fieldEditor.setBounds (r.withSizeKeepingCentre (jmax (r.getWidth() + 12.0f, 64.0f), r.getHeight() - 2.0f).toNearestInt());
    fieldEditor.setText (fieldText (editNode, editField), false);
    if (! fieldEditor.isShowing()) addAndMakeVisible (fieldEditor);
    fieldEditor.setVisible (true);
    fieldEditor.grabKeyboardFocus();
    fieldEditor.selectAll();
    repaint();
}

void Display::finishEdit (bool commit)
{
    if (editNode < 0) return;
    const int node = editNode, field = editField;
    editNode = -1; // first: hiding the editor loses focus, which calls this again
    if (commit && placed (node))
        if (auto* p = param (fieldParam (node, field)))
        {
            const auto text = fieldEditor.getText();
            if (text.trim().isNotEmpty())
                setParam (fieldParam (node, field), p->convertFrom0to1 (p->getValueForText (text))); // one undo step
        }
    fieldEditor.setVisible (false);
    repaint();
}

float Display::specGainAt (float f) const
{
    constexpr int np = tr::SpectralEngine::displayPoints;
    const int i = jlimit (0, np - 1, (int) std::lround (std::log (jmax (20.0f, f) / 20.0f) / std::log (1000.0f) * (float) (np - 1)));
    return specGainDisp[(size_t) i];
}

void Display::paintNodes (Graphics& g, bool spectral)
{
    const auto& sk = skinOf (*this);
    const float cy = yForGain (0.0f);

    // Nodes engine: live composite of all bells (the Spectral engine draws its own per-bin gain)
    Path live;
    if (! spectral)
        for (int x = 0; x <= (int) plot.getWidth(); ++x)
        {
            const float f = freqForX (plot.getX() + (float) x);
            float sum = 0.0f;
            for (int i = 0; i < pid::numNodes; ++i)
            {
                if (std::abs (nodeGainDisp[(size_t) i]) < 0.01f) continue;
                sum += tr::bellDisplayDb (f, pv (nid (i, "freq")), pv (nid (i, "q")), nodeGainDisp[(size_t) i]);
            }
            const float y = yForGain (jlimit (-gainRange, gainRange, sum));
            if (x == 0) live.startNewSubPath (plot.getX(), y); else live.lineTo (plot.getX() + (float) x, y);
        }

    // available range of each active node (ghosted)
    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (! placed (i) || ! active (i)) continue;
        const float f0 = pv (nid (i, "freq")), q = pv (nid (i, "q"));
        auto shape = [&] (float amount)
        {
            Path p;
            p.startNewSubPath (plot.getX(), cy);
            for (int x = 0; x <= (int) plot.getWidth(); x += 2)
                p.lineTo (plot.getX() + (float) x, yForGain (tr::bellDisplayDb (freqForX (plot.getX() + (float) x), f0, q, amount)));
            p.lineTo (plot.getRight(), cy);
            p.closeSubPath();
            return p;
        };
        const bool sel = i == selectedNode;
        const float gain = pv (nid (i, "gain"));
        if (std::abs (gain) > 0.0f)
        {
            const auto p = shape (gain);
            const auto c = gain > 0.0f ? sk.boost : sk.cut;
            g.setColour (c.withAlpha (sel ? 0.22f : 0.10f));
            g.fillPath (p);
            g.setColour (c.withAlpha (sel ? 0.8f : 0.4f));
            g.strokePath (p, PathStrokeType (1.0f));
        }
    }

    if (! spectral)
    {
        Path fill (live);
        fill.lineTo (plot.getRight(), cy);
        fill.lineTo (plot.getX(), cy);
        fill.closeSubPath();
        g.setColour (sk.screenText.withAlpha (0.12f));
        g.fillPath (fill);
        g.setColour (sk.screenText);
        g.strokePath (live, PathStrokeType (2.0f));
    }

    // handles
    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (! placed (i)) continue;
        const float f0 = pv (nid (i, "freq"));
        const auto c = handlePos (i);
        const bool sel = i == selectedNode, on = active (i);
        const float gdb = spectral ? specGainAt (f0) : nodeGainDisp[(size_t) i];

        // live gain stem
        if (on && std::abs (gdb) > 0.05f)
        {
            g.setColour (gainColour (sk, gdb));
            g.drawLine (c.x, cy, c.x, yForGain (jlimit (-gainRange, gainRange, gdb)), 3.0f);
        }

        const float r = sel ? 11.0f : 9.0f;
        const auto circle = Rectangle<float> (r * 2, r * 2).withCentre (c);
        g.setColour (sk.screen);
        g.fillEllipse (circle);
        const bool alsoSel = ! sel && isSelected (i);
        if (on)
        {
            g.setColour (sel ? sk.cut : (alsoSel ? sk.cut.withAlpha (0.75f) : (i == hoverNode ? sk.screenText : sk.screenDim)));
            g.drawEllipse (circle, sel ? 2.5f : (alsoSel ? 2.0f : 1.5f));
            if (alsoSel) // a soft halo marks the rest of the selection
            {
                g.setColour (sk.cut.withAlpha (0.18f));
                g.drawEllipse (circle.expanded (3.0f), 3.0f);
            }
        }
        else // bypassed: dashed ring, dimmed number
        {
            Path ring;
            ring.addEllipse (circle.reduced (0.5f));
            Path dashed;
            const float dashes[] = { 2.5f, 2.5f };
            PathStrokeType (1.5f).createDashedStroke (dashed, ring, dashes, 2);
            g.setColour (sel ? sk.cut.withAlpha (0.7f) : sk.screenDim.withAlpha (0.8f));
            g.fillPath (dashed);
        }
        g.setColour (on ? sk.screenText : sk.screenDim);
        g.setFont (panelFont (11.0f));
        g.drawText (String (i + 1), circle, Justification::centred);
    }

    // labels with a power icon: click it to bypass / activate the node
    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (! labelShown (i)) continue;
        const bool on = active (i);
        auto box = labelBox (i);
        g.setColour (sk.lcd.withAlpha (0.9f));
        g.fillRoundedRectangle (box, 3.0f);
        auto icon = box.removeFromLeft (20.0f).reduced (4.0f);
        const auto ic = icon.getCentre();
        const float ir = icon.getWidth() * 0.5f;
        Path pw;
        pw.addCentredArc (ic.x, ic.y + 0.5f, ir, ir, 0.0f, 0.75f, MathConstants<float>::twoPi - 0.75f, true);
        const bool hot = powerRect (i).contains (hoverPos);
        g.setColour (on ? sk.cut : (hot ? sk.lcdText : sk.lcdText.withAlpha (0.35f)));
        g.strokePath (pw, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
        g.drawLine (ic.x, ic.y - ir - 0.5f, ic.x, ic.y + 0.5f, 1.6f);

        // the values, each one editable (double-click): a faint highlight under the mouse
        g.setFont (monoFont (12.0f));
        const auto textCol = on ? sk.lcdText : sk.lcdText.withAlpha (0.5f);
        for (int f = 0; f < numFields; ++f)
        {
            const auto r = labelField (i, f);
            if (i == editNode && f == editField) continue; // the text field is on top
            if (r.expanded (2.0f, 1.0f).contains (hoverPos))
            {
                g.setColour (sk.lcdText.withAlpha (0.14f));
                g.fillRoundedRectangle (r.expanded (2.0f, -2.0f), 2.0f);
            }
            g.setColour (textCol);
            g.drawText (fieldText (i, f), r, Justification::centred, false);
        }
        g.setColour (textCol.withAlpha (textCol.getFloatAlpha() * 0.7f));
        const float cw = monoFont (12.0f).getStringWidthFloat ("Q"); // monospaced: "  Q <q>"
        g.drawText ("Q", labelField (i, qField).withX (labelField (i, qField).getX() - 2.0f * cw).withWidth (cw), Justification::centred, false);
    }

    g.setColour (sk.screenDim);
    g.setFont (panelFont (11.0f, false));
   #if JUCE_MAC
    const String selectKey = "Cmd";
   #else
    const String selectKey = "Ctrl";
   #endif
    const auto help = plot.reduced (8.0f, 6.0f);
    g.drawText ("drag: frequency, up / down: gain (Shift = fine, Alt = one axis)   wheel: Q   double-click: add / remove node   double-click a value: type it",
                help, Justification::topLeft);
    g.drawText (selectKey + "-click or drag a box: select several   Alt-click or power icon: bypass   right-click: menu   band: threshold (drag)",
                help.withTrimmedTop (15.0f), Justification::topLeft);

    // nothing placed yet: the plugin passes audio through untouched
    bool any = false;
    for (int i = 0; i < pid::numNodes; ++i) any = any || placed (i);
    if (! any)
    {
        g.setColour (sk.screenDim);
        g.setFont (panelFont (15.0f, false));
        g.drawText ("Double-click to add a node. Only the region of each node is processed.",
                    plot.withTrimmedBottom (plot.getHeight() * 0.55f), Justification::centredBottom);
    }
}

void Display::paintSpectral (Graphics& g)
{
    // live per-frequency gain of the spectral engine (only ever non-zero inside nodes)
    const auto& sk = skinOf (*this);
    const float cy = yForGain (0.0f);
    constexpr int np = tr::SpectralEngine::displayPoints;
    Path p;
    p.startNewSubPath (xForFreq (tr::SpectralEngine::displayFreq (0)), cy);
    for (int i = 0; i < np; ++i)
        p.lineTo (xForFreq (tr::SpectralEngine::displayFreq (i)), yForGain (jlimit (-gainRange, gainRange, specGainDisp[(size_t) i])));
    p.lineTo (plot.getRight(), cy);
    p.closeSubPath();

    // colour the fill by sign: clip to the halves
    {
        Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (Rectangle<float>::leftTopRightBottom (plot.getX(), cy, plot.getRight(), plot.getBottom()).toNearestInt());
        g.setColour (sk.cut.withAlpha (0.8f));
        g.fillPath (p);
    }
    {
        Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), plot.getRight(), cy).toNearestInt());
        g.setColour (sk.boost.withAlpha (0.8f));
        g.fillPath (p);
    }
}

//==============================================================================
Range<float> Display::nodeSpan (int i) const
{
    const float f0 = pv (nid (i, "freq")), q = jmax (0.05f, pv (nid (i, "q")));
    const float bwOct = 2.0f / std::log (2.0f) * std::asinh (1.0f / (2.0f * q)); // nodeWeight's half-height width
    const float lo = xForFreq (f0 * std::pow (2.0f, -0.5f * bwOct)), hi = xForFreq (f0 * std::pow (2.0f, 0.5f * bwOct));
    return { lo, jmax (lo + 24.0f, hi) };
}

float Display::barY (int i, float thrDb) const
{
    return jlimit (plot.getY() + 2.0f, plot.getBottom() - 2.0f, yForSpec (bodyDisp[(size_t) i] + thrDb));
}

Display::Band Display::thresholdBand (int i) const
{
    Band b;
    b.f0 = pv (nid (i, "freq"));
    b.q = jmax (0.05f, pv (nid (i, "q")));
    // the band reaches as far as the node's bell is visible (weight >= 5 %), and fades with it
    const float bwOct = 2.0f / std::log (2.0f) * std::asinh (1.0f / (2.0f * b.q));
    const float reach = 2.45f * bwOct / 2.3548f; // octaves to weight 0.05
    b.x0 = xForFreq (b.f0 * std::pow (2.0f, -reach));
    b.x1 = jmax (b.x0 + 8.0f, xForFreq (b.f0 * std::pow (2.0f, reach)));
    b.thr = pv (thrId (i));
    b.yThr = barY (i, b.thr);
    const float yBody = barY (i, 0.0f);
    b.top = jmin (b.yThr, yBody);
    b.bottom = jmax (b.yThr, yBody);
    if (b.bottom - b.top < 3.0f) { b.top -= 1.5f; b.bottom += 1.5f; }
    return b;
}

int Display::hitThreshold (Point<float> p) const
{
    // the selected node first, so overlapping bands stay reachable
    for (int k = -1; k < pid::numNodes; ++k)
    {
        const int i = k < 0 ? selectedNode : k;
        if (i < 0 || ! placed (i)) continue;
        const auto b = thresholdBand (i);
        if (p.x < b.x0 || p.x > b.x1) continue;
        // grab anywhere on the band where it is clearly visible, or near its edge line
        if (tr::nodeWeight (freqForX (p.x), b.f0, b.q) < 0.25f) continue;
        if (p.y >= b.top - 6.0f && p.y <= b.bottom + 6.0f)
            return i;
    }
    return -1;
}

void Display::paintThresholds (Graphics& g)
{
    const auto& sk = skinOf (*this);
    for (int k = 0; k <= pid::numNodes; ++k)
    {
        // the selected node's band last, on top of the other bands (all are behind the Q shapes)
        const int i = k < pid::numNodes ? (k == selectedNode ? -1 : k) : selectedNode;
        if (i < 0 || ! placed (i)) continue;
        const bool sel = i == selectedNode, on = active (i);
        const bool hot = i == hoverThr || (drag == Drag::threshold && dragIndex == i);
        const auto b = thresholdBand (i);
        const auto accent = pv (nid (i, "gain")) > 0.0f ? sk.boost : sk.cut;
        const auto c = on ? accent : sk.screenDim;
        const float fill = ! on ? 0.10f : (hot ? 0.42f : (sel ? 0.32f : 0.20f));
        const float edge = ! on ? 0.40f : (hot ? 1.0f : (sel ? 0.9f : 0.65f));
        const float edgeH = hot ? 2.5f : 1.8f;

        // translucent band between the region's body level and the threshold, fading sideways with
        // the node's bell and downwards from the threshold edge (the part you drag) to the body
        const float h = b.bottom - b.top;
        const bool hangsDown = b.yThr <= b.top + 0.5f; // threshold above the body
        // one horizontal gradient per strip that follows the bell (stops every ~12 px): a handful of
        // fills per node instead of hundreds of slices
        auto bell = [&] (float alpha)
        {
            ColourGradient cg (c.withAlpha (0.0f), b.x0, 0.0f, c.withAlpha (0.0f), b.x1, 0.0f, false);
            const int stops = jlimit (4, 64, (int) ((b.x1 - b.x0) / 12.0f));
            for (int k = 1; k < stops; ++k)
            {
                const float x = b.x0 + (b.x1 - b.x0) * (float) k / (float) stops;
                cg.addColour ((double) k / (double) stops, c.withAlpha (alpha * tr::nodeWeight (freqForX (x), b.f0, b.q)));
            }
            return cg;
        };
        for (int part = 0; part < 4; ++part) // four steps, densest at the threshold edge
        {
            const int fromEdge = hangsDown ? part : 3 - part;
            g.setGradientFill (bell (fill * (1.0f - 0.2f * (float) fromEdge)));
            g.fillRect (Rectangle<float> (b.x0, b.top + h * (float) part / 4.0f, b.x1 - b.x0, h / 4.0f));
        }
        g.setGradientFill (bell (edge));
        g.fillRect (Rectangle<float> (b.x0, b.yThr - edgeH * 0.5f, b.x1 - b.x0, edgeH));

        // where Adapt has moved the threshold (from the engine's detection history)
        float rv, effThr, gv;
        proc.scope (i).read (0, rv, effThr, gv);
        if (on && std::abs (effThr - b.thr) > 0.05f)
        {
            const float ya = barY (i, effThr);
            const float dashes[] = { 4.0f, 3.0f };
            const auto span = nodeSpan (i);
            g.setColour (c.withAlpha (0.7f));
            g.drawDashedLine (Line<float> (span.getStart(), ya, span.getEnd(), ya), dashes, 2, 1.3f);
        }

        if (sel || hot) // the selected node's threshold, or a band while hovered or dragged
        {
            const bool linked = pv (nid (i, "link")) > 0.5f;
            const String t = "THR " + fmt::db (b.thr) + (linked ? " (GLOBAL)" : "");
            // at the right end of the band's core, away from the node's own label above its handle
            const auto span = nodeSpan (i);
            const float w = linked ? 136.0f : 88.0f;
            auto box = Rectangle<float> (w, 16.0f).withPosition (span.getEnd() - w, b.yThr - 19.0f).constrainedWithin (plot);
            if (labelShown (i) && box.intersects (labelBox (i)))
                box = box.withY (b.yThr + 4.0f).constrainedWithin (plot); // below the edge if the node's label is in the way
            g.setColour (sk.lcd.withAlpha (0.85f));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (sk.lcdText);
            g.setFont (monoFont (11.0f));
            g.drawText (t, box, Justification::centred);
        }
    }
}

int Display::hitNode (Point<float> p) const
{
    const float cy = yForGain (0.0f);
    int best = -1;
    float bestD = 14.0f;
    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (! placed (i)) continue;
        const float d = p.getDistanceFrom (handlePos (i));
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

void Display::toggleActive (int i)
{
    const bool on = active (i);
    UndoHistory::Group group (proc.undo, String (on ? "Bypass" : "Activate") + " Node " + String (i + 1));
    setParam (nid (i, "active"), on ? 0.0f : 1.0f);
}

std::vector<int> Display::menuNodes (int clicked) const
{
    // on a selected node of a multi-selection, the menu acts on all selected nodes
    std::vector<int> nodes;
    if (isSelected (clicked) && selectionSize() > 1)
    {
        for (int k = 0; k < pid::numNodes; ++k)
            if (placed (k) && isSelected (k)) nodes.push_back (k);
    }
    else
        nodes.push_back (clicked);
    return nodes;
}

static String menuWhat (const std::vector<int>& nodes, int clicked)
{
    return nodes.size() > 1 ? String ((int) nodes.size()) + " nodes" : "Node " + String (clicked + 1);
}

void Display::applyMenu (int i, int item)
{
    const auto nodes = menuNodes (i);
    const auto what = menuWhat (nodes, i);
    if (item == menuActive)
    {
        const bool on = active (i); // all take the opposite of the clicked node's state
        UndoHistory::Group group (proc.undo, String (on ? "Bypass " : "Activate ") + what);
        for (int k : nodes) setParam (nid (k, "active"), on ? 0.0f : 1.0f);
    }
    else if (item == menuGainZero)
    {
        UndoHistory::Group group (proc.undo, "Gain to 0 dB: " + what);
        for (int k : nodes) setParam (nid (k, "gain"), 0.0f);
    }
    else if (item == menuRemove)
    {
        UndoHistory::Group group (proc.undo, "Remove " + what);
        for (int k : nodes) setParam (nid (k, "on"), 0.0f);
        // the main node stays on a node that is still there
        int keep = i;
        for (int k = 0; k < pid::numNodes; ++k)
            if (placed (k)) { keep = k; break; }
        selectOnly (keep);
        if (onSelectNode) onSelectNode (keep);
    }
    repaint();
}

void Display::showNodeMenu (int i)
{
    const auto nodes = menuNodes (i);
    const bool many = nodes.size() > 1;
    const String what = menuWhat (nodes, i);
    bool anyGain = false;
    for (int k : nodes) anyGain = anyGain || std::abs (pv (nid (k, "gain"))) > 0.0f;

    PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    m.addSectionHeader (what.toUpperCase());
    m.addItem (menuActive, "Active", true, active (i));
    m.addSeparator();
    m.addItem (menuGainZero, "Gain to 0 dB", anyGain);
    m.addSeparator();
    m.addItem (menuRemove, many ? "Remove " + what : "Remove");
    m.showMenuAsync (PopupMenu::Options().withMousePosition(), [safe = SafePointer<Display> (this), i] (int r)
    {
        if (safe != nullptr && r != 0) safe->applyMenu (i, r);
    });
}

void Display::mouseMove (const MouseEvent& e)
{
    const int wasNode = hoverNode, wasThr = hoverThr, wasLabel = labelNode;
    const auto repaintIfChanged = [&] { if (hoverNode != wasNode || hoverThr != wasThr || labelNode != wasLabel) repaint(); };
    const int engine = (int) pv (pid::engine);
    const bool hasNodes = true;
    juce::ignoreUnused (engine);
    hoverPos = e.position;
    hoverNode = hasNodes ? hitNode (e.position) : -1;
    // keep a node's label open while the mouse moves from the node onto it (to reach the power icon)
    if (hoverNode >= 0) labelNode = hoverNode;
    else if (! (labelNode >= 0 && placed (labelNode) && labelBox (labelNode).expanded (4.0f).contains (e.position))) labelNode = -1;
    hoverThr = hoverNode < 0 ? hitThreshold (e.position) : -1;
    bool overPower = false;
    if (hasNodes)
        for (int i = 0; i < pid::numNodes; ++i)
            overPower = overPower || (labelShown (i) && powerRect (i).contains (e.position));
    setMouseCursor (overPower ? MouseCursor::PointingHandCursor
                    : hoverNode >= 0 ? MouseCursor::DraggingHandCursor
                    : hoverThr >= 0  ? MouseCursor::UpDownResizeCursor
                                     : MouseCursor::NormalCursor);
    repaintIfChanged(); // hover feedback at once, not at the next timer tick
    if (labelShown (labelNode) || labelShown (selectedNode)) repaint(); // field highlights follow the mouse
}

void Display::mouseExit (const MouseEvent&) { hoverNode = hoverThr = labelNode = -1; hoverPos = {}; }

void Display::mouseDown (const MouseEvent& e)
{
    const int engine = (int) pv (pid::engine);
    drag = Drag::none;
    dragIndex = -1;

    juce::ignoreUnused (engine);
    {
        // the power icon on a node's label
        for (int i : { selectedNode, labelNode, hoverNode })
            if (labelShown (i) && powerRect (i).contains (e.position))
            {
                toggleActive (i);
                return;
            }

        const int n = hitNode (e.position);
        if (n >= 0)
        {
            if (e.mods.isPopupMenu()) { showNodeMenu (n); return; }
            if (e.mods.isCommandDown())
            {
                // toggle this node in the selection (the main node moves to another selected one if needed)
                if (isSelected (n) && selectionSize() > 1)
                {
                    selMask &= ~(1u << n);
                    if (n == selectedNode)
                        for (int k = 0; k < pid::numNodes; ++k)
                            if (k != n && placed (k) && isSelected (k)) { selMask |= 1u << selectedNode; selMask &= ~(1u << n); selectedNode = k; break; }
                }
                else
                {
                    selMask |= 1u << selectedNode;
                    selMask |= 1u << n;
                    selectedNode = n;
                }
                selMask &= ~(1u << selectedNode);
                lastSelected = selectedNode;
                if (onSelectNode) onSelectNode (selectedNode);
                repaint();
                return;
            }
            if (! isSelected (n)) selectOnly (n); // clicking an unselected node: just that one
            selMask |= (selectedNode != n ? 1u << selectedNode : 0u);
            selectedNode = lastSelected = n;
            selMask &= ~(1u << n);
            if (onSelectNode) onSelectNode (n);
            if (e.mods.isAltDown()) { toggleActive (n); return; }
            drag = Drag::node;
            dragIndex = n;
            dragParam = nid (n, "freq");
            // frequency and gain move together: one undo step
            dragGroup = std::make_unique<UndoHistory::Group> (proc.undo, "Move Node " + String (n + 1));
            if (auto* gp = param (nid (n, "gain"))) gp->beginChangeGesture();
            // the rest of the selection moves along: remember where every selected node starts
            for (int k = 0; k < pid::numNodes; ++k)
            {
                groupFreq[(size_t) k] = pv (nid (k, "freq"));
                groupGain[(size_t) k] = pv (nid (k, "gain"));
                if (k != n && placed (k) && isSelected (k))
                    for (const char* pn : { "freq", "gain" })
                        if (auto* q = param (nid (k, pn))) q->beginChangeGesture();
            }
            grabOffset = e.position - handlePos (n);
            dragOrigin = e.position;
            originFreq = pv (nid (n, "freq"));
            originGain = pv (nid (n, "gain"));
            lastFine = e.mods.isShiftDown();
            dragStartGain = originGain;
            dragStartGainY = e.position.y;
        }
        else if (const int t = hitThreshold (e.position); t >= 0)
        {
            selectedNode = t;
            if (onSelectNode) onSelectNode (t);
            drag = Drag::threshold;
            dragIndex = t;
            dragParam = thrId (t);
            dragStartDb = pv (dragParam);
            dragStartY = e.position.y;
        }
        else
        {
            // empty space: a selection rectangle (Cmd/Ctrl adds to the selection); a plain click leaves one node selected
            lassoBase = e.mods.isCommandDown() ? (selMask | (1u << selectedNode)) : 0u;
            if (! e.mods.isCommandDown()) selectOnly (selectedNode);
            lassoStart = e.position;
            lassoRect = {};
            drag = Drag::lasso;
            repaint();
            return;
        }
    }

    if (drag == Drag::node || drag == Drag::threshold)
        if (auto* p = param (dragParam))
        {
            p->beginChangeGesture();
            dragStartNorm = p->getValue();
            dragStartX = e.position.x;
        }
}

void Display::mouseDrag (const MouseEvent& e)
{
    if (drag == Drag::none) return;
    if (drag == Drag::lasso)
    {
        lassoRect = Rectangle<float> (lassoStart, e.position);
        unsigned inside = 0;
        int first = -1;
        for (int k = 0; k < pid::numNodes; ++k)
            if (placed (k) && lassoRect.contains (handlePos (k))) { inside |= 1u << k; if (first < 0) first = k; }
        const unsigned all = lassoBase | inside;
        if (all != 0)
        {
            const int main = ((all >> selectedNode) & 1u) ? selectedNode : first;
            selectedNode = lastSelected = main;
            selMask = all & ~(1u << main);
            if (onSelectNode) onSelectNode (main);
        }
        repaint();
        return;
    }
    auto* p = param (dragParam);
    if (p == nullptr) return;

    if (drag == Drag::threshold)
    {
        // on the spectrum's dB scale; 0.1 dB grid (the parameter's own step), Shift = fine
        const float perPixel = (specTop - specBottom) / plot.getHeight() * (e.mods.isShiftDown() ? 0.1f : 1.0f);
        const float db = jlimit (-24.0f, 24.0f, dragStartDb + (dragStartY - e.position.y) * perPixel);
        p->setValueNotifyingHost (p->convertTo0to1 (p->getNormalisableRange().snapToLegalValue (db)));
        if (e.mods.isShiftDown()) { dragStartDb = pv (dragParam); dragStartY = e.position.y; }
        repaint();
        return;
    }

    auto* gp = param (nid (dragIndex, "gain"));
    const bool fine = e.mods.isShiftDown();
    if (fine != lastFine)
    {
        // Shift pressed or released mid-drag: carry on from where the node is, without a jump
        grabOffset = e.position - handlePos (dragIndex);
        dragStartNorm = p->getValue();
        dragStartX = e.position.x;
        dragStartGain = pv (nid (dragIndex, "gain"));
        dragStartGainY = e.position.y;
        lastFine = fine;
    }

    float f, gdb;
    if (fine)
    {
        // 1/10 of the normal travel, relative to the last position
        f = p->convertFrom0to1 (dragStartNorm) * std::pow (fMax / fMin, (e.position.x - dragStartX) / plot.getWidth() * 0.1f);
        gdb = dragStartGain + (gainForY (e.position.y) - gainForY (dragStartGainY)) * 0.1f;
    }
    else
    {
        // the point that was grabbed follows the mouse (no jump to the node's centre)
        const auto target = e.position - grabOffset;
        f = freqForX (target.x);
        gdb = gainForY (target.y);
    }

    // Alt held while dragging: one axis only (the one moved most since the click)
    if (e.mods.isAltDown())
    {
        const auto moved = e.position - dragOrigin;
        if (std::abs (moved.x) >= std::abs (moved.y)) gdb = originGain;
        else f = originFreq;
    }

    gdb = jlimit (-gainRange, gainRange, gdb);
    if (std::abs (gdb) < 0.4f) gdb = 0.0f; // clicks into 0 dB
    f = jlimit (fMin, fMax, f);
    {
        // a selection moves as one shape: when one of its nodes reaches an edge, the whole group stops
        float loF = fMax, hiF = fMin, loG = gainRange, hiG = -gainRange;
        for (int k = 0; k < pid::numNodes; ++k)
            if (k == dragIndex || (placed (k) && isSelected (k)))
            {
                loF = jmin (loF, groupFreq[(size_t) k]); hiF = jmax (hiF, groupFreq[(size_t) k]);
                loG = jmin (loG, groupGain[(size_t) k]); hiG = jmax (hiG, groupGain[(size_t) k]);
            }
        const float base = jmax (1.0f, groupFreq[(size_t) dragIndex]);
        const float ratio = jlimit (fMin / jmax (1.0f, loF), fMax / jmax (1.0f, hiF), f / base);
        f = base * ratio;
        gdb = groupGain[(size_t) dragIndex] + jlimit (-gainRange - loG, gainRange - hiG, gdb - groupGain[(size_t) dragIndex]);
    }
    p->setValueNotifyingHost (p->convertTo0to1 (jlimit (fMin, fMax, f)));
    if (gp != nullptr) gp->setValueNotifyingHost (gp->convertTo0to1 (jlimit (-gainRange, gainRange, gdb)));

    // the rest of the selection: the same interval and the same dB change as the main node
    const float ratio = pv (nid (dragIndex, "freq")) / jmax (1.0f, groupFreq[(size_t) dragIndex]);
    const float dGain = pv (nid (dragIndex, "gain")) - groupGain[(size_t) dragIndex];
    for (int k = 0; k < pid::numNodes; ++k)
    {
        if (k == dragIndex || ! placed (k) || ! isSelected (k)) continue;
        if (auto* q = param (nid (k, "freq"))) q->setValueNotifyingHost (q->convertTo0to1 (jlimit (fMin, fMax, groupFreq[(size_t) k] * ratio)));
        if (auto* q = param (nid (k, "gain"))) q->setValueNotifyingHost (q->convertTo0to1 (jlimit (-gainRange, gainRange, groupGain[(size_t) k] + dGain)));
    }
    if (fine)
    {
        dragStartNorm = p->getValue(); dragStartX = e.position.x;
        dragStartGain = pv (nid (dragIndex, "gain")); dragStartGainY = e.position.y;
    }
    repaint(); // follow the mouse at once, not at the next timer tick
}

void Display::mouseUp (const MouseEvent&)
{
    if (drag == Drag::node || drag == Drag::threshold)
        if (auto* p = param (dragParam))
            p->endChangeGesture();
    if (drag == Drag::node)
    {
        if (auto* gp = param (nid (dragIndex, "gain")))
            gp->endChangeGesture();
        for (int k = 0; k < pid::numNodes; ++k)
            if (k != dragIndex && placed (k) && isSelected (k))
                for (const char* pn : { "freq", "gain" })
                    if (auto* q = param (nid (k, pn))) q->endChangeGesture();
    }
    lassoRect = {};
    dragGroup.reset();
    drag = Drag::none;
    repaint();
}

void Display::mouseDoubleClick (const MouseEvent& e)
{
    // a value on a node's label: type into it
    for (int i : { selectedNode, labelNode, hoverNode })
        if (labelShown (i))
            for (int f = 0; f < numFields; ++f)
                if (labelField (i, f).expanded (3.0f, 1.0f).contains (e.position))
                {
                    selectedNode = i;
                    if (onSelectNode) onSelectNode (i);
                    startEdit (i, f);
                    return;
                }

    const int engine = (int) pv (pid::engine);
    if (engine != pid::nodes && engine != pid::spectral) return;
    const int n = hitNode (e.position);
    if (n < 0)
        if (const int t = hitThreshold (e.position); t >= 0 && std::abs (e.position.y - thresholdBand (t).yThr) < 6.0f)
        {
            if (auto* p = param (thrId (t)))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (p->getDefaultValue());
                p->endChangeGesture();
            }
            return;
        }
    if (n >= 0)
    {
        UndoHistory::Group group (proc.undo, "Remove Node " + String (n + 1));
        setParam (nid (n, "on"), 0.0f);
        return;
    }
    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (! placed (i))
        {
            UndoHistory::Group group (proc.undo, "Add Node " + String (i + 1));
            setParam (nid (i, "freq"), freqForX (e.position.x));
            setParam (nid (i, "active"), 1.0f);
            setParam (nid (i, "on"), 1.0f);
            selectedNode = i;
            if (onSelectNode) onSelectNode (i);
            return;
        }
    }
}

void Display::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    const int engine = (int) pv (pid::engine);
    if (engine != pid::nodes && engine != pid::spectral) return;
    int n = hitNode (e.position);
    if (n < 0) n = selectedNode;
    if (n < 0 || ! placed (n)) return;
    const float factor = std::pow (2.0f, w.deltaY * (e.mods.isShiftDown() ? 0.5f : 2.0f));
    const bool all = isSelected (n) && selectionSize() > 1;
    // several nodes: one undo step per wheel move; a single node: quick wheel moves merge into one step
    std::unique_ptr<UndoHistory::Group> group;
    if (all) group = std::make_unique<UndoHistory::Group> (proc.undo, "Q of " + String (selectionSize()) + " nodes");
    for (int k = 0; k < pid::numNodes; ++k)
    {
        if (! placed (k) || (all ? ! isSelected (k) : k != n)) continue;
        if (auto* p = param (nid (k, "q")))
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->convertTo0to1 (jlimit (0.2f, 18.0f, pv (nid (k, "q")) * factor)));
            p->endChangeGesture();
        }
    }
    repaint();
}
