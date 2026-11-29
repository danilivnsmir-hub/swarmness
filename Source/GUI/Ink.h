#pragma once

#include <JuceHeader.h>
#include <map>

/** The night skin's drawing: black ink under every line, honey fills, comic-print halftone, pre-blurred glows.
    Pure functions; the only state is the glow sprite cache. Message thread. */
namespace Ink
{
    inline const juce::Colour ink   { 0xff000000 };
    inline const juce::Colour coal  { 0xff0a0605 };
    inline const juce::Colour ember { 0xff3a1a06 };
    inline const juce::Colour bone  { 0xfff1e4c8 };

    /** Light honey at the top, venom orange at the bottom (or the other way up). */
    inline juce::ColourGradient honey (juce::Rectangle<float> r, bool downwards = true)
    {
        const float y0 = downwards ? r.getY() : r.getBottom(), y1 = downwards ? r.getBottom() : r.getY();
        juce::ColourGradient gr (juce::Colour (0xffffe08a), r.getX(), y0, juce::Colour (0xffd9600a), r.getX(), y1, false);
        gr.addColour (0.55, juce::Colour (0xffffb22a));
        return gr;
    }

    /** A line in colour over a wider black line. */
    inline void path (juce::Graphics& g, const juce::Path& p, juce::Colour colour, float width)
    {
        g.setColour (ink);
        g.strokePath (p, juce::PathStrokeType (width + 3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (colour);
        g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    /** A gradient fill with a black outline. */
    inline void fill (juce::Graphics& g, const juce::Path& p, const juce::ColourGradient& grad, float outline = 2.0f)
    {
        g.setGradientFill (grad);
        g.fillPath (p);
        g.setColour (ink);
        g.strokePath (p, juce::PathStrokeType (outline, juce::PathStrokeType::curved));
    }

    /** Comic-print dots on a 22 degree grid inside `clip`: each dot's size follows the tone (0..1) at its centre. */
    inline void halftone (juce::Graphics& g, const juce::Path& clip, juce::Rectangle<float> area, juce::Colour dot,
                          float spacing, const std::function<float (juce::Point<float>)>& tone)
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (clip);
        g.setColour (dot);
        const float a = juce::degreesToRadians (22.0f), ca = std::cos (a), sa = std::sin (a);
        const auto c = area.getCentre();
        const int n = (int) (std::hypot (area.getWidth(), area.getHeight()) / spacing) / 2 + 2;
        const auto limit = area.expanded (spacing);
        for (int i = -n; i <= n; ++i)
            for (int j = -n; j <= n; ++j)
            {
                const float u = (float) i * spacing, v = (float) j * spacing;
                const juce::Point<float> p (c.x + u * ca - v * sa, c.y + u * sa + v * ca);
                if (! limit.contains (p))
                    continue;
                const float t = juce::jlimit (0.0f, 1.0f, tone (p));
                if (t < 0.04f)
                    continue;
                const float r = spacing * 0.5f * std::sqrt (t) * 0.95f;
                g.fillEllipse (p.x - r, p.y - r, 2.0f * r, 2.0f * r);
            }
    }

    inline void dashed (juce::Graphics& g, const juce::Path& p, juce::Colour colour, float width, float dash = 5.0f, float gap = 4.0f)
    {
        juce::Path d;
        const float pattern[] { dash, gap };
        juce::PathStrokeType (width).createDashedStroke (d, p, pattern, 2);
        g.setColour (colour);
        g.fillPath (d);
    }

    /** A picture drawn once per key (which must name its size and the device scale) and reused: for the costly,
        unchanging parts - halftone, inked lettering. Keeps at most 256 pictures. */
    /** The pictures and glow sprites, released at JUCE shutdown (not at library unload, after JUCE is gone). */
    struct Caches : juce::DeletedAtShutdown
    {
        std::map<juce::String, juce::Image> pictures;
        float picturesScale = -1.0f;
        std::map<int, juce::Image> sprites;
        ~Caches() override { instance() = nullptr; }
        static Caches*& instance() noexcept { static Caches* p = nullptr; return p; }
        static Caches& get()
        {
            auto& p = instance();
            if (p == nullptr) p = new Caches();
            return *p;
        }
    };

    inline void cached (juce::Graphics& g, const juce::String& key, juce::Rectangle<float> area,
                        const std::function<void (juce::Graphics&)>& draw)
    {
        auto& caches = Caches::get();
        auto& pictures = caches.pictures;
        const float scale = juce::jmax (0.25f, g.getInternalContext().getPhysicalPixelScaleFactor());
        if (std::abs (scale - caches.picturesScale) > 0.004f)
        {
            // one scale at a time: a resize or a zoom drops the old scale's pictures instead of piling them up
            pictures.clear();
            caches.picturesScale = scale;
        }
        // on whole device pixels: a picture put between two would be resampled, soft
        const int w = juce::jmax (1, juce::roundToInt (area.getWidth() * scale)), h = juce::jmax (1, juce::roundToInt (area.getHeight() * scale));
        area = { std::round (area.getX() * scale) / scale, std::round (area.getY() * scale) / scale, (float) w / scale, (float) h / scale };
        const auto fullKey = key + "@" + juce::String (scale, 2) + "/" + juce::String (w) + "x" + juce::String (h);
        auto it = pictures.find (fullKey);
        if (it == pictures.end())
        {
            if (pictures.size() > 256)
                pictures.clear();
            juce::Image img (juce::Image::ARGB, w, h, true);
            juce::Graphics ig (img);
            ig.addTransform (juce::AffineTransform::translation (-area.getX(), -area.getY()).scaled (scale));
            draw (ig);
            it = pictures.emplace (fullKey, img).first;
        }
        g.drawImage (it->second, area);
    }

    /** Tests: how many cached pictures have this text in their key. */
    inline int cachedCountForTests (const juce::String& part)
    {
        int n = 0;
        for (const auto& [k, v] : Caches::get().pictures)
            n += k.contains (part) ? 1 : 0;
        return n;
    }

    /** A soft orange disc, made once per radius (the glow is never blurred per frame). */
    inline const juce::Image& glowSprite (int radius)
    {
        auto& img = Caches::get().sprites[juce::jlimit (1, 256, radius)];
        if (img.isNull())
        {
            const int size = radius * 4;
            img = juce::Image (juce::Image::ARGB, size, size, true);
            juce::Graphics g (img);
            const float h = (float) size * 0.5f;
            juce::ColourGradient gr (juce::Colour (0xffff8a0a).withAlpha (0.65f), h, h, juce::Colour (0xffff8a0a).withAlpha (0.0f), h, 0.0f, true);
            g.setGradientFill (gr);
            g.fillEllipse (0.0f, 0.0f, (float) size, (float) size);
        }
        return img;
    }

    inline void glow (juce::Graphics& g, juce::Point<float> centre, float radius, float alpha = 1.0f)
    {
        const auto& s = glowSprite (juce::jmax (4, juce::roundToInt (radius)));
        g.setOpacity (juce::jlimit (0.0f, 1.0f, alpha));
        g.drawImage (s, juce::Rectangle<float> (radius * 4.0f, radius * 4.0f).withCentre (centre));
        g.setOpacity (1.0f);
    }

    /** A graph's window: black border, a warm glow left of centre fading to coal. */
    inline void graphInset (juce::Graphics& g, juce::Rectangle<float> r)
    {
        juce::Path box;
        box.addRoundedRectangle (r, 6.0f);
        g.setGradientFill (juce::ColourGradient (ember, r.getX() + r.getWidth() * 0.3f, r.getY() + r.getHeight() * 0.45f,
                                                 coal, r.getRight(), r.getBottom(), true));
        g.fillPath (box);
        g.setColour (ink);
        g.strokePath (box, juce::PathStrokeType (2.5f));
    }

    /** An inked plate: hard offset shadow, fill, halftone in the lower half of large plates, black border. */
    inline void panel (juce::Graphics& g, juce::Rectangle<float> r, float corner, juce::Colour fillColour, float border = 2.6f)
    {
        juce::Path plate;
        plate.addRoundedRectangle (r, corner);
        g.setColour (ink);
        g.fillPath (plate, juce::AffineTransform::translation (3.0f, 4.0f));
        g.setColour (fillColour);
        g.fillPath (plate);
        if (r.getHeight() > 50.0f && r.getWidth() > 60.0f)
            cached (g, "panelShade" + juce::String (corner, 1), r, [r, plate] (juce::Graphics& ig)
            {
                halftone (ig, plate, r, ink.withAlpha (0.45f), 4.4f,
                          [r] (juce::Point<float> p) { return juce::jmax (0.0f, (p.y - r.getCentreY()) / (r.getHeight() * 0.5f)) * 0.8f; });
            });
        g.setColour (ink);
        g.strokePath (plate, juce::PathStrokeType (border));
    }
}
