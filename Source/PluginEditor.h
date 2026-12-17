#pragma once

#include "PluginProcessor.h"
#include "gui/Display.h"
#include "gui/LookAndFeel.h"

/** A slider that clicks into a value (e.g. 0 dB) when turned close to it. */
struct SnapSlider : juce::Slider
{
    double snapTo = 0.0, snapWithin = 0.0; // snapWithin 0 = no snapping
    double snapValue (double attempted, DragMode) override
    {
        return snapWithin > 0.0 && std::abs (attempted - snapTo) < snapWithin ? snapTo : attempted;
    }
};

/** Rotary knob with a printed title and an editable value readout. */
struct Knob : juce::Component
{
    Knob();
    void bind (juce::AudioProcessorValueTreeState&, const juce::String& id, const juce::String& title,
               const char* accent = "cut", double snapZeroWithin = 0.0);
    void unbind();
    void resized() override;

    juce::Label title;
    SnapSlider slider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
};

/** Row of buttons for a choice/int parameter (one lit at a time). */
struct Segment : juce::Component
{
    Segment (std::vector<std::pair<juce::String, float>> items);
    void bind (juce::AudioProcessorValueTreeState&, const juce::String& id);
    void unbind();
    void resized() override;

    std::vector<std::pair<juce::String, float>> items;
    juce::OwnedArray<juce::TextButton> buttons;
    std::unique_ptr<juce::ParameterAttachment> att;
};

/** A typed value for a parameter (no knob): click, type, Enter. */
struct ValueBox : juce::Component
{
    ValueBox();
    void bind (juce::AudioProcessorValueTreeState&, const juce::String& id);
    void resized() override { label.setBounds (getLocalBounds()); }

    juce::Label label;
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> att;
};

/** Small square button with a drawn undo / redo arrow. */
struct UndoRedoButton : juce::Button
{
    explicit UndoRedoButton (bool isRedo);
    void paintButton (juce::Graphics&, bool over, bool down) override;
    const bool redo;
};

class TranscendEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit TranscendEditor (TranscendProcessor&);
    ~TranscendEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    static constexpr int baseW = 1180, baseH = 820;

    void timerCallback() override;
    void rebuildPointPanel();
    void selectNode (int);
    void applySkin (int index, bool rememberAsDefault);
    void toggleLink();
    void toggleActive();
    void setWithGesture (const juce::String& id, float value);

    /** Parameter ID of the selected node of the engine in use. */
    juce::String pointParam (const char* name) const;
    int selected() const { return shownEngine == pid::spectral ? selSpec : selNode; }

    TranscendProcessor& proc;
    ui::LookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 700 };

    struct Content : juce::Component
    {
        void paint (juce::Graphics&) override;
        juce::Rectangle<int> pointPanel, dynPanel;
    } content;

    Display display;

    // header
    Segment engineSel { { { "SPECTRAL", 0.0f }, { "NODES", 1.0f } } };
    UndoRedoButton undoBtn { false }, redoBtn { true };
    juce::ComboBox skinBox, osBox, resBox;
    juce::TextButton scBtn { "SIDECHAIN" }, deltaBtn { "DELTA" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> osAtt, resAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> scAtt, deltaAtt;

    // node panel
    juce::Label pointTitle, gainLabel, detLabel;
    ValueBox gainBox;
    juce::OwnedArray<juce::TextButton> pointBtns;
    juce::TextButton activeBtn { "ACTIVE" }, linkBtn { "LINK TO GLOBAL" };
    Segment detSel { { { "LEVEL", 0.0f }, { "FLUX", 1.0f } } };
    // row A: frequency, Q, (focus); row B: attack time, release time, threshold, (adapt).
    // Focus and Adapt are hidden while pid::adaptAndFocus is false.
    std::array<Knob, 3> rowA;
    std::array<Knob, 4> rowB;

    // global panel: row A attack time, release, threshold, adapt; row B lookahead, mix, output
    std::array<Knob, 4> globalA;
    std::array<Knob, 3> globalB;

    int shownEngine = -1, selNode = 0, selSpec = 0, shownLink = -1;
    juce::String shownSkin;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TranscendEditor)
};
