#include "EffectPages.h"

using namespace Theme;

namespace
{
    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }
}

//==============================================================================
HoneyPage::HoneyPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::honey, ParamIDs::hnOn, "HONEY", "compressor",
                  "HONEY - a sustainer / compressor for even picking and long notes. SUSTAIN squeezes harder, ATTACK lets the pick through, "
                  "BLEND mixes the dry signal back in, LIMIT catches the peaks. First in the chain by default: in front of the amp for clean parts",
                  "HONEY sustainer / compressor on / off")
{
    using namespace ParamIDs;
    toggle (limitToggle, hnLimit, "LIMIT: a fast peak limiter after the compressor (ceiling -6 dBFS, the top of the IN meter's green zone) - stops the picks that a slow ATTACK lets through");
    sustainKnob.attach (state, hnSustain, "SUSTAIN: threshold down and ratio up together, like one knob on a pedal - a touch at 0, everything squashed into sticky sustain at 100");
    attackKnob .attach (state, hnAttack,  "ATTACK: 1 .. 40 ms - slower lets the pick through before the squash");
    blendKnob  .attach (state, hnBlend,   "BLEND: parallel blend - dry at 0, only the compressed signal at 100");
    levelKnob  .attach (state, hnLevel,   "LEVEL: output on top of the automatic make-up (SUSTAIN alone keeps the loudness about even)");
    for (auto* c : std::initializer_list<juce::Component*> { &sustainKnob, &attackKnob, &blendKnob, &levelKnob, &view })
        addAndMakeVisible (c);
    onStateChanged();
}

void HoneyPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &limitToggle, 70 } });
    view.setBounds (heroArea());
    setStrip ({ { {}, { { &sustainKnob, true }, { &attackKnob, true }, { &blendKnob, true }, { &levelKnob, true } } } });
}

void HoneyPage::onStateChanged()
{
    dim ({ &limitToggle, &sustainKnob, &attackKnob, &blendKnob, &levelKnob, &view }, ! on);
}

void HoneyPage::tick()
{
    EffectPage::tick();
    view.tick (on);
}

//==============================================================================
CompView::CompView (SwarmnessAudioProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (false, false);
    setTooltip ("What comes into HONEY (the hatched outline) and what it lets out (honey): the hatch above the honey is what it squeezed off. "
                "The dashed lines are where SUSTAIN starts to squeeze");
}

juce::Rectangle<float> CompView::bandArea() const
{
    return getLocalBounds().toFloat().reduced (14.0f, 12.0f).withTrimmedRight (128.0f);
}

void CompView::tick (bool on)
{
    auto& m = processor.getMeters();
    const float in = m.honeyIn.exchange (0.0f), gr = on ? m.honeyGr.load() : 0.0f;
    history[(size_t) pos] = { on && std::isfinite (in) ? in : 0.0f, std::isfinite (gr) ? juce::jmax (0.0f, gr) : 0.0f };
    pos = (pos + 1) % (int) history.size();
    const float g = history[(size_t) ((pos + (int) history.size() - 1) % (int) history.size())].grDb;
    const float before = shownGr;
    shownGr = g > shownGr ? g : shownGr + (g - shownGr) * 0.15f;
    // in silence the band is empty and stays so: no repaint until something moves
    bool anything = std::abs (shownGr - before) > 0.01f;
    for (const auto& x : history)
        anything = anything || x.in > 0.0f;
    if (isShowing() && anything)
        repaint();
}

void CompView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto band = bandArea();
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
    const juce::String key = juce::String (getWidth()) + "x" + juce::String (getHeight()) + "@" + juce::String (scale, 2);
    if (key != texturesKey || textures.isNull())
    {
        texturesKey = key;
        auto make = [&] (juce::Rectangle<float> area, std::function<void (juce::Graphics&)> draw)
        {
            juce::Image img (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (area.getWidth() * scale)), juce::jmax (1, juce::roundToInt (area.getHeight() * scale)), true);
            juce::Graphics ig (img);
            ig.addTransform (juce::AffineTransform::scale (scale).translated (-area.getX() * scale, -area.getY() * scale));
            draw (ig);
            return img;
        };
        textures = make (r, [&] (juce::Graphics& ig)
        {
            Ink::graphInset (ig, r);
            ig.setColour (Ink::bone.withAlpha (0.22f));
            ig.fillRect (juce::Rectangle<float> (band.getX(), band.getCentreY() - 0.75f, band.getWidth(), 1.5f));
            // the readout column
            const float x = band.getRight() + 12.0f;
            ig.setColour (Ink::ink);
            ig.fillRect (juce::Rectangle<float> (x, r.getY() + 14.0f, 3.0f, r.getHeight() - 28.0f));
            ig.setFont (label (11.0f));
            ig.setColour (juce::Colour (0xff8a7458));
            ig.drawText ("DB SQUEEZED", juce::Rectangle<float> (x + 8.0f, r.getY() + 62.0f, r.getRight() - x - 18.0f, 14.0f), juce::Justification::centredRight, false);
            const auto key1 = juce::Rectangle<float> (x + 14.0f, r.getBottom() - 42.0f, 18.0f, 8.0f), key2 = key1.translated (0.0f, 16.0f);
            ig.setColour (Ink::bone.withAlpha (0.35f));
            ig.drawRect (key1, 1.0f);
            for (float hx = key1.getX(); hx < key1.getRight(); hx += 3.0f)
                ig.drawLine (hx, key1.getBottom(), hx + 4.0f, key1.getY(), 1.0f);
            Ink::fill (ig, [&] { juce::Path p; p.addRectangle (key2); return p; }(), Ink::honey (key2), 1.0f);
            ig.setFont (label (11.0f));
            ig.setColour (Ink::bone.withAlpha (0.8f));
            ig.drawText ("IN", key1.withX (key1.getRight() + 6.0f).withWidth (40.0f).expanded (0.0f, 4.0f), juce::Justification::centredLeft, false);
            ig.drawText ("OUT", key2.withX (key2.getRight() + 6.0f).withWidth (40.0f).expanded (0.0f, 4.0f), juce::Justification::centredLeft, false);
        });
        hatch = make (band, [&] (juce::Graphics& ig)
        {
            ig.setColour (Ink::bone.withAlpha (0.33f));
            for (float hx = band.getX() - band.getHeight(); hx < band.getRight(); hx += 5.0f)
                ig.drawLine (hx, band.getBottom(), hx + band.getHeight(), band.getY(), 1.4f);
        });
        dots = make (band, [&] (juce::Graphics& ig)
        {
            juce::Path all;
            all.addRectangle (band);
            Ink::halftone (ig, all, band, Ink::ink.withAlpha (0.4f), 3.6f, [] (juce::Point<float>) { return 0.5f; });
        });
    }
    g.drawImage (textures, r);

    // the band: oldest at the left; a fixed wobble so the outline reads as playing, not as a block
    const int n = (int) history.size();
    const float mid = band.getCentreY(), half = band.getHeight() * 0.5f - 2.0f;
    static const std::array<float, 120> wobble = []
    {
        std::array<float, 120> w {};
        juce::Random rnd (7);
        for (auto& x : w) x = 0.82f + 0.18f * rnd.nextFloat();
        return w;
    }();
    auto outline = [&] (auto levelOf)
    {
        juce::Path p;
        for (int i = 0; i < n; ++i)
        {
            const auto& smp = history[(size_t) ((pos + i) % n)];
            const float x = band.getX() + band.getWidth() * (float) i / (float) (n - 1);
            const float y = mid - half * levelOf (smp) * wobble[(size_t) i];
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        for (int i = n - 1; i >= 0; --i)
        {
            const auto& smp = history[(size_t) ((pos + i) % n)];
            const float x = band.getX() + band.getWidth() * (float) i / (float) (n - 1);
            p.lineTo (x, mid + half * levelOf (smp) * wobble[(size_t) i]);
        }
        p.closeSubPath();
        return p;
    };
    const auto inPath = outline ([] (const CompGraph::Sample& s) { return CompGraph::level (s.in); });
    const auto outPath = outline ([] (const CompGraph::Sample& s) { return CompGraph::outLevel (s); });
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (inPath);
        g.drawImage (hatch, band);
    }
    g.setColour (Ink::bone.withAlpha (0.6f));
    g.strokePath (inPath, juce::PathStrokeType (1.0f));
    g.setGradientFill (Ink::honey (band.withTrimmedBottom (half)));
    g.fillPath (outPath);
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (outPath);
        g.drawImage (dots, band);
    }
    g.setColour (Ink::ink);
    g.strokePath (outPath, juce::PathStrokeType (1.6f));

    // SUSTAIN's threshold
    const float t = CompGraph::thresholdLevel (processor.getAPVTS().getRawParameterValue (ParamIDs::hnSustain)->load() * 0.01f);
    for (float sign : { -1.0f, 1.0f })
    {
        juce::Path line;
        line.startNewSubPath (band.getX(), mid + sign * half * t);
        line.lineTo (band.getRight(), mid + sign * half * t);
        Ink::dashed (g, line, Colours::accentBright.withAlpha (0.85f), 1.2f, 5.0f, 4.0f);
    }
    g.setFont (label (10.5f));
    g.setColour (Colours::accentBright.withAlpha (0.85f));
    g.drawText ("SUSTAIN", juce::Rectangle<float> (band.getX() + 2.0f, mid - half * t - 14.0f, 60.0f, 12.0f), juce::Justification::centredLeft, false);

    // the reduction now
    const float x = band.getRight() + 15.0f;
    g.setFont (heading (40.0f));
    g.setColour (Colours::accentBright);
    g.drawText (juce::String (-shownGr, 1).replaceCharacter ('-', shownGr >= 0.05f ? '-' : ' ').trim(),
                juce::Rectangle<float> (x, r.getY() + 14.0f, r.getRight() - x - 10.0f, 46.0f), juce::Justification::centredRight, false);
}

//==============================================================================
bool FuzzView::Shown::operator!= (const Shown& o) const
{
    return voice != o.voice || circuit != o.circuit || tone != o.tone || scoop != o.scoop || fuzz != o.fuzz || on != o.on;
}

void FuzzView::set (const Shown& s)
{
    if (s != shown)
    {
        shown = s;
        repaint();
    }
}

void FuzzView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    const auto clipArea = r.removeFromRight (juce::jmin (300.0f, r.getWidth() * 0.32f));
    r.removeFromRight (10.0f);
    const auto voicingArea = r;
    for (auto a : { voicingArea, clipArea })
        PageLayout::drawHeroFrame (g, a);
    const auto curveColour = Colours::accent.withAlpha (shown.on ? 0.95f : 0.4f);

    // the voicing: 40 Hz .. 10 kHz, -30 .. +20 dB around its middle
    {
        const auto a = voicingArea.reduced (10.0f, 10.0f);
        static constexpr double lo = 40.0, hi = 10000.0;   // (static: MSVC will not let a lambda read a local without a capture)
        auto xFor = [a] (double hz) { return a.getX() + a.getWidth() * (float) (std::log (hz / lo) / std::log (hi / lo)); };
        std::array<float, 121> dbs {};
        float top = -100.0f;
        for (int i = 0; i <= 120; ++i)
        {
            dbs[(size_t) i] = FuzzStage::voicingDb (shown.voice, shown.tone, shown.scoop, (float) (lo * std::pow (hi / lo, i / 120.0)));
            top = juce::jmax (top, dbs[(size_t) i]);
        }
        auto yFor = [a, top] (float db) { return a.getY() + 16.0f + (a.getHeight() - 16.0f) * juce::jlimit (0.0f, 1.0f, (top + 4.0f - db) / 34.0f); };
        g.setColour (Colours::panelBorder.withAlpha (0.6f));
        for (double hz : { 100.0, 1000.0, 10000.0 })
            g.fillRect (juce::Rectangle<float> (xFor (hz), a.getY(), 1.0f, a.getHeight()));
        juce::Path line, fill;
        for (int i = 0; i <= 120; ++i)
        {
            const float x = xFor (lo * std::pow (hi / lo, i / 120.0)), y = yFor (dbs[(size_t) i]);
            if (i == 0) { line.startNewSubPath (x, y); fill.startNewSubPath (x, a.getBottom()); fill.lineTo (x, y); }
            else        { line.lineTo (x, y); fill.lineTo (x, y); }
        }
        fill.lineTo (a.getRight(), a.getBottom());
        fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (Colours::accent.withAlpha (shown.on ? 0.16f : 0.05f), 0.0f, a.getY(),
                                                 Colours::accent.withAlpha (0.0f), 0.0f, a.getBottom(), false));
        g.fillPath (fill);
        Ink::path (g, line, curveColour, 2.0f);
        g.setFont (font (11.5f, true));
        g.setColour (Colours::textFaint);
        for (auto [hz, label] : { std::pair { 100.0, "100" }, std::pair { 1000.0, "1k" }, std::pair { 10000.0, "10k" } })
            g.drawText (label, juce::Rectangle<float> (xFor (hz) + 3.0f, a.getBottom() - 14.0f, 30.0f, 14.0f), juce::Justification::centredLeft, false);
        static const char* voices[] { "DOWN", "MID", "UP" };
        g.drawText (juce::String ("VOICING  -  ") + voices[juce::jlimit (0, 2, shown.voice)], a.withHeight (14.0f), juce::Justification::topLeft, false);
    }

    // the clipping: output against input, a straight line for reference
    {
        const auto a = clipArea.reduced (10.0f, 10.0f);
        auto xFor = [a] (float v) { return a.getCentreX() + a.getWidth() * 0.46f * v; };
        auto yFor = [a] (float v) { return a.getCentreY() + 7.0f - (a.getHeight() - 14.0f) * 0.46f * v; };
        g.setColour (Colours::panelBorder.withAlpha (0.6f));
        g.fillRect (juce::Rectangle<float> (a.getCentreX(), a.getY() + 14.0f, 1.0f, a.getHeight() - 14.0f));
        g.fillRect (juce::Rectangle<float> (a.getX(), yFor (0.0f), a.getWidth(), 1.0f));
        juce::Path dry, p;
        dry.startNewSubPath (xFor (-1.0f), yFor (-1.0f));
        dry.lineTo (xFor (1.0f), yFor (1.0f));
        g.strokePath (dry, juce::PathStrokeType (1.0f));
        for (int i = 0; i <= 80; ++i)
        {
            const float x = -1.0f + 2.0f * (float) i / 80.0f;
            if (i == 0) p.startNewSubPath (xFor (x), yFor (FuzzStage::transferCurve (x, shown.fuzz, shown.circuit)));
            else        p.lineTo (xFor (x), yFor (FuzzStage::transferCurve (x, shown.fuzz, shown.circuit)));
        }
        Ink::path (g, p, curveColour, 2.0f);
        // live: where the playing sits on the curve now (both swings of the wave)
        if (liveLevel > 0.01f && shown.on)
            for (float sign : { 1.0f, -1.0f })
            {
                const float lx = sign * juce::jmin (1.0f, liveLevel * 2.5f);
                const juce::Point<float> d (xFor (lx), yFor (FuzzStage::transferCurve (lx, shown.fuzz, shown.circuit)));
                Ink::glow (g, d, 9.0f, 0.9f);
                g.setColour (Ink::ink);
                g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (d.translated (1.0f, 1.5f)));
                g.setColour (Colours::accentBright);
                g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (d));
                g.setColour (Ink::ink);
                g.drawEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (d), 1.6f);
            }
        g.setFont (font (11.5f, true));
        g.setColour (Colours::textFaint);
        g.drawText ("CLIPPING", a.withHeight (14.0f), juce::Justification::topLeft, false);
    }
}

//==============================================================================
SmokePage::SmokePage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::smoke, ParamIDs::fuzzOn, "SMOKE", "fuzz",
                  "SMOKE - five fuzzes. The circuit (JUMBO, RUST, TORN, OCTAVE, LOGIC) is how it breaks up, VOICE where the mids sit "
                  "(DOWN doom, MID full, UP scream), SCOOP cuts them, HOWL makes it sing by itself, "
                  "CLEAN keeps the pick attack under the wall. The picture: the voicing on the left, how hard it clips on the right",
                  "SMOKE fuzz on / off"),
      circuitSelector (param (p.getAPVTS(), ParamIDs::fuzzCircuit), { "JUMBO", "RUST", "TORN", "OCTAVE", "LOGIC" }),
      voiceSelector (param (p.getAPVTS(), ParamIDs::fuzzVoice), { "DOWN", "MID", "UP" })
{
    using namespace ParamIDs;
    circuitSelector.setTooltip ("The circuit. JUMBO: three diode stages, a thick wall with endless sustain. RUST: two leaky transistors, warm and vocal, cleans up "
                                "under a light touch. TORN: starved, it chokes on hard picks and rips open again (SAG = how badly). OCTAVE: single notes "
                                "jump an octave up, chords ring. LOGIC: a square wave with an octave below (FUZZ = how much of it), one note at a time");
    MidiLearnable::tag (circuitSelector, fuzzCircuit);
    howlKnob .attach (state, fuzzHowl,  "HOWL: the fuzz feeds itself and sings on its own - under a dying note at first, higher up all the time between the notes; "
                                        "playing pushes it aside. FUZZ raises its pitch, GATE lowers it, SAG bends it with your picking (it sinks as the note dies). "
                                        "It sounds while you do not play: switch SMOKE off (or put it on VENOM) to stop it");
    voiceSelector.setTooltip ("VOICE: DOWN = doom low-mids and full bottom, MID = jumbo fuzz, UP = tight, screaming upper mids");
    MidiLearnable::tag (voiceSelector, fuzzVoice);
    fuzzKnob .attach (state, fuzz,      "FUZZ: from dirty crunch to wall-of-fuzz sustain");
    toneKnob .attach (state, fuzzTone,  "TONE: dark <-> bright (also opens the fizz)");
    scoopKnob.attach (state, fuzzScoop, "SCOOP: mid cut depth - flat mids at 0, deep jumbo-fuzz scoop at max");
    glareKnob.attach (state, fuzzGlare, "GLARE: gated octave-up that rips through on hard picking");
    gateKnob .attach (state, fuzzGate,  "GATE: starve the fuzz - sputtering, gated velcro decay");
    cleanKnob.attach (state, fuzzBlend, "CLEAN: clean signal added under the full fuzz (pick attack and low end)");
    sagKnob  .attach (state, fuzzSag,   "SAG: how much the fuzz breathes - the supply sags on the pick (compressed, darker) and the note blooms back as it recovers");
    crushKnob.attach (state, fuzzCrush, "CRUSH: fewer bits and a lower sample rate on the fuzz (16 -> 4 bits, 48 -> 4 kHz, aliasing and all) - digital grit on top of the diodes; CLEAN underneath stays clean");
    view.setTooltip ("SMOKE's voicing (where VOICE, SCOOP and TONE put the mids) and its clipping (harder with FUZZ)");
    for (auto* c : std::initializer_list<juce::Component*> { &circuitSelector, &howlKnob, &voiceSelector, &view, &fuzzKnob, &toneKnob, &cleanKnob,
                                                             &scoopKnob, &glareKnob, &gateKnob, &sagKnob, &crushKnob })
        addAndMakeVisible (c);
    onStateChanged();
}

void SmokePage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &voiceSelector, 170 }, { &circuitSelector, 380 } });
    view.setBounds (heroArea());
    setStrip ({ { {}, { { &fuzzKnob, true }, { &toneKnob, true }, { &cleanKnob, true } } },
                { {}, { { &scoopKnob, false }, { &glareKnob, false }, { &gateKnob, false }, { &sagKnob, false }, { &crushKnob, false }, { &howlKnob, false } } } });
}

void SmokePage::onStateChanged()
{
    dim ({ &circuitSelector, &howlKnob, &voiceSelector, &fuzzKnob, &toneKnob, &scoopKnob, &glareKnob, &gateKnob, &sagKnob, &cleanKnob, &crushKnob }, ! on);
}

void SmokePage::tick()
{
    EffectPage::tick();
    auto raw = [this] (const char* id) { return state.getRawParameterValue (id)->load(); };
    auto norm = [this] (const char* id) { auto* p = state.getParameter (id); return p->convertTo0to1 (p->convertFrom0to1 (p->getValue())); };
    FuzzView::Shown s;
    s.voice = juce::roundToInt (raw (ParamIDs::fuzzVoice));
    s.circuit = juce::roundToInt (raw (ParamIDs::fuzzCircuit));
    s.tone = norm (ParamIDs::fuzzTone);
    s.scoop = norm (ParamIDs::fuzzScoop);
    s.fuzz = norm (ParamIDs::fuzz);
    s.on = on;
    view.set (s);
    view.setLevel (on ? processor.getUiInputPeak() : 0.0f);
}

//==============================================================================
ShiftPage::ShiftPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::shift, ParamIDs::shOn, "SHIFT", "pitch",
                  "SHIFT - the pitch shifter of the SHIFT A / B footswitches: while one is held the guitar moves by its interval "
                  "(RISE / FALL glide there and back). Switched on, SHIFT A sounds all the time. The picture is the live transposition",
                  "SHIFT on / off: on = SHIFT A sounds all the time (like a latched pedal). The SHIFT A / B footswitches still engage it while held when it is off")
{
    using namespace ParamIDs;
    shiftAKnob.attach (state, shiftA, "SHIFT A: interval of the SHIFT A footswitch, -24..+24 semitones (octaves, fifths, fourths...)");
    shiftBKnob.attach (state, shiftB, "SHIFT B: interval of the SHIFT B footswitch (while both are held it wins - or both sound with STACK)");
    riseKnob  .attach (state, rise,   "RISE: time to glide into the interval when a SHIFT footswitch goes down (SYNC: a note value)");
    fallKnob  .attach (state, fall,   "FALL: time to glide back home when the footswitch is released (SYNC: a note value)");
    riseDivKnob.attach (state, shRiseDiv, "RISE as a note value of the host tempo: 1/4, 1/8, dotted (D), triplets (T)");
    fallDivKnob.attach (state, shFallDiv, "FALL as a note value of the host tempo");
    toggle (syncToggle, shSync, "SYNC: RISE and FALL as note values of the host tempo - the glide lands on the beat");
    gritKnob  .attach (state, shGrit,  "GRIT: a broken, cheap shifter - rough splices that flutter, every note a little off, a pitch that jitters (each side "
                                       "on its own: wide). 0 = the clean engine");
    crushKnob .attach (state, shCrush, "CRUSH: the shifted note through a crude converter - the sample rate down to 6 kHz (aliasing), the bits down to 6");
    mixKnob   .attach (state, stingMix, "MIX: dry / shifted while SHIFT is engaged. 50% = both at full level (doubled), 100% = only the shifted note");
    angerKnob .attach (state, panic,  "ANGER: a second voice detuned against the shifted note - sour beating, dissonant clusters");
    frenzyKnob.attach (state, chaos,  "FRENZY: random pitch jumps, wider and faster as you turn it up (SNAP = on 4ths / 5ths / octaves)");
    buzzKnob  .attach (state, speed,  "BUZZ: all-pass feedback + amplitude modulation - slow phasing up to ring-mod shrieks");
    detuneKnob.attach (state, shDetune, "DETUNE: the left side goes up by this many cents, the right side down - a wide, detuned double "
                                        "(in mono: the note up). -50..+50 cents");
    toggle (stackToggle, shStack, "STACK: holding SHIFT A and B together plays both intervals at once (a second voice splits off to B). Off = B wins");
    toggle (snapToggle, shSnap, "SNAP: FRENZY jumps land on 4ths / 5ths / octaves (off = random in-between pitches)");
    toggle (rawToggle, shRaw, "RAW: cheap-pedal-DSP character - warble, rough splices, lo-fi converters. Off = clean modern engine");
    scope.setTooltip ("Live SHIFT transposition (with FRENZY / ANGER movement)");
    for (auto* c : std::initializer_list<juce::Component*> { &scope, &shiftAKnob, &shiftBKnob, &mixKnob, &riseKnob, &fallKnob,
                                                             &angerKnob, &frenzyKnob, &buzzKnob, &detuneKnob, &gritKnob, &crushKnob })
        addAndMakeVisible (c);
    addChildComponent (riseDivKnob);
    addChildComponent (fallDivKnob);
}

bool ShiftPage::computeOn() const
{
    return processor.getMeters().noiseEngaged.load();
}

void ShiftPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &rawToggle, 66 }, { &snapToggle, 66 }, { &stackToggle, 70 }, { &syncToggle, 66 } });
    scope.setBounds (heroArea());
    setStrip ({ { {}, { { &shiftAKnob, true }, { &shiftBKnob, true }, { &mixKnob, true } } },
                { {}, { { &riseKnob, false }, { &fallKnob, false }, { &angerKnob, false }, { &frenzyKnob, false }, { &buzzKnob, false }, { &detuneKnob, false },
                        { &gritKnob, false }, { &crushKnob, false } } } });
    riseDivKnob.setBounds (riseKnob.getBounds());
    fallDivKnob.setBounds (fallKnob.getBounds());
}

void ShiftPage::tick()
{
    EffectPage::tick();
    auto& m = processor.getMeters();
    power.setEngaged (on);
    scope.push (m.pitchSemitones.load(), on, m.stackOn.load(), m.stackSemitones.load());
    // SYNC: the RISE / FALL knobs show note values (the same place, like HAUNT's TIME)
    const bool sync = state.getRawParameterValue (ParamIDs::shSync)->load() > 0.5f;
    if (sync != shownSync)
    {
        shownSync = sync;
        riseKnob.setVisible (! sync);
        fallKnob.setVisible (! sync);
        riseDivKnob.setVisible (sync);
        fallDivKnob.setVisible (sync);
    }
}

//==============================================================================
HivePage::HivePage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::pitch, ParamIDs::rbOn, "HIVE", "harmony",
                  "HIVE - harmonies of whatever reaches it (after SHIFT: of the shifted note) and pitch-shifting repeats. VOICES: the DRONE "
                  "and the QUEEN an octave (or the interval in QUEEN v) from it. TRAILS: repeats of the DRONE, each one shaped by a step of the pattern above. "
                  "MANGLE: chaos in one knob. VENOM switches HIVE on while held",
                  "HIVE on / off (voices + trails). The VENOM footswitch switches it on while held, like a momentary pedal"),
      steps (p.getAPVTS(), StepGrid::trails()),
      scaleSelector (*p.getAPVTS().getParameter (ParamIDs::hvScale), "SCALE", { "4/5", "CHROM", "MAJOR", "MINOR", "PENTA", "WHOLE", "OCT" }),
      queenSelector (*p.getAPVTS().getParameter (ParamIDs::hvQueen), "QUEEN", { "OCT", "2 OCT", "5TH", "4TH", "3RD", "-5TH", "-OCT" })
{
    using namespace ParamIDs;
    toggle (snapToggle, rbSnap, "SNAP: PITCH in whole semitones, and FRENZY jumps land on 4ths / 5ths / octaves (off = atonal in-between pitches)");
    pitchKnob .attach (state, rbPitch,     "PITCH: DRONE interval, -12..+12 semitones (SNAP = whole semitones). Also how far an UP / DOWN step moves a repeat");
    pitchKnob.setSnap ([this] (double v) { return state.getRawParameterValue (ParamIDs::rbSnap)->load() > 0.5f ? std::round (v) : v; });
    droneKnob .attach (state, rbPrimary,   "DRONE: level of the main harmony voice (and its trails). HIVE harmonises what reaches it: after SHIFT in the chain it follows the shifted note");
    queenKnob .attach (state, rbSecondary, "QUEEN: level of a second voice, an octave from the DRONE (above for up-shifts, below for down) - "
                                           "or the interval picked in the title row (QUEEN v)");
    trackingKnob.attach (state, rbTracking, "TRACKING: high = tight harmonies, low = lag, long repeating grains and tone clusters");
    trailsKnob.attach (state, rbMagic, "TRAILS: how long the repeats of the DRONE keep going - the STEPS shape each one (the VENOM footswitch pushes them into self-oscillation)");
    timeKnob  .attach (state, rbTime,  "TIME: time between the repeats = length of one step");
    divKnob   .attach (state, rbDiv,   "TIME as a tempo division (SYNC on) = length of one step");
    toneKnob  .attach (state, rbTone,  "TONE: brightness of the voices and the trails");
    gateKnob  .attach (state, trChop,  "GATE: chops every step - 0% = whole repeats, higher = shorter, stuttering chops");
    toggle (dryToggle, trDry, "DRY: the repeats start from your note instead of the DRONE - HIVE becomes a delay "
                              "(HOLD steps = plain echoes, UP / DOWN = a pitch-shifting delay). DRONE / QUEEN still sound on top if turned up");
    toggle (syncToggle, rbSync, "SYNC: lock the repeats to the host tempo - while the song plays, the STEPS follow the bar grid");
    mangleKnob.attach (state, hvMangle, "MANGLE: chaos for the voices and trails in one knob - first sour detuned voices (ANGER), "
                                        "then random pitch jumps (FRENZY, on 4ths / 5ths / octaves with SNAP), then all-pass buzz and AM (BUZZ) on top");
    detuneKnob.attach (state, rbDetune, "DETUNE: -50..+50 cents - DRONE up / QUEEN down for width");
    mixKnob   .attach (state, rbMix, "MIX: dry / HIVE voices. 50% = both at full level, 100% = only the voices and trails");
    scaleSelector.setTooltip ("SCALE (with SNAP): the repeats stay in key, counted from the note you play - PITCH becomes an interval "
                              "of the scale, so UP / DOWN steps climb it (+2 in MAJOR: a second each time), RANDOM steps, MANGLE's "
                              "jumps and QUEEN land on its notes. 4/5 = plain semitones, jumps on 4ths / 5ths (as it always was)");
    queenSelector.setTooltip ("QUEEN: her interval from the DRONE - an octave (away from the note, as it always was), two octaves, "
                              "a 5th, 4th or 3rd above, a 5th or an octave below. With a SCALE the 5th / 4th / 3rd are the ones in key "
                              "(DRONE +4 and QUEEN 3RD in MAJOR = a major triad)");
    toggle (spiralToggle, hvSpiral, "SPIRAL: UP / DOWN steps shift every frequency of the repeat by PITCH x 10 Hz instead of "
                                    "transposing it - metallic, out of tune, and with every pass further: an endless barber's-pole climb (or fall)");
    addAndMakeVisible (scaleSelector);
    addAndMakeVisible (queenSelector);
    gritKnob  .attach (state, hvGrit,  "GRIT: a broken, cheap shifter on the voices and trails - rough splices that flutter, every note a "
                                       "little off, a pitch that jitters. 0 = the clean engine");
    crushKnob .attach (state, hvCrush, "CRUSH: the voices and trails through a crude converter - the sample rate down to 6 kHz (aliasing), the bits down to 6");
    toggle (rawToggle, rbRaw, "RAW: cheap-pedal-DSP character for the voices - warble, rough splices, lo-fi converters. Off = clean modern engine");
    for (auto* c : std::initializer_list<juce::Component*> { &steps, &pitchKnob, &droneKnob, &queenKnob, &trackingKnob, &trailsKnob, &timeKnob,
                                                             &toneKnob, &gateKnob, &mangleKnob, &detuneKnob, &mixKnob, &gritKnob, &crushKnob })
        addAndMakeVisible (c);
    addChildComponent (divKnob);
}

void HivePage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &rawToggle, 60 }, { &syncToggle, 60 }, { &dryToggle, 60 }, { &snapToggle, 66 }, { &spiralToggle, 76 },
                                          { &queenSelector, 126 }, { &scaleSelector, 134 } });
    steps.setBounds (heroArea());
    setStrip ({ { "VOICES", { { &pitchKnob, false }, { &droneKnob, true }, { &queenKnob, false }, { &trackingKnob, false } } },
                { "TRAILS", { { &trailsKnob, true }, { &timeKnob, false }, { &toneKnob, false }, { &gateKnob, false } } },
                { "MANGLE", { { &mangleKnob, true }, { &gritKnob, false }, { &crushKnob, false }, { &detuneKnob, false }, { &mixKnob, false } } } });
    divKnob.setBounds (timeKnob.getBounds());
}

void HivePage::tick()
{
    EffectPage::tick();
    auto raw = [this] (const char* id) { return state.getRawParameterValue (id)->load() > 0.5f; };
    const bool synced = raw (ParamIDs::rbSync);
    timeKnob.setVisible (! synced);
    divKnob.setVisible (synced);
    dim ({ &snapToggle, &pitchKnob, &droneKnob, &queenKnob, &trackingKnob, &trailsKnob, &mangleKnob, &detuneKnob, &mixKnob, &gritKnob, &crushKnob, &scaleSelector, &queenSelector, &rawToggle }, ! on);
    // STEPS / TIME / TONE / GATE only matter once there are repeats: TRAILS up (or a stomp held)
    const bool trailsAudible = on && (state.getRawParameterValue (ParamIDs::rbMagic)->load() > 0.5f || raw (ParamIDs::magicHold) || raw (ParamIDs::stingHold));
    dim ({ &syncToggle, &dryToggle, &timeKnob, &divKnob, &toneKnob, &gateKnob, &steps, &spiralToggle }, ! trailsAudible);
    steps.refresh (trailsAudible ? processor.getMeters().trailStep.load() : -1);
}

//==============================================================================
WingsPage::WingsPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::wings, ParamIDs::flowOn, "WINGS", "rhythm",
                  "WINGS - rhythm: a pattern of steps plays the level (TREMOLO), where the sound sits (PAN), a filter (FILTER) or "
                  "stutter actions per step (STUTTER). HOLD loops the last SLICE - the stutter button",
                  "WINGS on / off"),
      modeSelector (param (p.getAPVTS(), ParamIDs::wgMode), { "TREMOLO", "PAN", "FILTER", "STUTTER" }),
      grid (p.getAPVTS(), StepGrid::wings())
{
    using namespace ParamIDs;
    toggle (hardToggle, flowHard, "HARD: hard edges on the steps - a stutter gate (off = a smooth tremolo)");
    toggle (syncToggle, flowSync, "SYNC: lock the pattern to the host tempo");
    toggle (holdToggle, wgHold, "HOLD: the last SLICE loops for as long as it is on - the stutter button "
                                "(any mode). Right-click = MIDI learn a pedal; the VENOM / STING menus can hold it too");
    amountKnob.attach (state, flowAmount, "AMOUNT: how far the pattern reaches - how deep it cuts, how wide it pans, how far the filter sweeps");
    speedKnob .attach (state, flowSpeed,  "SPEED: how fast the pattern runs (free)");
    divKnob   .attach (state, flowDiv,    "SPEED as a tempo division (SYNC on)");
    sliceKnob .attach (state, wgSlice, "SLICE: how much REPEAT and HOLD loop - a note value of the tempo (STEP = the whole step)");
    modeSelector.setTooltip ("What the pattern plays: TREMOLO = the level (HARD for a gate). PAN = where the sound sits (low steps left, "
                             "high steps right). FILTER = a resonant low-pass opening and closing with the steps. STUTTER = the level, "
                             "and an action per step: repeat, reverse, half speed, tape stop, scatter");
    MidiLearnable::tag (modeSelector, wgMode);
    for (auto* c : std::initializer_list<juce::Component*> { &modeSelector, &grid, &amountKnob, &speedKnob, &sliceKnob })
        addAndMakeVisible (c);
    addChildComponent (divKnob);
}

void WingsPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &syncToggle, 60 }, { &hardToggle, 60 }, { &modeSelector, 340 }, { &holdToggle, 70 } });
    grid.setBounds (heroArea());
    setStrip ({ { {}, { { &amountKnob, true }, { &speedKnob, true } } }, { {}, { { &sliceKnob, false } } } });
    divKnob.setBounds (speedKnob.getBounds());
}

void WingsPage::tick()
{
    EffectPage::tick();
    const bool synced = state.getRawParameterValue (ParamIDs::flowSync)->load() > 0.5f;
    speedKnob.setVisible (! synced);
    divKnob.setVisible (synced);
    dim ({ &hardToggle, &syncToggle, &amountKnob, &speedKnob, &divKnob, &grid, &modeSelector }, ! on);
    // SLICE only matters to STUTTER's REPEAT and to HOLD
    const bool stutter = juce::roundToInt (state.getRawParameterValue (ParamIDs::wgMode)->load()) == FlowGate::stutter;
    sliceKnob.setAlpha (stutter || state.getRawParameterValue (ParamIDs::wgHold)->load() > 0.5f ? (on ? 1.0f : 0.6f) : 0.3f);
    grid.refresh (on ? processor.getMeters().wingStep.load() : -1);
}
