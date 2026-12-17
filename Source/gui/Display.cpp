#include "Display.h"

using namespace juce;
using namespace ui;

namespace
{
constexpr float fMin = 20.0f, fMax = 20000.0f;
constexpr float gainRange = 24.0f;        // overlay: ±24 dB
constexpr float specTop = 6.0f, specBottom = -90.0f;
} // namespace

Display::Display (TranscendProcessor& p) : proc (p)
{
    fftData.assign ((size_t) fftSize * 2, 0.0f);
    setOpaque (true);
    startTimerHz (40);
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
            d = db > d ? d + (db - d) * 0.6f : jmax (db, d - 1.6f);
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
        d = std::abs (v) > std::abs (d) ? v : d + (v - d) * 0.18f;
    };
    for (int i = 0; i < pid::numNodes; ++i) follow (nodeGainDisp[(size_t) i], proc.nodeMeter[(size_t) i].load());
    for (int i = 0; i < pid::maxBands; ++i) follow (bandGainDisp[(size_t) i], proc.bandMeter[(size_t) i].load());
    for (int i = 0; i < tr::SpectralEngine::displayPoints; ++i)
        follow (specGainDisp[(size_t) i], proc.spectral.display[(size_t) i].load());

    repaint();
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
        case pid::spectral: paintSpectral (g); paintNodes (g, true); break;
        case pid::multiband: paintBands (g); break;
        default: paintNodes (g, false); break;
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
    return i >= 0 && placed (i) && (i == selectedNode || i == hoverNode || (drag == Drag::node && dragIndex == i));
}

Rectangle<float> Display::labelBox (int i) const
{
    const auto c = Point<float> (xForFreq (pv (nid (i, "freq"))), yForGain (0.0f));
    return Rectangle<float> (146.0f, 20.0f).withCentre (c.translated (0, -28.0f)).constrainedWithin (plot);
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
        const bool boost = (int) pv (nid (i, "mode")) == (int) tr::Mode::Boost;
        const float amount = boost ? pv (nid (i, "boost")) : -pv (nid (i, "cut"));
        if (std::abs (amount) <= 0.0f) continue;
        Path p;
        p.startNewSubPath (plot.getX(), cy);
        for (int x = 0; x <= (int) plot.getWidth(); x += 2)
            p.lineTo (plot.getX() + (float) x, yForGain (tr::bellDisplayDb (freqForX (plot.getX() + (float) x), f0, q, amount)));
        p.lineTo (plot.getRight(), cy);
        p.closeSubPath();
        const auto c = boost ? sk.boost : sk.cut;
        g.setColour (c.withAlpha (i == selectedNode ? 0.22f : 0.10f));
        g.fillPath (p);
        if (spectral) // outline, so overlapping regions stay readable above the live fill
        {
            g.setColour (c.withAlpha (i == selectedNode ? 0.8f : 0.4f));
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
        const auto c = Point<float> (xForFreq (f0), cy);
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
        if (on)
        {
            g.setColour (sel ? sk.cut : (i == hoverNode ? sk.screenText : sk.screenDim));
            g.drawEllipse (circle, sel ? 2.5f : 1.5f);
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

        const String t = fmt::hz (pv (nid (i, "freq"))) + "  Q " + String (pv (nid (i, "q")), 2);
        g.setColour (on ? sk.lcdText : sk.lcdText.withAlpha (0.5f));
        g.setFont (monoFont (12.0f));
        g.drawText (t, box.withTrimmedRight (4.0f), Justification::centred);
    }

    g.setColour (sk.screenDim);
    g.setFont (panelFont (11.0f, false));
    g.drawText (spectral ? "drag: frequency   wheel: Q   double-click: add / remove node   Alt-click or power icon: bypass   right-click: menu"
                         : "drag: frequency (Shift = fine)   wheel: Q   double-click: add / remove node   Alt-click or power icon: bypass   right-click: menu",
                plot.reduced (8.0f, 6.0f).withTrimmedTop (spectral ? 30.0f : 0.0f), Justification::topLeft);
}

void Display::paintBands (Graphics& g)
{
    const auto& sk = skinOf (*this);
    const int nb = (int) pv (pid::numBands);
    const float cy = yForGain (0.0f);
    float edges[pid::maxBands + 1];
    edges[0] = plot.getX();
    for (int i = 0; i < nb - 1; ++i) edges[i + 1] = xForFreq (pv (pid::xover (i)));
    edges[nb] = plot.getRight();

    for (int b = 0; b < nb; ++b)
    {
        auto r = Rectangle<float> (edges[b], plot.getY(), edges[b + 1] - edges[b], plot.getHeight());
        if (b == selectedBand)
        {
            g.setColour (sk.screenText.withAlpha (0.05f));
            g.fillRect (r);
        }
        const int mode = (int) pv (pid::band (b, "mode"));
        const float cut = pv (pid::band (b, "cut")), boost = pv (pid::band (b, "boost"));
        // available range, ghosted
        if (mode != (int) tr::Mode::Boost && cut > 0)
        {
            g.setColour (sk.cut.withAlpha (b == selectedBand ? 0.16f : 0.08f));
            g.fillRect (Rectangle<float>::leftTopRightBottom (r.getX() + 3, cy, r.getRight() - 3, yForGain (-cut)));
        }
        if (mode != (int) tr::Mode::Cut && boost > 0)
        {
            g.setColour (sk.boost.withAlpha (b == selectedBand ? 0.16f : 0.08f));
            g.fillRect (Rectangle<float>::leftTopRightBottom (r.getX() + 3, yForGain (boost), r.getRight() - 3, cy));
        }
        // live gain
        const float gdb = bandGainDisp[(size_t) b];
        if (std::abs (gdb) > 0.02f)
        {
            const float y = yForGain (jlimit (-gainRange, gainRange, gdb));
            g.setColour (gainColour (sk, gdb).withAlpha (0.85f));
            g.fillRect (Rectangle<float>::leftTopRightBottom (r.getX() + 6, jmin (y, cy), r.getRight() - 6, jmax (y, cy)));
        }
        g.setColour (b == selectedBand ? sk.cut : sk.screenDim);
        g.setFont (panelFont (12.0f));
        g.drawText ("BAND " + String (b + 1), r.withHeight (20.0f).translated (0, 4.0f), Justification::centred);
        g.setFont (monoFont (12.0f));
        g.setColour (sk.lcdText.withAlpha (0.9f));
        g.drawText (fmt::db (gdb), r.withTrimmedTop (r.getHeight() - 22.0f), Justification::centred);
    }

    for (int i = 0; i < nb - 1; ++i)
    {
        const bool hot = i == hoverCrossover || (drag == Drag::crossover && dragIndex == i);
        g.setColour (hot ? sk.cut : sk.screenText.withAlpha (0.7f));
        g.drawLine (edges[i + 1], plot.getY(), edges[i + 1], plot.getBottom(), hot ? 2.5f : 1.5f);
        auto box = Rectangle<float> (86.0f, 18.0f).withCentre ({ edges[i + 1], plot.getY() + 34.0f }).constrainedWithin (plot);
        g.setColour (sk.lcd.withAlpha (0.9f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (hot ? sk.lcdText : sk.screenText);
        g.setFont (monoFont (12.0f));
        g.drawText (fmt::hz (pv (pid::xover (i))), box, Justification::centred);
    }
}

void Display::paintSpectral (Graphics& g)
{
    const auto& sk = skinOf (*this);
    const float lo = pv (pid::specLow), hi = pv (pid::specHigh);
    const float xl = xForFreq (lo), xh = xForFreq (hi);
    const bool rangeOn = pv (pid::specOn) > 0.5f;
    if (rangeOn)
    {
        g.setColour (Colours::black.withAlpha (sk.screen.getPerceivedBrightness() > 0.5f ? 0.12f : 0.55f));
        g.fillRect (Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), xl, plot.getBottom()));
        g.fillRect (Rectangle<float>::leftTopRightBottom (xh, plot.getY(), plot.getRight(), plot.getBottom()));
    }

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

    for (int e = 0; e < 2; ++e)
    {
        const float x = e == 0 ? xl : xh;
        const bool hot = hoverEdge == e || (drag == Drag::specEdge && dragIndex == e);
        const bool sel = selectedNode < 0;
        g.setColour (hot || sel ? sk.cut.withAlpha (rangeOn ? 1.0f : 0.5f) : sk.screenText.withAlpha (rangeOn ? 0.8f : 0.3f));
        if (rangeOn)
            g.drawLine (x, plot.getY(), x, plot.getBottom(), hot ? 2.5f : 1.5f);
        else
        {
            const float dashes[] = { 4.0f, 4.0f };
            g.drawDashedLine (Line<float> (x, plot.getY(), x, plot.getBottom()), dashes, 2, 1.5f);
        }
        auto box = Rectangle<float> (rangeOn ? 86.0f : 120.0f, 18.0f).withCentre ({ x, plot.getY() + 14.0f }).constrainedWithin (plot);
        g.setColour (sk.lcd.withAlpha (0.9f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour ((hot ? sk.lcdText : sk.screenText).withAlpha (rangeOn ? 1.0f : 0.5f));
        g.setFont (monoFont (12.0f));
        g.drawText (fmt::hz (e == 0 ? lo : hi) + (rangeOn ? "" : " OFF"), box, Justification::centred);
    }
}

//==============================================================================
int Display::hitNode (Point<float> p) const
{
    const float cy = yForGain (0.0f);
    int best = -1;
    float bestD = 14.0f;
    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (! placed (i)) continue;
        const float d = p.getDistanceFrom ({ xForFreq (pv (nid (i, "freq"))), cy });
        if (d < bestD) { bestD = d; best = i; }
    }
    return best;
}

int Display::hitCrossover (Point<float> p) const
{
    const int nb = (int) pv (pid::numBands);
    for (int i = 0; i < nb - 1; ++i)
        if (std::abs (p.x - xForFreq (pv (pid::xover (i)))) < 6.0f) return i;
    return -1;
}

int Display::hitSpecEdge (Point<float> p) const
{
    if (std::abs (p.x - xForFreq (pv (pid::specLow))) < 6.0f) return 0;
    if (std::abs (p.x - xForFreq (pv (pid::specHigh))) < 6.0f) return 1;
    return -1;
}

int Display::bandAt (float x) const
{
    const int nb = (int) pv (pid::numBands);
    for (int i = 0; i < nb - 1; ++i)
        if (x < xForFreq (pv (pid::xover (i)))) return i;
    return nb - 1;
}

void Display::toggleActive (int i)
{
    const bool on = active (i);
    UndoHistory::Group group (proc.undo, String (on ? "Bypass" : "Activate") + " Node " + String (i + 1));
    setParam (nid (i, "active"), on ? 0.0f : 1.0f);
}

void Display::showNodeMenu (int i)
{
    const bool boost = (int) pv (nid (i, "mode")) == (int) tr::Mode::Boost;
    PopupMenu m;
    m.setLookAndFeel (&getLookAndFeel());
    m.addSectionHeader ("NODE " + String (i + 1));
    m.addItem (1, "Active", true, active (i));
    m.addSeparator();
    m.addItem (2, "Cut", true, ! boost);
    m.addItem (3, "Boost", true, boost);
    m.addSeparator();
    m.addItem (4, "Remove");
    m.showMenuAsync (PopupMenu::Options().withMousePosition(), [safe = SafePointer<Display> (this), i] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& d = *safe;
        if (r == 1) d.toggleActive (i);
        else if (r == 2 || r == 3) d.setParam (d.nid (i, "mode"), r == 3 ? 1.0f : 0.0f);
        else if (r == 4)
        {
            UndoHistory::Group group (d.proc.undo, "Remove Node " + String (i + 1));
            d.setParam (d.nid (i, "on"), 0.0f);
        }
        d.repaint();
    });
}

void Display::mouseMove (const MouseEvent& e)
{
    const int engine = (int) pv (pid::engine);
    const bool hasNodes = engine != pid::multiband;
    hoverPos = e.position;
    hoverNode = hasNodes ? hitNode (e.position) : -1;
    hoverCrossover = engine == pid::multiband ? hitCrossover (e.position) : -1;
    hoverEdge = engine == pid::spectral && hoverNode < 0 ? hitSpecEdge (e.position) : -1;
    bool overPower = false;
    if (hasNodes)
        for (int i = 0; i < pid::numNodes; ++i)
            overPower = overPower || (labelShown (i) && powerRect (i).contains (e.position));
    setMouseCursor (overPower ? MouseCursor::PointingHandCursor
                    : hoverNode >= 0 ? MouseCursor::DraggingHandCursor
                    : (hoverCrossover >= 0 || hoverEdge >= 0) ? MouseCursor::LeftRightResizeCursor
                                                              : MouseCursor::NormalCursor);
}

void Display::mouseExit (const MouseEvent&) { hoverNode = hoverCrossover = hoverEdge = -1; hoverPos = {}; }

void Display::mouseDown (const MouseEvent& e)
{
    const int engine = (int) pv (pid::engine);
    drag = Drag::none;
    dragIndex = -1;

    if (engine == pid::nodes || engine == pid::spectral)
    {
        // the power icon on a node's label
        for (int i : { selectedNode, hoverNode })
            if (labelShown (i) && powerRect (i).contains (e.position))
            {
                toggleActive (i);
                return;
            }

        const int n = hitNode (e.position);
        if (n >= 0)
        {
            selectedNode = n;
            if (onSelectNode) onSelectNode (n);
            if (e.mods.isPopupMenu()) { showNodeMenu (n); return; }
            if (e.mods.isAltDown()) { toggleActive (n); return; }
            drag = Drag::node;
            dragIndex = n;
            dragParam = nid (n, "freq");
        }
        else if (engine == pid::spectral)
        {
            const int edge = hitSpecEdge (e.position);
            if (edge >= 0)
            {
                selectedNode = -1; // the range layer
                if (onSelectNode) onSelectNode (-1);
                drag = Drag::specEdge;
                dragIndex = edge;
                dragParam = edge == 0 ? pid::specLow : pid::specHigh;
            }
        }
    }
    else
    {
        const int x = hitCrossover (e.position);
        if (x >= 0)
        {
            drag = Drag::crossover;
            dragIndex = x;
            dragParam = pid::xover (x);
        }
        else
        {
            selectedBand = bandAt (e.position.x);
            if (onSelectBand) onSelectBand (selectedBand);
        }
    }

    if (drag != Drag::none)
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
    auto* p = param (dragParam);
    if (p == nullptr) return;

    float f;
    if (e.mods.isShiftDown())
    {
        // fine: 1/10 of the normal travel, relative to where the drag started
        const float startF = p->convertFrom0to1 (dragStartNorm);
        f = startF * std::pow (fMax / fMin, (e.position.x - dragStartX) / plot.getWidth() * 0.1f);
    }
    else
        f = freqForX (e.position.x);

    if (drag == Drag::crossover)
    {
        // keep crossovers ordered
        const int nb = (int) pv (pid::numBands);
        const float lo = dragIndex > 0 ? pv (pid::xover (dragIndex - 1)) * 1.13f : fMin;
        const float hi = dragIndex < nb - 2 ? pv (pid::xover (dragIndex + 1)) / 1.13f : fMax;
        f = jlimit (lo, hi, f);
    }
    else if (drag == Drag::specEdge)
    {
        f = dragIndex == 0 ? jmin (f, pv (pid::specHigh) / 1.26f) : jmax (f, pv (pid::specLow) * 1.26f);
    }
    p->setValueNotifyingHost (p->convertTo0to1 (jlimit (fMin, fMax, f)));
    if (e.mods.isShiftDown()) { dragStartNorm = p->getValue(); dragStartX = e.position.x; }
}

void Display::mouseUp (const MouseEvent&)
{
    if (drag != Drag::none)
        if (auto* p = param (dragParam))
            p->endChangeGesture();
    drag = Drag::none;
}

void Display::mouseDoubleClick (const MouseEvent& e)
{
    const int engine = (int) pv (pid::engine);
    if (engine != pid::nodes && engine != pid::spectral) return;
    const int n = hitNode (e.position);
    if (n >= 0)
    {
        UndoHistory::Group group (proc.undo, "Remove Node " + String (n + 1));
        setParam (nid (n, "on"), 0.0f);
        return;
    }
    if (engine == pid::spectral && hitSpecEdge (e.position) >= 0) return;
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
    if (auto* p = param (nid (n, "q")))
    {
        const float q = pv (nid (n, "q")) * std::pow (2.0f, w.deltaY * (e.mods.isShiftDown() ? 0.5f : 2.0f));
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (jlimit (0.2f, 18.0f, q)));
        p->endChangeGesture();
    }
}
