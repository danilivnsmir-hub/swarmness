#pragma once

#include "Controls.h"

class SwarmnessAudioProcessor;

/**
 * The page template every block page follows:
 *   1. a title row - the power LED, the block's name and one word for what it is; its modes and switches at the right
 *   2. a picture of the block across the page
 *   3. one strip of knobs - the main ones large on the left, the details small on the right
 * (page coordinates; the page is the area under the chain, 1068 x 322 in the full view)
 */
namespace PageLayout
{
    constexpr int margin = 16, titleY = 8, titleH = 26, heroTop = 44, stripH = 124, gap = 10;

    juce::Rectangle<int> titleRow (juce::Rectangle<int> page);
    juce::Rectangle<int> heroArea (juce::Rectangle<int> page);
    juce::Rectangle<int> stripArea (juce::Rectangle<int> page);

    /** Controls at the right of the title row: (component, width) from right to left, 10 apart. */
    void placeRight (juce::Rectangle<int> row, std::initializer_list<std::pair<juce::Component*, int>> controlsFromTheRight);

    /** A group of knobs in the strip (a tag over it is optional); big = a main knob. */
    struct Group
    {
        juce::String tag;
        std::vector<std::pair<juce::Component*, bool>> knobs;
    };
    /** What layoutStrip leaves for paintStripDecor: the dividers between groups and the tags. */
    struct StripDecor
    {
        std::vector<float> dividers;
        float top = 0.0f, bottom = 0.0f;
        std::vector<std::pair<juce::Rectangle<float>, juce::String>> tags;
    };
    /** Groups left to right, a divider between groups; big knobs 92 x 120, small 70 x 100, on one centre line. */
    StripDecor layoutStrip (juce::Rectangle<int> strip, const std::vector<Group>&);
    void paintStripDecor (juce::Graphics&, const StripDecor&, bool on);

    /** A toggle on a parameter: added to parent, tagged for MIDI learn, its attachment kept in attachments. */
    void attachToggle (juce::AudioProcessorValueTreeState&, juce::Button&, const juce::String& id, const juce::String& tooltip,
                       juce::Component& parent, std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>>& attachments);

    /** The block is sounding right now (its switch, or a stomp / footswitch holding it on). */
    bool blockEngaged (SwarmnessAudioProcessor&, int block);

    /** A picture's frame: the sunken window with a hairline. */
    void drawHeroFrame (juce::Graphics&, juce::Rectangle<float>);
}

/** The block's name (the metal lettering) and one word for what it is. Its tooltip is the block's help. */
class BlockTitle : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    BlockTitle (juce::String name, juce::String kind, juce::String help);
    void setActive (bool);
    void setKind (const juce::String&);
    /** Width of the name and the word, for the title row. */
    int getPreferredWidth() const;
    /** Sits in the title row, right of the power LED. */
    void placeIn (juce::Rectangle<int> titleRow);
    void paint (juce::Graphics&) override;

private:
    juce::String name, kind;
    bool active = false;
};

/**
 * A block's page on the template: the panel, the power LED and the title, the strip's dividers and tags.
 * A page lays out its picture and knobs in layoutPage() and draws on top in paintPage().
 */
class EffectPage : public juce::Component
{
public:
    EffectPage (SwarmnessAudioProcessor&, int block, const char* powerId, const juce::String& name, const juce::String& kind,
                const juce::String& help, const juce::String& powerTooltip);
    /** A page's toggles die before this base: every page that uses toggle() calls releaseAttachments() in its destructor. */
    ~EffectPage() override { jassert (buttonAttachments.empty()); }

    void paint (juce::Graphics&) override;
    void resized() override;
    /** From the editor timer: the on / engaged state (and whatever the page animates). */
    virtual void tick();

protected:
    virtual void layoutPage() = 0;
    virtual void paintPage (juce::Graphics&) {}
    /** Sounding right now: its switch, or a stomp / footswitch holding it on. */
    virtual bool computeOn() const;
    /** The page went on or off. */
    virtual void onStateChanged() {}

    void setStrip (const std::vector<PageLayout::Group>&);
    static void dim (std::initializer_list<juce::Component*>, bool off);
    juce::Rectangle<int> titleRow() const  { return PageLayout::titleRow (getLocalBounds()); }
    juce::Rectangle<int> heroArea() const  { return PageLayout::heroArea (getLocalBounds()); }
    juce::Rectangle<int> stripArea() const { return PageLayout::stripArea (getLocalBounds()); }
    void toggle (juce::Button& b, const juce::String& id, const juce::String& tooltip)
    {
        PageLayout::attachToggle (state, b, id, tooltip, *this, buttonAttachments);
    }
    /** Lets go of the toggles' attachments while the toggles (members of the page) still exist. */
    void releaseAttachments() { buttonAttachments.clear(); }

    SwarmnessAudioProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    const int block;
    PowerButton power;
    BlockTitle title;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> powerAttachment;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAttachments;
    PageLayout::StripDecor decor;
    bool on = false;
};
