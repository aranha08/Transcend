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
    if (auto* p = param (id))
        p->setValueNotifyingHost (p->convertTo0to1 (value));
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
    g.fillAll (col::lcd);
    paintGrid (g);
    paintSpectrum (g);

    switch ((int) pv (pid::engine))
    {
        case pid::spectral: paintSpectral (g); break;
        case pid::multiband: paintBands (g); break;
        default: paintNodes (g); break;
    }

    g.setColour (col::panelEdge);
    g.drawRect (getLocalBounds(), 1);
}

void Display::paintGrid (Graphics& g)
{
    g.setFont (panelFont (11.0f, false));
    const float freqs[] = { 20, 30, 40, 50, 60, 80, 100, 200, 300, 400, 500, 600, 800, 1000, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 20000 };
    for (float f : freqs)
    {
        const float x = xForFreq (f);
        const bool major = (f == 100 || f == 1000 || f == 10000);
        g.setColour (major ? col::grid.brighter (0.25f) : col::grid);
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
    }
    const std::pair<float, const char*> labels[] = { { 20, "20" }, { 50, "50" }, { 100, "100" }, { 200, "200" }, { 500, "500" },
                                                     { 1000, "1k" }, { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" }, { 20000, "20k" } };
    g.setColour (col::dim);
    for (auto& [f, t] : labels)
        g.drawText (t, Rectangle<float> (xForFreq (f) - 20.0f, plot.getBottom() + 2.0f, 40.0f, 14.0f)
                           .constrainedWithin (getLocalBounds().toFloat().reduced (3.0f, 0.0f)), Justification::centred);

    // gain axis (right)
    for (float db : { -24.0f, -12.0f, 0.0f, 12.0f, 24.0f })
    {
        const float y = yForGain (db);
        g.setColour (db == 0.0f ? col::grid.brighter (0.4f) : col::grid);
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (col::dim);
        g.drawText ((db > 0 ? "+" : "") + String ((int) db), Rectangle<float> (plot.getRight() + 2.0f, y - 7.0f, 30.0f, 14.0f), Justification::centredLeft);
    }
}

void Display::paintSpectrum (Graphics& g)
{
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
    g.setColour (Colour (0xff3b3d42).withAlpha (0.55f));
    g.fillPath (makePath (specIn, true));
    g.setColour (col::text.withAlpha (0.55f));
    g.strokePath (makePath (specOut, false), PathStrokeType (1.2f));
}

static Colour gainColour (float db) { return db < 0.0f ? col::cut : col::boost; }

void Display::paintNodes (Graphics& g)
{
    const float cy = yForGain (0.0f);

    // available range of each node (ghosted) and the live composite curve
    Path live;
    for (int x = 0; x <= (int) plot.getWidth(); ++x)
    {
        const float f = freqForX (plot.getX() + (float) x);
        float sum = 0.0f;
        for (int i = 0; i < pid::numNodes; ++i)
        {
            if (pv (pid::node (i, "on")) < 0.5f && std::abs (nodeGainDisp[(size_t) i]) < 0.01f) continue;
            sum += tr::bellDisplayDb (f, pv (pid::node (i, "freq")), pv (pid::node (i, "q")), nodeGainDisp[(size_t) i]);
        }
        const float y = yForGain (jlimit (-gainRange, gainRange, sum));
        if (x == 0) live.startNewSubPath (plot.getX(), y); else live.lineTo (plot.getX() + (float) x, y);
    }

    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (pv (pid::node (i, "on")) < 0.5f) continue;
        const float f0 = pv (pid::node (i, "freq")), q = pv (pid::node (i, "q"));
        const int mode = (int) pv (pid::node (i, "mode"));
        const float cut = pv (pid::node (i, "cut")), boost = pv (pid::node (i, "boost"));
        const float alpha = i == selectedNode ? 0.22f : 0.10f;
        auto ghost = [&] (float amount, Colour c)
        {
            if (amount <= 0.0f) return;
            Path p;
            p.startNewSubPath (plot.getX(), cy);
            for (int x = 0; x <= (int) plot.getWidth(); x += 2)
                p.lineTo (plot.getX() + (float) x, yForGain (tr::bellDisplayDb (freqForX (plot.getX() + (float) x), f0, q, amount)));
            p.lineTo (plot.getRight(), cy);
            p.closeSubPath();
            g.setColour (c.withAlpha (alpha));
            g.fillPath (p);
        };
        if (mode != (int) tr::Mode::Boost) ghost (-cut, col::cut);
        if (mode != (int) tr::Mode::Cut) ghost (boost, col::boost);
    }

    Path fill (live);
    fill.lineTo (plot.getRight(), cy);
    fill.lineTo (plot.getX(), cy);
    fill.closeSubPath();
    g.setColour (col::text.withAlpha (0.12f));
    g.fillPath (fill);
    g.setColour (col::text);
    g.strokePath (live, PathStrokeType (2.0f));

    // handles
    g.setFont (panelFont (11.0f));
    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (pv (pid::node (i, "on")) < 0.5f) continue;
        const float f0 = pv (pid::node (i, "freq"));
        const auto c = Point<float> (xForFreq (f0), cy);
        const float gdb = nodeGainDisp[(size_t) i];
        const bool sel = i == selectedNode;

        // live gain stem
        if (std::abs (gdb) > 0.05f)
        {
            g.setColour (gainColour (gdb));
            g.drawLine (c.x, cy, c.x, yForGain (gdb), 3.0f);
        }

        const float r = sel ? 11.0f : 9.0f;
        g.setColour (col::lcd);
        g.fillEllipse (Rectangle<float> (r * 2, r * 2).withCentre (c));
        g.setColour (sel ? col::cut : (i == hoverNode ? col::text : col::dim));
        g.drawEllipse (Rectangle<float> (r * 2, r * 2).withCentre (c), sel ? 2.5f : 1.5f);
        g.setColour (col::text);
        g.drawText (String (i + 1), Rectangle<float> (r * 2, r * 2).withCentre (c), Justification::centred);

        if (sel || i == hoverNode || (drag == Drag::node && dragIndex == i))
        {
            const String t = fmt::hz (f0) + "  Q " + String (pv (pid::node (i, "q")), 2);
            auto box = Rectangle<float> (120.0f, 18.0f).withCentre (c.translated (0, -26.0f));
            box = box.constrainedWithin (plot);
            g.setColour (col::lcd.withAlpha (0.85f));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (col::lcdText);
            g.setFont (monoFont (12.0f));
            g.drawText (t, box, Justification::centred);
            g.setFont (panelFont (11.0f));
        }
    }

    g.setColour (col::dim);
    g.setFont (panelFont (11.0f, false));
    g.drawText ("drag: frequency (Shift = fine)   wheel: Q   double-click: add / remove node",
                plot.reduced (8.0f, 6.0f), Justification::topLeft);
}

void Display::paintBands (Graphics& g)
{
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
            g.setColour (col::text.withAlpha (0.05f));
            g.fillRect (r);
        }
        const int mode = (int) pv (pid::band (b, "mode"));
        const float cut = pv (pid::band (b, "cut")), boost = pv (pid::band (b, "boost"));
        // available range, ghosted
        if (mode != (int) tr::Mode::Boost && cut > 0)
        {
            g.setColour (col::cut.withAlpha (b == selectedBand ? 0.16f : 0.08f));
            g.fillRect (Rectangle<float>::leftTopRightBottom (r.getX() + 3, cy, r.getRight() - 3, yForGain (-cut)));
        }
        if (mode != (int) tr::Mode::Cut && boost > 0)
        {
            g.setColour (col::boost.withAlpha (b == selectedBand ? 0.16f : 0.08f));
            g.fillRect (Rectangle<float>::leftTopRightBottom (r.getX() + 3, yForGain (boost), r.getRight() - 3, cy));
        }
        // live gain
        const float gdb = bandGainDisp[(size_t) b];
        if (std::abs (gdb) > 0.02f)
        {
            const float y = yForGain (jlimit (-gainRange, gainRange, gdb));
            g.setColour (gainColour (gdb).withAlpha (0.85f));
            g.fillRect (Rectangle<float>::leftTopRightBottom (r.getX() + 6, jmin (y, cy), r.getRight() - 6, jmax (y, cy)));
        }
        g.setColour (b == selectedBand ? col::cut : col::dim);
        g.setFont (panelFont (12.0f));
        g.drawText ("BAND " + String (b + 1), r.withHeight (20.0f).translated (0, 4.0f), Justification::centred);
        g.setFont (monoFont (12.0f));
        g.setColour (col::lcdText.withAlpha (0.9f));
        g.drawText (fmt::db (gdb), r.withTrimmedTop (r.getHeight() - 22.0f), Justification::centred);
    }

    for (int i = 0; i < nb - 1; ++i)
    {
        const bool hot = i == hoverCrossover || (drag == Drag::crossover && dragIndex == i);
        g.setColour (hot ? col::cut : col::text.withAlpha (0.7f));
        g.drawLine (edges[i + 1], plot.getY(), edges[i + 1], plot.getBottom(), hot ? 2.5f : 1.5f);
        auto box = Rectangle<float> (86.0f, 18.0f).withCentre ({ edges[i + 1], plot.getY() + 34.0f }).constrainedWithin (plot);
        g.setColour (col::lcd.withAlpha (0.9f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (hot ? col::lcdText : col::text);
        g.setFont (monoFont (12.0f));
        g.drawText (fmt::hz (pv (pid::xover (i))), box, Justification::centred);
    }
}

void Display::paintSpectral (Graphics& g)
{
    const float lo = pv (pid::specLow), hi = pv (pid::specHigh);
    const float xl = xForFreq (lo), xh = xForFreq (hi);
    g.setColour (Colours::black.withAlpha (0.55f));
    g.fillRect (Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), xl, plot.getBottom()));
    g.fillRect (Rectangle<float>::leftTopRightBottom (xh, plot.getY(), plot.getRight(), plot.getBottom()));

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
        g.setColour (col::cut.withAlpha (0.8f));
        g.fillPath (p);
    }
    {
        Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), plot.getRight(), cy).toNearestInt());
        g.setColour (col::boost.withAlpha (0.8f));
        g.fillPath (p);
    }

    for (int e = 0; e < 2; ++e)
    {
        const float x = e == 0 ? xl : xh;
        const bool hot = hoverEdge == e || (drag == Drag::specEdge && dragIndex == e);
        g.setColour (hot ? col::cut : col::text.withAlpha (0.8f));
        g.drawLine (x, plot.getY(), x, plot.getBottom(), hot ? 2.5f : 1.5f);
        auto box = Rectangle<float> (86.0f, 18.0f).withCentre ({ x, plot.getY() + 14.0f }).constrainedWithin (plot);
        g.setColour (col::lcd.withAlpha (0.9f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (hot ? col::lcdText : col::text);
        g.setFont (monoFont (12.0f));
        g.drawText (fmt::hz (e == 0 ? lo : hi), box, Justification::centred);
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
        if (pv (pid::node (i, "on")) < 0.5f) continue;
        const float d = p.getDistanceFrom ({ xForFreq (pv (pid::node (i, "freq"))), cy });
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

void Display::mouseMove (const MouseEvent& e)
{
    const int engine = (int) pv (pid::engine);
    hoverNode = engine == pid::nodes ? hitNode (e.position) : -1;
    hoverCrossover = engine == pid::multiband ? hitCrossover (e.position) : -1;
    hoverEdge = engine == pid::spectral ? hitSpecEdge (e.position) : -1;
    setMouseCursor (hoverNode >= 0 ? MouseCursor::DraggingHandCursor
                    : (hoverCrossover >= 0 || hoverEdge >= 0) ? MouseCursor::LeftRightResizeCursor
                                                              : MouseCursor::NormalCursor);
}

void Display::mouseExit (const MouseEvent&) { hoverNode = hoverCrossover = hoverEdge = -1; }

void Display::mouseDown (const MouseEvent& e)
{
    const int engine = (int) pv (pid::engine);
    drag = Drag::none;
    dragIndex = -1;

    if (engine == pid::nodes)
    {
        const int n = hitNode (e.position);
        if (n >= 0)
        {
            selectedNode = n;
            if (onSelectNode) onSelectNode (n);
            drag = Drag::node;
            dragIndex = n;
            dragParam = pid::node (n, "freq");
        }
    }
    else if (engine == pid::multiband)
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
    else
    {
        const int edge = hitSpecEdge (e.position);
        if (edge >= 0)
        {
            drag = Drag::specEdge;
            dragIndex = edge;
            dragParam = edge == 0 ? pid::specLow : pid::specHigh;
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
    if ((int) pv (pid::engine) != pid::nodes) return;
    const int n = hitNode (e.position);
    if (n >= 0)
    {
        setParam (pid::node (n, "on"), 0.0f);
        return;
    }
    for (int i = 0; i < pid::numNodes; ++i)
    {
        if (pv (pid::node (i, "on")) < 0.5f)
        {
            setParam (pid::node (i, "freq"), freqForX (e.position.x));
            setParam (pid::node (i, "on"), 1.0f);
            selectedNode = i;
            if (onSelectNode) onSelectNode (i);
            return;
        }
    }
}

void Display::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    if ((int) pv (pid::engine) != pid::nodes) return;
    int n = hitNode (e.position);
    if (n < 0) n = selectedNode;
    if (auto* p = param (pid::node (n, "q")))
    {
        const float q = pv (pid::node (n, "q")) * std::pow (2.0f, w.deltaY * (e.mods.isShiftDown() ? 0.5f : 2.0f));
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (jlimit (0.2f, 18.0f, q)));
        p->endChangeGesture();
    }
}
