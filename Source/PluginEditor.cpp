#include "PluginEditor.h"

using namespace juce;
using namespace ui;

namespace
{
/** Settings shared by every Transcend instance on this computer (the default skin). */
PropertiesFile::Options settingsOptions()
{
    PropertiesFile::Options o;
    o.applicationName = "Transcend";
    o.filenameSuffix = ".settings";
    o.folderName = "Transcend";
    o.osxLibrarySubFolder = "Application Support";
    return o;
}

const Identifier skinProperty { "skin" };

#if JUCE_MAC
const String cmdKey = "Cmd";
#else
const String cmdKey = "Ctrl";
#endif
} // namespace

//==============================================================================
Knob::Knob()
{
    title.setFont (panelFont (12.0f));
    title.setJustificationType (Justification::centred);
    title.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (title);

    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::TextBoxBelow, false, 90, 24);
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
    setEnabled (true);
    setAlpha (1.0f);
    setVisible (true);
    slider.updateText();
    slider.repaint();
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
    slider.setBounds (r.withSizeKeepingCentre (jmin (r.getWidth(), 92), r.getHeight()));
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

void Segment::resized()
{
    auto r = getLocalBounds();
    const int w = r.getWidth() / jmax (1, buttons.size());
    for (int i = 0; i < buttons.size(); ++i)
        buttons[i]->setBounds (i == buttons.size() - 1 ? r : r.removeFromLeft (w).withTrimmedRight (3));
}

//==============================================================================
UndoRedoButton::UndoRedoButton (bool isRedo) : Button (isRedo ? "Redo" : "Undo"), redo (isRedo) {}

void UndoRedoButton::paintButton (Graphics& g, bool over, bool down)
{
    const auto& sk = skinOf (*this);
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = isEnabled();
    g.setColour (over && on ? sk.panelEdge : sk.button);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (sk.panelEdge.brighter (down && on ? 0.4f : 0.15f));
    g.drawRoundedRectangle (r, 3.0f, 1.0f);

    // a hooked arrow: arc over the top, arrowhead on the left (undo) or right (redo)
    const auto c = r.getCentre();
    const float rad = r.getHeight() * 0.22f, cy = c.y + rad * 0.45f;
    Path p;
    p.addCentredArc (c.x, cy, rad, rad, 0.0f, MathConstants<float>::halfPi, -MathConstants<float>::halfPi * 0.98f, true);
    Path head;
    const float hx = c.x - rad, hs = rad * 0.55f;
    head.addTriangle (hx - hs, cy - hs * 0.15f, hx + hs, cy - hs * 0.15f, hx, cy + hs * 1.2f);
    if (redo)
    {
        const auto flip = AffineTransform::scale (-1.0f, 1.0f, c.x, c.y);
        p.applyTransform (flip);
        head.applyTransform (flip);
    }
    g.setColour (on ? sk.buttonText : sk.buttonText.withAlpha (0.25f));
    g.strokePath (p, PathStrokeType (jmax (1.6f, r.getHeight() * 0.07f), PathStrokeType::curved, PathStrokeType::rounded));
    g.fillPath (head);
}

//==============================================================================
void TranscendEditor::Content::paint (Graphics& g)
{
    const auto& sk = skinOf (*this);
    g.fillAll (sk.bg);

    // header wordmark
    auto head = getLocalBounds().removeFromTop (56).reduced (18, 0);
    g.setColour (sk.cut);
    g.fillRect (Rectangle<int> (head.getX(), 20, 14, 14));
    g.setColour (sk.text);
    g.setFont (panelFont (22.0f).withExtraKerningFactor (0.18f));
    g.drawText ("TRANSCEND", Rectangle<int> (head.getX() + 24, 10, 220, 26), Justification::centredLeft);
    g.setColour (sk.dim);
    g.setFont (panelFont (9.5f, false).withExtraKerningFactor (0.2f));
    g.drawText ("ADAPTIVE TRANSIENT PROCESSOR", Rectangle<int> (head.getX() + 25, 35, 240, 12), Justification::centredLeft);

    for (auto [r, t] : { std::pair { pointPanel, "" }, std::pair { dynPanel, "GLOBAL" } })
    {
        g.setColour (sk.panel);
        g.fillRoundedRectangle (r.toFloat(), 6.0f);
        g.setColour (sk.panelEdge);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 6.0f, 1.0f);
        if (*t != 0)
        {
            g.setColour (sk.text);
            g.setFont (panelFont (13.0f).withExtraKerningFactor (0.12f));
            g.drawText (t, r.reduced (16, 10).removeFromTop (26), Justification::centredLeft);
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

    // undo / redo
    for (auto* b : { &undoBtn, &redoBtn })
        content.addAndMakeVisible (b);
    undoBtn.onClick = [this] { proc.undo.undo(); };
    redoBtn.onClick = [this] { proc.undo.redo(); };

    // skins
    for (size_t i = 0; i < skins().size(); ++i)
        skinBox.addItem (skins()[i].name, (int) i + 1);
    skinBox.setTooltip ("Skin. The last one you pick becomes the default for new instances.");
    skinBox.onChange = [this] { applySkin (skinBox.getSelectedItemIndex(), true); };
    content.addAndMakeVisible (skinBox);

    for (auto& name : pid::osNames)
        osBox.addItem ("OS " + name, osBox.getNumItems() + 1);
    osBox.setTooltip ("Oversampling (Nodes and Multiband)");
    content.addAndMakeVisible (osBox);
    osAtt = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::oversampling, osBox);

    for (auto* b : { &scBtn, &deltaBtn })
    {
        b->setClickingTogglesState (true);
        content.addAndMakeVisible (b);
    }
    scBtn.setTooltip ("Detect transients from the sidechain input instead of the main input");
    deltaBtn.setTooltip ("Listen only to what is being removed or added");
    scAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::sidechain, scBtn);
    deltaAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::delta, deltaBtn);

    // point panel
    pointTitle.setFont (panelFont (13.0f).withExtraKerningFactor (0.12f));
    content.addAndMakeVisible (pointTitle);
    for (int i = 0; i < pid::numNodes; ++i)
    {
        auto* b = pointBtns.add (new TextButton (String (i + 1)));
        b->onClick = [this, i] { if (shownEngine == pid::multiband) selectBand (i); else selectNode (i); };
        content.addAndMakeVisible (b);
    }
    rangeBtn.onClick = [this] { selectNode (-1); };
    rangeBtn.setTooltip ("The range layer: processes everything between the low and high limit, outside the nodes");
    content.addAndMakeVisible (rangeBtn);
    activeBtn.onClick = [this] { toggleActive(); };
    content.addAndMakeVisible (activeBtn);
    linkBtn.setClickingTogglesState (false);
    linkBtn.onClick = [this] { toggleLink(); };
    content.addAndMakeVisible (linkBtn);
    content.addAndMakeVisible (modeSel);
    content.addAndMakeVisible (bandCount);
    bandCount.bind (proc.apvts, pid::numBands);
    for (auto* l : { &bandCountLabel, &resLabel })
    {
        l->setFont (panelFont (11.0f));
        l->setJustificationType (Justification::centredRight);
        content.addAndMakeVisible (l);
    }
    bandCountLabel.setText ("BANDS", dontSendNotification);
    spectralHint.setText ("The range uses the GLOBAL\nSpeed and Sensitivity", dontSendNotification);
    spectralHint.setFont (panelFont (12.0f, false));
    spectralHint.setJustificationType (Justification::centred);
    content.addChildComponent (spectralHint);
    resLabel.setText ("FFT", dontSendNotification);
    resBox.addItemList (pid::resNames, 1);
    content.addAndMakeVisible (resBox);
    resAtt = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::resolution, resBox);
    resBox.setTooltip ("FFT size. Smaller = tighter timing and less latency; larger = finer frequency resolution, "
                       "needed for narrow nodes and low frequencies (scaled up automatically above 60 kHz)");

    for (auto& k : pointKnobs) content.addChildComponent (k);
    for (auto& k : dynKnobs) content.addAndMakeVisible (k);
    dynKnobs[0].bind (proc.apvts, pid::speed, "Speed");
    dynKnobs[1].bind (proc.apvts, pid::sens, "Sensitivity");
    dynKnobs[2].bind (proc.apvts, pid::look, "Lookahead");
    dynKnobs[3].bind (proc.apvts, pid::mix, "Mix");
    dynKnobs[4].bind (proc.apvts, pid::output, "Output");
    dynKnobs[0].slider.setTooltip ("How long each transient is treated. Used by Spectral and by every linked node / band.");
    dynKnobs[1].slider.setTooltip ("How readily onsets are detected. Used by Spectral and by every linked node / band.");
    dynKnobs[2].slider.setTooltip ("Delays the audio so the gain change lands on the very first sample of the attack (adds latency)");

    display.onSelectNode = [this] (int i) { selectNode (i); };
    display.onSelectBand = [this] (int i) { selectBand (i); };

    // skin: the one saved with this instance, otherwise the user's default
    auto skinName = proc.apvts.state.getProperty (skinProperty).toString();
    if (skinName.isEmpty())
        skinName = PropertiesFile (settingsOptions()).getValue ("skin", skins().front().name);
    applySkin (skinIndex (skinName), false);

    setWantsKeyboardFocus (true);
    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) baseW / baseH);
    setResizeLimits (baseW * 3 / 4, baseH * 3 / 4, baseW * 2, baseH * 2);
    setSize (baseW, baseH);

    // Spectral: open on the first placed node (its own controls), or on the range if there is none
    for (int i = 0; i < pid::numNodes && selSpec < 0; ++i)
        if (proc.apvts.getRawParameterValue (pid::snode (i, "on"))->load() > 0.5f)
            selSpec = i;

    rebuildPointPanel();
    startTimerHz (15);
}

TranscendEditor::~TranscendEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void TranscendEditor::paint (Graphics& g) { g.fillAll (lnf.skin().bg); }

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
    head.removeFromRight (10);
    osBox.setBounds (head.removeFromRight (84));
    head.removeFromRight (10);
    skinBox.setBounds (head.removeFromRight (112));
    head.removeFromRight (14);
    redoBtn.setBounds (head.removeFromRight (32));
    head.removeFromRight (4);
    undoBtn.setBounds (head.removeFromRight (32));
    engineSel.setBounds (Rectangle<int> (270, head.getY(), 270, head.getHeight()));

    r.reduce (18, 0);
    display.setBounds (r.removeFromTop (330));
    r.removeFromTop (14);
    auto bottom = r.removeFromTop (baseH - 56 - 330 - 14 - 18);

    content.pointPanel = bottom.removeFromLeft (590);
    bottom.removeFromLeft (14);
    content.dynPanel = bottom;

    // point panel
    auto pp = content.pointPanel.reduced (16, 10);
    auto row = pp.removeFromTop (26);
    pointTitle.setBounds (row.removeFromLeft (110));
    rangeBtn.setBounds (row.removeFromLeft (68).withTrimmedRight (4));
    for (int i = 0; i < pointBtns.size(); ++i)
        pointBtns[i]->setBounds (row.removeFromLeft (30).withTrimmedRight (3));
    row.removeFromLeft (8);
    activeBtn.setBounds (row.removeFromLeft (74));

    pp.removeFromTop (8);
    auto row2 = pp.removeFromTop (26);
    modeSel.setBounds (row2.removeFromLeft (170));
    linkBtn.setBounds (row2.removeFromRight (136));
    row2.removeFromLeft (18);
    auto mid = row2;
    bandCountLabel.setBounds (mid.removeFromLeft (50));
    mid.removeFromLeft (6);
    bandCount.setBounds (mid.removeFromLeft (160));
    resLabel.setBounds (row2.removeFromLeft (36));
    row2.removeFromLeft (6);
    resBox.setBounds (row2.removeFromLeft (92));

    pp.removeFromTop (8);
    const int kw = pp.getWidth() / (int) pointKnobs.size();
    for (auto& k : pointKnobs) k.setBounds (pp.removeFromLeft (kw).reduced (3, 0));
    spectralHint.setBounds (pointKnobs[3].getBounds().getUnion (pointKnobs[4].getBounds()).withSizeKeepingCentre (200, 40));

    // global panel: one knob row aligned with the point panel knobs
    auto dp = content.dynPanel.reduced (10, 10);
    const int dw = dp.getWidth() / (int) dynKnobs.size();
    for (auto& k : dynKnobs)
        k.setBounds (dp.removeFromLeft (dw).reduced (2, 0).withTop (pointKnobs[0].getY()).withBottom (pointKnobs[0].getBottom()));
}

bool TranscendEditor::keyPressed (const KeyPress& k)
{
    // Cmd+Z / Cmd+Shift+Z on macOS, Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y on Windows
    const auto mods = k.getModifiers();
    if (! mods.isCommandDown())
        return false;
    const int code = CharacterFunctions::toLowerCase ((juce_wchar) k.getKeyCode());
    if (code == 'z' && ! mods.isShiftDown()) { proc.undo.undo(); return true; }
    if ((code == 'z' && mods.isShiftDown()) || code == 'y') { proc.undo.redo(); return true; }
    return false;
}

//==============================================================================
void TranscendEditor::applySkin (int index, bool rememberAsDefault)
{
    index = jlimit (0, (int) skins().size() - 1, index);
    const auto& sk = skins()[(size_t) index];
    lnf.setSkin (sk);
    shownSkin = sk.name;
    skinBox.setSelectedItemIndex (index, dontSendNotification);

    if (rememberAsDefault)
    {
        proc.apvts.state.setProperty (skinProperty, sk.name, nullptr);
        PropertiesFile settings (settingsOptions());
        settings.setValue ("skin", sk.name);
        settings.saveIfNeeded();
    }

    // colours set directly on components (they override the LookAndFeel defaults)
    for (auto* l : { &bandCountLabel, &resLabel, &spectralHint })
        l->setColour (Label::textColourId, sk.dim);
    deltaBtn.setColour (TextButton::buttonOnColourId, sk.boost);
    modeSel.buttons[0]->setColour (TextButton::buttonOnColourId, sk.cut);
    modeSel.buttons[1]->setColour (TextButton::buttonOnColourId, sk.boost);
    linkBtn.setColour (TextButton::buttonOnColourId, sk.lcdText);
    for (auto* b : pointBtns)
        b->removeColour (TextButton::textColourOffId);

    sendLookAndFeelChange(); // rebuilds slider text boxes with the new colours
    repaint();
}

void TranscendEditor::setWithGesture (const String& id, float value)
{
    if (auto* p = proc.apvts.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
}

String TranscendEditor::pointParam (const char* name) const
{
    if (shownEngine == pid::nodes) return pid::node (selNode, name);
    if (shownEngine == pid::spectral) return selSpec >= 0 ? pid::snode (selSpec, name) : String();
    if (shownEngine == pid::multiband) return pid::band (selBand, name);
    return {};
}

void TranscendEditor::toggleLink()
{
    const auto linkId = pointParam ("link");
    if (linkId.isEmpty())
        return;
    auto& s = proc.apvts;
    const bool linked = s.getRawParameterValue (linkId)->load() > 0.5f;
    const String who = shownEngine == pid::multiband ? "Band " + String (selBand + 1)
                                                     : "Node " + String ((shownEngine == pid::nodes ? selNode : selSpec) + 1);

    UndoHistory::Group group (proc.undo, (linked ? "Unlink " : "Link ") + who);
    if (linked)
    {
        // start from the global values, so unlinking never changes the sound
        setWithGesture (pointParam ("speed"), s.getRawParameterValue (pid::speed)->load());
        setWithGesture (pointParam ("sens"), s.getRawParameterValue (pid::sens)->load());
    }
    setWithGesture (linkId, linked ? 0.0f : 1.0f);
}

//==============================================================================
void TranscendEditor::toggleActive()
{
    auto& s = proc.apvts;
    if (rangeSelected())
    {
        const bool on = s.getRawParameterValue (pid::specOn)->load() > 0.5f;
        UndoHistory::Group group (proc.undo, on ? "Bypass Range" : "Activate Range");
        setWithGesture (pid::specOn, on ? 0.0f : 1.0f);
        return;
    }
    const int i = shownEngine == pid::nodes ? selNode : selSpec;
    const bool placed = s.getRawParameterValue (pointParam ("on"))->load() > 0.5f;
    const bool on = s.getRawParameterValue (pointParam ("active"))->load() > 0.5f;
    if (! placed)
    {
        UndoHistory::Group group (proc.undo, "Add Node " + String (i + 1));
        setWithGesture (pointParam ("active"), 1.0f);
        setWithGesture (pointParam ("on"), 1.0f);
        return;
    }
    UndoHistory::Group group (proc.undo, String (on ? "Bypass" : "Activate") + " Node " + String (i + 1));
    setWithGesture (pointParam ("active"), on ? 0.0f : 1.0f);
}

void TranscendEditor::selectNode (int i)
{
    if (shownEngine == pid::spectral)
        selSpec = jlimit (-1, pid::numNodes - 1, i);
    else
        selNode = jlimit (0, pid::numNodes - 1, i);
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

    for (auto& k : pointKnobs) k.unbind();

    const bool isNodes = engine == pid::nodes, isBands = engine == pid::multiband, isSpec = engine == pid::spectral;
    const bool isRange = rangeSelected(), nodeLike = isNodes || (isSpec && ! isRange);
    const int selPoint = isBands ? selBand : (isSpec ? selSpec : selNode);
    display.selectedNode = isSpec ? selSpec : selNode;
    for (int i = 0; i < pointBtns.size(); ++i)
    {
        auto* b = pointBtns[i];
        b->setVisible (! isBands || i < nb);
        b->setToggleState (i == selPoint, dontSendNotification);
    }
    rangeBtn.setVisible (isSpec);
    rangeBtn.setToggleState (isRange, dontSendNotification);
    activeBtn.setVisible (! isBands);
    linkBtn.setVisible (! isRange);
    bandCount.setVisible (isBands);
    bandCountLabel.setVisible (isBands);
    resBox.setVisible (isSpec);
    resLabel.setVisible (isSpec);
    spectralHint.setVisible (isRange);

    // amount: one knob, bound to Cut or Boost depending on the mode
    const auto modeId = isRange ? pid::mode : pointParam ("mode");
    shownMode = (int) s.getRawParameterValue (modeId)->load();
    const bool boost = shownMode == (int) tr::Mode::Boost;
    const auto amountId = isRange ? (boost ? pid::boost : pid::cut) : pointParam (boost ? "boost" : "cut");
    modeSel.bind (s, modeId);
    pointKnobs[2].bind (s, amountId, boost ? "Boost" : "Cut", boost ? "boost" : "cut");
    pointKnobs[2].slider.setTooltip (boost ? "How much transients are emphasised" : "How much transients are attenuated");

    pointTitle.setText (isNodes ? "NODE" : (isBands ? "BAND" : "SPECTRAL"), dontSendNotification);
    if (nodeLike)
    {
        pointKnobs[0].bind (s, pointParam ("freq"), "Frequency");
        pointKnobs[1].bind (s, pointParam ("q"), "Q / Width");
        pointKnobs[0].slider.setTooltip ("Type an exact value: e.g. 2500, 2.5k, 2.5 kHz");
        pointKnobs[1].slider.setTooltip (isSpec ? "Width of the region this node shapes" : "Width of the bell");
    }
    else if (isBands)
    {
        if (selBand > 0) pointKnobs[0].bind (s, pid::xover (selBand - 1), "Low Edge");
        if (selBand < nb - 1) pointKnobs[1].bind (s, pid::xover (selBand), "High Edge");
    }
    else
    {
        pointKnobs[0].bind (s, pid::specLow, "Low Limit");
        pointKnobs[1].bind (s, pid::specHigh, "High Limit");
    }

    // speed / sensitivity: the node's or band's own values, or the global ones (read-only) while linked
    shownLink = -1;
    if (! isRange)
    {
        const bool linked = s.getRawParameterValue (pointParam ("link"))->load() > 0.5f;
        shownLink = linked ? 1 : 0;
        pointKnobs[3].bind (s, linked ? pid::speed : pointParam ("speed"), "Speed");
        pointKnobs[4].bind (s, linked ? pid::sens : pointParam ("sens"), "Sensitivity");
        for (auto* k : { &pointKnobs[3], &pointKnobs[4] })
        {
            k->setEnabled (! linked);
            k->setAlpha (linked ? 0.45f : 1.0f);
        }
        const String who = isBands ? "band" : "node";
        pointKnobs[3].slider.setTooltip ("How long this " + who + " treats each transient");
        pointKnobs[4].slider.setTooltip ("How readily this " + who + " detects onsets");
        linkBtn.setToggleState (linked, dontSendNotification);
        linkBtn.setTooltip (linked ? "On: this " + who + " follows the global Speed and Sensitivity. Click to give it its own."
                                   : "Off: this " + who + " uses its own Speed and Sensitivity. Click to follow the global values again.");
    }
    resized();
}

void TranscendEditor::timerCallback()
{
    auto& s = proc.apvts;
    const int engine = (int) s.getRawParameterValue (pid::engine)->load();
    const int nb = (int) s.getRawParameterValue (pid::numBands)->load();

    // rebuild when anything the panel layout depends on changed (also after undo / redo / automation)
    bool rebuild = engine != shownEngine || nb != shownBands;
    if (! rebuild)
    {
        const auto modeId = rangeSelected() ? pid::mode : pointParam ("mode");
        rebuild = (int) s.getRawParameterValue (modeId)->load() != shownMode;
        if (! rangeSelected())
            rebuild = rebuild || (s.getRawParameterValue (pointParam ("link"))->load() > 0.5f ? 1 : 0) != shownLink;
    }
    if (rebuild)
        rebuildPointPanel();

    // node buttons: bright = active, dim = bypassed, faint = not placed; filled = selected
    const auto& sk = lnf.skin();
    const auto lit = sk.button.getPerceivedBrightness() < 0.5f ? sk.lcdText : sk.cut;
    const bool nodeEngine = engine != pid::multiband;
    for (int i = 0; i < pointBtns.size(); ++i)
    {
        Colour c = sk.buttonText;
        if (nodeEngine)
        {
            auto id = [&] (const char* p) { return engine == pid::spectral ? pid::snode (i, p) : pid::node (i, p); };
            const bool placed = s.getRawParameterValue (id ("on"))->load() > 0.5f;
            const bool on = s.getRawParameterValue (id ("active"))->load() > 0.5f;
            c = ! placed ? sk.buttonText.withAlpha (0.3f) : (on ? lit : lit.withAlpha (0.4f));
        }
        pointBtns[i]->setColour (TextButton::textColourOffId, c);
    }
    if (engine == pid::spectral)
        rangeBtn.setColour (TextButton::textColourOffId, s.getRawParameterValue (pid::specOn)->load() > 0.5f ? lit : lit.withAlpha (0.4f));

    // the ACTIVE button: bypass / activate the selected node (or the range); ADD for an unplaced node
    if (nodeEngine)
    {
        bool on;
        if (rangeSelected())
        {
            on = s.getRawParameterValue (pid::specOn)->load() > 0.5f;
            activeBtn.setButtonText ("ACTIVE");
            activeBtn.setTooltip (on ? "Range on. Click to bypass it (nodes only)" : "Range bypassed. Click to activate it");
        }
        else
        {
            const bool placed = s.getRawParameterValue (pointParam ("on"))->load() > 0.5f;
            on = placed && s.getRawParameterValue (pointParam ("active"))->load() > 0.5f;
            activeBtn.setButtonText (placed ? "ACTIVE" : "ADD");
            activeBtn.setTooltip (! placed ? "Place this node" : (on ? "Node active. Click to bypass it (keeps its settings)" : "Node bypassed. Click to activate it"));
        }
        activeBtn.setToggleState (on, dontSendNotification);
    }

    // display selection may change from the display itself
    if (engine == pid::nodes && display.selectedNode != selNode) selectNode (display.selectedNode);
    if (engine == pid::spectral && display.selectedNode != selSpec) selectNode (display.selectedNode);

    // a session or preset recalled with a different skin
    const auto savedSkin = s.state.getProperty (skinProperty).toString();
    if (savedSkin.isNotEmpty() && savedSkin != shownSkin)
        applySkin (skinIndex (savedSkin), false);

    auto& u = proc.undo;
    undoBtn.setEnabled (u.canUndo());
    redoBtn.setEnabled (u.canRedo());
    undoBtn.setTooltip (u.canUndo() ? "Undo " + u.undoName() + "  (" + cmdKey + "+Z)" : "Nothing to undo");
    redoBtn.setTooltip (u.canRedo() ? "Redo " + u.redoName() + "  (" + cmdKey + "+Shift+Z)" : "Nothing to redo");

    scBtn.setAlpha (proc.sidechainConnected.load() ? 1.0f : 0.55f);
    osBox.setEnabled (engine != pid::spectral);
    dynKnobs[2].setEnabled (engine != pid::spectral);
    dynKnobs[2].setAlpha (engine != pid::spectral ? 1.0f : 0.4f);
}
