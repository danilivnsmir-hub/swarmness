#pragma once

#include <JuceHeader.h>
#include "BinaryData.h"

/** The night skin's artwork, decoded once (message thread). Released at JUCE shutdown, like Theme::FontCache. */
struct ArtCache : juce::DeletedAtShutdown
{
    juce::Image logo   = load (BinaryData::logo_png, BinaryData::logo_pngSize);
    /** The mascot's animation: [sheet][frame], sheets = MascotBrain::Sheet (fly, yawn, startle), six frames each. */
    std::array<std::array<juce::Image, 6>, 3> mascot { {
        { load (BinaryData::mascot_fly_0_png, BinaryData::mascot_fly_0_pngSize), load (BinaryData::mascot_fly_1_png, BinaryData::mascot_fly_1_pngSize),
          load (BinaryData::mascot_fly_2_png, BinaryData::mascot_fly_2_pngSize), load (BinaryData::mascot_fly_3_png, BinaryData::mascot_fly_3_pngSize),
          load (BinaryData::mascot_fly_4_png, BinaryData::mascot_fly_4_pngSize), load (BinaryData::mascot_fly_5_png, BinaryData::mascot_fly_5_pngSize) },
        { load (BinaryData::mascot_yawn_0_png, BinaryData::mascot_yawn_0_pngSize), load (BinaryData::mascot_yawn_1_png, BinaryData::mascot_yawn_1_pngSize),
          load (BinaryData::mascot_yawn_2_png, BinaryData::mascot_yawn_2_pngSize), load (BinaryData::mascot_yawn_3_png, BinaryData::mascot_yawn_3_pngSize),
          load (BinaryData::mascot_yawn_4_png, BinaryData::mascot_yawn_4_pngSize), load (BinaryData::mascot_yawn_5_png, BinaryData::mascot_yawn_5_pngSize) },
        { load (BinaryData::mascot_startle_0_png, BinaryData::mascot_startle_0_pngSize), load (BinaryData::mascot_startle_1_png, BinaryData::mascot_startle_1_pngSize),
          load (BinaryData::mascot_startle_2_png, BinaryData::mascot_startle_2_pngSize), load (BinaryData::mascot_startle_3_png, BinaryData::mascot_startle_3_pngSize),
          load (BinaryData::mascot_startle_4_png, BinaryData::mascot_startle_4_pngSize), load (BinaryData::mascot_startle_5_png, BinaryData::mascot_startle_5_pngSize) } } };
    juce::Image corner = load (BinaryData::corner_png, BinaryData::corner_pngSize);
    /** Index = AMP channel: Clean, Crunch, Lead, NAM. */
    std::array<juce::Image, 4> covers { load (BinaryData::cover_clean_png, BinaryData::cover_clean_pngSize),
                                        load (BinaryData::cover_crunch_png, BinaryData::cover_crunch_pngSize),
                                        load (BinaryData::cover_lead_png, BinaryData::cover_lead_pngSize),
                                        load (BinaryData::cover_nam_png, BinaryData::cover_nam_pngSize) };

    ~ArtCache() override { instance() = nullptr; }
    static ArtCache*& instance() noexcept { static ArtCache* p = nullptr; return p; }
    static ArtCache& get()
    {
        auto& p = instance();
        if (p == nullptr) p = new ArtCache();
        return *p;
    }

private:
    static juce::Image load (const void* data, int size) { return juce::ImageFileFormat::loadFrom (data, (size_t) size); }
};
