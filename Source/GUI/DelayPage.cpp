#include "Pages.h"
#include "PageHelpers.h"
#include "GraphGeometry.h"

using namespace Theme;
using namespace PageHelpers;

//==============================================================================
EchoView::EchoView (SwarmnessAudioProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (false, false);
    setTooltip ("The repeats on a time line: each one is your note again, shaped by the mode (TAPE and ANALOG soften it, "
                "REVERSE swells it), left above / right below for PING-PONG and DUAL, under the dashed FEEDBACK line; they glow with what HAUNT plays");
}

juce::String EchoView::settingsKey() const
{
    auto& s = processor.getAPVTS();
    juce::String k;
    for (auto* id : { ParamIDs::dlMode, ParamIDs::dlStereo, ParamIDs::dlHold, ParamIDs::dlFeedback, ParamIDs::dlOn })
        k << juce::String (s.getRawParameterValue (id)->load(), 3) << "|";
    return k + juce::String (processor.getMeters().delayMs.load(), 1);
}

void EchoView::tick (float wetLevel, bool on)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    clock.feed (on ? processor.getUiInputPeak() : 0.0f, now);   // the block off: no repeats, no cursor
    const float before = glow, beforeT = cursorT;
    glow = juce::jmax (wetLevel, glow * 0.9f);
    cursorT = clock.secondsSince (now);
    const auto key = settingsKey();
    const bool settingsMoved = key != tickKey;
    tickKey = key;
    if (settingsMoved || std::abs (glow - before) > 0.004f || (cursorT < spanS + 0.4f) || (beforeT < spanS + 0.4f))
    {
        ++repaints;
        repaint();
    }
}

void EchoView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    auto& s = processor.getAPVTS();
    auto v = [&s] (const char* id) { return s.getRawParameterValue (id)->load(); };
    HauntGraph::Settings set;
    set.mode = (int) v (ParamIDs::dlMode);
    set.stereo = (int) v (ParamIDs::dlStereo);
    set.hold = v (ParamIDs::dlHold) > 0.5f;
    set.feedback = juce::jmin (1.0f, v (ParamIDs::dlFeedback) * 0.01f);
    set.timeS = juce::jmax (0.01f, processor.getMeters().delayMs.load() * 0.001f);
    const float total = HauntGraph::span (set.timeS);
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();

    const juce::String key = juce::String (getWidth()) + "x" + juce::String (getHeight()) + "@" + juce::String (scale, 2) + "|"
                             + juce::String (set.mode) + juce::String (set.stereo) + (set.hold ? "h" : "") + "|"
                             + juce::String (set.feedback, 3) + "|" + juce::String (set.timeS, 4);
    if (key != pictureKey || picture.isNull())
    {
        pictureKey = key;
        picture = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (r.getWidth() * scale)),
                               juce::jmax (1, juce::roundToInt (r.getHeight() * scale)), true);
        juce::Graphics pg (picture);
        pg.addTransform (juce::AffineTransform::scale (scale));
        Ink::graphInset (pg, r);

        const auto plot = r.reduced (14.0f, 14.0f).withTrimmedBottom (20.0f);
        const float mid = plot.getCentreY(), amp = plot.getHeight() * 0.5f - 3.0f;
        pxPerS = plot.getWidth() / total;
        plotX = plot.getX();
        plotArea = plot;
        spanS = total;
        auto xOf = [&] (float t) { return plot.getX() + t * pxPerS; };

        // the beats: faint dotted lines and small triangles on the floor (the first in honey); the seconds
        for (int k = 0; k <= 64; ++k)
        {
            const float t = set.timeS * (float) k;
            if (t > total)
                break;
            const float x = xOf (t);
            juce::Path line;
            line.startNewSubPath (x, plot.getY());
            line.lineTo (x, plot.getBottom() + 2.0f);
            Ink::dashed (pg, line, Ink::bone.withAlpha (0.10f), 0.8f, 1.5f, 4.0f);
            juce::Path tri;
            tri.addTriangle (x, plot.getBottom() + 4.0f, x - 4.0f, plot.getBottom() + 10.0f, x + 4.0f, plot.getBottom() + 10.0f);
            pg.setColour (k == 0 ? Colours::accentBright : juce::Colour (0xff6b4a2a));
            pg.fillPath (tri);
            pg.setColour (Ink::ink);
            pg.strokePath (tri, juce::PathStrokeType (1.0f));
        }
        pg.setFont (small (11.0f));
        pg.setColour (juce::Colour (0xff8a7458));
        const float stepS = total > 4.0f ? 1.0f : (total > 1.6f ? 0.5f : 0.25f);
        for (float t = 0.0f; t <= total + 1.0e-3f; t += stepS)
            pg.drawText (juce::String (t, stepS < 0.5f ? 2 : 1) + " s", juce::Rectangle<float> (xOf (t) + 6.0f, plot.getBottom() + 4.0f, 44.0f, 13.0f),
                         juce::Justification::centredLeft, false);

        // the centre line; L and R when the sides differ
        pg.setColour (Ink::bone.withAlpha (0.22f));
        pg.fillRect (juce::Rectangle<float> (plot.getX() - 6.0f, mid - 0.75f, plot.getWidth() + 6.0f, 1.5f));
        if (set.stereo != HauntBlock::mono)
        {
            pg.setFont (label (12.0f));
            pg.setColour (juce::Colour (0xffbfa883));
            pg.drawText ("L", juce::Rectangle<float> (r.getRight() - 16.0f, plot.getY() - 2.0f, 12.0f, 14.0f), juce::Justification::centred, false);
            pg.drawText ("R", juce::Rectangle<float> (r.getRight() - 16.0f, plot.getBottom() - 12.0f, 12.0f, 14.0f), juce::Justification::centred, false);
        }

        // the feedback line on each side, dashed, with orange halftone under it
        for (float sign : { -1.0f, 1.0f })
        {
            juce::Path curve, area;
            area.startNewSubPath (xOf (0.0f), mid);
            for (int i = 0; i <= 60; ++i)
            {
                const float t = total * (float) i / 60.0f;
                const float y = mid + sign * (amp - 2.0f) * HauntGraph::height (0.95f * std::pow (set.hold ? 1.0f : set.feedback, t / set.timeS));
                if (i == 0) curve.startNewSubPath (xOf (t), y); else curve.lineTo (xOf (t), y);
                area.lineTo (xOf (t), y);
            }
            area.lineTo (xOf (total), mid);
            area.closeSubPath();
            Ink::halftone (pg, area, area.getBounds(), Colours::accent.withAlpha (0.22f), 4.5f, [] (juce::Point<float>) { return 1.0f; });
            Ink::dashed (pg, curve, Colours::accentBright.withAlpha (0.75f), 1.2f, 5.0f, 4.0f);
        }
        if (set.hold)
        {
            // infinity: two loops in honey at the right end
            const auto c = juce::Point<float> (plot.getRight() - 26.0f, plot.getY() + 12.0f);
            juce::Path inf;
            inf.addEllipse (c.x - 13.0f, c.y - 6.0f, 13.0f, 12.0f);
            inf.addEllipse (c.x, c.y - 6.0f, 13.0f, 12.0f);
            Ink::path (pg, inf, Colours::accentBright, 2.2f);
        }

        // the repeats: the pluck again, shaped by the mode, on its side, numbered
        const auto reps = HauntGraph::repeats (set);
        lit.clear();
        juce::Path trail;
        trail.startNewSubPath (xOf (0.0f) + 8.0f, mid);
        for (const auto& rep : reps)
        {
            const float side = rep.lane == 1 ? 1.0f : rep.lane == 0 ? -1.0f : (rep.n % 2 == 0 ? 1.0f : -1.0f);
            const juce::Point<float> peak (xOf (rep.t) + 10.0f, mid + side * 0.45f * amp * HauntGraph::height (rep.gain));
            const auto last = trail.getCurrentPosition();
            trail.cubicTo ((last.x + peak.x) * 0.5f, last.y, (last.x + peak.x) * 0.5f, peak.y, peak.x, peak.y);
        }
        pg.setColour (Ink::bone.withAlpha (0.06f));
        pg.strokePath (trail, juce::PathStrokeType (16.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const auto dry = HauntGraph::shape (set.mode, 0, xOf (0.0f), pxPerS, mid, amp, -1, 1.0f, plot.getX(), plot.getRight());
        pg.setColour (Ink::bone);
        pg.fillPath (dry);
        pg.setColour (Ink::ink);
        pg.strokePath (dry, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved));

        pg.setFont (small (11.0f));
        for (const auto& rep : reps)
        {
            const auto shape = HauntGraph::shape (set.mode, rep.n, xOf (rep.t), pxPerS, mid, amp, rep.lane, rep.gain, plot.getX(), plot.getRight());
            const auto b = shape.getBounds();
            if (b.isEmpty())
                continue;
            if (set.mode == HauntBlock::analog)
            {
                juce::ColourGradient dark (juce::Colour (0xffe2962a), 0.0f, plot.getY(), juce::Colour (0xff7a2c05), 0.0f, mid, false);
                if (rep.lane == 1)
                    dark = juce::ColourGradient (juce::Colour (0xffe2962a), 0.0f, plot.getBottom(), juce::Colour (0xff7a2c05), 0.0f, mid, false);
                pg.setGradientFill (dark);
            }
            else
                pg.setGradientFill (Ink::honey (rep.lane == 1 ? b.withY (mid) : b, rep.lane != 1));
            pg.fillPath (shape);
            Ink::halftone (pg, shape, b, Ink::ink.withAlpha (0.45f), 3.5f, [] (juce::Point<float>) { return 0.55f; });
            pg.setColour (Ink::ink);
            pg.strokePath (shape, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved));
            const bool below = rep.lane == 1;
            pg.setColour (juce::Colour (0xffbfa883));
            pg.drawText (juce::String (rep.n), juce::Rectangle<float> (xOf (rep.t) + 2.0f, below ? mid - 14.0f : mid + 2.0f, 16.0f, 12.0f),
                         juce::Justification::centredLeft, false);
            lit.push_back ({ rep.t, shape, { set.mode == HauntBlock::reverse ? b.getRight() - 2.0f : b.getX() + 4.0f, below ? b.getBottom() - 4.0f : b.getY() + 4.0f } });
        }
    }

    // live: every repeat glows with what HAUNT plays now; from a pluck a cursor runs along the time line and each
    // repeat flashes as it passes
    const float level = juce::jmin (1.0f, glow * 6.0f);
    g.drawImage (picture, r);   // the glows go over the picture (its inset is opaque)
    if (level > 0.02f)
        for (const auto& l : lit)
            Ink::glow (g, l.peak, 9.0f, 0.2f + 0.5f * level);
    if (cursorT < spanS + 0.4f)
    {
        for (const auto& l : lit)
        {
            const float since = cursorT - l.t;
            if (since < 0.0f || since > 0.35f)
                continue;
            const float flash = 1.0f - since / 0.35f;
            Ink::glow (g, l.peak, 16.0f, flash);
            g.setColour (juce::Colour (0xfffff1bd).withAlpha (0.45f * flash));
            g.fillPath (l.shape);
            g.setColour (Colours::accentBright.withAlpha (flash));
            g.strokePath (l.shape, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved));
        }
        const float x = plotX + cursorT * pxPerS, fade = juce::jlimit (0.0f, 1.0f, (spanS + 0.4f - cursorT) / 0.4f);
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
DelayPage::DelayPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::haunt, ParamIDs::dlOn, "HAUNT", "delay",
                  "HAUNT - a delay: DIGITAL, TAPE, ANALOG or REVERSE repeats, MONO, PING-PONG or DUAL. HOLD repeats forever, "
                  "TAP sets the time. The picture: the repeats as they fall away",
                  "HAUNT delay on / off. Switching it off lets the repeats ring out (TRAILS on) or fade over RELEASE (TRAILS off)"),
      modeSelector (*p.getAPVTS().getParameter (ParamIDs::dlMode), { "DIGITAL", "TAPE", "ANALOG", "REVERSE" }),
      stereoSelector (*p.getAPVTS().getParameter (ParamIDs::dlStereo), { "MONO", "PING-PONG", "DUAL" }),
      echoes (p)
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    addAndMakeVisible (echoes);

    modeSelector.setValueOrder ({ HauntBlock::digital, HauntBlock::tape, HauntBlock::analog, HauntBlock::reverse });   // (3 was LO-FI)
    modeSelector.setTooltip ("DIGITAL = clean repeats. TAPE = wow and flutter, saturation, every repeat darker; a new TIME bends the pitch. "
                             "ANALOG = bucket-brigade: the longer, the darker, a soft wobble. "
                             "REVERSE = every slice of TIME comes back backwards");
    addAndMakeVisible (modeSelector);
    stereoSelector.setTooltip ("MONO = one line. PING-PONG = the repeats bounce left / right. DUAL = the right side repeats at 3/4 of the time "
                               "(a dotted rhythm against the beat)");
    addAndMakeVisible (stereoSelector);
    toggle (holdToggle, dlHold, "HOLD: the repeats loop forever and stop taking input - play over them; let go, they fall back to "
                                "FEEDBACK over RELEASE. Right-click = MIDI learn a pedal; the VENOM / STING menus can switch it too");
    toggle (trailsToggle, dlTrails, "TRAILS: switching HAUNT off - or bypassing the whole plug-in, or letting go of a footswitch - "
                                    "lets the repeats ring out (past 100% FEEDBACK they keep going until you turn it down). "
                                    "Off: they fade over RELEASE");
    toggle (syncToggle, dlSync, "SYNC: TIME as a note value of the host tempo (dotted and triplet values too)");
    tapButton.setTooltip ("TAP: click the beat (two or more taps) - TIME follows, SYNC goes off");
    tapButton.onClick = [this] { tap(); };
    addAndMakeVisible (tapButton);

    timeKnob    .attach (state, dlTime,     "TIME between the repeats (ms). Or TAP it, or SYNC it to the tempo");
    divKnob     .attach (state, dlDiv,      "TIME as a note value of the host tempo: 1/4, 1/8, dotted (D), triplets (T)");
    feedbackKnob.attach (state, dlFeedback, "FEEDBACK: how many repeats. Past 100% they grow into self-oscillation (the saturation keeps it in check)");
    mixKnob     .attach (state, dlMix,      "MIX: dry / repeats. 50% = both at full level, 100% = repeats only");
    lowCutKnob  .attach (state, dlLowCut,   "LOW CUT in the feedback: every repeat thinner - keeps a heavy rhythm tight (all the way down = off)");
    highCutKnob .attach (state, dlHighCut,  "HIGH CUT in the feedback: every repeat darker - the repeats sit behind the playing (all the way up = off: "
                                            "DIGITAL repeats are then exact copies)");
    modKnob     .attach (state, dlMod,      "MOD: the repeats wobble - chorus-like, or tape wow and flutter in TAPE");
    rateKnob    .attach (state, dlModRate,  "RATE of the MOD wobble");
    driveKnob   .attach (state, dlDrive,    "DRIVE: saturation in the feedback - the repeats get thicker and compress (TAPE / ANALOG have some already)");
    diffuseKnob .attach (state, dlDiffuse,  "DIFFUSE: smears every repeat - from clear echoes to a cloud between delay and reverb");
    duckKnob    .attach (state, dlDuck,     "DUCK: the repeats dip while you play and come up in the gaps - a big delay without the mud");
    releaseKnob .attach (state, dlRelease,  "RELEASE: let go of HOLD and the loop goes back to FEEDBACK over this time. "
                                            "TRAILS off: how long the repeats take to fade when HAUNT is switched off");
    for (auto* k : { &timeKnob, &feedbackKnob, &mixKnob, &lowCutKnob, &highCutKnob, &modKnob, &rateKnob, &driveKnob, &diffuseKnob, &duckKnob,
                     &releaseKnob })
        addAndMakeVisible (k);
    addChildComponent (divKnob);
}

void DelayPage::setParam (const char* id, float value)
{
    if (auto* prm = state.getParameter (id))
    {
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 (value));
        prm->endChangeGesture();
    }
}

void DelayPage::tap()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (! tapTimes.empty() && now - tapTimes.back() > 2500.0)
        tapTimes.clear();   // a new run of taps
    tapTimes.push_back (now);
    if (tapTimes.size() > 5)
        tapTimes.erase (tapTimes.begin());
    if (tapTimes.size() < 2)
        return;
    const double ms = (tapTimes.back() - tapTimes.front()) / (double) (tapTimes.size() - 1);
    setParam (ParamIDs::dlSync, 0.0f);
    setParam (ParamIDs::dlTime, (float) juce::jlimit (10.0, 2000.0, ms));
}

void DelayPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &modeSelector, 420 }, { &stereoSelector, 260 }, { &holdToggle, 76 }, { &trailsToggle, 76 } });
    auto hero = heroArea();
    timeBox = hero.removeFromRight (300).toFloat();
    hero.removeFromRight (10);
    echoes.setBounds (hero);
    const auto box = timeBox.toNearestInt().reduced (14, 10);
    syncToggle.setBounds (box.getX(), box.getBottom() - 28, 110, 28);
    tapButton.setBounds (box.getRight() - 110, box.getBottom() - 28, 110, 28);
    setStrip ({ { {}, { { &timeKnob, true }, { &feedbackKnob, true }, { &mixKnob, true } } },
                { {}, { { &lowCutKnob, false }, { &highCutKnob, false }, { &modKnob, false }, { &rateKnob, false },
                        { &driveKnob, false }, { &diffuseKnob, false }, { &duckKnob, false }, { &releaseKnob, false } } } });
    divKnob.setBounds (timeKnob.getBounds());
}

void DelayPage::paintPage (juce::Graphics& g)
{
    PageLayout::drawHeroFrame (g, timeBox);

    // the readout: the time as it runs, and the note value when synced
    const float ms = shownMs < 0.0f ? 0.0f : shownMs;
    auto t = timeBox.reduced (16.0f, 10.0f);
    g.setFont (font (11.5f, true));
    g.setColour (Colours::textFaint);
    g.drawText ("TIME", t.removeFromTop (14.0f), juce::Justification::centredLeft, false);
    g.setFont (displayFont (34.0f));
    g.setGradientFill (honeyGradient (t.withHeight (44.0f)));
    const auto big = ms >= 1000.0f ? juce::String (ms / 1000.0f, 2) + " s" : juce::String (juce::roundToInt (ms)) + " ms";
    g.drawText (headingText (big), t.removeFromTop (44.0f), juce::Justification::centredLeft, false);
    g.setFont (font (14.0f, true));
    g.setColour (Colours::textDim);
    if (shownSync)
    {
        const int div = juce::jlimit (0, ParamChoices::divisions.size() - 1, (int) state.getRawParameterValue (ParamIDs::dlDiv)->load());
        g.drawText (ParamChoices::divisions[div] + " of the host tempo", t.removeFromTop (20.0f), juce::Justification::centredLeft, false);
    }
    else
    {
        g.drawText (juce::String (60000.0f / juce::jmax (1.0f, ms), 1) + " BPM in quarters", t.removeFromTop (20.0f), juce::Justification::centredLeft, false);
    }
}

void DelayPage::tick()
{
    EffectPage::tick();
    const bool sync = state.getRawParameterValue (ParamIDs::dlSync)->load() > 0.5f;
    const float ms = sync ? processor.getMeters().delayMs.load() : state.getRawParameterValue (ParamIDs::dlTime)->load();
    if (sync != shownSync || std::abs (ms - shownMs) > 0.05f)
    {
        shownSync = sync;
        shownMs = ms;
        timeKnob.setVisible (! sync);
        divKnob.setVisible (sync);
        repaint (timeBox.toNearestInt());
    }
    const int mode = (int) state.getRawParameterValue (ParamIDs::dlMode)->load();
    const float live = on ? 1.0f : 0.6f;
    for (auto* k : { &timeKnob, &divKnob, &feedbackKnob, &mixKnob, &lowCutKnob, &highCutKnob, &driveKnob, &diffuseKnob, &duckKnob, &releaseKnob })
        k->setAlpha (live);
    modKnob.setAlpha (mode == HauntBlock::reverse ? 0.35f : live);
    rateKnob.setAlpha (mode == HauntBlock::reverse || state.getRawParameterValue (ParamIDs::dlMod)->load() < 0.5f ? 0.35f : live);

    if (isVisible())   // the page shown (isShowing would also need a window on screen)
        echoes.tick (processor.getMeters().delayLevel.exchange (0.0f), on);
}
