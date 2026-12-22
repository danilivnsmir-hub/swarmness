#include "Controls.h"
#include "Ink.h"
#include "../Parameters.h"

using namespace Theme;

//==============================================================================
Footswitch::Footswitch (juce::RangedAudioParameter& param, const juce::String& c, juce::Colour led,
                        bool ledShowsInverse, std::function<bool()> isMomentary)
    : caption (c), ledColour (led), inverse (ledShowsInverse), momentary (std::move (isMomentary)),
      attachment (param, [this] (float v) { value = v >= 0.5f; repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    MidiLearnable::tag (*this, param.paramID);
}

void Footswitch::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;   // MIDI menu (the editor)
    pressed = true;
    if (momentary && momentary())
    {
        holding = true;
        attachment.beginGesture();
        attachment.setValueAsPartOfGesture (1.0f);
    }
    else
    {
        attachment.setValueAsCompleteGesture (value ? 0.0f : 1.0f);
    }
    repaint();
}

void Footswitch::mouseUp (const juce::MouseEvent&)
{
    if (! pressed)
        return;   // (a right click; Ctrl pressed while holding still lets go)
    pressed = false;
    if (holding)
    {
        holding = false;
        attachment.setValueAsPartOfGesture (0.0f);
        attachment.endGesture();
    }
    repaint();
}

void Footswitch::setLearning (bool isLearning)
{
    if (isLearning != learning || isLearning)
    {
        learning = isLearning;
        repaint();
    }
}

void Footswitch::setLitExternally (bool shouldBeLit)
{
    if (shouldBeLit != externallyLit)
    {
        externallyLit = shouldBeLit;
        repaint();
    }
}

void Footswitch::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const bool lit = (inverse ? ! value : value) || externallyLit;

    // Hex LED jewel (artwork: led_off / led_amber / led_red; a colour without artwork tints the lens)
    const auto led = juce::Rectangle<float> (13.0f, 12.0f).withCentre ({ r.getCentreX(), r.getY() + 8.0f });
    r.removeFromTop (18.0f);
    const auto ledArt = ! lit ? juce::String ("led_off")
                              : ledColour == Colours::ledRed ? juce::String ("led_red")
                              : ledColour == Colours::accent ? juce::String ("led_amber") : juce::String ("led_off");
    if (Skin::has (ledArt))
    {
        const auto lens = led.withSizeKeepingCentre (16.0f, 16.0f);
        if (lit)
        {
            g.setGradientFill (juce::ColourGradient (ledColour.withAlpha (0.55f), lens.getCentre(), ledColour.withAlpha (0.0f),
                                                     lens.getCentre().translated (16.0f, 0.0f), true));
            g.fillEllipse (lens.expanded (12.0f));
        }
        Skin::draw (g, ledArt, lens);
        if (lit && ledArt == "led_off")
        {
            g.setColour (ledColour.withAlpha (0.85f));
            g.fillEllipse (lens.reduced (4.5f));
            g.setColour (juce::Colours::white.withAlpha (0.5f));
            g.fillEllipse (lens.reduced (6.5f).translated (-1.0f, -1.0f));
        }
    }
    else if (lit)
    {
        juce::ColourGradient glow (ledColour.withAlpha (0.7f), led.getCentre(),
                                   ledColour.withAlpha (0.0f), led.getCentre().translated (18.0f, 0.0f), true);
        g.setGradientFill (glow);
        g.fillEllipse (led.expanded (13.0f));
    }
    if (! Skin::has (ledArt))
    {
        g.setColour (lit ? ledColour : ledColour.withAlpha (0.16f));
        g.fillPath (hexagon (led, true));
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.strokePath (hexagon (led, true), juce::PathStrokeType (1.0f));
        g.setColour (juce::Colours::white.withAlpha (lit ? 0.6f : 0.1f));
        g.fillEllipse (led.reduced (4.0f).translated (-1.0f, -1.5f));
    }

    // Caption in the metal font
    auto text = r.removeFromBottom (20.0f);
    g.setFont (displayFont (19.0f));
    g.setColour (juce::Colours::black.withAlpha (0.7f));
    g.drawText (headingText (caption), text.translated (1.0f, 1.5f), juce::Justification::centred, false);
    if (lit)
        g.setGradientFill (honeyGradient (text.withSizeKeepingCentre (text.getWidth(), 16.0f)));
    else
        g.setColour (Colours::textDim);
    g.drawText (headingText (caption), text, juce::Justification::centred, false);

    // Stomp: charred hex-nut housing with a dark iron button, like the knobs
    const float size = juce::jmin (r.getWidth(), r.getHeight()) - 4.0f;
    auto outer = r.withSizeKeepingCentre (size, size);
    const auto c = outer.getCentre();

    // artwork: the stomp up / down (ON has its own, red-rimmed one), lit = a glow in its colour round it
    const auto art = juce::String (inverse ? "footswitch_bypass_" : "footswitch_") + (pressed ? "down" : "up");
    if (Skin::has (art))
    {
        const auto area = outer.expanded (size * 0.12f);
        if (lit)
        {
            g.setGradientFill (juce::ColourGradient (ledColour.withAlpha (0.45f), c, ledColour.withAlpha (0.0f),
                                                     c.translated (size * 0.62f, 0.0f), true));
            g.fillEllipse (area);
        }
        Skin::draw (g, art, area);
        if (lit)
        {
            // round the stomp's hexagon: 168 x 155 of the image's 184 px
            const auto body = area.withSizeKeepingCentre (area.getWidth() * 168.0f / 184.0f, area.getHeight() * 155.0f / 184.0f);
            g.setColour (ledColour.withAlpha (0.6f));
            g.strokePath (hexagon (body.expanded (1.5f)), juce::PathStrokeType (1.6f));
        }
    }
    else
    {
        // an inked hex housing: hard shadow, dark metal with halftone on its shadow side, a coloured rim when lit
        const auto nut = hexagon (outer, true);
        g.setColour (Ink::ink);
        g.fillPath (nut, juce::AffineTransform::translation (3.0f, 4.0f));
        if (lit)
        {
            g.setGradientFill (juce::ColourGradient (ledColour.withAlpha (0.5f), c, ledColour.withAlpha (0.0f), c.translated (size * 0.75f, 0.0f), true));
            g.fillEllipse (outer.expanded (size * 0.18f));
        }
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a2c21), c.x, outer.getY(), juce::Colour (0xff120d09), c.x, outer.getBottom(), false));
        g.fillPath (nut);
        Ink::cached (g, "stompNut", outer, [outer, nut] (juce::Graphics& ig)
        {
            Ink::halftone (ig, nut, outer, Ink::ink.withAlpha (0.6f), 3.8f, [outer] (juce::Point<float> p)
            {
                return ((p.x - outer.getX()) + (p.y - outer.getY())) / (outer.getWidth() + outer.getHeight()) * 2.0f - 0.95f;
            });
        });
        g.setColour (Ink::ink);
        g.strokePath (nut, juce::PathStrokeType (2.6f));
        if (lit)
        {
            g.setColour (ledColour);
            g.strokePath (hexagon (outer.reduced (3.0f), true), juce::PathStrokeType (2.0f));
        }

        // the stomp: a round dark cap with a comic shine, pressed a little lower when held
        const auto inner = outer.reduced (size * 0.2f).translated (0.0f, pressed ? 2.0f : 0.0f);
        g.setColour (Ink::ink);
        g.fillEllipse (inner.translated (2.0f, pressed ? 1.0f : 3.0f));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff54442f), inner.getX(), inner.getY(),
                                                 juce::Colour (0xff120d09), inner.getRight(), inner.getBottom(), false));
        g.fillEllipse (inner);
        Ink::cached (g, "stompCap", inner, [inner] (juce::Graphics& ig)
        {
            juce::Path disc;
            disc.addEllipse (inner);
            Ink::halftone (ig, disc, inner, Ink::ink.withAlpha (0.7f), 3.2f, [inner] (juce::Point<float> p)
            {
                return ((p.x - inner.getX()) + (p.y - inner.getY())) / (inner.getWidth() + inner.getHeight()) * 2.0f - 0.9f;
            });
        });
        juce::Path shine;
        shine.addCentredArc (inner.getCentreX(), inner.getCentreY(), inner.getWidth() * 0.36f, inner.getHeight() * 0.36f, 0.0f,
                             juce::degreesToRadians (-80.0f), juce::degreesToRadians (-15.0f), true);
        g.setColour (Ink::bone.withAlpha (lit ? 0.6f : 0.35f));
        g.strokePath (shine, juce::PathStrokeType (juce::jmax (1.5f, size * 0.035f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (lit ? ledColour : Ink::ink);
        g.drawEllipse (inner, lit ? 2.4f : 2.2f);
        if (lit)
        {
            g.setColour (Ink::ink);
            g.drawEllipse (inner.expanded (1.6f), 1.2f);
        }
    }

    if (learning)
    {
        const float pulse = 0.5f + 0.5f * std::sin ((float) juce::Time::getMillisecondCounter() * 0.012f);
        g.setColour (Colours::accentBright.withAlpha (0.35f + 0.55f * pulse));
        g.strokePath (hexagon (outer.expanded (4.0f), true), juce::PathStrokeType (2.5f));
        g.setFont (font (12.0f, true));
        g.drawText ("MIDI?", outer.withHeight (14.0f).translated (0.0f, -2.0f), juce::Justification::centred, false);
    }
}

//==============================================================================
SceneBar::SceneBar()
{
    setTooltip ("SCENES: four versions of the current preset's sound. Click to switch (glides, no clicks); a new scene starts as a "
                "copy of the one you are in, and your edits stay in the scene. The chain order is shared. Saved with the preset. "
                "Right-click: MIDI learn a pedal for this scene, copy the current scene here");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void SceneBar::refresh()
{
    const int current = getCurrent != nullptr ? getCurrent() : 0;
    std::array<bool, kScenes> used {};
    std::array<juce::String, kScenes> names;
    for (int k = 0; k < kScenes; ++k)
    {
        used[(size_t) k] = isUsed != nullptr && isUsed (k);
        names[(size_t) k] = nameFor != nullptr ? nameFor (k) : juce::String();
    }
    if (current != shownCurrent || used != shownUsed || names != shownNames)
    {
        shownCurrent = current;
        shownUsed = used;
        shownNames = names;
        repaint();
    }
}

juce::Rectangle<float> SceneBar::buttonArea (int scene) const
{
    // the cards share the width (up to 196 each, in the middle)
    const float gap = 8.0f, w = juce::jmin (196.0f, ((float) getWidth() - (kScenes - 1) * gap) / (float) kScenes);
    const float total = kScenes * w + (kScenes - 1) * gap;
    const float x0 = ((float) getWidth() - total) * 0.5f;
    const float pad = getHeight() > 36 ? 6.0f : 1.0f;
    return { x0 + (float) scene * (w + gap), pad, w, (float) getHeight() - 2.0f * pad };
}

void SceneBar::mouseDoubleClick (const juce::MouseEvent& e)
{
    for (int k = 0; k < kScenes; ++k)
        if (buttonArea (k).contains (e.position) && onRename != nullptr)
            onRename (k);
}

void SceneBar::mouseMove (const juce::MouseEvent& e)
{
    int h = -1;
    for (int k = 0; k < kScenes; ++k)
        if (buttonArea (k).contains (e.position))
            h = k;
    if (h != hovered)
    {
        hovered = h;
        repaint();
    }
}

void SceneBar::mouseDown (const juce::MouseEvent& e)
{
    for (int k = 0; k < kScenes; ++k)
        if (buttonArea (k).contains (e.position))
        {
            if (e.mods.isPopupMenu()) { if (onRightClick != nullptr) onRightClick (k); }
            else if (onSelect != nullptr) onSelect (k);
            return;
        }
}

void SceneBar::paint (juce::Graphics& g)
{
    using namespace Theme;

    // the same cards as the chain: dark, the current one warm with a honey edge and a status line
    static const char* letters[] { "A", "B", "C", "D" };
    for (int k = 0; k < kScenes; ++k)
    {
        const auto r = buttonArea (k);
        const bool current = k == shownCurrent, used = shownUsed[(size_t) k], hov = k == hovered;
        // inked plates: the current scene honey, the others dark
        juce::Path card;
        card.addRoundedRectangle (r, 5.0f);
        g.setColour (Ink::ink);
        g.fillPath (card, juce::AffineTransform::translation (2.0f, 3.0f));
        if (current)
            g.setGradientFill (Ink::honey (r));
        else
            g.setGradientFill (juce::ColourGradient (juce::Colour (hov ? 0xff3a2c21 : 0xff2a1e15), r.getX(), r.getY(),
                                                     juce::Colour (0xff15100c), r.getX(), r.getBottom(), false));
        g.fillPath (card);
        g.setColour (Ink::ink);
        g.strokePath (card, juce::PathStrokeType (2.2f));

        const auto midi = describeMidi != nullptr ? describeMidi (k) : juce::String();
        const auto& name = shownNames[(size_t) k];
        if (name.isNotEmpty())
        {
            // a named scene: the letter small on the left, the name in the middle
            g.setFont (heading (15.0f));
            g.setColour (current ? Ink::ink : used ? Colours::textDim : Colours::textFaint);
            g.drawText (letters[k], r.withWidth (20.0f).translated (6.0f, 0.0f), juce::Justification::centred, false);
            g.setFont (heading (18.0f));
            g.setColour (current ? Ink::ink : used ? Ink::bone : Colours::textDim);
            g.drawFittedText (headingText (name), r.withTrimmedLeft (24.0f).withTrimmedRight (midi.isNotEmpty() ? 44.0f : 14.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.75f);
        }
        else
        {
            g.setFont (heading (20.0f));
            g.setColour (current ? Ink::ink : used ? Ink::bone : Colours::textDim);
            g.drawText (letters[k], midi.isNotEmpty() ? r.withWidth (r.getWidth() * 0.45f) : r,
                        midi.isNotEmpty() ? juce::Justification::centredRight : juce::Justification::centred, false);
        }
        if (used && ! current)
        {
            // a scene with its own settings: a small dot
            g.setColour (Colours::accent.withAlpha (0.7f));
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ r.getRight() - 9.0f, r.getY() + 8.0f }));
        }
        if (midi.isNotEmpty())
        {
            g.setFont (font (11.0f, true));
            g.setColour (current ? Ink::ink.withAlpha (0.7f) : Colours::textDim);
            if (name.isNotEmpty())
                g.drawText (midi, r.withTrimmedLeft (r.getWidth() - 44.0f).withTrimmedRight (6.0f), juce::Justification::centredRight, false);
            else
                g.drawText (midi, r.withTrimmedLeft (r.getWidth() * 0.5f), juce::Justification::centredLeft, false);
        }
    }
}
