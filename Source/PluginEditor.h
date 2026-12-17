#pragma once

#include "PluginProcessor.h"
#include "gui/Display.h"
#include "gui/LookAndFeel.h"

/** Rotary knob with a printed title and an editable value readout. */
struct Knob : juce::Component
{
    Knob();
    void bind (juce::AudioProcessorValueTreeState&, const juce::String& id, const juce::String& title, const char* accent = "cut");
    void unbind();
    void resized() override;

    juce::Label title;
    juce::Slider slider;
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
    static constexpr int baseW = 1060, baseH = 690;

    void timerCallback() override;
    void rebuildPointPanel();
    void selectNode (int);
    void selectBand (int);
    void applySkin (int index, bool rememberAsDefault);
    void toggleLink();
    void toggleActive();
    void setWithGesture (const juce::String& id, float value);

    /** Parameter ID of the selected node / band (empty when the Spectral range layer is selected). */
    juce::String pointParam (const char* name) const;
    bool rangeSelected() const { return shownEngine == pid::spectral && selSpec < 0; }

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
    Segment engineSel { { { "SPECTRAL", 0.0f }, { "NODES", 1.0f }, { "MULTIBAND", 2.0f } } };
    UndoRedoButton undoBtn { false }, redoBtn { true };
    juce::ComboBox skinBox, osBox;
    juce::TextButton scBtn { "SIDECHAIN" }, deltaBtn { "DELTA" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> osAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> scAtt, deltaAtt;

    // point panel (selected node / band, or the spectral settings)
    juce::Label pointTitle;
    juce::OwnedArray<juce::TextButton> pointBtns;
    juce::TextButton rangeBtn { "RANGE" }, activeBtn { "ACTIVE" }, linkBtn { "LINK TO GLOBAL" };
    Segment modeSel { { { "CUT", 0.0f }, { "BOOST", 1.0f } } };
    Segment bandCount { { { "2", 2.0f }, { "3", 3.0f }, { "4", 4.0f }, { "5", 5.0f }, { "6", 6.0f } } };
    juce::Label bandCountLabel, resLabel, spectralHint;
    juce::ComboBox resBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> resAtt;
    std::array<Knob, 5> pointKnobs; // location, location, amount, speed, sensitivity

    // global panel
    std::array<Knob, 5> dynKnobs;

    int shownEngine = -1, selNode = 0, selBand = 0, shownBands = -1, shownMode = -1, shownLink = -1;
    int selSpec = -1; // Spectral engine: -1 = the range layer, 0..7 = a node
    juce::String shownSkin;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TranscendEditor)
};
