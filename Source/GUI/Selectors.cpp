#include "Controls.h"
#include "Ink.h"
#include "../Parameters.h"

using namespace Theme;

//==============================================================================
ChoicePill::ChoicePill (juce::RangedAudioParameter& param, juce::String c, juce::StringArray l)
    : caption (std::move (c)), labels (std::move (l))
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    attachment = std::make_unique<juce::ParameterAttachment> (param, [this] (float v)
    {
        const int index = juce::jlimit (0, juce::jmax (0, labels.size() - 1), juce::roundToInt (v));
        if (index != selected) { selected = index; repaint(); }
    }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, param.paramID);
}

void ChoicePill::paint (juce::Graphics& g)
{
    using namespace Theme;
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    const auto shape = pillShape (r);
    if (Skin::drawThree (g, "pill_off", r.expanded (1.0f, 1.0f), 22.0f))
    {
        if (hover)
        {
            g.setColour (Colours::accent.withAlpha (0.12f));
            g.fillRoundedRectangle (r.reduced (2.0f), r.getHeight() * 0.5f);
        }
    }
    else
    {
        g.setColour (juce::Colour (hover ? 0xff3a2c21 : 0xff2a1e15));
        g.fillPath (shape);
        g.setColour (Ink::ink);
        g.strokePath (shape, juce::PathStrokeType (2.0f));
    }
    // CAPTION (dim)  VALUE (honey)  v
    auto text = r.withTrimmedLeft (r.getHeight() * 0.5f + 2.0f).withTrimmedRight (r.getHeight() * 0.5f + 8.0f);
    g.setFont (font (12.0f, true));
    g.setColour (Colours::textDim);
    const float capW = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), caption) + 6.0f;
    g.drawText (caption, text.removeFromLeft (capW), juce::Justification::centredLeft, false);
    g.setFont (font (14.0f, true));
    g.setColour (hover ? Ink::bone : Colours::accentBright);
    g.drawText (labels[selected], text, juce::Justification::centred, true);
    const float ax = r.getRight() - r.getHeight() * 0.5f - 5.0f, ay = r.getCentreY();
    juce::Path arrow;
    arrow.addTriangle (ax - 4.0f, ay - 2.0f, ax + 4.0f, ay - 2.0f, ax, ay + 3.0f);
    g.setColour (hover ? Ink::bone : Colours::textDim);
    g.fillPath (arrow);
}

void ChoicePill::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu())
        return;
    juce::PopupMenu m;
    for (int i = 0; i < labels.size(); ++i)
        m.addItem (i + 1, labels[i], true, i == selected);
    juce::Component::SafePointer<ChoicePill> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r)
    {
        if (safe != nullptr && r > 0 && safe->attachment != nullptr)
            safe->attachment->setValueAsCompleteGesture ((float) (r - 1));
    });
}

//==============================================================================
SegmentedChoice::SegmentedChoice (juce::RangedAudioParameter& param, juce::StringArray l)
    : SegmentedChoice (std::move (l))
{
    attachment = std::make_unique<juce::ParameterAttachment> (param, [this] (float v) { setSelectedIndex (segmentForValue (juce::roundToInt (v))); }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, param.paramID);
}

SegmentedChoice::SegmentedChoice (juce::StringArray l) : labels (std::move (l))
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void SegmentedChoice::bind (juce::RangedAudioParameter& param)
{
    attachment.reset();
    attachment = std::make_unique<juce::ParameterAttachment> (param, [this] (float v) { setSelectedIndex (segmentForValue (juce::roundToInt (v))); }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, param.paramID);
}


void SegmentedChoice::setValueOrder (std::vector<int> valuesPerSegment)
{
    segmentValues = std::move (valuesPerSegment);
    if (attachment != nullptr)
        attachment->sendInitialUpdate();
}

void SegmentedChoice::setSelectedIndex (int index)
{
    if (index != selected)
    {
        selected = index;
        repaint();
    }
}

int SegmentedChoice::indexAt (juce::Point<float> p) const
{
    if (labels.isEmpty()) return -1;
    const float w = (float) getWidth() / (float) labels.size();
    return juce::jlimit (0, labels.size() - 1, (int) (p.x / w));
}

void SegmentedChoice::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled() || e.mods.isPopupMenu()) return;
    const int index = indexAt (e.position);
    if (attachment != nullptr)
        attachment->setValueAsCompleteGesture ((float) valueForSegment (index));
    else
        setSelectedIndex (index);
    if (onSelect != nullptr)
        onSelect (index);
}

void SegmentedChoice::mouseMove (const juce::MouseEvent& e)
{
    const int h = indexAt (e.position);
    if (h != hovered) { hovered = h; repaint(); }
}

void SegmentedChoice::mouseExit (const juce::MouseEvent&)
{
    hovered = -1;
    repaint();
}

void SegmentedChoice::setDimmed (std::vector<bool> faint)
{
    if (faint != dimmed)
    {
        dimmed = std::move (faint);
        repaint();
    }
}

void SegmentedChoice::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const auto outline = pillShape (r);
    // artwork: the slot with bevelled ends and an amber plate on the chosen segment
    const bool art = Skin::drawThree (g, "segment_bg", r.expanded (1.0f), 28.0f);
    if (! art)
    {
        g.setColour (juce::Colour (0xff140b06));
        g.fillPath (outline);
    }

    const float w = r.getWidth() / (float) labels.size();
    for (int i = 0; i < labels.size(); ++i)
    {
        auto seg = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight()).reduced (2.5f);

        if (i == selected)
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (pillShape (r.reduced (2.5f)));
            if (! Skin::drawNine (g, "segment_on", seg.expanded (1.0f), 12.0f, juce::jmin (1.0f, seg.getHeight() / 24.0f)))
            {
                g.setGradientFill (Ink::honey (seg));
                g.fillRoundedRectangle (seg, 3.0f);
                g.setColour (Ink::ink);
                g.drawRoundedRectangle (seg, 3.0f, 1.6f);
            }
        }
        else if (i == hovered)
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (pillShape (r.reduced (2.5f)));
            g.setColour (Colours::accent.withAlpha (0.08f));
            g.fillRect (seg);
        }

        if (i > 0 && i != selected && i - 1 != selected && ! art)
        {
            g.setColour (Colours::panelBorder);
            g.drawVerticalLine ((int) seg.getX() - 2, seg.getY() + 5.0f, seg.getBottom() - 5.0f);
        }

        g.setFont (font (juce::jmin (16.0f, r.getHeight() * 0.6f), true));
        const bool faint = i < (int) dimmed.size() && dimmed[(size_t) i];
        g.setColour (i == selected ? Ink::ink : (i == hovered ? Ink::bone : Colours::textDim.withMultipliedAlpha (faint ? 0.35f : 1.0f)));
        g.drawFittedText (labels[i], seg.toNearestInt(), juce::Justification::centred, 1, 0.75f);
    }
    if (! art)
    {
        g.setColour (Ink::ink);
        g.strokePath (outline, juce::PathStrokeType (2.0f));
    }
}
