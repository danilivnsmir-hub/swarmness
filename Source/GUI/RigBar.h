#pragma once

#include "Controls.h"

class SwarmnessAudioProcessor;

/**
 * DUAL RIG's one control strip, the same on the AMP and the CAB page:
 *   [A  amp / cab  LEVEL  PAN]  [B  amp / cab  LEVEL  PAN  DBL]  [DUAL]  [A > B]
 * A click on a card picks the rig both pages edit; the fader and the pan in the card mix it; DUAL switches rig B on.
 * With DUAL off, B's card is faint - it can still be picked and set up.
 */
class RigBar : public juce::Component
{
public:
    explicit RigBar (SwarmnessAudioProcessor&);

    static constexpr int preferredWidth = 760, preferredHeight = 34;

    /** From the page's tick: the names, DUAL, and the rig picked on the other page. */
    void tick();
    int getRig() const noexcept { return rig; }
    /** Picks the rig the AMP and CAB pages edit. */
    void selectRig (int rig);
    std::function<void (int)> onRigChanged;

    juce::Slider& levelFor (int r) noexcept { return cards[(size_t) (r == 1 ? 1 : 0)].level; }
    juce::Button& dualButton() noexcept { return dualToggle; }
    juce::Slider& panFor (int r) noexcept { return cards[(size_t) (r == 1 ? 1 : 0)].pan; }
    juce::Button& doubleButton() noexcept { return doubleToggle; }
    juce::Rectangle<int> cardAreaForTests (int r) const noexcept { return cards[(size_t) (r == 1 ? 1 : 0)].area; }
    juce::Rectangle<int> namesAreaForTests (int r) const noexcept { return cards[(size_t) (r == 1 ? 1 : 0)].names; }

    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void markPicked();
    /** The card's LEVEL (a short horizontal fader) or PAN (a small dial), drawn in the rig's colour. */
    struct RigSlider : public RightClickSafeSlider
    {
        juce::Colour colour;
        bool isPan = false;
        bool onColour = false;   // its card is picked: it sits on the rig's colour, drawn in ink
        void paint (juce::Graphics&) override;
    };
    struct Card
    {
        RigSlider level, pan;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> levelAttachment, panAttachment;
        juce::Rectangle<int> area, names;   // the card; its letter and names (left of the LEVEL fader)
        juce::String amp, cab;
    };
    juce::String ampName (int r) const;
    juce::String cabName (int r) const;
    juce::Colour colourOf (int r) const;

    SwarmnessAudioProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    std::array<Card, 2> cards;
    PillToggle dualToggle { "DUAL" }, doubleToggle { "DBL" };
    juce::TextButton copyButton { "COPY A > B" };
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAttachments;
    int rig = 0;
    bool dual = false, shownOnce = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RigBar)
};
