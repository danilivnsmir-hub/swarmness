#pragma once

#include "GraphGeometry.h"

#include "PageLayout.h"
#include "../PluginProcessor.h"

//==============================================================================
/** HONEY (sustainer / compressor): the gain-reduction history across the page, four knobs, LIMIT. */
/** HONEY's picture: a scrolling band - what comes in (hatched outline) and what leaves (honey) - SUSTAIN's
    threshold dashed, and the reduction in big digits. */
class CompView : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    explicit CompView (SwarmnessAudioProcessor&);
    /** Editor timer (30 Hz): takes HONEY's input peak and reduction, scrolls one step. engaged = HONEY runs
        (its switch, or a stomp holding it on). */
    void tick (bool engaged);
    void paint (juce::Graphics&) override;
    void resized() override { textures = {}; }
    const std::vector<CompGraph::Sample>& historyForTests() const { return history; }

private:
    juce::Rectangle<float> bandArea() const;
    SwarmnessAudioProcessor& processor;
    std::vector<CompGraph::Sample> history = std::vector<CompGraph::Sample> (120);   // ~4 s
    int pos = 0;
    float shownGr = 0.0f;
    juce::Image textures;      // the inset, the hatch and the halftone, at the size and scale last drawn
    juce::Image hatch, dots;
    juce::String texturesKey;
};

class HoneyPage : public EffectPage
{
public:
    explicit HoneyPage (SwarmnessAudioProcessor&);
    ~HoneyPage() override { releaseAttachments(); }
    void tick() override;

private:
    void layoutPage() override;
    void onStateChanged() override;

    PillToggle limitToggle { "LIMIT" };
    Knob sustainKnob { "SUSTAIN" }, attackKnob { "ATTACK" }, blendKnob { "BLEND" }, levelKnob { "LEVEL", true };
    CompView view { processor };
};

//==============================================================================
/** SMOKE's picture: where VOICE / SCOOP / TONE put the mids (left), how hard FUZZ clips (right). */
class FuzzView : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    struct Shown { int voice = 1, circuit = 0; float tone = 0.5f, scoop = 0.4f, fuzz = 0.7f; bool on = false; bool operator!= (const Shown& o) const; };
    void set (const Shown&);
    /** The input's peak now: a dot rides the clipping curve. */
    void setLevel (float peak)
    {
        const float l = std::isfinite (peak) ? juce::jlimit (0.0f, 2.0f, peak) : 0.0f;
        if (std::abs (l - liveLevel) > 0.004f || (l == 0.0f) != (liveLevel == 0.0f))
        {
            liveLevel = l;
            repaint();
        }
    }
    void paint (juce::Graphics&) override;

private:
    float liveLevel = 0.0f;
    Shown shown;
};

/** SMOKE (fuzz). */
class SmokePage : public EffectPage
{
public:
    explicit SmokePage (SwarmnessAudioProcessor&);
    void tick() override;

private:
    void layoutPage() override;
    void onStateChanged() override;

    SegmentedChoice circuitSelector, voiceSelector;
    FuzzView view;
    Knob fuzzKnob { "FUZZ" }, toneKnob { "TONE" }, cleanKnob { "CLEAN" };
    Knob scoopKnob { "SCOOP" }, glareKnob { "GLARE" }, gateKnob { "GATE" }, sagKnob { "SAG" }, crushKnob { "CRUSH" }, howlKnob { "HOWL" };
};

//==============================================================================
/** SHIFT (the footswitch pitch shifter): the live transposition across the page. */
class ShiftPage : public EffectPage
{
public:
    explicit ShiftPage (SwarmnessAudioProcessor&);
    ~ShiftPage() override { releaseAttachments(); }
    void tick() override;

private:
    void layoutPage() override;
    bool computeOn() const override;

    PillToggle stackToggle { "STACK" }, snapToggle { "SNAP" }, rawToggle { "RAW" }, syncToggle { "SYNC" };
    PitchScope scope;
    Knob shiftAKnob { "SHIFT A", true }, shiftBKnob { "SHIFT B", true }, mixKnob { "MIX" };
    Knob riseKnob { "RISE" }, fallKnob { "FALL" }, angerKnob { "ANGER" }, frenzyKnob { "FRENZY" }, buzzKnob { "BUZZ" }, detuneKnob { "DETUNE", true };
    Knob riseDivKnob { "RISE" }, fallDivKnob { "FALL" };   // SYNC: the same glides as note values
    Knob gritKnob { "GRIT" }, crushKnob { "CRUSH" };
    bool shownSync = false;
};

//==============================================================================
/** HIVE: the TRAILS steps across the page; VOICES | TRAILS | MANGLE in the strip. */
class HivePage : public EffectPage
{
public:
    explicit HivePage (SwarmnessAudioProcessor&);
    ~HivePage() override { releaseAttachments(); }
    void tick() override;

private:
    void layoutPage() override;

    PillToggle snapToggle { "SNAP" }, dryToggle { "DRY" }, syncToggle { "SYNC" }, rawToggle { "RAW" }, spiralToggle { "SPIRAL" };
    StepGrid steps;
    Knob pitchKnob { "PITCH", true }, droneKnob { "DRONE" }, queenKnob { "QUEEN" }, trackingKnob { "TRACKING" };
    Knob trailsKnob { "TRAILS" }, timeKnob { "TIME" }, divKnob { "DIV" }, toneKnob { "TONE" }, gateKnob { "GATE" };
    Knob mangleKnob { "MANGLE" }, detuneKnob { "DETUNE", true }, mixKnob { "MIX" }, gritKnob { "GRIT" }, crushKnob { "CRUSH" };
    ChoicePill scaleSelector, queenSelector;
};

//==============================================================================
/** WINGS (rhythm): the step pattern across the page. */
class WingsPage : public EffectPage
{
public:
    explicit WingsPage (SwarmnessAudioProcessor&);
    ~WingsPage() override { releaseAttachments(); }
    void tick() override;

private:
    void layoutPage() override;

    PillToggle holdToggle { "HOLD" }, hardToggle { "HARD" }, syncToggle { "SYNC" };
    SegmentedChoice modeSelector;
    StepGrid grid;
    Knob amountKnob { "AMOUNT" }, speedKnob { "SPEED" }, divKnob { "SPEED" }, sliceKnob { "SLICE" };
};
