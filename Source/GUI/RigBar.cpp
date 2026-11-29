#include "RigBar.h"
#include "../PluginProcessor.h"

using namespace Theme;

RigBar::RigBar (SwarmnessAudioProcessor& p) : processor (p), state (p.getAPVTS())
{
    using namespace ParamIDs;
    for (int r = 0; r < 2; ++r)
    {
        auto& c = cards[(size_t) r];
        const char* levelId = r == 0 ? rigALevel : rigBLevel;
        const char* panId = r == 0 ? rigAPan : rigBPan;
        const juce::String letter (r == 0 ? "A" : "B");
        c.level.colour = c.pan.colour = colourOf (r);
        c.level.setSliderStyle (juce::Slider::LinearHorizontal);
        c.pan.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        c.pan.isPan = true;
        for (auto* s : { &c.level, &c.pan })
        {
            s->setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            s->setMouseCursor (juce::MouseCursor::PointingHandCursor);
            addAndMakeVisible (*s);
        }
        c.levelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, levelId, c.level);
        c.panAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, panId, c.pan);
        c.level.setDoubleClickReturnValue (true, 0.0);
        if (auto* prm = state.getParameter (panId))
            c.pan.setDoubleClickReturnValue (true, prm->convertFrom0to1 (prm->getDefaultValue()));
        c.level.setTooltip ("LEVEL of rig " + letter + " in the mix (all the way down = off; double-click = 0 dB)");
        c.pan.setTooltip ("PAN of rig " + letter + ": left .. centre .. right, equal power (double-click = its default)");
        MidiLearnable::tag (c.level, levelId);
        MidiLearnable::tag (c.pan, panId);
    }

    auto attach = [this] (juce::Button& b, const char* id, const juce::String& tip)
    {
        addAndMakeVisible (b);
        b.setTooltip (tip);
        MidiLearnable::tag (b, id);
        buttonAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id, b));
    };
    attach (dualToggle, rigDual, "DUAL: two rigs - rig B's amp and cabinet next to rig A's, mixed by the LEVEL and PAN in the cards. "
                                 "Twice the CPU of the AMP and the CAB. Off: only rig A plays (B can still be set up)");
    attach (doubleToggle, rigBDouble, "DBL (double): rig B hears the guitar a few ms later, drifting slowly - like a second take. "
                                      "Two rigs of the same kind only sound wide with it");
    copyButton.setTooltip ("COPY A > B: rig B becomes a copy of rig A - every knob, the capture and the IRs - to change a thing or two in B. "
                           "Changed your mind? UNDO (Cmd/Ctrl+Z) gives B back");
    copyButton.onClick = [this]
    {
        processor.copyRig (0, 1);
        selectRig (1);
    };
    addAndMakeVisible (copyButton);
    for (auto* c : { &cards[0].level, &cards[0].pan, &cards[1].level, &cards[1].pan })
        c->setInterceptsMouseClicks (true, false);
    rig = processor.getUiRig();
    tick();
}

juce::Colour RigBar::colourOf (int r) const
{
    return r == 1 ? Colours::venom : Colours::accent;
}

juce::String RigBar::ampName (int r) const
{
    const int ch = juce::roundToInt (state.getRawParameterValue (ParamIDs::ampIdsFor (r).channel)->load());
    if (ch < AmpBlock::nam)
        return AmpBlock::channelModel (ch);
    const auto d = processor.getNamModelDescription (r == 1 ? SwarmnessAudioProcessor::namAmpB : SwarmnessAudioProcessor::namAmpA)
                       .upToFirstOccurrenceOf ("  -  ", false, false);
    return d.isNotEmpty() ? d : juce::String ("NAM");
}

juce::String RigBar::cabName (int r) const
{
    static const char* cabs[] { "1x12", "2x12", "4x12 brit", "4x12 mod" };
    const int type = juce::roundToInt (state.getRawParameterValue (ParamIDs::cabIdsFor (r).type)->load());
    return type >= CabBlock::ir ? juce::String ("IR") : juce::String (cabs[juce::jlimit (0, 3, type)]);
}

void RigBar::selectRig (int r)
{
    rig = r == 1 ? 1 : 0;
    processor.setUiRig (rig);
    markPicked();
    repaint();
    if (onRigChanged != nullptr)
        onRigChanged (rig);
}

void RigBar::tick()
{
    bool dirty = false;
    if (processor.getUiRig() != rig)
    {
        rig = processor.getUiRig();
        dirty = true;
    }
    const bool nowDual = state.getRawParameterValue (ParamIDs::rigDual)->load() > 0.5f;
    if (nowDual != dual || ! shownOnce)
    {
        dual = nowDual;
        shownOnce = true;
        for (auto* c : std::initializer_list<juce::Component*> { &cards[1].level, &cards[1].pan, &doubleToggle, &cards[0].pan })
            c->setAlpha (dual ? 1.0f : 0.4f);
        dirty = true;
    }
    for (int r = 0; r < 2; ++r)
    {
        auto& c = cards[(size_t) r];
        const auto a = ampName (r), cb = cabName (r);
        if (a != c.amp || cb != c.cab)
        {
            c.amp = a;
            c.cab = cb;
            dirty = true;
        }
    }
    markPicked();
    if (dirty)
        repaint();
}

void RigBar::markPicked()
{
    // the picked card's LEVEL / PAN sit on the rig's colour: drawn in ink
    for (int k = 0; k < 2; ++k)
    {
        auto& c = cards[(size_t) k];
        if (const bool picked = k == rig; c.level.onColour != picked)
        {
            c.level.onColour = c.pan.onColour = picked;
            c.level.repaint();
            c.pan.repaint();
        }
    }
}

void RigBar::resized()
{
    // from the right: COPY A > B, DUAL, then the two cards share what is left (B a little wider: it has DBL)
    auto r = getLocalBounds();
    copyButton.setBounds (r.removeFromRight (96).withSizeKeepingCentre (96, 26));
    r.removeFromRight (8);
    dualToggle.setBounds (r.removeFromRight (76).withSizeKeepingCentre (76, 26));
    r.removeFromRight (10);
    const int gap = 8, widthB = (r.getWidth() - gap) * 55 / 100;
    cards[1].area = r.removeFromRight (widthB);
    r.removeFromRight (gap);
    cards[0].area = r;
    for (int k = 0; k < 2; ++k)
    {
        // inside a card, from its right edge: DBL (B), PAN, the LEVEL fader; the letter and the names take the rest
        auto& c = cards[(size_t) k];
        auto a = c.area.reduced (10, 0);
        if (k == 1)
        {
            doubleToggle.setBounds (a.removeFromRight (56).withSizeKeepingCentre (56, 22));
            a.removeFromRight (8);
        }
        c.pan.setBounds (a.removeFromRight (28).withSizeKeepingCentre (28, 28));
        a.removeFromRight (10);
        const int levelW = juce::jlimit (56, 84, a.getWidth() - 24 - 72);
        c.level.setBounds (a.removeFromRight (levelW).withSizeKeepingCentre (levelW, 28).translated (0, 3));
        a.removeFromRight (8);
        c.names = a;
    }
}

void RigBar::paint (juce::Graphics& g)
{
    for (int k = 0; k < 2; ++k)
    {
        auto& c = cards[(size_t) k];
        const auto a = c.area.toFloat().reduced (0.5f);
        const bool picked = k == rig, live = k == 0 || dual;
        const auto colour = colourOf (k);
        // an inked plate: filled with the rig's colour when picked (dark lettering on it), dark otherwise
        juce::Path plate;
        plate.addRoundedRectangle (a, 5.0f);
        g.setColour (Ink::ink);
        g.fillPath (plate, juce::AffineTransform::translation (2.0f, 3.0f));
        g.setColour (picked ? colour.withMultipliedAlpha (live ? 1.0f : 0.6f) : juce::Colour (0xff241812));
        g.fillPath (plate);
        g.setColour (Ink::ink);
        g.strokePath (plate, juce::PathStrokeType (picked ? 2.8f : 2.2f));

        auto t = c.names.toFloat();
        g.setFont (heading (26.0f));
        g.setColour (picked ? Ink::ink : colour.withAlpha (live ? 1.0f : 0.45f));
        g.drawText (k == 0 ? "A" : "B", t.removeFromLeft (18.0f), juce::Justification::centredLeft, false);
        t.removeFromLeft (6.0f);
        auto names = t.reduced (0.0f, 4.0f);
        g.setFont (font (12.5f, true));
        g.setColour (picked ? Ink::ink : Ink::bone.withAlpha (live ? 0.92f : 0.45f));
        g.drawFittedText (c.amp, names.removeFromTop (names.getHeight() * 0.5f).toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);
        g.setFont (font (11.5f, true));
        g.setColour (picked ? juce::Colour (0xff3a1806) : Colours::textDim.withAlpha (live ? 1.0f : 0.5f));
        g.drawFittedText (c.cab, names.toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);
    }
}

void RigBar::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    for (int k = 0; k < 2; ++k)
        if (cards[(size_t) k].area.contains (e.getPosition()) && k != rig)
            selectRig (k);
}

void RigBar::RigSlider::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const float t = (float) valueToProportionOfLength (getValue());
    const auto colour = onColour ? Ink::ink : this->colour;
    const auto slotColour = onColour ? Ink::ink.withAlpha (0.35f) : Colours::inset;
    if (isPan)
    {
        // a small dial: the arc from the centre to where it points
        const auto c = r.getCentre();
        const float rad = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f - 2.0f;
        const float a0 = juce::degreesToRadians (225.0f), a1 = juce::degreesToRadians (495.0f), mid = (a0 + a1) * 0.5f;
        const float ang = a0 + t * (a1 - a0);
        juce::Path track, arc;
        track.addCentredArc (c.x, c.y, rad, rad, 0.0f, a0, a1, true);
        g.setColour (slotColour);
        g.strokePath (track, juce::PathStrokeType (3.0f));
        arc.addCentredArc (c.x, c.y, rad, rad, 0.0f, juce::jmin (mid, ang), juce::jmax (mid, ang), true);
        g.setColour (colour);
        g.strokePath (arc, juce::PathStrokeType (3.0f));
        g.setColour (Colours::panelHi);
        g.fillEllipse (juce::Rectangle<float> (rad * 1.3f, rad * 1.3f).withCentre (c));
        g.setColour (Colours::text);
        g.drawLine (c.x, c.y, c.x + std::sin (ang) * rad * 0.65f, c.y - std::cos (ang) * rad * 0.65f, 1.6f);
        return;
    }
    // LEVEL: the value over a short slot, the cap in the rig's colour
    const float db = (float) getValue();
    g.setFont (font (10.5f, true));
    g.setColour (onColour ? Ink::ink : Colours::textDim);
    g.drawText (db <= -59.9f ? juce::String ("OFF") : (db > 0.0f ? "+" : "") + juce::String (db, 1) + " dB",
                r.withHeight (11.0f), juce::Justification::centredLeft, false);
    const auto slot = juce::Rectangle<float> (r.getX() + 2.0f, r.getBottom() - 9.0f, r.getWidth() - 4.0f, 4.0f);
    g.setColour (slotColour);
    g.fillRoundedRectangle (slot, 2.0f);
    const float x = slot.getX() + t * slot.getWidth();
    g.setColour (colour.withAlpha (0.55f));
    g.fillRoundedRectangle (slot.withRight (x), 2.0f);
    const auto cap = juce::Rectangle<float> (8.0f, 13.0f).withCentre ({ x, slot.getCentreY() });
    g.setColour (Colours::panelHi);
    g.fillRoundedRectangle (cap, 2.0f);
    g.setColour (colour);
    g.drawRoundedRectangle (cap, 2.0f, 1.4f);
}
