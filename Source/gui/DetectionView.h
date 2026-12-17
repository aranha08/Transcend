#pragma once

#include "../PluginProcessor.h"
#include "LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

/**
    Scrolling view of the selected node's detection: how far the sound rises above
    its own body (dB) over the last few seconds, the threshold line (drag it; it moves
    in 0.1 dB steps, Shift = fine, double-click = default), the adaptive threshold
    (dashed) when Adapt is on, the detected transients (highlighted) and the gain
    the node applies (bars along the bottom).
*/
class DetectionView : public juce::Component, private juce::Timer
{
public:
    explicit DetectionView (TranscendProcessor&);
    ~DetectionView() override;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    // set by the editor
    int node = 0;
    bool placed = false, linked = true, boostColour = false;
    juce::String thresholdId, caption;

private:
    void timerCallback() override { repaint(); }
    juce::Rectangle<float> plotArea() const;
    float yForDb (float db) const;
    float dbForY (float y) const;
    juce::RangedAudioParameter* thresholdParam() const;

    TranscendProcessor& proc;
    bool dragging = false, hot = false;
    float dragStartDb = 0.0f, dragStartY = 0.0f;
    static constexpr float maxDb = 30.0f, seconds = 3.0f;
};
