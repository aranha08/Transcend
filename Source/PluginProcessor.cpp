#include "PluginProcessor.h"
#include "PluginEditor.h"

TranscendProcessor::TranscendProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    auto g = [this] (const juce::String& id) { auto* p = apvts.getRawParameterValue (id); jassert (p != nullptr); return p; };
    prm.engine = g (pid::engine); prm.mode = g (pid::mode); prm.cut = g (pid::cut); prm.boost = g (pid::boost);
    prm.speed = g (pid::speed); prm.sens = g (pid::sens); prm.look = g (pid::look); prm.mix = g (pid::mix);
    prm.delta = g (pid::delta); prm.output = g (pid::output); prm.sidechain = g (pid::sidechain);
    prm.oversampling = g (pid::oversampling); prm.resolution = g (pid::resolution);
    prm.specLow = g (pid::specLow); prm.specHigh = g (pid::specHigh); prm.numBands = g (pid::numBands);
    prm.specOn = g (pid::specOn);
    auto nodeSet = [&] (Cached::NodeSet& set, std::function<juce::String (int, const char*)> id)
    {
        for (size_t i = 0; i < (size_t) pid::numNodes; ++i)
        {
            const int k = (int) i;
            set.on[i] = g (id (k, "on"));       set.active[i] = g (id (k, "active"));
            set.freq[i] = g (id (k, "freq"));   set.q[i] = g (id (k, "q"));
            set.mode[i] = g (id (k, "mode"));   set.cut[i] = g (id (k, "cut"));
            set.boost[i] = g (id (k, "boost")); set.link[i] = g (id (k, "link"));
            set.speed[i] = g (id (k, "speed")); set.sens[i] = g (id (k, "sens"));
        }
    };
    nodeSet (prm.n, pid::node);
    nodeSet (prm.sn, pid::snode);
    for (int i = 0; i < pid::maxBands; ++i)
    {
        prm.bMode[(size_t) i] = g (pid::band (i, "mode")); prm.bCut[(size_t) i] = g (pid::band (i, "cut"));
        prm.bBoost[(size_t) i] = g (pid::band (i, "boost"));
        prm.bLink[(size_t) i] = g (pid::band (i, "link")); prm.bSpeed[(size_t) i] = g (pid::band (i, "speed"));
        prm.bSens[(size_t) i] = g (pid::band (i, "sens"));
    }
    for (int i = 0; i < pid::maxBands - 1; ++i)
        prm.xo[(size_t) i] = g (pid::xover (i));
}

bool TranscendProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto in = l.getMainInputChannelSet(), out = l.getMainOutputChannelSet();
    if (in != out) return false;
    if (in != juce::AudioChannelSet::mono() && in != juce::AudioChannelSet::stereo()) return false;
    if (l.inputBuses.size() > 1)
    {
        const auto sc = l.inputBuses[1];
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void TranscendProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    rate = sampleRate;
    maxBlock = std::max (1, samplesPerBlock);
    currentRate = rate;

    const int maxLookBase = (int) std::ceil (0.005 * rate) + 1;
    spectral.prepare (rate);
    for (int i = 0; i < numOs; ++i)
    {
        const int f = 1 << i;
        nodeEng[(size_t) i].prepare (rate * f, maxLookBase * f, f);
        bandEng[(size_t) i].prepare (rate * f, maxLookBase * f, f);
        if (i > 0)
        {
            os[(size_t) i].prepare (2, i, maxBlock);
            osSide[(size_t) i].prepare (2, i, maxBlock);
        }
    }

    dry.setSize (2, maxBlock);
    side.setSize (2, maxBlock);
    dryDelay.prepare (2, 8192 + maxLookBase + 512);

    mixSm.reset (rate, 0.03);
    outSm.reset (rate, 0.03);
    mixSm.setCurrentAndTargetValue (v (prm.mix) * 0.01f);
    outSm.setCurrentAndTargetValue (juce::Decibels::decibelsToGain (v (prm.output)));

    lastEngine = lastOs = lastRes = lastLatency = -1;
    updateEngines ((int) v (prm.engine), (int) v (prm.oversampling));
    const int lat = computeLatency ((int) v (prm.engine), (int) v (prm.oversampling));
    setLatencySamples (lat);
    lastLatency = lat;
}

static int spectralOrder (int resIndex, double rate)
{
    // keep the same time/frequency resolution at high sample rates
    int order = 8 + resIndex + (rate > 60000.0 ? 1 : 0) + (rate > 120000.0 ? 1 : 0);
    return std::clamp (order, tr::SpectralEngine::minOrder, tr::SpectralEngine::maxOrder);
}

int TranscendProcessor::computeLatency (int engine, int osIndex) const
{
    if (engine == pid::spectral)
        return 1 << spectralOrder ((int) v (prm.resolution), rate);

    const int look = (int) std::lround (v (prm.look) * 0.001 * rate);
    const int osLat = osIndex > 0 ? os[(size_t) osIndex].getLatency() : 0;
    return look + osLat;
}

tr::NodeParams TranscendProcessor::nodeParams (const Cached::NodeSet& set, int i, const tr::Dynamics& global) const noexcept
{
    const auto k = (size_t) i;
    tr::NodeParams p;
    p.on = v (set.on[k]) > 0.5f && v (set.active[k]) > 0.5f; // placed and not bypassed
    p.freq = v (set.freq[k]);
    p.q = v (set.q[k]);
    p.shape = { (tr::Mode) (int) v (set.mode[k]), v (set.cut[k]), v (set.boost[k]) };
    // a linked node follows the global Speed and Sensitivity, otherwise it uses its own
    p.dyn = v (set.link[k]) > 0.5f ? global : tr::Dynamics { v (set.speed[k]), v (set.sens[k]) * 0.01f };
    return p;
}

void TranscendProcessor::updateEngines (int engine, int osIndex)
{
    const float speed = v (prm.speed);
    const float sens = v (prm.sens) * 0.01f;
    // a linked node / band follows the global Speed and Sensitivity, otherwise it uses its own
    auto dyn = [&] (const std::atomic<float>* link, const std::atomic<float>* sp, const std::atomic<float>* se)
    {
        return v (link) > 0.5f ? tr::Dynamics { speed, sens } : tr::Dynamics { v (sp), v (se) * 0.01f };
    };
    const int lookBase = (int) std::lround (v (prm.look) * 0.001 * rate);

    if (engine == pid::spectral)
    {
        const int res = (int) v (prm.resolution);
        if (res != lastRes)
        {
            spectral.setOrder (spectralOrder (res, rate));
            lastRes = res;
        }
        tr::Shape sh { (tr::Mode) (int) v (prm.mode), v (prm.cut), v (prm.boost) };
        spectral.setRange (sh, v (prm.specOn) > 0.5f, v (prm.specLow), v (prm.specHigh));
        spectral.setGlobalDynamics (speed, sens);
        for (int i = 0; i < pid::numNodes; ++i)
            spectral.setNode (i, nodeParams (prm.sn, i, { speed, sens }));
    }
    else if (engine == pid::nodes)
    {
        auto& e = nodeEng[(size_t) osIndex];
        e.setLookahead (lookBase << osIndex);
        for (int i = 0; i < pid::numNodes; ++i)
            e.setNode (i, nodeParams (prm.n, i, { speed, sens }));
    }
    else
    {
        auto& e = bandEng[(size_t) osIndex];
        e.setLookahead (lookBase << osIndex);
        float xo[pid::maxBands - 1];
        tr::Shape sh[pid::maxBands];
        tr::Dynamics dy[pid::maxBands];
        for (int i = 0; i < pid::maxBands - 1; ++i) xo[i] = v (prm.xo[(size_t) i]);
        for (int i = 0; i < pid::maxBands; ++i)
        {
            sh[i] = { (tr::Mode) (int) v (prm.bMode[(size_t) i]), v (prm.bCut[(size_t) i]), v (prm.bBoost[(size_t) i]) };
            dy[i] = dyn (prm.bLink[(size_t) i], prm.bSpeed[(size_t) i], prm.bSens[(size_t) i]);
        }
        e.setBands ((int) v (prm.numBands), xo, sh, dy);
    }
}

void TranscendProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    auto main = getBusBuffer (buffer, true, 0);
    const int numCh = std::min (2, main.getNumChannels());
    const int n = main.getNumSamples();
    if (numCh == 0 || n == 0) return;

    for (int c = main.getNumChannels(); c < getTotalNumOutputChannels(); ++c)
        buffer.clear (c, 0, n);

    // large host blocks are split so oversampling buffers are never exceeded
    if (n > maxBlock)
    {
        for (int start = 0; start < n; start += maxBlock)
        {
            const int len = std::min (maxBlock, n - start);
            juce::AudioBuffer<float> sub (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, len);
            juce::MidiBuffer m;
            processBlock (sub, m);
        }
        return;
    }

    const int engine = (int) v (prm.engine);
    const int osIndex = engine == pid::spectral ? 0 : std::clamp ((int) v (prm.oversampling), 0, numOs - 1);

    if (engine != lastEngine || osIndex != lastOs)
    {
        // a fresh start avoids stale filter/detector state from an engine that sat idle
        nodeEng[(size_t) osIndex].reset();
        bandEng[(size_t) osIndex].reset();
        if (osIndex > 0) { os[(size_t) osIndex].reset(); osSide[(size_t) osIndex].reset(); }
        if (engine == pid::spectral) lastRes = -1;
        lastEngine = engine;
        lastOs = osIndex;
    }
    activeEngine = engine;
    updateEngines (engine, osIndex);

    const int latency = computeLatency (engine, osIndex);
    if (latency != lastLatency)
    {
        setLatencySamples (latency);
        dryDelay.reset();
        lastLatency = latency;
    }
    dryDelay.setDelay (latency);

    tapIn.push (main.getArrayOfReadPointers(), numCh, n);

    for (int c = 0; c < numCh; ++c)
        dry.copyFrom (c, 0, main, c, 0, n);

    // ---- sidechain
    const float* sidePtr[2] = { nullptr, nullptr };
    bool useSide = false;
    if (v (prm.sidechain) > 0.5f && getBusCount (true) > 1 && getBus (true, 1)->isEnabled())
    {
        auto sc = getBusBuffer (buffer, true, 1);
        if (sc.getNumChannels() > 0)
        {
            for (int c = 0; c < numCh; ++c)
                side.copyFrom (c, 0, sc, std::min (c, sc.getNumChannels() - 1), 0, n);
            useSide = true;
        }
    }
    sidechainConnected = getBusCount (true) > 1 && getBus (true, 1)->isEnabled();

    // ---- wet path
    if (engine == pid::spectral)
    {
        if (useSide) for (int c = 0; c < numCh; ++c) sidePtr[c] = side.getReadPointer (c);
        spectral.process (main.getArrayOfWritePointers(), useSide ? sidePtr : nullptr, numCh, n);
    }
    else
    {
        float* io[2] = { main.getWritePointer (0), numCh > 1 ? main.getWritePointer (1) : nullptr };
        int upN = n;
        if (useSide)
            for (int c = 0; c < numCh; ++c) sidePtr[c] = side.getReadPointer (c);

        if (osIndex > 0)
        {
            auto& o = os[(size_t) osIndex];
            float* const* hi = o.up (io, n, numCh);
            float* hiIo[2] = { hi[0], hi[1] };
            if (useSide)
            {
                float* const* hs = osSide[(size_t) osIndex].up (sidePtr, n, numCh);
                sidePtr[0] = hs[0]; sidePtr[1] = hs[1];
            }
            upN = n << osIndex;
            if (engine == pid::nodes)
                nodeEng[(size_t) osIndex].process (hiIo, useSide ? sidePtr : nullptr, numCh, upN);
            else
                bandEng[(size_t) osIndex].process (hiIo, useSide ? sidePtr : nullptr, numCh, upN);
            o.down (io, n, numCh);
        }
        else
        {
            if (engine == pid::nodes)
                nodeEng[0].process (io, useSide ? sidePtr : nullptr, numCh, n);
            else
                bandEng[0].process (io, useSide ? sidePtr : nullptr, numCh, n);
        }
    }

    // ---- meters
    for (int i = 0; i < pid::numNodes; ++i)
        nodeMeter[(size_t) i].store (nodeEng[(size_t) osIndex].meter[(size_t) i].load (std::memory_order_relaxed), std::memory_order_relaxed);
    for (int i = 0; i < pid::maxBands; ++i)
        bandMeter[(size_t) i].store (bandEng[(size_t) osIndex].meter[(size_t) i].load (std::memory_order_relaxed), std::memory_order_relaxed);

    // ---- dry alignment, mix, delta, output
    mixSm.setTargetValue (v (prm.mix) * 0.01f);
    outSm.setTargetValue (juce::Decibels::decibelsToGain (v (prm.output)));
    const bool delta = v (prm.delta) > 0.5f;

    float* out[2] = { main.getWritePointer (0), numCh > 1 ? main.getWritePointer (1) : nullptr };
    float* dr[2] = { dry.getWritePointer (0), dry.getWritePointer (1) };
    for (int i = 0; i < n; ++i)
    {
        const float m = mixSm.getNextValue();
        const float g = outSm.getNextValue();
        for (int c = 0; c < numCh; ++c)
        {
            const float d = dryDelay.process (c, dr[c][i]);
            const float w = out[c][i];
            out[c][i] = g * (delta ? m * (w - d) : d + m * (w - d));
        }
        dryDelay.advance();
    }

    tapOut.push (main.getArrayOfReadPointers(), numCh, n);
}

void TranscendProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, dest);
}

void TranscendProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* TranscendProcessor::createEditor() { return new TranscendEditor (*this); }

#if JucePlugin_Build_VST3 || JucePlugin_Build_AU || JucePlugin_Build_VST || JucePlugin_Build_Standalone
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TranscendProcessor(); }
#endif
