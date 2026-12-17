// Transcend - undo / redo for parameter edits made in the plugin's own UI.
//
// Every gesture (knob drag, button press, display drag, typed value) becomes one
// undo step. Host automation playback is never recorded, because it doesn't come
// with gestures. Repeated small edits of the same control in quick succession
// (mouse wheel, arrow keys) are merged into one step.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <map>

class UndoHistory : private juce::AudioProcessorParameter::Listener
{
public:
    explicit UndoHistory (juce::AudioProcessor& p) : params (p.getParameters())
    {
        for (auto* prm : params)
            prm->addListener (this);
    }

    ~UndoHistory() override
    {
        for (auto* prm : params)
            prm->removeListener (this);
    }

    bool undo() { return apply ([this] { return manager.undo(); }); }
    bool redo() { return apply ([this] { return manager.redo(); }); }
    bool canUndo() const { return manager.canUndo(); }
    bool canRedo() const { return manager.canRedo(); }
    juce::String undoName() const { return manager.getUndoDescription(); }
    juce::String redoName() const { return manager.getRedoDescription(); }
    void clear() { manager.clearUndoHistory(); }

    /** Every gesture made while a Group exists becomes part of one single undo step. */
    struct Group
    {
        Group (UndoHistory& h, const juce::String& name) : history (h)
        {
            if (history.groupDepth++ == 0)
                history.manager.beginNewTransaction (name);
        }
        ~Group() { --history.groupDepth; history.lastIndex = -1; }
        UndoHistory& history;
        JUCE_DECLARE_NON_COPYABLE (Group)
    };

private:
    struct SetParam : juce::UndoableAction
    {
        SetParam (UndoHistory& h, juce::AudioProcessorParameter& p, float from, float to)
            : history (h), param (p), before (from), after (to) {}

        bool perform() override { set (after); return true; }
        bool undo() override { set (before); return true; }
        int getSizeInUnits() override { return 1; }

        juce::UndoableAction* createCoalescedAction (juce::UndoableAction* next) override
        {
            if (auto* n = dynamic_cast<SetParam*> (next))
                if (&n->param == &param)
                    return new SetParam (history, param, before, n->after);
            return nullptr;
        }

        void set (float v)
        {
            if (param.getValue() == v)
                return;
            // the gesture lets hosts in touch / latch mode record the change; ignored by our listener
            const juce::ScopedValueSetter<bool> svs (history.applying, true);
            param.beginChangeGesture();
            param.setValueNotifyingHost (v);
            param.endChangeGesture();
        }

        UndoHistory& history;
        juce::AudioProcessorParameter& param;
        float before, after;
    };

    template <typename Fn>
    bool apply (Fn&& fn)
    {
        open.clear();
        lastIndex = -1;
        return fn();
    }

    void parameterValueChanged (int, float) override {}

    void parameterGestureChanged (int index, bool starting) override
    {
        // only gestures from the UI (message thread) are recorded
        if (applying || ! juce::MessageManager::existsAndIsCurrentThread())
            return;
        if (! juce::isPositiveAndBelow (index, params.size()))
            return;
        auto* p = params[index];
        const auto now = juce::Time::getMillisecondCounter();

        if (starting)
        {
            if (open.empty() && groupDepth == 0)
            {
                // quick repeats on the same control merge into the previous step
                const bool merge = index == lastIndex && now - lastEnd < mergeMs;
                if (! merge)
                    manager.beginNewTransaction (p->getName (64));
            }
            open[index] = p->getValue();
            return;
        }

        const auto it = open.find (index);
        if (it == open.end())
            return;
        const float before = it->second, after = p->getValue();
        open.erase (it);
        lastIndex = index;
        lastEnd = now;
        if (before != after)
            manager.perform (new SetParam (*this, *p, before, after));
    }

    static constexpr juce::uint32 mergeMs = 600;

    juce::Array<juce::AudioProcessorParameter*> params;
    juce::UndoManager manager { 30000, 200 };
    std::map<int, float> open; // parameters with a gesture in progress -> value at its start
    int groupDepth = 0, lastIndex = -1;
    juce::uint32 lastEnd = 0;
    bool applying = false;

    JUCE_DECLARE_NON_COPYABLE (UndoHistory)
};
