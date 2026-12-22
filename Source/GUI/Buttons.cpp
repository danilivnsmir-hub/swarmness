#include "Controls.h"
#include "Ink.h"
#include "../Parameters.h"

using namespace Theme;

//==============================================================================
PowerButton::PowerButton()
{
    setClickingTogglesState (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void PowerButton::paintButton (juce::Graphics& g, bool isMouseOver, bool isDown)
{
    // the same hex LED the section titles have, sized like theirs; the button around it is the click target
    const auto c = getLocalBounds().toFloat().getCentre();
    const auto led = juce::Rectangle<float> (12.0f, 11.0f).withCentre (c);
    const bool on = getToggleState();
    if (isMouseOver || isDown)
    {
        g.setColour (Colours::accent.withAlpha (isDown ? 0.3f : 0.16f));
        g.fillPath (hexagon (led.expanded (6.0f)));
    }
    if (on || engaged)
    {
        g.setColour (Colours::accent.withAlpha (on ? 0.35f : 0.18f));
        g.fillPath (hexagon (led.expanded (4.0f)));
        if (on)
            g.setGradientFill (honeyGradient (led));
        else
            g.setColour (Colours::accent.withAlpha (0.55f));
        g.fillPath (hexagon (led));
    }
    else
    {
        g.setColour (isMouseOver ? Colours::textDim : Colours::textFaint);
        g.strokePath (hexagon (led), juce::PathStrokeType (1.2f));
    }
}

//==============================================================================
PillToggle::PillToggle (const juce::String& label) : juce::ToggleButton (label)
{
    setClickingTogglesState (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void PillToggle::paintButton (juce::Graphics& g, bool isMouseOver, bool)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    const bool on = getToggleState();
    const auto shape = pillShape (r);

    // artwork: the pill, honey-filled when on (then the LED and the lettering go dark)
    const bool art = Skin::drawThree (g, on ? "pill_on" : "pill_off", r.expanded (1.0f, 1.0f), 22.0f);
    if (art)
    {
        if (isMouseOver)
        {
            g.setColour ((on ? juce::Colours::white : Colours::accent).withAlpha (0.12f));
            g.fillRoundedRectangle (r.reduced (2.0f), r.getHeight() * 0.5f);
        }
    }
    else
    {
        // inked capsule: honey when on (the LED and lettering go dark on it), dark otherwise
        if (on)
            g.setGradientFill (Ink::honey (r));
        else
            g.setColour (juce::Colour (isMouseOver ? 0xff3a2c21 : 0xff2a1e15));
        g.fillPath (shape);
        g.setColour (Ink::ink);
        g.strokePath (shape, juce::PathStrokeType (2.0f));
    }

    const auto led = juce::Rectangle<float> (8.0f, 7.0f).withCentre ({ r.getX() + r.getHeight() * 0.5f + 3.0f, r.getCentreY() });
    if (on)
    {
        g.setColour (Colours::background.withAlpha (0.85f));
        g.fillPath (hexagon (led));
    }
    else if (on)
    {
        g.setColour (Colours::accent.withAlpha (0.4f));
        g.fillPath (hexagon (led.expanded (3.0f)));
        g.setGradientFill (honeyGradient (led));
    }
    else
        g.setColour (Colours::textFaint.darker (0.3f));
    g.fillPath (hexagon (led));

    g.setFont (font (14.0f, true));
    g.setColour (on ? Ink::ink : isMouseOver ? Ink::bone : Colours::textDim);
    g.drawText (getButtonText(), r.withTrimmedLeft (r.getHeight() * 0.5f + 9.0f).withTrimmedRight (7.0f),
                juce::Justification::centred, false);
}

//==============================================================================
LoopButton::LoopButton (juce::RangedAudioParameter& p) : param (p)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    MidiLearnable::tag (*this, param.paramID);
}

void LoopButton::show (int s, float pos, float secs)
{
    // (the seconds while recording, the position while it plays: repaint when either moves visibly)
    if (s != state || std::abs (pos - position) > 0.004f || std::abs (secs - seconds) > 0.05f)
    {
        state = s;
        position = pos;
        seconds = secs;
        repaint();
    }
}

void LoopButton::paint (juce::Graphics& g)
{
    using namespace Theme;
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    const auto shape = pillShape (r);
    const juce::Colour red (0xffd8432f), dub (0xffe8742a);
    const bool rec = state == 1, playing = state == 2, overdub = state == 3, stopped = state == 4;
    if (playing)
        g.setGradientFill (Ink::honey (r));
    else
        g.setColour (rec ? red : overdub ? dub : juce::Colour (down ? 0xff3a2c21 : 0xff2a1e15));
    g.fillPath (shape);
    // where the loop is: a bar along the bottom, inside the pill
    if (playing || overdub || stopped)
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (shape);
        g.setColour ((playing ? Ink::ink : Ink::bone).withAlpha (stopped ? 0.25f : 0.45f));
        g.fillRect (r.withTop (r.getBottom() - 3.0f).withWidth (r.getWidth() * position));
    }
    g.setColour (Ink::ink);
    g.strokePath (shape, juce::PathStrokeType (2.0f));

    const auto led = juce::Rectangle<float> (8.0f, 7.0f).withCentre ({ r.getX() + r.getHeight() * 0.5f + 3.0f, r.getCentreY() });
    g.setColour (rec || overdub || playing ? Ink::ink.withAlpha (0.85f) : stopped ? Colours::accent.withAlpha (0.6f) : Colours::textFaint.darker (0.3f));
    g.fillPath (hexagon (led));

    juce::String text ("LOOP");
    if (rec)          text = "REC " + juce::String (seconds, 1) + "s";
    else if (playing) text = "PLAY";
    else if (overdub) text = "DUB";
    else if (stopped) text = "STOP";
    g.setFont (font (14.0f, true));
    g.setColour (rec || overdub || playing ? Ink::ink : stopped ? Colours::text : Colours::textDim);
    g.drawText (text, r.withTrimmedLeft (r.getHeight() * 0.5f + 9.0f).withTrimmedRight (7.0f), juce::Justification::centred, false);
}

void LoopButton::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    down = true;
    param.beginChangeGesture();
    param.setValueNotifyingHost (1.0f);
    repaint();
}

void LoopButton::mouseUp (const juce::MouseEvent&)
{
    if (! down)
        return;
    down = false;
    param.setValueNotifyingHost (0.0f);
    param.endChangeGesture();
    repaint();
}

//==============================================================================
MiniSwitch::MiniSwitch (const juce::String& caption) : juce::ToggleButton (caption)
{
    setClickingTogglesState (true);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void MiniSwitch::paintButton (juce::Graphics& g, bool isMouseOver, bool)
{
    auto r = getLocalBounds().toFloat();
    const bool on = getToggleState();

    auto text = r.removeFromBottom (14.0f);
    g.setFont (font (11.5f, true));
    g.setColour (on ? Colours::accentBright : Colours::textDim);
    g.drawText (getButtonText(), text, juce::Justification::centred, false);

    // artwork: the toggle, lever up = on
    if (Skin::has ("toggle_up"))
    {
        // as drawn, nudged up so the nut sits above the caption
        const auto art = Skin::naturalSize ("toggle_up");
        Skin::draw (g, on ? "toggle_up" : "toggle_down", art.withCentre ({ r.getCentreX(), art.getHeight() * 0.5f - 3.0f }),
                    isMouseOver ? 1.0f : 0.92f);
        return;
    }

    // Hex nut + slot
    const auto slot = r.withSizeKeepingCentre (14.0f, juce::jmin (30.0f, r.getHeight() - 2.0f));
    const auto c = slot.getCentre();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff55585f), c.x, slot.getY(),
                                             juce::Colour (0xff1c1d21), c.x, slot.getBottom(), false));
    g.fillRoundedRectangle (slot, 7.0f);
    g.setColour (isMouseOver ? Colours::textFaint : juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (slot, 7.0f, 1.0f);

    // Lever: up = on
    const float leverY = on ? slot.getY() + 7.0f : slot.getBottom() - 7.0f;
    const auto knob = juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ c.x, leverY });
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.drawLine (c.x, c.y, c.x, leverY, 3.0f);
    g.setGradientFill (juce::ColourGradient (on ? Colours::accentBright : juce::Colour (0xffd8dadf), knob.getX(), knob.getY(),
                                             on ? Colours::accentDeep : juce::Colour (0xff6a6d74), knob.getRight(), knob.getBottom(), false));
    g.fillEllipse (knob);
}

//==============================================================================
void ArrowButton::paintButton (juce::Graphics& g, bool isMouseOver, bool isDown)
{
    using namespace Theme;
    const bool live = isEnabled();
    auto cap = getLocalBounds().toFloat().reduced (1.0f).withTrimmedRight (2.0f).withTrimmedBottom (2.0f);
    if (isDown)
        cap = cap.translated (1.5f, 2.0f);
    else
    {
        g.setColour (Ink::ink);
        g.fillRoundedRectangle (cap.translated (2.0f, 2.5f), 5.0f);
    }
    g.setGradientFill (juce::ColourGradient (juce::Colour (isMouseOver && live ? 0xff46362a : 0xff3a2c21), cap.getX(), cap.getY(),
                                             juce::Colour (0xff1c140e), cap.getX(), cap.getBottom(), false));
    g.fillRoundedRectangle (cap, 5.0f);
    g.setColour (Ink::ink);
    g.drawRoundedRectangle (cap, 5.0f, 2.0f);

    // a curved arrow: a half turn over the top, the head pointing down at its end
    const auto c = cap.getCentre();
    const float r = juce::jmin (cap.getWidth(), cap.getHeight()) * 0.26f;
    const float sign = redo ? 1.0f : -1.0f;
    juce::Path arc;
    arc.addCentredArc (c.x, c.y + r * 0.35f, r, r, 0.0f, -sign * juce::MathConstants<float>::halfPi * 1.1f, sign * juce::MathConstants<float>::halfPi * 0.9f, true);
    const auto end = arc.getCurrentPosition();
    juce::Path head;
    head.addTriangle (end.x - r * 0.55f, end.y - r * 0.15f, end.x + r * 0.55f, end.y - r * 0.15f, end.x, end.y + r * 0.6f);
    head.applyTransform (juce::AffineTransform::rotation (sign * 0.35f, end.x, end.y));
    const auto colour = ! live ? Colours::textFaint : isMouseOver ? Colours::accentBright : Ink::bone;
    Ink::path (g, arc, colour, 2.2f);
    g.setColour (Ink::ink);
    g.strokePath (head, juce::PathStrokeType (3.0f, juce::PathStrokeType::mitered));
    g.setColour (colour);
    g.fillPath (head);
}
