#include "Pages.h"
#include "PageHelpers.h"
#include "GraphGeometry.h"

using namespace Theme;
using namespace PageHelpers;

//==============================================================================
TailView::TailView (SwarmnessAudioProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (false, false);
    setTooltip ("The reverb's tail: the gap of PRE-DELAY, the build-up and the decay (or the IR loaded), glowing with what rings now");
}

juce::String TailView::settingsKey() const
{
    auto& s = processor.getAPVTS();
    juce::String k;
    for (auto* id : { ParamIDs::revType, ParamIDs::revFreeze, ParamIDs::revPreDelay, ParamIDs::revDecay, ParamIDs::revSize, ParamIDs::revEarly,
                      ParamIDs::revDiffusion, ParamIDs::revShimmer, ParamIDs::revMix, ParamIDs::revTone, ParamIDs::revBass, ParamIDs::revMod,
                      ParamIDs::revWidth, ParamIDs::revOn })
        k << juce::String (s.getRawParameterValue (id)->load(), 3) << "|";
    return k + juce::String (processor.getReverbIRSeconds(), 3) + processor.getReverbIRDescription();
}

void TailView::tick (float wetLevel, bool on)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    clock.feed (on ? processor.getUiInputPeak() : 0.0f, now);   // the block off: no tail, no cursor
    const float before = glow, beforeT = cursorT;
    glow = juce::jmax (wetLevel, glow * 0.9f);
    cursorT = clock.secondsSince (now);
    const auto key = settingsKey();
    const bool settingsMoved = key != tickKey;
    tickKey = key;
    if (settingsMoved || std::abs (glow - before) > 0.004f || cursorT < spanS + 0.4f || beforeT < spanS + 0.4f)
    {
        ++repaints;
        repaint();
    }
}

void TailView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    auto& s = processor.getAPVTS();
    auto v = [&s] (const char* id) { return s.getRawParameterValue (id)->load(); };
    const int type = (int) v (ParamIDs::revType);
    const bool irMode = type == ReverbStage::impulse;
    const bool frozen = v (ParamIDs::revFreeze) > 0.5f;
    const float pd = v (ParamIDs::revPreDelay) * 0.001f;
    const float decay = v (ParamIDs::revDecay);
    const float size = v (ParamIDs::revSize) * 0.01f, early = v (ParamIDs::revEarly) * 0.01f;
    const float diffusion = v (ParamIDs::revDiffusion) * 0.01f, shimmer = v (ParamIDs::revShimmer) * 0.01f;
    const double irSeconds = processor.getReverbIRSeconds();
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();

    const juce::String key = juce::String (getWidth()) + "x" + juce::String (getHeight()) + "@" + juce::String (scale, 2) + "|" + settingsKey();
    const float mix = v (ParamIDs::revMix) * 0.01f, tone = v (ParamIDs::revTone) * 0.01f, lowDecay = v (ParamIDs::revBass);
    const float mod = v (ParamIDs::revMod) * 0.01f, width = v (ParamIDs::revWidth) / 150.0f;
    if (key != pictureKey || picture.isNull())
    {
        pictureKey = key;
        picture = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (r.getWidth() * scale)),
                               juce::jmax (1, juce::roundToInt (r.getHeight() * scale)), true);
        juce::Graphics pg (picture);
        pg.addTransform (juce::AffineTransform::scale (scale));
        Ink::graphInset (pg, r);

        const auto envelope = irMode ? processor.getReverbIREnvelope() : std::vector<float>();
        const bool nonlin = type == ReverbStage::reverse || type == ReverbStage::gated;
        const float nlLen = ReverbStage::nonlinSeconds (decay);
        const float total = irMode ? (float) juce::jmax (0.3, irSeconds + pd)
                                   : (nonlin ? juce::jmax (0.6f, pd + nlLen * 1.3f) : juce::jmax (0.6f, pd + decay * 1.05f));
        const auto plot = r.reduced (14.0f, 14.0f).withTrimmedBottom (20.0f);
        const float mid = plot.getCentreY(), half = plot.getHeight() * 0.5f - 3.0f;
        pxPerS = plot.getWidth() / total;
        plotX = plot.getX();
        plotArea = plot;
        spanS = total;
        tailTop.clear();
        auto xOf = [&] (float t) { return plot.getX() + t * pxPerS; };

        // the seconds: dotted lines and labels on the floor
        pg.setFont (small (11.0f));
        const float stepS = total > 8.0f ? 2.0f : (total > 3.0f ? 1.0f : (total > 1.2f ? 0.5f : 0.1f));
        for (float t = 0.0f; t <= total + 1.0e-3f; t += stepS)
        {
            juce::Path line;
            line.startNewSubPath (xOf (t), plot.getY());
            line.lineTo (xOf (t), plot.getBottom() + 2.0f);
            Ink::dashed (pg, line, Ink::bone.withAlpha (0.10f), 0.8f, 1.5f, 4.0f);
            pg.setColour (juce::Colour (0xff8a7458));
            pg.drawText (juce::String (t, stepS < 1.0f ? 1 : 0) + " s", juce::Rectangle<float> (xOf (t) + 4.0f, plot.getBottom() + 4.0f, 40.0f, 13.0f),
                         juce::Justification::centredLeft, false);
        }
        pg.setColour (Ink::bone.withAlpha (0.22f));
        pg.fillRect (juce::Rectangle<float> (plot.getX() - 6.0f, mid - 0.75f, plot.getWidth() + 6.0f, 1.5f));

        if (irMode && envelope.empty())
        {
            pg.setFont (heading (22.0f));
            pg.setColour (Colours::textDim);
            pg.drawText (headingText ("load an impulse response"), plot, juce::Justification::centred, false);
        }
        else
        {
            // the level at time t on a dB scale (-60 .. 0 dB): the decay reads as a straight slope
            auto toDisplay = [] (float gain) { return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (gain, -100.0f) + 60.0f) / 60.0f); };
            const float rise = type == ReverbStage::bloom ? 0.3f + 0.3f * size : 0.012f + 0.05f * size;
            auto env = [&] (float t) -> float
            {
                if (t < pd)
                    return 0.0f;
                const float tt = t - pd;
                if (irMode)
                {
                    const float pos = (float) (tt / irSeconds) * (float) (envelope.size() - 1);
                    const int i = (int) pos;
                    if (i >= (int) envelope.size() - 1)
                        return 0.0f;
                    return toDisplay (envelope[(size_t) i] + (pos - (float) i) * (envelope[(size_t) i + 1] - envelope[(size_t) i]));
                }
                if (frozen)
                    return juce::jmin (1.0f, tt / rise) * 0.8f;
                if (nonlin)
                {
                    if (tt >= nlLen)
                        return 0.0f;
                    const float u = tt / nlLen;
                    const float e = type == ReverbStage::reverse ? (0.08f + 0.92f * u * std::sqrt (u)) * juce::jmin (1.0f, (1.0f - u) / 0.06f)
                                                                 : (u < 0.78f ? 1.0f - 0.2f * u : (1.0f - u) / 0.22f * 0.84f);
                    return juce::jmin (1.0f, tt / 0.01f) * e;   // their shape, not a decay: drawn as it is, so the swell / the cut shows
                }
                return juce::jmin (1.0f, tt / rise) * toDisplay (std::pow (10.0f, -3.0f * tt / decay));
            };

            // the tail: one band, mirrored round the centre line - its height = MIX, its colour = TONE (dark amber to
            // pale honey), its edge grainy with less DIFFUSION and wavering with MOD, the halves pushed apart by WIDTH
            juce::Random rng (1234 + type);
            const float grain = 0.08f + 0.35f * (1.0f - diffusion);
            const float level = 0.6f + 0.4f * mix, split = 1.0f + 6.0f * width;
            juce::Path band;
            std::vector<juce::Point<float>> top;
            const float x0 = xOf (pd);
            for (float x = x0; x <= plot.getRight() + 0.01f; x += 2.0f)
            {
                const float wobble = 1.0f + 0.16f * mod * std::sin ((x - x0) * 0.07f) * std::sin ((x - x0) * 0.013f + 1.0f);
                const float e = env ((x - plot.getX()) / pxPerS) * level * wobble * (1.0f - grain + grain * rng.nextFloat());
                top.push_back ({ x, mid - split - juce::jmin (1.0f, e) * (half - split) });
            }
            if (top.size() > 1)
            {
                band.startNewSubPath (x0, mid - split);
                for (auto& p : top) band.lineTo (p);
                band.lineTo (top.back().x, mid - split);
                band.closeSubPath();
                band.startNewSubPath (x0, mid + split);
                for (auto& p : top) band.lineTo (p.x, 2.0f * mid - p.y);
                band.lineTo (top.back().x, mid + split);
                band.closeSubPath();
                const auto b = band.getBounds();
                const auto light = juce::Colour (0xff6a2a06).interpolatedWith (juce::Colour (0xfffff0b0), tone);
                const auto deep = juce::Colour (0xff3a1204).interpolatedWith (juce::Colour (0xffd9600a), tone);
                {
                    juce::Graphics::ScopedSaveState save (pg);
                    pg.reduceClipRegion (b.withBottom (mid).toNearestInt());
                    pg.setGradientFill (juce::ColourGradient (light, 0.0f, b.getY(), deep, 0.0f, mid, false));
                    pg.fillPath (band);
                }
                {
                    juce::Graphics::ScopedSaveState save (pg);
                    pg.reduceClipRegion (b.withTop (mid).toNearestInt());
                    pg.setGradientFill (juce::ColourGradient (light, 0.0f, b.getBottom(), deep, 0.0f, mid, false));
                    pg.fillPath (band);
                }
                // LOW DECAY: the lows as a darker core, ringing longer (or shorter) than the tail
                if (! irMode && ! nonlin && ! frozen)
                {
                    juce::Path core;
                    std::vector<juce::Point<float>> coreTop;
                    for (float x = x0; x <= plot.getRight() + 0.01f; x += 3.0f)
                    {
                        const float t = (x - plot.getX()) / pxPerS - pd;
                        const float e = juce::jmin (1.0f, t / rise) * juce::jlimit (0.0f, 1.0f,
                                            (juce::Decibels::gainToDecibels (std::pow (10.0f, -3.0f * t / (decay * lowDecay)), -100.0f) + 60.0f) / 60.0f);
                        coreTop.push_back ({ x, mid - split - e * level * (half - split) * 0.3f });
                    }
                    core.startNewSubPath (x0, mid - split);
                    for (auto& p : coreTop) core.lineTo (p);
                    core.lineTo (coreTop.back().x, mid - split);
                    core.closeSubPath();
                    core.startNewSubPath (x0, mid + split);
                    for (auto& p : coreTop) core.lineTo (p.x, 2.0f * mid - p.y);
                    core.lineTo (coreTop.back().x, mid + split);
                    core.closeSubPath();
                    pg.setColour (juce::Colour (0xff4a1804).withAlpha (0.5f));
                    pg.fillPath (core);
                    pg.setColour (Ink::ink.withAlpha (0.45f));
                    pg.strokePath (core, juce::PathStrokeType (1.0f));
                }
                Ink::halftone (pg, band, b, Ink::ink.withAlpha (0.42f), 3.6f, [mid, half] (juce::Point<float> p)
                {
                    return 0.25f + 0.5f * std::abs (p.y - mid) / half;   // darker towards the edge, like a rounded mass
                });
                pg.setColour (Ink::ink);
                pg.strokePath (band, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
                tailTop = top;
            }

            // the dry pluck at 0, the pre-delay's gap
            const auto dry = HauntGraph::shape (0, 0, xOf (0.0f), pxPerS, mid, half, -1, 1.0f);
            pg.setColour (Ink::bone);
            pg.fillPath (dry);
            pg.setColour (Ink::ink);
            pg.strokePath (dry, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
            // the early reflections: thin ghosts of the pluck between the pre-delay and the tail (EARLY sets how many and how loud)
            if (! irMode && ! nonlin && ! frozen)
            {
                const int count = 2 + juce::roundToInt (early * 6.0f);
                for (int k = 0; k < count; ++k)
                {
                    const float t = pd + 0.006f + 0.012f * (float) k * (0.6f + size);
                    const float h = half * (0.75f - 0.07f * (float) k) * (0.4f + 0.6f * early);
                    juce::Path spike;
                    spike.addTriangle (xOf (t) - 1.6f, mid, xOf (t) + 1.6f, mid, xOf (t), mid - h);
                    spike.addTriangle (xOf (t) - 1.6f, mid, xOf (t) + 1.6f, mid, xOf (t), mid + h);
                    pg.setColour (Colours::accentBright);
                    pg.fillPath (spike);
                    pg.setColour (Ink::ink);
                    pg.strokePath (spike, juce::PathStrokeType (0.8f));
                }
            }

            if (pd > 0.004f)
            {
                juce::Path gap;
                gap.startNewSubPath (xOf (0.0f) + 2.0f, plot.getY() + 6.0f);
                gap.lineTo (xOf (pd), plot.getY() + 6.0f);
                Ink::dashed (pg, gap, Colours::accentBright.withAlpha (0.8f), 1.2f, 4.0f, 3.0f);
                pg.setFont (label (10.5f));
                pg.setColour (Colours::accentBright.withAlpha (0.85f));
                pg.drawText ("PRE", juce::Rectangle<float> (xOf (pd) + 4.0f, plot.getY(), 30.0f, 12.0f), juce::Justification::centredLeft, false);
            }

            // where the decay ends (-60 dB), or the freeze
            if (frozen)
            {
                const auto c = juce::Point<float> (plot.getRight() - 26.0f, plot.getY() + 12.0f);
                juce::Path inf;
                inf.addEllipse (c.x - 13.0f, c.y - 6.0f, 13.0f, 12.0f);
                inf.addEllipse (c.x, c.y - 6.0f, 13.0f, 12.0f);
                Ink::path (pg, inf, Colours::accentBright, 2.2f);
            }
            else if (! irMode && ! nonlin && pd + decay < total)
            {
                juce::Path end;
                end.startNewSubPath (xOf (pd + decay), plot.getY() + 4.0f);
                end.lineTo (xOf (pd + decay), plot.getBottom());
                Ink::dashed (pg, end, Colours::accentBright.withAlpha (0.75f), 1.2f, 5.0f, 4.0f);
                pg.setFont (label (10.5f));
                pg.setColour (Colours::accentBright.withAlpha (0.85f));
                pg.drawText ("DECAY " + juce::String (decay, 1) + " S", juce::Rectangle<float> (xOf (pd + decay) - 84.0f, plot.getY(), 80.0f, 12.0f),
                             juce::Justification::centredRight, false);
            }

            // SHIMMER: sparks rising off the tail
            if (shimmer > 0.02f && top.size() > 8)
            {
                juce::Random sparks (77);
                const int count = 3 + juce::roundToInt (shimmer * 12.0f);
                for (int k = 0; k < count; ++k)
                {
                    const auto& p = top[(size_t) (sparks.nextInt ((int) top.size() / 2) + (int) top.size() / 8)];
                    const float rad = 2.5f + 3.0f * sparks.nextFloat();
                    const juce::Point<float> c (p.x + sparks.nextFloat() * 10.0f, p.y - 6.0f - sparks.nextFloat() * 18.0f);
                    if (c.y < plot.getY())
                        continue;
                    juce::Path star;
                    star.startNewSubPath (c.x, c.y - rad);
                    star.quadraticTo (c.x, c.y, c.x + rad, c.y);
                    star.quadraticTo (c.x, c.y, c.x, c.y + rad);
                    star.quadraticTo (c.x, c.y, c.x - rad, c.y);
                    star.quadraticTo (c.x, c.y, c.x, c.y - rad);
                    pg.setColour (juce::Colour (0xfffff1bd));
                    pg.fillPath (star);
                    pg.setColour (Ink::ink);
                    pg.strokePath (star, juce::PathStrokeType (0.8f));
                }
            }
        }
    }

    // live: the tail glows with what CRYPT plays now; from a pluck a cursor runs along it, lighting where the room is
    const float level = juce::jmin (1.0f, glow * 6.0f);
    g.drawImage (picture, r);   // the glows go over the picture (its inset is opaque)
    if (level > 0.02f)
        for (size_t i = 12; i < tailTop.size(); i += 40)
            if (plotArea.getCentreY() - tailTop[i].y > plotArea.getHeight() * 0.15f)
                Ink::glow (g, tailTop[i], 8.0f, 0.1f + 0.3f * level);
    if (cursorT < spanS + 0.4f && ! tailTop.empty())
    {
        const float x = plotX + cursorT * pxPerS, fade = juce::jlimit (0.0f, 1.0f, (spanS + 0.4f - cursorT) / 0.4f);
        const float mid = plotArea.getCentreY();
        // the stretch just behind the cursor, lit
        juce::Path glowBand;
        bool started = false;
        for (const auto& p : tailTop)
        {
            if (p.x < x - 40.0f || p.x > x)
                continue;
            if (! started) { glowBand.startNewSubPath (p.x, mid); started = true; }
            glowBand.lineTo (p);
        }
        if (started)
        {
            for (auto it = tailTop.rbegin(); it != tailTop.rend(); ++it)
                if (it->x >= x - 40.0f && it->x <= x)
                    glowBand.lineTo (it->x, 2.0f * mid - it->y);
            glowBand.closeSubPath();
            const auto b = glowBand.getBounds();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xfffff1bd).withAlpha (0.0f), b.getX(), 0.0f,
                                                     juce::Colour (0xfffff1bd).withAlpha (0.55f * fade), b.getRight(), 0.0f, false));
            g.fillPath (glowBand);
        }
        auto nearest = std::min_element (tailTop.begin(), tailTop.end(), [x] (const auto& a, const auto& b) { return std::abs (a.x - x) < std::abs (b.x - x); });
        if (nearest != tailTop.end() && std::abs (nearest->x - x) < 3.0f && mid - nearest->y > 1.0f)
        {
            Ink::glow (g, *nearest, 14.0f, fade);
            Ink::glow (g, { nearest->x, 2.0f * mid - nearest->y }, 14.0f, fade);
        }
        if (x <= plotArea.getRight())
        {
            juce::Path line;
            line.startNewSubPath (x, plotArea.getY());
            line.lineTo (x, plotArea.getBottom());
            g.setColour (Colours::accent.withAlpha (0.3f * fade));
            g.strokePath (line, juce::PathStrokeType (6.0f));
            g.setColour (Colours::accentBright.withAlpha (0.85f * fade));
            g.strokePath (line, juce::PathStrokeType (1.4f));
        }
    }
}

//==============================================================================
ReverbPage::ReverbPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::crypt, ParamIDs::revOn, "CRYPT", "reverb",
                  "CRYPT - reverb: ten rooms and tanks or your own impulse response. FREEZE holds the tail as a pad, DUCK dips it while "
                  "you play, LOW CUT keeps it out of the low end. SPACE shapes the room. Switched off, the tail rings out "
                  "(TRAILS) or fades over RELEASE",
                  "CRYPT reverb on / off. Switching it off lets the tail ring out (TRAILS on) or fade over RELEASE (TRAILS off)"),
      typeSelector (*p.getAPVTS().getParameter (ParamIDs::revType),
                    { "SPRING", "ROOM", "CHAMBER", "PLATE", "HALL", "ABYSS", "BLOOM", "REVERSE", "GATED", "IR" }),
      shimmerInterval (*p.getAPVTS().getParameter (ParamIDs::revShimmerPitch), { "+OCT", "+5TH", "+OCT+5", "+2 OCT", "-OCT" }),
      tail (p)
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    addAndMakeVisible (tail);

    typeSelector.setValueOrder ({ ReverbStage::spring, ReverbStage::room, ReverbStage::chamber, ReverbStage::plate, ReverbStage::hall,
                                  ReverbStage::abyss, ReverbStage::bloom, ReverbStage::reverse, ReverbStage::gated, ReverbStage::impulse });
    typeSelector.setTooltip ("SPRING = an amp's spring tank (drip and boing), ROOM = tight and close, CHAMBER = dense, mid-forward, "
                             "PLATE = smooth and bright, HALL = big, ABYSS = huge, dark, moving, BLOOM = the tail swells up slowly, "
                             "REVERSE = rises and stops, GATED = full, then cut off. IR = your impulse response");
    addAndMakeVisible (typeSelector);
    toggle (freezeToggle, revFreeze, "FREEZE: hold the tail - what is ringing stays as a pad while you play over it (the dry signal and the early "
                                     "reflections still pass). Let go, it goes back to DECAY over RELEASE. Right-click = MIDI learn a pedal");
    toggle (trailsToggle, revTrails, "TRAILS: switching CRYPT off - or bypassing the whole plug-in, or letting go of a footswitch - "
                                     "lets the tail ring out. Off: the tail fades over RELEASE");

    mixKnob     .attach (state, revMix,      "MIX: dry / reverb. 50% = both at full level, 100% = reverb only");
    decayKnob   .attach (state, revDecay,    "DECAY: reverb time (RT60) - how long the tail takes to fall by 60 dB. REVERSE / GATED: their length");
    sizeKnob    .attach (state, revSize,     "SIZE: the room - small and dense to vast and sparse (SPRING: the length of the springs)");
    preDelayKnob.attach (state, revPreDelay, "PRE-DELAY: gap before the reverb starts - keeps the attack clear");
    toneKnob    .attach (state, revTone,     "TONE: dark <-> bright (the highs also die faster when dark)");
    lowCutKnob  .attach (state, revLowCut,   "LOW CUT: removes lows from the reverb only - keeps heavy riffs from turning to mud");
    modKnob     .attach (state, revMod,      "MOD: slow movement in the tail - lush, and no metallic ringing");
    duckKnob    .attach (state, revDuck,     "DUCK: the reverb dips while you play and blooms in the gaps - big space without the mud");
    widthKnob   .attach (state, revWidth,    "WIDTH: the stereo spread of the tail - 0 = mono, 100% = as built, 150% = wider than the room");
    earlyKnob   .attach (state, revEarly,    "EARLY: the first reflections, before the dense tail - 50% = the type's own, 0 = none (a pure tail), "
                                             "100% = up front (the walls close by)");
    diffusionKnob.attach (state, revDiffusion, "DIFFUSION: 50% = the type's own. Less = grainy, you hear single echoes; more = a smooth, dense wash");
    bassKnob    .attach (state, revBass,     "LOW DECAY: how long the lows ring against the mids - x1 = the type's own, less = tighter, more = a boomy, dark tail");
    shimmerKnob .attach (state, revShimmer,  "SHIMMER: the tail goes back in through a pitch shifter (the interval on the right), so it climbs - "
                                             "angelic pads at +1 OCT, an organ at +5TH. FDN types only (not SPRING, REVERSE, GATED, IR)");
    releaseKnob .attach (state, revRelease,  "RELEASE: let go of FREEZE and the pad goes back to DECAY over this time. "
                                             "TRAILS off: how long the tail takes to fade when CRYPT is switched off");
    shimmerInterval.setTooltip ("SHIMMER interval: what every pass through the tail is shifted by");
    for (auto* k : { &mixKnob, &decayKnob, &sizeKnob, &preDelayKnob, &toneKnob, &lowCutKnob, &modKnob, &duckKnob, &widthKnob,
                     &earlyKnob, &diffusionKnob, &bassKnob, &shimmerKnob, &releaseKnob })
        addAndMakeVisible (k);
    addAndMakeVisible (shimmerInterval);

    loadButton.setTooltip ("Load an impulse response (WAV / AIFF / FLAC, up to 12 s). Or drop a file on this page");
    loadButton.onClick = [this] { chooseFile(); };
    clearButton.setTooltip ("Forget the impulse response");
    clearButton.onClick = [this] { processor.clearReverbIR(); message.clear(); };
    addAndMakeVisible (loadButton);
    addAndMakeVisible (clearButton);
}

void ReverbPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &typeSelector, 720 }, { &freezeToggle, 76 }, { &trailsToggle, 76 } });
    auto hero = heroArea();
    irArea = hero.removeFromRight (380).toFloat();
    hero.removeFromRight (10);
    tail.setBounds (hero);
    loadButton .setBounds ((int) irArea.getX() + 16, (int) irArea.getBottom() - 40, 150, 30);
    clearButton.setBounds (loadButton.getRight() + 10, loadButton.getY(), 90, 30);

    // the SPACE box (the IR box in IR mode): EARLY, DIFFUSION, LOW DECAY, SHIMMER + its interval
    shimmerInterval.setBounds ((int) irArea.getRight() - 12 - 250, (int) irArea.getY() + 10, 250, 20);
    {
        const std::vector<Knob*> space { &earlyKnob, &diffusionKnob, &bassKnob, &shimmerKnob };
        const float sw = juce::jmin (90.0f, (irArea.getWidth() - 24.0f) / (float) space.size());
        const float sx = irArea.getX() + (irArea.getWidth() - sw * (float) space.size()) * 0.5f;
        int k = 0;
        for (auto* kn : space)
        {
            const int cx = (int) (sx + sw * ((float) k++ + 0.5f));
            kn->setBounds (cx - 35, (int) irArea.getBottom() - 92, 70, 86);
        }
    }

    setStrip ({ { {}, { { &mixKnob, true }, { &decayKnob, true }, { &toneKnob, true } } },
                { {}, { { &sizeKnob, false }, { &preDelayKnob, false }, { &lowCutKnob, false }, { &modKnob, false },
                        { &duckKnob, false }, { &widthKnob, false }, { &releaseKnob, false } } } });
}


void ReverbPage::paintPage (juce::Graphics& g)
{
    const auto box = irArea;
    drawInset (g, box, 6.0f);
    g.setColour (dragHover ? Colours::accentBright : (irMode ? Colours::accent.withAlpha (0.6f) : Colours::panelBorder));
    g.drawRoundedRectangle (box, 6.0f, dragHover ? 2.0f : 1.0f);

    if (! irMode)
    {
        // SPACE: the controls that shape the room
        auto t = box.reduced (16.0f, 8.0f);
        g.setFont (displayFont (19.0f));
        g.setGradientFill (honeyGradient (t.withHeight (24.0f)));
        g.drawText ("SPACE", t.removeFromTop (24.0f), juce::Justification::centredLeft, false);
        if (dragHover)
        {
            g.setFont (font (13.0f));
            g.setColour (Colours::accentBright);
            g.drawText ("drop to load as IR", box.reduced (16.0f, 8.0f).withTrimmedLeft (90.0f).withHeight (24.0f),
                        juce::Justification::centredLeft, false);
        }
        return;
    }

    // IR box
    auto t = box.reduced (16.0f, 10.0f).withBottom ((float) loadButton.getY() - 6.0f);   // the text stays above the buttons
    g.setFont (displayFont (19.0f));
    g.setGradientFill (honeyGradient (t.withHeight (24.0f)));
    g.drawText ("IMPULSE RESPONSE", t.removeFromTop (24.0f), juce::Justification::centredLeft, false);
    t.removeFromTop (8.0f);

    g.setFont (font (15.0f, true));
    g.setColour (irDescription.isNotEmpty() ? Colours::text : Colours::textDim);
    g.drawFittedText (irDescription.isNotEmpty() ? irDescription : juce::String ("none loaded"), t.removeFromTop (22.0f).toNearestInt(),
                      juce::Justification::topLeft, 1, 0.8f);
    if (t.getHeight() < 14.0f)
        return;   // no room for the hint above the buttons

    g.setFont (font (13.0f));
    if (message.isNotEmpty())
    {
        g.setColour (Colours::ledRed);
        g.drawFittedText (message, t.toNearestInt(), juce::Justification::topLeft, juce::jmax (1, (int) (t.getHeight() / 16.0f)), 1.0f);
    }
    else
    {
        g.setColour (Colours::textFaint);
        juce::String hint = irDescription.isEmpty() ? "Load a WAV / AIFF / FLAC (halls, plates, cathedrals, spring captures...) or drop it here."
                                                    : "Playing through this IR. PRE-DELAY, TONE, LOW CUT, DUCK, WIDTH and MIX still work.";
        g.drawFittedText (hint, t.toNearestInt(), juce::Justification::topLeft, juce::jmax (1, (int) (t.getHeight() / 16.0f)), 1.0f);
    }
}

void ReverbPage::tick()
{
    EffectPage::tick();
    const int type = (int) state.getRawParameterValue (ParamIDs::revType)->load();
    const bool nowIr = type == ReverbStage::impulse;
    const auto desc = processor.getReverbIRDescription();
    if (messageTicks > 0 && --messageTicks == 0)
    {
        message.clear();
        repaint();
    }
    if (nowIr != irMode || desc != irDescription || type != shownType)
    {
        irMode = nowIr;
        irDescription = desc;
        shownType = type;
        repaint();
    }

    // what each type listens to: the rest is dimmed
    const bool fdn = ReverbStage::isFdnType (type), springType = type == ReverbStage::spring;
    const bool nonlin = type == ReverbStage::reverse || type == ReverbStage::gated;
    const float dim = 0.35f, live = on ? 1.0f : 0.6f;
    decayKnob.setAlpha (nowIr ? dim : live);
    sizeKnob.setAlpha (nowIr || nonlin ? dim : live);
    modKnob.setAlpha (fdn ? live : dim);
    freezeToggle.setAlpha (fdn || springType ? (on ? 1.0f : 0.6f) : dim);
    for (auto* k : { &mixKnob, &preDelayKnob, &toneKnob, &lowCutKnob, &duckKnob, &widthKnob, &releaseKnob })
        k->setAlpha (live);
    earlyKnob.setAlpha (fdn ? live : dim);
    diffusionKnob.setAlpha (fdn || nonlin ? live : dim);
    bassKnob.setAlpha (fdn ? live : dim);
    shimmerKnob.setAlpha (fdn ? live : dim);
    shimmerInterval.setAlpha (fdn && state.getRawParameterValue (ParamIDs::revShimmer)->load() > 0.5f ? live : dim);
    for (auto* c : std::initializer_list<juce::Component*> { &earlyKnob, &diffusionKnob, &bassKnob, &shimmerKnob, &shimmerInterval })
        c->setVisible (! nowIr);
    loadButton.setVisible (nowIr);
    clearButton.setVisible (nowIr);
    clearButton.setEnabled (irDescription.isNotEmpty());

    if (isVisible())   // the page shown (isShowing would also need a window on screen)
        tail.tick (processor.getMeters().reverbLevel.exchange (0.0f), on);
}

bool ReverbPage::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg"))
            return true;
    return false;
}

void ReverbPage::filesDropped (const juce::StringArray& files, int, int)
{
    dragHover = false;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg"))
        {
            load (juce::File (f));
            break;
        }
    repaint();
}

void ReverbPage::load (const juce::File& file)
{
    message = processor.loadReverbIR (file);
    messageTicks = message.isNotEmpty() ? 150 : 0;
    if (message.isEmpty())
        if (auto* type = state.getParameter (ParamIDs::revType))
        {
            // loading an IR means you want to hear it
            type->beginChangeGesture();
            type->setValueNotifyingHost (type->convertTo0to1 ((float) ReverbStage::impulse));
            type->endChangeGesture();
        }
    repaint();
}

void ReverbPage::chooseFile()
{
    const auto current = processor.getReverbIRFile();
    chooser = std::make_unique<juce::FileChooser> ("Load an impulse response",
                                                   current.existsAsFile() ? current.getParentDirectory()
                                                                          : juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg");
    juce::Component::SafePointer<ReverbPage> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe != nullptr && fc.getResult().existsAsFile())
                                  safe->load (fc.getResult());
                          });
}
