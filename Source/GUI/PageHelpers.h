#pragma once

#include "Pages.h"

/** What the block pages share: the title, the block's state, frequency labels, the TONE3000 menu. */
namespace PageHelpers
{
    using namespace Theme;

    constexpr double kMinHz = 20.0, kMaxHz = 20000.0;

    inline void drawPanelTitle (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title, const juce::String& subtitle, bool active)
    {
        auto row = area.reduced (16.0f, 0.0f).withTrimmedTop (8.0f).withHeight (26.0f);
        drawSectionTitle (g, row, title, active, false);   // the block's PowerButton is the LED
        g.setFont (font (12.5f, true));
        g.setColour (Colours::textFaint);
        g.drawText (subtitle, row.withTrimmedLeft (22.0f + (float) juce::GlyphArrangement::getStringWidthInt (displayFont (23.0f), title) + 12.0f),
                    juce::Justification::centredLeft, false);
    }

    /** The block is sounding right now (its switch, or a stomp / footswitch holding it on). */
    inline bool engagedNow (SwarmnessAudioProcessor& p, int block)
    {
        return (p.getMeters().engagedBlocks.load (std::memory_order_relaxed) & (1u << block)) != 0;
    }

    inline juce::String hzLabel (double f)
    {
        return f >= 1000.0 ? juce::String (f / 1000.0, 0) + "k" : juce::String ((int) f);
    }

    /** TONE3000 scopes a pick to one NAM architecture: ask which (the last one is ticked). */
    inline void tone3000Menu (SwarmnessAudioProcessor& processor, juce::Component& button, Tone3000::Target target, int slot = 0)
    {
        if (! Tone3000::isConfigured())
        {
            processor.browseTone3000 (target, Tone3000::Architecture::a1, slot);
            return;
        }
        const bool a2 = processor.lastTone3000Architecture == Tone3000::Architecture::a2;
        juce::PopupMenu menu;
        menu.addSectionHeader ("TONE3000: which captures?");
        menu.addItem (1, "A2 captures - the new NAM standard (with LITE)", true, a2);
        menu.addItem (2, "A1 captures - the classic ones", true, ! a2);
        juce::Component::SafePointer<juce::Component> safe (&button);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&button),
                            [&processor, safe, target, slot] (int r)
                            {
                                if (r == 0 || safe == nullptr) return;
                                processor.browseTone3000 (target, r == 1 ? Tone3000::Architecture::a2 : Tone3000::Architecture::a1, slot);
                            });
    }
}
