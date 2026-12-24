#pragma once

#include "Controls.h"

#include <array>
#include <vector>

class SwarmnessAudioProcessor;

/**
 * AUTO's editor: a row per footswitch, a column per step. Click or drag over the cells = pressed / not on that step.
 * It opens over the page and leaves the deck free, so the switches can be tried while it is open.
 */
class AutoPanel : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    explicit AutoPanel (SwarmnessAudioProcessor&);
    ~AutoPanel() override;

    static constexpr int width = 780, height = 296;

    void open();
    void close();
    /** From the editor's timer. */
    void tick();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    /** A ready-made pattern: its steps are FootswitchPattern::Switch bits. */
    struct Fill { const char* name; std::vector<int> steps; };
    static const std::vector<Fill>& fills();
    void applySteps (const std::vector<int>& steps);
    juce::Rectangle<float> cellArea (int row, int step) const;

private:
    static constexpr int kRows = 4, kSteps = 16;

    int numSteps() const;
    int stepBits (int step) const;
    void setNumSteps (int);
    bool paintCell (juce::Point<float>);
    void endPainting();
    void showFillMenu();

    SwarmnessAudioProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    PowerButton power;
    SegmentedChoice runSelector;
    juce::TextButton closeButton { "CLOSE" }, fewerButton { "-" }, moreButton { "+" }, fillButton { "FILL  v" };
    ChoicePill lengthSelector;
    PillToggle syncToggle { "SYNC" };
    Knob tempoKnob { "TEMPO" };
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> attachments;

    std::vector<juce::RangedAudioParameter*> painting;   // steps inside a gesture while dragging
    bool paintOn = false;
    int paintRow = -1;
    std::array<int, kSteps> shownBits {};
    int shownSteps = -1, shownPlaying = -2;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AutoPanel)
};
