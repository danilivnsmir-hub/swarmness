#pragma once

#include <JuceHeader.h>
#include "BinaryData.h"
#include "Skin.h"
#include "Ink.h"

/**
 * Colours, fonts and drawing helpers shared by every GUI component.
 * Look: "necro-bees" after the logo - charred black, honey-to-venom-orange gradients,
 * bone text, honeycomb and grime.
 */
namespace Theme
{
    namespace Colours
    {
        inline const juce::Colour background   { 0xff0a0807 };
        inline const juce::Colour backgroundHi { 0xff1a120c };
        inline const juce::Colour panel        { 0xff120e0b };
        inline const juce::Colour panelHi      { 0xff1d1610 };
        inline const juce::Colour panelBorder  { 0xff3b2815 };
        inline const juce::Colour inset        { 0xff070504 };
        inline const juce::Colour accent       { 0xffff8a0a };   // venom orange
        inline const juce::Colour accentBright { 0xffffc93a };   // honey
        inline const juce::Colour accentDeep   { 0xffc2410c };   // dried blood-orange
        inline const juce::Colour text         { 0xffeee1c4 };   // bone
        inline const juce::Colour textDim      { 0xff9e8a6c };
        inline const juce::Colour textFaint    { 0xff5f503d };
        inline const juce::Colour ledGreen     { 0xff9cff4c };
        inline const juce::Colour ledRed       { 0xffff2d1a };
        inline const juce::Colour venom        { 0xffb05cff };
        inline const juce::Colour meterLow     { 0xffc26a00 };
        inline const juce::Colour meterMid     { 0xffffc93a };
        inline const juce::Colour meterHigh    { 0xffff2d1a };
    }

    /** The embedded typefaces. Owned by JUCE's shutdown list (not function statics): they are released
        while JUCE is still up, instead of at library unload after FreeType is gone (a crash on exit on Linux). */
    struct FontCache : juce::DeletedAtShutdown
    {
        juce::Typeface::Ptr heading = juce::Typeface::createSystemTypefaceFor (BinaryData::SwarmnessStingHeavy_otf, BinaryData::SwarmnessStingHeavy_otfSize);
        juce::Typeface::Ptr label = juce::Typeface::createSystemTypefaceFor (BinaryData::BarlowCondensedExtraBold_ttf, BinaryData::BarlowCondensedExtraBold_ttfSize);
        juce::Typeface::Ptr small = juce::Typeface::createSystemTypefaceFor (BinaryData::BarlowCondensedBold_ttf, BinaryData::BarlowCondensedBold_ttfSize);

        ~FontCache() override { instance() = nullptr; }
        static FontCache*& instance() noexcept { static FontCache* p = nullptr; return p; }
        static FontCache& get()   // message thread
        {
            auto& p = instance();
            if (p == nullptr) p = new FontCache();
            return *p;
        }
    };

    /** Headings: Swarmness Sting Heavy (ours; capitals, digits and + - / > . ! only - see headingText). */
    inline juce::Font heading (float height) { return juce::Font (juce::FontOptions (FontCache::get().heading).withHeight (height)); }
    /** Labels (knob names, selectors): Barlow Condensed ExtraBold (SIL OFL). */
    inline juce::Font label (float height)   { return juce::Font (juce::FontOptions (FontCache::get().label).withHeight (height)); }
    /** Values, axes, hints: Barlow Condensed Bold (SIL OFL). */
    inline juce::Font small (float height)   { return juce::Font (juce::FontOptions (FontCache::get().small).withHeight (height)); }

    /** The existing call sites: bold = label, regular = small. Barlow runs a little narrower than the
        old face at the same height, so heights grow a touch to keep the text about as wide. */
    inline juce::Font font (float height, bool bold = false) { return bold ? label (height * 1.04f) : small (height * 1.04f); }
    inline juce::Font displayFont (float height) { return heading (height); }

    /** The characters Swarmness Sting has. */
    inline const juce::String& headingCharset()
    {
        static const juce::String set ("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+-/>.! ");
        return set;
    }

    /** Text for the heading font: upper case, every character it lacks replaced (accents dropped,
        separators become '-', '&' becomes '+', '%' is dropped, anything else a space). */
    inline juce::String headingText (const juce::String& s)
    {
        juce::String out;
        for (auto ch : s.toUpperCase())
        {
            if (headingCharset().containsChar (ch))                        out << juce::String::charToString (ch);
            else if (ch == '&')                                            out << "+";
            else if (ch == 0xb7 || ch == ':' || ch == '|' || ch == '_')    out << "-";
            else if (ch >= 0xc8 && ch <= 0xcb)                             out << "E";
            else if (ch >= 0xc0 && ch <= 0xc5)                             out << "A";
            else if (ch >= 0xcc && ch <= 0xcf)                             out << "I";
            else if ((ch >= 0xd2 && ch <= 0xd6) || ch == 0xd8)             out << "O";
            else if (ch >= 0xd9 && ch <= 0xdc)                             out << "U";
            else if (ch == 0xc7)                                           out << "C";
            else if (ch == 0xd1)                                           out << "N";
            else if (ch == '%')                                            {}
            else                                                           out << " ";
        }
        return out;
    }

    /** Honey -> venom gradient across an area (vertical). */
    inline juce::ColourGradient honeyGradient (juce::Rectangle<float> r, float alpha = 1.0f)
    {
        juce::ColourGradient grad (Colours::accentBright.withAlpha (alpha), r.getX(), r.getY(),
                                   Colours::accentDeep.withAlpha (alpha), r.getX(), r.getBottom(), false);
        grad.addColour (0.55, Colours::accent.withAlpha (alpha));
        return grad;
    }

    /** Flat-topped hexagon inscribed in r. */
    inline juce::Path hexagon (juce::Rectangle<float> r, bool pointyTop = false)
    {
        juce::Path p;
        const auto c = r.getCentre();
        const float rx = r.getWidth() * 0.5f, ry = r.getHeight() * 0.5f;
        for (int i = 0; i < 6; ++i)
        {
            const float a = juce::MathConstants<float>::pi / 3.0f * (float) i + (pointyTop ? juce::MathConstants<float>::pi / 6.0f : 0.0f);
            const juce::Point<float> pt (c.x + rx * std::cos (a), c.y + ry * std::sin (a));
            if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
        }
        p.closeSubPath();
        return p;
    }

    /** The controls' shape (pills, segmented selectors): a rounded capsule, like the chain's cards.
        (The hexagon stays for LEDs, footswitches and the honeycomb.) */
    inline juce::Path pillShape (juce::Rectangle<float> r)
    {
        juce::Path p;
        p.addRoundedRectangle (r, juce::jmin (r.getHeight() * 0.3f, 7.0f));
        return p;
    }

    /** A plate with rounded corners (buttons, frames). */
    inline juce::Path roundedPlate (juce::Rectangle<float> r, float corner)
    {
        juce::Path p;
        p.addRoundedRectangle (r, corner);
        return p;
    }

    /** Honeycomb outline pattern over an area (flat-topped cells of the given radius). */
    inline void drawHoneycomb (juce::Graphics& g, juce::Rectangle<float> area, float radius, juce::Colour colour, float thickness)
    {
        const float w = radius * 1.5f, h = radius * std::sqrt (3.0f);
        juce::Path cells;
        int col = 0;
        for (float x = area.getX() - radius; x < area.getRight() + radius; x += w, ++col)
            for (float y = area.getY() - h + ((col & 1) ? h * 0.5f : 0.0f); y < area.getBottom() + h; y += h)
                cells.addPath (hexagon (juce::Rectangle<float> (radius * 2.0f, h).withCentre ({ x, y })));
        g.setColour (colour);
        g.strokePath (cells, juce::PathStrokeType (thickness));
    }

    /** Deterministic grime: specks and scratches, seeded by the area so it never flickers. */
    inline void drawGrime (juce::Graphics& g, juce::Rectangle<float> r, float density = 1.0f)
    {
        juce::Random rng ((juce::int64) (r.getX() * 131.0f + r.getY() * 977.0f + r.getWidth()));
        const int specks = (int) (r.getWidth() * r.getHeight() / 900.0f * density);
        for (int i = 0; i < specks; ++i)
        {
            const float x = r.getX() + rng.nextFloat() * r.getWidth();
            const float y = r.getY() + rng.nextFloat() * r.getHeight();
            const float s = 0.6f + rng.nextFloat() * 1.6f;
            g.setColour ((rng.nextBool() ? juce::Colours::black : Colours::accent).withAlpha (0.05f + rng.nextFloat() * 0.07f));
            g.fillEllipse (x, y, s, s);
        }
        const int scratches = (int) (r.getWidth() / 90.0f * density);
        for (int i = 0; i < scratches; ++i)
        {
            const float x = r.getX() + rng.nextFloat() * r.getWidth();
            const float y = r.getY() + rng.nextFloat() * r.getHeight();
            const float len = 8.0f + rng.nextFloat() * 30.0f;
            const float a = -0.6f + rng.nextFloat() * 1.2f;
            g.setColour (Colours::text.withAlpha (0.025f + rng.nextFloat() * 0.03f));
            g.drawLine (x, y, x + len * std::cos (a), y + len * std::sin (a), 0.7f);
        }
    }

    /** A panel: a calm dark plate, a soft shadow, a hairline border and a faint light along its top edge.
        Artwork (Skin.h): panel.png, or panel_footboard.png for the footswitch plate (`footboard`). */
    inline void drawPanel (juce::Graphics& g, juce::Rectangle<float> r, float corner = 10.0f, bool footboard = false)
    {
        if (footboard ? Skin::drawNine (g, "panel_footboard", r, 48.0f, 0.7f)
                      : Skin::drawNine (g, "panel", r, 40.0f, 0.7f))
            return;

        Ink::panel (g, r, corner, footboard ? juce::Colour (0xff1a120c) : juce::Colour (0xff120e0b));
    }

    /** A sunken window for graphs, curves and text (artwork: panel_inset.png). */
    inline void drawInset (juce::Graphics& g, juce::Rectangle<float> r, float corner = 6.0f)
    {
        if (! Skin::drawNine (g, "panel_inset", r, 20.0f, 0.6f))
            Ink::graphInset (g, r.withSizeKeepingCentre (r.getWidth(), r.getHeight()));
        juce::ignoreUnused (corner);
    }

    /** Where a panel's title LED sits (area = the panel): a block's power button goes exactly there. */
    inline juce::Rectangle<int> titleLedBounds (juce::Rectangle<float> panel)
    {
        return juce::Rectangle<int> (24, 24).withCentre ({ juce::roundToInt (panel.getX() + 16.0f + 6.0f), juce::roundToInt (panel.getY() + 8.0f + 13.0f) });
    }

    /** Sting lettering, inked: a dark offset copy, a black outline, then honey (active) or dim bone.
        Returns the lettering's width. */
    inline float drawInkedHeading (juce::Graphics& g, const juce::String& title, float x, float baseline, float height, bool active,
                                   juce::Colour offColour = Colours::textDim)
    {
        juce::GlyphArrangement glyphs;
        glyphs.addLineOfText (heading (height), headingText (title), 0.0f, 0.0f);
        const auto box = glyphs.getBoundingBox (0, -1, true);
        // drawn once per text, size, state and colour, then reused (the stroked outline is costly)
        const auto area = box.expanded (height * 0.15f).withRight (box.getRight() + height * 0.15f + 2.0f).withBottom (box.getBottom() + height * 0.15f + 2.0f)
                              .translated (x, baseline);
        Ink::cached (g, "heading|" + title + "|" + juce::String (height, 1) + (active ? "|on" : "|off") + offColour.toString(), area,
                     [&glyphs, x, baseline, height, active, offColour] (juce::Graphics& ig)
        {
            juce::Path letters;
            glyphs.createPath (letters);
            letters.applyTransform (juce::AffineTransform::translation (x, baseline));
            const auto lb = letters.getBounds();
            ig.setColour (active ? juce::Colour (0xff5a1404) : Ink::ink);
            ig.fillPath (letters, juce::AffineTransform::translation (2.0f, 2.0f));
            ig.setColour (Ink::ink);
            ig.strokePath (letters, juce::PathStrokeType (height * 0.13f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (active)
                ig.setGradientFill (Ink::honey (lb));
            else
                ig.setColour (offColour);
            ig.fillPath (letters);
        });
        return box.getWidth();
    }

    /** Section title: hex LED + spiky metal lettering in the honey gradient when active.
        drawLed = false: the space stays, a power button (PowerButton) is the LED. */
    inline void drawSectionTitle (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title, bool active, bool drawLed = true)
    {
        const auto led = area.removeFromLeft (12.0f).withSizeKeepingCentre (12.0f, 11.0f);
        if (! drawLed) {}
        else if (active)
        {
            g.setColour (Colours::accent.withAlpha (0.35f));
            g.fillPath (hexagon (led.expanded (4.0f)));
            g.setGradientFill (honeyGradient (led));
            g.fillPath (hexagon (led));
        }
        else
        {
            g.setColour (Colours::textFaint);
            g.strokePath (hexagon (led), juce::PathStrokeType (1.2f));
        }
        area.removeFromLeft (8.0f);

        drawInkedHeading (g, title, area.getX(), area.getCentreY() + 8.5f, 23.0f, active);
    }
}
