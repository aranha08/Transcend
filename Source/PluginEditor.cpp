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

constexpr double gainSnap = 0.3, adaptSnap = 3.0; // click into 0 dB / 0 % when this close
} // namespace

//==============================================================================
Knob::Knob()
{
    title.setFont (panelFont (11.5f));
    title.setJustificationType (Justification::centred);
    title.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (title);

    slider.setSliderStyle (Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (Slider::TextBoxBelow, false, 86, 22);
    slider.setRotaryParameters (MathConstants<float>::pi * 1.2f, MathConstants<float>::pi * 2.8f, true);
    slider.setMouseDragSensitivity (220);
    slider.setVelocityBasedMode (false);
    slider.setPopupDisplayEnabled (false, false, nullptr);
    addAndMakeVisible (slider);
}

void Knob::bind (AudioProcessorValueTreeState& s, const String& id, const String& t, const char* accent, double snapZeroWithin)
{
    att.reset();
    title.setText (t.toUpperCase(), dontSendNotification);
    slider.getProperties().set ("accent", accent);
    slider.snapWithin = snapZeroWithin;
    slider.snapTo = 0.0;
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
    auto r = getLocalBounds();
    title.setBounds (r.removeFromTop (16));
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

TranscendEditor::TranscendEditor (TranscendProcessor& p) : AudioProcessorEditor (p), proc (p), display (p), detection (p)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (content);

    content.addAndMakeVisible (display);
    content.addAndMakeVisible (detection);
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

    // oversampling (Nodes) and FFT size (Spectral) share one slot in the header
    for (auto& name : pid::osNames)
        osBox.addItem ("OS " + name, osBox.getNumItems() + 1);
    osBox.setTooltip ("Oversampling of the Nodes engine");
    content.addChildComponent (osBox);
    osAtt = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::oversampling, osBox);
    for (auto& name : pid::resNames)
        resBox.addItem ("FFT " + name, resBox.getNumItems() + 1);
    resBox.setTooltip ("FFT size of the Spectral engine. Smaller = tighter timing and less latency; larger = finer frequency "
                       "resolution, needed for narrow nodes and low frequencies (scaled up automatically above 60 kHz)");
    content.addChildComponent (resBox);
    resAtt = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, pid::resolution, resBox);

    for (auto* b : { &scBtn, &deltaBtn })
    {
        b->setClickingTogglesState (true);
        content.addAndMakeVisible (b);
    }
    scBtn.setTooltip ("Detect transients from the sidechain input instead of the main input");
    deltaBtn.setTooltip ("Listen only to what is being removed or added");
    scAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::sidechain, scBtn);
    deltaAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, pid::delta, deltaBtn);

    // node panel
    pointTitle.setFont (panelFont (13.0f).withExtraKerningFactor (0.12f));
    content.addAndMakeVisible (pointTitle);
    for (int i = 0; i < pid::numNodes; ++i)
    {
        auto* b = pointBtns.add (new TextButton (String (i + 1)));
        b->onClick = [this, i] { selectNode (i); };
        content.addAndMakeVisible (b);
    }
    activeBtn.onClick = [this] { toggleActive(); };
    content.addAndMakeVisible (activeBtn);
    linkBtn.setClickingTogglesState (false);
    linkBtn.onClick = [this] { toggleLink(); };
    content.addAndMakeVisible (linkBtn);
    for (auto [l, t] : { std::pair { &attackLabel, "ATTACK" }, std::pair { &sustainLabel, "SUSTAIN" }, std::pair { &detLabel, "DETECT" } })
    {
        l->setText (t, dontSendNotification);
        l->setFont (panelFont (11.0f));
        l->setJustificationType (Justification::centredRight);
        content.addAndMakeVisible (l);
    }
    content.addAndMakeVisible (attackMode);
    content.addAndMakeVisible (sustainMode);
    content.addAndMakeVisible (detSel);
    attackMode.buttons[0]->setTooltip ("Attack: cut the transient");
    attackMode.buttons[1]->setTooltip ("Attack: boost the transient");
    sustainMode.buttons[0]->setTooltip ("Sustain: cut the body after the transient");
    sustainMode.buttons[1]->setTooltip ("Sustain: boost the body after the transient");
    detSel.buttons[0]->setTooltip ("Level: each bin's rise above its own body");
    detSel.buttons[1]->setTooltip ("Flux: rise above the body of the bin and its neighbours, so vibrato and pitch glides don't count");

    for (auto& k : rowA) content.addChildComponent (k);
    for (auto& k : rowB) content.addChildComponent (k);
    for (auto& k : globalA) content.addAndMakeVisible (k);
    for (auto& k : globalB) content.addAndMakeVisible (k);
    globalA[0].bind (proc.apvts, pid::attack, "Attack Time");
    globalA[1].bind (proc.apvts, pid::release, "Release");
    globalA[2].bind (proc.apvts, pid::thresh, "Threshold");
    globalA[3].bind (proc.apvts, pid::adapt, "Adapt", "cut", adaptSnap);
    globalB[0].bind (proc.apvts, pid::look, "Lookahead");
    globalB[1].bind (proc.apvts, pid::mix, "Mix");
    globalB[2].bind (proc.apvts, pid::output, "Output");
    globalA[0].slider.setTooltip ("How fast the gain reacts. Used by every linked node.");
    globalA[1].slider.setTooltip ("How fast the gain recovers. Used by every linked node.");
    globalA[2].slider.setTooltip ("How far above its own body a sound must rise to count as a transient. Used by every linked node.");
    globalA[3].slider.setTooltip ("Raises the threshold in dense passages. 0 = the threshold is exactly the line you set.");
    globalB[0].slider.setTooltip ("Nodes engine: delays the audio so the gain change lands on the very first sample of the attack (adds latency)");

    display.onSelectNode = [this] (int i) { selectNode (i); };

    // skin: the one saved with this instance, otherwise the user's default
    auto skinName = proc.apvts.state.getProperty (skinProperty).toString();
    if (skinName.isEmpty())
        skinName = PropertiesFile (settingsOptions()).getValue ("skin", skins().front().name);
    applySkin (skinIndex (skinName), false);

    setWantsKeyboardFocus (true);
    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) baseW / baseH);
    setResizeLimits (baseW * 2 / 3, baseH * 2 / 3, baseW * 2, baseH * 2);
    setSize (baseW, baseH);

    // open on the first placed node of each engine
    auto firstPlaced = [this] (std::function<String (int, const char*)> id)
    {
        for (int i = 0; i < pid::numNodes; ++i)
            if (proc.apvts.getRawParameterValue (id (i, "on"))->load() > 0.5f)
                return i;
        return 0;
    };
    selSpec = firstPlaced (pid::snode);
    selNode = firstPlaced (pid::node);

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
    const auto slot = head.removeFromRight (100);
    osBox.setBounds (slot);
    resBox.setBounds (slot);
    head.removeFromRight (10);
    skinBox.setBounds (head.removeFromRight (128));
    head.removeFromRight (14);
    redoBtn.setBounds (head.removeFromRight (32));
    head.removeFromRight (4);
    undoBtn.setBounds (head.removeFromRight (32));
    engineSel.setBounds (Rectangle<int> (290, head.getY(), 220, head.getHeight()));

    r.reduce (18, 0);
    display.setBounds (r.removeFromTop (300));
    r.removeFromTop (6);
    detection.setBounds (r.removeFromTop (96));
    r.removeFromTop (14);
    auto bottom = r.withTrimmedBottom (18);

    content.pointPanel = bottom.removeFromLeft (640);
    bottom.removeFromLeft (14);
    content.dynPanel = bottom;

    // node panel
    auto pp = content.pointPanel.reduced (16, 10);
    auto row = pp.removeFromTop (26);
    pointTitle.setBounds (row.removeFromLeft (80));
    for (int i = 0; i < pointBtns.size(); ++i)
        pointBtns[i]->setBounds (row.removeFromLeft (30).withTrimmedRight (3));
    row.removeFromLeft (8);
    activeBtn.setBounds (row.removeFromLeft (74));
    linkBtn.setBounds (row.removeFromRight (136));

    pp.removeFromTop (8);
    auto row2 = pp.removeFromTop (26);
    attackLabel.setBounds (row2.removeFromLeft (56));
    row2.removeFromLeft (6);
    attackMode.setBounds (row2.removeFromLeft (118));
    row2.removeFromLeft (10);
    sustainLabel.setBounds (row2.removeFromLeft (64));
    row2.removeFromLeft (6);
    sustainMode.setBounds (row2.removeFromLeft (118));
    row2.removeFromLeft (10);
    detLabel.setBounds (row2.removeFromLeft (56));
    row2.removeFromLeft (6);
    detSel.setBounds (row2.removeFromLeft (118));

    pp.removeFromTop (6);
    const int rowH = pp.getHeight() / 2;
    auto ra = pp.removeFromTop (rowH), rb = pp;
    const int kw = ra.getWidth() / (int) rowA.size();
    for (auto& k : rowA) k.setBounds (ra.removeFromLeft (kw).reduced (3, 2));
    for (auto& k : rowB) k.setBounds (rb.removeFromLeft (kw).reduced (3, 2));

    // global panel: knob rows aligned with the node panel's
    auto dp = content.dynPanel.reduced (10, 0);
    const int gw = dp.getWidth() / (int) globalA.size();
    auto ga = dp.withTop (rowA[0].getY()).withHeight (rowA[0].getHeight());
    auto gb = dp.withTop (rowB[0].getY()).withHeight (rowB[0].getHeight());
    for (auto& k : globalA) k.setBounds (ga.removeFromLeft (gw).reduced (3, 0));
    for (auto& k : globalB) k.setBounds (gb.removeFromLeft (gw).reduced (3, 0));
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
    for (auto* l : { &attackLabel, &sustainLabel, &detLabel })
        l->setColour (Label::textColourId, sk.dim);
    deltaBtn.setColour (TextButton::buttonOnColourId, sk.boost);
    for (auto* seg : { &attackMode, &sustainMode })
    {
        seg->buttons[0]->setColour (TextButton::buttonOnColourId, sk.cut);
        seg->buttons[1]->setColour (TextButton::buttonOnColourId, sk.boost);
    }
    linkBtn.setColour (TextButton::buttonOnColourId, sk.lcdText);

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
    return shownEngine == pid::spectral ? pid::snode (selSpec, name) : pid::node (selNode, name);
}

void TranscendEditor::toggleLink()
{
    auto& s = proc.apvts;
    const bool linked = s.getRawParameterValue (pointParam ("link"))->load() > 0.5f;
    UndoHistory::Group group (proc.undo, (linked ? "Unlink Node " : "Link Node ") + String (selected() + 1));
    if (linked)
    {
        // start from the global values, so unlinking never changes the sound
        setWithGesture (pointParam ("att"), s.getRawParameterValue (pid::attack)->load());
        setWithGesture (pointParam ("rel"), s.getRawParameterValue (pid::release)->load());
        setWithGesture (pointParam ("thr"), s.getRawParameterValue (pid::thresh)->load());
        setWithGesture (pointParam ("adapt"), s.getRawParameterValue (pid::adapt)->load());
    }
    setWithGesture (pointParam ("link"), linked ? 0.0f : 1.0f);
}

void TranscendEditor::toggleActive()
{
    auto& s = proc.apvts;
    const int i = selected();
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

//==============================================================================
void TranscendEditor::selectNode (int i)
{
    if (shownEngine == pid::spectral)
        selSpec = jlimit (0, pid::numNodes - 1, i);
    else
        selNode = jlimit (0, pid::numNodes - 1, i);
    rebuildPointPanel();
}

void TranscendEditor::rebuildPointPanel()
{
    auto& s = proc.apvts;
    const int engine = (int) s.getRawParameterValue (pid::engine)->load();
    shownEngine = engine;
    const bool isSpec = engine == pid::spectral;
    display.selectedNode = selected();

    for (auto& k : rowA) k.unbind();
    for (auto& k : rowB) k.unbind();

    for (int i = 0; i < pointBtns.size(); ++i)
        pointBtns[i]->setToggleState (i == selected(), dontSendNotification);
    osBox.setVisible (! isSpec);
    resBox.setVisible (isSpec);
    detLabel.setVisible (isSpec);
    detSel.setVisible (isSpec);
    pointTitle.setText (isSpec ? "SPECTRAL" : "NODE", dontSendNotification);

    attackMode.bind (s, pointParam ("aMode"));
    sustainMode.bind (s, pointParam ("sMode"));
    if (isSpec) detSel.bind (s, pointParam ("det")); else detSel.unbind();

    shownA = (int) s.getRawParameterValue (pointParam ("aMode"))->load();
    shownS = (int) s.getRawParameterValue (pointParam ("sMode"))->load();
    auto accent = [] (int mode) { return mode == (int) tr::Mode::Boost ? "boost" : "cut"; };

    rowA[0].bind (s, pointParam ("freq"), "Frequency");
    rowA[1].bind (s, pointParam ("q"), "Q / Width");
    rowA[2].bind (s, pointParam ("aGain"), "Attack", accent (shownA), gainSnap);
    rowA[3].bind (s, pointParam ("sGain"), "Sustain", accent (shownS), gainSnap);
    rowA[0].slider.setTooltip ("Type an exact value: e.g. 2500, 2.5k, 2.5 kHz");
    rowA[1].slider.setTooltip (isSpec ? "Width of the region this node shapes" : "Width of the bell");
    rowA[2].slider.setTooltip ("How much the transient is cut or boosted (0 = untouched)");
    rowA[3].slider.setTooltip ("How much the body after the transient is cut or boosted (0 = untouched). Steady sounds are never touched.");
    if (isSpec)
    {
        rowA[4].bind (s, pointParam ("focus"), "Focus");
        rowA[4].slider.setTooltip ("0 %: every frequency bin in the node decides for itself (most detailed). "
                                   "100 %: the whole node reacts as one (cleanest, punchiest).");
    }

    // timing and threshold: the node's own values, or the global ones (read-only) while linked
    const bool linked = s.getRawParameterValue (pointParam ("link"))->load() > 0.5f;
    shownLink = linked ? 1 : 0;
    rowB[0].bind (s, linked ? pid::attack : pointParam ("att"), "Attack Time");
    rowB[1].bind (s, linked ? pid::release : pointParam ("rel"), "Release");
    rowB[2].bind (s, linked ? pid::thresh : pointParam ("thr"), "Threshold");
    rowB[3].bind (s, linked ? pid::adapt : pointParam ("adapt"), "Adapt", "cut", adaptSnap);
    for (auto& k : rowB)
    {
        k.setEnabled (! linked);
        k.setAlpha (linked ? 0.45f : 1.0f);
    }
    rowB[0].slider.setTooltip ("How fast this node's gain reacts");
    rowB[1].slider.setTooltip ("How fast this node's gain recovers");
    rowB[2].slider.setTooltip ("How far above its own body a sound must rise to count as a transient (also: drag the line in the strip above)");
    rowB[3].slider.setTooltip ("Raises the threshold in dense passages. 0 = the threshold is exactly the line you set.");
    linkBtn.setToggleState (linked, dontSendNotification);
    linkBtn.setTooltip (linked ? "On: this node follows the global attack, release, threshold and adapt. Click to give it its own."
                               : "Off: this node uses its own attack, release, threshold and adapt. Click to follow the global values again.");
    updateDetectionView();
    resized();
}

void TranscendEditor::updateDetectionView()
{
    auto& s = proc.apvts;
    const bool linked = s.getRawParameterValue (pointParam ("link"))->load() > 0.5f;
    const bool isSpec = shownEngine == pid::spectral;
    detection.node = selected();
    detection.placed = s.getRawParameterValue (pointParam ("on"))->load() > 0.5f;
    detection.linked = linked;
    detection.thresholdId = linked ? pid::thresh : pointParam ("thr");
    detection.boostColour = s.getRawParameterValue (pointParam ("aMode"))->load() > 0.5f;
    String det = "LEVEL";
    if (isSpec)
        det = s.getRawParameterValue (pointParam ("det"))->load() > 0.5f ? "FLUX" : "LEVEL";
    const bool on = s.getRawParameterValue (pointParam ("active"))->load() > 0.5f;
    detection.caption = "NODE " + String (selected() + 1) + "  DETECTION (" + det + ")" + (on ? "" : "  BYPASSED")
                      + "    rise above the body, dB";
}

void TranscendEditor::timerCallback()
{
    auto& s = proc.apvts;
    const int engine = (int) s.getRawParameterValue (pid::engine)->load();

    // rebuild when anything the panel depends on changed (also after undo / redo / automation)
    bool rebuild = engine != shownEngine;
    if (! rebuild)
        rebuild = (int) s.getRawParameterValue (pointParam ("aMode"))->load() != shownA
               || (int) s.getRawParameterValue (pointParam ("sMode"))->load() != shownS
               || (s.getRawParameterValue (pointParam ("link"))->load() > 0.5f ? 1 : 0) != shownLink;
    if (rebuild)
        rebuildPointPanel();

    // node buttons: bright = active, dim = bypassed, faint = not placed; filled = selected
    const auto& sk = lnf.skin();
    const auto lit = sk.button.getPerceivedBrightness() < 0.5f ? sk.lcdText : sk.cut;
    for (int i = 0; i < pointBtns.size(); ++i)
    {
        auto id = [&] (const char* p) { return engine == pid::spectral ? pid::snode (i, p) : pid::node (i, p); };
        const bool placed = s.getRawParameterValue (id ("on"))->load() > 0.5f;
        const bool on = s.getRawParameterValue (id ("active"))->load() > 0.5f;
        pointBtns[i]->setColour (TextButton::textColourOffId, ! placed ? sk.buttonText.withAlpha (0.3f) : (on ? lit : lit.withAlpha (0.4f)));
    }

    // the ACTIVE button: bypass / activate the selected node; ADD for an unplaced node
    {
        const bool placed = s.getRawParameterValue (pointParam ("on"))->load() > 0.5f;
        const bool on = placed && s.getRawParameterValue (pointParam ("active"))->load() > 0.5f;
        activeBtn.setButtonText (placed ? "ACTIVE" : "ADD");
        activeBtn.setTooltip (! placed ? "Place this node" : (on ? "Node active. Click to bypass it (keeps its settings)" : "Node bypassed. Click to activate it"));
        activeBtn.setToggleState (on, dontSendNotification);
    }

    // display selection may change from the display itself
    if (display.selectedNode != selected()) selectNode (display.selectedNode);
    updateDetectionView();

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
    globalB[0].setEnabled (engine != pid::spectral);
    globalB[0].setAlpha (engine != pid::spectral ? 1.0f : 0.4f);
}
