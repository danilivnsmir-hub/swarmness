#include "UndoHistory.h"

bool UndoHistory::Snapshot::operator== (const Snapshot& o) const
{
    if (values.size() != o.values.size() || files != o.files || presetName != o.presetName || sceneNames != o.sceneNames)
        return false;
    for (size_t i = 0; i < values.size(); ++i)
        if (std::abs (values[i] - o.values[i]) > 1.0e-6f)
            return false;
    return true;   // the scenes JSON follows the parameters: it is compared only by the steps that rebuild it
}

UndoHistory::UndoHistory (juce::AudioProcessor& p, Host h) : processor (p), host (std::move (h))
{
    for (auto* param : processor.getParameters())
        param->addListener (this);
}

UndoHistory::~UndoHistory()
{
    for (auto* param : processor.getParameters())
        param->removeListener (this);
}

void UndoHistory::setPerformanceParameters (const juce::StringArray& ids)
{
    performance.clear();
    const auto& params = processor.getParameters();
    for (int i = 0; i < params.size(); ++i)
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (params[i]))
            if (ids.contains (ranged->getParameterID()))
                performance.insert (i);
}

bool UndoHistory::recording() const
{
    return suppressed == 0 && juce::MessageManager::existsAndIsCurrentThread();
}

void UndoHistory::parameterGestureChanged (int index, bool starting)
{
    // gestures from another thread (a host, a control surface, MIDI) are not edits made here
    if (! recording() || transactionDepth > 0 || performance.count (index) > 0)
        return;
    if (starting)
    {
        if (openGestures++ == 0)
        {
            gestureBefore = host.capture();
            gestureLabel = processor.getParameters()[index]->getName (40).toUpperCase();
        }
        return;
    }
    if (openGestures == 0)
        return;
    if (--openGestures == 0)
        push (gestureBefore, host.capture(), gestureLabel, false, true);
}

UndoHistory::Transaction::Transaction (UndoHistory* h, const juce::String& label, bool rebuildsScenes) : history (h)
{
    if (history == nullptr || ! history->recording())
    {
        history = nullptr;
        return;
    }
    if (history->transactionDepth++ == 0)
    {
        history->transactionBefore = history->host.capture();
        history->transactionLabel = label;
        history->transactionScenes = rebuildsScenes;
    }
    else
        history->transactionScenes = history->transactionScenes || rebuildsScenes;
}

UndoHistory::Transaction::~Transaction()
{
    if (history != nullptr && --history->transactionDepth == 0)
        history->push (history->transactionBefore, history->host.capture(), history->transactionLabel, history->transactionScenes, false);
}

juce::String UndoHistory::describe (const Snapshot& before, const Snapshot& after, const juce::String& fallback) const
{
    // one parameter moved: its name and values ("GAIN 3.0 > 7.5")
    int changed = -1, count = 0;
    for (size_t i = 0; i < before.values.size() && i < after.values.size(); ++i)
        if (std::abs (before.values[i] - after.values[i]) > 1.0e-6f)
        {
            changed = (int) i;
            ++count;
        }
    if (count == 1 && before.files == after.files)
        if (auto* param = processor.getParameters()[changed])
            return param->getName (40).toUpperCase() + " " + param->getText (before.values[(size_t) changed], 16) + " > "
                 + param->getText (after.values[(size_t) changed], 16);
    return fallback;
}

void UndoHistory::push (Snapshot before, Snapshot after, juce::String label, bool scenes, bool describeValues)
{
    if (before == after && ! (scenes && before.scenes != after.scenes))
        return;
    if (describeValues)
        label = describe (before, after, label);
    done.push_back ({ std::move (before), std::move (after), std::move (label), scenes });
    while ((int) done.size() > kDepth)
        done.pop_front();
    undone.clear();
    if (onChange != nullptr)
        onChange();
}

void UndoHistory::apply (const Step& step, bool forward)
{
    const auto& from = forward ? step.before : step.after;
    const auto& to = forward ? step.after : step.before;
    std::vector<int> changed;
    for (size_t i = 0; i < from.values.size() && i < to.values.size(); ++i)
        if (std::abs (from.values[i] - to.values[i]) > 1.0e-6f)
            changed.push_back ((int) i);
    const Suppress quiet (this);
    host.restore (to, changed, from.files != to.files, step.scenes, from.presetName != to.presetName || step.scenes);
}

void UndoHistory::undo()
{
    if (done.empty() || openGestures > 0 || transactionDepth > 0)
        return;
    auto step = std::move (done.back());
    done.pop_back();
    apply (step, false);
    undone.push_back (std::move (step));
    if (onChange != nullptr)
        onChange();
}

void UndoHistory::redo()
{
    if (undone.empty() || openGestures > 0 || transactionDepth > 0)
        return;
    auto step = std::move (undone.back());
    undone.pop_back();
    apply (step, true);
    done.push_back (std::move (step));
    if (onChange != nullptr)
        onChange();
}

void UndoHistory::clear()
{
    done.clear();
    undone.clear();
    forgetOpenGestures();
    if (onChange != nullptr)
        onChange();
}
