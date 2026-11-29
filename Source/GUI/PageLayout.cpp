#include "PageLayout.h"
#include "../PluginProcessor.h"

using namespace Theme;

namespace PageLayout
{
    juce::Rectangle<int> titleRow (juce::Rectangle<int> page)
    {
        return { page.getX() + margin, page.getY() + titleY, page.getWidth() - 2 * margin, titleH };
    }

    juce::Rectangle<int> heroArea (juce::Rectangle<int> page)
    {
        const int top = page.getY() + heroTop;
        return { page.getX() + margin, top, page.getWidth() - 2 * margin, stripArea (page).getY() - 8 - top };
    }

    juce::Rectangle<int> stripArea (juce::Rectangle<int> page)
    {
        return { page.getX() + margin, page.getBottom() - stripH - 8, page.getWidth() - 2 * margin, stripH };
    }

    void placeRight (juce::Rectangle<int> row, std::initializer_list<std::pair<juce::Component*, int>> controls)
    {
        int right = row.getRight();
        for (auto& [c, w] : controls)
        {
            if (c != nullptr)
                c->setBounds (right - w, row.getY() + (row.getHeight() - 24) / 2, w, 24);
            right -= w + gap;
        }
    }

    StripDecor layoutStrip (juce::Rectangle<int> strip, const std::vector<Group>& groups)
    {
        constexpr float bigSlot = 112.0f, smallSlot = 84.0f, groupGap = 30.0f;
        constexpr int bigW = 92, bigH = 120, smallW = 70, smallH = 100;
        StripDecor decor;
        bool tags = false;
        float natural = 0.0f;
        for (const auto& grp : groups)
        {
            tags = tags || grp.tag.isNotEmpty();
            for (auto& k : grp.knobs)
                natural += k.second ? bigSlot : smallSlot;
        }
        natural += groupGap * (float) juce::jmax (0, (int) groups.size() - 1);
        auto area = strip.toFloat();
        if (tags)
            area.removeFromTop (14.0f);
        // room to spare: the slots widen a little (not too much - the knobs belong together)
        const float gaps = groupGap * (float) juce::jmax (0, (int) groups.size() - 1);
        const float scale = natural > 0.0f ? juce::jlimit (0.6f, 1.25f, (area.getWidth() - gaps) / (natural - gaps)) : 1.0f;
        float x = area.getCentreX() - ((natural - gaps) * scale + gaps) * 0.5f;
        const int centreY = juce::roundToInt (area.getCentreY());
        decor.top = (float) strip.getY() + 8.0f;
        decor.bottom = (float) strip.getBottom() - 6.0f;
        for (size_t gi = 0; gi < groups.size(); ++gi)
        {
            const auto& grp = groups[gi];
            if (gi > 0)
            {
                decor.dividers.push_back (x + groupGap * 0.5f);
                x += groupGap;
            }
            const float start = x;
            for (auto& [c, big] : grp.knobs)
            {
                const float slot = (big ? bigSlot : smallSlot) * scale;
                const int w = big ? bigW : smallW, h = big ? bigH : smallH;
                if (c != nullptr)
                    c->setBounds (juce::roundToInt (x + slot * 0.5f) - w / 2, centreY - h / 2, w, h);
                x += slot;
            }
            if (grp.tag.isNotEmpty())
                decor.tags.push_back ({ juce::Rectangle<float> (start, (float) strip.getY(), x - start, 14.0f), grp.tag });
        }
        return decor;
    }

    void paintStripDecor (juce::Graphics& g, const StripDecor& decor, bool on)
    {
        for (float x : decor.dividers)
        {
            g.setGradientFill (juce::ColourGradient (Colours::panelBorder.withAlpha (0.0f), x, decor.top,
                                                     Colours::panelBorder, x, (decor.top + decor.bottom) * 0.5f, false));
            g.fillRect (juce::Rectangle<float> (x - 0.5f, decor.top, 1.0f, (decor.bottom - decor.top) * 0.5f));
            g.setGradientFill (juce::ColourGradient (Colours::panelBorder, x, (decor.top + decor.bottom) * 0.5f,
                                                     Colours::panelBorder.withAlpha (0.0f), x, decor.bottom, false));
            g.fillRect (juce::Rectangle<float> (x - 0.5f, (decor.top + decor.bottom) * 0.5f, 1.0f, (decor.bottom - decor.top) * 0.5f));
        }
        g.setFont (font (11.0f, true).withExtraKerningFactor (0.14f));
        for (auto& [r, text] : decor.tags)
        {
            g.setColour (on ? Colours::accent.withAlpha (0.7f) : Colours::textFaint);
            g.drawText (text, r, juce::Justification::centred, false);
        }
    }

    void attachToggle (juce::AudioProcessorValueTreeState& state, juce::Button& b, const juce::String& id, const juce::String& tooltip,
                       juce::Component& parent, std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>>& attachments)
    {
        parent.addAndMakeVisible (b);
        b.setTooltip (tooltip);
        MidiLearnable::tag (b, id);
        attachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id, b));
    }

    bool blockEngaged (SwarmnessAudioProcessor& p, int block)
    {
        return (p.getMeters().engagedBlocks.load (std::memory_order_relaxed) & (1u << block)) != 0;
    }

    void drawHeroFrame (juce::Graphics& g, juce::Rectangle<float> r)
    {
        drawInset (g, r, 6.0f);
        g.setColour (Colours::panelBorder);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
    }
}

//==============================================================================
BlockTitle::BlockTitle (juce::String n, juce::String k, juce::String help) : name (std::move (n)), kind (std::move (k))
{
    setTooltip (help);
}

void BlockTitle::setActive (bool a)
{
    if (a != active)
    {
        active = a;
        repaint();
    }
}

void BlockTitle::setKind (const juce::String& k)
{
    if (k != kind)
    {
        kind = k;
        repaint();
    }
}

int BlockTitle::getPreferredWidth() const
{
    return juce::GlyphArrangement::getStringWidthInt (displayFont (23.0f), name) + 12
         + juce::GlyphArrangement::getStringWidthInt (font (12.5f, true).withExtraKerningFactor (0.06f), kind) + 16;
}

void BlockTitle::placeIn (juce::Rectangle<int> row)
{
    setBounds (row.getX() + 20, row.getY(), getPreferredWidth(), row.getHeight());
}

void BlockTitle::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().translated (0.0f, 1.0f);
    const float nameW = drawInkedHeading (g, name, r.getX(), r.getCentreY() + 8.5f, 23.0f, active);
    r.removeFromLeft (nameW + 4.0f);
    r.removeFromLeft (8.0f);
    g.setFont (font (12.5f, true).withExtraKerningFactor (0.06f));
    g.setColour (Colours::textFaint);
    g.drawText (kind, r, juce::Justification::centredLeft, false);
}

//==============================================================================
EffectPage::EffectPage (SwarmnessAudioProcessor& p, int b, const char* powerId, const juce::String& name, const juce::String& kind,
                        const juce::String& help, const juce::String& powerTooltip)
    : processor (p), state (p.getAPVTS()), block (b), title (name, kind, help)
{
    addAndMakeVisible (title);
    if (powerId != nullptr)
    {
        addAndMakeVisible (power);
        power.setTooltip (powerTooltip);
        MidiLearnable::tag (power, powerId);
        powerAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, powerId, power);
    }
}

bool EffectPage::computeOn() const
{
    return power.getToggleState() || PageLayout::blockEngaged (processor, block);
}

void EffectPage::tick()
{
    if (power.isVisible())
        power.setEngaged (PageLayout::blockEngaged (processor, block));
    const bool nowOn = computeOn();
    if (nowOn != on)
    {
        on = nowOn;
        title.setActive (on);
        onStateChanged();
        repaint();
    }
}

void EffectPage::resized()
{
    power.setBounds (titleLedBounds (getLocalBounds().toFloat()));
    title.placeIn (titleRow());
    layoutPage();
}

void EffectPage::paint (juce::Graphics& g)
{
    drawPanel (g, getLocalBounds().toFloat());
    PageLayout::paintStripDecor (g, decor, on);
    paintPage (g);
}

void EffectPage::setStrip (const std::vector<PageLayout::Group>& groups)
{
    decor = PageLayout::layoutStrip (stripArea(), groups);
}

void EffectPage::dim (std::initializer_list<juce::Component*> comps, bool off)
{
    for (auto* c : comps)
        c->setAlpha (off ? 0.38f : 1.0f);
}
