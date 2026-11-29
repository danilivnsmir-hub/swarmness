#pragma once

#include "Theme.h"

/** A component whose help depends on where it is touched (the chain: one tile or another). */
struct HelpAtPoint
{
    virtual ~HelpAtPoint() = default;
    /** The help for a point (local coordinates) and the area it is about; empty text = no help there. */
    virtual std::pair<juce::String, juce::Rectangle<int>> getHelpAt (juce::Point<int>) = 0;
};

/**
 * Help mode: while it is on, a click / tap on any control changes nothing - a bubble beside it says what it does
 * (its tooltip; a page's title has the block's help). Works with a finger, where there is no hovering.
 * The "?" button, Esc or a click on empty space leaves it.
 */
class HelpOverlay : public juce::Component
{
public:
    explicit HelpOverlay (juce::Component& host);

    void setActive (bool);
    bool isActive() const noexcept { return active; }
    /** Called when help mode ends (the owner un-lights its "?"). */
    std::function<void()> onClosed;
    /** The ID of the component that toggles help mode (a click on it leaves help mode). */
    juce::String toggleButtonID = "helpButton";

    /** Shows the help of the control under p (host coordinates) and returns its text. */
    juce::String showHelpAt (juce::Point<int> p);
    juce::String getShownText() const { return text; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    juce::Component* deepestAt (juce::Component& parent, juce::Point<int> pointInHost);

    juce::Component& host;
    bool active = false;
    juce::String text;
    juce::Rectangle<int> target;
};
