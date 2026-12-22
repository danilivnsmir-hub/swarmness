#include "Controls.h"
#include "GraphGeometry.h"
#include "Ink.h"
#include "PresetBrowser.h"
#include "../Parameters.h"
#include "../DSP/HiveBlock.h"   // the ready-made STEPS fills, for the pattern's name
#include "../DSP/FlowGate.h"
#include <limits>

using namespace Theme;

namespace
{
    void configureCommonSlider (juce::Slider& s)
    {
        s.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        s.setPopupDisplayEnabled (false, false, nullptr);
        // Hold Shift for fine adjustment.
        s.setVelocityModeParameters (0.35, 1, 0.0, true, juce::ModifierKeys::shiftModifier);
        s.setMouseDragSensitivity (420);   // slower, more precise drags (default 250 px for the full range)
        s.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void attachSlider (juce::Slider& slider, juce::AudioProcessorValueTreeState& state, const juce::String& id,
                       std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>& attachment)
    {
        attachment.reset();   // first: a live old attachment would write the new parameter's value into the old one
        attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, slider);
        if (auto* param = state.getParameter (id))
            slider.setDoubleClickReturnValue (true, param->convertFrom0to1 (param->getDefaultValue()));
    }
}

//==============================================================================
Knob::Knob (const juce::String& c, bool bipolar) : caption (c)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setRotaryParameters (juce::degreesToRadians (225.0f), juce::degreesToRadians (495.0f), true);
    configureCommonSlider (slider);
    slider.getProperties().set ("bipolar", bipolar);
    slider.onValueChange = [this] { repaint(); };
    slider.addMouseListener (this, false);   // hover over the knob itself shows the value
    addAndMakeVisible (slider);
}

void Knob::attach (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& tip)
{
    attachSlider (slider, state, id, attachment);
    slider.setTooltip (tip);
    slider.setTitle (caption);   // (screen readers)
    MidiLearnable::tag (*this, id);
}

void Knob::mouseDown (const juce::MouseEvent& e)
{
    if (e.y >= getHeight() - 20 && isEnabled() && ! e.mods.isPopupMenu())
        showValueEditor();
}

void Knob::showValueEditor()
{
    valueEditor = std::make_unique<juce::TextEditor>();
    auto* ed = valueEditor.get();
    addAndMakeVisible (ed);
    ed->setBounds (getLocalBounds().removeFromBottom (20).reduced (6, 0));
    ed->setJustification (juce::Justification::centred);
    ed->setFont (font (15.0f, true));
    ed->setText (slider.getTextFromValue (slider.getValue()), false);
    ed->selectAll();
    ed->grabKeyboardFocus();

    juce::Component::SafePointer<Knob> safe (this);
    auto finish = [safe] (bool apply)
    {
        if (safe == nullptr || safe->valueEditor == nullptr) return;
        if (apply)
        {
            const auto entered = safe->valueEditor->getText().trim();
            if (entered.isNotEmpty())
                safe->slider.setValue (safe->slider.snapValue (safe->slider.getValueFromText (entered), juce::Slider::notDragging),
                                       juce::sendNotificationSync);
        }
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->closeValueEditor(); });
    };
    ed->onReturnKey = [finish] { finish (true); };
    ed->onEscapeKey = [finish] { finish (false); };
    ed->onFocusLost = [finish] { finish (true); };
}

void Knob::closeValueEditor()
{
    valueEditor.reset();
}

void Knob::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (18);
    r.removeFromBottom (18);
    const int size = juce::jmin (r.getWidth(), r.getHeight());
    slider.setBounds (r.withSizeKeepingCentre (size, size));
}

void Knob::setOnLight (bool b)
{
    if (b == onLight)
        return;
    onLight = b;
    slider.getProperties().set ("onLight", b);   // the scale's ticks (SwarmLookAndFeel)
    slider.repaint();
    repaint();
}

void Knob::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const bool small = getHeight() < 100;   // secondary knobs: smaller lettering
    g.setFont (font (small ? 12.5f : 15.0f, true));
    if (onLight)
        g.setColour (isEnabled() ? Ink::ink.withAlpha (small ? 0.75f : 0.88f) : Ink::ink.withAlpha (0.4f));
    else
        g.setColour (isEnabled() ? Colours::text.withAlpha (small ? 0.62f : 0.78f) : Colours::textFaint);
    g.drawText (caption, r.removeFromTop (18.0f), juce::Justification::centred, false);

    // the value: on hover / while dragging (or always, if the user wants it)
    const bool showValue = alwaysShowValues || alwaysShowValue || isMouseOver (true) || slider.isMouseButtonDown() || valueEditor != nullptr;
    if (! showValue)
        return;
    g.setFont (font (small ? 12.5f : 15.0f, true));
    if (onLight)
        g.setColour (isEnabled() ? juce::Colour (0xff3a1806) : Ink::ink.withAlpha (0.4f));
    else
        g.setColour (isEnabled() ? Colours::accentBright : Colours::textFaint);
    g.drawText (slider.getTextFromValue (slider.getValue()), r.removeFromBottom (18.0f), juce::Justification::centred, false);
}

//==============================================================================
Fader::Fader (const juce::String& c, bool bipolar) : caption (c)
{
    slider.setSliderStyle (juce::Slider::LinearVertical);
    configureCommonSlider (slider);
    slider.getProperties().set ("bipolar", bipolar);
    slider.onValueChange = [this] { repaint(); };
    addAndMakeVisible (slider);
}

void Fader::attach (juce::AudioProcessorValueTreeState& state, const juce::String& id, const juce::String& tip)
{
    attachSlider (slider, state, id, attachment);
    slider.setTooltip (tip);
    slider.setTitle (caption);   // (screen readers)
    MidiLearnable::tag (*this, id);
}

void Fader::resized()
{
    auto r = getLocalBounds();
    r.removeFromTop (22);
    r.removeFromBottom (22);
    slider.setBounds (r);
}

void Fader::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setFont (font (compact ? 13.0f : 14.5f, true));
    g.setColour (Colours::textDim);
    g.drawText (caption, r.removeFromTop (18.0f), juce::Justification::centred, false);

    auto value = slider.getTextFromValue (slider.getValue());
    if (compact)
        value = value.upToFirstOccurrenceOf (" ", false, false);
    g.setFont (font (compact ? 13.0f : 15.0f, true));
    g.setColour (Colours::accentBright);
    g.drawText (value, r.removeFromBottom (18.0f), juce::Justification::centred, false);
}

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
//==============================================================================
LevelMeter::LevelMeter (const juce::String& c) : caption (c) {}

void LevelMeter::update (float left, float right)
{
    const float in[2] = { left, right };
    for (size_t i = 0; i < 2; ++i)
    {
        const float db = juce::Decibels::gainToDecibels (in[i], -60.0f);
        const float norm = juce::jmap (db, -60.0f, 6.0f, 0.0f, 1.0f);
        level[i] = norm > level[i] ? norm : juce::jmax (norm, level[i] - 0.025f);

        if (level[i] >= hold[i]) { hold[i] = level[i]; holdTicks[i] = 45; }
        else if (--holdTicks[i] <= 0) hold[i] = juce::jmax (level[i], hold[i] - 0.01f);
    }
    repaint();
}

void LevelMeter::setLimiting (float gainReductionDb)
{
    const float shown = gainReductionDb > 0.05f ? gainReductionDb : 0.0f;
    if (std::abs (shown - limiting) > 0.05f)
    {
        limiting = shown;
        repaint();
    }
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    juce::Rectangle<float> limArea;
    if (captionAbove)
    {
        // like a knob: the caption on top, the bars where its dial's centre is
        auto top = r.removeFromTop (18.0f);
        g.setFont (font (15.0f, true));
        g.setColour (Colours::text.withAlpha (0.78f));
        g.drawText (caption, top, juce::Justification::centred, false);
        limArea = top.removeFromRight (28.0f);
        r = r.withHeight (juce::jmin (64.0f, r.getHeight())).withSizeKeepingCentre (r.getWidth(), 26.0f);
    }
    else
    {
        g.setFont (displayFont (17.0f));
        g.setColour (Colours::textDim);
        g.drawText (headingText (caption), r.removeFromLeft (32.0f), juce::Justification::centredLeft, false);
        limArea = { r.getRight() - 28.0f, r.getY() - 14.0f, 28.0f, 12.0f };
    }
    if (limiting > 0.0f)
    {
        // LIM: the output limiter is holding the peaks (brighter the more it takes)
        g.setFont (font (10.0f, true));
        g.setColour (Colours::ledRed.withAlpha (juce::jlimit (0.45f, 1.0f, 0.45f + limiting * 0.1f)));
        g.drawText ("LIM", limArea, juce::Justification::centredRight, false);
    }

    // artwork: the sunken slot; the segments sit inside its rim
    if (Skin::drawThree (g, "meter_bg", r, 20.0f))
        r = r.reduced (8.0f, 0.0f);

    const float barH = juce::jmin (6.0f, (r.getHeight() - 4.0f) * 0.5f);
    const float zeroDb = juce::jmap (0.0f, -60.0f, 6.0f, 0.0f, 1.0f);

    if (zoneMax > zoneMin)
    {
        const float x0 = r.getX() + r.getWidth() * juce::jmap (zoneMin, -60.0f, 6.0f, 0.0f, 1.0f);
        const float x1 = r.getX() + r.getWidth() * juce::jmap (zoneMax, -60.0f, 6.0f, 0.0f, 1.0f);
        g.setColour (Colours::accentBright.withAlpha (0.16f));
        g.fillRect (juce::Rectangle<float> (x0, r.getCentreY() - barH - 4.0f, x1 - x0, 2.0f * barH + 8.0f));
    }

    // Segmented honey bars
    const float segW = 4.0f, gap = 1.5f;
    const int segs = (int) (r.getWidth() / (segW + gap));
    for (size_t i = 0; i < 2; ++i)
    {
        const float y = r.getCentreY() - barH - 1.0f + (float) i * (barH + 2.0f);
        for (int s = 0; s < segs; ++s)
        {
            const float prop = (float) s / (float) segs;
            const auto seg = juce::Rectangle<float> (r.getX() + (float) s * (segW + gap), y, segW, barH);
            const bool litSeg = prop < level[i];
            juce::Colour col = prop < 0.7f ? Colours::meterLow.interpolatedWith (Colours::meterMid, prop / 0.7f)
                                           : (prop < zeroDb ? Colours::meterMid : Colours::meterHigh);
            g.setColour (litSeg ? col : Colours::inset.brighter (0.15f));
            g.fillRect (seg);
        }

        if (hold[i] > 0.01f)
        {
            const float hx = r.getX() + r.getWidth() * juce::jlimit (0.0f, 1.0f, hold[i]);
            g.setColour (hold[i] >= zeroDb ? Colours::meterHigh : Colours::text.withAlpha (0.8f));
            g.fillRect (juce::Rectangle<float> (2.0f, barH).withCentre ({ hx - 1.0f, y + barH * 0.5f }));
        }
    }

    g.setColour (Colours::textFaint);
    const float zx = r.getX() + r.getWidth() * zeroDb;
    g.drawVerticalLine ((int) zx, r.getCentreY() - barH - 3.0f, r.getCentreY() + barH + 3.0f);
}

//==============================================================================
PitchScope::PitchScope() : history (180, 0.0f), stackHistory (180, std::numeric_limits<float>::quiet_NaN()) {}

void PitchScope::push (float semitones, bool isActive, bool stackOn, float stackSemitones)
{
    if (! primed)
    {
        std::fill (history.begin(), history.end(), semitones);
        primed = true;
    }
    history[(size_t) writeIndex] = semitones;
    stackHistory[(size_t) writeIndex] = stackOn ? stackSemitones : std::numeric_limits<float>::quiet_NaN();
    writeIndex = (writeIndex + 1) % (int) history.size();
    active = isActive;
    current = semitones;
    stackNow = stackOn;
    currentStack = stackSemitones;
    repaint();
}

void PitchScope::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto frame = roundedPlate (r, 6.0f);
    if (! Skin::drawNine (g, "panel_inset", r, 20.0f, 0.6f))
    {
        g.setColour (Colours::inset);
        g.fillPath (frame);
    }
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (frame);
    }
    g.setColour (Colours::panelBorder.brighter (0.2f));
    g.strokePath (frame, juce::PathStrokeType (1.0f));

    auto plot = r.reduced (8.0f, 8.0f).withTrimmedRight (44.0f);
    const float range = 26.0f;
    auto yFor = [&] (float st) { return juce::jmap (juce::jlimit (-range, range, st), -range, range, plot.getBottom(), plot.getY()); };

    // Grid: octaves
    g.setFont (font (12.0f, true));
    for (int st : { -24, -12, 0, 12, 24 })
    {
        const float y = yFor ((float) st);
        g.setColour (st == 0 ? Colours::textFaint.withAlpha (0.6f) : Colours::panelBorder);
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (Colours::textFaint);
        g.drawText ((st > 0 ? "+" : "") + juce::String (st), juce::Rectangle<float> (plot.getRight() + 4.0f, y - 7.0f, 30.0f, 14.0f),
                    juce::Justification::centredLeft, false);
    }

    // Trace
    juce::Path trace;
    const int n = (int) history.size();
    for (int i = 0; i < n; ++i)
    {
        const float v = history[(size_t) ((writeIndex + i) % n)];
        const float x = plot.getX() + plot.getWidth() * (float) i / (float) (n - 1);
        if (i == 0) trace.startNewSubPath (x, yFor (v));
        else        trace.lineTo (x, yFor (v));
    }

    const auto col = active ? Colours::accent : Colours::textFaint;
    g.setColour (col.withAlpha (0.22f));
    g.strokePath (trace, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (Ink::ink);
    g.strokePath (trace, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    if (active)
        g.setGradientFill (honeyGradient (plot));
    else
        g.setColour (col);
    g.strokePath (trace, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // STACK voice: a second trace while it sounds
    {
        juce::Path stack;
        bool drawing = false;
        for (int i = 0; i < n; ++i)
        {
            const float v = stackHistory[(size_t) ((writeIndex + i) % n)];
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) (n - 1);
            if (std::isnan (v)) { drawing = false; continue; }
            if (! drawing) { stack.startNewSubPath (x, yFor (v)); drawing = true; }
            else           stack.lineTo (x, yFor (v));
        }
        if (! stack.isEmpty())
        {
            g.setColour (Colours::venom.withAlpha (0.25f));
            g.strokePath (stack, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (Colours::venom);
            g.strokePath (stack, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        if (stackNow)
        {
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ plot.getRight(), yFor (currentStack) }));
            g.setFont (font (13.0f, true));
            g.drawText ("+ " + juce::String (currentStack > 0.05f ? "+" : "") + juce::String (currentStack, 1) + " st",
                        r.reduced (8.0f, 4.0f).removeFromTop (16.0f).withTrimmedLeft (70.0f), juce::Justification::topLeft, false);
        }
    }

    // Current value
    const float y = yFor (current);
    g.setColour (col);
    g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ plot.getRight(), y }));

    g.setFont (font (13.0f, true));
    g.setColour (active ? Colours::accentBright : Colours::textFaint);
    g.drawText ((current > 0.05f ? "+" : "") + juce::String (current, 1) + " st",
                r.reduced (8.0f, 4.0f).removeFromTop (16.0f), juce::Justification::topLeft, false);
}

//==============================================================================
PresetBar::PresetBar (PresetManager& pm) : presets (pm)
{
    for (auto* b : { &prevButton, &nextButton, &nameButton, &saveButton, &menuButton })
    {
        addAndMakeVisible (*b);
        b->setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    prevButton.setTooltip ("Previous preset (factory presets, or yours when a preset of yours is loaded)");
    nextButton.setTooltip ("Next preset (factory presets, or yours when a preset of yours is loaded)");
    nameButton.setTooltip ("Browse and search presets, star your favourites");
    saveButton.setTooltip ("Save preset (factory presets are saved as a new user preset)");
    menuButton.setTooltip ("Preset actions");

    prevButton.onClick = [this] { presets.loadPreviousPreset (userBank); refresh(); };
    nextButton.onClick = [this] { presets.loadNextPreset (userBank); refresh(); };
    nameButton.onClick = [this] { showBrowser(); };
    menuButton.onClick = [this] { showActionsMenu(); };
    saveButton.onClick = [this]
    {
        const auto name = presets.getCurrentPresetName();
        if (presets.isUserPreset (name))
        {
            presets.saveUserPreset (name);
            refresh();
        }
        else
        {
            saveAs();
        }
    };

    refresh();
}

void PresetBar::refresh()
{
    const auto name = presets.getCurrentPresetName();
    const bool dirty = presets.isDirty();
    if (name != shownName || dirty != shownDirty)
    {
        // The bank follows a newly loaded preset (browsing, saving, host state restore).
        if (name != shownName)
            userBank = presets.isUserPreset (name);

        shownName = name;
        shownDirty = dirty;
        nameButton.setButtonText (dirty ? name + " *" : name);
        const auto description = presets.getPresetDescription (name);
        nameButton.setTooltip (description.isNotEmpty() ? description : juce::String ("Browse and search presets, star your favourites"));
    }
}

void PresetBar::resized()
{
    auto r = getLocalBounds();
    const int h = r.getHeight();
    prevButton.setBounds (r.removeFromLeft (h));
    r.removeFromLeft (4);
    menuButton.setBounds (r.removeFromRight (h + 6));
    r.removeFromRight (4);
    saveButton.setBounds (r.removeFromRight (64));
    r.removeFromRight (4);
    nextButton.setBounds (r.removeFromRight (h));
    r.removeFromRight (4);
    nameButton.setBounds (r);
}

void PresetBar::paint (juce::Graphics&) {}

void PresetBar::showBrowser()
{
    // inside the panel (so it scales with the UI), under the preset name
    auto* parent = getParentComponent();
    if (parent == nullptr)
        return;
    auto browser = std::make_unique<PresetBrowser> (presets);
    browser->setSize (460, juce::jmin (470, parent->getHeight() - 70));   // the compact window is low
    auto* raw = browser.get();
    auto& box = juce::CallOutBox::launchAsynchronously (std::move (browser), parent->getLocalArea (&nameButton, nameButton.getLocalBounds()), parent);
    juce::Component::SafePointer<juce::CallOutBox> safeBox (&box);
    raw->onLoaded = [bar = juce::Component::SafePointer<PresetBar> (this)] { if (bar != nullptr) bar->refresh(); };
    raw->onClose = [safeBox] { if (safeBox != nullptr) safeBox->dismiss(); };
}

void PresetBar::showActionsMenu()
{
    const auto current = presets.getCurrentPresetName();
    juce::PopupMenu menu;
    menu.addItem ("Save As...", [this] { saveAs(); });
    menu.addItem ("Delete", presets.isUserPreset (current), false, [this] { confirmDelete(); });
    menu.addSeparator();
    menu.addItem ("Import Preset...", [this] { importPreset(); });
    menu.addItem ("Export Preset...", [this] { exportPreset(); });
    menu.addItem ("Open Presets Folder", [] { PresetManager::getPresetsDirectory().startAsProcess(); });
    menu.addSeparator();
    menu.addItem ("Reset to Init", [this] { presets.loadPreset ("Init"); refresh(); });
    if (extraMenuItems != nullptr)
    {
        menu.addSeparator();
        extraMenuItems (menu);
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton).withDeletionCheck (*this));
}

void PresetBar::saveAs()
{
    auto* window = new juce::AlertWindow ("Save Preset", "Enter a name for the preset:", juce::MessageBoxIconType::NoIcon, this);
    auto initial = presets.getCurrentPresetName();
    if (presets.isFactoryPreset (initial))
        initial = initial == "Init" ? juce::String ("My Preset") : initial + " (edit)";

    window->addTextEditor ("name", initial);
    window->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<PresetBar> safe (this);
    window->enterModalState (true, juce::ModalCallbackFunction::create ([safe, window] (int result)
    {
        if (result == 1 && safe != nullptr)
        {
            // the name it is really saved under: that is the one that may exist already
            const auto name = PresetManager::sanitiseName (window->getTextEditorContents ("name"));
            auto save = [safe, name]
            {
                if (! safe->presets.saveUserPreset (name))
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save Preset",
                                                            "\"" + name + "\" could not be saved. Is the presets folder writable?");
                safe->refresh();
            };
            if (name.isEmpty())
                return;
            if (safe->presets.isFactoryPreset (name))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save Preset",
                                                        "\"" + name + "\" is a factory preset name. Please choose another name.");
            else if (safe->presets.isUserPreset (name) && name != safe->presets.getCurrentPresetName())
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Save Preset",
                                                    "A preset named \"" + name + "\" already exists. Replace it?", "Replace", "Cancel",
                                                    safe.getComponent(),
                                                    juce::ModalCallbackFunction::create ([safe, save] (int replace)
                                                    {
                                                        if (replace == 1 && safe != nullptr)
                                                            save();
                                                    }));
            else
                save();
        }
    }), true);
}

void PresetBar::confirmDelete()
{
    const auto name = presets.getCurrentPresetName();
    if (! presets.isUserPreset (name))
        return;

    juce::Component::SafePointer<PresetBar> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Delete Preset",
                                        "Delete \"" + name + "\"? This cannot be undone.", "Delete", "Cancel", this,
                                        juce::ModalCallbackFunction::create ([safe, name] (int result)
                                        {
                                            if (result == 1 && safe != nullptr)
                                            {
                                                safe->presets.deleteUserPreset (name);
                                                safe->refresh();
                                            }
                                        }));
}

void PresetBar::importPreset()
{
    chooser = std::make_unique<juce::FileChooser> ("Import Swarmness preset", PresetManager::getPresetsDirectory(),
                                                   "*" + PresetManager::extension);
    juce::Component::SafePointer<PresetBar> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || fc.getResult() == juce::File()) return;
                              if (! safe->presets.importPreset (fc.getResult()))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import",
                                                                          "This file is not a valid Swarmness preset, or the presets folder is not writable.");
                              safe->refresh();
                          });
}

void PresetBar::exportPreset()
{
    const auto file = juce::File::getSpecialLocation (juce::File::userDesktopDirectory)
                          .getChildFile (juce::File::createLegalFileName (presets.getCurrentPresetName()) + PresetManager::extension);
    chooser = std::make_unique<juce::FileChooser> ("Export Swarmness preset", file, "*" + PresetManager::extension);
    juce::Component::SafePointer<PresetBar> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || fc.getResult() == juce::File()) return;
                              if (! safe->presets.exportPreset (fc.getResult().withFileExtension (PresetManager::extension)))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export",
                                                                          "The preset could not be written there.");
                          });
}


//==============================================================================
StepGrid::Spec StepGrid::trails()
{
    Spec s;
    s.stepsId = ParamIDs::trSteps;
    s.levelIds = ParamIDs::trLevels;
    s.moveIds = ParamIDs::trMoves;
    s.noteIds = ParamIDs::trNotes;
    s.slideIds = ParamIDs::trSlides;
    s.fillNames = &ParamChoices::trailFills;
    s.makeFill = [] (int f) { return HiveBlock::makeFill (f); };
    s.writeFill = [] (std::map<juce::String, float>& v, int f) { PresetManager::writeTrailFill (v, f); };
    s.tooltip = "STEPS - a pattern for the repeats (like a pattern tremolo): every bar is one repeat after the note "
                "(the pattern restarts on each picked note, or follows the song with SYNC). "
                "Drag the bars = LEVEL of each repeat (0 = silent, the tail keeps running), double-click = on / off. "
                "Click the symbol below = MOVE: = hold, up / down by PITCH, ? random chord tone, < backwards, ||| stutter (a slice re-triggered); "
                "right-click = a NOTE: the repeat lands exactly there (+7, -12 ...), counted from the note - the repeats play a melody; "
                "and SLIDE (the little curve): the repeat glides into its pitch from the one before. "
                "STEPS -/+ = pattern length, FILL = ready-made patterns.";
    return s;
}

StepGrid::Spec StepGrid::wings()
{
    Spec s;
    s.stepsId = ParamIDs::wgSteps;
    s.hardId = ParamIDs::flowHard;
    s.drawsModulation = true;
    s.levelIds = ParamIDs::wgLevels;
    s.fillNames = &ParamChoices::wingFills;
    s.makeFill = [] (int f) { return FlowGate::makeFill (f); };
    s.writeFill = [] (std::map<juce::String, float>& v, int f) { PresetManager::writeWingFill (v, f); };
    s.moveIds = ParamIDs::wgActions;
    s.moveNames = &ParamChoices::wingActions;
    s.movesShown = [] (juce::AudioProcessorValueTreeState& st) { return juce::roundToInt (st.getRawParameterValue (ParamIDs::wgMode)->load()) == FlowGate::stutter; };
    s.drawMove = [] (juce::Graphics& g, int action, juce::Rectangle<float> sym)
    {
        juce::Path p;
        const float cx = sym.getCentreX(), cy = sym.getCentreY(), r = juce::jmin (sym.getWidth(), sym.getHeight()) * 0.5f;
        switch (action)
        {
            case FlowGate::actRepeat:
                for (int b = -1; b <= 1; ++b)
                    g.fillRect (juce::Rectangle<float> (cx + (float) b * r * 0.7f - 1.0f, cy - r, 2.0f, 2.0f * r));
                break;
            case FlowGate::actReverse: p.addTriangle (cx + r * 0.8f, cy - r, cx + r * 0.8f, cy + r, cx - r, cy); g.fillPath (p); break;
            case FlowGate::actHalf:    p.addTriangle (cx - r, cy - r * 0.8f, cx + r, cy - r * 0.8f, cx, cy + r); g.fillPath (p); break;
            case FlowGate::actStop:
                p.startNewSubPath (cx - r, cy - r);
                p.quadraticTo (cx + r * 0.2f, cy - r, cx + r, cy + r);
                g.strokePath (p, juce::PathStrokeType (2.0f));
                break;
            case FlowGate::actScatter:
                g.setFont (Theme::font (13.0f, true));
                g.drawText ("?", sym.expanded (3.0f), juce::Justification::centred, false);
                break;
            default: g.fillRect (juce::Rectangle<float> (cx - r, cy - 1.0f, 2.0f * r, 2.0f)); break;   // play
        }
    };
    s.tooltip = "STEPS - WINGS' pattern: one cycle (SPEED, or DIV of the tempo with SYNC) cut into steps, each with its own "
                "level. Drag the bars = level of each step, double-click = on / off. HARD holds every step (a gate), "
                "off = glides from step to step. STEPS -/+ = pattern length, FILL = ready-made patterns (Pulse = the plain on / off gate). "
                "STUTTER: click the symbol under a step = its ACTION: - play, ||| repeat the first SLICE, < the step before backwards, "
                "v an octave down at half speed, a tape stop, ? one of them at random.";
    return s;
}

StepGrid::StepGrid (juce::AudioProcessorValueTreeState& s, Spec sp) : state (s), spec (std::move (sp)), hasMoves (movesNow())
{
    setTooltip (spec.tooltip);
    setRepaintsOnMouseActivity (false);
}

float StepGrid::level (int step) const { return state.getRawParameterValue (spec.levelIds[step])->load() * 0.01f; }
int StepGrid::move (int step) const    { return hasMoves ? juce::roundToInt (state.getRawParameterValue (spec.moveIds[step])->load()) : 0; }
int StepGrid::note (int step) const
{
    return spec.noteIds != nullptr ? juce::roundToInt (state.getRawParameterValue (spec.noteIds[step])->load()) : swarm::StepPattern::noNote;
}

bool StepGrid::slide (int step) const
{
    return spec.slideIds != nullptr && state.getRawParameterValue (spec.slideIds[step])->load() > 0.5f;
}
const juce::StringArray& StepGrid::moveNames() const { return spec.moveNames != nullptr ? *spec.moveNames : ParamChoices::stepMoves; }
int StepGrid::numSteps() const         { return juce::jlimit (1, kSteps, juce::roundToInt (state.getRawParameterValue (spec.stepsId)->load())); }

void StepGrid::refresh (int playingStep)
{
    const bool hard = spec.hardId == nullptr || state.getRawParameterValue (spec.hardId)->load() > 0.5f;
    bool changed = numSteps() != shownSteps || playingStep != shownPlaying || movesNow() != hasMoves || hard != shownHard;
    shownHard = hard;
    hasMoves = movesNow();
    for (int k = 0; k < kSteps && ! changed; ++k)
        changed = std::abs (level (k) - shownLevel[(size_t) k]) > 1.0e-4f || move (k) != shownMove[(size_t) k] || note (k) != shownNote[(size_t) k]
               || slide (k) != shownSlide[(size_t) k];
    if (! changed)
        return;
    shownSteps = numSteps();
    shownPlaying = playingStep;
    for (int k = 0; k < kSteps; ++k)
    {
        shownLevel[(size_t) k] = level (k);
        shownMove[(size_t) k] = move (k);
        shownNote[(size_t) k] = note (k);
        shownSlide[(size_t) k] = slide (k);
    }
    repaint();
}

juce::Rectangle<float> StepGrid::headerArea() const { return getLocalBounds().toFloat().withHeight (20.0f); }
juce::Rectangle<float> StepGrid::movesArea() const  { return hasMoves ? getLocalBounds().toFloat().removeFromBottom (18.0f) : juce::Rectangle<float>(); }
juce::Rectangle<float> StepGrid::barsArea() const
{
    auto r = getLocalBounds().toFloat();
    r.removeFromTop (23.0f);
    r.removeFromBottom (hasMoves ? 19.0f : 1.0f);
    return r;
}
juce::Rectangle<float> StepGrid::minusArea() const { return { 50.0f, 1.0f, 18.0f, 18.0f }; }
juce::Rectangle<float> StepGrid::plusArea() const  { return { 92.0f, 1.0f, 18.0f, 18.0f }; }
juce::Rectangle<float> StepGrid::fillArea() const  { return headerArea().removeFromRight (74.0f).reduced (0.0f, 1.0f); }

int StepGrid::stepAt (float x) const
{
    return StepGraph::stepAt (barsArea(), numSteps(), x);
}

float StepGrid::levelAt (float y) const
{
    const auto b = barsArea();
    const float v = juce::jlimit (0.0f, 1.0f, (b.getBottom() - y) / b.getHeight());
    return v < 0.04f ? 0.0f : (v > 0.96f ? 1.0f : v);
}

void StepGrid::setParam (const char* id, float value, bool gesture)
{
    if (auto* p = state.getParameter (id))
    {
        if (gesture) p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        if (gesture) p->endChangeGesture();
    }
}

void StepGrid::setParams (const std::map<juce::String, float>& values)
{
    // overlapping gestures: the undo history sees one edit
    std::vector<std::pair<juce::RangedAudioParameter*, float>> edits;
    for (const auto& [id, v] : values)
        if (auto* p = state.getParameter (id))
            edits.push_back ({ p, v });
    for (auto& [p, v] : edits) p->beginChangeGesture();
    for (auto& [p, v] : edits) p->setValueNotifyingHost (p->convertTo0to1 (v));
    for (auto& [p, v] : edits) p->endChangeGesture();
}

void StepGrid::paintLevel (int step, float value)
{
    auto* p = state.getParameter (spec.levelIds[step]);
    if (p == nullptr)
        return;
    if (std::find (painting.begin(), painting.end(), p) == painting.end())
    {
        p->beginChangeGesture();
        painting.push_back (p);
    }
    p->setValueNotifyingHost (p->convertTo0to1 (value * 100.0f));
}

void StepGrid::endPainting()
{
    for (auto* p : painting)
        p->endChangeGesture();
    painting.clear();
    lastPaintStep = -1;
}

void StepGrid::mouseDown (const juce::MouseEvent& e)
{
    const auto pos = e.position;
    if (minusArea().contains (pos) || plusArea().contains (pos))
    {
        setParam (spec.stepsId, (float) juce::jlimit (1, kSteps, numSteps() + (plusArea().contains (pos) ? 1 : -1)));
        return;
    }
    if (fillArea().contains (pos))
    {
        showFillMenu();
        return;
    }
    const int step = stepAt (pos.x);
    if (hasMoves && movesArea().contains (pos))
    {
        if (e.mods.isPopupMenu())
            showMoveMenu (step);
        else
            setParam (spec.moveIds[step], (float) ((move (step) + 1) % moveNames().size()));
        return;
    }
    if (barsArea().expanded (0.0f, 3.0f).contains (pos))
    {
        if (e.mods.isPopupMenu())
        {
            if (hasMoves)
                showMoveMenu (step);
            return;
        }
        if (e.getNumberOfClicks() == 1)
        {
            clickedStep = step;
            levelBeforeClick = level (step);
        }
        lastPaintStep = step;
        lastPaintLevel = levelAt (pos.y);
        paintLevel (step, lastPaintLevel);
    }
}

void StepGrid::mouseDrag (const juce::MouseEvent& e)
{
    if (lastPaintStep < 0)
        return;
    // paint every step between the last one and here, so fast drags leave no gaps
    const int step = stepAt (e.position.x);
    const float value = levelAt (e.position.y);
    const int from = lastPaintStep, dir = step >= from ? 1 : -1;
    for (int k = from; ; k += dir)
    {
        const float t = step == from ? 1.0f : (float) (k - from) / (float) (step - from);
        paintLevel (k, lastPaintLevel + t * (value - lastPaintLevel));
        if (k == step) break;
    }
    lastPaintStep = step;
    lastPaintLevel = value;
}

void StepGrid::mouseUp (const juce::MouseEvent&) { endPainting(); }

void StepGrid::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! barsArea().contains (e.position) || e.mods.isPopupMenu())
        return;
    const int step = stepAt (e.position.x);
    endPainting();
    const float before = step == clickedStep ? levelBeforeClick : level (step);
    setParam (spec.levelIds[step], before > 0.01f ? 0.0f : 100.0f);
}

void StepGrid::showMoveMenu (int step)
{
    juce::PopupMenu m;
    m.addSectionHeader ("Step " + juce::String (step + 1));
    for (int i = 0; i < moveNames().size(); ++i)
        m.addItem (i + 1, moveNames()[i], true, move (step) == i);
    m.addSeparator();
    m.addItem (100, "Set all steps to this move");
    if (spec.noteIds != nullptr)
    {
        // NOTE: where the repeat lands, counted from the note the repeats start from
        const int now = note (step);
        juce::PopupMenu notes, more;
        notes.addItem (300, juce::String::fromUTF8 ("\xe2\x80\x94  none (the MOVE decides)"), true, now <= swarm::StepPattern::noNote);
        for (int v : { 24, 19, 12, 7, 5, 4, 3, 0, -5, -7, -12, -24 })
            notes.addItem (400 + v + 24, ParamChoices::intervalName (v), true, now == v);
        for (int v = 24; v >= -24; --v)
            more.addItem (400 + v + 24, ParamChoices::intervalName (v), true, now == v);
        notes.addSubMenu ("Any interval", more);
        notes.addSeparator();
        notes.addItem (301, "No NOTE on any step");
        m.addSubMenu ("NOTE: where this repeat lands" + juce::String (now > swarm::StepPattern::noNote ? "  (" + ParamChoices::intervalName (now) + ")" : ""), notes);
    }
    if (spec.slideIds != nullptr)
    {
        // SLIDE: the repeat glides into its pitch from the one before
        m.addItem (500, "SLIDE: glide into this repeat", true, slide (step));
        m.addItem (501, "No SLIDE on any step");
    }
    juce::Component::SafePointer<StepGrid> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe, step] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        if (r == 100)
        {
            const int mv = safe->move (step);
            std::map<juce::String, float> all;
            for (int k = 0; k < kSteps; ++k)
                all[safe->spec.moveIds[k]] = (float) mv;
            safe->setParams (all);
            return;
        }
        if (r == 500)
        {
            safe->setParam (safe->spec.slideIds[step], safe->slide (step) ? 0.0f : 1.0f);
            return;
        }
        if (r == 501)
        {
            std::map<juce::String, float> all;
            for (int k = 0; k < kSteps; ++k)
                all[safe->spec.slideIds[k]] = 0.0f;
            safe->setParams (all);
            return;
        }
        if (r == 300 || r == 301)
        {
            std::map<juce::String, float> cleared;
            for (int k = 0; k < kSteps; ++k)
                if (r == 301 || k == step)
                    cleared[safe->spec.noteIds[k]] = (float) swarm::StepPattern::noNote;
            safe->setParams (cleared);
            return;
        }
        if (r >= 400)
        {
            safe->setParam (safe->spec.noteIds[step], (float) (r - 400 - 24));
            return;
        }
        safe->setParam (safe->spec.moveIds[step], (float) (r - 1));
    });
}

void StepGrid::showFillMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Ready-made patterns");
    for (int i = 0; i < spec.fillNames->size(); ++i)
        m.addItem (i + 1, (*spec.fillNames)[i]);
    m.addSeparator();
    m.addItem (200, "All steps on");
    m.addItem (201, "Every second step");
    m.addItem (202, "Random levels");
    juce::Component::SafePointer<StepGrid> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        if (r <= safe->spec.fillNames->size())
        {
            safe->applyFill (r - 1);
            return;
        }
        juce::Random rnd;
        std::map<juce::String, float> levels;
        for (int k = 0; k < kSteps; ++k)
        {
            float v = 100.0f;
            if (r == 201) v = k % 2 == 0 ? 100.0f : 0.0f;
            if (r == 202) v = rnd.nextFloat() < 0.25f ? 0.0f : 30.0f + 70.0f * rnd.nextFloat();
            levels[safe->spec.levelIds[k]] = v;
        }
        safe->setParams (levels);
    });
}

void StepGrid::applyFill (int fill)
{
    PresetManager::ValueMap values;
    spec.writeFill (values, fill);
    setParams (values);
}

void StepGrid::paint (juce::Graphics& g)
{
    using namespace Theme;
    const int n = numSteps();

    // header: STEPS - n +      FILL
    g.setFont (font (13.0f, true));
    g.setColour (Colours::textDim);
    g.drawText ("STEPS", juce::Rectangle<float> (0.0f, 0.0f, 48.0f, 20.0f), juce::Justification::centredLeft, false);
    for (auto r : { minusArea(), plusArea() })
    {
        g.setColour (Colours::inset);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Colours::panelBorder);
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
    }
    g.setColour (Colours::text);
    g.drawText ("-", minusArea(), juce::Justification::centred, false);
    g.drawText ("+", plusArea(), juce::Justification::centred, false);
    g.setColour (Colours::accentBright);
    g.drawText (juce::String (n), juce::Rectangle<float> (68.0f, 0.0f, 24.0f, 20.0f), juce::Justification::centred, false);
    // the pattern's name when it is one of the ready-made fills, "Custom" once it has been edited
    juce::String fillName ("Custom");
    for (int f = 0; f < spec.fillNames->size(); ++f)
    {
        const auto pat = spec.makeFill (f);
        bool same = pat.numSteps == n;
        for (int k = 0; same && k < n; ++k)
            same = std::abs (pat.level[(size_t) k] - level (k)) < 0.005f && (! hasMoves || pat.move[(size_t) k] == move (k));
        if (same) { fillName = (*spec.fillNames)[f]; break; }
    }
    const auto fr = fillArea();
    g.setColour (Colours::inset);
    g.fillRoundedRectangle (fr, 3.0f);
    g.setColour (Colours::panelBorder);
    g.drawRoundedRectangle (fr, 3.0f, 1.0f);
    g.setColour (fillName == "Custom" ? Colours::textDim : Colours::text);
    g.setFont (font (12.0f, true));
    g.drawFittedText (fillName + "  v", fr.toNearestInt().reduced (3, 0), juce::Justification::centred, 1, 0.8f);
    g.setFont (font (13.0f, true));

    // the steps share the width: inked slots, a honey slab for each level, the playing one lit
    const auto bars = barsArea();
    for (int k = 0; k < n; ++k)
    {
        const auto cell = StepGraph::slot (bars, k, n).reduced (juce::jmin (3.0f, bars.getWidth() / (float) n * 0.12f), 0.0f);
        const float v = level (k);
        const bool playing = k == shownPlaying;
        g.setColour (juce::Colour (0xff140b06));
        g.fillRoundedRectangle (cell, 4.0f);
        if (v > 0.0f)
        {
            const auto slab = cell.withTop (cell.getBottom() - juce::jmax (3.0f, v * cell.getHeight()));
            if (playing)
                Ink::glow (g, slab.getCentre(), juce::jmin (slab.getWidth(), 30.0f) * 0.6f, 0.8f);
            juce::Path p;
            p.addRoundedRectangle (slab, 3.0f);
            g.setGradientFill (Ink::honey (slab));
            g.fillPath (p);
            if (! playing)
            {
                g.setColour (Ink::ink.withAlpha (0.28f));   // the steps not playing a shade darker
                g.fillPath (p);
            }
            if (slab.getHeight() > 8.0f)
            {
                g.setColour (Ink::bone.withAlpha (0.75f));
                g.fillRect (juce::Rectangle<float> (slab.getX() + 4.0f, slab.getY() + 3.0f, slab.getWidth() * 0.3f, 1.5f));
            }
        }
        g.setColour (Ink::ink);
        g.drawRoundedRectangle (cell, 4.0f, 1.6f);
        if (playing)
        {
            g.setColour (Colours::accentBright);
            g.drawRoundedRectangle (cell.expanded (1.5f), 5.0f, 1.6f);
        }
        if (n <= 12)
        {
            g.setFont (small (10.0f));
            g.setColour (playing ? Colours::accentBright : juce::Colour (0xff8a7458));
            g.drawText (juce::String (k + 1), cell.withHeight (13.0f), juce::Justification::centred, false);
        }
    }
    if (spec.drawsModulation)
    {
        // the line the steps make (HARD off: the steps ease into each other), and where it is playing
        std::vector<float> levels;
        for (int k = 0; k < n; ++k)
            levels.push_back (level (k));
        const auto pts = StepGraph::modulation (levels, shownHard ? 0.0f : 0.35f, bars.reduced (0.0f, 4.0f));
        juce::Path line;
        for (size_t i = 0; i < pts.size(); ++i)
            if (i == 0) line.startNewSubPath (pts[i]); else line.lineTo (pts[i]);
        Ink::path (g, line, Ink::bone, 1.8f);
        if (shownPlaying >= 0 && shownPlaying < n)
        {
            const float px = StepGraph::slot (bars, shownPlaying, n).getCentreX();
            juce::Path head;
            head.startNewSubPath (px, bars.getY());
            head.lineTo (px, bars.getBottom());
            Ink::path (g, head, Colours::accentBright, 1.4f);
            juce::Path tri;
            tri.addTriangle (px - 5.0f, bars.getY() - 1.0f, px + 5.0f, bars.getY() - 1.0f, px, bars.getY() + 7.0f);
            g.setColour (Colours::accentBright);
            g.fillPath (tri);
            g.setColour (Ink::ink);
            g.strokePath (tri, juce::PathStrokeType (1.2f));
        }
    }

    for (int k = 0; k < n && hasMoves; ++k)
    {
        const bool active = true;
        const auto slotK = StepGraph::slot (bars, k, n);
        // MOVE symbol (and the step's NOTE beside it, when it has one)
        auto row = juce::Rectangle<float> (slotK.getX(), movesArea().getY(), slotK.getWidth(), movesArea().getHeight());
        if (const int v = note (k); v > swarm::StepPattern::noNote)
        {
            const auto label = row.withTrimmedLeft (row.getWidth() * 0.5f + 2.0f);
            g.setFont (font (12.0f, true));
            g.setColour (Colours::accentBright);
            g.drawText ((v > 0 ? "+" : "") + juce::String (v), label, juce::Justification::centredLeft, false);
            row = row.withWidth (row.getWidth() * 0.5f + 8.0f).withTrimmedLeft (row.getWidth() * 0.5f - 18.0f);
        }
        const auto sym = row.reduced (3.0f, 4.0f).withSizeKeepingCentre (juce::jmin (row.getWidth() - 6.0f, row.getHeight() - 8.0f), row.getHeight() - 8.0f);
        if (slide (k))
        {
            // SLIDE: a little rising curve in front of the symbol
            const float x1 = sym.getCentreX() - sym.getHeight() * 0.5f - 4.0f, x0 = x1 - 11.0f, cy = sym.getCentreY();
            juce::Path curve;
            curve.startNewSubPath (x0, cy + 4.0f);
            curve.quadraticTo (x0 + 2.0f, cy - 4.0f, x1, cy - 4.0f);
            g.setColour (Colours::accentBright);
            g.strokePath (curve, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (active ? Colours::text : Colours::textFaint);
        if (spec.drawMove != nullptr)
        {
            spec.drawMove (g, move (k), sym);
            continue;
        }
        juce::Path p;
        const float cx = sym.getCentreX(), cy = sym.getCentreY(), r = juce::jmin (sym.getWidth(), sym.getHeight()) * 0.5f;
        switch (move (k))
        {
            case 0: g.fillRect (juce::Rectangle<float> (cx - r, cy - 1.0f, 2.0f * r, 2.0f)); break;                          // hold
            case 1: p.addTriangle (cx - r, cy + r * 0.8f, cx + r, cy + r * 0.8f, cx, cy - r); g.fillPath (p); break;           // up
            case 2: p.addTriangle (cx - r, cy - r * 0.8f, cx + r, cy - r * 0.8f, cx, cy + r); g.fillPath (p); break;           // down
            case 3: g.setFont (font (13.0f, true)); g.drawText ("?", sym.expanded (3.0f), juce::Justification::centred, false); break;
            case 4: p.addTriangle (cx + r * 0.8f, cy - r, cx + r * 0.8f, cy + r, cx - r, cy); g.fillPath (p); break;           // reverse
            default:                                                                                                          // stutter
                for (int b = -1; b <= 1; ++b)
                    g.fillRect (juce::Rectangle<float> (cx + (float) b * r * 0.7f - 1.0f, cy - r, 2.0f, 2.0f * r));
                break;
        }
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
