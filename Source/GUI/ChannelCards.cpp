#include "Pages.h"
#include "PageHelpers.h"
#include "ArtCache.h"

using namespace Theme;
using namespace PageHelpers;

ChannelCards::ChannelCards()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("The amp: VELVET (a tube clean - warm, a little sag, breaks up from GAIN 5), BRIT (a cranked British crunch), "
                "STEEL (tight high gain), or NAM (a Neural Amp Modeler capture of any amp). The curve on a card is that amp's tone stack "
                "at this rig's BASS / MID / TREBLE");
}

void ChannelCards::bind (juce::RangedAudioParameter& p)
{
    attachment.reset();
    attachment = std::make_unique<juce::ParameterAttachment> (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, p.paramID);
}

void ChannelCards::setRigColour (juce::Colour c)  { if (c != colour) { colour = c; repaint(); } }
void ChannelCards::setActive (bool a)             { if (a != active) { active = a; repaint(); } }

void ChannelCards::setTone (int channel, float b, float m, float t)
{
    auto& tone = tones[(size_t) juce::jlimit (0, 2, channel)];
    if (tone != std::array<float, 3> { b, m, t })
    {
        tone = { b, m, t };
        repaint();
    }
}

void ChannelCards::setGlow (float level)
{
    if (std::abs (level - glow) > 0.01f)
    {
        glow = level;
        repaint (cardBounds (selected).expanded (6.0f).toNearestInt());
    }
}

void ChannelCards::setNamText (const juce::String& name, const juce::String& line, juce::Colour lineColour, bool dragHover)
{
    if (name != namName || line != namLine || lineColour != namLineColour || dragHover != namDrag)
    {
        namName = name; namLine = line; namLineColour = lineColour; namDrag = dragHover;
        repaint (cardBounds (AmpBlock::nam).toNearestInt());
    }
}

juce::Rectangle<float> ChannelCards::cardBounds (int i) const
{
    // the picked NAM card takes two shares: its capture's controls live on it
    const bool wideNam = selected == AmpBlock::nam;
    const float gap = 10.0f, shares = wideNam ? 5.0f : 4.0f;
    const float unit = ((float) getWidth() - 3.0f * gap) / shares;
    float x = 0.0f;
    for (int k = 0; k < i; ++k)
        x += unit * (k == AmpBlock::nam && wideNam ? 2.0f : 1.0f) + gap;
    return { x, 0.0f, unit * (i == AmpBlock::nam && wideNam ? 2.0f : 1.0f), (float) getHeight() };
}

int ChannelCards::cardAt (juce::Point<float> p) const
{
    for (int i = 0; i <= AmpBlock::nam; ++i)
        if (cardBounds (i).contains (p))
            return i;
    return -1;
}

juce::Rectangle<int> ChannelCards::namButtonArea() const
{
    return cardBounds (AmpBlock::nam).reduced (12.0f, 8.0f).removeFromBottom (26.0f).toNearestInt() + getPosition();
}

void ChannelCards::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || attachment == nullptr)
        return;
    const int i = cardAt (e.position);
    if (i >= 0 && i != selected)
        attachment->setValueAsCompleteGesture ((float) i);
}

void ChannelCards::mouseMove (const juce::MouseEvent& e)
{
    const int h = cardAt (e.position);
    if (h != hovered)
    {
        hovered = h;
        repaint();
    }
}

void ChannelCards::updateCover (int i, juce::Rectangle<int> size, float scale)
{
    const juce::String key = juce::String (size.getWidth()) + "x" + juce::String (size.getHeight()) + "@" + juce::String (scale, 2);
    if (key == coverKey[(size_t) i])
        return;
    coverKey[(size_t) i] = key;
    const int w = juce::roundToInt ((float) size.getWidth() * scale), h = juce::roundToInt ((float) size.getHeight() * scale);
    const auto area = juce::Rectangle<float> ((float) w, (float) h);
    {
        auto& lit = coverLit[(size_t) i];
        lit = juce::Image (juce::Image::ARGB, w, h, true);
        {
            juce::Graphics g (lit);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (ArtCache::get().covers[(size_t) i], area, juce::RectanglePlacement::fillDestination);
            // scrims: dark under the lettering on the left and along the bottom (the tone curve)
            juce::ColourGradient across (juce::Colours::black.withAlpha (0.82f), 0.0f, 0.0f, juce::Colours::black.withAlpha (0.05f), (float) w, 0.0f, false);
            across.addColour (0.45, juce::Colours::black.withAlpha (0.35f));
            g.setGradientFill (across);
            g.fillRect (area);
            juce::ColourGradient down (juce::Colours::black.withAlpha (0.0f), 0.0f, (float) h * 0.55f, juce::Colours::black.withAlpha (0.7f), 0.0f, (float) h, false);
            g.setGradientFill (down);
            g.fillRect (area);
            juce::Path all;
            all.addRectangle (area);
            Ink::halftone (g, all, area, Ink::ink.withAlpha (0.35f), 4.4f * scale, [h] (juce::Point<float> p)
            {
                return juce::jmax (0.0f, (p.y - (float) h * 0.4f) / ((float) h * 0.6f));
            });
        }
        // muted: less colour, darker (the cards not picked)
        auto& muted = coverMuted[(size_t) i];
        muted = lit.createCopy();
        juce::Image::BitmapData px (muted, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const auto c = px.getPixelColour (x, y);
                const float luma = 0.299f * c.getFloatRed() + 0.587f * c.getFloatGreen() + 0.114f * c.getFloatBlue();
                auto mix = [luma] (float v) { return 0.72f * (0.7f * v + 0.3f * luma); };
                px.setPixelColour (x, y, juce::Colour::fromFloatRGBA (mix (c.getFloatRed()), mix (c.getFloatGreen()), mix (c.getFloatBlue()), c.getFloatAlpha()));
            }
    }
}

void ChannelCards::paint (juce::Graphics& g)
{
    static const char* names[] { "VELVET", "BRIT", "STEEL", "NAM" };
    static const char* kinds[] { "CLEAN", "CRUNCH", "HIGH GAIN", "YOUR CAPTURE" };
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
    for (int i = 0; i <= AmpBlock::nam; ++i)
        updateCover (i, cardBounds (i).reduced (1.0f).toNearestInt(), scale);
    if (! active)
        g.beginTransparencyLayer (0.5f);
    for (int i = 0; i <= AmpBlock::nam; ++i)
    {
        const auto r = cardBounds (i).reduced (1.0f);
        const bool picked = i == selected, hov = i == hovered;
        juce::Path card;
        card.addRoundedRectangle (r, 6.0f);

        // the card: a hard shadow, its cover (muted unless picked), an inked edge
        g.setColour (Ink::ink);
        g.fillPath (card, juce::AffineTransform::translation (3.0f, 4.0f));
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (card);
            g.drawImage (picked || hov ? coverLit[(size_t) i] : coverMuted[(size_t) i], r);
            if (i == AmpBlock::nam && picked)
            {
                // the capture's card carries text and buttons: the circuit sinks back behind them
                g.setColour (Ink::ink.withAlpha (0.6f));
                g.fillRect (r);
            }
        }
        if (picked)
        {
            const float lit = active ? glow : 0.0f;
            g.setColour (colour.withAlpha (0.25f + 0.3f * lit));
            g.strokePath (card, juce::PathStrokeType (7.0f));
        }
        g.setColour (Ink::ink);
        g.strokePath (card, juce::PathStrokeType (picked ? 3.6f : 2.6f));
        if (picked)
        {
            juce::Path rim;
            rim.addRoundedRectangle (r.reduced (3.0f), 4.0f);
            g.setColour (colour);
            g.strokePath (rim, juce::PathStrokeType (2.0f));
            // honey running off its lower edge
            for (float fx : { 0.14f, 0.6f, 0.86f })
            {
                const float x = r.getX() + r.getWidth() * fx, y = r.getBottom() - 1.0f, len = 6.0f + 4.0f * fx;
                juce::Path drip;
                drip.startNewSubPath (x - 3.0f, y);
                drip.quadraticTo (x - 2.5f, y + len * 0.6f, x, y + len);
                drip.quadraticTo (x + 2.5f, y + len * 0.6f, x + 3.0f, y);
                drip.closeSubPath();
                drip.addEllipse (x - 2.6f, y + len - 0.5f, 5.2f, 5.2f);
                g.setColour (colour);
                g.fillPath (drip);
                g.setColour (Ink::ink);
                g.strokePath (drip, juce::PathStrokeType (1.4f));
            }
        }

        auto t = r.reduced (12.0f, 8.0f);
        auto head = t.removeFromTop (28.0f);
        const float nameW = drawInkedHeading (g, names[i], head.getX(), head.getY() + 24.0f, 27.0f, picked, Ink::bone) + 6.0f;
        head.removeFromLeft (nameW);
        if (i == AmpBlock::nam && picked)
        {
            // the capture's card: its name beside the title, a line under it, the buttons at the bottom
            head.removeFromLeft (6.0f);
            g.setFont (font (15.0f, true));
            g.setColour (namName.isNotEmpty() ? Ink::bone : Colours::textDim);
            g.drawFittedText (namName.isNotEmpty() ? namName : juce::String ("no capture loaded"), head.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
            g.setFont (font (12.0f));
            g.setColour (namLineColour);
            g.drawFittedText (namLine, t.removeFromTop (32.0f).toNearestInt(), juce::Justification::topLeft, 2, 0.85f);
            if (namDrag)
            {
                g.setColour (Colours::accentBright);
                g.drawRoundedRectangle (r.reduced (3.0f), 6.0f, 1.5f);
            }
            continue;
        }
        g.setFont (label (13.0f));
        g.setColour (picked ? Colours::accentBright : juce::Colour (0xffbfa883));
        g.drawText (kinds[i], t.removeFromTop (16.0f), juce::Justification::centredLeft, false);
        if (i == AmpBlock::nam)
        {
            g.setFont (font (11.5f, true));
            g.setColour (juce::Colour (0xffd8c39c));
            g.drawFittedText ("any amp as a .nam capture - pick it, then load one or browse TONE3000", t.toNearestInt(),
                              juce::Justification::bottomLeft, 2, 0.85f);
            continue;
        }

        // the tone stack at this channel's own knobs, 60 Hz .. 8 kHz, its own top at the top
        const auto& [bass, mid, treble] = tones[(size_t) juce::jlimit (0, 2, i)];
        const auto plot = t.withTrimmedTop (4.0f);
        constexpr int n = 48;
        std::array<float, n + 1> db {};
        float top = -100.0f;
        for (int k = 0; k <= n; ++k)
        {
            db[(size_t) k] = AmpBlock::toneStackDb (i, bass, mid, treble, 60.0f * std::pow (8000.0f / 60.0f, (float) k / (float) n));
            top = juce::jmax (top, db[(size_t) k]);
        }
        juce::Path curve;
        for (int k = 0; k <= n; ++k)
        {
            const float x = plot.getX() + plot.getWidth() * (float) k / (float) n;
            const float y = plot.getY() + plot.getHeight() * juce::jlimit (0.0f, 1.0f, (top - db[(size_t) k]) / 24.0f);
            if (k == 0) curve.startNewSubPath (x, y); else curve.lineTo (x, y);
        }
        Ink::path (g, curve, picked ? Colours::accentBright : juce::Colour (0xffd8c39c), picked ? 2.4f : 1.8f);
    }
    if (! active)
        g.endTransparencyLayer();
}
