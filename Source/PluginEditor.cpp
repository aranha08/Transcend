#include "PluginEditor.h"

using namespace juce;
using namespace ui;

//==============================================================================
Knob::Knob()
{
    title.setFont (panelFont (12.0f));
    title.setJustificationType (Justification::centred);
    title.setColour (Label::textColourId, col::text);
    title.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (title);

    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::TextBoxBelow, false, 94, 24);
    slider.setRotaryParameters (MathConstants<float>::pi * 1.2f, MathConstants<float>::pi * 2.8f, true);
    slider.setMouseDragSensitivity (220);
    slider.setVelocityBasedMode (false);
    slider.setPopupDisplayEnabled (false, false, nullptr);
    addAndMakeVisible (slider);
}

void Knob::bind (AudioProcessorValueTreeState& s, const String& id, const String& t, const char* accent)
{
    att.reset();
    title.setText (t.toUpperCase(), dontSendNotification);
    slider.getProperties().set ("accent", accent);
    att = std::make_unique<AudioProcessorValueTreeState::SliderAttachment> (s, id, slider);
    if (auto* p = s.getParameter (id))
        slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
    slider.setEnabled (true);
    setVisible (true);
    slider.updateText();
}

void Knob::unbind()
{
    att.reset();
    setVisible (false);
}

void Knob::resized()
{
    // all knobs share one size across panels
    auto r = getLocalBounds();
    title.setBounds (r.removeFromTop (18));
    slider.setBounds (r.withSizeKeepingCentre (jmin (r.getWidth(), 96), r.getHeight()));
}

//==============================================================================
Segment::Segment (std::vector<std::pair<String, float>> it) : items (std::move (it))
{
    for (size_t i = 0; i < items.size(); ++i)
    {
        auto* b = buttons.add (new TextButton (items[i].first));
        b->setClickingTogglesState (false);
        b->onClick = [this, i]
        {
            if (att) att->setValueAsCompleteGesture (items[i].second);
        };
        addAndMakeVisible (b);
    }
}

void Segment::bind (AudioProcessorValueTreeState& s, const String& id)
{
    att.reset();
    if (auto* p = s.getParameter (id))
    {
        att = std::make_unique<ParameterAttachment> (*p, [this] (float v)
        {
            for (size_t i = 0; i < items.size(); ++i)
                buttons[(int) i]->setToggleState (std::abs (items[i].second - v) < 0.5f, dontSendNotification);
        });
        att->sendInitialUpdate();
    }
}

void Segment::unbind() { att.reset(); }

void Segment::setAccent (Colour c)
{
    for (auto* b : buttons) b->setColour (TextButton::buttonOnColourId, c);
}

void Segment::resized()
{
    auto r = getLocalBounds();
    const int w = r.getWidth() / jmax (1, buttons.size());
    for (int i = 0; i < buttons.size(); ++i)
        buttons[i]->setBounds (i == buttons.size() - 1 ? r : r.removeFromLeft (w).withTrimmedRight (3));
}

//==============================================================================
void TranscendEditor::Content::paint (Graphics& g)
{
    g.fillAll (col::bg);

    // header wordmark
    auto head = getLocalBounds().removeFromTop (56).reduced (18, 0);
    g.setColour (col::cut);
    g.fillRect (Rectangle<int> (head.getX(), 20, 14, 14));
    g.setColour (col::text);
    g.setFont (panelFont (22.0f).withExtraKerningFactor (0.18f));
    g.drawText ("TRANSCEND", Rectangle<int> (head.getX() + 24, 10, 220, 26), Justification::centredLeft);
    g.setColour (col::dim);
    g.setFont (panelFont (9.5f, false).withExtraKerningFactor (0.2f));
    g.drawText ("ADAPTIVE TRANSIENT PROCESSOR", Rectangle<int> (head.getX() + 25, 35, 240, 12), Justification::centredLeft);

    for (auto [r, t] : { std::pair { pointPanel, "" }, std::pair { dynPanel, "DYNAMICS" } })
    {
        g.setColour (col::panel);
        g.fillRoundedRectangle (r.toFloat(), 6.0f);
        g.setColour (col::panelEdge);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 6.0f, 1.0f);
        if (*t != 0)
        {
            g.setColour (col::text);
            g.setFont (panelFont (13.0f).withExtraKerningFactor (0.12f));
            g.drawText (t, r.reduced (16, 10).removeFromTop (20), Justification::centredLeft);
        }
    }
}

TranscendEditor::TranscendEditor (TranscendProcessor& p) : AudioProcessorEditor (p), proc (p), display (p)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (content);

    content.addAndMakeVisible (display);
    content.addAndMakeVisible (engineSel);
    engineSel.bind (proc.apvts, pid::engine);

    osBox.addItemList (pid::osNames, 1);
    content.addAndMakeVisible (osBox);
    osAtt = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::oversampling, osBox);
    osLabel.setText ("OVERSAMPLING", dontSendNotification);
    osLabel.setFont (panelFont (11.0f));
    osLabel.setJustificationType (Justification::centredRight);
    osLabel.setColour (Label::textColourId, col::dim);
    content.addAndMakeVisible (osLabel);

    for (auto* b : { &scBtn, &deltaBtn })
    {
        b->setClickingTogglesState (true);
        content.addAndMakeVisible (b);
    }
    scBtn.setTooltip ("Detect transients from the sidechain input instead of the main input");
    deltaBtn.setTooltip ("Listen only to what is being removed or added");
    deltaBtn.setColour (TextButton::buttonOnColourId, col::boost);
    scAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::sidechain, scBtn);
    deltaAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::delta, deltaBtn);

    // point panel
    pointTitle.setFont (panelFont (13.0f).withExtraKerningFactor (0.12f));
    pointTitle.setColour (Label::textColourId, col::text);
    content.addAndMakeVisible (pointTitle);
    for (int i = 0; i < pid::numNodes; ++i)
    {
        auto* b = pointBtns.add (new TextButton (String (i + 1)));
        b->onClick = [this, i] { if (shownEngine == pid::multiband) selectBand (i); else selectNode (i); };
        content.addAndMakeVisible (b);
    }
    onBtn.setClickingTogglesState (true);
    content.addAndMakeVisible (onBtn);
    content.addAndMakeVisible (modeSel);
    content.addAndMakeVisible (bandCount);
    bandCount.bind (proc.apvts, pid::numBands);
    for (auto* l : { &bandCountLabel, &resLabel })
    {
        l->setFont (panelFont (11.0f));
        l->setColour (Label::textColourId, col::dim);
        l->setJustificationType (Justification::centredRight);
        content.addAndMakeVisible (l);
    }
    bandCountLabel.setText ("BANDS", dontSendNotification);
    resLabel.setText ("FFT SIZE", dontSendNotification);
    resBox.addItemList (pid::resNames, 1);
    content.addAndMakeVisible (resBox);
    resAtt = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::resolution, resBox);
    resBox.setTooltip ("Smaller = tighter timing, larger = finer frequency resolution (scaled up automatically above 60 kHz)");

    for (auto& k : pointKnobs) content.addChildComponent (k);
    for (auto& k : dynKnobs) content.addAndMakeVisible (k);
    dynKnobs[0].bind (proc.apvts, pid::speed, "Speed");
    dynKnobs[1].bind (proc.apvts, pid::sens, "Sensitivity");
    dynKnobs[2].bind (proc.apvts, pid::look, "Lookahead");
    dynKnobs[3].bind (proc.apvts, pid::mix, "Mix");
    dynKnobs[4].bind (proc.apvts, pid::output, "Output");
    dynKnobs[0].slider.setTooltip ("How long each transient is treated");
    dynKnobs[1].slider.setTooltip ("How readily onsets are detected");
    dynKnobs[2].slider.setTooltip ("Delays the audio so the gain change lands on the very first sample of the attack (adds latency)");

    display.onSelectNode = [this] (int i) { selectNode (i); };
    display.onSelectBand = [this] (int i) { selectBand (i); };

    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) baseW / baseH);
    setResizeLimits (baseW * 3 / 4, baseH * 3 / 4, baseW * 2, baseH * 2);
    setSize (baseW, baseH);

    rebuildPointPanel();
    sendLookAndFeelChange(); // children were created before the LookAndFeel was set: refresh text boxes
    startTimerHz (15);
}

TranscendEditor::~TranscendEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void TranscendEditor::paint (Graphics& g) { g.fillAll (col::bg); }

void TranscendEditor::resized()
{
    const float scale = (float) getWidth() / (float) baseW;
    content.setTransform (AffineTransform::scale (scale));
    content.setBounds (0, 0, baseW, baseH);

    auto r = Rectangle<int> (0, 0, baseW, baseH);
    auto head = r.removeFromTop (56).reduced (18, 12);
    deltaBtn.setBounds (head.removeFromRight (78));
    head.removeFromRight (8);
    scBtn.setBounds (head.removeFromRight (100));
    head.removeFromRight (14);
    osBox.setBounds (head.removeFromRight (66));
    osLabel.setBounds (head.removeFromRight (104));
    engineSel.setBounds (Rectangle<int> (290, head.getY(), 330, head.getHeight()));

    r.reduce (18, 0);
    display.setBounds (r.removeFromTop (330));
    r.removeFromTop (14);
    auto bottom = r.removeFromTop (baseH - 56 - 330 - 14 - 18);

    content.pointPanel = bottom.removeFromLeft (560);
    bottom.removeFromLeft (14);
    content.dynPanel = bottom;

    // point panel
    auto pp = content.pointPanel.reduced (16, 10);
    auto row = pp.removeFromTop (26);
    pointTitle.setBounds (row.removeFromLeft (170));
    for (int i = 0; i < pointBtns.size(); ++i)
        pointBtns[i]->setBounds (row.removeFromLeft (30).withTrimmedRight (3));
    row.removeFromLeft (8);
    onBtn.setBounds (row.removeFromLeft (44));
    resLabel.setBounds (Rectangle<int> (content.pointPanel.getX() + 200, row.getY(), 90, 26));
    resBox.setBounds (Rectangle<int> (content.pointPanel.getX() + 296, row.getY(), 90, 26));

    pp.removeFromTop (8);
    auto row2 = pp.removeFromTop (26);
    modeSel.setBounds (row2.removeFromLeft (230));
    row2.removeFromLeft (20);
    bandCountLabel.setBounds (row2.removeFromLeft (56));
    row2.removeFromLeft (6);
    bandCount.setBounds (row2.removeFromLeft (180));

    pp.removeFromTop (8);
    const int kw = pp.getWidth() / 4;
    for (auto& k : pointKnobs) k.setBounds (pp.removeFromLeft (kw).reduced (6, 0));

    // dynamics
    auto dp = content.dynPanel.reduced (12, 10);
    dp.removeFromTop (34 + 26 - 26);
    const int dw = dp.getWidth() / 5;
    for (auto& k : dynKnobs) k.setBounds (dp.removeFromLeft (dw).reduced (4, 0));
    // align knob row with the point panel knobs
    for (auto& k : dynKnobs) k.setBounds (k.getBounds().withTop (pointKnobs[0].getY()).withBottom (pointKnobs[0].getBottom()));
}

//==============================================================================
void TranscendEditor::selectNode (int i)
{
    selNode = jlimit (0, pid::numNodes - 1, i);
    display.selectedNode = selNode;
    rebuildPointPanel();
}

void TranscendEditor::selectBand (int i)
{
    selBand = jlimit (0, (int) proc.apvts.getRawParameterValue (pid::numBands)->load() - 1, i);
    display.selectedBand = selBand;
    rebuildPointPanel();
}

void TranscendEditor::rebuildPointPanel()
{
    auto& s = proc.apvts;
    const int engine = (int) s.getRawParameterValue (pid::engine)->load();
    const int nb = (int) s.getRawParameterValue (pid::numBands)->load();
    shownEngine = engine;
    shownBands = nb;
    selBand = jlimit (0, nb - 1, selBand);
    display.selectedBand = selBand;

    onAtt.reset();
    for (auto& k : pointKnobs) k.unbind();

    const bool isNodes = engine == pid::nodes, isBands = engine == pid::multiband, isSpec = engine == pid::spectral;
    for (int i = 0; i < pointBtns.size(); ++i)
    {
        auto* b = pointBtns[i];
        b->setVisible (isNodes || (isBands && i < nb));
        b->setToggleState (isNodes ? i == selNode : i == selBand, dontSendNotification);
    }
    onBtn.setVisible (isNodes);
    bandCount.setVisible (isBands);
    bandCountLabel.setVisible (isBands);
    resBox.setVisible (isSpec);
    resLabel.setVisible (isSpec);

    if (isNodes)
    {
        pointTitle.setText ("NODE", dontSendNotification);
        onAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (s, pid::node (selNode, "on"), onBtn);
        modeSel.bind (s, pid::node (selNode, "mode"));
        pointKnobs[0].bind (s, pid::node (selNode, "freq"), "Frequency");
        pointKnobs[1].bind (s, pid::node (selNode, "q"), "Q / Width");
        pointKnobs[2].bind (s, pid::node (selNode, "cut"), "Cut", "cut");
        pointKnobs[3].bind (s, pid::node (selNode, "boost"), "Boost", "boost");
        pointKnobs[0].slider.setTooltip ("Type an exact value: e.g. 2500, 2.5k, 2.5 kHz");
    }
    else if (isBands)
    {
        pointTitle.setText ("BAND", dontSendNotification);
        modeSel.bind (s, pid::band (selBand, "mode"));
        pointKnobs[0].bind (s, pid::band (selBand, "cut"), "Cut", "cut");
        pointKnobs[1].bind (s, pid::band (selBand, "boost"), "Boost", "boost");
        if (selBand > 0) pointKnobs[2].bind (s, pid::xover (selBand - 1), "Low Edge");
        if (selBand < nb - 1) pointKnobs[3].bind (s, pid::xover (selBand), "High Edge");
    }
    else
    {
        pointTitle.setText ("SPECTRAL", dontSendNotification);
        modeSel.bind (s, pid::mode);
        pointKnobs[0].bind (s, pid::cut, "Cut", "cut");
        pointKnobs[1].bind (s, pid::boost, "Boost", "boost");
        pointKnobs[2].bind (s, pid::specLow, "Low Limit");
        pointKnobs[3].bind (s, pid::specHigh, "High Limit");
    }
    resized();
}

void TranscendEditor::timerCallback()
{
    auto& s = proc.apvts;
    const int engine = (int) s.getRawParameterValue (pid::engine)->load();
    const int nb = (int) s.getRawParameterValue (pid::numBands)->load();
    if (engine != shownEngine || nb != shownBands)
        rebuildPointPanel();

    // node buttons: lit outline for active nodes, filled for the selected one
    if (engine == pid::nodes)
        for (int i = 0; i < pointBtns.size(); ++i)
        {
            const bool on = s.getRawParameterValue (pid::node (i, "on"))->load() > 0.5f;
            pointBtns[i]->setColour (TextButton::textColourOffId, on ? col::lcdText : col::dim.darker (0.4f));
        }
    else
        for (auto* b : pointBtns) b->setColour (TextButton::textColourOffId, col::text);

    // display selection may change from the display itself
    if (engine == pid::nodes && display.selectedNode != selNode) selectNode (display.selectedNode);

    scBtn.setAlpha (proc.sidechainConnected.load() ? 1.0f : 0.55f);
    osBox.setEnabled (engine != pid::spectral);
    osLabel.setAlpha (engine != pid::spectral ? 1.0f : 0.4f);
    dynKnobs[2].setEnabled (engine != pid::spectral);
    dynKnobs[2].setAlpha (engine != pid::spectral ? 1.0f : 0.4f);
}
