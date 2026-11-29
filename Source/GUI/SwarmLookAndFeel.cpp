#include "SwarmLookAndFeel.h"

using namespace Theme;

SwarmLookAndFeel::SwarmLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, Colours::background);
    setColour (juce::PopupMenu::backgroundColourId, Colours::panel);
    setColour (juce::PopupMenu::textColourId, Colours::text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, Colours::accent.withAlpha (0.18f));
    setColour (juce::PopupMenu::highlightedTextColourId, Colours::accentBright);
    setColour (juce::TextButton::buttonColourId, Colours::panelHi);
    setColour (juce::TextButton::textColourOffId, Colours::text);
    setColour (juce::TextButton::textColourOnId, Colours::accentBright);
    setColour (juce::AlertWindow::backgroundColourId, Colours::panel);
    setColour (juce::AlertWindow::textColourId, Colours::text);
    setColour (juce::AlertWindow::outlineColourId, Colours::panelBorder);
    setColour (juce::TextEditor::backgroundColourId, Colours::inset);
    setColour (juce::TextEditor::textColourId, Colours::text);
    setColour (juce::TextEditor::highlightColourId, Colours::accent.withAlpha (0.35f));
    setColour (juce::TextEditor::outlineColourId, Colours::panelBorder);
    setColour (juce::TextEditor::focusedOutlineColourId, Colours::accent);
    setColour (juce::CaretComponent::caretColourId, Colours::accentBright);
    setColour (juce::Label::textColourId, Colours::text);
    setColour (juce::TooltipWindow::backgroundColourId, Colours::panelHi);
    setColour (juce::TooltipWindow::textColourId, Colours::text);
    setColour (juce::TooltipWindow::outlineColourId, Colours::panelBorder);
    setColour (juce::Slider::textBoxTextColourId, Colours::text);
    setColour (juce::Slider::textBoxBackgroundColourId, Colours::inset);
    setColour (juce::Slider::textBoxOutlineColourId, Colours::accent);
    setColour (juce::Slider::textBoxHighlightColourId, Colours::accent.withAlpha (0.35f));
}

juce::Typeface::Ptr SwarmLookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    return f.isBold() ? FontCache::get().label : FontCache::get().small;
}

//==============================================================================
void SwarmLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                         float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    const float size   = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto  centre = bounds.getCentre();
    const float radius = size * 0.5f - 2.0f;
    const float arcRadius  = radius - 3.0f;
    const float arcThick   = juce::jmax (2.5f, size * 0.06f);
    const float bodyRadius = radius * 0.68f;

    const bool bipolar = (bool) slider.getProperties().getWithDefault ("bipolar", false);
    const bool hover   = slider.isMouseOverOrDragging();
    const bool enabled = slider.isEnabled();
    const float angle  = startAngle + sliderPos * (endAngle - startAngle);
    auto polar = [&] (float r, float a) { return juce::Point<float> (centre.x + r * std::sin (a), centre.y - r * std::cos (a)); };

    // Artwork (Skin.h): a fixed base with its own scale ticks and a cap turning with the value; the value
    // arc goes round the outside, the light stays put on top of the cap
    const juce::String capArt = size >= 80.0f && Skin::has ("knob_big_cap") ? "knob_big_cap"
                              : size < 48.0f && Skin::has ("knob_cap_small") ? "knob_cap_small" : "knob_cap";
    if (Skin::has ("knob_base") && Skin::has (capArt))
    {
        const float arcR = radius - arcThick * 0.5f;
        const auto baseRect = juce::Rectangle<float> (2.0f * (arcR - arcThick * 0.5f - 1.0f), 2.0f * (arcR - arcThick * 0.5f - 1.0f)).withCentre (centre);

        juce::Path track;
        track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
        g.setColour (Colours::inset.withAlpha (0.85f));
        g.strokePath (track, juce::PathStrokeType (arcThick, juce::PathStrokeType::curved, juce::PathStrokeType::butt));

        const float from = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
        if (std::abs (angle - from) > 0.001f && enabled)
        {
            juce::Path value;
            value.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
            g.setColour (Colours::accent.withAlpha (hover ? 0.35f : 0.22f));
            g.strokePath (value, juce::PathStrokeType (arcThick + 5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
            juce::ColourGradient grad (Colours::accentDeep, bounds.getBottomLeft(), Colours::accentBright, bounds.getTopRight(), false);
            grad.addColour (0.5, Colours::accent);
            g.setGradientFill (grad);
            g.strokePath (value, juce::PathStrokeType (arcThick, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        }

        const float dim = enabled ? 1.0f : 0.55f;
        Skin::draw (g, "knob_base", baseRect, dim);

        // the cap (its hexagon is 96 of its 112 px) fills the base's well
        const auto capRect = baseRect.withSizeKeepingCentre (baseRect.getWidth() * 0.78f, baseRect.getWidth() * 0.78f);
        juce::Path shadow;
        shadow.addEllipse (capRect.reduced (capRect.getWidth() * 0.1f));
        juce::DropShadow (juce::Colours::black.withAlpha (0.7f), (int) (size * 0.08f), { 0, (int) (size * 0.03f) }).drawForPath (g, shadow);
        Skin::drawRotated (g, capArt, capRect, angle, dim);

        // fixed light over the turning cap: honey sheen from the top left, shade to the bottom right
        const float hexW = capRect.getWidth() * 96.0f / 112.0f;
        auto hex = hexagon (juce::Rectangle<float> (hexW, hexW * 0.866f).withCentre (centre));
        hex.applyTransform (juce::AffineTransform::rotation (angle, centre.x, centre.y));
        juce::ColourGradient light (juce::Colours::white.withAlpha (hover ? 0.16f : 0.09f), capRect.getX(), capRect.getY(),
                                    juce::Colours::black.withAlpha (0.28f), capRect.getRight(), capRect.getBottom(), false);
        light.addColour (0.45, juce::Colours::transparentWhite);
        light.addColour (0.55, juce::Colours::transparentBlack);
        g.setGradientFill (light);
        g.fillPath (hex);

        // the painted pointer, traced bolder so the setting reads at a glance (same place: 46..79% out)
        const float apothem = hexW * 0.866f * 0.5f;
        const juce::Line<float> pointer (polar (apothem * 0.40f, angle), polar (apothem * 0.84f, angle));
        const float pw = juce::jmax (2.0f, size * 0.045f);
        const juce::PathStrokeType stroke (pw, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        juce::Path p;
        p.startNewSubPath (pointer.getStart());
        p.lineTo (pointer.getEnd());
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.strokePath (p, juce::PathStrokeType (pw + 1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (hover && enabled)
        {
            g.setColour (Colours::accent.withAlpha (0.35f));
            g.strokePath (p, juce::PathStrokeType (pw + 4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (enabled ? (hover ? Colours::accentBright.brighter (0.3f) : Colours::accentBright) : Colours::textFaint);
        g.strokePath (p, stroke);
        return;
    }

    // --- Ticks: bone scratches round the outside (ink ones on a light plate)
    const bool onLight = (bool) slider.getProperties().getWithDefault ("onLight", false);
    for (int i = 0; i <= 10; ++i)
    {
        const float a = startAngle + (endAngle - startAngle) * (float) i / 10.0f;
        const bool major = (i % 5) == 0;
        g.setColour ((onLight ? Ink::ink : Ink::bone).withAlpha (onLight ? (major ? 0.7f : 0.45f) : (major ? 0.45f : 0.25f)));
        g.drawLine ({ polar (radius + 1.5f, a), polar (radius - (major ? 4.0f : 2.5f), a) }, major ? 1.4f : 1.0f);
    }

    // --- Track: a dark brown groove, inked; the value arc in venom orange over a soft glow
    const float arcR = arcRadius - 3.0f, thick = arcThick * 1.35f;
    const juce::PathStrokeType round (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    juce::Path track;
    track.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, startAngle, endAngle, true);
    g.setColour (Ink::ink);
    g.strokePath (track, juce::PathStrokeType (thick + 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (juce::Colour (0xff2a1d14));
    g.strokePath (track, round);
    const float from = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
    if (std::abs (angle - from) > 0.001f && enabled)
    {
        juce::Path value;
        value.addCentredArc (centre.x, centre.y, arcR, arcR, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
        g.setColour (Colours::accent.withAlpha (hover ? 0.45f : 0.3f));
        g.strokePath (value, juce::PathStrokeType (thick + 5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (hover ? Colours::accentBright : Colours::accent);
        g.strokePath (value, round);
    }

    // --- The skirt: a dark knurled ring under the cap
    const float skirtR = bodyRadius * 1.1f;
    const auto skirt = juce::Rectangle<float> (skirtR * 2.0f, skirtR * 2.0f).withCentre (centre);
    g.setColour (Ink::ink);
    g.fillEllipse (skirt.translated (2.0f, 3.0f));
    g.setColour (juce::Colour (0xff241a12));
    g.fillEllipse (skirt);
    g.setColour (Ink::ink.withAlpha (0.7f));
    for (int k = 0; k < 36; ++k)
    {
        const float a = juce::MathConstants<float>::twoPi * (float) k / 36.0f;
        g.drawLine ({ polar (skirtR - 1.0f, a), polar (skirtR * 0.88f, a) }, juce::jmax (0.8f, size * 0.012f));
    }
    g.setColour (Ink::ink);
    g.drawEllipse (skirt, 1.8f);

    // --- The cap: a cached picture (light from the top left, halftone on the shadow side, inked rim), a face ring
    const auto capRect = juce::Rectangle<float> (bodyRadius * 1.72f, bodyRadius * 1.72f).withCentre (centre);
    const float physical = g.getInternalContext().getPhysicalPixelScaleFactor();
    const auto& cap = knobCap (juce::roundToInt (capRect.getWidth() * physical));
    g.setOpacity (enabled ? 1.0f : 0.6f);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (cap, capRect);
    g.setOpacity (1.0f);
    g.setColour (Ink::ink.withAlpha (0.55f));
    g.drawEllipse (capRect.reduced (capRect.getWidth() * 0.12f), juce::jmax (1.0f, size * 0.014f));
    juce::Path shine;
    shine.addCentredArc (centre.x, centre.y, capRect.getWidth() * 0.4f, capRect.getWidth() * 0.4f, 0.0f,
                         juce::degreesToRadians (-75.0f), juce::degreesToRadians (-20.0f), true);
    g.setColour (Ink::bone.withAlpha (hover ? 0.4f : 0.25f));
    g.strokePath (shine, juce::PathStrokeType (juce::jmax (1.2f, size * 0.025f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // --- Pointer: a bone line inked black
    juce::Path pointer;
    pointer.startNewSubPath (polar (bodyRadius * 0.22f, angle));
    pointer.lineTo (polar (bodyRadius * 0.86f, angle));
    const float pw = juce::jmax (1.8f, size * 0.04f);
    Ink::path (g, pointer, enabled ? (hover ? Colours::accentBright : Ink::bone) : Colours::textFaint, pw);
}

const juce::Image& SwarmLookAndFeel::knobCap (int px)
{
    px = juce::jlimit (8, 1024, px);
    auto& img = knobCaps[px];
    if (img.isNull())
    {
        img = juce::Image (juce::Image::ARGB, px, px, true);
        juce::Graphics g (img);
        const auto r = juce::Rectangle<float> ((float) px, (float) px).reduced ((float) px * 0.02f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff4a3a2c), r.getX() + r.getWidth() * 0.3f, r.getY() + r.getHeight() * 0.25f,
                                                 juce::Colour (0xff15100c), r.getRight(), r.getBottom(), true));
        g.fillEllipse (r);
        juce::Path disc;
        disc.addEllipse (r);
        const float spacing = juce::jmax (2.0f, (float) px / 16.0f);
        Ink::halftone (g, disc, r, Ink::ink.withAlpha (0.8f), spacing, [r] (juce::Point<float> p)
        {
            return ((p.x - r.getX()) + (p.y - r.getY())) / (r.getWidth() + r.getHeight()) * 2.0f - 1.0f;
        });
        g.setColour (Ink::ink);
        g.drawEllipse (r.reduced ((float) px * 0.025f), juce::jmax (1.0f, (float) px * 0.045f));
    }
    return img;
}

//==============================================================================
void SwarmLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                         float minSliderPos, float maxSliderPos,
                                         juce::Slider::SliderStyle style, juce::Slider& slider)
{
    if (style != juce::Slider::LinearVertical)
    {
        LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minSliderPos, maxSliderPos, style, slider);
        return;
    }

    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    const bool hover = slider.isMouseOverOrDragging();
    const bool bipolar = (bool) slider.getProperties().getWithDefault ("bipolar", false);

    const float grooveW = 6.0f;
    const auto groove = bounds.withSizeKeepingCentre (grooveW, bounds.getHeight());

    // Ticks: bone scratches either side
    g.setColour (Ink::bone.withAlpha (0.3f));
    for (int i = 0; i <= 10; ++i)
    {
        const float ty = juce::jmap ((float) i, 0.0f, 10.0f, maxSliderPos, minSliderPos);
        const float len = (i % 5 == 0) ? 7.0f : 4.0f;
        g.fillRect (juce::Rectangle<float> (groove.getX() - 6.0f - len, ty - 0.6f, len, 1.2f));
        g.fillRect (juce::Rectangle<float> (groove.getRight() + 6.0f, ty - 0.6f, len, 1.2f));
    }

    // Groove: an inked slot
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (groove.expanded (2.0f), grooveW * 0.5f + 2.0f);
    g.setColour (juce::Colour (0xff2a1d14));
    g.fillRoundedRectangle (groove, grooveW * 0.5f);

    // Fill: honey from zero (or the bottom) to the cap, glowing
    float fillFrom = minSliderPos;
    if (bipolar)
    {
        const double zeroProp = slider.valueToProportionOfLength (0.0);
        fillFrom = juce::jmap ((float) zeroProp, minSliderPos, maxSliderPos);
    }
    auto fill = groove.withTop (juce::jmin (fillFrom, sliderPos)).withBottom (juce::jmax (fillFrom, sliderPos));
    if (fill.getHeight() > 0.5f && slider.isEnabled())
    {
        g.setColour (Colours::accent.withAlpha (hover ? 0.4f : 0.25f));
        g.fillRoundedRectangle (fill.expanded (3.0f, 1.0f), 4.0f);
        g.setGradientFill (Ink::honey (fill));
        g.fillRoundedRectangle (fill, grooveW * 0.5f);
    }

    // The cap: an inked block with a honey line across, a hard shadow
    const float capW = juce::jmin (bounds.getWidth() - 4.0f, 30.0f);
    const auto cap = juce::Rectangle<float> (capW, 16.0f).withCentre ({ bounds.getCentreX(), sliderPos });
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (cap.translated (2.0f, 2.5f), 3.0f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (hover ? 0xff54442f : 0xff46362a), cap.getX(), cap.getY(),
                                             juce::Colour (0xff1c140e), cap.getX(), cap.getBottom(), false));
    g.fillRoundedRectangle (cap, 3.0f);
    g.setColour (Ink::ink);
    g.drawRoundedRectangle (cap, 3.0f, 1.8f);
    g.setColour (slider.isEnabled() ? Colours::accentBright : Colours::textFaint);
    g.fillRect (juce::Rectangle<float> (cap.getX() + 4.0f, cap.getCentreY() - 1.0f, cap.getWidth() - 8.0f, 2.0f));
}

//==============================================================================
void SwarmLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&,
                                             bool isMouseOver, bool isDown)
{
    auto r = button.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = button.getToggleState();
    const auto plate = roundedPlate (r, 5.0f);

    // artwork: < and > are the arrow buttons (the arrow is drawn in), the rest the bevelled button
    // (9-slice) - normal, hover (also = on), down
    const auto text = button.getButtonText();
    const float dim = button.isEnabled() ? 1.0f : 0.45f;
    if ((text == "<" || text == ">") && Skin::has ("arrow_left"))
    {
        const float side = juce::jmin (r.getWidth(), r.getHeight()) + 2.0f;
        Skin::draw (g, text == "<" ? "arrow_left" : "arrow_right", r.withSizeKeepingCentre (side, side), isDown ? dim * 0.75f : dim);
        if (isMouseOver && ! isDown)
        {
            g.setColour (Colours::accent.withAlpha (0.18f));
            g.fillRoundedRectangle (r.withSizeKeepingCentre (side, side).reduced (side * 0.14f), 3.0f);
        }
        return;
    }
    const auto art = isDown ? "button_down" : (isMouseOver || on) ? "button_hover" : "button_normal";
    if (Skin::drawNine (g, art, r.expanded (1.0f), 20.0f, juce::jmin (1.0f, r.getHeight() / 32.0f) * 0.8f, dim))
        return;

    // an inked cap: hard shadow, dark plate (honey when on), black rim
    const auto cap = r.reduced (1.0f, 1.0f).withTrimmedRight (2.0f).withTrimmedBottom (2.0f).translated (isDown ? 1.5f : 0.0f, isDown ? 2.0f : 0.0f);
    const auto capPlate = roundedPlate (cap, 5.0f);
    if (! isDown)
    {
        g.setColour (Ink::ink);
        g.fillPath (capPlate, juce::AffineTransform::translation (2.0f, 2.5f));
    }
    if (on)
        g.setGradientFill (Ink::honey (cap));
    else
        g.setGradientFill (juce::ColourGradient (juce::Colour (isMouseOver ? 0xff46362a : 0xff3a2c21), cap.getX(), cap.getY(),
                                                 juce::Colour (0xff1c140e), cap.getX(), cap.getBottom(), false));
    g.fillPath (capPlate);
    g.setColour (Ink::ink);
    g.strokePath (capPlate, juce::PathStrokeType (2.0f));
    juce::ignoreUnused (plate);
}

juce::Font SwarmLookAndFeel::getTextButtonFont (juce::TextButton& button, int buttonHeight)
{
    // a caption the heading font can write as it is (SAVE, TUNE, PLAY) gets it; anything else the label face
    const auto text = button.getButtonText();
    if (text.isNotEmpty() && headingText (text) == text)
        return heading (juce::jmin (19.0f, (float) buttonHeight * 0.72f));
    return label (juce::jmin (16.0f, (float) buttonHeight * 0.62f));
}

void SwarmLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool isMouseOver, bool)
{
    if ((button.getButtonText() == "<" || button.getButtonText() == ">") && Skin::has ("arrow_left"))
        return;   // the arrow is in the artwork
    g.setFont (getTextButtonFont (button, button.getHeight()));
    const bool on = button.getToggleState();
    const auto area = button.getLocalBounds().reduced (4, 0).withTrimmedRight (2).withTrimmedBottom (2)
                          .translated (button.isDown() ? 1 : 0, button.isDown() ? 2 : 0);
    g.setColour (on ? Ink::ink : isMouseOver ? Colours::accentBright : Ink::bone.withAlpha (button.isEnabled() ? 0.95f : 0.4f));
    g.drawText (button.getButtonText(), area, juce::Justification::centred, false);
}

//==============================================================================
void SwarmLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (juce::Colour (0xff15100c));
    g.setColour (Ink::ink);
    g.drawRect (0, 0, width, height, 2);
    g.setColour (Colours::accent.withAlpha (0.6f));
    g.drawRect (2, 2, width - 4, height - 4, 1);
}

juce::Font SwarmLookAndFeel::getPopupMenuFont()
{
    return font (17.0f);
}

void SwarmLookAndFeel::drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area,
                                                   const juce::String& sectionName)
{
    g.setFont (label (16.0f));
    g.setColour (Colours::accent);
    g.drawText (sectionName.toUpperCase(), area.reduced (12, 0), juce::Justification::bottomLeft, true);
}

void SwarmLookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator,
                                          bool isActive, bool isHighlighted, bool isTicked, bool hasSubMenu,
                                          const juce::String& text, const juce::String& shortcutKeyText,
                                          const juce::Drawable*, const juce::Colour*)
{
    if (isSeparator)
    {
        g.setColour (Colours::panelBorder);
        g.fillRect (area.reduced (8, 0).withSizeKeepingCentre (area.getWidth() - 16, 1));
        return;
    }

    auto r = area.reduced (2, 1);
    if (isHighlighted && isActive)
    {
        g.setColour (Colours::accent.withAlpha (0.16f));
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
    }

    auto textArea = r.reduced (10, 0);
    if (isTicked)
    {
        g.setColour (Colours::accent);
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ (float) textArea.getX() + 3.0f, (float) r.getCentreY() }));
    }
    textArea.removeFromLeft (12);

    g.setFont (getPopupMenuFont());
    g.setColour (! isActive ? Colours::textFaint : (isHighlighted || isTicked ? Colours::accentBright : Colours::text));
    g.drawFittedText (text, textArea, juce::Justification::centredLeft, 1);

    if (hasSubMenu)
    {
        juce::Path arrow;
        const float ax = (float) r.getRight() - 12.0f, ay = (float) r.getCentreY();
        arrow.addTriangle (ax - 3.0f, ay - 4.0f, ax - 3.0f, ay + 4.0f, ax + 2.0f, ay);
        g.fillPath (arrow);
    }
    else if (shortcutKeyText.isNotEmpty())
    {
        g.setColour (Colours::textDim);
        g.setFont (font (14.0f));
        g.drawText (shortcutKeyText, textArea, juce::Justification::centredRight, true);
    }
}

//==============================================================================
void SwarmLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    // a comic caption box: bone paper, black ink
    const auto r = juce::Rectangle<float> ((float) width, (float) height);
    g.setColour (Ink::bone);
    g.fillPath (roundedPlate (r, 3.0f));
    g.setColour (Ink::ink);
    g.strokePath (roundedPlate (r.reduced (1.0f), 3.0f), juce::PathStrokeType (2.0f));
    g.setColour (juce::Colour (0xff1a0d02));
    g.setFont (font (15.0f, true));
    g.drawFittedText (text, r.toNearestInt().reduced (8, 4), juce::Justification::centredLeft, 4);
}

juce::Rectangle<int> SwarmLookAndFeel::getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos,
                                                         juce::Rectangle<int> parentArea)
{
    const auto f = font (15.0f);
    const int w = juce::jmin (320, (int) juce::GlyphArrangement::getStringWidth (f, tipText) + 20);
    const int lines = 1 + (int) (juce::GlyphArrangement::getStringWidth (f, tipText) / 300.0f);
    const int h = 10 + lines * 18;

    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6,
                                 w, h).constrainedWithin (parentArea);
}

juce::Font SwarmLookAndFeel::getAlertWindowTitleFont()   { return font (20.0f, true); }
juce::Font SwarmLookAndFeel::getAlertWindowMessageFont() { return font (16.0f); }
juce::Font SwarmLookAndFeel::getAlertWindowFont()        { return font (16.0f); }
juce::Font SwarmLookAndFeel::getLabelFont (juce::Label& l)  { return font (juce::jmax (12.0f, l.getFont().getHeight())); }

void SwarmLookAndFeel::fillTextEditorBackground (juce::Graphics& g, int width, int height, juce::TextEditor&)
{
    g.setColour (Colours::inset);
    g.fillRoundedRectangle (0.0f, 0.0f, (float) width, (float) height, 4.0f);
}

void SwarmLookAndFeel::drawTextEditorOutline (juce::Graphics& g, int width, int height, juce::TextEditor& te)
{
    g.setColour (te.hasKeyboardFocus (true) ? Colours::accent : Colours::panelBorder);
    g.drawRoundedRectangle (0.5f, 0.5f, (float) width - 1.0f, (float) height - 1.0f, 4.0f, 1.0f);
}

void SwarmLookAndFeel::drawCornerResizer (juce::Graphics& g, int w, int h, bool isMouseOver, bool isMouseDragging)
{
    // three inked scratches in the corner, honey when grabbed
    const float s = (float) juce::jmin (w, h);
    for (int k = 1; k <= 3; ++k)
    {
        const float d = s * 0.28f * (float) k;
        const juce::Line<float> line ((float) w - d, (float) h - 2.0f, (float) w - 2.0f, (float) h - d);
        g.setColour (Ink::ink);
        g.drawLine (line, 3.4f);
        g.setColour ((isMouseOver || isMouseDragging) ? Colours::accentBright : Colours::accent.withAlpha (0.55f));
        g.drawLine (line, 1.4f);
    }
}
