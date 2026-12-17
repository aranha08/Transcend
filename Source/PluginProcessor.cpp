#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <map>

TranscendProcessor::TranscendProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), false)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    auto g = [this] (const juce::String& id) { return apvts.getRawParameterValue (id); };
    prm.engine = g (pid::engine);
    prm.attack = g (pid::attack); prm.release = g (pid::release); prm.thresh = g (pid::thresh); prm.adapt = g (pid::adapt);
    prm.look = g (pid::look); prm.mix = g (pid::mix);
    prm.delta = g (pid::delta); prm.output = g (pid::output); prm.sidechain = g (pid::sidechain);
    prm.oversampling = g (pid::oversampling); prm.resolution = g (pid::resolution);
    auto nodeSet = [&] (Cached::NodeSet& set, std::function<juce::String (int, const char*)> id)
    {
        for (size_t i = 0; i < (size_t) pid::numNodes; ++i)
        {
            const int k = (int) i;
            set.on[i] = g (id (k, "on"));       set.active[i] = g (id (k, "active"));
            set.freq[i] = g (id (k, "freq"));   set.q[i] = g (id (k, "q"));
            set.gain[i] = g (id (k, "gain"));
            set.link[i] = g (id (k, "link"));   set.att[i] = g (id (k, "att"));
            set.rel[i] = g (id (k, "rel"));     set.thr[i] = g (id (k, "thr"));
            set.adapt[i] = g (id (k, "adapt"));
            set.det[i] = g (id (k, "det"));     set.focus[i] = g (id (k, "focus")); // null for the Nodes engine
        }
    };
    nodeSet (prm.n, pid::node);
    nodeSet (prm.sn, pid::snode);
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
    p.gainDb = v (set.gain[k]);
    // a linked node follows the global attack / release, threshold and adapt
    p.dyn = v (set.link[k]) > 0.5f ? global
                                   : tr::Dynamics { v (set.att[k]), v (set.rel[k]), v (set.thr[k]), v (set.adapt[k]) * 0.01f };
    if (! pid::adaptAndFocus) p.dyn.adapt = 0.0f;
    p.detector = v (set.det[k]) > 0.5f ? tr::DetectorType::Flux : tr::DetectorType::Level;
    p.focus = pid::adaptAndFocus ? v (set.focus[k]) * 0.01f : 0.0f;
    return p;
}

void TranscendProcessor::updateEngines (int engine, int osIndex)
{
    const tr::Dynamics global { v (prm.attack), v (prm.release), v (prm.thresh), pid::adaptAndFocus ? v (prm.adapt) * 0.01f : 0.0f };
    const int lookBase = (int) std::lround (v (prm.look) * 0.001 * rate);

    if (engine == pid::spectral)
    {
        const int res = (int) v (prm.resolution);
        if (res != lastRes)
        {
            spectral.setOrder (spectralOrder (res, rate));
            lastRes = res;
        }
        for (int i = 0; i < pid::numNodes; ++i)
            spectral.setNode (i, nodeParams (prm.sn, i, global));
    }
    else
    {
        auto& e = nodeEng[(size_t) osIndex];
        e.setLookahead (lookBase << osIndex);
        for (int i = 0; i < pid::numNodes; ++i)
        {
            auto p = nodeParams (prm.n, i, global);
            p.detector = tr::DetectorType::Level; // the Nodes engine always detects by level (zero latency)
            e.setNode (i, p);
        }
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

    // A NaN or infinite sample from the host (a crashed plugin earlier in the chain, a buggy
    // host) would poison filter and detector states for good. Replace it with silence first.
    for (int c = 0; c < buffer.getNumChannels(); ++c)
    {
        auto* d = buffer.getWritePointer (c);
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (d[i])) d[i] = 0.0f;
    }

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
        if (osIndex > 0) { os[(size_t) osIndex].reset(); osSide[(size_t) osIndex].reset(); }
        if (engine == pid::spectral) lastRes = -1;
        lastEngine = engine;
        lastOs = osIndex;
    }
    activeEngine = engine;
    activeOs = osIndex;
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
            nodeEng[(size_t) osIndex].process (hiIo, useSide ? sidePtr : nullptr, numCh, upN);
            o.down (io, n, numCh);
        }
        else
        {
            nodeEng[0].process (io, useSide ? sidePtr : nullptr, numCh, n);
        }
    }

    // ---- meters
    for (int i = 0; i < pid::numNodes; ++i)
        nodeMeter[(size_t) i].store (nodeEng[(size_t) osIndex].meter[(size_t) i].load (std::memory_order_relaxed), std::memory_order_relaxed);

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
    auto state = apvts.copyState();
    state.setProperty ("version", pid::stateVersion, nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, dest);
}

void TranscendProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto state = juce::ValueTree::fromXml (*xml);
            migrateState (state);
            apvts.replaceState (state);
        }
}

void TranscendProcessor::migrateState (juce::ValueTree& state)
{
    if ((int) state.getProperty ("version", 1) >= pid::stateVersion)
        return;

    // 1.0 (and 1.1 development) sessions: PARAM children with "id" / "value"
    std::map<juce::String, float> old;
    for (auto c : state)
        if (c.hasProperty ("id"))
            old[c.getProperty ("id").toString()] = (float) c.getProperty ("value");
    auto has = [&] (const juce::String& id) { return old.count (id) > 0; };
    auto get = [&] (const juce::String& id, float def) { return has (id) ? old[id] : def; };
    auto put = [&] (const juce::String& id, float value)
    {
        auto c = state.getChildWithProperty ("id", id);
        if (! c.isValid())
        {
            c = juce::ValueTree ("PARAM");
            c.setProperty ("id", id, nullptr);
            state.appendChild (c, nullptr);
        }
        c.setProperty ("value", value, nullptr);
    };
    // Sensitivity (0..100 %) set a threshold from 12 dB down to 1 dB; Speed was how long a transient was treated
    auto thrFromSens = [] (float sens) { return 1.0f + (1.0f - juce::jlimit (0.0f, 100.0f, sens) * 0.01f) * 11.0f; };
    auto relFromSpeed = [] (float speed) { return juce::jlimit (5.0f, 1000.0f, speed * 2.0f); };

    put (pid::engine, get (pid::engine, 0.0f) >= 1.0f ? 1.0f : 0.0f); // Multiband (2) becomes Nodes
    if (has ("speed")) put (pid::release, relFromSpeed (old["speed"]));
    if (has ("sensitivity")) put (pid::thresh, thrFromSens (old["sensitivity"]));

    for (int i = 0; i < pid::numNodes; ++i)
    {
        auto id = [i] (const char* p) { return pid::node (i, p); };
        if (! has (id ("mode"))) continue;
        const bool boost = old[id ("mode")] >= 1.0f; // 1.0 "Both" (2) becomes Boost
        put (id ("gain"), boost ? get (id ("boost"), 0.0f) : -get (id ("cut"), 0.0f));
        if (has (id ("speed"))) put (id ("rel"), relFromSpeed (old[id ("speed")]));
        if (has (id ("sens"))) put (id ("thr"), thrFromSens (old[id ("sens")]));
    }
    state.setProperty ("version", pid::stateVersion, nullptr);
}

juce::AudioProcessorEditor* TranscendProcessor::createEditor() { return new TranscendEditor (*this); }

#if JucePlugin_Build_VST3 || JucePlugin_Build_AU || JucePlugin_Build_VST || JucePlugin_Build_Standalone
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TranscendProcessor(); }
#endif
