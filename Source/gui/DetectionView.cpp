#include "DetectionView.h"

using namespace juce;
using namespace ui;

DetectionView::DetectionView (TranscendProcessor& p) : proc (p)
{
    setOpaque (true);
    startTimerHz (30);
}

DetectionView::~DetectionView() { stopTimer(); }

Rectangle<float> DetectionView::plotArea() const
{
    return getLocalBounds().toFloat().reduced (1.0f).withTrimmedRight (34.0f).withTrimmedTop (18.0f).withTrimmedBottom (4.0f);
}

float DetectionView::yForDb (float db) const
{
    const auto r = plotArea();
    return jmap (jlimit (0.0f, maxDb, db), 0.0f, maxDb, r.getBottom(), r.getY());
}

float DetectionView::dbForY (float y) const
{
    const auto r = plotArea();
    return jmap (y, r.getBottom(), r.getY(), 0.0f, maxDb);
}

RangedAudioParameter* DetectionView::thresholdParam() const
{
    return thresholdId.isNotEmpty() ? proc.apvts.getParameter (thresholdId) : nullptr;
}

void DetectionView::paint (Graphics& g)
{
    const auto& sk = skinOf (*this);
    g.fillAll (sk.screen);
    const auto r = plotArea();

    // grid: every 6 dB
    g.setFont (panelFont (10.5f, false));
    for (float db = 0.0f; db <= maxDb; db += 6.0f)
    {
        const float y = yForDb (db);
        g.setColour (sk.screenGrid);
        g.drawHorizontalLine ((int) y, r.getX(), r.getRight());
        g.setColour (sk.screenDim);
        g.drawText (String ((int) db), Rectangle<float> (r.getRight() + 3.0f, y - 7.0f, 30.0f, 14.0f), Justification::centredLeft);
    }

    // caption
    g.setColour (sk.screenText);
    g.setFont (panelFont (11.0f));
    g.drawText (caption, getLocalBounds().toFloat().reduced (8.0f, 2.0f).removeFromTop (16.0f), Justification::centredLeft);

    auto* tp = thresholdParam();
    if (! placed || tp == nullptr)
    {
        g.setColour (sk.screenDim);
        g.setFont (panelFont (12.0f, false));
        g.drawText ("Add a node to see its detection here", r, Justification::centred);
        g.setColour (sk.panelEdge);
        g.drawRect (getLocalBounds(), 1);
        return;
    }

    // history, newest at the right
    const auto& sc = proc.scope (node);
    const float period = jmax (0.001f, sc.period.load());
    const int count = jmin (tr::Scope::size - 1, (int) (seconds / period));
    const auto accent = boostColour ? sk.boost : sk.cut;
    Path rise, effThr;
    bool adaptive = false;
    const float thrSet = tp->convertFrom0to1 (tp->getValue());
    for (int b = count; b >= 0; --b)
    {
        float rv, tv, gv;
        sc.read (b, rv, tv, gv);
        const float x = r.getRight() - r.getWidth() * (float) b / (float) count;
        const float y = yForDb (rv);
        if (b == count) { rise.startNewSubPath (x, r.getBottom()); effThr.startNewSubPath (x, yForDb (tv)); }
        rise.lineTo (x, y);
        effThr.lineTo (x, yForDb (tv));
        adaptive = adaptive || std::abs (tv - thrSet) > 0.05f;

        // transients (above the threshold in use) and the applied gain
        const float w = r.getWidth() / (float) count + 0.5f;
        if (rv > tv)
        {
            g.setColour (accent.withAlpha (0.35f));
            g.fillRect (Rectangle<float> (x - w, y, w, r.getBottom() - y));
        }
        if (std::abs (gv) > 0.05f)
        {
            const float h = jmin (14.0f, std::abs (gv) / 24.0f * 14.0f + 1.0f);
            g.setColour ((gv < 0.0f ? sk.cut : sk.boost).withAlpha (0.9f));
            g.fillRect (Rectangle<float> (x - w, r.getBottom() - h, w, h));
        }
    }
    rise.lineTo (r.getRight(), r.getBottom());
    rise.closeSubPath();
    g.setColour (sk.screenText.withAlpha (0.18f));
    g.fillPath (rise);
    g.setColour (sk.screenText.withAlpha (0.7f));
    g.strokePath (rise, PathStrokeType (1.0f));

    if (adaptive)
    {
        Path dashed;
        const float dashes[] = { 4.0f, 3.0f };
        PathStrokeType (1.2f).createDashedStroke (dashed, effThr, dashes, 2);
        g.setColour (accent.withAlpha (0.8f));
        g.fillPath (dashed);
    }

    // the threshold line you set
    const float ty = yForDb (thrSet);
    g.setColour (hot || dragging ? sk.lcdText : accent);
    g.drawLine (r.getX(), ty, r.getRight(), ty, hot || dragging ? 2.2f : 1.6f);
    const String label = "THRESHOLD " + String (thrSet, 1) + " dB" + (linked ? "  (GLOBAL)" : "");
    auto box = Rectangle<float> (170.0f, 16.0f).withPosition (r.getX() + 6.0f, ty - 18.0f).constrainedWithin (r);
    g.setColour (sk.lcd.withAlpha (0.85f));
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (sk.lcdText);
    g.setFont (monoFont (11.0f));
    g.drawText (label, box, Justification::centred);

    g.setColour (sk.panelEdge);
    g.drawRect (getLocalBounds(), 1);
}

void DetectionView::mouseMove (const MouseEvent& e)
{
    auto* tp = thresholdParam();
    const bool was = hot;
    hot = placed && tp != nullptr && std::abs (e.position.y - yForDb (tp->convertFrom0to1 (tp->getValue()))) < 8.0f;
    setMouseCursor (placed ? MouseCursor::UpDownResizeCursor : MouseCursor::NormalCursor);
    if (hot != was) repaint();
}

void DetectionView::mouseDown (const MouseEvent& e)
{
    auto* tp = thresholdParam();
    if (! placed || tp == nullptr) return;
    dragging = true;
    tp->beginChangeGesture();
    // grab the line, or jump it to the click position
    const float current = tp->convertFrom0to1 (tp->getValue());
    dragStartDb = std::abs (e.position.y - yForDb (current)) < 8.0f ? current : dbForY (e.position.y);
    dragStartY = e.position.y;
    tp->setValueNotifyingHost (tp->convertTo0to1 (tp->getNormalisableRange().snapToLegalValue (jlimit (0.0f, 24.0f, dragStartDb))));
}

void DetectionView::mouseDrag (const MouseEvent& e)
{
    auto* tp = thresholdParam();
    if (! dragging || tp == nullptr) return;
    const float perPixel = maxDb / plotArea().getHeight() * (e.mods.isShiftDown() ? 0.1f : 1.0f);
    const float db = dragStartDb + (dragStartY - e.position.y) * perPixel;
    // 0.1 dB grid (the parameter's own step)
    tp->setValueNotifyingHost (tp->convertTo0to1 (tp->getNormalisableRange().snapToLegalValue (jlimit (0.0f, 24.0f, db))));
    if (e.mods.isShiftDown()) { dragStartDb = tp->convertFrom0to1 (tp->getValue()); dragStartY = e.position.y; }
}

void DetectionView::mouseUp (const MouseEvent&)
{
    if (dragging)
        if (auto* tp = thresholdParam())
            tp->endChangeGesture();
    dragging = false;
}

void DetectionView::mouseDoubleClick (const MouseEvent&)
{
    if (auto* tp = thresholdParam(); tp != nullptr && placed)
    {
        tp->beginChangeGesture();
        tp->setValueNotifyingHost (tp->getDefaultValue());
        tp->endChangeGesture();
    }
}
