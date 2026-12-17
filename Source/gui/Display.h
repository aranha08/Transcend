#pragma once

#include "../PluginProcessor.h"
#include "LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

/**
    The central analyser: input/output spectrum plus an engine-specific editor.
      Nodes and Spectral nodes:
                 drag a handle to set its exact frequency (Shift = fine), wheel = Q,
                 double-click empty space = add a node, double-click a node = remove it,
                 Alt/Option-click a node or click the power icon on its label = bypass / activate,
                 right-click a node = menu (active, cut / boost, remove).
      Multiband: drag crossover lines, click a band to select it.
      Spectral:  also drag the left/right edges of the range layer; clicking one selects the range.
*/
class Display : public juce::Component, private juce::Timer
{
public:
    explicit Display (TranscendProcessor&);
    ~Display() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseExit (const juce::MouseEvent&) override;

    int selectedNode = 0, selectedBand = 0; // selectedNode -1 = the Spectral range layer
    std::function<void (int)> onSelectNode, onSelectBand;

private:
    void timerCallback() override;

    // coordinate helpers
    float xForFreq (float f) const;
    float freqForX (float x) const;
    float yForGain (float db) const;
    float yForSpec (float db) const;

    juce::RangedAudioParameter* param (const juce::String& id) const { return proc.apvts.getParameter (id); }
    float pv (const juce::String& id) const { return proc.apvts.getRawParameterValue (id)->load(); }
    void setParam (const juce::String& id, float value);

    // nodes of the current engine (Nodes engine or Spectral engine)
    juce::String nid (int i, const char* p) const;
    bool placed (int i) const { return pv (nid (i, "on")) > 0.5f; }
    bool active (int i) const { return pv (nid (i, "active")) > 0.5f; }
    bool labelShown (int i) const;
    juce::Rectangle<float> labelBox (int i) const;
    juce::Rectangle<float> powerRect (int i) const { return labelBox (i).removeFromLeft (20.0f); }
    void toggleActive (int i);
    void showNodeMenu (int i);
    float specGainAt (float f) const;

    int hitNode (juce::Point<float>) const;
    int hitCrossover (juce::Point<float>) const;
    int hitSpecEdge (juce::Point<float>) const; // 0 low, 1 high
    int bandAt (float x) const;

    void paintGrid (juce::Graphics&);
    void paintSpectrum (juce::Graphics&);
    void paintNodes (juce::Graphics&, bool spectral);
    void paintBands (juce::Graphics&);
    void paintSpectral (juce::Graphics&);

    TranscendProcessor& proc;
    juce::Rectangle<float> plot;

    static constexpr int fftOrder = 13, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::blackmanHarris };
    std::vector<float> fftData, specIn, specOut; // smoothed dB per display column
    std::array<float, pid::numNodes> nodeGainDisp {};
    std::array<float, pid::maxBands> bandGainDisp {};
    std::array<float, tr::SpectralEngine::displayPoints> specGainDisp {};

    enum class Drag { none, node, crossover, specEdge };
    Drag drag = Drag::none;
    int dragIndex = -1, hoverNode = -1, hoverCrossover = -1, hoverEdge = -1;
    juce::String dragParam;
    juce::Point<float> hoverPos;
    float dragStartNorm = 0.0f, dragStartX = 0.0f;
};
