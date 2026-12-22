#include "Controls.h"
#include "Ink.h"
#include "../Parameters.h"
#include <limits>

using namespace Theme;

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
