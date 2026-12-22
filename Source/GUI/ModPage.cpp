#include "Pages.h"
#include "PageHelpers.h"

using namespace Theme;
using namespace PageHelpers;

//==============================================================================
namespace
{
    struct ModeText { const char* deep; const char* manual; const char* blurb; };
    const ModeText& modeText (int mode)
    {
        static const ModeText texts[ModEngine::numModes] {
            { "DEEP",    "DELAY",  "chorus  -  DEEP = eight voices with feedback" },
            { "THRU-0",  "MANUAL", "flanger  -  MANUAL = where the sweep starts, FEEDBACK below 0 for the hollow one" },
            { "8 STAGE", "MANUAL", "phaser  -  MANUAL = the centre of the sweep, FEEDBACK for the whistle" },
            { "DEEP",    "MANUAL", "vibe  -  a lamp and four photocells: the lopsided, throbbing sweep" },
            { "TAPE",    "DELAY",  "vibrato  -  MIX 100 for the pure pitch wobble; TAPE adds a slow wow" },
            { "FAST",    "HORN",   "rotary speaker  -  FAST spins the horn and the drum up, WIDTH = the mics apart" },
        };
        return texts[juce::jlimit (0, ModEngine::numModes - 1, mode)];
    }
}

LfoView::LfoView (SwarmnessAudioProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (false, false);
    setTooltip ("The LFO: two cycles of its WAVE, the left side bright and the right WIDTH behind; the dot runs at RATE (ROTARY: the horn seen from above)");
}

void LfoView::tick (bool active)
{
    on = active;
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float dt = lastTime > 0.0 ? (float) juce::jlimit (0.0, 0.2, now - lastTime) : 0.0f;
    lastTime = now;
    const float p = processor.getMeters().swarmPhase.load();
    // the dot runs across the two cycles drawn
    float whole = std::floor (phase);
    if (p < phase - whole - 0.5f)
        whole += 1.0f;
    phase = std::fmod (whole + p, 2.0f);
    hornAngle = std::fmod (hornAngle + dt * processor.getMeters().swarmRotor.load(), 1.0f);
    repaint();
}

void LfoView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    drawInset (g, r, 6.0f);

    auto& s = processor.getAPVTS();
    auto v = [&s] (const char* id) { return s.getRawParameterValue (id)->load(); };
    const int mode = (int) v (ParamIDs::swarmMode), wave = (int) v (ParamIDs::swarmWave);
    const float width = v (ParamIDs::swarmWidth) * 0.01f;
    const bool sync = v (ParamIDs::swarmSync) > 0.5f;
    const float alpha = on ? 1.0f : 0.45f;
    auto plot = r.reduced (14.0f, 12.0f).withTrimmedBottom (20.0f);

    g.setFont (font (12.0f, true));
    g.setColour (Colours::textDim.withAlpha (alpha));
    const auto footer = r.reduced (14.0f, 6.0f).removeFromBottom (16.0f);

    if (mode == ModEngine::rotary)
    {
        // seen from above: the drum, the horn turning, the two mics
        const auto c = plot.getCentre();
        const float rad = plot.getHeight() * 0.46f;
        g.setColour (Colours::panelBorder.withAlpha (alpha));
        g.drawEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c), 1.5f);
        const float a = juce::MathConstants<float>::twoPi * hornAngle;
        for (int k = 0; k < 2; ++k)
        {
            const float ang = a + (float) k * juce::MathConstants<float>::pi;
            const juce::Point<float> tip (c.x + std::sin (ang) * rad * 0.9f, c.y - std::cos (ang) * rad * 0.9f);
            g.setColour ((k == 0 ? Colours::accent : Colours::textFaint).withAlpha (alpha));
            g.drawLine ({ c, tip }, k == 0 ? 4.0f : 2.0f);
            if (k == 0)
                g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (tip));
        }
        for (int side = 0; side < 2; ++side)
        {
            const float ang = (side == 0 ? -1.0f : 1.0f) * width * juce::MathConstants<float>::halfPi;
            const juce::Point<float> mic (c.x + std::sin (ang) * (rad + 14.0f), c.y + std::cos (ang) * (rad + 14.0f));
            g.setColour (Colours::text.withAlpha (0.7f * alpha));
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (mic));
            g.drawText (side == 0 ? "L" : "R", juce::Rectangle<float> (16.0f, 14.0f).withCentre (mic.translated (side == 0 ? -14.0f : 14.0f, 0.0f)),
                        juce::Justification::centred, false);
        }
        g.setColour (Colours::textDim.withAlpha (alpha));
        const float hz = processor.getMeters().swarmRotor.load();
        g.drawText ((v (ParamIDs::swarmDeep) > 0.5f ? "FAST  " : "SLOW  ") + juce::String (hz * 60.0f, 0) + " rpm", footer, juce::Justification::centredLeft, false);
        return;
    }

    // two cycles of the wave: the left side bright, the right WIDTH x half a cycle behind
    auto valueAt = [wave] (float ph, int side)
    {
        if (wave != modwave::random)
            return modwave::shape (wave, ph - std::floor (ph));
        // a fixed, smooth stand-in for RANDOM
        const float x = ph * 2.0f + (float) side * 0.37f;
        return 0.6f * std::sin (x * 2.3f) * std::cos (x * 0.7f + 1.0f) + 0.35f * std::sin (x * 5.1f + 2.0f);
    };
    g.setColour (Colours::text.withAlpha (0.08f));
    g.drawHorizontalLine ((int) plot.getCentreY(), plot.getX(), plot.getRight());
    g.drawVerticalLine ((int) plot.getCentreX(), plot.getY(), plot.getBottom());
    for (int side = 1; side >= 0; --side)
    {
        juce::Path path;
        const int n = 240;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float) i / (float) n * 2.0f;
            const float y = valueAt (t - (side == 1 ? 0.5f * width : 0.0f), side);
            const juce::Point<float> pt (plot.getX() + plot.getWidth() * t * 0.5f, plot.getCentreY() - y * plot.getHeight() * 0.45f);
            if (i == 0) path.startNewSubPath (pt); else path.lineTo (pt);
        }
        if (side == 0)
        {
            Ink::path (g, path, Colours::accentBright.withMultipliedAlpha (alpha), 2.2f);
        }
        else
        {
            g.setColour (Colours::textDim.withAlpha (0.45f * alpha));
            g.strokePath (path, juce::PathStrokeType (1.4f));
        }
    }
    if (on)
    {
        const float x = plot.getX() + plot.getWidth() * phase * 0.5f;
        const float y = plot.getCentreY() - valueAt (phase, 0) * plot.getHeight() * 0.45f;
        g.setColour (Colours::accentBright.withAlpha (0.25f));
        g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre ({ x, y }));
        g.setColour (Colours::accentBright);
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ x, y }));
    }

    g.setColour (Colours::textDim.withAlpha (alpha));
    g.setFont (font (12.0f, true));
    juce::String rate;
    if (sync)
        rate = ParamChoices::swarmDivisions[juce::jlimit (0, ParamChoices::swarmDivisions.size() - 1, (int) v (ParamIDs::swarmDiv))] + " of the host tempo";
    else
        rate = juce::String (v (ParamIDs::swarmRate), 2) + " Hz";
    g.drawText (rate, footer, juce::Justification::centredLeft, false);
    g.setColour (Colours::textFaint.withAlpha (alpha));
    g.drawText ("L  -  R", footer, juce::Justification::centredRight, false);
}

ModPage::ModPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::swarm, ParamIDs::swarmOn, "SWARM", "modulation",
                  "SWARM - modulation: CHORUS, FLANGER, PHASER, VIBE, VIBRATO or a ROTARY speaker, one at a time. The picture is the LFO "
                  "(both sides: WIDTH sets how far apart), with its WAVE and SYNC beside it",
                  "SWARM modulation on / off"),
      modeSelector (*p.getAPVTS().getParameter (ParamIDs::swarmMode), { "CHORUS", "FLANGER", "PHASER", "VIBE", "VIBRATO", "ROTARY" }),
      waveSelector (*p.getAPVTS().getParameter (ParamIDs::swarmWave), { "SINE", "TRI", "SQR", "UP", "DOWN", "RND" }),
      lfo (p)
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    addAndMakeVisible (lfo);

    modeSelector.setTooltip ("CHORUS = the swarm of detuned voices. FLANGER = a swept comb with feedback, the jet. PHASER = all-pass stages, "
                             "the swirl. VIBE = a lamp and photocells: the lopsided, throbbing sweep. VIBRATO = the pitch wobble alone (MIX 100). "
                             "ROTARY = a spinning horn and drum, SLOW / FAST");
    addAndMakeVisible (modeSelector);
    waveSelector.setTooltip ("WAVE of the LFO: sine, triangle, square (rounded), ramp up, ramp down, random (a new level every cycle, glided to)");
    addAndMakeVisible (waveSelector);
    toggle (deepToggle, swarmDeep, "CHORUS: eight voices with feedback. FLANGER: through-zero - the sweep passes the dry for a full cancellation. "
                                   "PHASER: eight stages instead of four. VIBE: a wider sweep. VIBRATO: tape - a slow random wow and a darker wet. "
                                   "ROTARY: FAST - the rotors spin up (and slow down) with their weight");
    toggle (syncToggle, swarmSync, "SYNC: RATE as a note value of the host tempo, from four bars to 1/16 (dotted and triplets too); "
                                   "with the transport running the LFO follows the bar");

    rateKnob    .attach (state, swarmRate,     "RATE of the LFO (Hz)");
    divKnob     .attach (state, swarmDiv,      "RATE as a note value of the host tempo: 4 bars .. 1/16, dotted (D), triplets (T)");
    depthKnob   .attach (state, swarmDepth,    "DEPTH: how far the LFO sweeps (ROTARY: how strong the Doppler and the swing)");
    manualKnob  .attach (state, swarmManual,   "MANUAL: where the sweep sits - CHORUS / VIBRATO: the delay, FLANGER: the shortest delay, "
                                               "PHASER / VIBE: the centre frequency, ROTARY: horn against drum");
    feedbackKnob.attach (state, swarmFeedback, "FEEDBACK: the wet back into itself - FLANGER and PHASER ring and whistle with it, below 0 the "
                                               "flanger goes hollow (not used by VIBRATO, ROTARY and the through-zero flanger)");
    widthKnob   .attach (state, swarmWidth,    "WIDTH: how far apart the two sides move - 0 = mono, 100 = opposite (the chorus' voices spread, "
                                               "the rotary's mics apart)");
    mixKnob     .attach (state, swarmMix,      "MIX: 50% = dry and wet both at full level (the deepest flanger / phaser notches), 100% = wet only");
    ringKnob    .attach (state, swarmRing,     "RING: the wet through a ring modulator - a slow tremble at the bottom, metallic bells and clangs "
                                               "up top (40 Hz .. 1.3 kHz); the dry stays clean");
    for (auto* k : { &rateKnob, &depthKnob, &manualKnob, &feedbackKnob, &widthKnob, &mixKnob, &ringKnob })
        addAndMakeVisible (k);
    addChildComponent (divKnob);
}

void ModPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &modeSelector, 470 }, { &deepToggle, 84 } });
    auto hero = heroArea();
    lfoBox = hero.removeFromRight (360).toFloat();
    hero.removeFromRight (10);
    lfo.setBounds (hero);
    const auto box = lfoBox.toNearestInt().reduced (14, 10);
    waveSelector.setBounds (box.getX(), box.getY() + 18, box.getWidth(), 24);
    syncToggle.setBounds (box.getRight() - 90, box.getBottom() - 26, 90, 24);
    setStrip ({ { {}, { { &rateKnob, true }, { &depthKnob, true }, { &mixKnob, true } } },
                { {}, { { &manualKnob, false }, { &feedbackKnob, false }, { &widthKnob, false }, { &ringKnob, false } } } });
    divKnob.setBounds (rateKnob.getBounds());
}

void ModPage::paintPage (juce::Graphics& g)
{
    PageLayout::drawHeroFrame (g, lfoBox);
    const auto box = lfoBox.reduced (14.0f, 10.0f);
    g.setFont (font (11.5f, true));
    g.setColour (Colours::textFaint);
    g.drawText ("WAVE", box.withHeight (14.0f), juce::Justification::centredLeft, false);

    g.setFont (font (13.0f, true));
    g.setColour (Colours::textDim);
    const auto blurb = juce::Rectangle<float> (box.getX(), box.getY() + 50.0f, box.getWidth(), box.getHeight() - 50.0f - 30.0f);
    g.drawFittedText (juce::String (modeText (shownMode).blurb).fromFirstOccurrenceOf ("  -  ", false, false), blurb.toNearestInt(),
                      juce::Justification::topLeft, 3, 0.9f);
}

void ModPage::tick()
{
    EffectPage::tick();
    const int mode = (int) state.getRawParameterValue (ParamIDs::swarmMode)->load();
    const bool sync = state.getRawParameterValue (ParamIDs::swarmSync)->load() > 0.5f;
    const bool rotary = mode == ModEngine::rotary;
    if (mode != shownMode)
    {
        shownMode = mode;
        deepToggle.setButtonText (modeText (mode).deep);
        manualKnob.setCaption (modeText (mode).manual);
        repaint();
    }
    rateKnob.setVisible (! sync);
    divKnob.setVisible (sync);

    const float live = on ? 1.0f : 0.45f, unused = 0.3f;
    const bool deep = state.getRawParameterValue (ParamIDs::swarmDeep)->load() > 0.5f;
    const bool noFeedback = mode == ModEngine::vibrato || rotary || (mode == ModEngine::flanger && deep);
    for (auto* c : std::initializer_list<juce::Component*> { &depthKnob, &manualKnob, &widthKnob, &mixKnob, &ringKnob, &modeSelector, &deepToggle })
        c->setAlpha (live);
    for (auto* c : std::initializer_list<juce::Component*> { &rateKnob, &divKnob, &waveSelector, &syncToggle })
        c->setAlpha (rotary ? unused : live);
    feedbackKnob.setAlpha (noFeedback ? unused : live);

    if (isShowing())
        lfo.tick (on);
}
