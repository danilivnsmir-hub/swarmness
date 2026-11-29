#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "Skin.h"
#include "Ink.h"

/**
 * The AMP's faceplates: each channel's amp gets its own panel behind its knobs, so switching
 * CLEAN / CRUNCH / LEAD / NAM looks like switching amps. The panels are
 * comic plates in the skin's ink: VELVET cream tweed, BRIT gold, STEEL brushed gunmetal with rivets, NAM a board.
 *
 * Everything is drawn in code. Artwork (Skin.h) replaces it without touching code:
 * amp_plate_<style>.png (the panel behind the knobs, 220 px high, drawn 9-slice), style = chrome,
 * brit, steel or nam.
 */
namespace AmpFaceplate
{
    enum Style { chrome = 0, brit, steel, nam };

    inline const char* styleName (int style)
    {
        static const char* names[] { "chrome", "brit", "steel", "nam" };
        return names[juce::jlimit (0, 3, style)];
    }

    /** VELVET's cream and BRIT's gold are light plates: the knobs on them letter in ink. */
    inline bool isLight (int style) noexcept { return style == chrome || style == brit; }
    /** The knob lettering on a plate. */
    inline juce::Colour labelColour (int style) { return isLight (style) ? Ink::ink : Ink::bone; }
    /** The section lines and arrows drawn over a plate. */
    inline juce::Colour lineColour (int style) { return isLight (style) ? Ink::ink.withAlpha (0.45f) : Ink::bone.withAlpha (0.2f); }

    /** A flat inked screw. */
    inline void inkScrew (juce::Graphics& g, juce::Point<float> c, float r, juce::Colour face, float angle)
    {
        const auto area = juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c);
        g.setColour (Ink::ink);
        g.fillEllipse (area.translated (1.0f, 1.5f));
        g.setColour (face);
        g.fillEllipse (area);
        g.setColour (Ink::ink);
        g.drawEllipse (area, 1.4f);
        const juce::Point<float> d (std::cos (angle) * r * 0.7f, std::sin (angle) * r * 0.7f);
        g.drawLine (juce::Line<float> (c - d, c + d), 1.6f);
    }

    /** One of the comic plates (drawn once per size into a cached picture by drawPlate). */
    inline void drawComicPlate (juce::Graphics& g, juce::Rectangle<float> r, int style, bool on)
    {
        const float corner = 7.0f;
        juce::Path shape;
        shape.addRoundedRectangle (r, corner);
        {
            juce::Graphics::ScopedSaveState s (g);
            g.reduceClipRegion (shape);
            juce::Random rng (17 + style);
            switch (style)
            {
                case chrome:   // VELVET: cream tweed - a fine diagonal weave in ink, a heavier thread every fourth, shade along the bottom
                {
                    g.setGradientFill (juce::ColourGradient (juce::Colour (0xfff4e8c6), r.getX(), r.getY(), juce::Colour (0xffd9c391), r.getX(), r.getBottom(), false));
                    g.fillRect (r);
                    for (int dir = 0; dir < 2; ++dir)
                    {
                        int k = 0;
                        for (float x = r.getX() - r.getHeight(); x < r.getRight(); x += 4.0f, ++k)
                        {
                            g.setColour (Ink::ink.withAlpha (k % 4 == 0 ? 0.12f : 0.05f));
                            if (dir == 0) g.drawLine (x, r.getBottom(), x + r.getHeight(), r.getY(), 0.9f);
                            else          g.drawLine (x, r.getY(), x + r.getHeight(), r.getBottom(), 0.9f);
                        }
                    }
                    Ink::halftone (g, shape, r, Ink::ink.withAlpha (0.28f), 5.0f, [r] (juce::Point<float> p)
                    {
                        return 0.55f * juce::jlimit (0.0f, 1.0f, (p.y - (r.getY() + r.getHeight() * 0.6f)) / (r.getHeight() * 0.4f));
                    });
                    break;
                }
                case brit:     // BRIT: a gold panel - brushed, a halftone sheen at the top left, shade at the bottom right
                {
                    g.setGradientFill (juce::ColourGradient (juce::Colour (0xffeab54c), r.getX(), r.getY(), juce::Colour (0xffb5761f), r.getX(), r.getBottom(), false));
                    g.fillRect (r);
                    for (float y = r.getY() + 2.0f; y < r.getBottom(); y += 2.0f + 3.0f * rng.nextFloat())
                    {
                        g.setColour (Ink::ink.withAlpha (0.03f + 0.04f * rng.nextFloat()));
                        const float x0 = r.getX() + r.getWidth() * 0.4f * rng.nextFloat();
                        g.fillRect (juce::Rectangle<float> (x0, y, r.getWidth() * (0.4f + 0.6f * rng.nextFloat()), 0.8f));
                    }
                    const auto tl = r.getTopLeft();
                    const float span = juce::jmax (1.0f, r.getWidth() * 0.45f);
                    Ink::halftone (g, shape, r, Ink::bone.withAlpha (0.55f), 6.0f, [tl, span] (juce::Point<float> p)
                    {
                        return 0.5f * juce::jlimit (0.0f, 1.0f, 1.0f - p.getDistanceFrom (tl) / span);
                    });
                    const auto br = r.getBottomRight();
                    Ink::halftone (g, shape, r, Ink::ink.withAlpha (0.3f), 6.0f, [br, span] (juce::Point<float> p)
                    {
                        return 0.45f * juce::jlimit (0.0f, 1.0f, 1.0f - p.getDistanceFrom (br) / span);
                    });
                    break;
                }
                case steel:    // STEEL: blackened, brushed gunmetal - streaks along it, a cold halftone sheen at the top left, shade at the bottom right, rivets along the edges
                {
                    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff484c54), r.getX(), r.getY(), juce::Colour (0xff25272c), r.getX(), r.getBottom(), false));
                    g.fillRect (r);
                    for (float y = r.getY() + 1.0f; y < r.getBottom(); y += 1.5f + 2.5f * rng.nextFloat())
                    {
                        const bool light = rng.nextBool();
                        g.setColour (light ? Ink::bone.withAlpha (0.02f + 0.04f * rng.nextFloat()) : Ink::ink.withAlpha (0.05f + 0.08f * rng.nextFloat()));
                        const float x0 = r.getX() + r.getWidth() * (0.6f * rng.nextFloat() - 0.1f);
                        g.fillRect (juce::Rectangle<float> (x0, y, r.getWidth() * (0.3f + 0.7f * rng.nextFloat()), 0.7f));
                    }
                    // a soft diagonal sheen across it, as on polished metal
                    {
                        juce::ColourGradient sheen (juce::Colours::white.withAlpha (0.0f), r.getX() + r.getWidth() * 0.15f, r.getY(),
                                                    juce::Colours::white.withAlpha (0.0f), r.getX() + r.getWidth() * 0.55f, r.getBottom(), false);
                        sheen.addColour (0.45, juce::Colours::white.withAlpha (0.07f));
                        sheen.addColour (0.55, juce::Colours::white.withAlpha (0.07f));
                        g.setGradientFill (sheen);
                        g.fillRect (r);
                    }
                    const auto tl = r.getTopLeft(), br = r.getBottomRight();
                    const float span = juce::jmax (1.0f, r.getWidth() * 0.3f);
                    Ink::halftone (g, shape, r, juce::Colour (0xffc8d0da).withAlpha (0.2f), 6.0f, [tl, span] (juce::Point<float> p)
                    {
                        return 0.35f * juce::jlimit (0.0f, 1.0f, 1.0f - p.getDistanceFrom (tl) / span);
                    });
                    Ink::halftone (g, shape, r, Ink::ink.withAlpha (0.45f), 6.0f, [br, span] (juce::Point<float> p)
                    {
                        return 0.5f * juce::jlimit (0.0f, 1.0f, 1.0f - p.getDistanceFrom (br) / span);
                    });
                    // rivets: a row along the top and the bottom, between the corner screws
                    const float in = 11.0f, run = r.getWidth() - 2.0f * in;
                    const int n = juce::jmax (2, (int) (run / 70.0f));
                    for (int k = 1; k < n; ++k)
                        for (float y : { r.getY() + in, r.getBottom() - in })
                        {
                            const auto c = juce::Point<float> (r.getX() + in + run * (float) k / (float) n, y);
                            const auto dome = juce::Rectangle<float> (5.2f, 5.2f).withCentre (c);
                            g.setColour (Ink::ink.withAlpha (0.8f));
                            g.fillEllipse (dome.translated (0.6f, 1.0f));
                            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffa3aab3), dome.getX(), dome.getY(),
                                                                     juce::Colour (0xff3c4047), dome.getRight(), dome.getBottom(), false));
                            g.fillEllipse (dome);
                            g.setColour (Ink::ink);
                            g.drawEllipse (dome, 0.9f);
                            g.setColour (Ink::bone.withAlpha (0.7f));
                            g.fillEllipse (juce::Rectangle<float> (1.3f, 1.3f).withCentre (c - juce::Point<float> (0.9f, 0.9f)));
                        }
                    break;
                }
                default:       // NAM: a board - copper traces inked, pads, a little halftone in the corners
                {
                    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1a1410), r.getX(), r.getY(), juce::Colour (0xff0f0b09), r.getX(), r.getBottom(), false));
                    g.fillRect (r);
                    const juce::Colour copper (0xffc07a2c);
                    for (int i = 0; i < 26; ++i)
                    {
                        float x = r.getX() + r.getWidth() * rng.nextFloat(), y = r.getY() + r.getHeight() * rng.nextFloat();
                        juce::Path p;
                        p.startNewSubPath (x, y);
                        for (int k = 0; k < 3; ++k)
                        {
                            const float len = 20.0f + 70.0f * rng.nextFloat();
                            switch (rng.nextInt (3))
                            {
                                case 0:  x += rng.nextBool() ? len : -len; break;
                                case 1:  y += (rng.nextBool() ? 1.0f : -1.0f) * len * 0.5f; break;
                                default: { const float d = len * 0.4f; x += d; y += rng.nextBool() ? d : -d; break; }   // a 45-degree jog
                            }
                            p.lineTo (x, y);
                        }
                        g.setColour (Ink::ink);
                        g.strokePath (p, juce::PathStrokeType (3.6f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
                        g.setColour (copper.withAlpha (0.55f));
                        g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
                        const auto pad = juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, y });
                        g.setColour (copper.withAlpha (0.7f));
                        g.fillEllipse (pad);
                        g.setColour (Ink::ink);
                        g.drawEllipse (pad, 1.4f);
                        g.fillEllipse (pad.reduced (2.4f));
                    }
                    break;
                }
            }
            if (! on)
            {
                g.setColour (Ink::coal.withAlpha (isLight (style) ? 0.5f : 0.4f));
                g.fillRect (r);
            }
        }

        // a pinstripe inside the edge, and the screws
        g.setColour (isLight (style) ? Ink::ink.withAlpha (0.75f) : (style == steel ? Ink::bone.withAlpha (0.45f) : juce::Colour (0xffc07a2c).withAlpha (0.5f)));
        g.drawRoundedRectangle (r.reduced (4.0f), corner - 3.0f, 1.5f);
        const float in = 11.0f;
        const auto face = isLight (style) ? juce::Colour (0xffe6dccb) : juce::Colour (0xff8a8d93);
        for (auto c : { r.getTopLeft() + juce::Point<float> (in, in), r.getTopRight() + juce::Point<float> (-in, in),
                        r.getBottomLeft() + juce::Point<float> (in, -in), r.getBottomRight() + juce::Point<float> (-in, -in) })
            inkScrew (g, c, 4.0f, face, 0.5f + c.x * 0.013f + c.y * 0.02f);
    }

    /** The panel behind the knobs. */
    inline void drawPlate (juce::Graphics& g, juce::Rectangle<float> r, int style, bool on)
    {
        const float corner = 7.0f;
        // artwork: its own frame and hardware stay put (9-slice), slim and pushed out a little so the
        // knob captions and values sit on the plate, not on the frame; off = a shade darker
        if (Skin::drawNine (g, juce::String ("amp_plate_") + styleName (style), r.expanded (5.0f), 44.0f, 0.45f))
        {
            if (! on)
            {
                g.setColour (juce::Colours::black.withAlpha (0.35f));
                g.fillRoundedRectangle (r.reduced (2.0f), corner);
            }
            return;
        }
        Ink::cached (g, juce::String ("ampPlate") + juce::String (style) + (on ? "on" : "off"), r,
                     [r, style, on] (juce::Graphics& p) { drawComicPlate (p, r, style, on); });
    }
}
