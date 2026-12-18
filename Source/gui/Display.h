#pragma once

#include "../PluginProcessor.h"
#include "LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

/**
    The central analyser: input/output spectrum plus an engine-specific editor.
      Nodes and Spectral nodes:
                 drag a handle (it keeps its grab point: no jump) left / right for its frequency
                 and up / down for its gain; hold Alt while dragging to move along one axis only
                 (+ boosts transients, - cuts them; clicks into 0 dB; Shift = fine), wheel = Q,
                 double-click empty space = add a node, double-click a node = remove it,
                 Alt/Option-click a node or click the power icon on its label = bypass / activate,
                 right-click a node = menu (active, cut / boost, remove).
      Threshold bands: one translucent band per node, behind its Q shape and fading with its
                 bell, from the region's body level to the threshold (below 0 dB it hangs into the
                 body). Drag anywhere on it (0.1 dB steps, Shift = fine); double-click its edge line
                 = default. A linked node's band moves the global threshold.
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

    int selectedNode = 0; // the main selected node: the panel shows it, its label stays up
    std::function<void (int)> onSelectNode;

    /** Multi-select: Cmd/Ctrl-click toggles a node, a rectangle dragged on empty space selects the
        nodes inside it; dragging a selected node moves them all (same interval, same dB), the wheel
        and the right-click menu act on all of them. The main node is always part of the selection. */
    bool isSelected (int i) const noexcept { return i >= 0 && (i == selectedNode || ((selMask >> i) & 1u) != 0); }
    int selectionSize() const;

    /** The right-click menu: which nodes it acts on (the clicked node, or the whole selection when the
        clicked node is part of it), and what each item does: one undo step for all of them. */
    enum MenuItem { menuActive = 1, menuGainZero = 2, menuRemove = 4 };
    std::vector<int> menuNodes (int clicked) const;
    void applyMenu (int clicked, int item);
    /** Back to one node after an engine switch or a node chosen in the panel; removed nodes leave the
        selection. Runs on every display frame. */
    void syncSelection();

    /** Values on a node's label that can be typed into: double-click one, Enter / Esc, Tab = next. */
    enum Field { freqField = 0, qField = 1, gainField = 2, numFields = 3 };
    juce::Rectangle<float> labelField (int node, int field) const;
    bool isEditing() const noexcept { return editNode >= 0; }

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
    juce::Point<float> handlePos (int i) const;
    float gainForY (float y) const;
    juce::Rectangle<float> labelBox (int i) const;
    juce::Rectangle<float> powerRect (int i) const { return labelBox (i).removeFromLeft (20.0f); }
    void toggleActive (int i);
    void showNodeMenu (int i);
    float specGainAt (float f) const;

    int hitNode (juce::Point<float>) const;

    // threshold bars
    juce::String thrId (int i) const { return pv (nid (i, "link")) > 0.5f ? pid::thresh : nid (i, "thr"); }
    juce::Range<float> nodeSpan (int i) const; // x range of the node's region (half-height width)
    float barY (int i, float thrDb) const;
    /** The threshold band of node i: between the region's body level and the threshold, as far as the bell reaches. */
    struct Band { float f0 = 1000.0f, q = 1.0f, x0 = 0.0f, x1 = 0.0f, thr = 0.0f, yThr = 0.0f, top = 0.0f, bottom = 0.0f; };
    Band thresholdBand (int i) const;
    int hitThreshold (juce::Point<float>) const;
    void paintThresholds (juce::Graphics&);

    void paintGrid (juce::Graphics&);
    void paintSpectrum (juce::Graphics&);
    void paintNodes (juce::Graphics&, bool spectral);
    void paintSpectral (juce::Graphics&);

    TranscendProcessor& proc;
    juce::Rectangle<float> plot;

    static constexpr int fftOrder = 13, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::blackmanHarris };
    std::vector<float> fftData, specIn, specOut; // smoothed dB per display column
    std::array<float, pid::numNodes> nodeGainDisp {};
    std::array<float, tr::SpectralEngine::displayPoints> specGainDisp {};

    enum class Drag { none, node, threshold, lasso };
    Drag drag = Drag::none;
    int dragIndex = -1, hoverNode = -1, hoverThr = -1;
    int labelNode = -1; // a node whose details show because the mouse is on it (or on its label)
    float dragStartDb = 0.0f, dragStartY = 0.0f;
    std::array<float, pid::numNodes> bodyDisp {}; // the body level of each node's region, display dB
    juce::String dragParam;
    juce::Point<float> hoverPos;

    // typing values on a node's label
    struct FieldEditor : juce::TextEditor
    {
        std::function<void (bool forward)> onTab;
        bool keyPressed (const juce::KeyPress& k) override
        {
            if (k.getKeyCode() == juce::KeyPress::tabKey && onTab) { onTab (! k.getModifiers().isShiftDown()); return true; }
            return juce::TextEditor::keyPressed (k);
        }
    };
    FieldEditor fieldEditor;
    int editNode = -1, editField = 0;
    juce::String fieldParam (int node, int field) const;
    juce::String fieldText (int node, int field) const;
    void startEdit (int node, int field);
    void finishEdit (bool commit);
    float dragStartNorm = 0.0f, dragStartX = 0.0f, dragStartGain = 0.0f, dragStartGainY = 0.0f;
    // node drags: the grab point stays where it was clicked (no jump); Shift = fine; Alt held
    // while dragging = move along one axis only (the one moved most), the other keeps its start value
    juce::Point<float> grabOffset, dragOrigin;
    float originFreq = 1000.0f, originGain = 0.0f;
    std::array<float, pid::numNodes> groupFreq {}, groupGain {}; // every selected node at the start of a drag
    unsigned selMask = 0, lassoBase = 0;
    int lastSelected = 0, lastEngine = -1;
    juce::Point<float> lassoStart;
    juce::Rectangle<float> lassoRect;
    void selectOnly (int i) { selMask = 0; selectedNode = lastSelected = i; }
    bool lastFine = false;
    std::unique_ptr<UndoHistory::Group> dragGroup; // a node drag moves frequency and gain: one undo step
};
