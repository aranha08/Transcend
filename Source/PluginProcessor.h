#pragma once

#include "Parameters.h"
#include "UndoHistory.h"
#include "dsp/MultibandEngine.h"
#include "dsp/NodeEngine.h"
#include "dsp/Oversampler.h"
#include "dsp/SpectralEngine.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

/** Lock-free tap the GUI analyser reads from (mono sum). */
struct AnalyserTap
{
    static constexpr int size = 8192;
    std::array<float, size> data {};
    std::atomic<int> write { 0 };

    void push (const float* const* ch, int numCh, int n) noexcept
    {
        int w = write.load (std::memory_order_relaxed);
        const float scale = numCh > 1 ? 0.5f : 1.0f;
        for (int i = 0; i < n; ++i)
        {
            float v = 0.0f;
            for (int c = 0; c < numCh; ++c) v += ch[c][i];
            data[(size_t) w] = v * scale;
            w = (w + 1) & (size - 1);
        }
        write.store (w, std::memory_order_release);
    }

    /** Copies the most recent `n` samples (n <= size). */
    void read (float* dest, int n) const noexcept
    {
        const int w = write.load (std::memory_order_acquire);
        for (int i = 0; i < n; ++i)
            dest[i] = data[(size_t) ((w - n + i) & (size - 1))];
    }
};

class TranscendProcessor : public juce::AudioProcessor
{
public:
    TranscendProcessor();
    ~TranscendProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Transcend"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    UndoHistory undo { *this }; // must come after apvts, which creates the parameters

    // ---- GUI data (read-only from the message thread)
    AnalyserTap tapIn, tapOut;
    std::array<std::atomic<float>, pid::numNodes> nodeMeter {};
    std::array<std::atomic<float>, pid::maxBands> bandMeter {};
    std::atomic<double> currentRate { 48000.0 };
    std::atomic<bool> sidechainConnected { false };
    std::atomic<int> activeEngine { pid::nodes };
    tr::SpectralEngine spectral;

private:
    static constexpr int numOs = 4; // 1x, 2x, 4x, 8x

    /** Parameter pointers are cached once: no string building or lookups on the audio thread. */
    struct Cached
    {
        std::atomic<float>* engine, *mode, *cut, *boost, *speed, *sens, *look, *mix, *delta, *output,
            *sidechain, *oversampling, *resolution, *specLow, *specHigh, *specOn, *numBands;
        /** One set of node parameters (the Nodes engine's or the Spectral engine's). */
        struct NodeSet { std::array<std::atomic<float>*, pid::numNodes> on, active, freq, q, mode, cut, boost, link, speed, sens; };
        NodeSet n, sn;
        std::array<std::atomic<float>*, pid::maxBands> bMode, bCut, bBoost, bLink, bSpeed, bSens;
        std::array<std::atomic<float>*, pid::maxBands - 1> xo;
    } prm;
    static float v (const std::atomic<float>* p) noexcept { return p->load (std::memory_order_relaxed); }
    void updateEngines (int engine, int osIndex);
    tr::NodeParams nodeParams (const Cached::NodeSet&, int i, const tr::Dynamics& global) const noexcept;
    int computeLatency (int engine, int osIndex) const;

    std::array<tr::NodeEngine, numOs> nodeEng;
    std::array<tr::MultibandEngine, numOs> bandEng;
    std::array<tr::Oversampler, numOs> os, osSide;

    juce::AudioBuffer<float> dry, side;
    tr::DelayLine dryDelay;
    juce::SmoothedValue<float> mixSm, outSm;

    double rate = 48000.0;
    int maxBlock = 512, lastEngine = -1, lastOs = -1, lastRes = -1, lastLatency = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TranscendProcessor)
};
