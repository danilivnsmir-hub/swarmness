#include "Controls.h"
#include "Ink.h"
#include "../Parameters.h"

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
