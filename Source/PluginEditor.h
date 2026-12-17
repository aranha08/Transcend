#pragma once

#include "PluginProcessor.h"
#include "gui/Display.h"
#include "gui/LookAndFeel.h"

/** Rotary knob with a printed title and an editable amber value readout. */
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
    void setAccent (juce::Colour c);

    std::vector<std::pair<juce::String, float>> items;
    juce::OwnedArray<juce::TextButton> buttons;
    std::unique_ptr<juce::ParameterAttachment> att;
};

class TranscendEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit TranscendEditor (TranscendProcessor&);
    ~TranscendEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    static constexpr int baseW = 1060, baseH = 690;

    void timerCallback() override;
    void rebuildPointPanel();
    void selectNode (int);
    void selectBand (int);

    TranscendProcessor& proc;
    ui::LookAndFeel lnf;

    struct Content : juce::Component
    {
        void paint (juce::Graphics&) override;
        juce::Rectangle<int> pointPanel, dynPanel;
    } content;

    Display display;

    // header
    Segment engineSel { { { "SPECTRAL", 0.0f }, { "NODES", 1.0f }, { "MULTIBAND", 2.0f } } };
    juce::ComboBox osBox;
    juce::TextButton scBtn { "SIDECHAIN" }, deltaBtn { "DELTA" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> osAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> scAtt, deltaAtt;
    juce::Label osLabel;

    // point panel
    juce::Label pointTitle;
    juce::OwnedArray<juce::TextButton> pointBtns;
    juce::TextButton onBtn { "ON" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> onAtt;
    Segment modeSel { { { "CUT", 0.0f }, { "BOOST", 1.0f }, { "BOTH", 2.0f } } };
    Segment bandCount { { { "2", 2.0f }, { "3", 3.0f }, { "4", 4.0f }, { "5", 5.0f }, { "6", 6.0f } } };
    juce::Label bandCountLabel, resLabel;
    juce::ComboBox resBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> resAtt;
    std::array<Knob, 4> pointKnobs;

    // dynamics panel
    std::array<Knob, 5> dynKnobs;

    int shownEngine = -1, selNode = 0, selBand = 0, shownBands = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TranscendEditor)
};
