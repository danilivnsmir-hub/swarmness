#pragma once

#include <JuceHeader.h>
#include <deque>
#include <functional>
#include <set>

/**
 * Undo / redo for every edit of the sound (message thread only).
 *
 * A step is recorded when an edit ends: a knob or fader released, a switch clicked (a parameter gesture from the
 * editor), or a whole action wrapped in a Transaction (a new chain order, COPY A > B, a preset load, a capture or
 * an IR loaded). Playing is not an edit: footswitches, stomps, the scene switch and anything from another thread
 * (the host's automation, MIDI) are not recorded, and Suppress keeps bulk changes such as a scene switch out.
 *
 * A step keeps the sound before and after it; undo puts back only what that step changed, so the parameters,
 * captures and IRs moved by playing in between stay where they are.
 */
class UndoHistory : private juce::AudioProcessorParameter::Listener
{
public:
    /** What the history needs from the plug-in: its sound as a snapshot, and a way to put one back. */
    struct Snapshot
    {
        std::vector<float> values;           // every parameter, normalised, in processor order
        juce::StringArray files;             // the loaded captures / IRs (full paths, empty = none)
        juce::String scenes, sceneNames;     // the preset's scenes (JSON), for steps that rebuild them
        juce::String presetName;
        bool operator== (const Snapshot&) const;
    };
    struct Host
    {
        std::function<Snapshot()> capture;
        /** Put back `to`; `changedValues` = the parameters this step moved, `scenes` = the step rebuilt the scenes. */
        std::function<void (const Snapshot& to, const std::vector<int>& changedValues, bool files, bool scenes, bool preset)> restore;
    };

    UndoHistory (juce::AudioProcessor&, Host);
    ~UndoHistory() override;

    static constexpr int kDepth = 100;

    bool canUndo() const noexcept { return ! done.empty(); }
    bool canRedo() const noexcept { return ! undone.empty(); }
    int undoCount() const noexcept { return (int) done.size(); }
    /** What undo / redo would do ("GAIN 3.0 > 7.5", "COPY A > B", "LOAD Hive Collapse"); empty = nothing. */
    juce::String undoLabel() const { return done.empty() ? juce::String() : done.back().label; }
    juce::String redoLabel() const { return undone.empty() ? juce::String() : undone.back().label; }
    void undo();
    void redo();
    void clear();
    /** The editor closed: a knob held at that moment never sends its release. */
    void forgetOpenGestures() noexcept { openGestures = 0; }

    /** Called when the history changes (the editor's buttons). */
    std::function<void()> onChange;

    /** One step for everything done while it lives (nested ones join the outer one). */
    class Transaction
    {
    public:
        Transaction (UndoHistory*, const juce::String& label, bool rebuildsScenes = false);
        ~Transaction();
    private:
        UndoHistory* history;
        JUCE_DECLARE_NON_COPYABLE (Transaction)
    };

    /** Nothing done while it lives is recorded (a scene switch, a host restoring a session, undo itself). */
    class Suppress
    {
    public:
        explicit Suppress (UndoHistory* h) : history (h) { if (history != nullptr) ++history->suppressed; }
        ~Suppress() { if (history != nullptr) --history->suppressed; }
    private:
        UndoHistory* history;
        JUCE_DECLARE_NON_COPYABLE (Suppress)
    };

    /** Parameters whose gestures are playing, not editing (footswitches, stomps, the scene...). */
    void setPerformanceParameters (const juce::StringArray& ids);

private:
    struct Step
    {
        Snapshot before, after;
        juce::String label;
        bool scenes = false;
    };

    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int index, bool starting) override;
    bool recording() const;
    void push (Snapshot before, Snapshot after, juce::String label, bool scenes, bool describeValues);
    void apply (const Step&, bool forward);
    juce::String describe (const Snapshot& before, const Snapshot& after, const juce::String& fallback) const;

    juce::AudioProcessor& processor;
    Host host;
    std::deque<Step> done, undone;
    std::set<int> performance;

    int suppressed = 0;
    int openGestures = 0;
    Snapshot gestureBefore;
    juce::String gestureLabel;

    int transactionDepth = 0;
    Snapshot transactionBefore;
    juce::String transactionLabel;
    bool transactionScenes = false;
};
