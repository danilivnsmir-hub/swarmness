#include "Pages.h"
#include "PageHelpers.h"

using namespace Theme;
using namespace PageHelpers;

//==============================================================================
//==============================================================================
//==============================================================================
namespace
{
    /** A cabinet drawn small: a box and its speakers (count 1, 2 or 4; slanted = the BRIT's angled top). */
    void drawCabIcon (juce::Graphics& g, juce::Rectangle<float> box, int speakers, bool slanted, juce::Colour line)
    {
        juce::Path outline;
        if (slanted)
        {
            outline.startNewSubPath (box.getX(), box.getY() + box.getHeight() * 0.18f);
            outline.lineTo (box.getRight(), box.getY());
            outline.lineTo (box.getRight(), box.getBottom());
            outline.lineTo (box.getX(), box.getBottom());
            outline.closeSubPath();
        }
        else
            outline.addRoundedRectangle (box, 2.5f);
        g.setColour (line);
        g.strokePath (outline, juce::PathStrokeType (1.3f));
        const int cols = speakers == 1 ? 1 : 2, rows = speakers == 4 ? 2 : 1;
        const float cw = box.getWidth() / (float) cols, ch = (box.getHeight() - (slanted ? box.getHeight() * 0.1f : 0.0f)) / (float) rows;
        const float rad = juce::jmin (cw, ch) * 0.34f;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c)
            {
                const juce::Point<float> p (box.getX() + cw * ((float) c + 0.5f), box.getBottom() - ch * ((float) (rows - r) - 0.5f));
                g.drawEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (p), 1.1f);
                g.fillEllipse (juce::Rectangle<float> (rad * 0.6f, rad * 0.6f).withCentre (p));
            }
    }
}

CabPicker::CabPicker()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("The cabinet: 1x12 and 2x12 open-back combos, 4x12 BRIT (warm, mid-forward), 4x12 MOD (tight, aggressive upper mids), "
                "or IR - your own impulse responses");
}

void CabPicker::bind (juce::RangedAudioParameter& p)
{
    attachment.reset();
    attachment = std::make_unique<juce::ParameterAttachment> (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, p.paramID);
}

juce::Rectangle<float> CabPicker::cell (int i) const
{
    if (getHeight() > getWidth())   // a column
    {
        const float h = (float) getHeight() / (float) CabBlock::numTypes;
        return { 0.0f, h * (float) i, (float) getWidth(), h };
    }
    const float w = (float) getWidth() / (float) CabBlock::numTypes;
    return { w * (float) i, 0.0f, w, (float) getHeight() };
}

void CabPicker::paint (juce::Graphics& g)
{
    static const char* names[] { "1x12", "2x12", "4x12 BRIT", "4x12 MOD", "IR" };
    for (int i = 0; i < CabBlock::numTypes; ++i)
    {
        const auto c = cell (i).reduced (4.0f, 2.0f);
        const bool on = i == selected;
        // an inked plate per cabinet: the picked one in the rig's colour with dark lines on it
        juce::Path plate;
        plate.addRoundedRectangle (c, 5.0f);
        g.setColour (Ink::ink);
        g.fillPath (plate, juce::AffineTransform::translation (2.0f, 3.0f));
        g.setColour (on ? colour : juce::Colour (i == hovered ? 0xff33251a : 0xff241812));
        g.fillPath (plate);
        g.setColour (Ink::ink);
        g.strokePath (plate, juce::PathStrokeType (on ? 2.4f : 2.0f));
        const auto line = on ? Ink::ink : (i == hovered ? Ink::bone : Colours::textDim);
        auto art = c.reduced (6.0f, 4.0f).withTrimmedBottom (13.0f);
        if (i == CabBlock::ir)
        {
            // an impulse: a spike and its decay
            juce::Path p;
            const float x0 = art.getX() + 4.0f, mid = art.getCentreY() + 3.0f;
            p.startNewSubPath (x0, mid);
            for (int k = 0; k <= 24; ++k)
            {
                const float x = x0 + (art.getWidth() - 8.0f) * (float) k / 24.0f;
                const float a = (k == 1 ? -1.0f : std::sin ((float) k * 1.7f) * std::exp (-(float) k / 6.0f)) * art.getHeight() * 0.45f;
                p.lineTo (x, mid + a);
            }
            g.setColour (line);
            g.strokePath (p, juce::PathStrokeType (1.3f));
        }
        else
        {
            const auto box = art.withSizeKeepingCentre (i <= CabBlock::open2x12 ? art.getHeight() * (i == 0 ? 1.0f : 1.6f) : art.getHeight() * 1.05f, art.getHeight());
            drawCabIcon (g, box, i == 0 ? 1 : (i == 1 ? 2 : 4), i == CabBlock::brit4x12, line);
        }
        g.setFont (label (10.5f));
        g.setColour (on ? Ink::ink : Colours::textDim);
        g.drawText (names[i], c.withTop (c.getBottom() - 14.0f), juce::Justification::centred, false);
    }
}

void CabPicker::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || e.mods.isPopupMenu())
        return;
    for (int i = 0; i < CabBlock::numTypes; ++i)
        if (cell (i).contains (e.position))
            attachment->setValueAsCompleteGesture ((float) i);
}

void CabPicker::mouseMove (const juce::MouseEvent& e)
{
    int h = -1;
    for (int i = 0; i < CabBlock::numTypes; ++i)
        if (cell (i).contains (e.position))
            h = i;
    if (h != hovered)
    {
        hovered = h;
        repaint();
    }
}

//==============================================================================
SpeakerFace::SpeakerFace()
{
    setTooltip ("MIC: drag the mic from the dust cap (the centre: bright, aggressive) to the edge of the cone (darker, smoother). "
                "Double-click = the default. With DUAL the other rig's mic shows faint");
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
}

void SpeakerFace::bind (juce::RangedAudioParameter& mine, juce::RangedAudioParameter* other, juce::Colour mineColour, juce::Colour otherColourIn)
{
    attachment.reset();
    otherAttachment.reset();
    param = &mine;
    colour = mineColour;
    otherColour = otherColourIn;
    attachment = std::make_unique<juce::ParameterAttachment> (mine, [this] (float v) { mic = v * 0.01f; repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    if (other != nullptr)
    {
        otherAttachment = std::make_unique<juce::ParameterAttachment> (*other, [this] (float v) { otherMic = v * 0.01f; repaint(); }, nullptr);
        otherAttachment->sendInitialUpdate();
    }
    MidiLearnable::tag (*this, mine.paramID);
}

juce::Point<float> SpeakerFace::centre() const { return getLocalBounds().toFloat().withTrimmedBottom (18.0f).getCentre(); }
float SpeakerFace::radius() const               { return juce::jmin ((float) getWidth(), (float) getHeight() - 18.0f) * 0.44f; }

float SpeakerFace::micFrom (juce::Point<float> p) const
{
    const float capR = radius() * 0.2f;
    return juce::jlimit (0.0f, 1.0f, (p.getDistanceFrom (centre()) - capR * 0.5f) / (radius() * 0.92f - capR * 0.5f));
}

void SpeakerFace::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    drawInset (g, r, 6.0f);
    // the grille cloth behind
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (r.reduced (2.0f).toNearestInt());
        g.setColour (Colours::text.withAlpha (0.035f));
        for (float x = r.getX() - r.getHeight(); x < r.getRight(); x += 6.0f)
            g.drawLine (x, r.getBottom(), x + r.getHeight(), r.getY(), 1.0f);
    }
    const auto c = centre();
    const float R = radius(), capR = R * 0.2f;
    const auto disc = juce::Rectangle<float> (R * 2.0f, R * 2.0f).withCentre (c);
    // the speaker drawn once per size: an inked surround with bolts, a dark cone with rings and halftone, a honey dust cap
    Ink::cached (g, "speaker", disc.expanded (8.0f), [c, R, capR, disc] (juce::Graphics& ig)
    {
        ig.setColour (Ink::ink);
        ig.fillEllipse (disc.expanded (6.0f).translated (3.0f, 4.0f));
        ig.setColour (juce::Colour (0xff241a12));
        ig.fillEllipse (disc.expanded (6.0f));
        ig.setColour (Ink::ink);
        ig.drawEllipse (disc.expanded (6.0f), 2.4f);
        for (int k = 0; k < 8; ++k)
        {
            const float a = juce::MathConstants<float>::twoPi * ((float) k + 0.5f) / 8.0f;
            const auto bolt = juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ c.x + std::cos (a) * (R + 3.0f), c.y + std::sin (a) * (R + 3.0f) });
            ig.setColour (Ink::bone.withAlpha (0.55f));
            ig.fillEllipse (bolt);
            ig.setColour (Ink::ink);
            ig.drawEllipse (bolt, 1.0f);
        }
        ig.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a2a1e), c.x - R * 0.4f, c.y - R * 0.5f, juce::Colour (0xff0b0806), c.x + R, c.y + R, true));
        ig.fillEllipse (disc);
        juce::Path cone;
        cone.addEllipse (disc);
        Ink::halftone (ig, cone, disc, Ink::ink.withAlpha (0.6f), 4.0f, [c, R] (juce::Point<float> p)
        {
            return ((p.x - c.x) + (p.y - c.y)) / (2.0f * R) + 0.15f;
        });
        for (float k : { 0.86f, 0.66f, 0.46f })
        {
            ig.setColour (Ink::ink.withAlpha (0.8f));
            ig.drawEllipse (juce::Rectangle<float> (R * 2.0f * k, R * 2.0f * k).withCentre (c), 1.6f);
            ig.setColour (Ink::bone.withAlpha (0.08f));
            ig.drawEllipse (juce::Rectangle<float> (R * 2.0f * k, R * 2.0f * k).withCentre (c.translated (-1.0f, -1.0f)), 0.8f);
        }
        ig.setColour (Ink::ink);
        ig.drawEllipse (disc, 2.4f);
        const auto capBox = juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (c);
        ig.setGradientFill (Ink::honey (capBox));
        ig.fillEllipse (capBox);
        juce::Path capShine;
        capShine.addCentredArc (c.x, c.y, capR * 0.62f, capR * 0.62f, 0.0f, juce::degreesToRadians (-80.0f), juce::degreesToRadians (-15.0f), true);
        ig.setColour (juce::Colour (0xfffff1bd));
        ig.strokePath (capShine, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        ig.setColour (Ink::ink);
        ig.drawEllipse (capBox, 2.0f);
    });

    // live: the cap glows with the amp's output, a ring runs out over the cone
    if (shownPulse > 0.02f)
    {
        Ink::glow (g, c, capR * 1.4f, shownPulse);
        const float ringR = capR + (R - capR) * (1.0f - shownPulse);
        g.setColour (Colours::accentBright.withAlpha (0.55f * shownPulse));
        g.drawEllipse (juce::Rectangle<float> (ringR * 2.0f, ringR * 2.0f).withCentre (c), 2.0f);
    }

    // the mics: a ray each (this rig up-right, the other down-left), a dot where it points
    auto pointFor = [&] (float m, float angle)
    {
        const float d = capR * 0.5f + m * (R * 0.92f - capR * 0.5f);
        return juce::Point<float> (c.x + std::cos (angle) * d, c.y - std::sin (angle) * d);
    };
    const float mine = juce::MathConstants<float>::pi * 0.25f, theirs = mine + juce::MathConstants<float>::pi;
    if (showOther)
    {
        const auto p = pointFor (otherMic, theirs);
        g.setColour (otherColour.withAlpha (0.35f));
        g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (p));
    }
    const auto edge = pointFor (1.0f, mine), cap = pointFor (0.0f, mine);
    juce::Path ray;
    ray.startNewSubPath (cap);
    ray.lineTo (edge);
    Ink::dashed (g, ray, colour.withAlpha (0.6f), 1.2f, 4.0f, 3.0f);
    const auto p = pointFor (mic, mine);
    Ink::glow (g, p, 11.0f, 0.9f);
    g.setColour (Ink::ink);
    g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre (p.translated (1.5f, 2.0f)));
    g.setColour (colour);
    g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p));
    g.setColour (Ink::ink);
    g.drawEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p), 2.0f);
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (p.translated (-2.5f, -2.5f)));

    g.setFont (label (11.0f));
    g.setColour (juce::Colour (0xff8a7458));
    g.drawText ("CAP", juce::Rectangle<float> (60.0f, 12.0f).withCentre (c.translated (0.0f, capR + 9.0f)), juce::Justification::centred, false);
    const auto foot = r.withTop (r.getBottom() - 18.0f);
    g.setColour (Colours::textDim);
    g.drawText ("MIC  " + juce::String (juce::roundToInt (mic * 100.0f)) + (mic < 0.15f ? "  -  on the cap" : mic > 0.85f ? "  -  at the edge" : ""),
                foot, juce::Justification::centred, false);
}

void SpeakerFace::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || e.mods.isPopupMenu()) return;
    held = true;
    attachment->beginGesture();
    attachment->setValueAsPartOfGesture (micFrom (e.position) * 100.0f);
}

void SpeakerFace::mouseDrag (const juce::MouseEvent& e)
{
    if (attachment != nullptr && held)
        attachment->setValueAsPartOfGesture (micFrom (e.position) * 100.0f);
}

void SpeakerFace::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (held, false) && attachment != nullptr)
        attachment->endGesture();
}

void SpeakerFace::mouseDoubleClick (const juce::MouseEvent&)
{
    if (attachment != nullptr && param != nullptr)
        attachment->setValueAsCompleteGesture (param->convertFrom0to1 (param->getDefaultValue()));
}

//==============================================================================
DistanceRail::DistanceRail()
{
    setTooltip ("DISTANCE: drag the mic from right on the grille (proximity bass) back into the room (a floor reflection, lighter bass)");
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

void DistanceRail::bind (juce::RangedAudioParameter& mine, juce::RangedAudioParameter* other, juce::Colour mineColour, juce::Colour otherColourIn)
{
    attachment.reset();
    otherAttachment.reset();
    colour = mineColour;
    otherColour = otherColourIn;
    attachment = std::make_unique<juce::ParameterAttachment> (mine, [this] (float v) { dist = v * 0.01f; repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    if (other != nullptr)
    {
        otherAttachment = std::make_unique<juce::ParameterAttachment> (*other, [this] (float v) { otherDist = v * 0.01f; repaint(); }, nullptr);
        otherAttachment->sendInitialUpdate();
    }
    MidiLearnable::tag (*this, mine.paramID);
}

float DistanceRail::yFor (float v) const   { return (float) getHeight() - 30.0f - v * ((float) getHeight() - 58.0f); }
float DistanceRail::valueAt (float y) const { return juce::jlimit (0.0f, 1.0f, ((float) getHeight() - 30.0f - y) / ((float) getHeight() - 58.0f)); }

void DistanceRail::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    drawInset (g, r, 6.0f);
    const float x = r.getX() + 26.0f;
    g.setFont (font (11.0f, true));
    g.setColour (Colours::textFaint);
    g.drawText ("ROOM", juce::Rectangle<float> (r.getX(), r.getY() + 4.0f, r.getWidth(), 14.0f), juce::Justification::centred, false);
    g.drawText ("GRILLE", juce::Rectangle<float> (r.getX(), r.getBottom() - 18.0f, r.getWidth(), 14.0f), juce::Justification::centred, false);
    const auto slot = juce::Rectangle<float> (x - 3.5f, yFor (1.0f), 7.0f, yFor (0.0f) - yFor (1.0f));
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (slot.expanded (1.5f), 4.0f);
    g.setColour (juce::Colour (0xff2a1d14));
    g.fillRoundedRectangle (slot.reduced (1.5f), 2.5f);
    g.setColour (Ink::bone.withAlpha (0.35f));
    for (int k = 0; k <= 6; ++k)
        g.fillRect (juce::Rectangle<float> (x + 7.0f, yFor ((float) k / 6.0f) - 0.75f, k % 3 == 0 ? 8.0f : 5.0f, 1.5f));
    auto cm = [] (float v) { return juce::String (juce::jmax (1, juce::roundToInt (v * 30.0f))) + " cm"; };
    if (showOther)
    {
        g.setColour (otherColour.withAlpha (0.35f));
        g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ x, yFor (otherDist) }));
    }
    const juce::Point<float> p (x, yFor (dist));
    Ink::glow (g, p, 9.0f, 0.9f);
    g.setColour (Ink::ink);
    g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p.translated (1.5f, 2.0f)));
    g.setColour (colour);
    g.fillEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre (p));
    g.setColour (Ink::ink);
    g.drawEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre (p), 2.0f);
    g.setFont (label (13.0f));
    g.setColour (Ink::bone);
    g.drawText (cm (dist), juce::Rectangle<float> (x + 16.0f, p.y - 8.0f, r.getRight() - x - 18.0f, 16.0f), juce::Justification::centredLeft, false);
}

void DistanceRail::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || e.mods.isPopupMenu()) return;
    held = true;
    attachment->beginGesture();
    attachment->setValueAsPartOfGesture (valueAt (e.position.y) * 100.0f);
}

void DistanceRail::mouseDrag (const juce::MouseEvent& e)
{
    if (attachment != nullptr && held)
        attachment->setValueAsPartOfGesture (valueAt (e.position.y) * 100.0f);
}

void DistanceRail::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (held, false) && attachment != nullptr)
        attachment->endGesture();
}

//==============================================================================
Crossfader::Crossfader()
{
    setTooltip ("IR 1 <-> IR 2: the blend of the two IRs (IR 2 is time-aligned to IR 1, so the blend does not comb-filter). Double-click = half and half");
    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
}

void Crossfader::bind (juce::RangedAudioParameter& p)
{
    attachment.reset();
    param = &p;
    attachment = std::make_unique<juce::ParameterAttachment> (p, [this] (float v) { value = v; repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, p.paramID);
}

juce::Rectangle<float> Crossfader::track() const { return getLocalBounds().toFloat().reduced (24.0f, 0.0f).withSizeKeepingCentre ((float) getWidth() - 48.0f, 6.0f); }
float Crossfader::valueAt (float x) const        { const auto t = track(); return juce::jlimit (0.0f, 100.0f, (x - t.getX()) / t.getWidth() * 100.0f); }

void Crossfader::paint (juce::Graphics& g)
{
    const auto t = track();
    g.setFont (displayFont (18.0f));
    g.setColour (Colours::textDim);
    g.drawText ("1", juce::Rectangle<float> (0.0f, 0.0f, 20.0f, (float) getHeight()), juce::Justification::centred, false);
    g.drawText ("2", juce::Rectangle<float> ((float) getWidth() - 20.0f, 0.0f, 20.0f, (float) getHeight()), juce::Justification::centred, false);
    // an inked slot, honey from IR 1 to the cap, an inked cap with the rig's colour across it
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (t.expanded (2.0f), 5.0f);
    g.setColour (juce::Colour (0xff2a1d14));
    g.fillRoundedRectangle (t, 3.0f);
    g.setColour (Ink::bone.withAlpha (0.4f));
    g.fillRect (juce::Rectangle<float> (t.getCentreX() - 0.75f, t.getY() - 6.0f, 1.5f, t.getHeight() + 12.0f));
    const float x = t.getX() + t.getWidth() * value * 0.01f;
    g.setGradientFill (Ink::honey (t));
    g.fillRoundedRectangle (t.withRight (x), 3.0f);
    const auto cap = juce::Rectangle<float> (14.0f, (float) getHeight() - 6.0f).withCentre ({ x, t.getCentreY() });
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (cap.translated (2.0f, 2.5f), 3.0f);
    g.setColour (juce::Colour (0xff46362a));
    g.fillRoundedRectangle (cap, 3.0f);
    g.setColour (Ink::ink);
    g.drawRoundedRectangle (cap, 3.0f, 1.8f);
    g.setColour (colour);
    g.fillRect (cap.withSizeKeepingCentre (2.0f, cap.getHeight() - 8.0f));
}

void Crossfader::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || e.mods.isPopupMenu()) return;
    held = true;
    attachment->beginGesture();
    attachment->setValueAsPartOfGesture (valueAt (e.position.x));
}

void Crossfader::mouseDrag (const juce::MouseEvent& e)
{
    if (attachment != nullptr && held)
        attachment->setValueAsPartOfGesture (valueAt (e.position.x));
}

void Crossfader::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (held, false) && attachment != nullptr)
        attachment->endGesture();
}

void Crossfader::mouseDoubleClick (const juce::MouseEvent&)
{
    if (attachment != nullptr)
        attachment->setValueAsCompleteGesture (50.0f);
}
